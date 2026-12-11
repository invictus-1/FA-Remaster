// [wings] A wing, fin, canard or blade: a kit piece of kind "wing". A planform lofted from its root to its tip with a profile, strips along
// its edges, an army-colour field with lines that follow it, panel lines, flaps, a tip (unit_wings.cpp puts it on a unit, map_wings.cpp is
// the command part_wing).
#pragma once
#include <string>
#include <vector>

#include "../json.h"
#include "../view.h"

namespace maptool {

struct RawPart;

// Its outline by hand, in place of its plan's: where its leading edge lies and how long its chord is at a share of its span.
struct WingStation {
  float at = 0;     // 0 its root to 1 its tip
  float lead = 0;   // how far back its leading edge lies there, in root chords (less than 0: ahead)
  float chord = 1;  // in root chords
  bool operator==(const WingStation&) const = default;
};
struct WingShape {
  std::string plan;  // straight, trapezoid, swept, delta, forward, crescent, blade ("": none of its own, the piece's)
  std::string edge;  // its profile: round (""), sharp (a diamond), chisel (flat with a bevel up from its under side's front)
  std::string tip;   // plain (""), light (a lamp in a housing), pod, fence (a small fin), claw
  std::string root;  // plain (""), fillet (wider and thicker where it meets the body)
  std::string tone, trim, leadTone, trailTone, fieldTone;  // its own, its lines' ("": a lighter one), its edge strips' ("": trim), its field's ("": army)
  float span = 0, chord = 0;  // root to tip and its root's chord, world units (0: by the unit's size; chord 0: by its span)
  float taper = 1, sweep = 0, curve = 0;  // its tip's chord against its root's; its leading edge's sweep, degrees; how it bows (crescent 1, blade 2)
  float thick = 0.09f, thickTip = 0, crown = 0.35f;  // thickness a share of its chord (tip 0: as its root); how far back its thickest place lies
  float dihedral = 0, twist = 0, pitch = 0;  // degrees: up from level (90: a fin), its tip's nose up, all of it nose up
  float fold = 0, foldAngle = 0;  // from this share of its span on it bends down by so many degrees (0: no fold)
  float lead = 0, trail = 0;      // strips along its leading and trailing edge, shares of its chord
  float field = 0, lines = 0;     // an army-colour field so far inside its outline (a share of its chord; 0: none), lines inside it that follow it
  float along = 0, across = 0, rivets = 0;  // panel lines from root to tip and from front to back; rivets round it (1)
  float flap = 0, aileron = 0, surface = 0.24f;  // a flap inboard and an aileron outboard, each so much of its span, their chord a share of its
  float belly = 0;  // 1: its field and lines on its under side too
  float sink = 0.04f;  // how far its root reaches into the body, a share of its span
  float steps = 0;     // a bowed edge made of so many straight pieces (0: smooth)
  float teeth = 0, tooth = 0.25f;  // its trailing edge cut into so many saw teeth, each so deep (a share of its chord there)
  float fieldCut = 0;  // its field's corners clipped so far, a share of its chord
  float aspect = 0;    // its span against its root's chord, where its chord is not given (0: 2.2, a delta's 1.1)
  float split = 0;     // its upper side in two bands: ahead of this share of its chord its own tone, behind it its field's (0: one tone)
  float circuit = 0;   // so many circuit traces: lines from root to tip that follow its outline, each with a jog, a branch and end pads
  float slits = 0;     // a comb of so many short slits ahead of its trailing edge
  float lamps = 0;     // a row of so many small lamps behind its leading edge
  float blades = 0;    // so many more blades behind it, fanned: each shorter, lower and swung further back
  std::vector<WingStation> stations;
  bool operator==(const WingShape&) const = default;
};
bool ReadWing(const render::JsonValue& v, WingShape* shape, std::string* why);  // what is not given stays; a plan sets its taper, sweep and curve, and takes its stations away
std::string WingJson(const WingShape& shape);
float WingLead(const WingShape& s, float span, float chord, float u);  // how far back its leading edge lies at a share of its span, world units

struct WingTones {  // places of the palette
  int own = 0, trim = 0, lead = 0, trail = 0, field = 0, dark = 0, glow = 0;
};
struct WingFrame {
  render::Vec3 root, out, up, back;  // its root's leading edge; unit vectors: to its tip, its upper side's way, from its leading to its trailing edge
  float span = 1, chord = 0.4f, detail = 1;  // world units
  int bone = 0;
};
// `level`: 0 all of it, 1 without its small things, 2 and 3 its skin and its field alone.
void AddWing(const WingShape& shape, const WingTones& tones, const WingFrame& frame, int level, RawPart* raw);

struct WingPreset {
  std::string name, title;
  WingShape shape;
};
std::vector<WingPreset> OwnWings(const std::string& kit);  // the wings every kit has

}  // namespace maptool
