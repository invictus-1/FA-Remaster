// The map tool's units: what there is to show, by what their blueprint files say.
#pragma once
#include <string>
#include <vector>

#include "core/vfs.h"

namespace maptool {

struct UnitKind {
  std::string id;       // uel0201
  std::string name;     // "MA12 Striker"; "": none is given
  std::string what;     // "Medium Tank"
  std::string faction;  // uef, cybran, aeon, seraphim, or a mod's own name for its faction, lower case
  std::string kind;     // structure, land, air, naval, commander, experimental, other
  int tech = 0;         // 1 to 3; 0: none is given (an experimental, a commander)
  bool ours = false;    // there is a remastered model of it
  bool mod = false;     // it comes with a mod
};

// Every unit of the game and of the mods that are mounted, by id. It reads each one's blueprint file.
std::vector<UnitKind> UnitKinds(const moho::Vfs& vfs);

}  // namespace maptool
