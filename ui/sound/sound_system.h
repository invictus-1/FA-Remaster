// The game's sounds for the interface: cues of the game's sound banks, played through the mixer.
//
// A script plays a cue of a bank (PlaySound(Sound({Bank = "Interface", Cue = "UI_Menu_MouseDown"})));
// the cue picks one of its sounds, the sound plays one wave or several, each from a wave bank,
// with the sound's volume and pitch, inside its category. Categories have a volume of their own
// (from the game's SupCom.xgs) and one the player sets (SetVolume), and stand inside each other:
// "Global" holds all, "Interface" holds "Unit Select", and so on.
//
// The banks of /sounds of the game's file system (and of the voices' folder of the language) are
// taken when the sound system starts, as the original's (sound_system.cpp, at LoadFolder): the
// sound banks read, the wave banks mapped into memory; a wave bank made for streaming (the music)
// is read from its file as it plays.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "sound/device.h"
#include "sound/mixer.h"
#include "sound/place.h"
#include "sound/remastered.h"
#include "user/sound_trace.h"
#include "sound/xact.h"

namespace moho {
class Vfs;
}

namespace moho::ui::sound {

class SoundSystem {
 public:
  explicit SoundSystem(const Vfs* vfs);
  ~SoundSystem();

  // Play a cue; 0 when there is no such cue (logged once per cue). With `prepareOnly` the sound
  // waits for Start. The number stands for the cue's playing: Stop and Playing take it.
  int Play(const std::string& bank, const std::string& cue, bool prepareOnly = false);
  // What a playing cue plays and how far in it is, and the cue played again from there (a saved game's music: its cue
  // takes one of its waves by chance). `wave` as Where gave it ("Music#3"): a cue that has no such wave plays as Play
  // has it, from its start. False: it plays no more, or is being stopped.
  bool Where(int handle, std::string* wave, double* seconds);
  int PlayFrom(const std::string& bank, const std::string& cue, const std::string& wave, double seconds);
  // A voice that ducks the other sounds while it plays (PlayVoice with its second argument).
  // As the original's sound manager (FA exe, CUserSoundManager): the game ramps one variable of
  // its sound settings, "Duck", from 0 to 1 over "DuckLength" seconds (0.5 in SupCom.xgs) when
  // the first ducking voice starts, and back to 0 over the same time when the last one ends. The
  // cut itself is the settings' curve by "Duck" (down to 10 dB less), which the sound banks give
  // nearly every sound of the world and a few ambient loops; music, voices and the interface's
  // sounds have none and so are not ducked.
  void Duck(int handle);
  // Every frame, with the real seconds since the last one (menus too; the game's pause does not
  // hold it): the duck's ramp moves on, and ducking voices that have ended let go of it.
  void Update(float seconds);
  float duck() const { return duck_; }
  void Start(int handle);
  void Stop(int handle, bool immediate);
  void StopAll();
  bool Playing(int handle);
  // False while a wave of the cue is not yet in memory to be read (SoundIsPrepared).
  bool Prepared(int handle);
  // Where a playing cue's first voice is set among the ears (its loudness by its curves and the
  // duck, on top of its own); false when it plays no more. (For tests.)
  bool Placement(int handle, float* left, float* right);

  // A category's volume as the player sets it (1: as the game's files have it); false when there
  // is no category of that name. Pausing holds every sound of the category and of those inside.
  bool SetVolume(const std::string& category, float volume);
  bool GetVolume(const std::string& category, float* volume) const;
  bool Pause(const std::string& category, bool pause);
  // Every category's pause mark off; how many were on. A session's end calls it: FAF's scripts pause "World",
  // "Music" and "VO" with the game (gamemain.lua OnPause) and resume them only from OnResume, which a game left
  // while paused never reaches, so the menu's music and the next game stayed silent (the review of 2026-11-09).
  int ResumeAll();
  const std::vector<Category>& categories() const { return categories_; }

