// The frame: a plain description of the world at one simulation tick. It is all the renderer ever
// sees of the simulation. Today a frame is filled from a tick recording; later the running simulation
// fills the same structure and hands over two consecutive ticks, which the renderer blends for display.
//
// A recording gives the units only; the running simulation also gives bone poses, projectiles and
// beams. It will grow further (props that changed, emitters, decals, shields, what each army can
// see); additions go at the end of the structs so both sides can be updated one after the other.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace render {

// What the army the picture is for knows of a place of the map (the sight grid, SimFrames::TakeSight).
// ([fogwar] SimFrames makes it from the vision circles as the original draws its fog: radar, sonar and omni play no
// part in it, and it sets kSightRadar / kSightSonar no more; SightShade still reads them from a grid that has them)
enum SightBits : uint8_t {
  kSightRadar = 1,    // radar or omni covers it now
  kSightSonar = 2,    // sonar covers it now (which tells of what is on or in water)
  // [fogwar] how much of the place a vision circle clears, 0..15 (bits 2..5; kSightShareShift): the fog's soft edge
  // (SimFrames' grid from the vision circles sets it; 0 with kSightNow set: wholly, as a grid without it says)
  kSightShare = 0x3c,
  kSightEver = 0x40,  // it has been seen at some time
  kSightNow = 0x80,   // it is seen now
};
constexpr int kSightShareShift = 2;  // [fogwar]

struct FrameUnit {
  uint32_t id = 0;         // the game's entity id; bits 20 to 27 are the army index
  uint32_t blueprint = 0;  // index into Frame::blueprints
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};  // quaternion x, y, z, w
  float health = 0, maxHealth = 0;
  float fractionComplete = 1;           // below 1 while under construction
  uint32_t layer = 0;                   // 1 land, 2 seabed, 4 sub, 8 water, 0x10 air, 0x20 orbit
  bool dead = false;
  bool beingBuilt = false;
  bool stunned = false;                    // [stunmark] a stun of its runs (Unit:SetStunned)
  bool hangs = false;                      // [iconrules] it hangs on another unit (docked, loaded, stored)
  uint32_t underlay = 0;                   // [underlay] the picture under its symbol, a campaign objective's ring (its name's index into Frame::blueprints; 0: none)
  uint32_t hangsOn = 0xffffffffu;          // the blueprint of what it hangs on (index into Frame::blueprints; 0xffffffff: none, or not a unit)
  uint32_t hitTick = 0;  // [hitblink] the last beat its health was below the beat before's (0: never; SimFrames)
  // How far its work is (a build, an upgrade, an enhancement), 0..1; 0: none. And whether the
  // player has paused it.
  float workProgress = 0;
  // [silobar] The simulation says it is at work on something (it builds, upgrades, takes an enhancement, makes a missile for its
  // silo, repairs, captures or reclaims, or a factory it carries builds): workProgress is that work's, not the time a weapon
  // takes to reload, which the scripts show in the same number. False where nothing says it (a recording).
  bool atWork = false;
  // [charge] How far its first weapon is loaded, 0 right after a shot .. 1 it may fire (the weapon's fire clock: a shot
  // begins with it, also one that charges first). 1 too for a unit without one, for a weapon fired by hand alone (it keeps no
  // clock) and where nothing says it (a recording).
  float charge = 1;
  // Its shield, when it carries one (a generator's bubble, a personal shield): whether it has one
  // at all, and how much of it is left, 0..1, as the shield's script last said (0 with a shield:
  // it is down or switched off).
  bool hasShield = false;
  float shieldRatio = 0;
  float fuelRatio = -1;  // [fuelbar] how much of its fuel is left, 0..1; -1: it uses none (or nothing says it, a recording)
  bool paused = false;
  // ([pausemark] ui request 42) its toggles: those it has (RULEUTC_ bits, as scripts changed them) and their state (bit n set:
  // toggle n on; the engine's UnitView::scriptBits). The original marks an allied unit with a toggle switched off as paused.
  uint32_t toggleCaps = 0, scriptBits = 0;
  // A toggle of its switched off, as the original's icon pass reads it (0x85be34..0x85befa): the shield (cap 1) with its bit
  // clear, or production, intel, jamming, stealth, cloak or the generic toggle (caps 4, 8, 0x10, 0x20, 0x40, 0x100) with theirs set.
  // ([stealthlook] Chris's big test) the counter-intel it has and has switched on, as the simulation holds it ([plainveil]
  // EntityIntel, not the switch alone): 1 radar stealth, 2 sonar stealth, 4 cloak; and the radius of the radar stealth field it gives
  // off now (0: none)
  uint8_t intelOn = 0;
  float stealthField = 0;
  bool ToggledOff() const { return ((toggleCaps & 1) != 0 && (scriptBits & 1) == 0) || (scriptBits & toggleCaps & 0x17c) != 0; }
  // Its treads' scroll (the engine's UnitView::scrollPrev / scroll: the two amounts before and after this
  // beat's step, unwrapped; [0] the tread on its +x side, [1] the -x side), and at the moment drawn
  // (BlendUnits: the newer beat's step from scrollPrev to scroll, as the original's renderer blends it).
  float scrollPrev[2] = {0, 0}, scroll[2] = {0, 0};
  float treads[2] = {0, 0};
  // What the army the picture is for knows of it (the engine's ReconBits: 1 radar, 2 sonar, 4 omni,
  // 8 seen now, 0x10 seen at some time, ...). 0xff: the picture is for no one army, everything shows.
  uint8_t recon = 0xff;
  // The mesh blueprint its script set on it in place of its own (index into Frame::blueprints; 0:
  // none). A personal shield sets the unit's shielded mesh while it is up.
  uint32_t mesh = 0;
  bool Seen() const { return (recon & 8) != 0; }
  bool Blip() const { return (recon & 8) == 0 && (recon & 7) != 0; }  // known by radar, sonar or omni only
  bool SeenBefore() const { return (recon & 8) == 0 && (recon & 0x10) != 0; }  // not seen now, but it was
  // Its bones that do not stand at rest, as spans of Frame::bones: at this frame's beat, and at the
  // beat after it (the picture shows the pose Frame::blend of the way from one to the other).
  // Both empty: the unit stands in its model's rest pose.
  uint32_t firstBone = 0, boneCount = 0;
  uint32_t nextFirstBone = 0, nextBoneCount = 0;

  uint32_t Army() const { return (id >> 20) & 0xff; }
};

