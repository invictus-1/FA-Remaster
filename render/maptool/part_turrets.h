// [turrets] A turret made from values: a ring, a shell of three heights (or a ball), raised plates on its faces, housings the barrels come
// out of, and fittings from the kit. Its barrels are a part of their own (part_barrels.cpp). Shares are of the shell's own measures, so that one shape fits any unit.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "../view.h"

namespace render {
struct JsonValue;
}

namespace maptool {

struct RawPart;
struct Kit;

struct TurretFitting {
  std::string piece, face = "roof";  // roof, side, cheek, front, rear
  float x = 0, y = 0;                // from the face's middle to its rims, -1..1; the roof's y goes ahead
  float size = 0.2f;                 // its longer side, of the shell's width
  float turn = 0;
  bool both = false;                 // on the other side too
  std::string tone;
  bool operator==(const TurretFitting&) const = default;
};

struct TurretShape {
  std::string form = "closed";     // closed, open (two cheeks with the guns between them: for guns that tilt up far), ball
  std::string housing = "sleeve";  // sleeve (one a barrel), shared, ball, launcher (a block of tubes), none
  std::string barrel;              // the kit's that goes into it ("": none of its own)
  std::string sideTone, cheekTone, roofTone, roofFrontTone, rearTone, housingTone;  // ("": the piece's; army: the army's colour)
  float length = 0, width = 0, height = 0;  // world units (0: as the old turret)
  float ahead = 0, lift = 0;                // the shell's middle and foot from the turret's joint, world units
  float front = 0.6f, rear = 0.6f;          // how wide those faces are, of the width
  float cheek = 0.3f, rearCheek = 0.2f;     // how far back (and forward) the slanted corners reach, of the length
  float waist = 0.45f, foot = 0.9f;         // where it is widest, of the height; how wide it begins
  float roof = 0.75f;                       // how wide the roof is
  float slope = 0.2f, rearSlope = 0.06f;    // how far the roof stays behind the front, and the rear, of the length
  float tilt = 0.12f;                       // how far the roof falls towards the front, of the height
  float ring = 0.8f, ringHeight = 0.1f;     // of the width; of the height, under the foot
  float plate = 0.05f, gap = 0.015f;        // the plates' thickness (0: none) and the gaps round them, of the width
  float roofPlates = 2;                     // rows of them on the roof
  float floor = 0.3f;                       // open: how high the part between its cheeks is, of the height
  float housingSize = 1.9f, housingLength = 1.2f;  // in barrels' thicknesses: how wide; how far out of the front
  float columns = 3, rows = 2;              // a launcher's tubes
  std::vector<TurretFitting> fittings;
  bool operator==(const TurretShape&) const = default;
};

struct TurretValue {
  const char* name;
  float TurretShape::*value;
  float low, high;
};
struct TurretWord {
  const char* name;
  std::string TurretShape::*value;
};
extern const std::vector<TurretValue> kTurretValues;
extern const std::vector<TurretWord> kTurretWords;
bool ReadTurret(const render::JsonValue& v, TurretShape* shape, std::string* why);  // what is not given stays
bool ReadFitting(const render::JsonValue& v, TurretFitting* fitting, std::string* why);
std::string TurretJson(const TurretShape& shape);

struct TurretTones {  // places of the palette
  int own = 0, side = 0, cheek = 0, roof = 0, roofFront = 0, rear = 0, housing = 0, dark = 0;
  std::vector<std::vector<int>> fittings;  // each one's, for the kit's roles
};
struct TurretGun {
  render::Vec3 from, along;  // where the barrel begins
  int bone = 0;              // that tilts
};
struct TurretSeat {
  render::Vec3 at, right, up, ahead;  // the joint; the turret's axes
  render::Vec3 tilts;                 // the joint its guns tilt about
  int bone = 0, tiltBone = 0;
  float thick = 0.1f;                 // the barrels'
  float tiltFrom = 0, tiltTo = 0;     // degrees, up
  bool flip = false;                  // its fittings on the other side
  std::vector<TurretGun> guns;
};
struct TurretGrip {  // something to take hold of and drag
  std::string name;         // of the value
  render::Vec3 at, along;   // world units; the value grows that way
  float per = 1;            // and by so much for each world unit
};
struct TurretMade {
  std::vector<uint32_t> like;  // RawPart::body's
  std::vector<std::vector<render::Vec3>> lines;
  std::vector<TurretGrip> grips;
  float most = 90, least = -90;  // how far the guns can tilt without going through the shell, degrees
  int fittings = 0;
};
// `level`: 0 all of it, 1 no fittings, 2 and 3 no plates.
void AddTurret(const Kit& kit, const TurretShape& shape, const TurretTones& tones, const TurretSeat& seat, float detail, int level, RawPart* raw, TurretMade* made);

}  // namespace maptool
