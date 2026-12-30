// Particle effects: the game's emitters (/effects/emitters/*_emit.bp) played as the original plays
// them. An emitter blueprint is a set of curves over the emitter's own time; an emitter throws out
// particles whose start values it reads from those curves; a particle, once thrown, is never touched
// again: where it is, how big and how turned, follows from its start values and its age, and the
// graphics card works that out (as the game's effects/particle.fx does). Its colour is its texture
// times a "ramp" texture read along its age.
//
// What a particle is was read from the game's particle shader. How an emitter fills a particle from
// the curves was read from the original program by the engine track (docs/engine-answers.md,
// render 9), and particles.cpp follows that account.
#pragma once
#include <map>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "effect_try.h"
#include "gfx.h"
#include "kept_particles.h"  // [partkeep]
#include "linalg.h"
#include "state_hash.h"  // [fxthreads]
#include "textures.h"
#include "view.h"

namespace moho {
class Vfs;
}

namespace render {

// One curve of an emitter blueprint: keys of (x: emitter time in ticks, y: value, z: random spread).
struct EmitterCurve {
  float xRange = 1;
  std::vector<Vec3> keys;
  // The value and the spread at emitter time x: both go linearly from key to key, and stay at the
  // first key's before it and at the last key's after it. No keys: 0.
  void At(float x, float* value, float* spread) const;
};

struct EmitterBlueprint {
  bool ok = false;
  float lifetime = 1;    // of the emitter, in ticks; negative: until it is stopped
  float repeatTime = 1;  // the curves are read at the emitter's age modulo this
  int frameCount = 1, stripCount = 1;  // the texture: frames side by side, strips one below the other
  int blendMode = 0;     // 0 alpha, 1 darkens (what is there x (1 - colour)), 2 "modulate 2x inverse",
                         // 3 adds, 4 premultiplied alpha, 5 refracts
  bool localVelocity = false, localAcceleration = false, gravity = false;
  bool alignRotation = false, alignToBone = false, flat = false, interpolateEmission = true;
  bool emitIfVisible = true, createIfVisible = false, snapToWaterline = false, onlyEmitOnWater = false;
  bool resistance = false;  // particles are slowed as by air (ResistanceCurve says how much)
  // The visuals track's flipbooks (not the original's): TextureGridAnimate runs a particle's frames
  // across the whole Framecount x Stripcount grid (left to right, then down), from its strip's first
  // frame, stopping at the last one or, with TextureGridLoop, starting again; TextureFrameBlend (and
  // every grid) blends each frame into the next instead of stepping.
  bool gridAnimate = false, gridLoop = false, frameBlend = false;
  // More of the visuals track's (the remastered look's; the original's emitters have none of them):
  // NormalTexture: smoke and dust lit by the sun and the sky through this normal map (the frame's
  // place in it as in Texture); RefractionScale: how far a bending particle (blend mode 5, a shock
  // wave's ring) moves what is behind it, times the original's; CollideGround: a particle that
  // falls to the ground stops there (sparks, debris); KeepAtLowQuality: thrown out in full at any
  // effects quality; LightRadius / LightSeconds / LightStrength: the light it throws when started
  // (by default a short emitter that adds its light throws one sized by its particles; strength 0:
  // none).
  std::string normalPath;
  gfx::Texture normals;
  // SixWayTexture (the visuals track's, for smoke baked from a simulation): the flipbook lit from six directions,
  // in two textures of the same layout (Texture's frames and grid): Texture holds the light maps from the right
  // (red), the top (green) and behind (blue), and the alpha; SixWayTexture those from the left (red), below (green)
  // and the front (blue), and in its alpha how hot it glows (0 none .. 1 white hot). Right and top are the frame's
  // as rendered, behind and front away from the eye and toward it (Unity's six-way layout); the frames are stored
  // upright, as rendered (the game's own particle textures are drawn turned over: these are turned back). The light
  // maps are stored as a screen shows colours (gamma 2.2; an sRGB format is read the same), the two alphas as they
  // are. The smoke's colour is its RampTexture's, all of it (so it can grey with age); SixWayEmission: how bright its
  // glow is (1). Drawn lit in either look (docs/render-smoke.md: the packing).
  std::string sixWayPath;
  gfx::Texture sixWay;
  float sixWayEmission = 1;
  // [motionblend] (the visuals track's simulated flipbooks, 2026-11-04) MotionTexture: each frame's motion to the next, in the
  // same grid as Texture: red the frame's x (right), green its y (down), 0.5 none, as the frame's own uv times MotionStrength
  // (the largest offset, as a share of a frame); blue and alpha not read. With it a blended frame is read moved back along
  // its motion by how far the blend has gone, and the next one forward by what is left of it, so that the frames between
  // flow instead of crossfading.
  std::string motionPath;
  gfx::Texture motion;
  float motionStrength = 0;
  float refractionScale = 1;
  bool ours = false;  // [deathtest] its file is one of the visuals track's
  Vec3 tryColor;      // (Particles::Try; 0: its own)
  bool collideGround = false, keepAtLowQuality = false;
  float lightRadius = 0, lightSeconds = 0, lightStrength = 1;
  // (volume explosions, volume_blasts.h) VolumeReplaces: what the blast's volume draws in its place (a nuke's fireball and
  // plume): not thrown out while World::volumeExplosions is on (Particles::volumesOn)
  bool volumeReplaced = false;
  // VolumeReplaces = "inside": shared with explosions too small for a volume; started as ever, and taken back when a
  // volume is born over it within a moment of it (Particles::VolumeBorn, volume_blasts.h)
  bool volumeInside = false;
  float largestSize = 0;  // the largest size its size curves give (for the light it throws)
  // (Particles::HotEmitters, the first time it is asked: -1 not known yet, 1 its glow is a hot colour, and that colour)
  mutable int warm = -1;
  mutable Vec3 warmColor;
  std::string textureFile;      // [cardfade] the file its texture was read from (the effects' look chooses)
  mutable int cutAtSides = -1;  // [cardfade] whether its texture's smoke is cut off at its frames' sides (-1: not measured yet)
  // Whether its file's name says it is a fire (flames, embers, something burning: a wreck's, a damaged unit's, a
  // napalm's), not a warm glow of something else (build sparks, a warp-in, an engine): Particles::Hot::fire.
  bool fire = false;
  // [statuslights] Whether it is one of the game's small signal lamps (/effects/emitters/light_*: a structure's
  // BlinkingLightsFx, red while its army's mass or energy store runs low, green, yellow; the beacons' blinkers):
  // Particles::statusLights.
  bool status = false;
  // [hoverglow] Whether it is the Cybran gunships' hover exhaust (cybran_hover_01_emit: the movement effect Hover04 of
  // the Renegade, the Jester and the Wailer): Particles::hoverExhaust.
  bool hoverExhaust = false;
  // [dustnight] Whether it is dust of the ground itself: what a unit's treads, feet, landing or take-off kick up and what a
  // shell throws up where it lands (the terrain types' emitters /effects/emitters/tt_* and tti_*, and dust_cloud_*; not
  // the water's): Particles::dustNight.
  bool groundDust = false;
  // [harbourfoam] Whether it is the foam that stands round what lies still on the water (water_idle_ripples_*: the terrain
  // types' SeaIdle01 and 02: ships and hover tanks at rest, torpedo launchers, the shipyards' above all): Particles::harbourFoam.
  bool harbourFoam = false;
  // [wetdust] the dust the game's terrain types raise under what moves (tt_<type>_groundkickup, footfall, hover, landing, takeoff; not
  // snow's or water's): Particles::moveDust, stepDust.
  bool moveDust = false, kickDust = false;
  bool aeonPool = false;  // [aeonbuild] one of the newer build look's drops over the pool (aeonPoolLeft)
  int sortOrder = 0;
  float lodCutoff = 0;      // an emitter that hangs on something throws nothing out farther from the camera (0: no limit)
  float longestLife = 1;    // the longest a particle of it can live, in ticks
  std::string texturePath, rampPath;
  gfx::Texture texture, ramp;
  EmitterCurve xDirection, yDirection, zDirection, emitRate, particleLifetime, velocity, xAccel, yAccel, zAccel, xPos, yPos, zPos,
      size, startSize, endSize, initialRotation, rotationRate, frameRate, textureSelection, rampSelection, resistanceCurve;
};

class FxMirror;  // [fxmirror] fx_mirror.h

class Particles {
 public:
  Particles(gfx::Device* device, const moho::Vfs* vfs, TextureCache* textures) : device_(device), vfs_(vfs), textures_(textures) {}
  ~Particles();  // [keepdefault] (the kept particles' card buffer let go of: a world made by WorldPicture::Open sits on the
                 // real device, which only a LoadingDevice's LetGo would have cleared)
  Particles(const Particles&) = delete;
  Particles& operator=(const Particles&) = delete;
  bool Init(std::string* error);

