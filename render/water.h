// The water surface of a map: one sheet at the water's elevation, coloured the way the original game's
// high-quality water is, as far as this stage can (see water.cpp for what is still missing).
#pragma once
#include <string>
#include <tuple>
#include <vector>

#include "camera.h"
#include "gfx.h"
#include "map_water.h"  // [mapwater]
#include "ocean.h"
#include "ripples.h"
#include "scmap.h"
#include "surf.h"
#include "textures.h"
#include "view.h"

namespace render {

class Water {
 public:
  bool astraMap = false;  // [setonsdefault] Astra's SETONS_R map look in this world (World::Open sets it; cinematic.h)
  // [m1foam] The shore's foam of the map's look file (map_look.h; World::Open sets it before Load): 1, 2 or 3 puts its block
  // into the modern water's shaders and gives them the mode in groundInfo.z; 0 (none) leaves both as before.
  int shoreFoam = 0;
  // [mapwater] The map's own water colours (map_water.h; World::Open sets them before Load, and `given` no more after it: the
  // pipelines are made by it, the numbers are read each frame). Not given: the shaders every other map has.
  WaterColours colours;
  // [clearwater] ON by default (Chris, 2026-12-16, on the films beside the old water: "the new looks really good"; 0: the
  // water as before): clear_water.h, its pieces by their bits (1 the shallows' optics, 2 the waves' net of light on
  // the bed, 4 the wind's lanes, 8 crossing waves; 15 all). Built into the modern pipelines (KeepVariants). Viewer --clear-water [bits].
  int clearWater = 15;
  bool LeanShown() const { return leanBuilt_ > 0; }  // [cutpass]
  int lean = 0;  // [lean] (held_off.h; World::LeanSettings) 1: the modern water without what the settings have off; 2: nor its detail and the effects' mirror image; swapped as clearWater
  Water(gfx::Device* device, TextureCache* textures) : ripples(device), surf(device), ocean(device), device_(device), textures_(textures) {}