  // --- the world's sounds: what the simulation's scripts play at a place ---
  // Where the listener is: the camera's eye, the place it looks at, the direction to the right of
  // the screen along the ground, and its zoom (the width of world it shows). Told every frame; the
  // world's sounds then get louder, softer and move between the ears as the camera moves. How loud
  // a sound is at a distance is its own: the game's files give each sound curves by "Distance"
  // (from the listener's place to the sound), by "Angle" (how far to the side of it) and by
  // "CameraDistance" (from the eye to where it looks). The listener's place is the camera's
  // eye, 4 lower (sound_system.cpp, at Heard, says what of that is read).
  void SetListener(const float eye[3], const float focus[3], const float right[3], float zoom);
  // A sound played once at a place. 0 when it is not heard from here (too far), or there is no such cue.
  // One cue plays once a beat (see at PlayCue): asked again before the next SetListener or Update, 0.
  int PlayAt(const std::string& bank, const std::string& cue, const float position[3]);
  // The running sound of an entity (its engine, its hum): set, moved with it, ended with an empty
  // cue. It plays only while it can be heard from where the listener is.
  void SetLoop(uint32_t entity, const std::string& bank, const std::string& cue, const float position[3]);
  void MoveLoop(uint32_t entity, const float position[3]);
  // Many at once, the entities' numbers rising (a beat's, up to a few thousand: each is found beside the one before).
  struct LoopMove {
    uint32_t entity = 0;
    float position[3] = {0, 0, 0};
  };
  void MoveLoops(const std::vector<LoopMove>& moves);
  bool HasLoops() const { return !loops_.empty(); }
  // The entities with a running sound, in order (a copy, for the beats' thread: GameSession::DecideBeatSounds).
  std::vector<uint32_t> LoopEntities() const {
    std::vector<uint32_t> ids;
    ids.reserve(loops_.size());
    for (const Loop& loop : loops_) ids.push_back(loop.entity);
    return ids;
  }
  // The check for running sounds left behind (GameSession::CheckLoopEntities, every tenth beat): how many of the
  // running sounds here belong to an entity the simulation no longer has, at the last check and the most at any check
  // of this program's run; and a running sound's name, "bank/cue" ("" when the entity has none), for its log line.
  void NoteGoneLoops(int count) { goneLoops_ = count, goneLoopsMost_ = count > goneLoopsMost_ ? count : goneLoopsMost_; }
  int goneLoops() const { return goneLoops_; }
  int goneLoopsMost() const { return goneLoopsMost_; }
  std::string LoopName(uint32_t entity) const {
    const size_t at = LoopAt(entity);
    return at < loops_.size() && loops_[at].entity == entity ? loopCues_[at].bank + "/" + loopCues_[at].cue : std::string();
  }
  void StopWorld();
  // The world's sounds off or on (the scripts' DisableWorldSounds / EnableWorldSounds: FAF's score screen switches
  // them off, a game's start on). Off: the ones playing stop, no new one starts, the entities' running sounds are
  // kept in mind and come back when it is on again and they can be heard. A session's end sets it on again.
  void SetWorldEnabled(bool on);
  bool worldEnabled() const { return worldOn_; }
  // The game's window is minimised: everything is silent and runs on (FA exe 0x8d1bc4..0x8d1c4a: each frame it asks
  // whether its window is minimised, IsIconic, and when that changes sets every sound engine's "Global" volume to 0 or
  // back, 0x4d8fc0. READ. A window only not in front goes on sounding.)
  void SetMinimized(bool minimized) { mixer_.SetMuted(minimized); }
  int worldPlayed() const { return worldPlayed_; }  // the world's sounds that were heard, loops counted when they start

  // The language of the voices (AudioSetLanguage): their banks are in /sounds/voice/<language>.
  void SetLanguage(const std::string& name);
  // The same asked from another thread than the one that plays (a session's first scripts run on the loading thread:
  // app/main.cpp): kept, and set by the next Update.
  void AskLanguage(const std::string& name);
  // Whether the game has voices in a language (the folder /sounds/voice/<language>).
  bool HasLanguage(const std::string& name) const;

