// (beyondland) The world beyond the map's edge, part 1 (Chris, 2026-10-18, of the snow showcase's horizon: "it seems too
// sharp like nothing is there maybe we can add some more stuff so it doesn't seem too empty"): a softer edge, and land
// far off round the horizon. World::beyondLand; modern look, with the world beyond the edge (World::worldBeyond).
//
// The softer edge is the shaders' (lighting.h's BeyondFar, sight.cpp), by the view's `beyondLand` (SetView): past the
// edge the ground dims and greys little by little instead of behind a dark line, and the fog of war goes on there from
// what it is at the edge.
//
// The land far off: coastlines, hills and ridges of mountains from about a map's width beyond the map's own mirrored
// continuation (Terrain::beyondReach) out to several map-widths, made up from the map itself and the same every time it
// is opened. Which way it lies is read from the map's edges: where an edge holds land, more land lies beyond it that
// way; where it holds sea, open sea, with an island now and then; an island map in open sea has little round it, a map
// with no water land all round. It is one mesh, a ring of ground round the map whose points lie closer together near
// it and farther apart out toward the horizon, and only its triangles above the sea are drawn. It is coloured from the
// map's own ground (the map's colours where its ground is low by the water, level, high and steep: Terrain's
// GroundColours by its heights), lit by the sun and the sky as the ground is, shadowed by its own hills (each point
// looks toward the sun over the ring's heights), capped with snow on its highest ridges and lower down the more snow
// lies (World::snowLying), and lost with the distance in the haze the world beyond the edge is lost in (lighting.h,
// BeyondBack) or, above the horizon, in the sky's own haze there. It never lies on the map, nor between the game's
// camera and the map. No props.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "gfx.h"
#include "scmap.h"
#include "view.h"

namespace render {

class Terrain;

class BeyondLand {
 public:
  // The look, changeable between frames (the viewer's --beyond-land-look name=value,...: Set). The land's own numbers
  // (from `begin` on) take hold when it is made again (Forget).
  // [softedge] (Chris, 2026-11-06, his clip at full map zoom at night: lines at the map's edges that shift as he zooms) the
  // edge as good as unseen: a wide band, a faint shadow, little grey (10, 0.45, 0.35 before; --beyond-land-look for those)
  float band = 60;           // the soft edge: over how many world units past the edge the ground dims and greys
  float edgeShadow = 0.1f;   // how dark the soft shadow right along the edge is (0 none .. 1 black) ...
  float edgeWidth = 2.5f;    // ... and over how many pixels it fades (to a third), at any zoom
  float edgeGrey = 0.12f;    // how much of its colour the ground past the edge loses
  float haze = 2400;         // over how many world units from the eye the land far off is lost in the haze by 1/e ...
  float hazeHeight = 700;    // ... near the sea; the haze thins with the height, to 1/e over this many world units
  float begin = 0.15f;       // where the land may begin: this many map sizes beyond the map's mirrored continuation
  float end = 4.0f;          // how far out it goes: this many map sizes past the map's edge
  float hills = 35;          // how high its hills rise over the sea (world units)
  float mountains = 220;     // how high its highest ridges rise at most (world units)
  float islands = 1;         // how often an island rises out of open sea (0 never)
  float farLand = 1;         // how much the far end takes the map's edges all round instead of those that way: far out,
                             // land may lie off a sea edge too, as much as the map's edges hold land at all (0 never)
  float snowline = 0.55f;    // with no snow lying: the share of the ridges' height above which snow lies
  float softness = 0.06f;    // how soft the hills' shadows are (the slope over which a shadow's edge fades)
  // (sky) How far the map's own mirrored continuation reaches past its edge, in the map's shorter side (0.6 .. 1: its
  // copies round it end at 1; 0.6 without the land far off). Chris, 2026-10-20, of the strategic view: "Far edges of map
  // are clouds have it be the map instead": at 0.6 the farthest zoom saw past it at both sides, the far distance there a
  // band of white haze; at 0.95 the map and its continuation fill the farthest zoom on windows up to twice as wide as
  // high (the land far off begins `begin` farther out, made once the map is open: World::Begin reads this then).
  float reach = 0.95f;
  // [dryring] Round a map without water the land comes in over the copies' outer part: from and to these shares of their reach.
  bool dryRing = true;
  float dryFrom = 0.35f, dryTo = 0.8f;
  // Sets those named in a list "haze=2400,mountains=170,..." (the names as above); false and why when one is wrong.
  bool Set(const std::string& list, std::string* why);

