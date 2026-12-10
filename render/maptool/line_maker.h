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
  float unit = 1;       // the unit's longest side
  bool picked = false;  // by itself (a small plate gets lines that fit it), not with the whole unit
  uint32_t seed = 1;
};

struct MadeLine {
  std::vector<FlatPoint> at;  // (a closed one: its first place again at its end)
  float wide = 1;             // times the rule's gap
};

// Empty: the plate is too small or too narrow for any.
std::vector<MadeLine> MakeLines(const PlateToLine& plate, const LineRule& rule);

}  // namespace maptool
