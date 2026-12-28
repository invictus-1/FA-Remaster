// [bedlight] The sun's light on the bed of shallow water, thrown by the waves that are really over it (World::bedLight;
// Chris, 2026-12-21: "push it further ... real"). Before, the bright net on the bed came from noise near
// the shore and on calm water, and from one place's slopes alone elsewhere (clear_water.h), so no line of it ever met another.
//
// Each frame a fine grid of rays is laid over the water round what the camera looks at: each point leans as the ocean's own
// waves lean there (ocean.h, its squares of slopes), the sun's ray is bent there by Snell's law and followed down to the
// map's own ground, and the grid is drawn where its points land, seen straight from above. A cell that lands on a smaller
// piece of ground than it had of water has its light packed into that: brightness = the cell's piece of water / its piece of
// ground, and where folds of the grid lie over each other their light adds up. So the lines gather, split and run as the
// waves over them do, sharp where the depth is about right for the waves to focus, and the bed between them is darker by as
// much: on average 1. The water's shader reads it at the place on the bed that a pixel shows (water.cpp, BED_LIGHT).
//
// Nothing of it is kept from frame to frame but the step its size is on. Off: nothing is made, and the water's shader is built without it.
#pragma once
#include "camera.h"
#include "gfx.h"
#include "view.h"

namespace render {

class BedLight {
 public:
  explicit BedLight(gfx::Device* device) : device_(device) {}
  // What it draws with, made ahead (World::PrepareAhead; the first call alone does anything): a game first comes near enough in play.
  void Prepare() { Make(); }
  // [oceansoft] (World, each frame: Water::StandsIn) while its pipeline is not made yet the bed keeps its light without the net.
  bool unwaited = false;
  // The picture for this frame (a pass of its own: before the scene's). `slopes`, `lengths`: the ocean's three squares.
  // False: it cannot be made.
  // Nothing is drawn, and false said, where the net would be finer than a pixel (kGone) or no light falls to throw it.
  bool Draw(const View& view, const Camera& camera, const gfx::Texture slopes[3], const float lengths[3], gfx::Texture heights, float heightUnit,
            float level, float mapWidth, float mapHeight);
  gfx::Texture Picture() const { return picture_; }
  const float* Area() const { return area_; }  // x, z of its corner, 1 / its side, a texel's size

  float bend = 2.2f;   // the waves' lean times this for the rays: the ripples finer than the ocean's squares focus the light too
  float reach = 2.4f;  // its side by the camera's distance

  static constexpr float kWhole = 170, kGone = 240;  // camera distances: the net whole up to here, gone from there on
  static constexpr int kSize = 1024;   // its texels a side
  static constexpr int kPatch = 64;    // the grid in patches of so many cells a side ..
  static constexpr int kPatches = 6;   // .. and so many patches a side

 private:
  bool Make();
  gfx::Device* device_;
  gfx::Pipeline pipeline_;
  gfx::Buffer vertices_, indices_;
  gfx::Texture picture_;
  bool tried_ = false;
  float shown_ = 0;
  float area_[4] = {0, 0, 0, 0};
  int step_ = 0;  // its size: 2 ^ (step_ / 12) of camera distance
};

}  // namespace render
