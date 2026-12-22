// [screenlight] Bounce light without ray tracing (World::screenLight; Chris, 2026-12-21: "lumen like lighting"): the light
// that what is on the screen throws onto what stands near it, gathered from the picture itself, for every card.
//  - After everything solid is drawn (and before the water): the picture and its depth at half the size; round each pixel the
//    depth is walked along a few directions, and each place met there brings its light through the part of the sky it hides
//    that nothing nearer had hidden (32 sectors of a half circle kept as bits: Therrien, Levesque, Gilet, "Screen Space Indirect
//    Lighting with Visibility Bitmask", 2023; written here from the paper). What is met has a thickness, so light passes behind
//    a post or a barrel.
//  - Smoothed over its neighbours and gathered over the frames, found by where a place was the frame before.
//  - The surfaces read it the NEXT frame (lighting.h, ModernLight: ScreenLightAt) and lay it on by their own colour, so it is
//    in the picture this gathers from then: light bounces on, each time weaker.
// From above nearly all that can light a base is on the screen, which suits a game like this one; what is off the screen or
// hidden brings nothing. Beside the ray-traced probes (bounce.h) it is off: they know more.
#pragma once
#include <cstdint>
#include <string>
#include <utility>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class ScreenLight {
 public:
  explicit ScreenLight(gfx::Device* device) : device_(device) {}
  ~ScreenLight();
  bool Make();  // its shaders, once; false, and why printed, when they cannot be made
  // At the frame's start: what the surfaces read (the light of the frame before; ViewConstants::screenLight); off: nothing.
  // `photo`: a photo's frame: nothing of the window's light in it, nor of its in the window's.
  void Bind(ViewConstants* c, bool on, bool photo);
  // Between passes, everything solid drawn: `colour` the picture so far (one sample a pixel), `depth` the scene's.
  void Build(const View& view, const Camera& camera, gfx::Texture colour, gfx::Texture depth);
  void Restart() { have_ = false; }
  gfx::Texture Picture() const { return have_ ? out_[now_] : gfx::Texture{}; }

  float strength = 1.0f;   // 1: as much as the surfaces there send
  float reach = 16;        // how far a place looks (world units)
  float thickness = 1.2f;  // how thick what stands in the way is taken to be (world units)
  int slices = 2;          // directions a pixel walks a frame (each to both sides) ...
  int steps = 8;           // ... and steps along each
  float keep = 0.92f;      // what a pixel keeps of the frame before
  const Mat4* unjittered = nullptr;  // as Air::unjittered: the view without the temporal upscaler's jitter (null: no such upscaler)
  float frameShare = 1;    // [cloudkeep] this frame's length in 60ths of a second, at most 1

  void SwapView(ScreenLight& o) {  // [views] (as Clouds::SwapView)
    std::swap(small_, o.small_), std::swap(facing_, o.facing_), std::swap(raw_, o.raw_), std::swap(out_, o.out_);
    std::swap(width_, o.width_), std::swap(height_, o.height_), std::swap(now_, o.now_), std::swap(have_, o.have_), std::swap(frame_, o.frame_);
    std::swap(lastViewProj_, o.lastViewProj_), std::swap(photo_, o.photo_);
  }

 private:
  bool Size(int width, int height);
  gfx::Device* device_;
  gfx::Pipeline shrink_, gather_, settle_;
  gfx::Texture small_, facing_, raw_, out_[2];
  bool tried_ = false, have_ = false, photo_ = false;
  int width_ = 0, height_ = 0, now_ = 0;
  uint32_t frame_ = 0;
  Mat4 lastViewProj_ = Mat4::Identity();
};

}  // namespace render
