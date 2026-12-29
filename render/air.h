// Light in the air (the modern look's volumetric fog; docs/render-lighting.md, step 1). A volume laid
// over the view: the picture's width and height in cells (160 across), and its depth in cells spaced
// by the log of the distance from the eye. Each frame compute shaders fill it:
//  - Gather: for each cell, how thick the air is there (the haze, the mist on low ground, a little dust
//    always) and the light it throws toward the eye: the sun through its shadow maps and the clouds'
//    shadow, the sky from all sides, the lamps from the light grid through their shadow maps. Each
//    frame takes its sample at another depth inside the cell and blends with what the cell held last
//    frame (read where the cell's middle was then), so the volume settles smoothly.
//  - Sum: along each column from the eye outward, the light gathered and what still comes through.
// (airfix) Both only above the ground: a cell gathers over its stretch above it, and a column sums nothing past where
// it meets it, which goes into the summed volume's last layer; AirAt takes the cell a place lies in only as far as the
// place, by how the mist is spread over it (thickest low down). Before, the cells under the ground held the thickest
// mist and the cell's share of the distance was taken: rings of fog round the eye, one to a cell.
// Every surface's shader then sees what is behind the air through it (view.h, AirAt, ThroughAirTo),
// in place of the haze and mist formulas; so do particles, trails and the water. The lamps' beams
// show in it with their shadows: the billboards of shafts.h are left out while it is on.
#pragma once
#include <algorithm>
#include <utility>  // [views] (std::swap)
#include <cstdint>
#include <string>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

class Lights;

class Air {
 public:
  explicit Air(gfx::Device* device) : device_(device) {}
  ~Air();
  bool Init(std::string* error);

  // Fills this frame's volume and says where it is in `view` (its constants' `air`). After the shadow
  // maps are drawn and the lights built (Lights::Build), before the scene's passes: it dispatches, so
  // it lies between passes. When off it only clears the view's `air`.
  // `floor`: the height the haze and dust thin above (the map's usual ground).
  void Build(View* view, const Camera& camera, gfx::Texture sunShadows, gfx::Texture lampShadows, Lights* lights, bool on, float floor);
  // In place of Build for a frame drawn for something else (World::sidePicture): none this frame, and what
  // it holds of the frames before is kept for the next Build.
  void Skip(View* view);
  // (airfix) A weather cut (World::weatherCut): the next Build keeps nothing of the frames before, so a sudden change of the
  // moment or the weather shows at once (half a second at its usual `keep` otherwise).
  void Restart() { haveLast_ = false; }
  // The summed volume, for the scene's shaders (kAirSlot); none while it is off.
  gfx::Texture Volume() const { return built_ ? summed_ : gfx::Texture{}; }