  // The map's water, for emitters that keep to its surface: its level, and the ground's height at a
  // place. Without it there is no water.
  void SetWater(float level, std::function<float(float, float)> groundHeight);
  // Emitters started from now on read the remastered effects' files where there are some
  // (effect_files.h); false: always the game's. The world sets it from its effects look.
  bool remastered = true;
  bool aeonBuild = false, aeonDomes = false, aeonGold = false;  // [aeonbuild] (World::aeonBuild, EnergyShields::aeonDomes: AeonNewFile)
  bool volumesOn = false;  // (volume explosions: emitters whose blueprint says VolumeReplaces are not started)
  // (volume explosions) VolumeReplaces = "inside": whether a volume born within a moment of `when` is over `at` (an
  // emitter started then is not started); and a volume born (or grown): the emitters of that kind started within
  // `seconds` of `born` under it are stopped, and what they threw is let go of.
  std::function<bool(Vec3 at, double when)> volumeCovers;
  // [aeonbuild] how wide an Aeon pool there still is, of its first width (1 full, 0 used up): the drops over it (the emitters
  // of the newer build look that hang on the pool) start within it, fewer as it shrinks.
  std::function<float(Vec3 at)> aeonPoolLeft;
  void VolumeBorn(Vec3 at, float radius, double born, float seconds);

