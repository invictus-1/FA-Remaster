// [shipwaves] The waves ships draw after them (Chris, 2026-12-16: "Ship motion and wakes"), with a height of their own:
// Ripples::shipWaves, viewer --ship-waves. The ripples' field (ripples.h) runs all its waves at one speed and lets them die
// within a second, so that a ship leaves a short cone and no wake. Here long waves outrun short ones as they do on deep
// water: the V behind a ship, the feathered crests of its arms, their curve after a turn and how they run through each other
// all come of that alone, for a hull of any size and speed; nothing of it is drawn by hand or kept as a picture.
//
// A square of 512 x 512 heights round what the camera looks at, moved on 30 times a second of the game's clock (and shown
// between two steps, so that it runs smoothly at any frame rate): the surface is pulled back toward level by its own height
// seen through 13 x 13 weights whose answer to a wave is its wave number, which is deep water's law (the weights are fitted
// by _scratch's kernel.py to that alone). What drives it are the hulls: each presses its own shape into the water as it goes.
// Where the crests stand too steep they break: foam, left where it was made, as is the water a hull has churned.
// Laid over the ripples' surface (Combine), so that the water reads both as one. In the picture alone.
#pragma once
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"

namespace render {

class ShipWaves {
 public:
  struct Hull {
    uint32_t id = 0;
    float x = 0, z = 0, forwardX = 0, forwardZ = 1, halfLength = 1, halfBeam = 0.3f;
    bool operator==(const Hull&) const = default;  // (the units' work's check)
  };
  explicit ShipWaves(gfx::Device* device) : device_(device) {}
  ~ShipWaves();
  void Clear();
  // (each frame, at its start: the clock in seconds, the hulls listed anew)
  void Begin(double clock);
  void AddHull(const Hull& hull) { hulls_.push_back(hull); }
  // (waves are there, or may still be: a hull near what `camera` shows, or one there lately)
  bool Live(const Camera& camera) const { return Near(camera) || clock_ - last_ < 12; }
  // Makes the pipelines and the targets, the first time; false: they cannot be made.
  bool Ready(int side);
  bool Usable() const { return made_ || !tried_; }
  struct Ground {
    gfx::Texture heights;
    float unit = 0, level = 0, wide = 0, tall = 0;
  };
  // Moves the field on and lays it over the ripples' `surface` (its side in cells, its first cell's corner, a cell's size):
  // the two as one in Shown. False: not there, or nothing in it.
  bool Update(const Camera& camera, const Ground& ground, gfx::Texture surface, int side, const float* area);
  gfx::Texture Shown() const { return both_; }
  // How far (x, z) lies inside the square as it was drawn last, world units (below 0: outside).
  float Within(float x, float z) const {
    const float x0 = static_cast<float>(originX_) * cell_, z0 = static_cast<float>(originZ_) * cell_, wide = kCells * cell_;
    return std::min({x - x0, z - z0, x0 + wide - x, z0 + wide - z});
  }
  std::vector<Hull>& Hulls() { return hulls_; }

  float gravity = 28;    // (how long the waves of a speed are: 2 pi v^2 / gravity world units)
  float halfLife = 2.6f;  // seconds after which a wave is half as high
  float draught = 0.14f;  // how deep a hull presses the water, a share of its beam (and 0.11 for each)

  static constexpr int kCells = 512, kMostHulls = 32;

 private:
  bool Near(const Camera& camera) const;
  gfx::Device* device_;
  gfx::Pipeline step_, slopes_, combine_;
  bool tried_ = false, made_ = false;
  gfx::Texture now_[2], before_[2], foam_[2], slope_, both_;
  int cur_ = 0;
  bool fresh_ = true;
  double clock_ = 0, stepped_ = -1, last_ = -1e9, hullsAt_ = -1;
  int due_ = 0;
  int originX_ = 0, originZ_ = 0;
  float cell_ = 0;
  std::vector<Hull> hulls_;
  struct Seen {
    Hull hull;                            // as listed last
    float stepX = 0, stepZ = 0;           // its place at the last step
    float speed = 0, press = 0, goal = 0;  // press: how much of its weight the water feels, 0..1: it comes and goes within a second
    double clock = 0;                     // when it was listed last
  };
  std::unordered_map<uint32_t, Seen> seen_;
};

}  // namespace render