  // A map has been opened (World::Open, right after its ground is loaded, before a game changes its heights; `path`
  // its file, "/maps/x/x.scmap"): what the land far off is made from is read from it, and the land is made for it the
  // next time it is wanted. The same map makes the same land every time: its shapes come from the map file's name and
  // size (so that a map being worked on keeps its horizon), which way it lies from what the map's edges hold.
  void Forget(const MapData& map, const std::string& path);
  // Into the view's constants (`beyondLand`): the soft edge. World::Begin, with the world beyond the edge on (first;
  // then, with a time of day, `thickAir`: how thick the weather makes the air, the share of light lost per world unit,
  // which out there hides all of the land in time: the view's own is held back near the map).
  void SetView(ViewConstants* c);
  float thickAir = 0;
  // [hazeamt] set by the world: the player's amount of haze (World::hazeMist; 1 as made, 0..2): the haze the land is lost
  // in that much thicker or thinner, by two thirds of the way (never none: it hides where the land ends).
  float hazeAmount = 1;
  float HazeNow() const { return std::max(haze, 1.0f) / (1 + 0.65f * (std::clamp(hazeAmount, 0.0f, 2.0f) - 1)); }
  // Before the scene's pass, every frame (`on`: the option, with the world beyond the edge, in the modern look, not
  // for a side picture): the land made for the map the first time it is wanted, and its colours from the map's ground
  // (that dispatches, so outside a pass).
  void Prepare(gfx::Device* device, bool on, Terrain& terrain);
  // [edgelive] For an edge changed in a running match: its pipelines alone, before it is wanted (once); and the land for
  // ground that goes out `reach`, made on a thread: true when it is there (or never will be), and Prepare has nothing left to make.
  void PreparePipelines(gfx::Device* device);
  bool PipelinesReady(gfx::Device* device);  // [edgelive] (wanted from the next frames on: made beside them)
  void PalettePass();  // (its shader, once)
  bool Ready(gfx::Device* device, float reach);
  bool mayWait = true;  // (Prepare: the frame may wait for its making, as a map's first does; else it is made beside the frames and drawn once there)
  ~BeyondLand() {
    if (making_.valid()) making_.wait();  // (its thread reads what goes before it)
  }
  // The map's colours where its ground is low by the water, level, high and steep (4 x 1, as stored), for what else
  // lies beyond the map and is coloured from it (the map's surround, surround.h): made the first time it is asked for
  // once a map is open (it dispatches: between passes); none where it cannot be made.
  gfx::Texture Palette(gfx::Device* device, Terrain& terrain);
  void PaletteAgain(Terrain& terrain);  // [ownlight] the ground's colours are others now: into the same texture, where it was made
  // Into the scene's pass, after what stands on the map and before the clouds and the sky (the small lights bound).
  bool On() const { return now_; }
  // [dryring] The reach of the map's copies (World: a map's own sculpted surround goes out another); and whether the land made
  // for `reach` is there and comes in over them, so that they go over into it and not into the haze.
  float copiesReach = 0;
  float CopiesTo(float reach) const { return reach * std::max(dryTo, dryFrom + 0.05f); }  // (from there on it hides them)
  bool OverCopies(float reach) const {
    return !failed_ && ((land_.dry && land_.reach == reach && land_.indexCount) || (other_.dry && other_.reach == reach && other_.indexCount));
  }
  void Draw(const View& view);
  int Triangles() const { return static_cast<int>(land_.indexCount / 3); }

 private:
  // [edgelive] The land as made for one reach: what is drawn now (land_), and the one drawn before it (other_), so that the
  // edge changed there and back makes nothing again.
  struct Land {
    float reach = 0;                         // how far out the ground goes that it was made for (0: none)
    gfx::Buffer vertices, indices;
    gfx::Texture heights;
    uint32_t indexCount = 0;
    int rings = 0, round = 0;                // the ring's points: out from the map, and round it
    float inner = 1, outer = 2;              // the innermost and outermost rings' radius
    bool dry = false;                        // [dryring] it comes in over the map's copies
    float edges = 0;                         // [dryring] how high the map's edges stand over its lowest ground (a map without water)
    float top = 0, start = 0;                // the highest it rises over the sea, where it may begin
    std::unique_ptr<gfx::Device::Prepared> madeVertices, madeIndices, madeHeights;  // (until Finish)
  };
  bool DryAt(float reach) const { return read_ && !hasWater_ && dryRing && reach == copiesReach; }
  Land Make(float reach, bool dry, bool workers) const;  // (on any thread)
  void Finish(Land* land);                     // (on the frames' thread)
  void LetGo(Land* land);
  Land land_, other_;
  std::future<Land> making_;
  float makingReach_ = 0;
  bool MakePipelines();
  gfx::Device* device_ = nullptr;
  gfx::Pipeline pipeline_, palettePass_;
  gfx::Texture palette_;
  int madeTries_ = 0;  // [edgelive] (a card with no room for it: asked again, not for ever)
  bool tried_ = false, failed_ = false, paletteMade_ = false, paletteTried_ = false, now_ = false;
  float middle_[2] = {0, 0};               // the map's middle (world x, z)
  float sea_ = 0;                          // the sea's level
  float mapSize_[2] = {1, 1};
  // what is read of the map when it is opened (Forget): whether one is, its seed, its highest ground over the sea, and
  // for 256 directions round its middle how much of its edge that way is land and how high that land stands
  static constexpr int kDirections = 256;
  bool read_ = false, hasWater_ = false;  // ((sky) hasWater_: the far sea)
  uint32_t seed_ = 0;
  float highest_ = 0;
  std::vector<float> form_;  // [dryring] (Forget: a map without water: its ground, coarser)
  int formStep_ = 1, formAcross_ = 0, formDown_ = 0;
  float FormAt(float x, float z) const;
  std::array<float, kDirections> landward_{}, highness_{};
};

}  // namespace render