  // Starts an emitter of that blueprint ("/effects/emitters/x_emit.bp") there. Returns its handle;
  // 0 when the blueprint cannot be read (reported once). `startedAt`: when it began, if that was
  // before now (seconds, on Update's clock; negative: now). `attached`: it hangs on something (a
  // unit's bone, a shot) and the caller will Move it; only such emitters mind their LODCutoff.
  // `faction` ("uef", "aeon", "cybran", "seraphim"; "": none): whose the thing it is made on or at is.
  // In the remastered look the blueprint is read first from the visuals track's folder of that faction
  // beside the shared one (effect_files.h); its textures are read by the paths it names, as always.
  // [fogflash] `hidden`: made on something the army the picture is for does not see now - it starts hidden (as Hide), and
  // throws no flash of light (a muzzle flash in the fog lit the ground round a unit not drawn: Chris's "Cybran flicker")
  uint32_t Start(const std::string& blueprint, Vec3 position, const Quat& orientation = {}, float scale = 1, double startedAt = -1,
                 bool attached = false, const std::string& faction = std::string(), bool hidden = false);
  // Where an emitter is now (one that sits on something that moves).
  void Move(uint32_t emitter, Vec3 position, const Quat& orientation);
  // What the game's scripts change on an emitter: its size (ScaleEmitter), and one of its
  // parameters by the engine's name for it (SetEmitterParam: LIFETIME, REPEATTIME, SCALE, LODCUTOFF,
  // EMITIFVISIBLE; names it does not act on are ignored).
  void SetScale(uint32_t emitter, float scale);
  void SetParam(uint32_t emitter, const std::string& name, float value);
  // A script's SetEmitterCurveParam(name, height, size) on a running emitter: that curve of this
  // emitter alone ("Y_POSITION_CURVE", "ROTATION_RATE_CURVE", ...) becomes the one value `height`
  // with the random spread `size`, for all of the emitter's time, as the original does it (a new
  // curve with that one key: docs/engine-answers.md).
  void SetCurve(uint32_t emitter, const std::string& name, float height, float size);
  // A script's ResizeEmitterCurve(name, ticks): that curve of this emitter alone runs over so many ticks, its keys moved
  // along with its range.
  void ResizeCurve(uint32_t emitter, const std::string& name, float ticks);
  // The emitter throws out no more; what it threw lives out its time.
  void Stop(uint32_t emitter);
  bool Running(uint32_t emitter) const;
  // [fxlean] Running, Move and Hide with one lookup of the emitter (the effects ask all three of each of theirs every
  // frame: ten thousand late in a full game). False, and nothing done: not running. `position` and `orientation` (both
  // or neither) as Move takes them, `hidden` as Hide; null: left as they are.
  // `jumped` ([fxstill]): it was not placed for some frames and is put where it belongs now: it starts there, not along
  // the way from where it was left (as one seen again, Hide).
  // `farCutoff` ([fxfar]), when asked for: the cutoff past which this emitter throws nothing and nothing else asks where it
  // is either; 0 where there is none, where it still has particles to give birth to, or where its light is read (HotEmitters).
  bool Placed(uint32_t emitter, const Vec3* position, const Quat* orientation, const bool* hidden, bool jumped = false, float* farCutoff = nullptr);
  // [fxfar] That emitter stays where it is while what it hangs on may move on, until it is Placed again. Should a view see it
  // meanwhile (a camera that leaps, a view just opened: the one who left it judged by the frame before), it waits: it throws
  // nothing from the old place, and makes its last ticks up, as any that was out of sight, once it is Placed.
  void Left(uint32_t emitter);
  // [fxstill] Does that emitter throw particles only where a view sees it (its blueprint's EmitIfVisible)?
  bool EmitsOnlySeen(uint32_t emitter) const;
  // [heldworld] How long an emitter of that blueprint has something to show, in ticks from its start: its own lifetime and
  // the longest its last particles live. Below 0: until it is stopped. 0: the blueprint cannot be read (nothing would start).
  // (Effects::QueueHeld asks before it knows whose the emitter is: the longest of the shared blueprint's and, in the
  // remastered look, each faction's own.)
  float ShowsFor(const std::string& blueprint);
  // Does that emitter glow (its particles add their light)? Then `rampPath` is its colour ramp's
  // file and `scale` how large a script has made it.
  // The scale an emitter was given (1 when it was not, or it is not running).
  float ScaleOf(uint32_t emitter) const;
  // [shotlight] `picture` given: its particles' picture (the file drawn), and `rampPath` is then the file drawn, too.
  bool Glows(uint32_t emitter, std::string* rampPath, float* scale, std::string* picture = nullptr) const;
  // While hidden an emitter throws nothing out, and makes nothing up afterwards (what it hangs on
  // is not seen by whom the picture is for).
  void Hide(uint32_t emitter, bool hidden);

