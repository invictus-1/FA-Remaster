// [softbounce] What stands on the ground round the camera seen from straight above, as a picture of depth: how high the
// units, the buildings and the scenery reach over each place. For the bounce light on cards without ray tracing (bounce.h,
// BounceLight::Init with `soft`): its rays walk over the ground's heights and through what stands there. Drawn with the
// models' shadow pass, looking down, every few frames only (`every`), or at once when the camera has gone too far.
#pragma once
#include <cstdint>

#include "gfx.h"
#include "view.h"

namespace render {

class AboveMap {
 public:
  explicit AboveMap(gfx::Device* device) : device_(device) {}
  ~AboveMap() {
    if (map_) device_->Destroy(map_);
  }
  // This frame's place: round (x, z), `half` world units to each side at least; `ceiling`: nothing asked for reaches higher.
  // False when there is no picture for it.
  bool Place(const View& view, float x, float z, float half, float ceiling);
  bool Draws() const { return draws_; }  // whether this frame draws it
  const View& Looking() const { return view_; }
  // Before it is drawn: the frame's constants as they are by then (the looks, the wind, the rain are told after Place).
  void Refresh(const View& view);
  gfx::PassDesc Pass() const {
    gfx::PassDesc p;
    p.depth = map_;
    return p;
  }
  void Drawn() { draws_ = false, have_ = true, age_ = 0; }
  void Forget() { have_ = false; }  // (another map, or its ground changed)
  gfx::Texture Map() const { return map_; }
  // As drawn: its corner (least x, z), its side, the height it looks from, and how deep it looks (depth 1 there, 0 at the end)
  float cornerX = 0, cornerZ = 0, side = 1, from = 0, depth = 1;

  static constexpr int kSize = 512;
  int every = 8;

 private:
  gfx::Device* device_;
  gfx::Texture map_;
  View view_;
  bool draws_ = false, have_ = false;
  int age_ = 0;
};

}  // namespace render
