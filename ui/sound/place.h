// (ours) Sound that fits the place (the Sound tab's Echo of the Place, docs/ui-options-layout.md; Chris, 2026-12-21): a shot rolls
// back off the mountains of a valley, dies away over open land, and the world is dull while the camera is under water.
//
// Two parts. MeasurePlace: rays over the map's heights from a place say how high and how far its walls are. PlaceMixer: the
// mixer's part for the world's sounds. Each comes back from its nearest walls (its taps: the way sound - wall - listener as a
// delay, its side, duller from afar), and all share one reverb whose length and loudness follow the listener's place. Under water
// what is heard goes through a low-pass. The interface's sounds, the voices and the music never come here.
// Whatever changes with the place is ramped, and an echo once sent on its way plays out: nothing clicks. A picture of the
// heights is read, the interface's own copy; nothing goes to the simulation.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace moho::ui::sound {

// The map's heights as the interface holds them ((width + 1) x (height + 1) samples; raw null: no map).
struct PlaceMap {
  const uint16_t* raw = nullptr;
  int width = 0, height = 0;
  float scale = 0;
  bool hasWater = false;
  float water = 0;
};
float GroundAt(const PlaceMap& map, float x, float z);  // (the nearest sample; past the edge, the edge's)
// Whether a place lies under water, 0..1: whole from half a unit below the surface on.
float UnderWater(const PlaceMap& map, const float position[3]);

struct PlaceEcho {
  struct Wall {
    float position[3] = {0, 0, 0};
    float size = 0;  // 0..1, by how steeply it rises over the place and how high
    float distance = 0;
  };
  std::array<Wall, 3> walls;  // the strongest, each in another direction
  int count = 0;
  float closed = 0;  // 0 open land .. 1 walls all round
  float sea = 0;     // the share of what lies round it that is water
};
PlaceEcho MeasurePlace(const PlaceMap& map, const float position[3]);

// What the mixer is told of one voice.
struct VoicePlace {
  struct Tap {
    int delay = 0;  // frames
    float left = 0, right = 0;
    bool distant = false;  // (into the duller ring)
  };
  std::array<Tap, 3> taps;
  int count = 0;
  float room = 0;   // how much of it goes into the reverb
  float under = 0;  // its place is under water (0..1)
};
// The echoes of a sound made at `source`, heard from `eye`; `side` gives a place's share of right (-1..1) as the voice's own.
VoicePlace EchoesOf(const PlaceEcho& place, const float source[3], const float eye[3], const std::function<float(const float[3])>& side);
// What it is told of the listener's place.
struct Room {
  float level = 0, seconds = 0.7f, tone = 3000;  // the reverb: how loud, how long until 60 dB less, where it grows dull (Hz)
  float under = 0;                               // the listener is under water (0..1)
};
Room RoomOf(const PlaceEcho& place, float under);

class PlaceMixer {
 public:
  static const int kMost = 4096;  // frames at a time
  PlaceMixer();
  void SetRoom(const Room& room) { target_ = room; }
  void SetOn(bool on) { on_ = on; }
  // What is still on its way fades out over a tenth of a second (all sounds stopped, a game left).
  void Hush() { hush_ = !empty_; }
  // False once it is off and has faded out: the mixer's old way holds.
  bool Active() const { return on_ || level_ > 0; }
  void Begin(int frames);
  // A voice's sound (stereo, as placed between the ears), the frames `from`..`to` of this piece. `roomNow`, `underNow`: the
  // voice's, moved on to what `place` says over the piece.
  void Add(const float* voice, int from, int to, const VoicePlace& place, float* roomNow, float* underNow);
  void Finish(float* sum, int frames);
  double seconds() const { return room_.seconds; }

 private:
  struct LowPass {  // two poles
    float b0 = 0, b1 = 0, a1 = 0, a2 = 0;
    float s1[2] = {0, 0}, s2[2] = {0, 0};
    void Set(float hz);
    float operator()(int ear, float x) {
      const float y = b0 * x + s1[ear];
      s1[ear] = b1 * x - a1 * y + s2[ear];
      s2[ear] = b0 * x - a2 * y;
      return y;
    }
  };
  struct Line {
    std::vector<float> ring;
    size_t at = 0;
    float dull = 0, gain = 1;
  };
  void SetLines();
  void Clear();
  std::vector<float> world_, water_, send_;  // this piece's: in the air, under water (stereo), what goes into the reverb
  std::array<std::vector<float>, 2> echo_;   // what is on its way back (stereo rings): from near, from far
  size_t at_ = 0;                            // the rings' now
  std::array<LowPass, 2> echoTone_;
  LowPass deep_, muffled_;  // the listener under water; a sound under water heard from above
  std::array<Line, 8> lines_;
  std::array<Line, 2> smear_;
  Room room_, target_;
  std::array<float, 8> dulled_{};
  bool on_ = false, hush_ = false;
  float level_ = 0;    // of all that is added here: up and down over a tenth of a second
  int64_t quiet_ = 0;  // frames since anything came in
  bool empty_ = true;  // nothing in the rings and lines
};

}  // namespace moho::ui::sound