  // Moves time on to `now` (seconds): emitters throw out what is due, and end. With `view`, an
  // emitter whose blueprint says EmitIfVisible throws nothing out while it is out of the picture
  // (or, hanging on something, farther away than its LODCutoff); when it is seen again it makes up
  // the last ticks it missed.
  void Update(double now, const View* view = nullptr);
  // [views] The frame's views, all of them, while a frame has several (a split screen, a picture in the picture, the
  // second window's view: WorldPicture::DrawViews sets them before the first view's Update and takes them away after the
  // last). Update runs once a view, the first view first, and its rules are the original's for one camera: an emitter out
  // of the picture waits, one whose blueprint says CreateIfVisible and that was never in it is stopped for good, as is one
  // whose time ran out unseen. By the first view alone that stopped, before any further view was asked, every explosion
  // and muzzle effect of such a blueprint (172 of the game's 2724, the units' death explosions among them) that only a
  // further view showed (review of 2026-11-09, effects 4). With these, "out of the picture" means out of every one of
  // them, and too far for its LODCutoff means too far from every one's eye. Empty: `view` alone, as with one view.
  std::vector<View> frameViews;
  // [restart] (World::RestartGame, the interface's request 45 R1) A new game on the same map: every emitter and particle let
  // go of at once, the flashes and the hot air with them, the clock back at 0 and the random numbers begun again as at
  // first. The handles go on counting (one kept from before names nothing: Running says no), the blueprints read stay read.
  void Clear();
  // Draws every living particle into the current pass, which must be the scene's.
  // Into a pass that has the scene's colour alone: the particles test the scene's depth themselves
  // (`sceneDepth`, with `zNear` the camera's near distance), sample by sample, and fade over
  // `soften` world units where they are about to meet something solid.
  void Draw(const View& view, gfx::Texture sceneDepth, float zNear);
  float soften = 0.6f;

