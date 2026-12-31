// Models: a blueprint's meshes (.scm) and textures, loaded once and kept on the graphics card.
// A model has one or more levels of detail; the blueprint says up to which distance each is used.
#pragma once
#include <array>
#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "frame.h"
#include "prop_looks.h"
#include "unit_look.h"
#include "gfx.h"
#include "linalg.h"
#include "textures.h"

namespace moho {
class Vfs;
}

namespace render {

// A mesh file's vertex, exactly as stored (68 bytes) and as handed to the shaders.
struct ScmVertex {
  float position[3];
  float normal[3];
  float tangent[3];
  float binormal[3];
  float uv0[2];
  float uv1[2];
  uint8_t bones[4];  // only the first is a bone: each vertex follows one (what sways: the rest, ModelLod::treeStep; [serabuild] a
                     // Seraphim unit's plates: the rest, ModelLod::buildPlates)
};

struct FineMesh;  // [meshstream] (below)

// A bone of a model's skeleton, standing at rest: where it is in the model's own space (model
// units), composed down the chain of parents the way the simulation composes it.
struct ModelBone {
  std::string name;
  int parent = -1;
  Vec3 position;
  Quat rotation;
};

// [treeground] Whether a prop's blueprint is a group of trees (the game's and ours all lie in a folder "groups" under one of
// trees), or one tree of its own.
bool IsTreeGroup(const std::string& blueprint);
bool IsLoneTree(const std::string& blueprint);

// A lamp of a remastered unit (its <id>_lights.bp; docs/render-unit-lights.md): a point of light
// that rides on a bone.
struct ModelLight {
  int bone = -1;         // which of Model::bones it moves with (-1: the unit itself)
  Vec3 place;            // in that bone's own frame, model units
  Vec3 color{1, 1, 1};   // linear
  float radius = 1.5f;   // how far it lights, model units
  float strength = 1;
  float blink = 0;       // seconds for one on-and-off; 0: steady
  Vec3 direction;        // a beam: where it points, in the bone's frame
  float cone = 0;        // a beam: its whole opening angle, degrees; 0: it shines to all sides
  float glow = 0.15f;    // a beam: the share that still shines to all sides close to the lamp
  bool hull = false;     // Kind 'hull': the unit's own faint glow, drawn in its army's colour
  bool head = false;     // Kind 'head': a head lamp (its colour by World::headLampColour) [headcolour]
};

struct ModelLod {
  // its number in the order levels were made (a wreck's copy gets its own): what the model
  // renderer sorts a pass's meshes by, so the order they are drawn in does not hang on where in
  // memory each was made
  uint32_t serial = 0;
  gfx::Buffer vertices, indices;
  // [meshstream] a finest level whose two buffers are made when it is wanted (ModelCache::fineLater; none: made with the model);
  // until they are there both are empty and the next level is drawn. Shared by a model's copies.
  std::shared_ptr<FineMesh> fine;
  uint32_t indexCount = 0;
  uint32_t vertexCount = 0;  // (the ray tracing scene's structures need it: ray_scene.h)
  uint32_t indexBytes = 2;   // each index's size, 2 or 4 bytes (the ray tracing scene reads them: ray_scene.h)
  gfx::Texture albedo, normals, specular;
  gfx::Texture secondary;  // remastered units: ambient occlusion in red
  // [grime] A remastered unit's wear art (unit_grime.h; loaded while ModelCache::wearArt is set): `wearMasks`, its secondary
  // is the masks texture (<ID>_lab_masks.dds: R the same crease shading, G where grime gathers, B the order damage shows, A
  // where weather dirt sits); its damage set (<ID>_lab_damage_albedo.dds, colour with heat in alpha; _damage_normal.dds).
  bool wearMasks = false;
  gfx::Texture damageAlbedo, damageNormal;
  // Remastered units ("LabPBR"): the specular texture holds the material itself - red: metal,
  // green: roughness, blue: glow, alpha: team colour mask. Otherwise it is the original's spec-team
  // texture (red: reflection, green: highlight, blue: glow, alpha: team colour mask), which the
  // modern lighting has to translate.
  bool labPbr = false;
  // [oldlook] such a material on scenery (its blueprint's own shader LabPBR), not on a unit or a missile of ours.
  bool ownScenery = false;
  // its texture's treads scroll (the mesh blueprint's Scrolling; on a remastered mesh, whose texture is laid out its own
  // way, only where its folder says so: <file>_treads.bp, Treads { Scrolling = true })
  bool scrolling = false;
  // [treads] world units a groove of its treads is deep, where its albedo's alpha holds their height on the strips that
  // scroll (a remastered mesh's Treads { Height = true }; ModelCache::treadDepth; 0: none): the eye looks into the grooves
  float treadDepth = 0;
  bool plainMaterial = false;  // a remastered level without that texture: rough, no metal, no glow
  float cutoff = 0;        // the blueprint's LODCutoff: the distance the ORIGINAL game uses this level up to.
                           // This renderer chooses levels by size on screen instead (mesh_renderer.h).
  std::string shaderName;  // "Unit", "Aeon", "Insect", "Seraphim", "UndulatingNormalMappedAlpha", ...
  // What the shader name means for drawing (from the original's techniques of those names):
  float alphaCut = 0;          // pixels whose albedo alpha is not above this are left out (foliage)
  bool blend = false;          // drawn blended over what is behind, by the albedo's alpha
  bool border = false;         // "MapImager": the machinery a map lies in: lit by the sun's angle alone, its
                               // albedo's alpha added to its colour, glowing where the specular's blue says
  float sway = 0;              // how much it sways in the wind (the original's "Undulating..." trees, the
                               // remaster's foliage): 0 not at all, 1 as a tree does
  float swayHeight = 1;        // the model's height in its own units: the sway grows from the foot to there
  // A group of trees in one mesh (the game's tree groups, the visuals track's; one bone a tree; models.cpp, TagTrees):
  // each vertex of what sways says where its tree stands (its bone indices' second and third bytes: x and z in steps
  // of this many model units, 128 the model's origin) and its tree's own beat (the fourth: 1..255, a share of a whole
  // swing; 0 the model's beat), so that each tree sways on its own (mesh_renderer.cpp). 0: no trees of their own (a
  // single tree, a group's far card: every vertex on one bone, the model's beat as before).
  float treeStep = 0;
  float propAlso[4] = {0, 0, 0, 0};  // [texedit] (PropLook::AlsoShader)
  float propLook[4] = {0, 0, 0, 0};  // [proplooks] its colours changed (prop_looks.h, PropLook::Shader; 0: as they are)
  std::shared_ptr<const UnitLookDraw> unitLook;  // [unitlook] what the map tool tries on it (none in a game)
  bool leaves = false;         // "LabPBRAlpha": a remastered surface with holes: seen from both sides (lit as
                               // facing whoever looks), its holes' edges smoothed, and its specular texture's
                               // alpha is how much light comes through from the far side (no team colour)
  bool vertexNormals = false;  // lit by the mesh's own normals, no normal map
  // The original draws it into the colour alone, not the frame's alpha (its technique's AlphaState is
  // ..._Write_RGB: GlassAlpha, UEFBuildCube, Cloud, OuterCloud, Explosion, Effect, NukeUEF, ShieldSeraphim):
  // so it adds nothing to the original look's bloom, which reads that alpha as glow.
  bool rgbOnly = false;
  bool noShadow = false;       // "...NoShadow" (the objective arrow's NormalMappedAlphaNoShadow): casts none
  bool glass = false;          // see-through, drawn after the water without writing depth (frames of light, shields)
  bool shield = false;         // "Shield...": a shield's bubble: a faint tinted shell, brighter toward its rim
  Vec3 shieldTint{0.25f, 0.5f, 1.0f};
  bool hidden = false;         // "ShieldFill": the original draws it into the depth alone; here it is not drawn
  bool chrome = false;         // "AeonBuildPuddle": the pool of liquid metal an Aeon building rises from
  bool wreck = false;          // wreckage (ModelCache::Wreck): burnt and dull, no team colour, no glow
  bool fades = false;          // "AlphaFade": a see-through slab that fades with its age (the UEF's build slices)
  // A nuclear explosion's ball of fire, drawn by its age (the instance's colour says it, in seconds):
  // 1 "NukeUEF": churning fire with holes that eats itself away after 20 seconds and hides what burns
  // inside it; 2 "NukeEMP", "NukeQuantum": a shell whose texture slides along it and fades late
  // (nukeShell: how often the texture repeats, how fast it slides, from what age it fades).
  int nuke = 0;
  Vec3 nukeShell{1, 0, 0};
  // Its albedo is the visuals track's (an effect's mesh in the remastered look, effect_files.h): the
  // remastered look's own way of drawing it where it has one (the UEF's ball of fire: section 25).
  bool remasteredEffect = false;
  // Three more of the game's looks that are not lit by the scene: 1 "Flat" (the first game's
  // "TMeshNoLighting": some missiles): its texture's own colours, cut by its alpha; 2
  // "UEFQuantumGate": a see-through field, its texture sliding with a finer copy taken away from
  // it; 3 "PhalanxEffect": a faint see-through ball (the Cybran's missile zapper), two textures
  // sliding over it.
  // "ShieldImpact" (1) and "CybranShieldImpact" (2): the patch that flashes on a shield's bubble
  // where it is hit, its textures sliding over it by its age
  int impact = 0;
  int unlit = 0;
  bool mote = false;  // [motes] "SonanceFade": a glowing mote whose drawn size also says how far it has faded in (World::DrawProjectiles)
  // A personal shield's shell round a unit (ModelCache::ShieldShell): nothing but round its hits, where its
  // lattice (the albedo) lights up.
  bool shell = false;
  bool frame = false;          // "UEFBuildCube": a box of light round what the UEF builds: see-through, blue,
                               // drifting, not lit (its texture is clouds, with the holes in its alpha)
  bool teamMask = true;        // the team colour replaces the albedo where the spec-team texture says;
                               // otherwise the colour multiplies the albedo
  // Whose look the textures were painted for (the channels mean different things, mesh_renderer.cpp):
  // 0 the UEF's "Unit" and everything else, 1 Aeon, 2 Cybran ("Insect"), 3 Seraphim.
  int faction = 0;
  // [stream] A stream's water (1) or its white water (2) (stream_water.h, World::streamWater): drawn by the streams' own
  // pass while that is on (MeshRenderer::divertStream), and as before while it is off; `streamMesh` its mesh file, which
  // that pass reads for the ribbon's shape.
  int stream = 0;
  std::string streamMesh;
  // [bakeddebris] A unit's baked death debris (ModelCache::DebrisChunks, baked_debris.h): its second texture coordinates' u is
  // its heat mask (where its metal is cut or molten, 0..1), and its normal map lies on its first, as its other textures do.
  bool heatMask = false;
  // [debrispile] Its unit's remastered wreck's textures (<ID>_wreck_lab_albedo, _normal, _spec, _ao: the chunks keep the
  // wreck's texture places too), which it takes on as it cools (BakedDebris: the instance's burn); none where the unit has
  // no remastered wreck (then its own textures throughout).
  gfx::Texture burntAlbedo, burntNormals, burntSpecular, burntSecondary;
  // [serabuild] A remastered Seraphim unit's own build files (World::seraBuild; docs/render-build.md): its picture (red how near
  // the next armour line is, green when the plate there comes, 0 where none is near), and whether its vertices say which plate
  // they are of (its finest level: PackPlates); `buildReach` the length its plates' distances count in (model units).
  gfx::Texture buildMap;
  bool buildPlates = false;
  float buildReach = 0;
  // [texstream] (MeshRenderer::Draw, the frames' thread) the largest it was drawn at in a main pass, by that pass's stamp
  mutable uint64_t wantStamp = 0;
  mutable float wantPixels = 0;
};

uint32_t NextLodSerial();  // (for a level made elsewhere)
struct HitShape;  // (unit_wear.h)
struct MachinerySpec;  // ([machinery] machinery.h)
// [unitlights] A unit's finest mesh as triangles at rest, model units (the map tool's: where a click lands on it, what a lamp shines on).
struct UnitSurface {
  std::vector<Vec3> points, normals, tangents, binormals;
  std::vector<std::array<float, 4>> places;  // on its textures: the first pair, and the second (its normal map's)
  std::vector<uint8_t> bones;     // each point's, of Model::bones
  std::vector<uint32_t> corners;  // three a triangle
};

// [treads] The sheet of the belts among a figure's parts (World::SetFigureParts): RGBA, rows from v = 0; smaller copies are made of it down to a 32nd.
struct FigureSheet {
  int width = 0, height = 0;
  std::vector<uint32_t> colors, materials, normals;
};

struct ScmAhead;  // [spikes] (models.cpp: a mesh made ahead)

// [meshstream] A finest level made when it is wanted (ModelLod::fine): what LoadScm made it of, so that it makes the same again.
struct FineMesh {
  std::string mesh, plates;  // (its file; [serabuild] its build file, where it has one)
  std::vector<ModelBone> bones;
  std::atomic<bool> wanted{false};  // (set by the threads that choose levels, taken by FineStep)
  // (the frames' thread alone:)
  bool there = false, asked = false, told = false;  // (told: that it could not be made, once)
  size_t bytes = 0;
  uint64_t again = 0;  // (after a failure: not asked for before that frame)
};

struct Model {
  bool ok = false;
  bool nothing = false;  // [zerosize] nothing to draw by its blueprint (size 0, or [nomesh] no mesh named), and no file is missing: no box in its place either
  bool scrolls = false;  // one of its levels' treads scroll (ModelLod::scrolling)
  // [treadpace] what the simulation's two scroll amounts are multiplied by for this model (a remastered unit's
  // <file>_treads.bp, Treads { Pace = n }; 1: as they are). The amounts go by the unit's own blueprint (how far each
  // side moved forward times its ScrollMultiplier, in texture units: the Striker's 0.75 a world unit), made for the
  // original's texture; a remastered belt whose u runs once round a loop of length L (world units) passes at the
  // ground's speed with Pace = 1 / (that multiplier x L).
  float treadPace = 1;
  std::vector<ModelLod> lods;  // finest first
  float scale = 1;             // model units to world units (the blueprint's Display.UniformScale)
  // A wreck's: its unit's `scale`, by which a pose's places (world units) come into the model's (MeshRenderer::BuildRows). The
  // wreck's own `scale` is 1, since its prop gives the size. 0: `scale` is that too.
  float poseScale = 0;
  Vec3 boundsMin, boundsMax;   // of the finest level, in model units
  // [hull sit] A unit's: the height of its top at the rim of its plan, over its origin (model units, finest level): a
  // ship's deck at its sides, as the original's water sheet left it above the water (models.cpp, DeckHeight). Not known:
  // 1e30.
  float deckHeight = 1e30f;
  // The skeleton of the mesh the blueprint names: the one the simulation poses. The vertices of
  // every level follow these bones by index (a level whose file lists its bones in another order,
  // or a remastered mesh tried out in the blueprint's place, is matched to them by name at loading).
  std::vector<ModelBone> bones;
  bool unitWreck = false;  // [scenlod] a unit's wreck (ModelCache::RemasteredWreck, Wreck), not a burnt tree's: SceneryLod
  bool treeGroup = false;  // [treeground] a group of trees (by its blueprint's folder), a burnt or dead one too: MeshRenderer::GroundTrees
  // [machinery] A remastered factory's machinery (machinery.h): its parts' bones are appended to `bones` after the
  // simulation's (its finest level's own bones past the skeleton, by name), and how they move. Null: none.
  std::shared_ptr<const MachinerySpec> machinery;
  // The box round each bone's part of the finest level at rest (model units; by the skeleton's numbers; lo above hi:
  // no part): where on the model a hit lies, whichever way its bones are posed (unit_wear.h).
  struct BoneBox {
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  };
  std::vector<BoneBox> boneBoxes;
  // [standin] Two of its bones, or -1: `standsFor` holds a part of this model, `standsWhile` none, and the part is drawn
  // while either is shown (a game file may split one part into two that this model still has as one: FAF 3841's Seraphim
  // commander, whose amplifier upgrade shows a bone of its own now). MeshRenderer::BuildRows, Debris.
  int standsFor = -1, standsWhile = -1;
  // Its triangles at rest, for where a hit lies on it (unit_wear.h; made while ModelCache::hitShapes is set); null: none.
  std::shared_ptr<const HitShape> hitShape;
  // (debris, debris.h) A unit's: a few places its finest level's paint lies on its texture, spread over its surface by
  // area: each the middle of one of its triangles in its texture (x, y) and how much of the texture a model unit of
  // its surface takes there (z). The debris's pieces wear patches of its texture from these; empty: none known.
  std::vector<Vec3> paintSpots;
  // (debris) Its finest level's specular texture's path ("" none): the debris reads where its paint glows from it (its
  // blue), to keep its pieces' patches off its lights.
  std::string paintMaterial;
  // For a model built to the four-level standard (a remastered unit's export for this engine): the
  // size on screen, in pixels, down to which each level but the last is used - the sizes its levels
  // were made and judged for. Empty: levels are chosen by their triangle counts (mesh_renderer.h).
  std::vector<float> levelPixels;
  std::vector<ModelLight> lights;  // a remastered unit's lamps (at most 16)
  // [hdprints] A remastered unit's own ground prints for the deep tracks (its folder's <ID>_prints.bp, Prints { Tread = {
  // Texture, Width, Length }, Tyre = { Texture, Width, Length }, Foot = { Texture, Size = { x, z } } }; deep_tracks.h): each a
  // picture of how deep the ground is pressed (one channel, white deepest) and its size in world units (a tread's or tyre's
  // picture one piece of the track, laid end to end; a foot's the sole). An empty texture: none of that kind.
  struct Print {
    std::string texture;     // the picture's path
    float width = 0, length = 0;  // world units across (the unit's x) and along (its z; the picture's top its front)
  };
  struct Prints {
    Print tread, tyre, foot;
    bool Any() const { return !tread.texture.empty() || !tyre.texture.empty() || !foot.texture.empty(); }
  } prints;
  // [plasma] A ball of plasma on one of its bones (its folder's <ID>_plasma.bp, Plasma { Bone = 'Orb', Position = { x, y, z },
  // Radius, Color, Edge, Strength, Speed }; plasma_ball.h). Radius in world units; 0: none.
  struct Plasma {
    int bone = -1;
    Vec3 place;  // its middle, in the bone's own frame, model units
    float radius = 0, strength = 1, speed = 1;
    Vec3 color{1, 1, 1}, edge{0.72f, 0.84f, 1};  // linear
  };
  Plasma plasma;
  // [wingtips] A remastered aircraft's own contrails besides its blueprint's (its folder's <ID>_contrails.bp, Contrails { Bones =
  // { 'Contrail_Left', 'Contrail_Right' } }; lower case): drawn from those bones too (MovementDust::Contrails), the simulation
  // untouched (the Hummingbird's wingtips; its blueprint names only its Exhaust)
  std::vector<std::string> contrailBones;
  // [plants] One of the game's trees (its blueprint's script class Tree or TreeGroup): the simulation knocks it over, burns
  // and removes it, so plants that react never bend or burn it by the picture alone (World::plantsReact).
  bool simTree = false;
  // A personal shield's shell (ModelCache::ShieldShell): its shape, in model units, for OnShell.
  struct ShellShape {
    int along = 2, acrossA = 0, acrossB = 1;  // its long axis and the two across it (0 x, 1 y, 2 z)
    float centre[3] = {0, 0, 0};
    float a = 1, b = 1, half = 1, cap = 1;  // half widths across, half length, each rounded end's length
  } shellShape;
};

// Where a point lies on a shell (ModelCache::ShieldShell) seen from its long axis: a hit on a personal
// shield is told where the shot met the game's shield (a sphere of the blueprint's ShieldSize, often far
// out), and is lit on the shell where that point's way from the axis crosses it. `rest`: a point in the
// unit's own frame at rest, world units; the answer the same.
Vec3 OnShell(const Model& shell, Vec3 rest);

// A mod's own look for a unit's personal shield: its blueprint's Display.PersonalShield (the visuals track's):
//   Display.PersonalShield = { HitOnly = true, Shell = "Capsule", Lattice = "/mods/<mod>/<texture>.dds" }
// HitOnly: nothing shows at rest, only round hits. Shell "Capsule": a smooth capsule round the unit, a little
// off it, instead of the unit's own outline ("Outline", as without it). Lattice: the texture lit round hits:
// tiling, its colour in RGB and how much shows in A (the lines 1, the cells faint); 3.84 world units a tile.
// The capsule's size, in model units, where the model's box would make it too big (fins, masts):
// ShellSize = { half its width (x), half its height (y), its whole length (z) }, and ShellCentre = { x, y, z }
// (else the box's middle); without ShellSize it is made round the model's box.
struct PersonalShieldLook {
  bool any = false;  // the blueprint has one
  bool hitOnly = false;
  bool capsule = false;
  gfx::Texture lattice;
  bool sized = false, centred = false;
  float size[3] = {0, 0, 0};
  float centre[3] = {0, 0, 0};
};

class ModelCache {
 public:
  ModelCache(gfx::Device* device, const moho::Vfs* vfs, TextureCache* textures);  // ([spikes] in models.cpp: meshesAhead_)
  ~ModelCache();  // [spikes] (stops the meshes' thread of MakeAhead)
  // [modelcheck] (checks) Every model made so far, as text, by its key in order: what its files gave it (bones, lamps,
  // treads, contrails, prints, machinery, levels' sizes; numbers exact), for comparing two builds' models after the same
  // run. The viewer writes it at its end where MOHO64_DEBUG_MODELS names a file.
  void WriteForCheck(std::FILE* out) const;

