// [deepclouds] The volumetric clouds drawn deeper (Clouds::deep, World::deepClouds; Chris, 2026-12-21: "upgrade our clouds /
// atmosphere"): a march of its own in place of the clouds' and of the zoom's through them, over the same clouds. Where they
// are, how high they heap, a storm's cells and a nuke's ring are clouds.cpp's (its Cloud), and so are the shadows on the
// ground, which stay as they were. New is how a cloud is seen:
//  - its outer parts eaten by a noise volume of their own (128 cubed, read at two sizes: billows above, drawn-out wisps
//    underneath), its heart dense, so that it has an outline and not a haze;
//  - long steps through empty air, short ones in a cloud, both longer the farther off;
//  - a volume over the land round the camera that keeps how much cloud lies between each place and the sun, and between it
//    and the sky above (a part of it made anew each frame): a step reads it once for the far part of the way and walks only
//    the first 45 units toward the light itself;
//  - light scattered again and again inside a cloud, as a few octaves of the once scattered, each weaker, reaching deeper and
//    going less straight on (after Wrenninge et al., "Oz: The Great and Volumetric", 2013); the sky's by what lies overhead,
//    and what the ground throws up from below;
//  - thin high cloud (cirrus) behind them;
//  - marched at half the picture's width and height, each frame at another of the four pixels, and gathered over the frames
//    at the picture's own size, found by where the clouds are.
// The noise shaping follows what A. Schneider has published of "Nubis" (SIGGRAPH Advances, 2015 to 2023) in idea; the code and
// the numbers are this renderer's own.
#pragma once
#include <cstdint>
#include <string>
#include <utility>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class DeepClouds {
 public:
  explicit DeepClouds(gfx::Device* device) : device_(device) {}
  ~DeepClouds();
  // `noiseSource`, `cloudsSource`: the clouds' two shader texts (clouds.cpp; the second with RING, the view's block before it).
  // Once; false, and why printed, when they cannot be made.
  bool Make(const std::string& noiseSource, const std::string& cloudsSource);

  // What the march needs of the clouds for a frame (Clouds::Build).
  struct Frame {
    const void* clouds = nullptr;  // the clouds' constants (b1), whole
    uint32_t cloudsSize = 0;
    gfx::Texture shape, detail, cover, depth;
    float base = 0, thick = 1;     // the layer as it is this frame
    float at[2] = {};              // the coverage picture's middle
    float keep = 0;                // how much of the frame before is kept (0: nothing)
    bool zoomed = false;           // the eye near, in or above the layer
    float erode = 0, keepDensity = 1, partErode = 0, partKeep = 1, partFrom = 1, partTo = 2, near = 1;  // (Clouds::Zoom's)
    float left = 1, up = 0;        // the eye coming up to the layer: how much of their whole picture is left, how far up it is
    float storm = 0;
    float cover01 = 0;             // how much of the sky the clouds cover (the high thin ones go by it)
    Mat4 lastViewProj;
    Vec3 lastEye;
    uint32_t frame = 0;
    bool restart = false;          // the light volume made whole
    bool steadyZoom = true;        // [cloudsmear] (Clouds::steadyZoom)
  };
  bool Build(const View& view, const Camera& camera, const Frame& f);
  gfx::Texture Picture() const { return out_[now_]; }
  gfx::Texture PictureBefore() const { return hadLast_ ? out_[1 - now_] : gfx::Texture{}; }  // [cloudsmear] (the frame before's; none: this is the first at its size)

  // The look, changeable between frames.
  int shrink = 2;            // the march at the picture's size / this (1 to 4; a modest card's step: 3 or 4)
  int steps = 160;           // the most steps of a ray (few rays ever take them all: `shrink` is what makes it cheaper)
  float sigma = 0.24f;       // light taken by a world unit of full cloud
  float big = 92, small = 23;  // the two sizes the outer parts are eaten at (the noise repeats every so many units)
  float eat = 0.78f;         // how deep
  float crisp = 2.6f;        // how fast a cloud gets dense inward from its outline
  float sun = 1.1f;          // the falling light's share
  float sky = 0.7f;          // the sky's
  float cirrus = 0.5f;       // the high thin cloud (0 none)
  float haze = 9000;         // far clouds go over into the sky behind them: by a third of them is left in this many units
  float bend = 90;           // how far their outlines are bent, world units (the coverage's own are square)
  float dome = 0.5f;         // how much a cloud narrows upward: thick ones heap up high, edges stay low (0: slabs)
  bool Set(const std::string& list, std::string* why);  // "name=value,..." (the viewer's --clouds-deep-look)

  void SwapView(DeepClouds& o) {  // [views] (as Clouds::SwapView)
    std::swap(raw_, o.raw_), std::swap(rawAt_, o.rawAt_), std::swap(out_, o.out_), std::swap(outAt_, o.outAt_);
    std::swap(light_, o.light_), std::swap(width_, o.width_), std::swap(height_, o.height_), std::swap(by_, o.by_), std::swap(now_, o.now_);
    std::swap(lightFrom_, o.lightFrom_), std::swap(lightLayer_, o.lightLayer_), std::swap(lightFor_, o.lightFor_), std::swap(lightAt_, o.lightAt_), std::swap(haveLight_, o.haveLight_), std::swap(haveLast_, o.haveLast_);
  }

 private:
  bool Size(int width, int height);
  gfx::Device* device_;
  gfx::Pipeline noiseMake_, lightMake_, march_, gather_;
  gfx::Texture fine_, light_, raw_, rawAt_, out_[2], outAt_[2];
  bool tried_ = false, noiseMade_ = false, haveLight_ = false, haveLast_ = false, hadLast_ = false;
  int width_ = 0, height_ = 0, by_ = 0, now_ = 0;
  int lightFrom_[2] = {};
  float lightLayer_[2] = {};
  uint32_t lightAt_ = 0;  // the frame the volume was last kept up in
  float lightFor_[3] = {};  // the direction the light in the volume came from, as of the last frame
};

}  // namespace render
