// The generator's map output: a GameMap becomes a map folder the game and the viewer open, <folder>/<name>/ with
// <name>.scmap, _scenario.lua, _save.lua, _script.lua and env/layers/ (small stand-in pictures of the ground layers).
// Written by the engine's own files (fa-remaster/src/sim: scmap_file, new_map), compiled unchanged; the check is the engine's too.
//
//   terrain::GameMap m;  m.name = "SETONS_X";  m.cells = 1024;  m.heights = ...;  m.starts = {{100, 900}, {924, 124}};
//   if (!terrain::WriteGameMap("terrain/out/maps", m, &why)) ...
//   terrain::MapReport r;  terrain::CheckGameMap("terrain/out/maps", m.name, &r, &why);
//
// All pictures: row 0 = north (z = 0), column 0 = west (x = 0); a picture of n x n lies over the whole map, texel i covers
// cells * i / n .. cells * (i + 1) / n. All are written as uncompressed 32-bit .dds (no encoder needed, no loss).
// Which scanned material each layer is stands in the map's ground.json (src/game.cpp), which the renderer reads.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace terrain {

struct Ground {  // one ground layer: its name (env/layers/<name>_albedo.dds; ground.json says its material), world units a repeat, mean colour
  std::string name;
  float scale;
  uint32_t rgb;  // of the stand-in picture, seen only where the viewer has no overlay
  std::string material = {}, kind = {};  // the renderer's scanned material, and what it takes the ground for (tracks, dust); into the map's own ground.json
};
// The nine that ground.json (beside this file) describes, in its order: [0] lies everywhere, [1] to [8] are the strata, each laid over those before it.
std::vector<Ground> DefaultGround();

struct GameMap {
  struct Point {
    float x, z;
  };
  std::string name;  // letters, digits and _, 40 at most
  std::string title, description;
  int cells = 0;               // 256, 512, 1024 or 2048 a side
  std::vector<float> heights;  // (cells + 1)^2 in world units, 0 to 511.99; stored as round(h * 128)
  float water = -1;            // the water's level; below 0: none

  // The shares of ground[1..8], maskSize^2 each, 0 to 255 (an empty one: none of that layer). Not shares of a sum: layer k covers
  // masks[k-1] / 255 of whatever ground[0..k-1] made. Stored in 128 steps, which is what the ground's shader reads of them.
  std::vector<Ground> ground = DefaultGround();
  int maskSize = 0;  // up to 4096 tried; 0: ground[0] everywhere
  std::vector<uint8_t> masks[8];

  // The ground's WHOLE slope for the light, not a detail on top of the heights: the renderer lights the ground by this picture alone.
  // x and z of the unit normal in the world: for a ground h(x, z), n = (-dh/dx, 1, -dh/dz) / length, so nx > 0 where it falls to the east
  // and nz > 0 where it falls to the south. Both empty: made from the heights, one texel a cell.
  int normalSize = 0;  // up to 4096 tried
  std::vector<float> nx, nz;

  // The water map, 1024 x 1024, all three or none (then made from the depth). red: how lively the water is (255 open sea, low where sheltered),
  // green: depth (0 at the shore, 255 deep), alpha: 255 where no crests may show (land, narrow waters).
  static constexpr int kWaterSize = 1024;
  std::vector<uint8_t> waterRed, waterGreen, waterAlpha;

  std::vector<Point> starts;  // 1 to 16: ARMY_1, ARMY_2, ...
  std::vector<Point> mass, hydrocarbon;
};

// Everything is checked before the first file is written. An existing folder is written over only when WriteGameMap (or Takumi) made it.
// False with a piece of a sentence.
bool WriteGameMap(const std::string& mapsFolder, const GameMap& map, std::string* why);

// What the engine says of a written map (its CheckMap on the files as they lie there, FAF's blocking terrain types 9 and 230).
struct MapReport {
  int cells = 0;
  float lowest = 0, highest = 0;
  std::vector<uint16_t> heights;  // (cells + 1)^2, as the file holds them: 128 a unit
  double land = 0, amphibious = 0, hover = 0, naval = 0;  // % of all cells such units can be on
  double dry = 0;           // % of all cells wholly above the water
  double dryCrossable = 0;  // % of those a tank can be on
  double largestPiece = 0;  // % of those in the largest connected piece
  int faults = 0;
  std::vector<std::string> findings;  // faults first: "FAULT (x, z) text" or "note (x, z) text"
};
bool CheckGameMap(const std::string& mapsFolder, const std::string& name, MapReport* report, std::string* why);

}  // namespace terrain
