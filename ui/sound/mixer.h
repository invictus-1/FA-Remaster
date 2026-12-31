// Mixing: every sound that plays is a voice; the mixer adds the voices up into one stereo stream
// for the sound device. Our own: the original hands this to its sound library.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "sound/mapped_file.h"
#include "sound/place.h"
#include "sound/xact.h"

namespace moho::ui::sound {

// A voice's loudness by time, as the sound files give it with curves by two variables of a playing
// sound: "AttackTime", the milliseconds since it began to sound (the units' running sounds come in
// over half a second or a second), and "ReleaseTime", the milliseconds since it was stopped softly
// (the music goes out over 6 s, the units' loops over 1 or 3). Several curves add (decibels). A
// voice stopped softly goes on until `releaseMs`, the furthest end of the sound's release curves;
// without them a soft stop is a short fade (ours, see Mixer::Stop).
// As the sound library does it (the game's own program hands this to it; read in FNA's FACT, a
// reimplementation of that library, 2026-10-16: the release's length the furthest last point of
// the release curves of the sound's tracks; the attack timed from the track's first event; all
// volume curves added in decibels).
struct TimeCurves {
  std::vector<Curve> attack, release;
  float releaseMs = 0;
  float attackFromMs = 0;  // the attack's time when the voice begins to sound: its event's time in its track
  float Decibels(float attackMs, float releaseMs /* below 0: not stopped */) const;
};

// A wave's samples (16 bits, channels interleaved).
class WaveData {
 public:
  virtual ~WaveData() = default;
  int channels = 1, rate = 32000;
  int64_t frames = 0;
  std::string name;  // its bank and number there ("Music#3"), once a cue has played it (SoundSystem::Where)
  // `count` frames from `frame` on into `out`; past the end, silence.
  virtual void Read(int64_t frame, int count, int16_t* out) = 0;
  // Whether it may be read now without waiting for the disk (a MappedWave: its first part touched).
  virtual bool Ready() const { return true; }
};
// Held in memory (the short sounds).
class MemoryWave : public WaveData {
 public:
  std::vector<int16_t> samples;
  void Read(int64_t frame, int count, int16_t* out) override;
};
// A wave of a wave bank mapped into memory (MappedFile): read where it lies in the file's mapping.
// Its bytes come from the disk as they are first touched: that is done on the sound system's own
// thread (SoundSystem::TouchWave), which makes it Ready once its first part is in, so the mixer,
// which reads with its lock held, never waits for the disk.
class MappedWave : public WaveData {
 public:
  MappedWave(std::shared_ptr<const MappedFile> file, size_t offset, size_t bytes) : file_(std::move(file)), offset_(offset), bytes_(bytes) {}
  void Read(int64_t frame, int count, int16_t* out) override;
  bool Ready() const override { return ready_.load(std::memory_order_acquire); }
  void SetReady() { ready_.store(true, std::memory_order_release); }
  const uint8_t* bytes() const { return file_->data() + offset_; }
  size_t size() const { return bytes_; }
  bool mapped() const { return file_->mapped(); }

 private:
  std::shared_ptr<const MappedFile> file_;
  size_t offset_ = 0, bytes_ = 0;
  std::atomic<bool> ready_{false};
};
// Read from its file as it plays (the music: tens of megabytes a piece).
class FileWave : public WaveData {
 public:
  FileWave(const std::string& hostPath, uint64_t offset);
  ~FileWave() override;
  bool ok() const { return file_ != nullptr; }
  void Read(int64_t frame, int count, int16_t* out) override;

 private:
  std::FILE* file_ = nullptr;
  uint64_t offset_ = 0;
  std::vector<int16_t> buffer_;  // a piece of the file
  int64_t bufferFrame_ = 0, bufferFrames_ = 0;
};

class Mixer {
 public:
  static const int kRate = 48000;  // what goes to the device: 48000 frames a second, stereo, 16 bits

