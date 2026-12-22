// The land while it is being made, and the steps that change it. Heights are world units; a slope is rise over run.
#pragma once
#include <string>
#include <vector>

#include "common.h"
#include "json.h"

namespace terrain {

// Beds of rock on top of each other, tilted, gently folded and broken by a few faults.
struct Beds {
  struct Bed { float thick, hard; };  // hard: 0 clay .. 1 the hardest
  std::vector<Bed> beds;              // from below upwards, repeated
  float total = 0;
  double dipX = 0, dipZ = 0, fold = 0, foldWidth = 300;
  struct Fault { double x, z, nx, nz, move; };
  std::vector<Fault> faults;
  float fine = 0;        // thin beds inside each: how much their hardness differs, and how thick they are
  double fineThick = 1.6;
  float soft = 0.5f;  // units over which one bed goes over into the next
  uint32_t seed = 0;
  bool on = false;

  Turn turn;
  double middle = 60;  // (a fair map) the beds bend over the map's middle within this width

  void Read(const Json* j, uint32_t seed, const Turn& turn);
  // How high in the stack this place is (0 .. total): its height less an offset that depends on x and z only.
  double Offset(double x, double z) const;
  double Stack(double x, double z, double y) const { return In(y - Offset(x, z)); }
  double In(double s) const { s = std::fmod(s, double(total)); return s < 0 ? s + total : s; }
  float Hard(double x, double z, double y) const { return on ? HardAt(Stack(x, z, y)) : 0.5f; }
  float HardAt(double inStack) const;
  // Which bed (0 ..), and how far through it (0..1).
  int Bed(double x, double z, double y, float* through = nullptr) const;
};

struct Land {
  Area a;
  float water = 17.5f;
  Field rock, soil;        // solid ground, loose ground on it
  Field aim;               // the hand shape: how high the land wants to be over the rivers' lowest level
  Field least, most;       // ground a player needs: how low and how high the land may be (level ground and ways, and slopes away from them)
  Field steeper;           // how much steeper than elsewhere rock may stand here (empty: nowhere)
  Field holding;           // 1 on that ground, 0 a little outside: no step carves or breaks it
  Grid<uint8_t> sea;       // 1: open sea from the start
  Field flow;              // land that drains through here, square units
  std::vector<int> way;    // where the water of each point runs to (-1: out)
  Field wear, drop;        // what running water carried off and laid down, units
  Field bed;               // how deep a river's bed was dug (empty: none)
  Field stream;            // how much moving water passed, for the maps
  Beds beds;
  Turn turn;
  float Height(size_t i) const { return rock.v[i] + soil.v[i]; }
  Field Ground() const;
  float Keep(size_t i, float h) const {  // a height brought to what the players' ground asks
    const float lo = least.v[i], hi = most.v[i];
    return lo > hi ? 0.5f * (lo + hi) : h < lo ? lo : h > hi ? hi : h;
  }
  // Kept ground that is not as asked any more, and squares of it too steep to cross (0.75 inside one).
  void Promises(size_t* off, size_t* steep, std::string* where = nullptr) const;
  void KeepAll();  // the ground itself (loose ground first)
};

// Step 1: from the settings' "shape", at any fineness.
void MakeShape(const Json& settings, const Area& a, uint32_t seed, const Turn& turn, Land* land);
// Step 2a: rivers cut the lifted land, coarse to fine; leaves the land at `area`.
// With `around` (a larger area of coarser points) all the land is cut first, and `area` goes on from it, finer.
void CutRivers(const Json& settings, const Area& area, const Area* around, uint32_t seed, Land* land, Land* aroundLand);
// Step 4, the part that is drawn: ledges and cracks in bare rock (the beds' hardness works in every other step too).
void Crags(const Json& settings, uint32_t seed, Land* land);
// Step 2b: rain, moving water, carving and dropping.
void RunWater(const Json& settings, uint32_t seed, Land* land);
// Step 3: what stands too steep comes down.
void Slide(const Json& settings, Land* land);
// Coast: beaches where the shore is low, a sea floor that falls away.
void ShapeCoast(const Json& settings, uint32_t seed, Land* land);

// The rivers as lines from the spring down: where, the water's level, half its width, how much of it is white.
struct RiverPoint { double x, z; float y, half, white; };
struct River { std::vector<RiverPoint> points; };
// From the drainage of `all`; inside the finer `window` they keep to its own valley floors.
std::vector<River> FindRivers(const Json& settings, uint32_t seed, const Land& all, const Land* window);
// Their beds, in the finished ground: the water never stands over its banks.
void DigRivers(const Json& settings, const std::vector<River>& rivers, Land* land);
// Pictures only: the water as ribbons (the renderer's "StreamWater") in the map's scenery file.
void WriteRivers(double x0, double z0, const Json& settings, const std::vector<River>& rivers, float water, const std::string& mapFolder, const std::string& name);
int PrintWords();  // the settings worth showing, as JSON (words.cpp)
struct DecorProp { std::string blueprint; float x, y, z; };
void AddDecor(const std::string& path, const std::vector<DecorProp>& props);

// Step 5: maps from what happened.
struct Maps {
  Field slope, hollow, sun;          // rise over run; height against the ground around it (+ ridge, - hollow); open sky 0..1
  Field share[9];                    // of the ground layers, together 1
  static const char* const kNames[9];
};
void MakeMaps(const Json& settings, uint32_t seed, const Land& land, Maps* maps);

// The game's map folder in out/maps.
struct DecorMap;  // (decor.h) the finished map as the scenery needs it
// Which window of the land the game's map is, and whether its numbers can be: looked at before the first step.
struct GameWindow { double x0 = 0, z0 = 0; int cells = 0; };
GameWindow CheckGame(const Json& settings, const Area& area);
// No scenery stays beside a map it was not made for: not an earlier run's, and not half of this one's.
void ForgetScenery(const std::string& folder, const std::string& name);
void WriteGame(const Json& settings, const std::string& out, uint32_t seed, const Land& land, const Maps& maps, DecorMap* made = nullptr);

// The land beyond the map's edge, for the renderer: heights, ground shares and forest beside the map's file.
void WriteSurround(const DecorMap& made, const std::string& mapFolder, const std::string& name, const Land& around, const Maps& maps, const Land& inner, const Maps& innerMaps, const Field* woods, const Json& scenery, uint32_t seed);

// A picture without the game: `view` is x,z,distance,pitch,heading as moho64view's --cam.
struct View { double x, z, distance, pitch, heading; };
void DrawView(const std::string& png, const Land& land, const Maps* maps, const View& v, int w, int h, bool clay);
void DrawPlan(const std::string& png, const Land& land, const Maps* maps, const Area& part, int size, bool clay);
bool WritePng(const std::string& path, int w, int h, int channels, const uint8_t* pixels, int bits = 8);

}  // namespace terrain
