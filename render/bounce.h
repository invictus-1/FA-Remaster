// Bounce light (the lighting upgrade's ray tracing, docs/render-lighting.md step 4; World::bounceLight, viewer
// --bounce): the light the ground, the hills and what stands on them throw back, from probes over the ground round
// the camera that rays update a little every frame (after DDGI: Majercik et al., "Dynamic Diffuse Global
// Illumination with Ray-Traced Irradiance Fields", 2019, shaped for a game seen from above).
//  - The probes: a grid of 32 x 32 columns `spacing` apart round the camera's target, moved in whole columns as it
//    goes (a column that comes in is started afresh, the others keep what they had), and in each column four
//    probes at `layers` heights over the ground under it: the probes follow the ground.
//  - Every frame each probe casts 64 rays (evenly round, turned anew each frame) through the ray tracing scene
//    (ray_scene.h). What a ray meets is lit by the sun (a ray toward it says whether it reaches) and by the probes'
//    own light of the frame before, so light bounces again and again over frames; a ray that meets nothing brings
//    the sky's light.
//  - Each probe keeps the light coming in from every side (an octahedral map, 6 x 6 with a border of one, RGBA16F)
//    and how far it sees that way (the mean distance and its square, 14 x 14 with a border, RG16F), each blended
//    with what it held (`keep`), and a probe that sees a wall closer than a place does not light that place. A ray
//    that meets the back of something (not a leaf) brings no light; a probe more than a quarter of whose rays do is
//    inside something (a rock, a building) and the places round it all but pass it over.
// Every lit surface of the modern look reads the eight probes round it (view.h, BounceAt) in place of the sky's
// fitted light, which stays outside the grid. Where the device has no ray tracing nothing of it runs.
#pragma once
#include <utility>  // [views] (std::swap)
#include <cstdint>
#include <functional>
#include <string>

#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class RayScene;

class BounceLight {
 public:
  explicit BounceLight(gfx::Device* device) : device_(device) {}
  ~BounceLight();
  // `soft`: [softbounce] its rays without ray tracing, over heights (bounce.cpp, kSoftTrace). Again with the other: made anew.
  bool Init(std::string* error, bool soft = false);
  bool Soft() const { return soft_; }
  void Restart() { cut_ = 4; }  // a cut: nothing kept of the light so far (four frames: the soft probes take turns)
  // [softbounce] What the soft rays walk over: the picture from above (above_map.h) and the ground's heights.
  struct SoftScene {
    gfx::Texture above, heights;
    float width = 1, height = 1;  // the map's
    float numbers[8] = {};        // the shader's SoftScene (bounce.cpp)
  };
  // At the frame's start: the grid round `target` at a spacing for a camera `distance` away (with `followZoom`), the
  // ground's heights under its columns (`groundHeight` at a place x, z), and the view's values that say where the
  // probes are (ViewConstants::bounce, bounceLayers).
  void Place(Vec3 target, float distance, const std::function<float(float, float)>& groundHeight, ViewConstants* constants);
  // Between passes, the ray tracing scene built: the probes' rays, then their light and sight blended in.
  void Update(const View& view, RayScene& rays, gfx::Texture groundNormals, gfx::Texture groundColours, gfx::Texture mapSky, const SoftScene* soft = nullptr);
  // The probes' pictures where every shader reads them (view.h: kBounceLightSlot, kBounceSightSlot, kBounceColumnsSlot).
  void Bind();

  static constexpr int kColumns = 32, kLayers = 4, kRays = 64;
  float spacing = 8;                       // world units between columns (with followZoom: Place's choice)
  // The spacing follows the zoom: 4, 8, 16 or 32 world units for a camera nearer than 30, 60, 120 or farther (each
  // step taken a fifth past its line, so the grid does not flicker between two); the grid covers 32 of them.
  bool followZoom = true;
  float layers[kLayers] = {1.5f, 5, 12, 26};  // the probes' heights over the ground
  float keep = 0.97f;                      // what a probe keeps of what it held each frame
  float frameShare = 1;                    // [cloudkeep] this frame's length in 60ths of a second, at most 1 (Clouds::frameShare)
  float reach = 300;                       // how far a ray looks (world units)

  // [views] What it keeps for one view (its pictures at that view's size, what it keeps of the frames before) swapped
  // with another's, so each of a picture's views has its own (views.h, ViewSide); its pipelines and settings stay.
  void SwapView(BounceLight& o) {
    std::swap(trace_, o.trace_), std::swap(light_, o.light_), std::swap(sight_, o.sight_), std::swap(lightBorder_, o.lightBorder_);
    std::swap(sightBorder_, o.sightBorder_), std::swap(keep_, o.keep_), std::swap(rays_, o.rays_);
    std::swap(lightAtlas_, o.lightAtlas_), std::swap(sightAtlas_, o.sightAtlas_), std::swap(columns_, o.columns_);
    std::swap(identities_, o.identities_), std::swap(heights_, o.heights_), std::swap(firstX_, o.firstX_);
    std::swap(firstZ_, o.firstZ_), std::swap(level_, o.level_), std::swap(frame_, o.frame_), std::swap(placed_, o.placed_);
    std::swap(spacing, o.spacing), std::swap(soft_, o.soft_), std::swap(cut_, o.cut_);
  }
 private:
  gfx::Device* device_;
  gfx::Pipeline trace_, light_, sight_, lightBorder_, sightBorder_, keep_;
  gfx::Texture rays_, lightAtlas_, sightAtlas_, columns_, identities_;
  float heights_[kColumns * kColumns] = {};
  int firstX_ = 0, firstZ_ = 0;
  int level_ = 1;  // (followZoom: the spacing's step, 0 .. 3)
  uint32_t frame_ = 0;
  bool placed_ = false, soft_ = false;
  int cut_ = 0;
};

}  // namespace render