  // Open the sound device and play; without it the sounds are mixed only when Mix is asked
  // (tests). False when there is no device.
  bool OpenDevice();
  // (ours) With no device open: the mixer run by the clock, its sound dropped (sound/device.h OpenSilentDevice). For
  // a live window that plays nothing aloud (no device to be had, --no-sound): its sounds still end when they would,
  // so the categories' limits do not fill up and scripts that wait for a sound's end go on (the review of
  // 2026-11-09, toolkit H2). A run without a window has neither: its tests move the sound on themselves.
  void RunWithoutDevice();
  // For tests: whether a device (or the clock in its place) runs, what it says of itself, and the end of it.
  bool HasDevice() const { return device_ != nullptr; }
  std::string DeviceState() const;
  void CloseDevice();
  Mixer& mixer() { return mixer_; }

  // For tests and the log: how many cues were played, and the last one's wave ("Interface#11").
  int played() const { return played_; }
  const std::string& lastWave() const { return lastWave_; }

  // --- (ours) the remastered sounds (sound/remastered.h) ---
  // Where their book is and where what is made goes; nothing is read before they are switched on.
  void SetRemasteredPlace(RemasteredSounds::Place place) { remasteredPlace_ = std::move(place); }
  // On or off, from any thread: the sounds that begin after the next Update. The first time their thread is started.
  void SetRemastered(bool on) { remasteredAsked_ = on; }
  bool remastered() const { return remasteredOn_; }
  RemasteredSounds* remasteredSounds() { return remastered_.get(); }  // (null: never switched on)

  // --- (ours) the echo of the place (sound/place.h) ---
  // Where the map's heights are had (asked whenever they are needed, on this thread; what it gives need not last).
  void SetGround(std::function<PlaceMap()> ground) { ground_ = std::move(ground); }
  const std::function<PlaceMap()>& ground() const { return ground_; }
  // On or off, from any thread: from the next Update.
  void SetPlace(bool on) { placeAsked_ = on; }
  bool place() const { return placeOn_; }
  PlaceMap Map() const { return ground_ ? ground_() : PlaceMap{}; }

  // --- the waves' bytes ---
  // A wave of a mapped bank is touched (its pages brought from the disk) the first time a cue plays
  // it: with touching on a thread on (a live window), on the sound system's own thread, the wave
  // ready to be mixed once its first part is in; off (the tests, without a window), there and then.
  void SetTouchOnThread(bool on) { touchOnThread_ = on; }
  bool touchOnThread() const { return touchOnThread_; }
  void WaitForTouches();  // (tests: until the thread has touched all it was given)
  // For tests and the log: the wave banks mapped and their files' megabytes, those streamed, those
  // read whole instead (a file that could not be mapped), the megabytes of waves touched on the
  // thread and on the calling thread, and the longest a cue's play took on the calling thread.
  struct BankStats {
    int mapped = 0, streamed = 0, readWhole = 0;
    double mappedMB = 0, readWholeMB = 0, touchedMB = 0, touchedHereMB = 0, longestPlayMs = 0;
  };
  BankStats bankStats() const;
  void StartTrace(const std::string& file);  // (MOHO64UI_SOUND_TRACE; user/sound_trace.h)
  void ResetLongestPlay() { longestPlayMs_ = 0; }