  // --- the modern look's lit smoke and heat shimmer (World::litSmoke, smokeShadows, heatShimmer) ---
  // Lit smoke: Draw lights smoke and dust (what covers what is behind it, not what adds light) as a volume: the
  // sun through the shadow maps, the clouds' shadow and the smoke's own (smoke.h, when its map is drawn this
  // frame), the small lights (the lights' buffer bound, lights.h), and its thickness toward the sun read from its
  // texture. Through pipelines of its own, made the first time (where they cannot be, smoke stays as it was).
  // `smokeDensity`: how dark the light going through a puff makes it; `smokeSmallLights`: how strongly the small
  // lights light it.
  bool litSmoke = false;
  float smokeDensity = 2.0f, smokeSmallLights = 1.0f;
  // [smoke air light] With litSmoke: in thick air (fog) and at night the lit smoke is lit by the air's own light too, so
  // that it never reads darker than the air it hangs in (dark smoke excepted; particles.cpp, SmokeAirLight). Set by the
  // world each frame (World::smokeAirLight).
  bool airLight = false;
  // [cardfade] (2026-12-20) Some of the original's smoke runs on to the side of its picture and stops there: against an even sky the
  // card's straight sides showed (a Monkeylord's beam on its target in a storm, microwave_laser_end_03). Over 0: such a card fades
  // out over this share of it at each side (0.15 is enough: the world's, World::cardFade). 0: as it was drawn.
  float cardFade = 0;
  // [cardround] (12-22) Such a card fades out toward a circle in its middle, not toward its four sides: where many upright cards stand on
  // one spot (a wreck's smoke in a night battle) their sum still showed as a square, however soft each one's sides were.
  bool cardRound = false;
  // Before Draw, when the smoke's shadow is drawn first: drops what is over and hands the rest to the card (Draw
  // does it itself otherwise). Then the smoke as the sun sees it, into the current pass (the smoke's shadow map's,
  // smoke.h), with the map's view.
  // [gatherpool] On how many threads: 1 on the frames' alone, n that many runs of the work, 0 as many as the pool has threads
  // and the frames' (from 8,192 particles kept on). What comes out is the same to the byte: each set is gone through by one
  // thread, and each lands where it did. The viewer's --gather-threads.
  int gatherThreads = 0;
  // [partkeep] (kept_particles.h) The particles stay on the card from frame to frame, and only the newborn are sent: a large
  // battle's are 20 MB, written anew each frame without it and read from main memory by every pass that draws them. The
  // picture is the same. As before where the device has no card buffers, and, until the next Clear, once more of them lived than
  // fit that way (some 1.5 million) or no buffer could be made.
  // liveParticles then counts a few that are over too. The viewer's --particles-kept. MOHO64_DEBUG_PARTKEEP: what lies on
  // the card held against what lives, each frame.
  // [keepdefault] on by default from 12-15 (late in replay 42 from far up: the frame's thread -2.25 / -2.0 ms, the card 8.1 -> 5.3 ms;
  // the pictures the same; MOHO64_DEBUG_PARTKEEP 0 sets differ late in it). The viewer's --no-particles-kept as before.
  bool keepOnCard = true;
  void Gather();
  void DrawSmokeShadow(const View& sunView);
  // [fxmirror] The particles as the water mirrors them (World::waterFxMirror; fx_mirror.h): before Draw, into the
  // mirrored picture's pass (FxMirror::Begin), with the view it gave. All but what bends or darkens what is behind it
  // and what lies flat; smoke lit as Draw lights it (the lights and shadow maps bound as for Draw). It gathers the
  // particles as the smoke's shadow pass does (Draw then finds them gathered). MirrorReady: its pipelines made now
  // (false: they cannot be).
  void DrawMirror(const View& mirrored, const FxMirror& mirror);
  bool MirrorReady();
  // (how many particles live now: gathers them if that is not done yet this frame, as DrawMirror would)
  int Gathered() {
    if (!gathered_) Gather();
    return liveParticles;
  }
  // What is hot (lit smoke's fires, heat shimmer): the emitters running now whose particles add light in the colour
  // of something hot and that last (a fire on a damaged unit, an engine's exhaust: not an explosion's burst,
  // which throws a flash), the `most` nearest to `near`. `rampGlow` gives a ramp texture's colour (the world
  // sets it: Lights::RampGlow); without it nothing is hot.
  struct Hot {
    Vec3 position;
    float size;      // as large as its particles
    Vec3 color;      // its glow's, linear
    uint32_t id;
    bool moving;     // on something that flies fast (a missile)
    bool fire;       // a fire by its blueprint's name (EmitterBlueprint::fire): what may burn the ground under it
  };
  void HotEmitters(Vec3 near, size_t most, std::vector<Hot>* out);
  std::function<Vec3(const std::string&)> rampGlow;
  // Heat shimmer: `heat` set, a fresh explosion leaves hot air for a moment and a lasting fire or exhaust has it
  // over it; PrepareHeat (after Draw, out of a pass) says whether any of it is to be drawn this frame, DrawHeat
  // draws it over the picture as it is (`behind`, one sample a pixel), into the scene's colour. `heatBend`: the
  // most it bends, in pixels of a picture 1080 high (as many more as the picture is higher); `heatRise`: how fast its
  // waves rise.
  bool heat = false;
  float heatBend = 2.0f, heatRise = 3.0f;
  bool PrepareHeat(const View& view);
  void DrawHeat(const View& view, gfx::Texture behind, gfx::Texture sceneDepth, float zNear);
  // The particles that bend what is behind them (the original's blend mode 5: the shimmer over heat,
  // a shock wave's ring): after Draw, into the scene's pass, with the picture as it was just before
  // (one sample a pixel). `Bending()`: are there any, after the last Draw.
  bool Bending() const { return bending_; }
  void DrawBending(const View& view, gfx::Texture behind, gfx::Texture sceneDepth, float zNear);