  // Ripples on the modern look's water (ripples.h; World::waterRipples): a splash at (x, z), `radius` world units
  // across its middle (a shell's about 0.5), `strength` 1 for a usual shell, up to about 4 for a blast: rings run
  // out from it, cross others and die out in two or three seconds. Anyone may call it between World::Begin and
  // World::Render; it does nothing where there is no water or while the option is off. (World::AddFrame already
  // adds what a game's units and shots do in the water.)
  void AddRipple(float x, float z, float radius, float strength) { ripples.Add(x, z, radius, strength); }
  Ripples ripples;
  // The water's pipeline that reads the ripples' field, and the field's own, made now if they are not yet (World::Begin,
  // each frame the option is on): making them takes a quarter of a second, better at the first frame than in the
  // middle of a game at its first splash.
  void PrepareRipples();
  void KeepLooks() { KeepVariants(true), ++standStamp_; }  // [lookswap] (World::Begin, each frame of the modern look: a look switched in a game comes in here)
  // The water's winter pipelines (winter_water.h; World::winterWater), made now if they are not yet (World::Begin, each
  // frame the option is on, so that the first snow brings no pause): `ripples` the one that also reads the ripples'
  // field. The water draws with them while the view's winterWater.x is above 0 (snow lies).
  void PrepareWinter(bool ripples);
  // [surf] Surf and sea spray (surf.h; World::surf): the shores' breaking waves are drawn by the water's surf pipelines
  // (made by PrepareSurf, from World::Begin each frame the option is on, before the first frame needs them: with the
  // ripples' field or without it, and the winter ones while winter water is on); the spray by `surf` itself.
  Surf surf;
  // [bigtest] With World::waterDetail: the bed under the shallows drawn soaked as the wet beach just above the water (dark at
  // the waterline, as before by some 0.8 units of depth: kSoakDepth; Chris's big test, 2026-11-01: past the dark wet band the
  // shallows came up bright again and the water looked lifted off the beach). False: the bed as before (viewer
  // --no-shore-soak).
  bool shoreSoak = true;
  // [lowshore] Without the surf (World::surf off: the Low and Medium presets, Weather Effects off): the water's own foam along a
  // shore as thin as a sheltered bay's, in patches, and the light's net on a shallow bed made of cells (water.cpp). False: the hard white
  // line round everything and the loose scribbles, as before. Built in: set it before a map is loaded (viewer --low-shore 0 for the old
  // one). On since 2026-12-24 (Chris: "Yes softer shore").
  bool lowShore = true;
  // [seamirror] The mirror WITHOUT ray tracing made stronger (a card like the GTX 1080: seen low over the sea the water
  // barely mirrors cliffs and rocks; water.cpp says how, at marchAlone). ON by default (Chris, 2026-11-17: "Yes, default
  // on", on the picture of it beside the old mirror and the rays'): from a low eye its level and its flicker match the
  // rays' mirror (two rays a pixel, read softly), softer patches of sky remain, and it costs about half a millisecond
  // of a fast card with the water filling the picture (_scratch/render/t1117/seamirror/NOTES.md). False: the mirror
  // as before (viewer --sea-mirror-plain; WorldPicture::SetStrongWaterMirror). With ray tracing on it changes nothing;
  // from the game's height the picture looks the same either way.
  bool strongMirror = true;
  // [soakfix] (Chris's second test, 2026-11-04: the soak "better, still weird at times", as he turns the camera "it looks like
  // it all shifts at once") With it: the soak and the ground's wet band by the map's own heights (its ground at its finest,
  // between the grid points), not by the ground as drawn. That is drawn at a level of detail by the camera's distance
  // (terrain.h, CDLOD), its points sliding onto a coarser grid as the camera moves off, by tenths of a unit: on a flat beach
  // where the soak and the band ended slid along the whole shore at every move of the camera. The ground's pass then soaks
  // the bed under the shallows itself (to its wet band's 0.6, gone by kSoakDepth of depth), the water's only darker again on
  // an exposed beach. The view's shore.x is 2. False: as before (viewer --soak-old).
  bool soakFixed = true;
  // [mirrorfine] (the scan of 2026-11-11, finding 13) With ray-traced reflections (World::rayReflections): the mirror image
  // of what stands far off across the water (an island, a shore) with soft edges. It was two rays a pixel, each meeting
  // the island or the sky, all or nothing, and seen low across the sea it broke into flat bars a pixel high and dozens
  // long. Now the share of a pixel's water whose rays meet the island, found by halving toward the lean from which they
  // pass over it (water.cpp, the modern shader's mirror). False: the two rays, as before (viewer --no-mirror-fine). Built
  // into the modern pipelines (MIRROR_FINE): a change makes them again (KeepVariants), once.
  bool mirrorFine = true;
  // [edgesea] Past the map's edge the modern water's surface dims over a band of its own (the view's beyondMore.x;
  // World::surroundEdgeBandWater), built into its pipelines (EDGE_SEA) as mirrorFine is. Set by World::Begin from
  // surroundEdgeBandWater > 0 (true, as its default is, so that the pipelines made at the load are not made again at
  // the first frame). False: over the land's band, the very shader of before.
  bool ownEdgeBand = true;
  // [deepsea] The ocean's water deeper (Chris, 2026-12-21; World::deepSea): gusts of small waves and smooth slicks, light
  // through the crests and air under the foam, the sky mirrored by the whole of a pixel's water. Built into the ocean's
  // pipelines (DEEP_SEA) as mirrorFine is; on in the game (WorldPicture::kDeepSea); false: the very shader of before.
  bool deepSea = false;
  // [bedlight] (World::bedLight, bed_light.h) The light net on a shallow bed thrown by the ocean's own waves; built into the
  // ocean's pipelines (BED_LIGHT) as deepSea is. False: drawn from noise, as before.
  bool bedLight = false;
  // [mirrorgrain] (Chris's game test of 2026-11-13: the shore's mirror image in the sea, seen low over it in the rain, "looks
  // a bit low res": a stipple of bright and dark pixels where the water round it is smooth.) Trials, each a bit, none on by
  // default; built into the modern pipelines as mirrorFine is (RAIN_FADE, MIRROR_FRESNEL, MIRROR_TRUE_SLOPES: KeepVariants):
  //  1 (viewer --rain-tilt-fade): the rain's rings and roughening of the water left out where they are finer than about two
  //    pixels, as the fine ripples are (far off each pixel took a tilt of its own: a point of mirror or of water at random);
  //    for the whole of the water's look, not the mirror alone;
  //  2 (--mirror-fresnel-calm): how much the water mirrors (the Fresnel term) by a calmer surface than the one drawn, without
  //    the rain's rings and roughening and the fine ripples: seen low it goes as the fifth power of how near the line of
  //    sight lies to the surface, and they turned it from mirror to water and back pixel by pixel;
  //  4 (--mirror-true-slopes): 2, and the ocean's waves in that surface by their true slopes, not the steeper ones drawn for
  //    their shading (as the sun's glint takes them);
  //  8 (--mirror-fresnel-footprint [a,b,length]): the Fresnel term by the drawn surface where a pixel is small against the
  //    waves, by 4's calm surface where a pixel takes in a wave's face or more, blended by the water one pixel covers along
  //    the line of sight over `length` (mirrorFoot: from a to b of it; the fourth number 1 shows the share instead of the
  //    water; the fifth and sixth: only for a line of sight low over the water, the share let go from that sine of its angle
  //    to the water to the next, so that from the game's height the far sea keeps its drawn waves' light;
  //    water). Low over the sea the far water's pixels are drawn out toward the eye: only there does the term change.
  // THE DEFAULT (the lead's choice, 2026-11-14, from the helper's numbers and pictures): 1 + 8. At 3840x2160 with FSR 3
  // at 0.59 they take 28 % of the mirror's grain (4 with 1: 31 %), leave the sea near the eye as it is (4 flattens its
  // wave faces by two thirds) and do nothing from the game's height. 0 (the viewer's --mirror-grain 0): as before.
  int mirrorGrain = 9;
  float mirrorFoot[6] = {0.0125f, 0.05f, 2.0f, 0.0f, 0.15f, 0.3f};  // [mirrorgrain] (8: a, b, the waves' length, the view, the low sight; built in)
  void PrepareSurf(bool ripples, bool winter, bool wet = false);  // ([shore] wet: World::waterDetail's wet beach, SURF_WET)
  // [ocean] The wind sea worked out on the card (ocean.h; World::oceanWaves): the water draws with its ocean pipelines while
  // ocean.Active(), each variant (with the ripples' field or not, winter, the surf, the wet beach) made by PrepareOcean the
  // first time the options on now may want it (World::Begin, each frame the option is on).
  Ocean ocean;
  void PrepareOcean(bool ripples, bool winter, bool surf, bool wet, bool lift);
  // [firstwater] The first start: NVIDIA's Vulkan driver takes 5 to 20 s for each of these variants, up to 36 of them, and the
  // loading screen waited for all. `drawn`: what the picture shows now (World::Begin, before the Prepares), by which the ones
  // it draws are told from those only made ahead (gfx.h, BeginLaterPipelines: made after everything else, nobody waits).
  struct Drawn {
    bool ocean = false, surf = false, snow = false, wet = false, lift = false;
  } drawn;
  // `standIns` (WorldPicture: a window's frames, never a photo's or a test's): a variant wanted that is not made yet does not
  // hold the frame: the nearest one that is made is drawn until then.
  bool standIns = false;
  // `aheadLater` (WorldPicture, before the map is opened: the game): the variants not drawn now made after everything else.
  // False (the viewer): each when it is asked for, as ever, so that the shader tour leaves none out of what is shipped.
  bool aheadLater = false;
  // [oceansoft] Whether something may stand in for what is not made yet: a running game's own frames, once the water has been
  // seen. The other things of the real ocean ask it too (World::PrepareAhead).
  bool StandsIn() const { return aheadLater && standIns && shown_; }

