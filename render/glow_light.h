// [glowlight] The light of fire, shots, sparks and glowing smoke on what stands round them (World::glowLight; Chris,
// 2026-12-21: "lumen like lighting"), on every card. The big blasts, the shots and the beams have lamps of their own
// (lights.h); a burning wreck, sparks, an engine's flame had none and glowed over ground that stayed dark.
//    (Shields, build light and pings are drawn before the first look: they light nothing, as before.)
//  - What the effects added to the picture is measured: the picture before them and after them, a quarter of the size. Only what is
//    brighter than the sun could make any surface there counts (by day next to nothing, at night nearly all).
//  - Each such place sends its light to all sides as a glow of its size there does (its brightness times its area in the world).
//    Summed up over ever larger squares (seven pictures, each half the one before), so a surface finds what glows near it and far
//    from it in seven looks, with the way to it: no rays, no noise, nothing kept over the frames, so nothing trails.
//  - The surfaces read it the next frame (lighting.h, ModernLight), found by where a place was on that frame's screen. Where a
//    lamp lights the place already only what is missing is added.
// Nothing stands in its way (no shadows of its own), and what is off the screen sends nothing: it fades toward the picture's edge.
#pragma once
#include <utility>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class GlowLight {
 public:
  explicit GlowLight(gfx::Device* device) : device_(device) {}
  ~GlowLight();
  bool Make();  // its shaders, once; false, and why printed, when they cannot be made
  // At the frame's start, after ScreenLight::Bind: what the surfaces read (ViewConstants::screenLight.w: `room`); off: nothing.
  void Bind(ViewConstants* c, bool on, bool photo);
  void Rebind() const { device_->SetTexture(kGlowLightSlot, have_ ? out_ : gfx::Texture{}); }
  // Between passes. Before: the picture with everything solid and the water, before the effects. After: with the effects.
  void Before(const View& view, gfx::Texture colour);
  void After(const View& view, const Camera& camera, gfx::Texture colour, gfx::Texture depth);
  bool Begun() const { return begun_; }
  void Nothing() { have_ = begun_ = false; }  // a frame without effects: no light the next frame, and no work

  float strength = 1.0f;  // 1: as much as such a glow sends
  float lift = 1.5f;      // how high over the ground the glow is taken to hang (world units) ...
  float spread = 0.2f;    // ... and how much higher the farther it is from the place it lights (a share of the way)
  float daylight = 1;     // [glowroom] what the sun and the sky give now against the map's noon, no flash in it (SkyLight::daylight; the world sets it before Bind);
                          // below 0: the map's own light, no hour: as strong as at night (a bright map's bar takes it), `room` five times (the eye is not opened there)
  const Mat4* unjittered = nullptr;  // as ScreenLight::unjittered
  float most = 16;        // no place in the picture counts for brighter than this
  float room = 0.1f;      // [glowroom] how bright at most it makes a surface that has no other light (its luminance; at least 0.01; lighting.h); 1000: no such limit, as before 2026-12-27
  float dusk = 180;       // [glowroom] how much weaker by the daylight there is over a clear night's: 1 / (1 + dusk x that); 0: as strong as at night, as before 2026-12-27

  void SwapView(GlowLight& o) {  // [views] (as Clouds::SwapView)
    for (int k = 0; k < kLevels; ++k) std::swap(light_[k], o.light_[k]), std::swap(where_[k], o.where_[k]);
    std::swap(before_, o.before_), std::swap(out_, o.out_), std::swap(width_, o.width_), std::swap(height_, o.height_);
    std::swap(have_, o.have_), std::swap(begun_, o.begun_), std::swap(photo_, o.photo_), std::swap(lastViewProj_, o.lastViewProj_);
  }

 private:
  static constexpr int kLevels = 7;
  bool Size(int width, int height);
  gfx::Device* device_;
  gfx::Pipeline small_, glow_, halve_, lay_;
  gfx::Texture before_, light_[kLevels], where_[kLevels], out_;
  bool tried_ = false, have_ = false, begun_ = false, photo_ = false;
  int width_ = 0, height_ = 0;  // the scene's
  Mat4 lastViewProj_ = Mat4::Identity();
};

}  // namespace render