  // The effects quality setting: the share of particles emitters throw out (1 all; 0.5 for a slower
  // card), but for those whose blueprint says KeepAtLowQuality.
  float quality = 1;
  // [emitahead] Where a moving emitter's particles are born. An emitter throws a tick's particles when that tick of its
  // own time begins, their births spread over the tick (InterpolateEmission). Before, they were laid along the way it
  // had come during the tick BEFORE: each was born where its emitter had been a tick earlier, so a trail, an exhaust
  // or a glow hung a tick's travel behind what carried it (a gunship's glow about a world unit behind the craft)
  // whenever the clock and the game's beats ran in step, as they do in a game. The original lays a tick's particles
  // between the two beats its picture is blended from, so they are born where the thing is drawn. On: what is thrown
  // for a moment still to come waits with its emitter and is born at the frame that moment comes, where the emitter
  // is then (between its places at the last frame and at this one, by the moment); an emitter that is stopped or
  // hidden first gives birth to none of them, and one whose own time is over stays until its last are born. The
  // numbers drawn at random are the same and in the same order, and an emitter that stands still throws exactly as
  // before. Off: as before (viewer --emit-behind).
  bool emitAhead = true;
  // The light of flashes and explosions (the remastered look's): what emitters started lately throw.
  // The world turns each into a small light, fading over its time; `color` it fills in from `ramp`
  // the first time (colored).
  struct Flash {
    Vec3 position;
    double born = 0;
    float seconds = 0.3f, radius = 4, strength = 1;
    std::string ramp;
    Vec3 color;
    bool colored = false;
  };
  std::vector<Flash> flashes;
  double Now() const { return now_; }
  // [deathtest] (the map tool's death test; a game has none of it) Emitters played otherwise than their files say, in the
  // remastered look, by blueprint path as Vfs::Normalize has it: not at all, larger, slower, stronger, in another colour.
  using Try = EffectTry;  // effect_try.h
  // Clears all that plays.
  void SetTries(const std::unordered_map<std::string, Try>& tries);
  // While set: every emitter asked for in the remastered look, in the order they first came.
  using Played = EffectPlayed;
  std::vector<Played>* played = nullptr;
  // The modern look: how much brighter than its texture a particle that adds its light is (it is
  // light, and the picture's last pass brings it back into what a screen shows).
  float glow = 2.5f;
  // [statuslights] (Chris's second test of 2026-11-04: "random red / orange flashes at factories ... when units are being
  // built", the red stars over a naval factory) the game's signal lamps (EmitterBlueprint::status: the factories' red
  // blinker while their army's mass or energy store runs low, which a busy base at 35 minutes does again and again, the
  // yellow and green ones) times this of `glow`: 0.4, as bright as the original draws them, not a 2.5-fold star that
  // blooms (1: as before, viewer --status-lights old). Their colours and beat are the game's: they tell the player of a stall.
  float statusLights = 0.4f;
  // [hoverglow] (Chris, 2026-11-18, on a picture of the Renegade and the Wailer in flight: "Tone it down") the Cybran
  // gunships' hover exhaust: six flat red glows a tick, each about the aircraft's size, laid over one another; at 2.5
  // times their texture they summed to a white-hot blob as big as the aircraft, by day and by night. Times this of
  // `glow` (1: as before, viewer --hover-exhaust old).
  float hoverExhaust = 0.3f;
  // [dustnight] (found 2026-11-18 on a night look at the UEF's land units: every tracked vehicle drew a pale plume
  // behind it, three times as bright as the ground it came from; by day the same dust is as dark as that ground) the
  // share of the night's air light ([smoke air light], below) that the ground's dust takes. That light keeps smoke from
  // reading as a dark line against the night's pale haze; dust hugs the ground and is seen against it, and at the
  // haze's full colour it glowed. 1: as before (viewer --dust-night old).
  float dustNight = 0.3f;
  // [harbourfoam] How dense the foam round what lies still on the water is in the modern look, of what the game's emitter says.
  // The modern look blends in linear light and its sea is darker than the original's: a thin white over it comes out much
  // brighter than in the original, a pale cloud beside every shipyard. 0.15: about as faint as there (Chris, 2026-12-24, on
  // the pictures: "Yes, weaker"). 1: as the emitter says (viewer --harbour-foam old).
  float harbourFoam = 0.15f;
  // [wetdust] How much shows of the game's own dust under what moves, 0..1: `moveDust` what the weather leaves of it (the World says it
  // each frame: as our own movement dust, which it stands under; it stayed bright and dry in a storm), `kickDust` of the dust kicked up
  // on the way alone, on top of that (1: all, as before; our own is raised at the same places).
  float moveDust = 1, kickDust = 1;
  int liveParticles = 0;  // after the last Draw
  int liveEmitters = 0;   // after the last Update
  int quietEmitters = 0;  // of those: out of sight or too far away in the last Update
  float cpuMs = 0;        // Update and Draw on the processor, averaged over the last frames
  // [fxthreads] (checks) the emitters as Effects::Update leaves them: where, turned, scaled, stopped, hidden
  void HashInto(StateHasher* h) const {
    h->Add(static_cast<uint64_t>(emitters_.size()));
    for (const Emitter& e : emitters_) {
      h->Add(e.id), h->Add(e.position), h->Add(e.positionBefore), h->Add(e.frameBefore), h->Add(e.orientation);
      h->Add(e.scale), h->Add(e.stopped), h->Add(e.hidden);
    }
  }