// One bone of a unit that is not at rest: its place and rotation in the unit's own frame, composed
// down the chain of bones from the unit's origin; positions in world units (the model's scale applied).
struct FrameBone {
  uint32_t bone = 0;  // index in the skeleton of the unit's mesh; a unit's bones are listed in rising order
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};
  bool hidden = false;  // the script has hidden this bone: what follows it is not drawn
};

struct FrameProjectile {
  uint32_t id = 0;
  uint32_t blueprint = 0;  // index into Frame::blueprints (a projectile's is its file's path)
  uint32_t army = 0;       // from 0; 0xff: none
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};
  float velocity[3] = {0, 0, 0};  // world units per second
  // [shellstart] where this beat's step began, as the engine tells it (ProjectileView::previous): for a shell in its
  // first beat the place it was made at (its muzzle; a shell a shell threw: where its parent was), later the place of
  // the beat before. hasPrevious false: not told (a recording): its place less a beat of its speed stands in.
  float previous[3] = {0, 0, 0};
  bool hasPrevious = false;
  bool seen = true;               // by the army the picture is for
  bool hidden = false;            // [projicons] its script hides it from that army (SetViz...; `seen` is then false too)
  // The size its mesh is drawn at, per axis, as the simulation holds it (the engine's
  // ProjectileView::size, docs/engine-answers.md, render 16): the blueprint's UniformScale at
  // launch, grown by its scale velocity every beat, or whatever a script's SetScale / SetDrawScale
  // wrote in its place (the UEF's box of light is sized to what is built in it). The blueprint's
  // UniformScale is NOT applied on top. sized = false: not told (a recording); then the
  // blueprint's own scale is used. growth: what the scale velocity adds a second (between beats).
  bool sized = false;
  // It hit something this beat: its place is where it hit, and it is not moved on between beats
  // (the engine's ProjectileView::stopped; its script ends it at the start of the next beat).
  bool stopped = false;
  float size[3] = {1, 1, 1};
  float growth[3] = {0, 0, 0};
  float age = 0;  // seconds since it was first seen (what fades with time goes by it)
  bool original = false;  // drawn in the original effects' look whatever the world's (the effects stand's side by side)
  // [byunit] the unit that fired it: index into Frame::blueprints of its blueprint id ("uel0202"); 0: not known. A shell a
  // shell threw keeps the first one's. (Several units fire one projectile blueprint - the Striker's and the Pillar's Gauss
  // shell - and the remastered look may draw it each unit's own way: ModelCache::ShotByUnit.)
  uint32_t launcher = 0;
};

