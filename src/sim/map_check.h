// A map looked over for its maker (the map tool's Check view): where each kind of unit can go, and plain faults of its
// starts, resources and AI markers.
//
//   MapCheck c = CheckMap(map, blocking, MarkersOf(saveLua));   // or the NewMap being made
//   c.ways[z * c.width + x] & kWayNaval ...
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "sim/new_map.h"

namespace moho {

class TerrainMap;

enum MapWay : uint8_t { kWayLand = 1, kWayAmphibious = 2, kWayHover = 4, kWayNaval = 8 };

struct MapCheck {
  int width = 0, height = 0;
  // One byte a cell: the MapWay of those who can be there (tanks; what walks the sea bed, the commander too; hover units
  // and engineers; ships of a frigate's size and more).
  std::vector<uint8_t> ways;
  struct Finding {
    bool fault;  // something does not work; otherwise: worth knowing, may be meant so
    std::string text;
    float x, z;  // where to look
  };
  std::vector<Finding> findings;  // faults first
  std::vector<int> badLinks;      // places in NewMap::links: no way between the two nodes
};
// map: as its file has it, or as it is being made. blocking: the 256 terrain types nothing may stand on (FAF: 9 and 230).
MapCheck CheckMap(const TerrainMap& map, const bool* blocking, const NewMap& markers);

// The starts, resources and AI markers of any map's _save.lua, read as text (MapPlaces); links are not read. An army's
// start without its number's neighbours (ARMY_1, ARMY_3) stands at its place in that order.
NewMap MarkersOf(const std::string& saveLua);

}  // namespace moho
