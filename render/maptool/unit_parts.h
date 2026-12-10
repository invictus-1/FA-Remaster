// [unitparts] Parts put on a unit (the part_ commands): plates and ready-made pieces that sit on its surface, and wires between two
// places. They come from kits, a folder for each faction: kUnitLibrary/parts/<faction>/kit.json and its meshes (render/maptool/README.md).
// A part is kept as values and as points on the MODEL at rest, as a paint stroke is (unit_paint.h), and made from them again at every
// change. Lengths here are world units ("the model at rest, in its size in the game"): model units times Model::scale.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../wire_curve.h"
#include "../models.h"
#include "core/vfs.h"
#include "map_lights.h"
#include "part_lights.h"
#include "part_space.h"
#include "part_thrusters.h"
#include "part_wings.h"
#include "part_treads.h"
#include "part_turrets.h"
#include "unit_faces.h"
#include "unit_paint.h"

namespace maptool {

struct KitRole {  // what a face is made of
  std::string name;
  float color[3] = {0.5f, 0.5f, 0.5f};  // as on the screen
  float roughness = 0.5f, metal = 0.5f, glow = 0;
  bool army = false;  // the army's colour
  bool operator==(const KitRole&) const = default;
};
struct KitMesh {
  std::vector<render::Vec3> points;
  std::vector<std::array<uint32_t, 3>> triangles;
  std::vector<int> roles;  // of the kit's, one a triangle
};
// [barrels] A barrel is a row of sections along a line, the muzzle's last. Lengths and thicknesses in barrels' thicknesses (1: as thick as the barrel).
struct BarrelSection {
  std::string shape = "tube";  // tube, jacket (flat sides), cone, collar, ribs, light (lit rings sunk between collars), vents, brake
  float length = 1, thick = 1, thickEnd = 0;  // (0: as thick as it begins; a cone's: three quarters)
  std::string tone;   // one of the kit's, or a colour; a light's: the light's colour, army or off ("": its own)
  float bevel = -1;   // (below 0: the shape's)
  int sides = 0, count = 0;  // (0: the shape's) count: ribs, lit rings, vents round it, a brake's openings along it
  bool moves = false;        // it slides with the recoil
  bool operator==(const BarrelSection&) const = default;
};
bool ReadSection(const render::JsonValue& v, BarrelSection* section, std::string* why);  // what is not given stays
bool ReadSections(const render::JsonValue& v, std::vector<BarrelSection>* out, std::string* why);
std::string SectionsJson(const std::vector<BarrelSection>& sections);
float LengthOf(const std::vector<BarrelSection>& sections);

struct KitPiece {
  std::string name, title, kind;  // plate, piece, wire, armor (over a wire: links of its own, y along the wire, z away from the hull), barrel
  int role = 0;                   // the one `tone` changes
  std::vector<std::array<float, 2>> outline;  // a plate's, anticlockwise; its middle at 0, 0
  std::vector<std::array<float, 2>> edge;     // inset and height, from foot to top
  float gap = 0;                              // between two in a row
  KitMesh mesh;                // a piece's; a wire's link, from its joint at 0 to the next at y = pitch
  float keep[3] = {0, 0, 0};   // so much at its rims keeps its size when it is made wider, higher, thicker
  float mouth = 0;             // a socket's: how high over the surface the wire leaves it
  float pitch = 0, stiff = 0.3f, sag = 0;
  float fits = 0;              // an armor's: how thick a wire it is made for
  std::string armor;           // a wire's own, a piece of the same kit ("": none)
  std::string socket;          // at both of a wire's ends: a piece of the same kit ("": none)
  float size[3] = {0, 0, 0};   // wide, high, thick (a wire's: its link's, its pitch, its thickness; a barrel's: thick, long, thick)
  std::vector<BarrelSection> sections;  // a barrel's
  float bore = 0;                       // its muzzle's opening, a share of its end (0: closed)
  std::string boreTone;                 // ("": dark)
  TurretShape turret;                   // [turrets] a turret's
  TreadShape tread;                     // [treads] a tread's, a wheel's
  WheelShape wheel;
  LightShape light;                     // [smalllights] a light's
  ThrusterShape thruster;               // [thrusters] an engine's
  WingShape wing;                       // [wings] a wing's
};
struct Kit {
  std::string name, title;  // name: its folder
  std::vector<KitRole> roles;
  std::vector<KitPiece> pieces;
  const KitPiece* Piece(const std::string& name) const;
  int Role(const std::string& name) const;
};
// Every kit there is; what cannot be read is left out, and said in `wrong`.
std::vector<Kit> ReadKits(const moho::Vfs& vfs, std::vector<std::string>* wrong);

// A tone of the kit, army or #rrggbb ("": the role `own`), as a place of the palette that `roles` gives the kit's roles; -1 and why.
int ToneOf(const Kit& kit, const std::string& tone, int own, const std::vector<int>& roles, std::vector<KitRole>* palette, std::string* why);
int DarkOf(const Kit& kit);  // its darkest role
struct RawPart;
// [treads] A wheel or a tread of the kit, for its picture.
void TreadPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw);
void LightPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw);  // [smalllights]
void ThrusterPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw);  // [thrusters]
void WingPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw);  // [wings]