  // The model of a unit blueprint id ("uel0201"). Never null: a unit whose files cannot be read gets
  // a model with ok == false (reported once).
  // `original`: the game's own model even when a remastered one is there (to show both side by side).
  const Model* Unit(const std::string& blueprintId, bool original = false);
  // Where that unit's blueprint file is: the game's own in /units, a mod's in its folder under /mods.
  const std::string& UnitBlueprintPath(const std::string& blueprintId);
  // Reads ahead, on the worker threads, the files of these units' models that are not made yet (their
  // meshes and textures, the remastered ones too), so that making them after takes no reading.
  void Prefetch(const std::vector<std::string>& unitIds);
  // [freshkinds] Unit, its files read side by side first where its model is not made yet (the frames' thread): for a kind met
  // outside what World::ReadFreshKinds asks for (one the army does not see, with an effect on it).
  const Model* UnitTogether(const std::string& blueprintId);
  // [remkinds] Prefetch for those of them whose models are not made yet; nothing for the others.
  void PrefetchNew(std::vector<std::string> unitIds);
  // The same for blueprint files (a map's props: "/env/evergreen/props/rocks/rock01_prop.bp").
  void PrefetchBlueprints(const std::vector<std::string>& blueprintPaths);
  // [edgelive] The same kinds made beside a running match (AheadStep: their files read and unpacked on the threads, then a
  // model or two a frame): the scenery of land the player chooses in the match. KindsAsked: how many are still to come.
  void AskKinds(const std::vector<std::string>& blueprintPaths);
  size_t KindsAsked() const { return kinds_.size(); }
  // [hitches] The next tier made ahead: a unit kind that has just appeared (`unitId`) whose blueprint names what it
  // upgrades to (General.UpgradesTo: a T1 factory's T2) has that model made before the upgrade asks for it, without a
  // frame waiting for it: the blueprint and then the model's files read on the textures' own thread (FetchLater), its
  // textures made one a frame, then the model itself (AheadStep, once a frame). Made so, the model is the one the upgrade
  // would have made (the same files and steps), only earlier.
  void ReadAheadUpgrade(const std::string& unitId);
  // [spikes] Unit kinds made ahead before any of them is first drawn (what an army may build: World::MakeAhead, from the
  // simulation's own test, SimFrames::WatchBuildable): each kind's textures, listed as Prefetch lists them, made ahead off
  // the frames' thread (TextureCache::MakeAhead), and its meshes read and made on a thread of the cache's own, their
  // buffers prepared (MeshJob: what Build's own steps would make of them); once all are there its model is made
  // (AheadStep): what is left of that is its buffers finished and its textures taken. Then a remastered kind's own wreck
  // (RemasteredWreck) the same way. A kind made or asked about already is left out. (ReadAheadUpgrade's next tiers go the
  // same way since.)
  void MakeAhead(const std::vector<std::string>& unitIds);
  // One step of these (at most one model made); true when it made something. (World::PrepareAhead calls it again while
  // it makes something and a millisecond of the frame is not used up.)
  bool AheadStep();
  // [shotahead] The models of what a kind's weapons fire (its blueprint's Weapon[].ProjectileId), made ahead the same way once a
  // unit of the kind is first seen (ReadAheadUpgrade reads its blueprint then): each was made in the frame of its first shot
  // (up to 9 ms). The drawing model alone, by the very calls World makes: Blueprint, and ShotByUnit where the unit has one of
  // its own. Set each frame by World (readAhead, room on the card, the remastered effects).
  bool shotsAhead = false;
  bool wrecksAhead = false;  // [wreckahead] (set by the world each frame: room on the card, the game's first frames over)
  int shotsMade = 0;  // (so far)
  size_t AheadLeft() const { return ahead_.size(); }  // [spikes] (kinds asked for and not made yet)
  int madeAhead = 0;  // [hitches] (models made ahead so far)
  // [meshstream] Mesh streaming (off unless set, before the first model; the game's Texture Streaming sets it too): the finest
  // level of a remastered unit and of its wreck, two thirds of their geometry, is on the card only once one is drawn at it or
  // nearly so (MeshRenderer::Consider; FineMesh::wanted). FineStep, once a frame on the frames' thread, outside a pass: those
  // wanted asked for (their files read and buffers prepared on a thread of their own, as LoadScm makes them with the model),
  // and those made since put into every model that shares them. `settle`: those asked for waited for (a photo). Once there it
  // stays: Direct3D's static buffers are cut from large blocks that are kept, so letting go would give the card nothing back.
  bool fineLater = false;
  void FineStep(bool settle);
  int fineThere = 0, fineAway = 0;  // (finest levels on the card now, and not)
  size_t fineBytes = 0;              // (what those there hold)
  int madeAlike = 0;  // [spikes] (models from the simulation's looks taken from the same files' model: FromDisplay)
  bool readAhead = false;  // [hitches] (set by the world each frame: World::readAhead; each unit model made asks ReadAheadUpgrade)
  // Is there a remastered model or material for this unit (a --preview folder, the lab's LabVisuals mod)?
  bool Remastered(const std::string& blueprintId) const;
  // [unitslive] The units, their wrecks and their shots as the game's own instead of ours, changed in a running match
  // (World::originalUnits): a second cache beside this one, for which none of our unit files is there - what it makes is what
  // this one makes of a start without --remasters - and which answers in its place for units and shots while UnitsPlain().
  // Scenery and the effects' own meshes are this one's either way. Models are never let go of: the set not shown stays on the
  // card, its textures as small as Texture Streaming makes them.
  // AskUnits: these units (their wrecks with them) and shots of the other set, made beside the frames as those made ahead are;
  // each asked for once. UnitsAsked: how many are still being made. ShowUnits: from here on the other set answers.
  bool UnitsPlain() const { return plainOn_; }
  void AskUnits(bool plain, const std::vector<std::string>& unitIds, const std::vector<std::string>& shots);
  size_t UnitsAsked(bool plain) const;
  void ShowUnits(bool plain);
  const Model* UnitIn(bool plain, const std::string& unitId);  // (that set's, whichever is shown)
  void Within(bool plain, const std::function<void()>& ask);   // (what it asks answered as if that set were shown)
  void TellPlain();  // (the second one's settings as this one's: once this one's are set, on the frames' thread)
  // The model of any blueprint file with a Display.Mesh ("/env/evergreen/props/rocks/rock01_prop.bp"),
  // or of a mesh blueprint file itself ("/meshes/game/map-border_squ_uef_mesh.bp").
  // `faction` ("uef", "aeon", "cybran", "seraphim"): in the remastered look an effect's textures are read
  // from the visuals track's "<the texture's folder>/<faction>/" first (a shield's flash, whose mesh three
  // factions share), then as without it.
  // `effect`: the mesh of an effect entity or of a script entity (never a unit's or scenery's): in the
  // remastered look the visuals track's texture of the same path is taken wherever the texture is (the
  // UEF's build cube names /meshes/generic/cube02_albedo.dds), not only under /effects/.
  const Model* Blueprint(const std::string& blueprintPath, bool original = false, const std::string& faction = std::string(),
                         bool effect = false);
  // [byunit] A shell drawn the way of the unit that fired it (`unit`, its blueprint id), in the remastered look: the visuals
  // track's projectiles/<ID>/by_unit/<UNIT>/<ID>_lod0.scm and its textures beside it (mounted with the shell's own folder,
  // MountRemasters), at the shell blueprint's scale. nullptr where it made none for that unit: the shell's usual model then.
  const Model* ShotByUnit(const std::string& blueprintPath, const std::string& unit);
  // [byunit] The same folder's version of an emitter or trail a shell makes (`effect`, the path the script names), as a path
  // to read ("/remastered/projectiles/<id>/by_unit/<unit>/<file>"); "" where there is none. Asked for what it makes in flight and
  // [hitown] for its hit (FrameEffectEvent::shot), so one shell and one unit choose together; two shells of one unit, and one
  // shell of two units, may each have their own version of one emitter.
  std::string ShotEffectByUnit(const std::string& blueprintPath, const std::string& effect, const std::string& unit);
  // [unitfx] An emitter as one unit has it (`unit`, its blueprint id; `effect`, the path the script names), in the
  // remastered look: the visuals track's file of the same name in a folder by_unit/<unit> beside where the emitter
  // lies ("/effects/emitters/x_emit.bp" -> "/remastered/effects/emitters/by_unit/<unit>/x_emit.bp"), as a path to
  // read; "" where there is none. For effects every unit shares (the default death's fire, smoke and debris) that
  // one unit is to have larger or otherwise its own, the scripts untouched. Asked for emitters made on or at the unit
  // itself and on what it fired or threw (a shell, a piece of debris), after a shell's own by_unit folder. A remaster
  // alias of a stock emitter (sim/effect_aliases.h) without a by_unit file of its own takes the unit's version of the
  // stock file.
  std::string EmitterByUnit(const std::string& effect, const std::string& unit);
  // [rocks] (the map tool) A blueprint's model as it was made, null where nobody asked for it yet; and that model made again, in its
  // place, from its files as they are now. Whoever keeps its levels lets go of them first (World::RenewProp).
  const Model* Made(const std::string& blueprintPath) const;
  void Renew(const std::string& blueprintPath);
  // A model from a mesh file and an albedo texture named outright, with a shader's name (what the
  // game's interface script places in the world, placed.h). One level; `uniformScale` is its scale. A script that goes through
  // sizes frame by frame does not get a model for each: past kMeshScales of one mesh it is the first of them, whose own scale is
  // another. So whoever draws it takes the size from MeshScale(uniformScale), not from the model.
  const Model* Mesh(const std::string& meshPath, const std::string& albedoPath, const std::string& shader, float uniformScale = 1);
  static float MeshScale(float uniformScale) { return uniformScale > 0 ? uniformScale : 1.0f; }
  static constexpr int kMeshScales = 32;
  // The same model as wreckage (the game's "..._mesh_wreck": the mesh with a burnt look). `ownScale`: keep
  // the model's scale (a burnt tree); otherwise it is 1 and whoever places it gives the size (a dead
  // unit's wreck: the script sizes the prop).
  const Model* Wreck(const Model* of, bool ownScale);
  // A remastered unit's own wreck (the visuals track's <id>_wreck_lod*.scm and <id>_wreck_lab_*.dds beside the
  // unit's files): drawn as painted - its own colours, no team colour, no glow, no lamps, not swaying - at the scale
  // whoever places it gives (a dead unit's wreck: its prop's). Null where the unit has none (then Wreck's burnt look).
  const Model* RemasteredWreck(const std::string& blueprintId);
  // [bakeddebris] A unit's baked death debris (baked_debris.h): the visuals track's chunks of the unit's real parts, the mesh
  // file `meshPath` (one bone a chunk), worn in the unit's own remastered textures (the chunks keep its finest level's
  // texture places), drawn at the unit's scale, its heat mask lit (ModelLod::heatMask). Made once; null where the file
  // cannot be read or the unit is not drawn remastered (its textures would not fit).
  const Model* DebrisChunks(const std::string& blueprintId, const std::string& meshPath);
  // [debrishull] A ship's hull without the parts its baked death throws (<ID>_debris_hull.scm: on the unit's own skeleton, bone
  // for bone, in its own textures and texture places), drawn in place of the ship from the throw on, posed by the game's
  // sinking as the ship itself. Null where the unit is not drawn remastered or the file's bones are not the unit's.
  const Model* DebrisHull(const std::string& blueprintId, const std::string& meshPath);
  // A unit's own look for its personal shield (from its blueprint file, read once; see PersonalShieldLook).
  const PersonalShieldLook& PersonalShield(const std::string& blueprintId);
  // [wakes] Whose a unit is, for the faction's own effects in the remastered look (effect_files.h): by its id where
  // that says it (UnitFaction: the game's own units, as before), else as its blueprint file names it -
  // General.FactionName "UEF", "Aeon", "Cybran" or "Seraphim", else one of those among its Categories - so that a mod's
  // unit with an id of its own, built like the game's (a ship whose blueprint says FactionName "UEF"), plays its
  // faction's remastered effects (its wakes) whoever else its army has. Read once a kind; "" not known (then the army's,
  // Effects::FactionOf).
  const std::string& Faction(const std::string& blueprintId);
  // [debriscommander] Whether the unit's blueprint file lists that category (upper case, as "COMMAND"); read once a kind.
  bool HasCategory(const std::string& blueprintId, const std::string& category);
  // The capsule a personal shield lies on round a model (made once a model): along its longest side, its
  // section a superellipse (|x/a|^3.2 + |y/b|^3.2 = 1), rounded at both ends, a fifth of its smaller half
  // width off it all round; in the model's own units, so it is placed as the model is. Its one level is a
  // shell (ModelLod::shell) with `lattice` as its albedo.
  const Model* ShieldShell(const Model* of, const PersonalShieldLook& look);
  // Reads the mesh and texture names of blueprints as the simulation has them after the game's
  // scripts and the mods changed them: the log the engine's tools/dump_display.lua writes. Models
  // listed there take their names from it instead of from the .bp file. Returns the levels read.
  int LoadDisplayTable(const std::string& hostPath);
  // The same from the simulation itself: how one blueprint looks (frame.h, BlueprintLook). Models
  // asked for afterwards take their names from it.
  void SetLook(const BlueprintLook& look);
  // Units' models loaded while this is set keep a shape of their triangles for battle scars (Model::hitShape,
  // unit_wear.h; World sets it with unitScars).
  bool hitShapes = false;
  // [grime] Units' models loaded while this is set take their wear art (ModelLod::wearMasks, damageAlbedo, damageNormal;
  // World sets it with unitGrime or unitDamage): from the unit's textures beside its _lab_ ones, or, for a unit named in
  // `wearArtTrial` (its id, lower case), from the trial folder mounted at /wear-art/<id> (masks/<ID>_ao_masks.dds,
  // damage/<ID>_damage_albedo.dds and _normal.dds: the visuals session's trial layout; the viewer's --wear-art).
  bool wearArt = false;
  std::vector<std::string> wearArtTrial;
  // [setonsv123] her SETONS_R's look and masks in this world (World::astraSetons, set before the map's props are made): where
  // on(), the streams' meshes she baked are read in place of ours (AstraMeshes). Null or off: ours, as before.
  const struct AstraSetons* astraSetons = nullptr;
  // [treads] Remastered units' models loaded while this is above 0 look into their treads' grooves where their folder
  // gives the treads' height (ModelLod::treadDepth: this many world units deep; the viewer's --tread-depth).
  float treadDepth = 0;
  // [unit lamps] Every remastered unit's lamps this many times the strength its list gives each (1; the viewer's
  // --lamp-scale, set before models are made: to try a factor before a unit's list is changed, docs/render-unit-lights.md).
  float lampScale = 1;
  // [proplooks] The props' changed colours: on the models made and those made from now on (not on burnt ones made before). The levels
  // whose colours this changed.
  std::vector<const ModelLod*> SetPropLooks(const PropLooks& looks);
  // [unitlook] (the map tool) What is tried on a unit's model, ours where there is one (nothing in it: as it is).
  void SetUnitLook(const std::string& blueprintId, const UnitLook& look);
  // [unitpaint] Every level of a unit's model that wears `from` (its albedo, normals, specular; none: left as it is) wears `to`.
  void SetSkin(const std::string& blueprintId, const gfx::Texture (&from)[3], const gfx::Texture (&to)[3]);
  std::vector<UnitPart> UnitParts(const std::string& blueprintId);  // (by its part map; none: it has none)
  const std::vector<UnitMaterial>& UnitMaterials();                 // the library's
  // [unitlights] (the map tool) A unit's lights read again from its file, or (`text`) taken from that list instead. False: the list cannot
  // be read (`*why`), and the lights are as they were. LightBones: the bone each of a model's lights names in its list.
  bool ReloadLights(const std::string& blueprintId, const std::string* text, std::string* why);
  const std::vector<std::string>* LightBones(const Model* model) const;
  std::string LightsText(const std::string& blueprintId);                        // its own file's list ("": it has none)
  std::shared_ptr<const UnitSurface> Surface(const std::string& blueprintId);  // (the last one asked for is kept; null: it cannot be read)
  std::shared_ptr<const UnitSurface> ReadSurface(const Model* m) const;         // [outline] any model's (the original's too); not kept
  std::string OriginalTexture(const Model* m, bool normals) const;             // [lines] a game's own model's finest albedo (or normal map) file ("": not one)

