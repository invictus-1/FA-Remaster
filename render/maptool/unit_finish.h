// [unitpaint] The finish: a metal's fine look, laid on a unit, a part of it or a plate by values alone. Blotches, grain along each plate, pale
// worn edges where an edge stands out, grime where two surfaces meet, scratches; worked out from the place on the model, so it has no seams.
#pragma once
#include <string>

#include "../view.h"

namespace maptool {

struct UnitFace;

struct MetalFinish {
  int on = 0;  // 0 the whole unit, 1 the part (bone) its points are on, 2 the flat faces they are on
  float blotches = 1, hue = 1, grain = 1, chips = 1, width = 1, grime = 1, scratches = 1, shine = 1, relief = 1, sharpen = 1;  // each times the usual
  float scale = 1;  // of all its patterns
  int seed = 1;
  float steel[3] = {0.58f, 0.60f, 0.67f};  // where the paint is off
  float cast[3] = {-0.7f, -0.1f, 1.0f};    // which way the blotches' hue goes
  bool operator==(const MetalFinish&) const = default;
};
// Panel seams and rivets (unit_seams.h).
struct PanelSeams {
  int on = 0;                                         // as a finish's
  std::string pattern = "bricks", rivets = "edge";    // bricks, grid, rows, edge, none; edge, seams, both, none
  float row = 1, length = 1;                          // how far apart the rows and their joints are, times the usual
  float vary = 0.15f, skip = 0, slant = 0, turn = 0;  // how uneven; how many joints are left out; the joints' and the whole pattern's degrees
  float width = 1, dark = 1, relief = 1;
  float rivet = 1, pitch = 1, inset = 1;              // their size, how far apart, how far from the edge
  float least = 1;                                    // how small a face may be
  float scale = 1, seed = 1;
  bool operator==(const PanelSeams&) const = default;
};

// uef, cybran, aeon, seraphim. False: there is none of that name.
bool FinishPreset(const std::string& name, MetalFinish* finish);

struct FinishSpot {
  float tint[3] = {1, 1, 1};  // what is there, times this
  float bare = 0;             // how much of it is steel
  float rough = 0, metal = 0, cover = 0;
  render::Vec3 slope;
};
// At a place of the surface, model units. `unit`: the patterns' measure; `face`: the flat face it is on, or none.
FinishSpot FinishAt(const MetalFinish& f, const UnitFace* face, int number, render::Vec3 at, render::Vec3 normal, float texel, float unit, float roughness, float metal);

}  // namespace maptool
