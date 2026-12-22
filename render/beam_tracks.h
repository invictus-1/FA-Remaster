// The line a beam burns into the ground (2026-12-22, for the Colossus' laser: visuals' section 214 of
// visuals/renderer_reply_lod.md). A remastered beam blueprint with
//   Track = { Width = 1.1, Seconds = 5, Color = { x = 1, y = .55, z = .25 }, Brightness = 1 }
// leaves one wherever its end runs over ground (not water, not a unit): white-hot where the beam is, cooling to Color and a
// dull red within Seconds, and burnt dark for as long again, fading. Picture only: nothing of the game's reads it.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class BeamTracks {
 public:
  explicit BeamTracks(gfx::Device* device) : device_(device) {}
  struct Style {
    float width = 0;  // the whole line's, in world units (0: no track)
    float seconds = 5;
    float color[3] = {1, 0.55f, 0.25f};
    float brightness = 1;
  };
  // The ground's height, and the water's surface where there is water (far below the ground elsewhere). The world sets them;
  // without the first there are no tracks.
  std::function<float(float x, float z)> groundHeight;
  std::function<float(float x, float z)> waterHeight;

  // Beam `key`'s end is at `end` now. Called once a frame for each beam that has a style.
  void Touch(uint64_t key, const Style& style, Vec3 end, double now);
  void Update(double now);  // forgets what has faded
  void Clear() { strips_.clear(); live_.clear(); }
  void Prepare() { Ready(); }  // its pipeline made now, not when the first line is drawn (World's [prebuild])
  // Into the scene's pass, before the beams. `glow`: the modern look's brightness of what adds its light (Ribbons::glow).
  void Draw(const View& view, float glow, double now);
  bool Any() const { return !strips_.empty(); }

 private:
  struct Place {
    float x, z;
    double left;    // when the beam was last here
    float at;       // how far along the line
  };
  struct Strip {
    Style style;
    std::vector<Place> places;  // oldest first
    uint32_t seed = 0;
  };
  struct Live {
    uint64_t strip;
    uint64_t touched;  // the last Update it was touched after, and the time then
    double at;
  };
  struct Vertex {
    float position[3];
    float across[2];  // -1..1 across the line; 0..1 past an end of it
    float info[3];    // the age in Seconds, how far along (world units), the line's own number
    float color[4];   // rgb: Color, w: Brightness
  };
  bool Ready();
  gfx::Device* device_;
  gfx::Pipeline pipeline_;
  gfx::Buffer buffer_;
  bool tried_ = false;
  std::unordered_map<uint64_t, Strip> strips_;
  std::unordered_map<uint64_t, Live> live_;  // each beam's strip while it goes on
  uint64_t next_ = 1, updates_ = 0;
  double clock_ = 0, step_ = 0;  // the last Update's time, and how long after the one before
  std::vector<Vertex> vertices_;
};

}  // namespace render
