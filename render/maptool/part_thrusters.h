// [thrusters] An aircraft's engine (part_thruster): a row of sections along its line, from its intake at the front to its nozzle, as a
// barrel is (unit_parts.h) but with a cross-section of its own choosing (round, a box with cut corners, an octagon), an open intake
// and an open nozzle with something inside. Lengths and sizes of a section are in base widths (1: as wide as the engine's body).
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "../json.h"
#include "../view.h"

namespace maptool {

struct RawPart;

struct ThrusterSection {
  // intake (an open mouth at the front), casing (the body; count: raised ribs round it), collar (count bands), light (a lit ring
  // between two collars), fins (count, standing out depth), vents (count round it, louvres over a dark or lit bed), cowl (armour over
  // its top half, back to depth), nozzle (the open end), petals (a round nozzle that narrows, of count plates), claws (a nozzle with
  // count blades round it that reach depth past its end), ducts (count flat ducts one over the other, each open at its end)
  std::string shape = "casing";
  std::string form, formEnd;      // round, box, octagon ("": as the section before ends, the first round; formEnd "": as form)
  std::string tone, trim, inside;  // its own, its ribs' / fins' / every second petal's, its opening's walls ("": the piece's, a lighter one, dark)
  std::string face;                // what its opening shows: dark, glow; an intake's fan, grille, cone; a nozzle's vanes, holder (a flame holder and tail cone)
  float length = 1, wide = 1, high = 0;  // high 0: as wide
  float wideEnd = 0, highEnd = 0;        // at its end (0: as it begins; a petal nozzle's: by open)
  float corner = 0.3f;                   // a box's cut corners, a share of its smaller half
  float count = 0, depth = 0, raise = 0;  // (0: the shape's own)
  float open = 0.5f;                     // petals: 0 closed to 1 wide; claws: how far their tips curl in
  float rake = 0;                        // an intake's top reaches so far ahead of its foot; ducts: each reaches so far past the one below
  float lit = 0;                         // 1: its vents' bed, its intake's well glow
  bool operator==(const ThrusterSection&) const = default;
};
// [flames] The flame at an engine's nozzle, as the tool shows it and keeps it with the engine (the effects step reads it later).
struct ThrusterFlame {
  std::string preset;           // own (the colours of the unit's own exhaust beam), uef_jet, uef_lift, cybran_jet, cybran_lift, aeon_jet, seraphim_jet ("": own where the unit has a beam, else its kit's)
  std::string core, edge, tip;  // #rrggbb: its hot middle, its body, its far end ("": the preset's)
  float length = 0, width = 0;  // in the nozzle's widths (0: the preset's)
  float shock = -1, flicker = -1, haze = -1, light = -1, idle = -1, bright = -1;  // (below 0: the preset's) shock diamonds at full power 0..1; idle: its length at rest, a share of all
  bool operator==(const ThrusterFlame&) const = default;
};
struct FlameLook {  // a flame with every value said: colours as on the screen
  float core[3] = {1, 1, 1}, edge[3] = {0.4f, 0.6f, 1}, tip[3] = {1, 0.5f, 0.2f};
  float length = 6, width = 1, shock = 0, flicker = 1, haze = 1, light = 1, idle = 0.35f, bright = 1;
};
bool ReadFlame(const render::JsonValue& v, ThrusterFlame* f, std::string* why);  // its values, or a preset's name alone
std::string FlameJson(const ThrusterFlame& f);
const std::vector<std::string>& FlamePresets();
bool FlameColour(const std::string& text, float color[3]);  // #rrggbb
bool FlamePreset(const std::string& name, FlameLook* out);  // (own: its colours are the caller's to set)

struct ThrusterShape {
  std::vector<ThrusterSection> sections;
  std::string anchor;  // what lies at its place: nozzle (""), middle, intake
  ThrusterFlame flame;
  float heat = 0.3f;   // 0..1: the nozzle's metal darkened and blued
  bool operator==(const ThrusterShape&) const = default;
};
bool ReadThrusterSection(const render::JsonValue& v, ThrusterSection* s, std::string* why);  // what is not given stays
bool ReadThruster(const render::JsonValue& v, ThrusterShape* shape, std::string* why);       // the same; sections: all of them anew
std::string ThrusterSectionJson(const ThrusterSection& s);
std::string ThrusterJson(const ThrusterShape& shape);
float ThrusterLength(const ThrusterShape& shape);  // base widths
float ThrusterWidest(const ThrusterShape& shape);
float NozzleWide(const ThrusterShape& shape);  // [flames] its last opening's width, in the body's widths
bool NozzleEnd(const ThrusterSection& s);  // it ends in an opening that a flame leaves

struct ThrusterTones {  // a section's, places of the palette
  int own = 0, trim = 0, dark = 0, glow = 0, inside = 0;
};
struct ThrusterLine {
  render::Vec3 from, along, across, up;  // from: its front end; across x up = along
  float base = 1, length = 0, detail = 1;  // world units; length 0: its sections' own
  int bone = 0;
  bool flip = false;  // the other side's twin: its across the other way
};
// `level`: 0 all of it, 1 without the small things, 2 and 3 plain shapes. `ends`: where each section ends along it, world units.
void AddThruster(const ThrusterShape& shape, const std::vector<ThrusterTones>& tones, const ThrusterLine& line, int level, RawPart* raw, std::vector<float>* ends);

// The engines every kit has without naming them: name, title, shape. `kit`: its folder's name.
struct ThrusterPreset {
  std::string name, title;
  ThrusterShape shape;
};
std::vector<ThrusterPreset> OwnThrusters(const std::string& kit);

}  // namespace maptool