 private:
  // As the shaders read it: five rows of four numbers.
  struct Particle {
    float position[3], rotation;
    float velocity[3], rotationRate;      // per second
    float acceleration[3], startTime;     // per second squared; seconds
    float lifetime, size, sizeRate, frameRate;
    float stripV, rampV, drag, unused;    // drag: how fast it is slowed, per second (0: not at all)
  };
  struct Set {  // the particles of one blueprint: one texture, one ramp, one way of blending
    const EmitterBlueprint* blueprint = nullptr;
    std::vector<Particle> particles;
    KeptParticles<Particle>::Place place;  // [partkeep]
  };
  struct Pending {  // [emitahead] a particle thrown for a moment still to come
    Particle p;
    Vec3 from;          // where its emitter was when it was thrown: its place is counted from there
    uint8_t snap = 0;   // the water's surface: 0 nothing, 1 laid on it, 2 kept under it, 3 kept over it
    bool collide = false;  // its ground's height is read where it is born
  };
  struct Emitter {
    uint32_t id = 0;
    const EmitterBlueprint* blueprint = nullptr;
    Set* set = nullptr;
    Vec3 position, positionBefore;  // now, and at the tick before (emission is spread between the two)
    Vec3 frameBefore;               // [emitahead] at the frame before
    std::vector<Pending> pending;   // [emitahead] thrown, not yet born
    Quat orientation;
    float scale = 1;
    float trySize = 1;  // [deathtest] (beside what its script makes of it)
    float lifetime = 1, repeatTime = 1, lodCutoff = 0;  // the blueprint's, or what a script set
    bool emitIfVisible = true;
    bool attached = false;
    double started = 0;
    int ticksDone = 0;   // of its own time, in tenths of a second
    float aeonLeft = 1;  // [aeonbuild] (the least there was left of its pool: a neighbour begun later does not bring its drops back)
    float carry = 0;     // the fraction of a particle left over from the last tick
    bool stopped = false;
    bool hidden = false;
    bool left = false;  // [fxfar] (Left)
    // curves a script set on this emitter in place of its blueprint's (SetCurve)
    std::vector<std::pair<EmitterCurve EmitterBlueprint::*, EmitterCurve>> curves;
  };
  struct Inside {  // (VolumeReplaces = "inside") an emitter of that kind started lately
    uint32_t id = 0;
    Vec3 at;
    double started = 0;
    std::string path;
  };
  std::vector<Inside> inside_;
  const EmitterBlueprint* Blueprint(const std::string& path, const std::string& faction);
  Emitter* Find(uint32_t id);
  void Emit(Emitter* emitter, int tick);
  static constexpr int kMostLiving = 4000000;  // (320 MB of them; the largest battles have a few hundred thousand)
  int room_ = kMostLiving;                     // how many may still be born in this Update
  void Release(Emitter* emitter, double before, double now);  // [emitahead] what of its pending is due is born
  float Random();  // 0..1