// A small picture of a piece, for a list: RGBA, rows from the top, clear round it (a wire: a bow of its links). `army`: the army's colour, 0..1.
std::vector<uint8_t> PiecePicture(const Kit& kit, const KitPiece& piece, int width, int height, const float army[3]);

struct UnitPart {
  uint32_t id = 0;
  std::string kit, piece;
  std::vector<PaintPoint> points;  // a plate's or piece's: one place, or a row's path; a wire's: its start, what it passes over, its end
  bool mirror = false;
  float size = 1;                          // all of it, times the kit's
  float width = 0, height = 0, thickness = 0;  // world units; 0: the kit's, times size
  float turn = 0, lift = 0;                // degrees; world units farther out
  std::string tone;                        // another of the kit's roles in place of its own, or a colour, #rrggbb
  std::string glow;                        // its light: #rrggbb, army, off ("": the kit's)
  float strength = -1;                     // the light's, 0..1 (below 0: the kit's)
  int bone = -1;                           // it rides on this one (-1: the one it lies on)
  int count = 0;                           // a row's: so many (0: as many as fit)
  float gap = -1;                          // a row's, world units (below 0: the kit's)
  std::string fill;                        // a plate's: face (it takes the shape of the flat face under each of its places), alike (on every one like it too)
  int columns = 1, rows = 1;               // and is cut into so many
  float slack = -1;                        // a wire's: how much longer than its shortest way (below 0: 0.06; one that moves, what its turrets' turns ask for)
  float stiff = -1, sag = -1;              // a wire's, 0..1 (below 0: the kit's)
  int strands = 1;                         // a wire's: so many side by side
  float twist = 0;                         // and so many turns round each other on its whole way
  std::string socket, armor, armorTone;    // a wire's: pieces of the kit, or none ("": the kit's)
  float socketSize = 1, armorSize = 1, armorLength = 1, armorTurn = 0;  // times the kit's; degrees round the wire
  float armorGap = -9;                     // between two, in lengths of one; below 0 they overlap (-9: the kit's)
  // a barrel's. `weapon` (from 1; 0: put there by hand, one place each): in place of that weapon's old ones; its points are then pairs, where
  // it begins and its muzzle, their normals along it
  int weapon = 0;
  float detail = 0;                        // 1 all of it, less: fewer sides and edges (0: by the unit's size)
  std::vector<BarrelSection> sections;     // (none: the kit's)
  float length = 0, spacing = 0;           // world units; 0: the old one's, the kit's; as much as they need
  std::string layout, aim;                 // several (count): side (""), stack, ring; by hand: out (""), ahead, up
  float bore = -1;                         // (below 0: the kit's)
  std::string boreTone;
  bool keepOld = false;                    // the old one stays to be seen
  float clear = 0;                         // what lies this near its line goes with the old one, world units (0: as thick as it was)
  // [oldparts] In place of old parts of the unit: those its points lie on, as large as they were. piece: one of the kit's; same: their own
  // shape in the kit's tone; none: only taken away. alike: every one of that shape; with: what sits on them goes too
  bool old = false, alike = false, with = true;
  // [turrets] A turret's points, for each place: its joint (normal: ahead), the joint its guns tilt about, then where each old barrel begins and
  // its muzzle. thickness: the barrels'; aim down: it hangs. A barrel that belongs to one: that one's id
  TurretShape turret;
  uint32_t inTurret = 0;
  // [treads] A tread's points: for each, the middle of its place on the ground (normal: to its outer side). Wheels': the middle of each
  // (normal: the same). What of the unit was there is no longer drawn (keepOld: it is)
  TreadShape tread;
  WheelShape wheel;
  // [smalllights] A row of lights, on one place or along a path (height below 0: none of its own, the kit's)
  LightShape light = [] { LightShape s; s.height = -1; return s; }();
  // [thrusters] An engine's points: one each, where its nozzle ends (anchor: its middle, its intake). thickness: its body's width; length: all of it;
  // aim: which way its flame goes, back (""), down, out, bone (as its bone points), ahead, up; count, layout, spacing: several side by side
  ThrusterShape thruster;
  // [wings] A wing's points: one each, its root's leading edge; it goes out to the side its place lies on. turn: swung back, degrees; lift: up
  WingShape wing;  // (plan "": the piece's)
  bool operator==(const UnitPart&) const = default;
};
struct UnitParts {
  std::vector<UnitPart> parts;
  uint32_t next = 1;
  bool operator==(const UnitParts&) const = default;
  const UnitPart* Part(uint32_t id) const;
};

