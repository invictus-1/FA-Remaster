// [ownmap] (map_own.h) Mass points and AI markers put on a map by themselves, from where units can go.
#include <algorithm>
#include <cmath>
#include <numeric>

#include "map_own.h"

namespace maptool {
namespace {

float Away(float x, float z, const Stage::Point& p) { return std::hypot(p.x - x, p.z - z); }

// The cells one kind of unit can be on: in which connected piece each lies (0: none), and how far it is from where the unit cannot go.
struct Pieces {
  int w, h;
  std::vector<int> of, size{0};
  std::vector<uint8_t> room;  // cells, at most 12

  Pieces(const moho::MapCheck& c, uint8_t way) : w(c.width), h(c.height), of(c.ways.size()), room(c.ways.size()) {
    std::vector<size_t> open;
    for (size_t i = 0; i < of.size(); ++i) {
      if (of[i] || !(c.ways[i] & way)) continue;
      const int piece = static_cast<int>(size.size());
      size.push_back(0);
      of[i] = piece;
      for (open = {i}; !open.empty();) {
        const size_t at = open.back();
        open.pop_back();
        ++size.back();
        const int x = static_cast<int>(at) % w, z = static_cast<int>(at) / w;
        for (const auto& [dx, dz] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
          if (x + dx >= 0 && z + dz >= 0 && x + dx < w && z + dz < h)
            if (const size_t to = static_cast<size_t>(z + dz) * static_cast<size_t>(w) + static_cast<size_t>(x + dx); !of[to] && (c.ways[to] & way)) of[to] = piece, open.push_back(to);
      }
    }
    // (there and back once: steps along the axes and slantwise)
    auto near = [&](int x, int z) { return x < 0 || z < 0 || x >= w || z >= h ? 0 : room[static_cast<size_t>(z) * static_cast<size_t>(w) + static_cast<size_t>(x)]; };
    for (int z = 0; z < h; ++z)
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(z) * static_cast<size_t>(w) + static_cast<size_t>(x);
        room[i] = of[i] ? static_cast<uint8_t>(std::min(12, 1 + std::min({near(x - 1, z), near(x - 1, z - 1), near(x, z - 1), near(x + 1, z - 1)}))) : 0;
      }
    for (int z = h - 1; z >= 0; --z)
      for (int x = w - 1; x >= 0; --x) {
        const size_t i = static_cast<size_t>(z) * static_cast<size_t>(w) + static_cast<size_t>(x);
        room[i] = static_cast<uint8_t>(std::min<int>(room[i], 1 + std::min({near(x + 1, z), near(x + 1, z + 1), near(x, z + 1), near(x - 1, z + 1)})));
      }
  }
  size_t Cell(float x, float z) const { return static_cast<size_t>(std::clamp(static_cast<int>(z), 0, h - 1)) * static_cast<size_t>(w) + static_cast<size_t>(std::clamp(static_cast<int>(x), 0, w - 1)); }
  int At(float x, float z) const { return of[Cell(x, z)]; }
  int Room(float x, float z) const { return room[Cell(x, z)]; }
  // The place with most room, the nearer the better, within `reach` of one (a square); false: none in a piece of `least` cells.
  bool Best(float* x, float* z, float reach, int step = 1, int least = 200) const {
    const float x0 = *x, z0 = *z;
    float best = -1e9f;
    for (float pz = z0 - reach; pz <= z0 + reach; pz += static_cast<float>(step))
      for (float px = x0 - reach; px <= x0 + reach; px += static_cast<float>(step)) {
        if (px < 0 || pz < 0 || px >= static_cast<float>(w) || pz >= static_cast<float>(h) || size[static_cast<size_t>(At(px, pz))] < least) continue;
        const float score = static_cast<float>(Room(px, pz)) - 10 * std::hypot(px - x0, pz - z0) / reach;
        if (score > best) best = score, *x = px, *z = pz;
      }
    return best > -1e9f;
  }
  bool Straight(const Stage::Point& a, const Stage::Point& b) const {
    const int steps = static_cast<int>(std::hypot(a.x - b.x, a.z - b.z)) + 1;
    for (int i = 0; i <= steps; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(steps);
      if (!At(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t)) return false;
    }
    return true;
  }
};

// A net of path nodes over the pieces: in each square of a grid the place with most room, joined with its neighbours where the way is
// straight, then what one piece still has apart by its shortest gap. `pieces` null: the air.
void Net(Stage* s, const Pieces* pieces, const char* kind, int w, int h, int squares) {
  const float side = static_cast<float>(std::max(w, h)) / static_cast<float>(squares);
  std::vector<Stage::Point> nodes;
  std::vector<std::pair<int, int>> squareOf;
  for (int j = 0; j < squares; ++j)
    for (int i = 0; i < squares; ++i) {
      float x = (static_cast<float>(i) + 0.5f) * side, z = (static_cast<float>(j) + 0.5f) * side;
      if (x >= static_cast<float>(w) || z >= static_cast<float>(h) || (pieces && !pieces->Best(&x, &z, side * 0.4f, std::max(1, static_cast<int>(side / 24)), w * h / 100))) continue;  // (no net for a mountain top)
      nodes.push_back({s->next++, kind, std::round(x), std::round(z)});
      if (pieces && !pieces->At(nodes.back().x, nodes.back().z)) nodes.back().x = x, nodes.back().z = z;
      squareOf.emplace_back(i, j);
    }
  std::vector<size_t> group(nodes.size());
  std::iota(group.begin(), group.end(), size_t{0});
  auto join = [&](size_t a, size_t b) {
    s->links.emplace_back(nodes[a].number, nodes[b].number);
    for (const size_t from = group[a], to = group[b]; size_t& g : group)
      if (g == from) g = to;
  };
  for (size_t a = 0; a < nodes.size(); ++a)
    for (size_t b = a + 1; b < nodes.size(); ++b)
      if (const int i = std::abs(squareOf[a].first - squareOf[b].first), j = std::abs(squareOf[a].second - squareOf[b].second);
          i <= 1 && j <= 1 && (i + j == 1 || (squareOf[a].first + squareOf[a].second) % 2 == 0) && (!pieces || pieces->Straight(nodes[a], nodes[b])))  // (one slanting link in each four nodes: none cross)
        join(a, b);
  for (bool more = pieces != nullptr; more;) {
    more = false;
    size_t one = 0, two = 0;
    float nearest = 1e9f;
    for (size_t a = 0; a < nodes.size(); ++a)
      for (size_t b = a + 1; b < nodes.size(); ++b)
        if (group[a] != group[b] && pieces->At(nodes[a].x, nodes[a].z) == pieces->At(nodes[b].x, nodes[b].z))
          if (const float far = Away(nodes[a].x, nodes[a].z, nodes[b]); far < nearest) nearest = far, one = a, two = b, more = true;
    if (more) join(one, two);
  }
  s->points.insert(s->points.end(), nodes.begin(), nodes.end());
}

}  // namespace

std::string FairMirror(const Stage& s, const moho::MapCheck& c) {
  const float w = static_cast<float>(c.width), h = static_cast<float>(c.height);
  for (const char* mirror : {"four", "turn", "left_right", "top_bottom"}) {
    std::vector<Spot> twins;
    bool fair = true;
    for (const Stage::Point& p : s.points) {
      if (p.kind != "start") continue;
      Twins(mirror, w, h, {p.x, p.z, 0}, &twins);
      for (const Spot& t : twins) fair = fair && std::any_of(s.points.begin(), s.points.end(), [&](const Stage::Point& q) { return q.kind == "start" && Away(t.x, t.z, q) < 8; });
    }
    size_t same = 0, all = 0;
    for (int z = 2; fair && z < c.height; z += 4)
      for (int x = 2; x < c.width; x += 4) {
        const auto land = [&](float px, float pz) { return c.ways[static_cast<size_t>(std::clamp(static_cast<int>(pz), 0, c.height - 1)) * static_cast<size_t>(c.width) + static_cast<size_t>(std::clamp(static_cast<int>(px), 0, c.width - 1))] & moho::kWayLand; };
        Twins(mirror, w, h, {static_cast<float>(x), static_cast<float>(z), 0}, &twins);
        for (const Spot& t : twins) ++all, same += land(static_cast<float>(x), static_cast<float>(z)) == land(t.x, t.z);
      }
    if (fair && static_cast<double>(same) >= 0.9 * static_cast<double>(all)) return mirror;
  }
  return "none";
}

int FillMass(Stage* s, const moho::MapCheck& c, const std::vector<uint16_t>& heights, float heightScale, int count, const std::string& mirror) {
  const Pieces land(c, moho::kWayLand), hover(c, moho::kWayHover);
  const float w = static_cast<float>(c.width), h = static_cast<float>(c.height);
  std::vector<int> reached;  // (where an engineer gets by itself)
  std::vector<Stage::Point> starts;
  for (const Stage::Point& p : s->points)
    if (p.kind == "start") starts.push_back(p), reached.push_back(hover.At(p.x, p.z));
  auto site = [&](float x, float z) {
    if (x < 8 || z < 8 || x > w - 8 || z > h - 8 || land.Room(x, z) < 6) return false;
    const int piece = hover.At(x, z);
    if (!piece || std::find(reached.begin(), reached.end(), piece) == reached.end()) return false;
    uint16_t low = 65535, high = 0;
    for (int k = -2; k <= 3; ++k)
      for (int i = -2; i <= 3; ++i) {
        const uint16_t y = heights[static_cast<size_t>(static_cast<int>(z) + k) * static_cast<size_t>(c.width + 1) + static_cast<size_t>(static_cast<int>(x) + i)];
        low = std::min(low, y), high = std::max(high, y);
      }
    if (static_cast<float>(high - low) * heightScale > 1) return false;
    return std::none_of(s->units.begin(), s->units.end(), [&](const Stage::Unit& u) { return std::hypot(u.is.at.x - x, u.is.at.z - z) < 6; });
  };
  // Each time the place farthest from all mass there is, with its twins; every other time two side by side.
  int added = 0;
  const float step = std::max(4.0f, w / 128);
  for (int group = 0; added < count; ++group) {
    float best = 14;
    std::vector<Spot> put;
    for (float z = step / 2; z < h; z += step)
      for (float x = step / 2; x < w; x += step) {
        float score = 1.5f * std::min({x, z, w - x, h - z});
        for (const Stage::Point& p : s->points)
          if (p.kind == "mass" || p.kind == "hydrocarbon") score = std::min(score, Away(x, z, p));
        for (const Stage::Point& p : starts)
          if (Away(x, z, p) < 34) score = 0;
        if (score <= best || !site(std::floor(x) + 0.5f, std::floor(z) + 0.5f)) continue;
        std::vector<Spot> spots = {{std::floor(x) + 0.5f, std::floor(z) + 0.5f, 0}}, twins;
        Twins(mirror, w, h, spots[0], &twins);
        spots.insert(spots.end(), twins.begin(), twins.end());
        bool fine = true;
        for (size_t i = 0; i < spots.size(); ++i) {
          fine = fine && site(spots[i].x, spots[i].z);
          for (size_t k = 0; k < i; ++k) fine = fine && std::hypot(spots[i].x - spots[k].x, spots[i].z - spots[k].z) >= 16;
        }
        if (fine) best = score, put = std::move(spots);
      }
    if (put.empty()) break;
    const bool two = group % 2 && added + static_cast<int>(put.size()) * 2 <= count;
    for (size_t i = 0; i < put.size(); ++i) {
      s->points.push_back({s->next++, "mass", put[i].x, put[i].z});
      ++added;
      if (!two) continue;
      const float aside = put[i].x < w - put[i].x ? 5.0f : -5.0f;  // (toward the middle, so the twins stay twins)
      if (site(put[i].x + aside, put[i].z)) s->points.push_back({s->next++, "mass", put[i].x + aside, put[i].z}), ++added;
    }
  }
  return added;
}

std::vector<std::string> FillMarkers(Stage* s, const moho::MapCheck& c) {
  const Pieces land(c, moho::kWayLand), bed(c, moho::kWayAmphibious), sea(c, moho::kWayNaval);
  const float w = static_cast<float>(c.width), h = static_cast<float>(c.height);
  std::vector<std::string> filled;
  const std::vector<Stage::Point> was = s->points;
  // (a kind the map has already is the maker's own work)
  auto missing = [&](const char* kind) { return std::none_of(was.begin(), was.end(), [&](const Stage::Point& p) { return p.kind == kind; }); };
  auto put = [&](const char* kind, float x, float z, const Pieces& on, float reach) {
    if (!missing(kind) || !on.Best(&x, &z, reach)) return;
    if (std::any_of(s->points.begin(), s->points.end(), [&](const Stage::Point& p) { return p.kind == kind && Away(x, z, p) < 12; })) return;
    s->points.push_back({s->next++, kind, std::floor(x) + 0.5f, std::floor(z) + 0.5f});
  };
  auto toward = [&](float x, float z, float by, float* px, float* pz) {
    const float far = std::max(1.0f, std::hypot(w / 2 - x, h / 2 - z));
    *px = x + (w / 2 - x) / far * std::min(by, far), *pz = z + (h / 2 - z) / far * std::min(by, far);
  };
  // the mass away from the bases, by groups
  std::vector<std::vector<const Stage::Point*>> groups;
  for (const Stage::Point& p : was) {
    if (p.kind != "mass" || std::any_of(was.begin(), was.end(), [&](const Stage::Point& q) { return q.kind == "start" && Away(p.x, p.z, q) < 34; })) continue;
    const auto g = std::find_if(groups.begin(), groups.end(), [&](const auto& k) { return Away(p.x, p.z, *k[0]) < 24; });
    if (g == groups.end()) groups.push_back({&p});
    else g->push_back(&p);
  }
  float px, pz;
  for (const auto& g : groups) {
    if (g.size() < 2) continue;
    float x = 0, z = 0;
    for (const Stage::Point* p : g) x += p->x / static_cast<float>(g.size()), z += p->z / static_cast<float>(g.size());
    put(g.size() >= 5 ? "Large Expansion Area" : "Expansion Area", x, z, land, 10);
    toward(x, z, 14, &px, &pz);
    put("Defensive Point", px, pz, land, 8);
  }
  for (const Stage::Point& p : was) {
    if (p.kind != "start") continue;
    toward(p.x, p.z, 24, &px, &pz);
    put("Rally Point", px, pz, land, 10);
    toward(p.x, p.z, 40, &px, &pz);
    put("Defensive Point", px, pz, land, 10);
    // the nearest water with room for a naval yard
    float best = std::max(w, h) / 2, x = -1, z = -1;
    for (float k = 2; k < h; k += 4)
      for (float i = 2; i < w; i += 4)
        if (const float far = Away(i, k, p); far < best && sea.Room(i, k) >= 8 && sea.size[static_cast<size_t>(sea.At(i, k))] > 1500) best = far, x = i, z = k;
    if (x < 0) continue;
    put("Naval Area", x, z, sea, 4);
    toward(x, z, 14, &px, &pz);
    put("Naval Rally Point", px, pz, sea, 12);
  }
  if (missing("Land Path Node")) Net(s, &land, "Land Path Node", c.width, c.height, 10);
  if (missing("Amphibious Path Node")) Net(s, &bed, "Amphibious Path Node", c.width, c.height, 8);
  if (missing("Water Path Node")) Net(s, &sea, "Water Path Node", c.width, c.height, 10);
  if (missing("Air Path Node")) Net(s, nullptr, "Air Path Node", c.width, c.height, 6);
  for (size_t i = was.size(); i < s->points.size(); ++i)
    if (std::find(filled.begin(), filled.end(), s->points[i].kind) == filled.end()) filled.push_back(s->points[i].kind);
  return filled;
}

}  // namespace maptool