// Something a script made that has a mesh and is neither a unit, a projectile nor a prop: a shield's
// bubble, a mark, a piece of a death (the engine's EntityView).
struct FrameEntity {
  uint32_t id = 0;
  uint32_t mesh = 0;     // index into Frame::blueprints: the mesh blueprint's id ("/effects/entities/shield01/shield01_mesh")
  uint32_t army = 0xff;  // from 0; 0xff: none
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};
  float scale[3] = {1, 1, 1};  // the engine's scale x draw scale (a shield's size is its draw scale)
  bool shield = false;
  bool seen = true;            // by the army the picture is for (its place's answer)
  bool original = false;       // drawn in the original effects' look whatever the world's (the effects stand's side by side)
};

// [movedhost] Where a script's entity WITHOUT a mesh is that has moved since it was first seen: no list of things drawn has
// it, and an effect hung on it would stay where it was made (the far ends of the build beams, which the scripts set to
// another spot of the building every third beat, and the sparks on them).
struct FramePlace {
  uint32_t id = 0;
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};
  bool rides = false;  // it hangs on another thing: on the way between two beats too; else it stands where the beat has it
};

// The ground's heights as the simulation changed them (FlattenMapRect: the ground under a structure
// laid flat): the map's grid points [x0, x1] x [z0, z1], their heights in world units, row by row from
// z0.
struct FrameGroundChange {
  int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
  std::vector<float> heights;
};

// How the scenery changed in a beat (the engine's PropEvent): a prop made after the start (wreckage),
// one whose mesh or place changed (a burnt tree, a tree knocked over), one that is gone. A prop of
// the map is named by its index in the map file's list of props.
struct FramePropEvent {
  // (Seen [wrecksseen]: no change of the prop itself: more armies have had it in their sight, `seenBy`)
  // (Pose [wreckpose]: no change of the prop itself: a prop made in an earlier beat is given its pose now)
  enum Kind { Create, Change, Destroy, Seen, Pose } kind = Create;
  uint32_t tick = 0;  // the beat it was told in
  uint32_t id = 0;
  int mapIndex = -1;  // -1: made after the start
  std::string blueprint, mesh;  // mesh: what a script set in place of the blueprint's own ("": nothing)
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};
  float scale[3] = {1, 1, 1};  // the engine's scale x draw scale
  // [wrecksseen] Create, Seen: the armies (bit n: army n, from 0; an ally's sight counts as the army's own) that have had
  // the prop in their sight since it was made, the whole set as it is now, as the engine keeps it (moho::PropsSeen,
  // with Sim::collectPropsSeen set before the first beat). All of them where nothing tells it (a map's own prop, any
  // prop that is not a wreck, a simulation without the switch, a recording): World::wrecksOnceSeen then holds
  // nothing back.
  uint32_t seenBy = 0xffffffffu;
  bool superseded = false;     // [propqueue] (SimFrames' own: a newer change of the prop waits behind it; never handed out)
  // [wreckpose] Create, Pose: the pose the prop was given (a unit's wreck: the pose its unit died in; the original's
  // TryCopyPose, moho::CopiedPoses with Sim::collectCopiedPoses set before the first beat). `pose`: the bones away from
  // rest, in rising order, each against the pose's own place, as a unit's (FrameBone); it never changes afterwards.
  // `poseOwnPlace` (the original's bCopyWorldTransform): the posed mesh stands at posePosition / poseOrientation (the
  // unit's when it died), not at the prop's own place. `posed` false: none (the rest pose).
  bool posed = false, poseOwnPlace = false;
  float posePosition[3] = {0, 0, 0};
  float poseOrientation[4] = {0, 0, 0, 1};
  std::vector<FrameBone> pose;
};

// A weapon's beam while it is on.
struct FrameBeam {
  uint32_t id = 0;
  uint32_t army = 0;
  float start[3] = {0, 0, 0};
  float end[3] = {0, 0, 0};
  // [fogbeam] by the army the picture is for: its firing unit seen now (its unit gone: the place it starts at)
  bool seen = true;
};