// [treads] A corner of a belt that runs: which side's it is (0: no belt; 1: +x; 2: -x), how many links along it, its place across a column, which
// way its links run (ahead along the ground) and which way `across` grows.
struct BeltPoint {
  int side = 0;
  float links = 0, across = 0;
  render::Vec3 along, over;
};
// A part as it was made.
struct MadePart {
  struct Corner {
    render::Vec3 at, normal;
    int bone = 0;  // of the unit's, or (kLink and on) a link of `wires`: kLink + wire * 64 + link; kWheel and on: of `wheels`
    BeltPoint belt;  // [treads]
  };
  static constexpr int kLink = 1024, kWheel = 1 << 20;
  struct Wheel {  // [treads] one that turns as the unit drives: model units
    int bone = 0;  // it sits on
    render::Vec3 at;
    float radius = 1, way = 1;  // way: -1 it turns backwards as the unit drives ahead
    // [smalllights] No wheel but lights that shine by themselves (way 0), as <ID>_machinery.json's glow has it
    float period = 0, phase = 0, low = 0;
    bool beat = false;
  };
  std::vector<Wheel> wheels;
  UnitPart of;
  std::vector<Corner> corners;
  std::vector<std::array<uint32_t, 3>> triangles;
  std::vector<KitRole> roles;  // the ones used
  std::vector<uint8_t> role;   // of `roles`, one a triangle
  struct Wire {                // that moves: its two ends are on two bones
    int from = 0, to = 0;
    render::WireEnds rest;
    float length = 0, sag = 0, thick = 0;  // (rest, length and thick: model units)
    int links = 0;
  };
  std::vector<Wire> wires;
  std::vector<std::vector<PaintPoint>> lines;  // its outlines, or its wires' middles, model units
  std::vector<std::string> notes;
  int pieces = 0;
  float length = 0, slack = 0;  // a wire's
  std::vector<uint32_t> body;   // a triangle's: which of its plates or barrels it belongs to
  std::vector<uint32_t> like;   // a body's: those with the same number are the same shape, made the same way round
  std::vector<uint32_t> hides;  // triangles of the unit's own (UnitSurface::corners / 3) that are not drawn
  float thick = 0, gone = 0;    // a barrel's thickness and how far the old one reached, world units
  std::vector<float> ends;      // where its sections end along it, from 0, world units
  std::vector<TurretGrip> grips;  // [turrets]
};

// What a part is made of before its edges are known: places and their bones; triangles, anticlockwise seen from outside.
struct RawPart {
  std::vector<render::Vec3> at;
  std::vector<int> bone;
  std::vector<std::array<uint32_t, 3>> triangles;
  std::vector<int> role;  // of the kit's
  std::vector<uint32_t> body;  // (MadePart::body)
  uint32_t now = 0;
  std::vector<render::Vec3> normal;  // a place's, where it is known (the triangles' own decide elsewhere)
  std::vector<BeltPoint> belt;       // the same
  uint32_t Add(render::Vec3 p, int b) { return at.push_back(p), bone.push_back(b), static_cast<uint32_t>(at.size() - 1); }
  void Face(uint32_t a, uint32_t b, uint32_t c, int r, bool flip) {
    triangles.push_back(flip ? std::array<uint32_t, 3>{a, c, b} : std::array<uint32_t, 3>{a, b, c}), role.push_back(r), body.push_back(now);
  }
};

struct BarrelTones {  // a section's, places of the palette
  int own = 0, light = 0, dark = 0, bore = 0;
};
struct BarrelLine {
  render::Vec3 from, along, across, up;
  float length = 1, thick = 1, bore = 0, detail = 1;
  int fixed = 0, moving = 0;  // bones
};
// `level`: 0 all of it, 1 half the sides, 2 and 3 plain tubes. `ends`: where each section ends.
void AddBarrel(const std::vector<BarrelSection>& sections, const std::vector<BarrelTones>& tones, const BarrelLine& line, int level, RawPart* raw, std::vector<float>* ends);

