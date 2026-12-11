// [generate] Armour lines made by rules, one plate at a time (lines_generate): flat work only, in the plate's own plane, world units. The rules
// are of our own making: what was measured of each faction's lines (angles, gaps, joints) and a grammar of motifs, no texture traced.
#pragma once
#include <array>
#include <string>
#include <vector>

#include "unit_faces.h"
#include "unit_paint.h"

namespace maptool {

struct PlateToLine {
  std::vector<FlatPoint> outline;                     // anticlockwise
  std::vector<std::array<FlatPoint, 2>> there;        // lines already on it, not to be crossed: what is made ends on them
  bool halved = false;                                // only its part where x * middle[0] + y * middle[1] <= middle[2]; the other part wears the same mirrored
  float middle[3] = {0, 0, 0};
  FlatPoint lead = {0, 0};  // the unit's own lengthways there (or sideways): lines rather go along it than along an edge that leans a little
  float unit = 1;       // the unit's longest side
  std::vector<std::vector<FlatPoint>> holes;  // closed parts within it that are not of it
  float whole = 0;      // it is a part of a plate that lines divide: that one's width (small parts stay empty)
  bool picked = false;  // by itself (a small plate gets lines that fit it), not with the whole unit
  uint32_t seed = 1;
};

struct MadeLine {
  std::vector<FlatPoint> at;  // (a closed one: its first place again at its end)
  float wide = 1;             // times the rule's gap
};

// Empty: the plate is too small or too narrow for any.
std::vector<MadeLine> MakeLines(const PlateToLine& plate, const LineRule& rule);

bool InOutline(const std::vector<FlatPoint>& outline, FlatPoint p);

// A line without the corners that lie within `slack` of straight on.
std::vector<FlatPoint> Straight(const std::vector<FlatPoint>& line, float slack);
// A closed outline without its corners that stand out less than `slack`.
std::vector<FlatPoint> Smoother(const std::vector<FlatPoint>& outline, float slack);

// The closed parts an outline is divided into by lines on it, anticlockwise (none closed: the outline). `reach`: a line's end so near another one meets it.
std::vector<std::vector<FlatPoint>> ClosedParts(const std::vector<FlatPoint>& outline, const std::vector<std::array<FlatPoint, 2>>& lines, float reach);

}  // namespace maptool
