// [treads] Treads and wheels made from values. A wheel is turned about its axle: tire with its pattern, rim, face, hub, bolts, cap, lit ring,
// a sprocket's teeth. A tread is a belt round its wheels (drive, idler, road wheels, rollers) with a guard over it and a skirt beside it.
// Its belt is a smooth band; what runs on it is a strip of links drawn from values (DrawStrip), as a game's treads run: the strip slides.
// Shares are of the tread's own height or width, a wheel's of its radius, so that one shape fits any unit.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../view.h"

namespace render {
struct JsonValue;
}

namespace maptool {

struct RawPart;
struct KitRole;

struct WheelShape {
  std::string pattern = "none";  // the tire's: none, blocks, chevron, zigzag, ribs, paddles
  std::string face = "disc";     // disc, spokes, dish, armor, rings
  std::string points = "forward", runs = "forward";  // which way its tire's pattern points, which way it turns as the unit drives ahead: forward or reverse
  std::string tireTone, rimTone, hubTone, capTone, ringTone, lugTone;
  float radius = 0, width = 0;   // world units (a wheel of its own; 0: a tread's, or as the old one)
  float tire = 0.2f;             // how thick, of the radius (0: none)
  float shoulder = 0.3f;         // how round the tire's edges are, of its thickness
  float blocks = 18, blockHeight = 0.06f;
  float dish = 0.2f;             // how deep the face lies, of the width
  float spokes = 6;
  float hub = 0.32f, hubOut = 0.1f;  // of the radius; how far out
  float bolts = 8;
  float cap = 0, capSides = 8;   // an armour cap over the face, of the radius (0: none)
  float ring = 0;                // a lit ring round the hub, how wide
  float split = 0;               // a gap round its middle (a double wheel), of the width
  float teeth = 0, tooth = 0.14f;
  float lugs = 0, lug = 0.16f;   // blocks on its face round the hub, how large
  bool operator==(const WheelShape&) const = default;
};

// A link drawn from flat shapes, each over those before it. Points: along the link (0 to 1, and over into the next), across its column (0 to 1; 1 the belt's middle
// where there are two). height: 0 a groove's floor, 1 the surface; slope: how wide its edge is, in links; part: link, pad, lit.
struct LinkForm {
  std::vector<std::array<float, 2>> points;
  float height = 1, slope = 0.05f;
  std::string part = "pad";
  bool operator==(const LinkForm&) const = default;
};
struct TreadShape {
  std::string drive, idler, road, roller;     // the kit's wheels
  std::string driveAt = "rear";               // front or rear
  std::string pattern = "pads";               // pads, bars, blocks, chevron, claws, scales; after the originals: lock, bent, inset, octagon, grille, zigzag, slats, tiles, arrows; own (`forms`)
  std::vector<LinkForm> forms;
  std::string points = "forward", runs = "forward";  // which way its links point, which way it runs as the unit drives ahead: forward or reverse
  std::string skirt;                          // a plate of the kit ("": a plain one)
  std::string linkTone, padTone, litTone, guardTone, skirtTone, coverTone;
  float length = 0, width = 0, height = 0;    // world units; length 0: no tread
  float ahead = 0, lift = 0, out = 0;         // from its place, world units
  float front = 0.8f, frontLift = 0.15f;      // its foremost wheel with the belt on it, of the height; how far that is off the ground
  float rear = 0.8f, rearLift = 0.15f;
  float roadFront = 0.22f, roadRear = 0.22f;  // where the belt leaves the ground: from its ends, of the length
  float roads = 5, roadSize = 0.5f;           // road wheels, of the height with the belt
  float rollers = 2, top = 0.9f;              // under the belt's upper run, and how high that is, of the height
  float sag = 0.02f;                          // how far it hangs between them
  float thick = 0.07f;                        // the belt, of the height
  float wheels = 0.8f;                        // how wide the wheels are, of the belt
  float link = 0.3f;                          // a link's length, of the belt's width
  float columns = 1, stagger = 0;             // pads side by side; every second column's so far ahead, of a link
  float linkGap = 0.12f, bar = 0.45f;         // of a link: the gap to the next; how much of it is raised
  float relief = 0.16f, wear = 0.6f, lit = 0; // how deep it is, of a link; bright worn edges; light between the links
  float bolts = 2;                            // on each pad
  float guard = 0.06f, guardFront = 60, guardRear = 40, guardOut = 0.06f;  // how thick (0: none), of the height; how far it goes round the ends, degrees; how far over the belt's sides
  float skirtHigh = 0, skirtPlates = 4, skirtGap = 0.015f, skirtThick = 0.05f;  // how far down, of the height (0: none); of the height
  float cover = 0, coverIn = 0.12f;            // a panel inside its loop, how far out (1: level with the belt's side; 0: none); how far in from the belt, of the height
  bool operator==(const TreadShape&) const = default;
  bool SameLinks(const TreadShape& o) const;  // the same strip
};

template <class T>
struct ShapeValue {
  const char* name;
  float T::*value;
  float low, high;
};
template <class T>
struct ShapeWord {
  const char* name;
  std::string T::*value;
};
extern const std::vector<ShapeValue<WheelShape>> kWheelValues;
extern const std::vector<ShapeWord<WheelShape>> kWheelWords;
extern const std::vector<ShapeValue<TreadShape>> kTreadValues;
extern const std::vector<ShapeWord<TreadShape>> kTreadWords;
bool ReadWheel(const render::JsonValue& v, WheelShape* shape, std::string* why);  // what is not given stays
bool ReadTread(const render::JsonValue& v, TreadShape* shape, std::string* why);
std::string WheelJson(const WheelShape& shape);
std::string TreadJson(const TreadShape& shape);

struct WheelTones {  // places of the palette
  int own = 0, tire = 0, rim = 0, hub = 0, cap = 0, ring = 0, dark = 0, lug = 0;
};
struct WheelSeat {
  render::Vec3 at, out, ahead;  // its middle; its axle's outer end; ahead
  float radius = 1, width = 1;
  int bone = 0;
};
// `level`: 0 all of it, 1 no bolts and blocks, 2 and 3 plain discs.
void AddWheel(const WheelShape& shape, const WheelTones& tones, const WheelSeat& seat, float detail, int level, RawPart* raw);

// A tread from the side: z ahead from its middle, y up from the ground; everything in world units.
struct TreadWheel {
  std::string kind;  // drive, idler, road, roller
  float z = 0, y = 0, radius = 0;  // without the belt
};
struct TreadLoop {
  std::vector<TreadWheel> wheels;
  std::vector<std::array<float, 2>> points;  // the belt's outer side (z, y): along the ground ahead, up the front, back over the top
  float length = 0, thick = 0;
};
TreadLoop LoopOf(const TreadShape& shape, float detail, int level);
// The shape (length, height, front, rear, roadFront, roadRear, top ...) whose belt comes nearest to an old one's outline; how far off it is, of the height.
float FitLoop(const std::vector<std::array<float, 2>>& outline, TreadShape* shape);

// The links' strip: `links` of them along it, its height one column of the belt. For each texel its colour with its height (alpha), what it
// is made of (metal, roughness, glow, army) and its normal (green across, alpha along), RGBA, the first row at v = 0.
struct Strip {
  int width = 0, height = 0, links = 0;
  std::vector<uint32_t> colors, materials, normals;
};
float LinkLength(const TreadShape& shape);  // world units, so that a whole number goes round
int StripLinks(const TreadShape& shape, int width, int height);
Strip DrawStrip(const TreadShape& shape, const KitRole& link, const KitRole& pad, const KitRole& lit, int width, int height, int links);

}  // namespace maptool
