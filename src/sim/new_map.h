// A map of our own as the game's map folder: <name>.scmap, _scenario.lua, _save.lua and _script.lua (the map tool).
//
//   ScmapFile m = EmptyMap(256, 20, 17.5f);      // or one read, changed and kept
//   NewMap n;
//   n.name = "green_valley"; n.title = "Green Valley"; n.starts = {{50, 50}, {206, 206}}; n.mass = ...
//   if (!WriteMap("<our maps folder>", n, m, &why)) ...
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sim/scmap_file.h"

namespace moho {

struct NewMap {
  struct Point {
    float x, z;
  };
  std::string name;  // of the folder and its files: 1 to 40 of a-z, A-Z, 0-9, _ (no Windows device name)
  std::string title, description;
  std::vector<Point> starts;  // 1 to 16: ARMY_1, ARMY_2, ...
  std::vector<Point> mass, hydrocarbon;

  // What the AIs read beside those (M28 and our own find their ways without them; the game's and others' use them).
  struct AiMarker {
    std::string type;  // one of AiMarkerTypes
    Point at;
  };
  std::vector<AiMarker> aiMarkers;
  std::vector<std::pair<int, int>> links;  // two path nodes of one type each, by their places in aiMarkers

  // What stands on the map from the start. A player's units come beside his commander. The lobby's Civilians setting
  // decides about the two civilian armies (hostile ones only with "enemy"); wrecks always lie there. Units of a mod that is
  // not switched on are left out by the map's script.
  static constexpr int kNeutral = 0, kHostile = -1;
  struct Unit {
    std::string blueprint;  // "ueb5101"
    Point at;
    float turn = 0;       // radians
    int army = kNeutral;  // 1 .. starts: a player's; or one of the two above
    bool wreck = false;   // (whose it was is not kept)
  };
  std::vector<Unit> units;  // up to 5000

  // For a script of the map's own: named rectangles and points (letters, digits and _, each name once).
  struct Area {
    std::string name;
    float x0, z0, x1, z1;
  };
  struct Place {
    std::string name;
    Point at;
  };
  std::vector<Area> areas;
  std::vector<Place> places;
};

struct AiMarkerType {
  const char* type;   // as the map files name it: "Expansion Area", "Land Path Node", ...
  const char* name;   // its markers are <name>1, <name>2, ...
  const char* color;  // aarrggbb, the map editor's
  const char* prop;
  const char* graph;  // path nodes: of which net; otherwise null
  bool hint;
};
const std::vector<AiMarkerType>& AiMarkerTypes();

// Level ground of `height` world units, a game that shows and plays it: a square of 256, 512, 1024 or 2048 cells (others:
// the next smaller), grass on it; water at `water` (below 0: none). Its pictures (preview, normals, masks, water) are
// plain ones of the right size, for the caller to replace.
ScmapFile EmptyMap(int cells, float height, float water = -1);

// Plain sizes of a map's own pictures, as .dds files: 32 bits a pixel (b, g, r, a), or one DXT5 colour.
std::string PlainDds(int width, int height, uint32_t argb);
std::string PlainDxt5(int width, int height, uint16_t color565, uint8_t alpha);

// Writes mapsFolder/<name>/. An existing folder is written only when its _scenario.lua is one of ours (its first line).
// Everything is checked before the first file is written; a _script.lua that somebody changed stays. False with a piece of a
// sentence.
bool WriteMap(const std::string& mapsFolder, const NewMap& map, const ScmapFile& file, std::string* why);
// Opens a map WriteMap wrote, to change it and write it again. Its Lua files are read as text, never run. False for
// another's map, or where somebody added to its _save.lua what WriteMap would lose.
bool ReadMap(const std::string& mapsFolder, const std::string& name, NewMap* map, ScmapFile* file, std::string* why);

}  // namespace moho