struct OldBarrel {  // one of a weapon's, as the unit has it
  bool found = false;
  PaintPoint base, end;
  float length = 0, thick = 0, reach = 0;  // world units; reach: how far its widest lies from its line
};

struct UnitBody {  // triangles that hang together, on one bone; world units
  int bone = 0;
  std::vector<uint32_t> triangles;
  render::Vec3 low, high, middle;
  float area = 0, spread = 0;  // spread: how far its surface lies from its middle
};
class UnitBodies {
 public:
  UnitBodies(const render::UnitSurface& surface, float scale, float extent);
  const std::vector<UnitBody>& All() const { return all_; }
  int Of(uint32_t triangle) const { return of_[triangle]; }
  float Area() const { return area_; }
  std::vector<int> Alike(int body) const;  // of its size and shape; itself the first
  std::vector<int> On(int body) const;     // what sits on it

 private:
  std::vector<UnitBody> all_;
  std::vector<int> of_;
  float area_ = 0;
};

struct OldFace {  // a triangle of the unit's own that is still drawn
  uint32_t triangle = 0;
  float area = 0, sharp = 0, u = 0, v = 0;  // world units; its texture's pixels a world unit; its middle there
  bool seen = false;                        // nothing lies close over it
};

struct OldTread {  // [treads] of the unit's own, one belt with what is inside it; model units
  PaintPoint place;                           // (UnitPart::points)
  render::Vec3 low, high;
  std::vector<std::array<float, 2>> outline;  // from the side: z, y
  std::vector<uint32_t> faces;
};
struct OldWheel {
  PaintPoint place;
  float radius = 0, width = 0;
  std::vector<uint32_t> faces;
};
struct Turret {  // a weapon's
  std::string yaw, pitch;  // bones, lower case ("": none)
  float yawFrom = 0, yawTo = 0, pitchFrom = 0, pitchTo = 0;  // degrees, against rest
  bool steep = false;  // it shoots at aircraft or in a high arc: the whole of its tilt is used
};

// The unit the parts are made for: its surface at rest, read once.
class PartMaker {
 public:
  PartMaker(std::shared_ptr<const render::UnitSurface> surface, const render::Model& model);
  // Null with why: it cannot be made. `rough`: for a picture under the mouse (a wire's way is not looked for).
  std::shared_ptr<const MadePart> Make(const Kit& kit, const UnitPart& part, bool rough, std::string* why) const;
  const std::shared_ptr<const render::UnitSurface>& Surface() const { return surface_; }
  std::vector<Turret> turrets;  // the unit's
  int level = 0;                // (a barrel's, AddBarrel)
  bool treadsRun = false;       // [treads] the foot of its texture slides as it drives
  // The old barrel behind a muzzle: what lies round its line from there back to its turret. `room`: how near the next muzzle is, halved.
  const UnitBodies& Bodies() const;
  // `hides`: those left out, in order; `width`, `height`: the texture's.
  std::vector<OldFace> OldFaces(const std::vector<uint32_t>& hides, int width, int height) const;
  OldBarrel Old(int muzzle, int fixed, int moving, float room) const;
  // [turrets] The unit's own triangles that turn with a turret (one place's points): all but what another turret on it turns, and (`barrels` no) but its barrels.
  std::vector<uint32_t> TurretFaces(const std::vector<PaintPoint>& place, float reach, bool barrels) const;
  // How large the old one is without its barrels, from its joint along its axes (x right, y up, z ahead), world units.
  bool MeasureTurret(const std::vector<PaintPoint>& place, float reach, bool down, render::Vec3* low, render::Vec3* high) const;
  float TurretShare(const std::vector<PaintPoint>& place, float reach) const;  // of the unit's surface, without its barrels
  // [oldparts] The edges of the old parts that `part` (old: its points, alike, mirror, with) is in place of: two points each, model units.
  std::vector<std::vector<PaintPoint>> OldLines(const UnitPart& part) const;
  const std::vector<OldTread>& OldTreads() const;  // [treads] those whose texture runs; and the round wheels that are in none of them
  const std::vector<OldWheel>& OldWheels() const;