  // The look, all changeable between frames.
  int across = 160, deep = 64;         // the volume's cells across the picture and along the depth
  float nearest = 1, farthest = 4000;  // world units from the eye the volume holds
  // [airreach] (terrain's request 14, the ring of squares in the sea) And never less than the eye's height times this: over a map of
  // 40 km and more, from far up, the ground at the picture's sides lay beyond the volume, whose cells there end at no ground: a circle of
  // the volume's own squares in the sea. 1.75 holds what a picture of 21:9 shows from straight above (1.53); below 2286 up nothing
  // changes, so not on a map of 20 km. 0: as before (viewer --air-reach 0).
  float farthestPerHeight = 1.75f;
  // [airjitter] The view's matrix without the temporal upscaler's jitter (World: Motion::Now() while FSR 3 brings the frame
  // up; null: the view's own). The cells are laid out without the jitter, so last frame's are found without it too (read
  // through the jittered matrix, each frame's history was shifted by a new part of a pixel; measured, it changed little).
  const Mat4* unjittered = nullptr;
  float dust = 0.00015f;               // the air's own thickness at the ground (per world unit): lamps' beams show in clear air
  float thinsOver = 300;               // the haze and the dust thin to 1/e over this height above the floor
  // How much of each light the air throws toward the eye. The lamps' strengthens their light on the clear
  // air's dust alone (mist and fog scatter it as they are): in clear air a lamp's beam would hardly show,
  // and the game's lamps are meant to be seen.
  float sunInAir = 1, skyInAir = 1, lampsInAir = 150;
  // [hazeamt] set by the world: the player's amount of haze (World::hazeMist; 1 as made). The dust is that much (a
  // twentieth at least), and below 1 the lamps' and the small lights' strengthening on it that much more: their beams
  // stay as they are in air made clearer.
  float amount = 1;
  float DustShare() const { return std::clamp(amount, 0.05f, 2.0f); }
  float DustNow() const { return std::max(dust, 0.0f) * DustShare(); }
  float storm = 0;  // [stormcells] set by the world: in a storm the sun's light in the air is 0.75 (shafts through the deck's gaps)
  // [nightfog] set by the world: by night how much LESS of the sky's light the mist's and the low fog's layer gives back in the
  // air (0: as by day, all of it; 1: none). Chris, 2026-12-18, always-night Seton's: "a bluish patch right before the land shows" as he scrolls out: the low fog's bank
  // over the sea ([mistpatch]) lit by the night sky's light in the air (stills: --fog-clear 0.95 took the patch from +27 levels to +1, the
  // sky's light off to +3, the moon's off +25). A preview for Chris to choose; the viewer's --night-fog.
  float nightFog = 0;
  float moonShare = 1;  // [starry] set by the world: the moon's light in the air with the starry night (its glow, Chris: "not as strong")
  float pointsInAir = 15;       // the same for the other small lights (flashes of explosions, glows): a battle is not to be a white cloud
  float lampGlowInAir = 0.25f;  // of a beam's glow to all sides near its lamp (lights.h), what the air shows (all of it made halos)
  float sunForward = 0.6f, lampForward = 0.35f;      // how much of it goes on forward (0: alike to all sides)
  float keep = 0.9f;                   // how much of last frame's a cell keeps
  float frameShare = 1;                // [cloudkeep] this frame's length in 60ths of a second, at most 1 (Clouds::frameShare)
  // [airjitter] at most this much while FSR 3 brings the frame up (`unjittered` set): the upscaler gathers the frames
  // itself, and on the air's own 0.9 it held the air's brighter frames of a camera move for some seconds after (the
  // picture dimmed by about 1% over 3 to 4 s after each zoom at night, Chris's re-test 2026-11-06); at 0.5 that is
  // 0.4 of it, and the picture is steadier than without FSR 3 (at 0 it no longer dims but flickers)
  float keepUpscaled = 0.5f;
  // [glitches] ... less while the camera moves (Chris's big test, "arcing when zooming in and out"): last frame's cells, read
  // where each cell's middle was then, are not quite what the cell holds now in motion (the cell where a column meets the
  // ground lies elsewhere along it, the mist in it is spread otherwise), and kept at 0.9 a frame their error was carried
  // along with the motion: light streaks and blocks smeared down the view as it tilted and widened in a zoom, gone when it
  // stopped. Kept as `keep` times 1 - `letGo` x how far the camera moved this frame (the eye's move over its distance from
  // what it looks at, and the turn of its axis in radians), at least `keepMoving` of it; a frame that keeps less takes two
  // places a cell (less flicker). 0: as much kept in motion as standing, as before. Standing still: as before.
  float letGo = 25, keepMoving = 0.4f;
  // [airsteady] (Chris's test of 2026-11-09: "flickering headlights", "the map flicker in the high-up view is still there")
  // A cell took one place a frame, at the same share of its depth in every cell, and while FSR 3 brings the frame up it
  // keeps only half of the frame before (keepUpscaled). A lamp's beam is far narrower than a cell is deep, so the one
  // place fell into it in one frame and beside it in the next: the shaft over a headlight jumped from frame to frame.
  // And from high up, under clouds, the sky's light in a cell was whole or half by which haze the place was drawn from
  // (GatherSpread), in all cells at once: the whole view pulsed. Now each cell takes `places` places a frame, evenly
  // spread over its depth from a start of its own (neighbours and the cells along a column differ, so what a pixel sees
  // through them is near the mean in every frame), and the sky's light takes the cell's thickness as it is. The mean
  // is what it was. `steady` false: one place, one start for all, the sky's light by the place, as before.
  bool steady = true;
  bool ringMend = true;  // [airrings] no rings round the point under the eye while the camera zooms (air.cpp, Gather)
  int places = 4;
  bool waterEnds = true;  // [seafog] no air under the water's surface (view.h, AirAt); false: the bed in the volume's cells past it, as before
  // [sunlight] The light shafts (sunlight.h, World::lightShafts), set by the world before Build: the low band's haze and
  // the haze under the clouds thicken the air, and the band's sunlight near the eye is left to the shafts' pass; `heights`
  // the ground's (Terrain::HeightTexture), `woods` where the woods are (Sunlight::Woods). Off (or none): the gather as
  // without them.
  bool sunlight = false;
  gfx::Texture heights, woods;
  // (airfix) The ground, set by the world before Build (with `heights`): no air is gathered under it, and nothing is
  // summed past where each column of cells meets it (view.h, AirAt). Its heights' unit (Terrain::HeightUnit; 0: no
  // ground known, the cells go on under it as before), the map's width and height, the water's level (-1e9: none).
  // [airland] The land drawn past the map's edges where the map brings its own (Surround::Heights: `outside`, its unit, and
  // `outsideGrid` its first sample's place, 1 / their spacing and 1 / their number); none: the map's own ground mirrored.
  gfx::Texture outside;
  float outsideUnit = 0, outsideGrid[4] = {};
  float heightUnit = 0, mapWidth = 0, mapHeight = 0, waterLevel = -1e9f;

