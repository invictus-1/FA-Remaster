// A ball of plasma on a unit's bone (Chris, 2026-12-22, of the Seraphim T3 generator: "like a mini sun but white ... like its
// moving around stuff floating in and out of it"): a round surface that boils, worked out for each pixel in place of the
// model's own ball. Granules well up, join and sink on larger, slower ones, by a noise in space (no texture, so no seam);
// darker toward the rim, as the sun is; a thin glow round its outline that breathes with it. It is asked for in a
// file of its own beside a remastered unit's meshes, <ID>_plasma.bp, and casts no light of its own:
//   Plasma { Bone = 'Orb', Radius = 0.69, Color = { 1, 1, 1 }, Edge = { 0.72, 0.84, 1 }, Strength = 1, Speed = 1 }
// (Position = { x, y, z }, the mesh's own coordinates at rest, where its middle is not the bone's.)
// Radius is in world units. Strength is the mean light of its face (what the pattern takes in one place it gives in another).
// It is drawn once the solid scene and the water are done, tested against their depth, so the model's ball stays under it
// (that ball's shadow and mirror image stay too) and what stands before it hides it.
#pragma once

#include <vector>

#include "gfx.h"
#include "view.h"

namespace render {

class PlasmaBalls {
 public:
  explicit PlasmaBalls(gfx::Device* device) : device_(device) {}
  struct Ball {
    Vec3 at;               // its middle, world
    float radius = 1;      // world units
    Vec3 color, edge;      // linear: its hot places, the lanes between
    float strength = 1, speed = 1;
    float turn = 0;        // its own beat (two generators side by side do not boil alike)
  };
  void Begin() { balls_.clear(); }
  void Add(const Ball& ball) { balls_.push_back(ball); }
  bool Any() const { return !balls_.empty(); }
  // Its shader, made as a map opens (not at the first ball in play). Where it cannot be made the models' own balls stay as
  // they are (said once).
  void Prepare();
  // Into a pass on the scene's colour and depth.
  void Draw(const View& view);

  int drawn = 0;

 private:
  gfx::Device* device_;
  gfx::Pipeline pipeline_;
  int state_ = 0;  // 0 not tried, 1 made, -1 cannot be
  std::vector<Ball> balls_;
};

}  // namespace render
