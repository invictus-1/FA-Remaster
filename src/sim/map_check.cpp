#include "sim/map_check.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "sim/map_overlay.h"
#include "sim/navigation.h"
#include "sim/terrain.h"

namespace moho {
namespace {

// One kind of movement: where its footprint fits, and which of those places hang together.
struct Ground {
  int w = 0, h = 0;
  std::vector<int32_t> piece;  // a cell each, 0: cannot stand there

  // The piece at a point, or the nearest one within `reach` cells
  int At(NewMap::Point p, int reach) const {
    const int cx = static_cast<int>(std::floor(p.x)), cz = static_cast<int>(std::floor(p.z));
    int best = 0, far = reach * reach + 1;
    for (int z = std::max(0, cz - reach); z <= std::min(h - 1, cz + reach); ++z)
      for (int x = std::max(0, cx - reach); x <= std::min(w - 1, cx + reach); ++x) {
        const int d = (x - cx) * (x - cx) + (z - cz) * (z - cz), here = piece[static_cast<size_t>(z) * w + x];
        if (here && d < far) far = d, best = here;
      }
    return best;
  }
  // Whether a place within `reach` cells belongs to one of `pieces`
  bool Near(NewMap::Point p, int reach, const std::vector<int>& pieces) const {
    const int cx = static_cast<int>(std::floor(p.x)), cz = static_cast<int>(std::floor(p.z));
    for (int z = std::max(0, cz - reach); z <= std::min(h - 1, cz + reach); ++z)
      for (int x = std::max(0, cx - reach); x <= std::min(w - 1, cx + reach); ++x) {
        const int here = piece[static_cast<size_t>(z) * w + x];
        if (here && (x - cx) * (x - cx) + (z - cz) * (z - cz) <= reach * reach && std::find(pieces.begin(), pieces.end(), here) != pieces.end()) return true;
      }
    return false;
  }
};

// (the sizes and depths of /lua/footprints.lua's Vehicle1x1, Amphibious1x1, WaterLand1x1 and Water4x4)
Ground Look(const TerrainMap& map, const bool* blocking, MapWay way, std::vector<uint8_t>* ways) {
  NamedFootprint fp;
  fp.sizeX = fp.sizeZ = way == kWayNaval ? 4 : 1;
  fp.caps = way == kWayLand ? kLayerLand : way == kWayAmphibious ? kLayerLand | kLayerSeabed : way == kWayHover ? kLayerLand | kLayerWater : kLayerWater;
  fp.maxSlope = way == kWayNaval ? 0 : 0.75f;
  fp.minWaterDepth = way == kWayNaval ? 1.5f : way == kWayHover ? 0.1f : 0;
  fp.maxWaterDepth = way == kWayLand ? 0.05f : way == kWayAmphibious ? 25.0f : way == kWayHover ? 1.0f : 1e9f;
  Ground g;
  g.w = map.width(), g.h = map.height();
  g.piece.assign(static_cast<size_t>(g.w) * g.h, 0);
  if (way == kWayNaval && !map.hasWater) return g;
  for (int z = 0; z < g.h; ++z)
    for (int x = 0; x < g.w; ++x) {
      if (!MobileCheckCapsOf(map, fp, blocking, x, z)) continue;
      g.piece[static_cast<size_t>(z) * g.w + x] = -1;
      for (int j = z; j < z + fp.sizeZ; ++j)
        for (int i = x; i < x + fp.sizeX; ++i) (*ways)[static_cast<size_t>(j) * g.w + i] |= way;
    }
  int pieces = 0;
  std::vector<size_t> open;
  for (size_t first = 0; first < g.piece.size(); ++first) {
    if (g.piece[first] >= 0) continue;
    g.piece[first] = ++pieces;
    open.assign(1, first);
    while (!open.empty()) {
      const size_t at = open.back();
      open.pop_back();
      const int x = static_cast<int>(at % g.w), z = static_cast<int>(at / g.w);
      auto go = [&](bool inside, size_t next) {
        if (inside && g.piece[next] < 0) g.piece[next] = pieces, open.push_back(next);
      };
      go(x > 0, at - 1), go(x + 1 < g.w, at + 1), go(z > 0, at - g.w), go(z + 1 < g.h, at + g.w);
    }
  }
  return g;
}

// An extractor (or a hydrocarbon plant) there: any slope will do, but it stands on dry ground or under water, not on the
// shore between them, and its skirt lies on the map (placement_test.h StructureLayers).
const char* SiteFault(const TerrainMap& map, NewMap::Point p, int half) {
  const int cx = static_cast<int>(std::floor(p.x)), cz = static_cast<int>(std::floor(p.z));
  if (cx < half || cz < half || cx + half > map.width() || cz + half > map.height()) return "is too close to the map's edge to be built on";
  if (!map.hasWater) return nullptr;
  float lo = 1e30f, hi = -1e30f;
  for (int z = cz - half; z <= cz + half; ++z)
    for (int x = cx - half; x <= cx + half; ++x) lo = std::min(lo, map.HeightAt(x, z)), hi = std::max(hi, map.HeightAt(x, z));
  return map.waterElevation > lo && hi > map.waterElevation ? "lies half in the water: nothing can be built on it" : nullptr;
}

float Distance(NewMap::Point a, NewMap::Point b) { return std::hypot(a.x - b.x, a.z - b.z); }

}  // namespace

MapCheck CheckMap(const TerrainMap& map, const bool* blocking, const NewMap& n) {
  MapCheck c;
  c.width = map.width(), c.height = map.height();
  c.ways.assign(static_cast<size_t>(c.width) * c.height, 0);
  const Ground land = Look(map, blocking, kWayLand, &c.ways), bed = Look(map, blocking, kWayAmphibious, &c.ways),
               hover = Look(map, blocking, kWayHover, &c.ways), sea = Look(map, blocking, kWayNaval, &c.ways);
  auto say = [&c](bool fault, NewMap::Point at, std::string text) { c.findings.push_back({fault, std::move(text), at.x, at.z}); };
  auto number = [](const char* what, size_t i) { return std::string(what) + " " + std::to_string(i + 1); };

  // the starts: the commander stands there, and engineers get out
  std::vector<int> byLand, byBed, byHover;
  for (size_t i = 0; i < n.starts.size(); ++i) {
    const NewMap::Point p = n.starts[i];
    byLand.push_back(land.At(p, 2)), byBed.push_back(bed.At(p, 2)), byHover.push_back(hover.At(p, 2));
    if (!byBed[i]) say(true, p, number("Start", i) + " is on ground where a commander cannot stand");
    else if (!byHover[i]) say(true, p, number("Start", i) + " is on ground where an engineer cannot move");
  }
  if (n.starts.size() > 1) {
    for (size_t i = 0; i < n.starts.size(); ++i) {
      auto alone = [i](const std::vector<int>& pieces) {
        return std::count(pieces.begin(), pieces.end(), pieces[i]) == 1;
      };
      if (!byBed[i] || !byHover[i] || !alone(byLand)) continue;
      const bool noBed = alone(byBed), noHover = alone(byHover);
      say(false, n.starts[i],
          number("Start", i) + (noBed && noHover ? " is cut off: only air units and transports get to the others"
                                : noBed          ? ": only hover, naval and air units get to the others"
                                : noHover        ? ": only amphibious and air units get to the others"
                                                 : ": tanks cannot drive to the others, amphibious and hover units can"));
    }
  }

  // the resources
  auto resources = [&](const std::vector<NewMap::Point>& list, const char* what, int half, float apart) {
    for (size_t i = 0; i < list.size(); ++i) {
      if (const char* fault = SiteFault(map, list[i], half)) say(true, list[i], number(what, i) + " " + fault);
      else if (!n.starts.empty() && !hover.Near(list[i], 5, byHover)) say(false, list[i], number(what, i) + ": no engineer gets there by itself, only by transport");  // (Seton's plateaus)
      for (size_t k = 0; k < i; ++k)
        if (std::max(std::fabs(list[i].x - list[k].x), std::fabs(list[i].z - list[k].z)) < apart)
          say(true, list[i], number(what, i) + " and " + std::to_string(k + 1) + " are too close: only one of them can be built on");
    }
  };
  resources(n.mass, "Mass", 1, 2);
  resources(n.hydrocarbon, "Hydrocarbon", 3, 6);
  if (!n.starts.empty()) {
    std::vector<size_t> near;
    for (const NewMap::Point& s : n.starts)
      near.push_back(static_cast<size_t>(std::count_if(n.mass.begin(), n.mass.end(), [&s](NewMap::Point m) { return Distance(s, m) <= 30; })));
    const size_t most = *std::max_element(near.begin(), near.end());
    for (size_t i = 0; i < near.size(); ++i)
      if (!near[i]) say(false, n.starts[i], number("Start", i) + " has no mass within 30");
      else if (near[i] < most) say(false, n.starts[i], number("Start", i) + " has " + std::to_string(near[i]) + " mass within 30, another start has " + std::to_string(most));
  }

  // the AI markers
  std::map<std::string, size_t> count;
  std::vector<std::string> names;
  for (const NewMap::AiMarker& m : n.aiMarkers) names.push_back(m.type + " " + std::to_string(++count[m.type]));
  auto groundOf = [&](const std::string& type) -> const Ground* {
    const bool naval = type.find("Naval") == 0 || type.find("Water") == 0;
    return naval ? &sea : type.find("Amphibious") == 0 ? &bed : type.find("Air") == 0 || type == "Island" || type == "Transport Marker" || type == "Combat Zone" ? nullptr : &land;
  };
  for (size_t i = 0; i < n.aiMarkers.size(); ++i) {
    const NewMap::AiMarker& m = n.aiMarkers[i];
    const Ground* g = groundOf(m.type);
    // (a fault where an AI sends ships or looks for a way; the others stand on cliffs in many of the game's own maps)
    if (g && !g->At(m.at, 5)) say(g != &land || m.type == "Land Path Node", m.at, names[i] + (g == &sea ? " is not on water deep enough for ships" : g == &bed ? " is where no amphibious unit can go" : " is where no land unit can go"));
    if ((m.type == "Expansion Area" || m.type == "Large Expansion Area") &&
        std::none_of(n.mass.begin(), n.mass.end(), [&m](NewMap::Point p) { return Distance(m.at, p) <= 50; }))
      say(false, m.at, names[i] + " has no mass within 50");
  }
  for (size_t i = 0; i < n.links.size(); ++i) {
    const auto [a, b] = n.links[i];
    const int all = static_cast<int>(n.aiMarkers.size());
    if (a < 0 || b < 0 || a >= all || b >= all) continue;  // (WriteMap refuses it)
    const Ground* g = groundOf(n.aiMarkers[a].type);
    if (!g) continue;
    const int from = g->At(n.aiMarkers[a].at, 5), to = g->At(n.aiMarkers[b].at, 5);
    if (!from || !to || from == to) continue;  // (a node nobody can stand on has its own line)
    c.badLinks.push_back(static_cast<int>(i));
    say(true, n.aiMarkers[a].at, names[a] + " is linked to " + names[b] + ", but there is no way between them");
  }
  std::stable_sort(c.findings.begin(), c.findings.end(), [](const MapCheck::Finding& a, const MapCheck::Finding& b) { return a.fault > b.fault; });
  return c;
}

NewMap MarkersOf(const std::string& saveLua) {
  NewMap n;
  std::map<int, NewMap::Point> starts;
  for (const MapPlace& p : MapPlaces(saveLua)) {
    if (p.unit) continue;
    const NewMap::Point at{p.x, p.z};
    if (p.type == "Mass") n.mass.push_back(at);
    else if (p.type == "Hydrocarbon") n.hydrocarbon.push_back(at);
    else if (p.name.compare(0, 5, "ARMY_") == 0 && std::atoi(p.name.c_str() + 5) > 0) starts.emplace(std::atoi(p.name.c_str() + 5), at);
    else
      for (const AiMarkerType& t : AiMarkerTypes())
        if (p.type == t.type) n.aiMarkers.push_back({p.type, at});
  }
  for (const auto& [army, at] : starts) n.starts.push_back(at);
  return n;
}

}  // namespace moho