  gfx::Device* device_;
  bool FadesAtSides(const EmitterBlueprint& bp);       // [cardfade]
  std::map<std::string, bool> cutTextures_;            // [cardfade] textures measured already (file, frames, strips)
  const moho::Vfs* vfs_;
  TextureCache* textures_;
  gfx::Pipeline pipelines_[4];  // alpha, darkening, adding, premultiplied
  gfx::Buffer buffer_;
  // [partkeep] the card's own buffer of them, and which of the two this frame's draws read
  gfx::Buffer cardBuffer_, drawn_;
  KeptParticles<Particle> kept_;
  std::vector<KeptParticles<Particle>::Set> keptSets_;
  std::vector<KeptParticles<Particle>::Range> keptSend_;
  std::vector<gfx::BufferRange> keptRanges_;
  bool keeping_ = false;             // (the last Gather was GatherKept's)
  std::vector<Particle> keptCheck_;  // (checks: what lies on the card)
  std::vector<std::vector<Particle>> keptBefore_;  // (checks: each set's that live, by its particles before Step)
  uint64_t keptFrames_ = 0, keptSent_ = 0, keptLive_ = 0, keptFaults_ = 0, keptNot_ = 0;
  bool keptGivenUp_ = false;
  bool GatherKept();
  void CheckKept();
  // lit smoke and heat shimmer (made the first time they are wanted)
  gfx::Pipeline litPipelines_[2];  // alpha, premultiplied
  gfx::Pipeline shadowPipeline_, heatPipeline_;
  bool litTried_ = false, litMade_ = false, heatTried_ = false;
  bool LitReady();
  // [fxmirror] the mirrored variants (alpha, adding, premultiplied; lit smoke's alpha, premultiplied), made the first time
  gfx::Pipeline mirrorPipelines_[3], mirrorLit_[2];
  bool mirrorTried_ = false, mirrorMade_ = false;
  const FxMirror* mirror_ = nullptr;  // (during DrawMirror)
  bool HeatReady();
  static bool Smoky(const EmitterBlueprint& bp, bool darkening);
  bool gathered_ = false;  // Gather has run since the last Update
  float gatherMs_ = 0;
  struct Puff {  // a fresh explosion's hot air
    Vec3 position;
    double born;
    float radius;
  };
  std::vector<Puff> puffs_;
  gfx::Buffer heatBuffer_;
  std::vector<float> heatRows_;
  int heatCount_ = 0;
  std::unordered_map<std::string, std::unique_ptr<EmitterBlueprint>> blueprints_;
  std::unordered_map<std::string, Try> tries_;  // [deathtest]
  std::unordered_map<const EmitterBlueprint*, std::unique_ptr<EmitterBlueprint>> tried_;  // (the files' own -> as tried)
  std::vector<gfx::Texture> triedRamps_;
  const EmitterBlueprint* Tried(const EmitterBlueprint* bp, const Try& t);
  std::unordered_map<std::string, bool> factionFiles_;  // "<path>|remastered|<faction>" -> has the faction its own file
  std::unordered_map<const EmitterBlueprint*, std::unique_ptr<Set>> sets_;
  std::vector<Set*> order_;  // the sets in drawing order
  std::vector<Emitter> emitters_;
  std::unordered_map<uint32_t, size_t> index_;  // emitter id -> its place in emitters_
  std::vector<std::pair<size_t, size_t>> spans_;  // per set of order_, from the last Draw: first row, particle count
  bool bending_ = false;
  void DrawSets(const View& view, int pass, gfx::Texture behind, gfx::Texture sceneDepth, float zNear);
  uint32_t nextId_ = 1;
  uint32_t seed_ = 0x2545f491u;
  double now_ = 0;
  float updateMs_ = 0;
  bool haveWater_ = false;
  float waterLevel_ = 0;
  std::function<float(float, float)> groundHeight_;
};

}  // namespace render
