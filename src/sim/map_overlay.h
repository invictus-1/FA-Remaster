// Our own changes of a map's ground, beside the map (the map tools; engine-ref/map_overlay.md in the lab). The map's file
// is never written: an overlay holds the differences to its heights, and nothing of the file itself.
//
// The heights are the PICTURE'S: what is drawn is the simulation's height plus the overlay's difference, so the game, its
// records and its saves are the same with an overlay as without. (inGame is kept for maps of our own; the simulation does
// not read it yet.)
//
//   MapOverlay o;
//   o.Begin(map.width(), map.height(), map.heightData());   // the heights as the map's file has them
//   o.ReadHeights(folder + "/heights.bin", &why);           // or leave it empty
//   o.Change(x, z, +12);                                    // raw height samples: world height / map.heightScale()
//   o.WriteHeights(folder + "/heights.bin", &why);
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/pack.h"

namespace moho {

class TerrainMap;

class MapOverlay {
 public:
  // An empty overlay of a map with these heights, (width + 1) * (height + 1) samples as its file has them.
  void Begin(int width, int height, const uint16_t* heights);
  int width() const { return width_; }
  int height() const { return height_; }
  // The difference at a vertex, in raw height samples (0 outside the map).
  int Difference(int x, int z) const { return Inside(x, z) ? difference_[Index(x, z)] : 0; }
  // Sets it, held to what keeps the vertex's own height in 0..65535; false: outside the map, or protected. Where the
  // game has changed the ground too (a building flattens it), the drawer holds the sum to that range.
  bool Change(int x, int z, int difference);
  bool empty() const;

  // One byte a vertex, not 0: Change leaves it as it is (the map's size, or empty: none). ReadHeights does not ask it.
  std::vector<uint8_t> protectedVertices;

  bool inGame = false;

  // The file's whole content is checked before anything changes. False with a piece of a sentence: cannot be read, not
  // an overlay, or made for another version of the map.
  bool ReadHeights(const std::string& path, std::string* why);
  bool ReadHeightsFrom(std::string_view file, std::string* why);  // (its content, as a Vfs gives it)
  // Written beside the old file, then in its place.
  bool WriteHeights(const std::string& path, std::string* why) const;

 private:
  bool Inside(int x, int z) const { return x >= 0 && z >= 0 && x <= width_ && z <= height_; }
  size_t Index(int x, int z) const { return static_cast<size_t>(z) * (width_ + 1) + x; }
  int width_ = -1, height_ = -1;
  pack::Digest map_{};  // of the map's size and heights
  std::vector<uint16_t> base_;
  std::vector<int16_t> difference_;
};

// The vertices a brush must leave alone: those of every cell a land, amphibious or hover unit of the smallest footprint
// could stand on, everything under water or on the shore, and `margin` vertices around all of that. Cells that hang
// together in a piece of fewer than `smallest` cells are left out: the cut-off top of a mountain (1: none is left out).
// 73 to 99 % of the Forged Alliance campaign's maps lie in one walkable piece (measured 2026-12-07, the sea bed counted).
// For MapOverlay::protectedVertices; markers, props and bases are added by the caller. map: as its file has it.
// blocking: the 256 terrain types nothing may stand on (FAF: 9 and 230), or null: none, so more is protected.
std::vector<uint8_t> WalkedVertices(const TerrainMap& map, const bool* blocking, int margin, int smallest = 1);

// What stands on a map: the markers and units of its _save.lua, read as text (the file is never run, so a stranger's map
// is safe to open), and props by the caller from TerrainMap::props. A commented-out entry counts too.
struct MapPlace {
  bool unit;         // a unit of an army's groups; otherwise a marker
  std::string type;  // "Mass", "Blank Marker", "uab1101"
  float x, z;
  std::string name;  // a marker's: "Mass 12", "ARMY_1"
};
std::vector<MapPlace> MapPlaces(const std::string& saveLua);
// Marks the vertices within `radius` (a square) of a point in a mask as WalkedVertices gives it.
void ProtectAround(const TerrainMap& map, float x, float z, float radius, std::vector<uint8_t>* vertices);

}  // namespace moho