  // `map` must stay alive while the water is used. Maps without water load fine and draw nothing.
  bool Load(const MapData* map, std::string* error);
  // Call after the ground and everything else under the surface has been drawn.
  void Draw(const View& view);
  void PrepareClassic(bool land);  // [edgelive] (the same past the edge of a map with its own sculpted land: its shader made, once)
  // (`land`: such land is there, or is about to be. ClassicReady: a frame that draws with it waits for nothing.)
  void HurryClassic() {  // (wanted now, should it have been asked for later)
    if (classicOutside_ && !device_->PipelineReady(classicOutside_)) device_->HurryPipeline(classicOutside_);
  }
  bool ClassicReady() const { return !classicOutside_ || device_->PipelineReady(classicOutside_); }
  // The modern look's water (water.cpp): into a pass that has the scene's colour ONLY, with the
  // picture as it was before the water (`behind`, one sample a pixel) and the scene's depth to read.
  // Without several samples a pixel it draws as Draw does.
  void DrawModern(const View& view, const Camera& camera, gfx::Texture behind, gfx::Texture sceneDepth);
  // [floatfoam] The map's ground for the modern water (Terrain::HeightTexture and HeightUnit; before DrawModern): its foam
  // along the waterline is left out under what floats (AddAfloat) where what lies behind the water stands well off the
  // ground in water deep enough to float in (the floats of an amphibious unit afloat, a hand's breadth under the surface,
  // showed as flat white blocks). None: the foam as before.
  void SetGround(gfx::Texture heights, float heightUnit) {
    ground_ = heights;
    groundUnit_ = heightUnit;
  }
  // [fxmirror] The effects' mirror image for the modern water (fx_mirror.h; World::waterFxMirror sets it each frame, before
  // DrawModern): the picture of what is drawn after the water, drawn mirrored about its level (none: the water mirrors
  // none of it, as before). `fxMirrorReach`: how far off (world units) what it shows is taken to be, for how far the
  // waves' tilt moves and smears it; `fxMirrorStrength`: 1, as light mirrors (from the game's height that is a fiftieth:
  // next to nothing); more: looked down on, the image of what glows as if the water never mirrored less than that many
  // fiftieths (8: a tracer's image shows from the game's height; from a low eye nothing changes).
  gfx::Texture fxMirror;
  // (Chris, 2026-11-10, shown the game's pitch at 1 and at 8: "Stronger (8)". 8 is the default; from a low eye, and for
  // smoke, 8 draws what 1 draws - it is a floor, not a multiplier. 1: as light mirrors, viewer --fx-mirror-strength 1.)
  float fxMirrorReach = 4.0f, fxMirrorStrength = 8.0f;
  bool fxMirrorView = false;  // (for checking: the mirrored picture itself in place of the water; viewer --fx-mirror-view)
  // [floatfoam] What floats, for that: the units (World::AddFrame, each unit seen: its place, its turn and its model's bounds,
  // scaled), those in the water over water deep enough to float in kept; listed anew for each view (World::Begin:
  // ClearAfloat), the nearest 64 to the eye used. The foam is left out only under them, so that a rock keeps its band.
  void ClearAfloat() { afloat_.clear(); }
  auto UnitState() { return std::tie(afloat_); }  // [unitwork] (all that AddAfloat changes)
  void AddAfloat(Vec3 position, const Quat& orientation, Vec3 lo, Vec3 hi);