  // A new voice; it waits until it is started. `gain` is its own loudness (1 = as recorded),
  // `pitch` a factor on its speed, `loops` how often it plays again (-1: without end),
  // `delayMs` how long after its start it begins to sound. Returns its number (never 0).
  // `sound`: the first voice of the same sound (a sound of several tracks is several voices; 0: this voice is its
  // sound's first, or only, one). A category's limit counts sounds. `cue`: whose copy it is (0: nobody asks: CountOfCue).
  int Add(std::shared_ptr<WaveData> wave, float gain, float pitch, int loops, int category, int delayMs, int sound = 0, int cue = 0);
  void Start(int voice);
  // A voice's curves by time (TimeCurves); set before it is started.
  void SetTimeCurves(int voice, std::shared_ptr<const TimeCurves> curves);
  // Stopped softly: through its release curves when it has them, else fading out over a moment (a
  // tenth of a second: ours; the sound library ends it at once). Or at once (still a few
  // milliseconds, so that nothing clicks).
  void Stop(int voice, bool immediate);
  // Fading out over `ms` (at least the few milliseconds of an immediate stop): a sound whose place
  // a new one of its category takes.
  void FadeOut(int voice, float ms);
  void FadeOutSound(int sound, float ms);  // every voice of a sound (its first voice's number, as CountOf gives it)
  void StopAll();
  bool Alive(int voice);
  // The wave a voice plays and how far in it is (seconds of the wave); false for one that is no more or is being stopped.
  bool Where(int voice, std::string* wave, double* seconds);
  // A voice not started yet begins that far into its wave (past its end: round again), without its delay.
  void SetWhere(int voice, double seconds);
  // Whether a voice's wave may be read now (WaveData::Ready); true for a voice that is no more.
  bool Ready(int voice);
  // A voice's place among the listener's ears: a factor for the left and one for the right, on
  // top of its own loudness (a sound of the world, as the listener moves; 1 and 1 at first).
  void Place(int voice, float left, float right);
  bool PlaceOf(int voice, float* left, float* right);  // (false: no such voice)
  // Place for many voices at once, under one lock; each is told whether its voice still is (Alive).
  struct Placing {
    int voice = 0;
    float left = 1, right = 1;
    bool alive = false;
    float under = 0;  // (its place is under water, 0..1: only for a voice with a place, SetVoicePlace)
  };
  void PlaceAll(std::vector<Placing>* placings);
  // (ours, sound/place.h) The echo of the place: on or off (faded, from any thread), the listener's place, and a voice of
  // the world's part in it (one that sounds already comes into it over the next piece). Off, and for every voice never given one, the mixing is as it was.
  void SetPlaceOn(bool on);
  void SetRoom(const Room& room);
  void SetVoicePlace(int voice, const VoicePlace& place);
  bool PlaceActive();
  void HushPlace();  // the echoes on their way fade out (StopAll does it too)
  // How many voices are gone since the mixer began: unchanged, every voice that was alive still is.
  uint64_t Gone() const { return gone_.load(std::memory_order_acquire); }
  // Of sounds kept by their voices' numbers, those with no voice left are taken out (under one lock).
  void ForgetEnded(std::map<int, std::vector<int>>* sounds);
  // How many SOUNDS of a category sound or wait (a sound of several tracks is one: the sound library's limit is on
  // a category's sounds, not on their tracks), and the oldest of them (its first voice's number; 0: none). Those
  // being stopped are not counted. `voices`: how many voices those sounds are.
  int CountOf(int category, int* oldest, int* voices = nullptr);
  // How many copies of a cue sound (started, not being stopped), and the one that makes room for a new copy: the
  // oldest, or with `quietest` the softest now (its first voice's number; 0: none).
  int CountOfCue(int cue, bool quietest, int* goes);
  // All silent, or as before (over a hundredth of a second, so that nothing clicks), from any thread: the sounds run on.
  void SetMuted(bool muted) { muted_ = muted; }

  // The loudness and the pause of each category, as the sound system worked them out.
  void SetCategories(const std::vector<float>& gains, const std::vector<bool>& paused);

  // The next `frames` frames (stereo: 2 * frames values).
  void Mix(int16_t* out, int frames);
  int64_t framesMixed() const { return framesMixed_; }
  int Voices();  // how many voices there are (for tests)
  // For a look at what is playing: one line per voice (its category, loudness, place, how far in).
  std::string Describe();

 private:
  struct Voice {
    int id = 0, category = 0;
    int sound = 0;  // its sound's first voice (its own number when it is that)
    int cue = 0;    // the cue it is a copy of (Add)
    std::shared_ptr<WaveData> wave;
    double position = 0, step = 1;  // in the wave's frames
    float gain = 1;
    int loops = 0;
    int64_t delay = 0;       // output frames before it sounds
    bool started = false;
    float fade = 1, fadeStep = 0;  // going down to 0 when it is being stopped
    float left = 1, right = 1;     // its place (Place)
    bool world = false;            // it has a part in the place's echo (SetVoicePlace), this:
    VoicePlace place;
    float roomNow = 0, underNow = 0;
    std::shared_ptr<const TimeCurves> curves;  // (none: always 1)
    int64_t sounded = 0;     // output frames it has sounded
    int64_t releasing = -1;  // output frames since its release began (-1: not stopped softly)
    float envelope = 1, envelopeStep = 0;  // what its curves give now, and how that moves per frame
    int envelopeLeft = 0;    // frames until it is worked out again
  };
  float EnvelopeAt(const Voice& v, int64_t ahead) const;
  void MixPiece(int16_t* out, int frames);  // (with the lock held)
  // The voice of a number, null when it is no more (with the lock held). The voices lie in the order they were added,
  // so their numbers go up along the list.
  Voice* Find(int voice);
  template <typename Pred>
  void EraseIf(Pred pred);  // (the voices that go are counted: Gone)
  std::mutex mutex_;
  std::vector<Voice> voices_;  // (by rising number)
  std::atomic<uint64_t> gone_{0};
  std::vector<float> gains_;
  std::vector<bool> paused_;
  std::vector<float> sum_;
  std::vector<int16_t> piece_;
  PlaceMixer place_;
  std::vector<float> one_;  // one voice's piece, on its way into place_
  int nextId_ = 1;
  int64_t framesMixed_ = 0;
  float limit_ = 1;  // below 1 while the sum of the sounds would go over the top
  std::atomic<bool> muted_{false};
  float heard_ = 1;  // (on its way to 0 while muted, back to 1)
};

}  // namespace moho::ui::sound