 private:
  struct Frame {  // where a plate or a piece sits
    render::Vec3 at, across, up, out;
    float bend[6] = {};  // its height over the plane: d + e x + f y + a x x + b y y + c x y
    float Over(float x, float y) const { return bend[0] + bend[1] * x + bend[2] * y + bend[3] * x * x + bend[4] * y * y + bend[5] * x * y; }
    render::Vec3 Place(float x, float y, float z) const;
    render::Vec3 Normal(float x, float y) const;
  };
  Frame Seat(const PaintPoint& at, render::Vec3 across, render::Vec3 up, float wide, float high, float thick, bool bends) const;
  bool Under(const Frame& f, float x, float y, float from, float most, float* height) const;
  void AddPlate(const KitPiece& piece, const UnitPart& part, const Frame& f, float wide, float high, int bone, bool flip, int role, RawPart* raw, MadePart* made, const std::vector<FlatPoint>* shape = nullptr) const;
  bool AddFaces(const KitPiece& piece, const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, int role, RawPart* raw, MadePart* made, std::string* why) const;
  void HideOld(const PaintPoint& base, const PaintPoint& end, float reach, std::vector<uint32_t>* hides) const;
  bool AddBarrels(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;
  bool AddOld(const KitPiece* piece, const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, const std::vector<int>& roles, int role, RawPart* raw, MadePart* made, std::string* why) const;
  struct OldOne {
    int body;
    PaintPoint at;
    bool seat;  // (a place of its own for the piece)
  };
  bool OldOnes(const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, std::vector<OldOne>* all, std::string* why) const;
  std::vector<int> OldGone(const UnitPart& part, int body) const;  // it, and what goes with it
  bool Turned() const;
  bool AddTurrets(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;
  bool AddTreads(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;
  bool AddLightRows(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;
  bool AddThrusters(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;  // [thrusters]
  bool AddWings(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const;  // [wings]
  const UnitFaces& Faces() const;
  void AddPiece(const KitPiece& piece, const UnitPart& part, const Frame& f, float wide, float high, int bone, bool flip, const std::vector<int>& roles, RawPart* raw, MadePart* made) const;
  bool AddWire(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, const std::vector<int>& armorRoles, const std::vector<int>& socketRoles, bool rough, RawPart* raw, MadePart* made, std::string* why) const;
  std::vector<render::Vec3> FixedWire(const render::WireEnds& ends, const std::vector<PaintPoint>& points, const UnitPart& part, float thick, float stiff, float sag, MadePart* made) const;
  std::vector<render::Vec3> Outward(const std::vector<render::Vec3>& line, const std::vector<render::Vec3>& ways, const render::WireEnds& ends, float thick, bool rough) const;
  std::shared_ptr<const PartSpace> SpaceIn(render::Vec3 low, render::Vec3 high, float cell) const;

  std::shared_ptr<const render::UnitSurface> surface_;
  const render::Model* model_;
  float scale_ = 1, extent_ = 1;
  Hull hull_;
  mutable std::shared_ptr<const PartSpace> whole_, last_;
  mutable std::shared_ptr<const UnitFaces> faces_;
  mutable std::shared_ptr<const UnitBodies> bodies_;
  mutable std::shared_ptr<std::vector<OldTread>> oldTreads_;
  mutable std::vector<OldWheel> runningWheels_;
  mutable std::shared_ptr<const std::vector<OldWheel>> oldWheels_;
};

// A wire's joints, or a part's corners, with the unit posed so: world units, the unit not turned.
std::vector<render::Vec3> PosedCorners(const MadePart& part, const render::Model& model, const std::vector<render::FrameBone>& pose);
std::vector<render::Vec3> PosedWire(const MadePart::Wire& wire, const render::Model& model, const std::vector<render::FrameBone>& pose, size_t count, float* length);

// A moving wire's links: their bones at rest (model units; named name_1 and on), and as the unit is posed (as Posed gives its bones).
std::vector<render::ModelBone> LinkBones(const MadePart::Wire& wire, const std::string& name);
std::vector<render::FrameBone> PosedLinks(const MadePart::Wire& wire, const render::Model& model, const std::vector<render::FrameBone>& pose);

// [treads] A wheel as its unit is posed, turned by so far a drive ahead.
render::FrameBone RolledWheel(const MadePart::Wheel& wheel, const render::Model& model, const std::vector<render::FrameBone>& pose, float ahead);

// What is wrong as the unit's turrets and barrels turn through all they can.
struct PartTrouble {
  uint32_t part = 0;
  std::string what;
  BoneTurns pose;  // where it is worst
  render::Vec3 at;  // there, world units, the unit not turned
  float by = 0;
};
std::vector<PartTrouble> CheckParts(const std::vector<std::shared_ptr<const MadePart>>& parts, const render::UnitSurface& surface, const render::Model& model, const std::vector<Turret>& turrets);

}  // namespace maptool