// What a script did with an effect in one beat: the engine's EffectEvent (src/sim/sim_view.h,
// which says what each function fills), copied out.
struct FrameEffectEvent {
  enum Kind { Create, Call, Destroy } kind = Create;
  uint32_t tick = 0;        // the beat it happened in
  uint32_t id = 0;          // the effect's own number
  std::string name;         // the function ("CreateEmitterAtBone") or the method ("ScaleEmitter")
  std::string blueprint;    // Create: the emitter / beam / trail blueprint, or the texture
  int army = 0;
  uint32_t entity = 0xffffffff, entity2 = 0xffffffff;  // what it is on, and a beam's other end (0xffffffff: none)
  int bone = -1, bone2 = -1;
  float position[3] = {0, 0, 0};  // Create: where the attach point was
  // Create, with a second entity: where that far end was (the engine says it also for an entity
  // that has no mesh and so is in no list: the hubs of an adjacency's link)
  bool hasPosition2 = false;
  float position2[3] = {0, 0, 0};
  // [fxturn] Create on an entity: the turn of the point it is made at (x, y, z, w; the engine's EffectEvent::orientation,
  // its batch 184): the entity's, with the bone's where one is named, as it was when the place was taken. For a thing that
  // is in no list of the frame (a helper entity without a mesh): Effects::Apply.
  bool hasOrientation = false;
  float orientation[4] = {0, 0, 0, 1};
  bool seen = true;               // Create: the army the picture is for sees that place
  std::vector<float> numbers;
  std::string text, text2;
  bool original = false;  // Create: made in the original effects' look whatever the world's (the effects stand's side by side)
  // Create: whose faction's effects it plays in the remastered look, when the one who made it says so
  // (the effects stand); "": as the thing it is made on or at is (Effects).
  std::string faction;
  // [hitown] Create on a shell (a projectile): its blueprint and the blueprint id of the unit that fired it, indices into
  // Frame::blueprints (0: not a shell's, or not known). Said here because a shell's hit is made by its script at the start of
  // the beat after it struck, and it is gone from that beat's list by then: no frame could say whose hit it was.
  uint32_t shot = 0, shotBy = 0;
  // [devicelost] Given again to a world made anew after the graphics device was lost (Effects::Keep): what it made is
  // made as it was, but it is no news - a scorch laid again is no explosion (no blast's wave, dust or burn).
  bool replayed = false;
};

// What damage, shots' impacts and health changes the simulation had (the engine's HitEvent, ImpactEvent and
// HealthEvent, src/sim/sim_view.h, which says what each field holds: render REQUESTS 36), copied out for the
// looks that answer them: marks on units, ripples on the water, blast waves. Reading them changes nothing in
// the game. `seen`: the army the picture is for sees the place (always, without such an army).
struct FrameHit {
  uint32_t tick = 0;                 // the beat it happened in
  uint32_t target = 0xffffffff;      // a shield's hit: the shield's owner (its unit)
  int targetKind = 0;                // 0 unit, 1 shield, 2 prop, 3 projectile, 4 other entity
  bool shield = false;
  uint32_t shieldId = 0xffffffff;    // the shield entity, when `shield`
  uint32_t instigator = 0xffffffff;
  int army = 0;                      // the instigator's army, 1-based, 0 = none
  std::string weapon;                // "uel0201-1-MainGun" ("": not known)
  std::string projectile;            // the shell's blueprint id ("": a beam's, or not known)
  bool beam = false;
  std::string damageType;            // 'Normal', 'Fire', 'Deathnuke', ...
  float amount = 0;                  // after armour
  float position[3] = {0, 0, 0};     // the damage's origin (a blast's centre when radius > 0)
  float radius = 0;                  // 0: a single hit; an area's radius
  float direction[3] = {0, 0, 0};    // unit length (0 0 0: none)
  // [debrisstyle] the killing blow: the beat's last hit on a unit the simulation then killed, and its overkill ratio (the
  // damage past what the unit had left over its most health, as the game's OnKilled has it)
  bool killing = false;
  float overkill = 0;
  bool seen = true;
};
struct FrameImpact {
  enum Kind { Projectile, Beam, Crash } kind = Projectile;
  uint32_t tick = 0;
  std::string type;                  // 'Terrain', 'Water', 'Air' (a miss), 'Underwater', 'Shield', 'Unit', ...
  uint32_t source = 0xffffffff;      // the shell, the beam, or the crashing unit
  int army = 0;
  std::string projectile;            // the shell's blueprint id; a crash: the unit's; a beam: ""
  std::string weapon;
  uint32_t entity = 0xffffffff;      // what it met (a shield: the shield entity), none for a miss
  float position[3] = {0, 0, 0};
  float direction[3] = {0, 0, 0};    // unit length
  float speed = 0;                   // units a second as it struck (a beam: 0)
  bool seen = true;
};
// An entity's health over the beats not taken yet: where it stands now and where it stood before the first of
// them (several changes in that time are one).
struct FrameHealth {
  uint32_t tick = 0;                 // the beat of the newest change
  uint32_t entity = 0xffffffff;
  int kind = 0;                      // as FrameHit::targetKind
  float fraction = 0, before = 0;    // health / max health now, and before
};
struct FrameCombat {
  std::vector<FrameHit> hits;        // in the order they happened
  std::vector<FrameImpact> impacts;  // the same
  std::vector<FrameHealth> health;   // in the order each entity first changed
  // whether the simulation keeps each list at all (its collectHits, collectImpacts, collectHealth): where it does
  // not, the looks guess from the frames what they can, as before
  bool hitsKept = false, impactsKept = false, healthKept = false;
  bool empty() const { return hits.empty() && impacts.empty() && health.empty(); }
  void clear() {
    hits.clear();
    impacts.clear();
    health.clear();
  }
};

