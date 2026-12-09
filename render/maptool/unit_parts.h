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
#include "part_space.h"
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
struct KitPiece {
  std::string name, title, kind;  // plate, piece, wire, armor (over a wire: links of its own, y along the wire, z away from the hull)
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
  float size[3] = {0, 0, 0};   // wide, high, thick (a wire's: its link's, its pitch, its thickness)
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
  bool operator==(const UnitPart&) const = default;
};
struct UnitParts {
  std::vector<UnitPart> parts;
  uint32_t next = 1;
  bool operator==(const UnitParts&) const = default;
  const UnitPart* Part(uint32_t id) const;
};

// A part as it was made.
struct MadePart {
  struct Corner {
    render::Vec3 at, normal;
    int bone = 0;  // of the unit's, or (kLink and on) a link of `wires`: kLink + wire * 64 + link
  };
  static constexpr int kLink = 1024;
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
};

// What a part is made of before its edges are known: places and their bones; triangles, anticlockwise seen from outside.
struct RawPart {
  std::vector<render::Vec3> at;
  std::vector<int> bone;
  std::vector<std::array<uint32_t, 3>> triangles;
  std::vector<int> role;  // of the kit's
  std::vector<render::Vec3> normal;  // a place's, where it is known (the triangles' own decide elsewhere)
  uint32_t Add(render::Vec3 p, int b) { return at.push_back(p), bone.push_back(b), static_cast<uint32_t>(at.size() - 1); }
  void Face(uint32_t a, uint32_t b, uint32_t c, int r, bool flip) {
    triangles.push_back(flip ? std::array<uint32_t, 3>{a, c, b} : std::array<uint32_t, 3>{a, b, c}), role.push_back(r);
  }
};

struct Turret {  // a weapon's
  std::string yaw, pitch;  // bones, lower case ("": none)
  float yawFrom = 0, yawTo = 0, pitchFrom = 0, pitchTo = 0;  // degrees, against rest
};

// The unit the parts are made for: its surface at rest, read once.
class PartMaker {
 public:
  PartMaker(std::shared_ptr<const render::UnitSurface> surface, const render::Model& model);
  // Null with why: it cannot be made. `rough`: for a picture under the mouse (a wire's way is not looked for).
  std::shared_ptr<const MadePart> Make(const Kit& kit, const UnitPart& part, bool rough, std::string* why) const;
  const std::shared_ptr<const render::UnitSurface>& Surface() const { return surface_; }
  std::vector<Turret> turrets;  // the unit's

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
};

// A wire's joints, or a part's corners, with the unit posed so: world units, the unit not turned.
std::vector<render::Vec3> PosedCorners(const MadePart& part, const render::Model& model, const std::vector<render::FrameBone>& pose);
std::vector<render::Vec3> PosedWire(const MadePart::Wire& wire, const render::Model& model, const std::vector<render::FrameBone>& pose, size_t count, float* length);

// A moving wire's links: their bones at rest (model units; named name_1 and on), and as the unit is posed (as Posed gives its bones).
std::vector<render::ModelBone> LinkBones(const MadePart::Wire& wire, const std::string& name);
std::vector<render::FrameBone> PosedLinks(const MadePart::Wire& wire, const render::Model& model, const std::vector<render::FrameBone>& pose);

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
