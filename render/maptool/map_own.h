// [ownmap] Maps of our own in the map tool: what stands on them (units, start places, resources, AI markers with their links), and the
// map's file as it is written. The files themselves are the engine's (src/sim/new_map.h).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/vfs.h"
#include "sim/map_check.h"
#include "sim/new_map.h"

namespace maptool {

// What stands on a map. One is never changed, only replaced: undo and the window keep the old one for as long as they like. Every unit and
// point has a number that stays its own until the map is opened again (one row of numbers for both; 0: none).
struct Stage {
  struct Unit {
    uint32_t number;
    moho::NewMap::Unit is;
  };
  struct Point {
    uint32_t number;
    std::string kind;  // start, mass, hydrocarbon, or a type of moho::AiMarkerTypes ("Land Path Node")
    float x, z;
  };
  bool locked = false;  // of a map that is not ours: its start places, resources and markers, to look at
  std::string title, description;
  std::vector<Unit> units;
  std::vector<Point> points;  // (the first start is player 1's)
  std::vector<std::pair<uint32_t, uint32_t>> links;  // two path nodes of one kind, by their numbers
  std::vector<moho::NewMap::Area> areas;
  std::vector<moho::NewMap::Place> places;
  uint32_t next = 1;

  int Players() const;
  const Unit* FindUnit(uint32_t number) const;
  const Point* FindPoint(uint32_t number) const;
  size_t Bytes() const { return units.size() * 80 + points.size() * 64 + links.size() * 8 + (areas.size() + places.size()) * 48; }

  static Stage From(const moho::NewMap& map);
  moho::NewMap Map(const std::string& name) const;  // (its links in the order of ours)
};

// "start", "mass", "hydrocarbon" or a marker's type, however it is written ("land path node"); "": no such kind.
std::string PointKind(const std::string& written);
bool IsPath(const std::string& kind);

// How a unit comes to stand, by its blueprint.
struct UnitSeat {
  bool seabed = false;       // under water it stands on the ground there
  bool structure = false;
  float sizeX = 1, sizeZ = 1;  // cells it takes (a structure stands on the game's grid)
  bool extractor = false, hydrocarbon = false;  // (right on a resource)
  float under = 0;           // a submarine: so far under the water
};
UnitSeat ReadSeat(const moho::Vfs& vfs, const std::string& blueprint);

// Where the twins of a place are. mirror: turn (half a turn about the middle), left_right, top_bottom, four (all three). `heading`: radians.
struct Spot {
  float x, z, heading;
};
bool Twins(const std::string& mirror, float width, float height, Spot of, std::vector<Spot>* twins);

// A new map: level ground with eight more layers to paint with. ground: one of GroundKinds. `materials`: ours for its layers 0 to 8 ("": none).
std::vector<std::string> GroundKinds();
bool NewGround(const std::string& ground, int cells, float height, float water, moho::ScmapFile* file, std::vector<std::string>* materials);
// Its start places in a ring, each with four mass points and a hydrocarbon; players: 1 to 16.
Stage NewStage(int players, float width, float height);

// The map's water at a height (below 0: none), in its file.
void SetWater(moho::ScmapFile* file, float water);

// (map_fill.cpp) What can be put on a map by itself, from where units can go. The mirror the start places and the ground both have ("none": none).
std::string FairMirror(const Stage& stage, const moho::MapCheck& check);
// Up to `count` mass points more, away from the bases, spread evenly on level ground an engineer reaches, with their twins; how many.
int FillMass(Stage* stage, const moho::MapCheck& check, const std::vector<uint16_t>& heights, float heightScale, int count, const std::string& mirror);
// Expansion, naval, defence and rally points and the path nets, each kind only where the map has none yet; the kinds put.
std::vector<std::string> FillMarkers(Stage* stage, const moho::MapCheck& check);

// The pictures a map's file holds of its heights, made from them: normals, water, the lobby's small picture.
void PictureHeights(moho::ScmapFile* file);

}  // namespace maptool
