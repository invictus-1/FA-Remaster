// The map tool's height brushes: strokes over a map's heights, kept as the differences of a MapOverlay (src/sim/map_overlay.h),
// never as heights, and never where the ground is protected.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/vfs.h"
#include "sim/map_overlay.h"

namespace maptool {

// For the brushes. How near a path is (its distance squared, 1e18 where it is further than `radius`) at every sample of the smallest
// rectangle of samples that holds all within the radius, row by row: `per` samples a world unit, the first one `off` of a sample from the
// map's corner, `across` x `down` of them. x0 > x1: none.
std::vector<float> AwayFromPath(const std::vector<std::pair<float, float>>& points, float radius, float per, float off, int across, int down, int* x0, int* z0, int* x1, int* z1);
// Four sizes of smooth noise on top of each other, about -1..1; ridged: 0..1, sharp crests with valleys between.
float Bumps(float x, float z, uint32_t seed, bool ridged);

class Sculpture {
 public:
  struct Rect {  // vertices, both ends in it; x0 > x1: none
    int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
    bool Empty() const { return x0 > x1 || z0 > z1; }
    int Across() const { return x1 - x0 + 1; }
  };
  struct Stroke {
    std::string tool;                              // one of Tools()
    std::vector<std::pair<float, float>> points;   // a path, world units; one point: a dab
    float radius = 20, hardness = 0.2f;            // hardness: the share of the radius with the full effect
    float amount = 3;                              // world units (raise, lower, noise, ridges)
    float share = 0.5f;                            // 0..1 of the way (smooth, flatten, restore)
    float height = 0;                              // world units (flatten)
    float grain = 10;                              // world units: the bumps' width, or how wide smooth looks
    float edge = 6;                                // world units over which it fades out toward protected ground
    int seed = 1;
  };
  struct Patch {  // what a stroke did, for undo and redo: differences before and after
    Rect rect;
    std::vector<int16_t> before, after;
    int changed = 0;         // vertices
    int refused = 0;         // vertices under the brush that are protected
    float up = 0, down = 0;  // the largest change either way, world units
    size_t Bytes() const { return (before.size() + after.size()) * sizeof(int16_t); }
  };

  static const std::vector<std::string>& Tools();  // raise, lower, smooth, flatten, noise, ridges, restore

  // The map's heights and what stands on it (its .scmap and its _save.lua, read as text). keep: see Protect.
  bool Open(const moho::Vfs& vfs, const std::string& scmap, const std::string& keep, std::string* why);
  // What no brush changes. walked: all ground units can stand on, the water and its shore, and all that stands on the map
  // (markers, units, props). places: the water and its shore, and what must stay level: units, mass and hydrocarbon (the
  // props go up and down with the ground). water: the water and its shore alone (the game lays the ground level under each building:
  // render/ground_lift.h). nothing.
  void Protect(const std::string& keep);
  const std::string& Kept() const { return keep_; }
  // Is a place (world units) walked ground ("walked": all that Protect keeps by it), or a base, mass or hydrocarbon ("places": without the water)?
  bool Keeps(const std::string& keep, float x, float z) const;
  float KeptShare() const;  // 0..1 of the vertices

  Patch Apply(const Stroke& stroke);
  void Put(const Patch& patch, bool after);
  // The heights with the differences (`ours`) or the map's own, row by row.
  std::vector<uint16_t> Heights(const Rect& rect, bool ours) const;
  Rect All() const { return {0, 0, overlay.width(), overlay.height()}; }
  // The smallest rectangle that holds every difference.
  Rect Changed() const;

  moho::MapOverlay overlay;

 private:
  size_t Index(int x, int z) const { return static_cast<size_t>(z) * static_cast<size_t>(overlay.width() + 1) + static_cast<size_t>(x); }
  std::vector<uint16_t> base_;
  std::vector<uint8_t> walked_, places_, water_, level_;  // (what each of the three keeps; level_: places_ without the water)
  std::vector<float> away_;  // world units from each vertex to the next protected one
  float scale_ = 1.0f / 128;
  std::string keep_;
};

}  // namespace maptool
