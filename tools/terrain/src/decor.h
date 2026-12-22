// Step 6, close-up: scenery set down by the land's own maps. Pictures only: it goes into <map>_decor.bin (the renderer's list "MDECOR1"), never into
// the map file, so the simulation knows nothing of it. Everything depends on the place and the seed only: same input = same bytes.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "land.h"

namespace terrain {

// The window of the land that is the map: its corner in the world, its size, the game's own heights (one a unit, (cells + 1) squared, already
// rounded to 1/128 as the game holds them) and the places that stay free (starts, mass points; in map coordinates).
struct DecorMap {
  double x0 = 0, z0 = 0;
  int cells = 0;
  int faults = 0;  // what the map's own check found
  std::vector<float> heights;
  std::vector<std::pair<float, float>> points;
  // As the game reads it: straight lines between the points.
  float Height(double x, double z) const;
};

struct DecorEntry {
  int model = 0;     // of models::kAll
  uint8_t what = 0;  // Decor::kKinds
  bool wet = false;  // a stone: may lie in water
  float pos[3] = {}, axis[3][3] = {}, scale[3] = {1, 1, 1};
};

struct Decor {
  enum { kClump, kTree, kSmallTree, kBush, kHeath, kFern, kLog, kFace, kBlock, kBoulder, kScree, kStream, kShore, kCount };
  static const char* const kKinds[kCount];
  std::vector<DecorEntry> entries;
  int Of(int kind) const;
};

// `s`: the settings' "scenery" (every function here).
// The ground under the woods: forest floor where trees will stand and little of it elsewhere. Call it after MakeMaps, before anything is drawn or written.
// `woods`: gets how thick they stand, 0..1 (the renderer's forest beyond the map).
void WoodFloor(const Json& s, uint32_t seed, const Land& land, Maps* maps, Field* woods = nullptr);
void PlaceDecor(const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, Decor* out);
// What is wrong with it, a line a fault (at most 20 lines a kind of fault); returns how many entries are at fault. Works from the entries alone.
int CheckDecor(const Json& s, const Decor& d, const Land& land, const DecorMap& map, std::vector<std::string>* findings);
// The renderer's file. `models`, `trees`: the folders the blueprints are in, as the game names them ("/maps/SETONS_R/env/props/"; our own trees).
bool WriteDecor(const std::string& path, const std::string& models, const std::string& trees, const Decor& d, std::string* why);

// All of it, called after the map is written: place, check, write mapFolder/mapName/mapName_decor.bin and _decor.txt (the counts). Throws on a fault.
void DecorateMap(const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, const std::string& mapFolder, const std::string& mapName);

// The same outside the map, up to `reach` from its edge: `map` is the window with that land round it, `s` the settings' "scenery.around" (the words of
// "scenery"). Writes `path`, the places counted from the map's corner.
void DecorateAround(const Json& scenery, const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, int reach, const std::string& path);

}  // namespace terrain