 private:
  // (tests) MOHO64UI_SOUND_TRACE: the calls from outside, written as they come (user/sound_trace.h); those this class makes
  // to its own functions are not (traceDepth_).
  struct Traced {
    Traced(SoundSystem* system, SoundCall::Kind kind) : s(system) {
      if (!s->trace_) return;
      on = s->traceDepth_ == 0;
      ++s->traceDepth_, counted = true;
      if (on) call.kind = kind;
    }
    ~Traced() {
      if (counted) --s->traceDepth_;
      if (on) WriteCall(s->trace_, call);
    }
    Traced(const Traced&) = delete;
    Traced& operator=(const Traced&) = delete;
    SoundSystem* s;
    bool on = false, counted = false;
    SoundCall call;
  };
  std::FILE* trace_ = nullptr;
  int traceDepth_ = 0;
  struct WaveBank {
    WaveBankInfo info;
    std::string hostPath;                         // streaming: the file it is read from
    std::shared_ptr<const MappedFile> file;       // else: the file, mapped (or read whole)
    std::map<int, std::shared_ptr<WaveData>> waves;  // those used so far (in memory ones)
    bool ok = false;
    bool voice = false;                           // of the voices' folder of the language
  };
  struct Bank {
    SoundBankInfo info;
    int firstCue = 0;  // its cues' numbers among all: this + CueDef::number (never given twice)
    bool ok = false;
    bool voice = false;
  };
  Bank* GetBank(const std::string& name);
  WaveBank* GetWaveBank(const std::string& name);
  Bank* LoadBank(const std::string& key, const std::string& path, bool quiet = false);
  WaveBank* LoadWaveBank(const std::string& key, const std::string& path, bool quiet = false);
  void LoadFolder(const std::string& folder);  // every bank of a folder (not of folders in it) not taken yet
  std::shared_ptr<WaveData> GetWave(WaveBank* bank, int index);
  void BringIn(const std::shared_ptr<MappedWave>& wave);  // its bytes, on the thread or here
  void StartRemastered();
  size_t TouchWave(MappedWave& wave);  // (its pages brought in; ready after its first part; bytes touched)
  void TouchLoop();
  struct Placed {  // a playing sound of the world
    float position[3] = {0, 0, 0};
    std::vector<uint32_t> curves;
  };
  // An entity's running sound. A big game has thousands, gone through every frame (UpdateWorld) and moved every beat:
  // so they lie side by side by rising entity, what is seldom read (LoopCue) in a list of its own beside them.
  struct Loop {
    uint32_t entity = 0;
    float position[3] = {0, 0, 0};
    int handle = 0;
    int hum = -1;  // 1: a working building's hum (the "ActiveLoops" categories), 0: not, -1: not looked up yet
  };
  struct CueRef {  // a cue found in its bank; good while banksTaken_ is what it was then
    Bank* bank = nullptr;
    const CueDef* cue = nullptr;
    int taken = -1;
    int Number() const { return bank->firstCue + cue->number; }
  };
  struct LoopCue {
    std::string bank, cue;
    CueRef ref;
  };
  size_t LoopAt(uint32_t entity) const {  // its place in loops_, or where it would come
    return static_cast<size_t>(std::lower_bound(loops_.begin(), loops_.end(), entity, [](const Loop& l, uint32_t e) { return l.entity < e; }) - loops_.begin());
  }
  int PlayCue(const std::string& bank, const std::string& cue, bool prepareOnly, const float* position, CueRef* ref = nullptr);
  // A world sound's loudness (decibels) and its share for each ear, from the listener's place.
  float Heard(const std::vector<uint32_t>& curves, const float position[3], float* left, float* right) const;
  void UpdateWorld();
  VoicePlace PlaceOf(const float position[3], bool runs) const;
  float SideOf(const float position[3]) const;  // -1 left of what is looked at .. 1 right
  bool MayStartLoop(const float position[3], float eyeDistance /* from the camera's eye to where it looks */) const;
  float ByCamera(const std::vector<uint32_t>& curves) const;
  void ApplyGains();
  void PopDuck(bool all);
  int CategoryOfCue(const std::string& bank, const std::string& cue);
  bool IsHumCategory(int category) const;
  int CategoryByName(const std::string& name) const;
  std::string Find(const std::string& file) const;
  void UpdateCategories();
  uint32_t Random();