 private:
  gfx::Device* device_;
  TextureCache* textures_;
  bool patchesTried_ = false;  // [foampatch] (the foam patches looked for, once)
  const MapData* map_ = nullptr;
  void DrawWith(const View& view, const Camera* camera, gfx::Texture behind, gfx::Texture sceneDepth);
  gfx::Pipeline ModernPipeline(bool ripples, std::string* error, bool winter = false, bool surf = false, bool wet = false, bool ocean = false,
                               bool lift = false);
  gfx::Pipeline pipeline_, modern_;
  gfx::Pipeline modernRipples_;  // (the modern water reading the ripples' field: made the first time it is wanted)
  bool ripplesTried_ = false;
  int clearWaterBuilt_ = 15;  // [clearwater]
  int leanBuilt_ = 0;        // [lean]
  bool mirrorFineBuilt_ = true;  // [mirrorfine] (the mirror's way the modern pipelines were made with)
  bool ownEdgeBandBuilt_ = true;  // [edgesea] (and the edge's band)
  bool deepSeaBuilt_ = false;     // [deepsea]
  bool bedLightBuilt_ = false;    // [bedlight]
  int mirrorGrainBuilt_ = 0;      // [mirrorgrain] (and the mirror's trials)
  float mirrorFootBuilt_[6] = {0.0125f, 0.05f, 2.0f, 0.0f, 0.15f, 0.3f};
  bool foamGridBuilt_ = true;     // [foamgrid] (the ocean's variants made with the foam grid's code: Ocean::foamGrid)
  void KeepVariants(bool start = false);
  // [lookswap] The same variants with another clearWater, asked for one a frame (each shader's text takes some ms to put
  // together) and made on the device's own threads beside those drawn (the player
  // switched it in a game: made at once they stood the picture for two seconds), in their place when all of them are ready.
  struct Beside {
    bool asked = false;
    int clear = 15;
    int lean = 0;
    gfx::Pipeline modern, ripples, winter[2], surf[8], ocean[32];
  } beside_;
  bool shown_ = false;      // (the modern water has been drawn: before that nothing stands in, and they are made at once)
  int clearRefused_ = -1;   // (a clearWater whose shaders could not be made: not asked for again; [lean] + 100 with lean)
  int ClearKey() const { return clearWater + lean * 100; }
  template <class F> void EachBeside(F f);
  void DropBeside();
  void KeepClear();
  gfx::Pipeline PlainPipeline(std::string* error, bool outside = false);  // ([edgelive] `outside`: past the map's edge by the sculpted land's own heights)
  gfx::Pipeline classicOutside_;  // [edgelive]
  bool classicOutsideTried_ = false;  // [edgesea] (the classic look's water)
  gfx::Pipeline modernWinter_[2];  // (winter water: without and with the ripples' field; made the first time wanted)
  bool winterTried_[2] = {false, false};
  gfx::Pipeline modernSurf_[8];  // [surf] (by 1 the ripples' field, 2 winter, [shore] 4 the wet beach; each made the first time wanted)
  bool surfTried_[8] = {false, false, false, false, false, false, false, false};
  // [ocean] (by 1 the ripples' field, 2 winter, 4 the surf, 8 the wet beach, [lift] 16 lifted; each made the first time wanted)
  gfx::Pipeline oceanPipes_[32];
  bool oceanTried_[32] = {};
  gfx::Pipeline OceanPipeline(int key, bool now);
  // [firstwater] (what the modern water draws with, and its pipeline; a pipeline made ahead, `now`: wanted by the picture now)
  struct Kind {
    bool rippling = false, wintry = false, surfing = false, wet = false, oceanic = false, lifted = false;
    bool operator==(const Kind&) const = default;
  };
  gfx::Pipeline PipelineOf(const Kind& k) const;
  static int KeyOf(const Kind& k) {  // (oceanPipes_')
    return (k.rippling ? 1 : 0) | (k.wintry ? 2 : 0) | (k.surfing ? 4 : 0) | (k.surfing && k.wet ? 8 : 0) | (k.lifted ? 16 : 0);
  }
  Kind last_;  // (what the frame drawn last wanted: DrawWith)
  Kind StandIn(const Kind& wanted);
  template <class F> gfx::Pipeline Ahead(bool now, F make);
  // (whether the picture draws with this variant now: `k` as modernSurf_'s and oceanPipes_' keys)
  // ([firstwater] or did in the last frame: without the surf where its field is empty, flat where no patch of the grid lies)
  bool OceanNow(int k) const {
    if (last_.oceanic && k == KeyOf(last_)) return true;
    return drawn.ocean && ((k & 2) != 0) == drawn.snow && ((k & 4) != 0) == drawn.surf && ((k & 8) != 0) == (drawn.surf && drawn.wet) && ((k & 16) != 0) == drawn.lift;
  }
  bool SurfNow(int k) const {
    if (last_.surfing && !last_.oceanic && k == ((KeyOf(last_) & 3) | (last_.wet ? 4 : 0))) return true;
    return !drawn.ocean && drawn.surf && ((k & 2) != 0) == drawn.snow && ((k & 4) != 0) == drawn.wet;
  }
  bool PlainNow(bool winter) const { return !drawn.ocean && !drawn.surf && drawn.snow == winter; }
  int standStamp_ = 0, standAt_ = -1;  // (one choice a frame: the water may be drawn in strips)
  Kind standWanted_, standTaken_;
  gfx::Buffer vertices_;
  gfx::Texture waterMap_, waves_[4], sky_;
  gfx::Texture ground_;  // [floatfoam] (SetGround)
  float groundUnit_ = 0;
  struct Afloat {  // [floatfoam] (AddAfloat: its box's middle, its way forward, its half length and half beam; how far from the eye)
    float x, z, forwardX, forwardZ, halfLength, halfBeam, away;
    bool operator==(const Afloat&) const = default;  // [unitwork] (its check)
  };
  std::vector<Afloat> afloat_;
};

}  // namespace render