 private:
  // [unitslive]
  std::unique_ptr<ModelCache> plainUnits_;  // (made the first time it is asked for)
  const ModelCache* looksOf_ = nullptr;     // (in the second one: whose looks from the simulation it reads)
  bool plainOn_ = false;                    // (the second one answers for units and shots)
  ModelCache* Shown() const { return plainOn_ ? plainUnits_.get() : nullptr; }  // (asked on the workers too: nothing is changed here)
  bool AheadOwn();
  bool There(const std::string& path) const;  // (is that file there - for the second one none of ours for units is)
  struct LodSource {
    float cutoff = 1e9f;
    bool scrolling = false;  // Scrolling
    std::string shader = "Unit";
    std::string mesh, albedo, normals, specular, secondary;  // virtual paths; empty: none
    bool albedoNamed = false, normalsNamed = false, specularNamed = false, secondaryNamed = false;
  };
  struct DisplayEntry {
    float scale = 1;
    std::vector<LodSource> lods;
  };
  // [spikes] (Build's own choice of files, made the same way on the meshes' thread for a kind made ahead: PlanBuild) the
  // mesh whose bones are the skeleton, the remastered model's folder and the name of its files there (a wreck's is
  // "<id>_wreck"), whether it has one, and the levels' sources with its meshes in place
  struct BuildPlan {
    std::string skeletonMesh, own, preview, file;
    bool previewed = false;
    std::vector<LodSource> sources;
  };
  BuildPlan PlanBuild(const std::string& base, std::vector<LodSource> sources, bool original, const std::string& stem) const;
  // [spikes] A kind's meshes made ahead on a thread of the cache's own (MakeAhead): what Build's LoadScm calls would make of
  // its levels' files with the very inputs Build will give them (its plan, its skeleton, each level's flags), their buffers
  // prepared on the device; Build takes each by those inputs (a key of them all) and finishes its buffers, and makes any it
  // does not find as before. `what`, `base`, `stem`: as Build's. The levels' sources are `sources`, or where `blueprint` is
  // named those ReadSources reads from it (a remastered wreck's: with its first mesh `first`, as RemasteredWreck has them).
  // Those of a wreck's textures it takes from its blueprint are listed for the frames' thread to make ahead (MeshesTextures).
  struct MeshJob {
    std::string what, base, stem;
    std::vector<LodSource> sources;
    std::string blueprint, first;
    bool hitShapes = false;
  };
  std::vector<std::shared_ptr<FineMesh>> fine_;  // [meshstream]
  struct FineLoader;                             // (models.cpp: its thread, what it is asked for, what it made)
  std::unique_ptr<FineLoader> fineLoader_;
  uint64_t fineFrame_ = 0;
  void FineRun();
  bool FineMake(const FineMesh& f, ScmAhead* scm) const;  // (on any thread)
  size_t FineSet(const FineMesh* f, gfx::Buffer vertices, gfx::Buffer indices);  // (how many models took them)
  struct MeshesAhead;                      // (models.cpp: the thread, its jobs, what it made)
  std::unique_ptr<MeshesAhead> meshesAhead_;
  void AskMeshes(MeshJob job);             // (these on the frames' thread)
  bool MeshesPending(const std::string& what) const;
  std::unique_ptr<ScmAhead> TakeScm(const std::string& key);
  bool TakeBones(const std::string& skeletonMesh, std::vector<ModelBone>* out);
  // [sidefiles] (the optimisation pass, 2026-12-11) The small files beside a remastered model that Build reads (its
  // machinery, treads, contrails, prints, lamps; none for a wreck), read on the meshes' thread for a kind made ahead, as
  // Build would read them, and the finest mesh's own bones a factory's machinery adds: Build takes them (SideFile,
  // TakeOwnBones) and reads from the disk itself only what was not read ahead. The same bytes either way.
  static std::vector<std::string> SideFilesOf(const BuildPlan& plan, const std::string& base, const std::string& stem);
  std::optional<std::string> SideFile(const std::string& path);
  bool TakeOwnBones(const std::string& finest, std::vector<ModelBone>* out);
  std::vector<std::string> MeshesTextures(const std::string& what);  // (taken: asked once)
  void DropMeshes(const std::string& what);  // (what was made for it and not taken let go of; a job not begun dropped)
  void MeshesRun();                          // (the meshes' thread)
  void MeshesWork(const MeshJob& job);
  const Model* FromDisplay(const std::string& key, const std::string& base, const DisplayEntry& entry, const std::string& faction,
                           bool effect = false);
  // A blueprint file's levels: their file names, and the model's scale. False when it has none to draw.
  // (`meshBlueprint`: where the blueprint holds no mesh, the mesh blueprint it names instead, if any)
  // [mapprops] where a blueprint path is read from: a /maps/<map>/... one /maps lacks, from the maps' drawn-only root where it is
  // there (remasters.h kRemasteredMaps); else the path as given. (The model stays keyed, and its prop look found, by the given.)
  std::string DrawnOnly(const std::string& normalized) const;
  // [setonsv123] (PlanBuild, PrefetchBlueprints, Renew) the 16 stream meshes /maps/setons_r/env/props/stream_{spring_water,
  // trib_water,fall_water,fall_foam}_lod{0..3}.scm read from /remastered-maps/SETONS_R/astra/env/props/ (her baked ones),
  // only where astraSetons is on() and all 16 are there; every other file as given
  void AstraMeshes(std::vector<LodSource>* sources) const;
  bool ReadSources(const std::string& path, std::vector<LodSource>* sources, float* scale, std::string* error,
                   std::string* meshBlueprint = nullptr);
  // `stem`: a remastered model's files under another name in its folder (a wreck's: "<id>_wreck"); then no lamps.
  void Build(Model* m, const std::string& what, const std::string& base, std::vector<LodSource> sources, bool original, bool merged,
             const std::string& faction = std::string(), bool effect = false, const std::string& stem = std::string());
  std::unordered_map<std::string, DisplayEntry> display_;  // by unit id, or by a prop's blueprint path
  const std::unordered_map<std::string, DisplayEntry>& Looks() const { return looksOf_ ? looksOf_->display_ : display_; }  // [unitslive]
  // [hitches] A unit's model's files (its levels' meshes and textures, the remastered ones too: Prefetch's list); whether
  // that model is made already
  std::vector<std::string> UnitFiles(const std::string& unitId);
  // [ownskins] The start of the names of a remastered model's own textures ("/preview/<id>/textures/<id>_lab_"); and of the
  // textures a level's blueprint names those Build draws with (all of ours being readable), where `lab` is that start ("": the level has none of ours).
  std::string OwnLab(const BuildPlan& plan) const;
  void NamedTextures(const LodSource& s, const std::string& lab, std::vector<std::string>* out) const;
  bool UnitMade(const std::string& unitId);
  struct Ahead {           // [hitches] (ReadAheadUpgrade; [spikes] MakeAhead)
    std::string of, path;  // the unit kind that appeared, its blueprint file (empty: asked for itself, MakeAhead)
    std::string to;        // what it upgrades to (once its blueprint is read), or the kind asked for
    std::vector<std::string> files;
    // 0 its blueprint being read, 1 the kind's textures and meshes being made (off the frames' thread), 3 the model,
    // 4 a remastered kind's own wreck (its files asked for with the kind's)
    int stage = 0;
    bool wreck = false;  // [spikes] (it has a remastered wreck of its own: made after the model)
    bool wreckOnly = false;  // [wreckahead] (its model is made: its wreck's files alone)
    bool wreckAsked = false;              // [spikes] (its wreck's textures named by its blueprint asked for: wreckFiles)
    std::vector<std::string> wreckFiles;
    std::string meshesOf;                 // [spikes] (its meshes' job's `what`: MeshJob)
  };
  void AskFiles(Ahead* a);  // [spikes] (a kind's files: its textures made ahead, its meshes too (MeshJob); stage 1)
  struct ShotAhead {  // [shotahead]
    std::string path, unit;  // the projectile's blueprint file; the unit whose own shell it is ("": every unit's)
    std::vector<std::string> textures, others;
    bool asked = false;  // (its files asked for)
  };
  std::vector<ShotAhead> shots_;
  std::unordered_set<std::string> shotsAsked_;
  void AskShot(const std::string& blueprint, const std::string& unit);
  bool ShotStep();  // (at most one asked for or made; true when a model was made)
  std::vector<ShotAhead> kinds_;  // [edgelive] (AskKinds)
  bool KindStep();                // (as ShotStep)
  void KindFiles(const std::string& path, std::vector<std::string>* files);  // (the files a blueprint's model is made of)
  void FilesOf(const std::string& base, const std::string& stem, std::vector<LodSource> sources, bool merged, std::vector<std::string>* files) const;
  void FinishAhead(size_t k);  // [spikes] (ahead_[k] done with: erased, what was made for it let go of)
  // [spikes] (FromDisplay) the levels and scale a model from a blueprint file was made from, by its path
  struct BuiltFrom {
    std::vector<LodSource> sources;
    float scale = 1;
  };
  std::unordered_map<std::string, BuiltFrom> builtFrom_;
  PropLooks propLooks_;  // [proplooks]
  struct PartMap {  // [unitmaterials]
    std::vector<UnitPart> parts;
    gfx::Texture map, wear;
  };
  const PartMap& PartMapOf(const std::string& blueprintId);
  std::unordered_map<std::string, PartMap> partMaps_;
  std::vector<UnitMaterial> unitMaterials_;
  bool unitMaterialsRead_ = false;
  struct MaterialSet {
    gfx::Texture albedo, normal, arh;
  };
  std::map<std::string, MaterialSet> materialSets_;  // by the materials' names together
  struct LightsFrom {  // [unitlights]
    std::string file, mesh;
    std::vector<std::string> bones;
    std::string finest;  // its finest level's mesh
    bool ours = false;
  };
  const Model* surfaceOf_ = nullptr;
  std::shared_ptr<const UnitSurface> surface_;
  std::unordered_map<const Model*, LightsFrom> lightsFrom_;
  std::map<const Model*, std::string> oldMesh_;  // [outline] the game's own models' finest meshes (ReadSurface)
  std::map<const Model*, std::array<std::string, 2>> oldTextures_;  // [lines] their finest albedo and normal map files (OriginalTexture)
  bool ReadLights(Model* m, const std::string& text, const std::string& file, const std::string& mesh, std::vector<std::string>* bones);
  static bool SameSources(const std::vector<LodSource>& a, const std::vector<LodSource>& b);
  std::vector<Ahead> ahead_;
  std::unordered_set<std::string> asked_;  // [unitslive] (AskUnits' kinds and shots, the last time)
  std::vector<std::string> aheadSeen_;  // (the kinds asked about, each once)
  std::vector<std::string> wreckLater_;  // [wreckahead] the kinds made as they were wanted, whose own wrecks are to be made ahead
  bool makingAhead_ = false;
  gfx::Device* device_;
  const moho::Vfs* vfs_;
  std::unordered_map<std::string, bool> byUnitFiles_;  // [byunit] (ShotEffectByUnit: whether the file is there)
  TextureCache* textures_;
  std::unordered_map<std::string, std::unique_ptr<Model>> models_;
  std::unordered_map<std::string, std::pair<int, const Model*>> meshScales_;  // (Mesh) how many sizes of one there are, and the first (never let go of)
  std::unordered_map<std::string, PersonalShieldLook> personalShields_;  // by unit id
  std::unordered_map<std::string, std::string> factions_;  // [wakes] by unit id (Faction)
  std::unordered_map<std::string, std::vector<std::string>> categories_;  // [debriscommander] by unit id (HasCategory)
  std::unordered_map<const Model*, std::unique_ptr<Model>> shells_;      // by the model they lie round
  std::unordered_map<std::string, std::string> unitPaths_;  // unit id -> its blueprint file
  // every mod's unit blueprint file by its name ("<id>_unit.bp"), the first in path order: one search of
  // /mods when the first unit that is not the game's own is asked for (instead of one search each)
  std::unordered_map<std::string, std::string> modUnits_;
  bool modUnitsListed_ = false;
  std::unordered_map<const Model*, std::unique_ptr<Model>> wrecks_[2];  // by the model it is of: [1] with its own scale
};

}  // namespace render