// How a blueprint looks, as the simulation has it after the game's scripts and the mods changed it
// (the engine's BlueprintDisplay, copied out): what the renderer otherwise reads from .bp files.
struct BlueprintLook {
  struct Level {
    std::string mesh, albedo, normals, specular, secondary, shader;  // virtual paths; empty: not set
    float cutoff = 0;                                                // LODCutoff (0: not set)
    bool scrolling = false;                                          // Scrolling: its texture's treads scroll
  };
  std::string id;   // as a frame's blueprint names say it (a unit's id, a projectile's or prop's .bp path)
  int kind = 0;     // 0 unit, 1 projectile, 2 prop
  float scale = 1;  // Display.UniformScale
  std::vector<Level> levels;
  // units only; 0 or empty: the blueprint does not say
  std::string icon;
  int iconPriority = 0;
  float iconFadeIn = 0;
  float selectionX = 0, selectionZ = 0;
  float selectionThickness = 0;               // SelectionThickness (0: not said)
  float selectionOffset[3] = {0, 0, 0};       // SelectionCenterOffsetX / Y / Z
  float lifeBarSize = 0, lifeBarHeight = 0, lifeBarOffset = 0;  // a unit's life bar, world units (0: not said)
};

struct Frame {
  uint32_t tick = 0;                    // ten ticks per second of game time
  std::vector<FrameUnit> units;         // in entity-id order
  std::vector<FrameBone> bones;         // what the units' spans point into
  float blend = 0;                      // how far the moment shown is from this beat to the next, 0..1
  std::vector<FrameProjectile> projectiles;  // moved on to the moment shown
  std::vector<FrameBeam> beams;
  std::vector<FrameEntity> entities;         // moved on to the moment shown
  std::vector<FramePlace> places;            // [movedhost] (by id)
  // Blueprint ids the units ("uel0201") and projectiles ("/projectiles/.../x_proj.bp") refer to.
  // The list only grows, so an index stays valid.
  const std::vector<std::string>* blueprints = nullptr;
};

// Fills `out` with the units of beat `a`, each moved the share `t` (0..1) of the way to where the
// same unit is in the next beat `b` (both in entity-id order; `b` may be null). A unit that is not
// in `b`, or is another unit there (ids are reused), stays as it is in `a`.
// Bones: a unit keeps `a`'s span and gets, as its next span, `b`'s moved by `nextBoneOffset` (where
// the caller puts `b`'s bones in the frame's list behind `a`'s); without `b`, its own span again.
// (far step) `farStep` > 0: a unit that is farther than this from where it was a beat before (world units) was not
// moved there but set there (a teleport, a script's Warp): it is not drawn on the way between, it stands as in `a`
// for the first half of the beat and as in `b` for the second, bones and all. 0: every unit is moved, as it was.
void BlendUnits(const FrameUnit* a, size_t countA, const FrameUnit* b, size_t countB, float t, std::vector<FrameUnit>* out,
                uint32_t nextBoneOffset = 0, float farStep = 0);

// [gateseat] The UEF's support commander stands off the middle of its gate's pad: the game puts its origin there, and its
// feet stand 0.21 units behind its origin (visuals' approved gate, 2026-12-19). In the picture alone it is moved, in its own
// facing, so that it stands in the pad's ring: in full within 0.25 units of the pad's middle, less and less as it walks off,
// not at all from 2.5 units on. Moved in the frame, so that its lamps, shadow and effects go with it; the simulation never
// hears of it. A frame without such a gate stays as it is.
struct PadSeats {
  bool on = true;
  void Apply(Frame* frame);
  // (a new game on the same map: its list may stand at the same address, World::RestartGame)
  void Forget() {
    names_ = nullptr;
    read_ = 0;
    kind_.clear();
  }

 private:
  const void* names_ = nullptr;           // the list read, and how much of it
  size_t read_ = 0;
  std::vector<uint8_t> kind_;             // by blueprint index: 1 the gate, 2 who is seated on it
  std::vector<std::array<float, 3>> pads_;  // (kept for its memory)
};

}  // namespace render