  // [views] What it keeps for one view (its pictures at that view's size, what it keeps of the frames before) swapped
  // with another's, so each of a picture's views has its own (views.h, ViewSide); its pipelines and settings stay.
  void SwapView(Air& o) {
    std::swap(cells_, o.cells_), std::swap(summed_, o.summed_), std::swap(width_, o.width_), std::swap(height_, o.height_);
    std::swap(depth_, o.depth_), std::swap(now_, o.now_), std::swap(frame_, o.frame_), std::swap(built_, o.built_);
    std::swap(haveLast_, o.haveLast_), std::swap(counted_, o.counted_), std::swap(lastViewProj_, o.lastViewProj_);
    std::swap(lastEye_, o.lastEye_), std::swap(lastNearest_, o.lastNearest_), std::swap(lastFarthest_, o.lastFarthest_);
    std::swap(lastAhead_, o.lastAhead_);  // [glitches]
  }
 private:
  bool Size(int width, int height);

  gfx::Device* device_;
  gfx::Pipeline gather_, sum_;
  gfx::Pipeline gatherSunlight_;  // [sunlight] (made the first time the light shafts are on)
  bool sunlightTried_ = false;
  gfx::Texture cells_[2];  // what each cell gathered: this frame's and last frame's, in turn
  gfx::Texture summed_;    // from the eye to each cell's far end: rgb the light gathered, a what comes through
  int width_ = 0, height_ = 0, depth_ = 0;
  int now_ = 0;            // which of cells_ this frame writes
  uint32_t frame_ = 0;
  bool built_ = false, haveLast_ = false;
  float counted_ = 0;  // (airfix) the places each cell has gathered since a fresh start (a weather cut)
  Mat4 lastViewProj_;
  Vec3 lastEye_;
  Vec3 lastAhead_{0, 0, 0};  // [glitches] (last frame's forward: letGo)
  float lastNearest_ = 0, lastFarthest_ = 0;
};

}  // namespace render