  const Vfs* vfs_;
  std::vector<Category> categories_;
  std::vector<float> userVolume_;
  std::vector<bool> paused_;
  std::map<std::string, std::unique_ptr<Bank>> banks_;
  std::map<std::string, std::unique_ptr<WaveBank>> waveBanks_;
  int nextCue_ = 1;             // (Bank::firstCue of the next bank)
  std::vector<int> beatCues_;   // the cues played at a place since the last SetListener or Update
  std::vector<int> fullCues_;   // the cues found full while UpdateWorld goes through the running sounds
  std::map<int, std::vector<int>> handles_;  // a playing cue's voices
  uint64_t endedAt_ = 0;  // Mixer::Gone when handles_ was last gone through for cues that have ended
  std::vector<Mixer::Placing> placings_;  // (ApplyGains' own, kept for its memory)
  std::map<uint32_t, Curve> curves_;         // the global settings' curves, by offset
  std::map<int, Placed> placed_;             // the world's playing sounds, by handle
  std::map<int, std::vector<uint32_t>> byCamera_;  // sounds not placed that follow the camera's distance or the duck: those curves
  std::vector<Loop> loops_;                  // the entities' running sounds, by rising entity
  std::vector<LoopCue> loopCues_;            // what each of them plays (the same places)
  int banksTaken_ = 0;                       // counted up when sound banks are let go of (CueRef)
  float eye_[3] = {0, 0, 0}, focus_[3] = {0, 0, 0}, right_[3] = {1, 0, 0}, zoom_ = 100;
  float ear_[3] = {0, 0, 0};  // the listener's place, before its 4 are taken off (SetListener)
  // MOHO64UI_SOUND_RULES (docs/ui-switches.md), words in one text: "nolimits" plays every copy, as before the cues' own
  // limits and the once a beat; "listener" hears from straight above the place looked at (see at Heard); "hums" leaves
  // the hums as the game's files have them (see kHumTrim).
  bool limitsOn_ = true, listenerAbove_ = false, humsTrimmed_ = true;
  bool listening_ = false;  // SetListener was called: before that nothing of the world is heard
  // The duck (see Duck): its value now (0..1), its ramp (0 still, 1 going down, 2 coming back),
  // the seconds into the ramp, the ramp's length, how many ducking voices hold it, and those voices.
  float duck_ = 0, duckTime_ = 0, duckLength_ = 0.5f;
  int duckState_ = 0, duckCount_ = 0;
  std::vector<int> ducking_;
  int worldPlayed_ = 0;
  int goneLoops_ = 0, goneLoopsMost_ = 0;  // (NoteGoneLoops)
  bool worldOn_ = true;  // (SetWorldEnabled)
  std::map<std::string, bool> complained_;
  Mixer mixer_;
  std::unique_ptr<OutputDevice> device_;
  int nextHandle_ = 1;
  int played_ = 0;
  std::string lastWave_;
  const std::string* fromWave_ = nullptr;  // (PlayFrom's, while its PlayCue runs)
  double fromSeconds_ = 0;
  std::string language_ = "us";
  uint32_t seed_ = 0x2545f491u;

  RemasteredSounds::Place remasteredPlace_;
  std::atomic<bool> remasteredAsked_{false};
  bool remasteredOn_ = false;
  std::unique_ptr<RemasteredSounds> remastered_;

  std::function<PlaceMap()> ground_;
  std::atomic<bool> placeAsked_{false};
  bool placeOn_ = false;

  bool touchOnThread_ = false;
  bool voicesTaken_ = false;  // the voices' banks of language_ taken (SetLanguage)
  std::mutex askedLock_;      // (AskLanguage's)
  std::string asked_;
  bool languageAsked_ = false;
  double longestPlayMs_ = 0;
  int banksMapped_ = 0, banksStreamed_ = 0, banksReadWhole_ = 0;
  int64_t bytesMapped_ = 0, bytesReadWhole_ = 0, bytesTouchedHere_ = 0;
  std::atomic<int64_t> bytesTouched_{0};
  // The thread that touches the waves' pages (made at the first wave given), and its line of waves.
  std::thread toucher_;
  std::mutex touchMutex_;
  std::condition_variable touchWake_, touchDone_;
  std::deque<std::shared_ptr<MappedWave>> touchQueue_;
  bool touchQuit_ = false, touchBusy_ = false;
};

}  // namespace moho::ui::sound
