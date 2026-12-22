// Step 6 (decor.h). Order: rock faces and blocks on steep hard beds, what fell from them, scree and stream stones, then the woods.
#include "decor.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

#include "decor_models.h"

namespace terrain {

const char* const Decor::kKinds[kCount] = {"tree_clump", "tree", "small_tree", "bush", "heath", "fern", "log", "rock_face", "rock_block", "boulder", "scree", "stream_stone", "shore_stone"};
int Decor::Of(int kind) const { return int(std::count_if(entries.begin(), entries.end(), [&](const DecorEntry& e) { return e.what == kind; })); }

float DecorMap::Height(double x, double z) const {
  const int n = cells + 1;
  x = std::clamp(x, 0.0, double(cells));
  z = std::clamp(z, 0.0, double(cells));
  const int i = std::min(int(x), cells - 1), j = std::min(int(z), cells - 1);
  const float s = float(x - i), t = float(z - j);
  const float* p = &heights[size_t(j) * n + i];
  return (p[0] * (1 - s) + p[1] * s) * (1 - t) + (p[n] * (1 - s) + p[n + 1] * s) * t;
}

namespace {

using models::kAll;
using models::Model;

struct V3 { float x = 0, y = 0, z = 0; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 Unit(V3 a) { const float l = std::sqrt(Dot(a, a)); return l > 1e-9f ? a * (1 / l) : V3{0, 1, 0}; }
V3 Of(const models::P& p) { return {p.x, p.y, p.z}; }

std::vector<int> ModelsOf(const char* kind) {
  std::vector<int> r;
  for (int i = 0; i < int(std::size(kAll)); i++) if (std::strcmp(kAll[i].kind, kind) == 0) r.push_back(i);
  return r;
}

struct Frame { V3 x, y, z; };  // where the model's axes point
V3 Turn(const Frame& f, V3 p) { return f.x * p.x + f.y * p.y + f.z * p.z; }
V3 Place(const DecorEntry& e, V3 p) {
  const V3 s{p.x * e.scale[0], p.y * e.scale[1], p.z * e.scale[2]};
  const Frame f{{e.axis[0][0], e.axis[0][1], e.axis[0][2]}, {e.axis[1][0], e.axis[1][1], e.axis[1][2]}, {e.axis[2][0], e.axis[2][1], e.axis[2][2]}};
  return Turn(f, s) + V3{e.pos[0], e.pos[1], e.pos[2]};
}
void SetFrame(DecorEntry* e, const Frame& f) {
  const V3 a[3] = {f.x, f.y, f.z};
  for (int k = 0; k < 3; k++) { e->axis[k][0] = a[k].x; e->axis[k][1] = a[k].y; e->axis[k][2] = a[k].z; }
}

// Of places that want the same spot the one with the higher rank stays: whoever is first among its neighbours is kept and its neighbours go, again
// and again. The answer does not depend on the order of the work.
struct Spot { float x, z, r; uint32_t rank; int id; };
std::vector<char> Spread(const std::vector<Spot>& s, int cells) {
  float most = 0.5f;
  for (auto& p : s) most = std::max(most, p.r);
  const float cell = std::max(1.0f, most);
  const int n = int(cells / cell) + 2;
  std::vector<std::vector<int>> grid(size_t(n) * n);
  auto at = [&](float v) { return std::clamp(int(v / cell), 0, n - 1); };
  for (int i = 0; i < int(s.size()); i++) grid[size_t(at(s[i].z)) * n + at(s[i].x)].push_back(i);
  auto before = [&](int a, int b) { return s[a].rank != s[b].rank ? s[a].rank > s[b].rank : a < b; };
  std::vector<char> state(s.size(), 0), next;  // 0 open, 1 kept, 2 gone
  for (int round = 0; round < 60; round++) {
    next = state;
    std::vector<char> any(s.size(), 0);
    Parallel(int(s.size()), [&](int a, int b) {
      for (int i = a; i < b; i++) {
        if (state[i]) continue;
        bool first = true, gone = false;
        for (int j = std::max(0, at(s[i].z) - 1); j <= std::min(n - 1, at(s[i].z) + 1) && !gone; j++)
          for (int k = std::max(0, at(s[i].x) - 1); k <= std::min(n - 1, at(s[i].x) + 1) && !gone; k++)
            for (int o : grid[size_t(j) * n + k]) {
              if (o == i || state[o] == 2) continue;
              const float dx = s[o].x - s[i].x, dz = s[o].z - s[i].z, r = 0.5f * (s[o].r + s[i].r);
              if (dx * dx + dz * dz >= r * r) continue;
              if (state[o] == 1) { gone = true; break; }
              if (before(o, i)) first = false;
            }
        next[i] = gone ? 2 : first ? 1 : 0;
        any[i] = !next[i];
      }
    });
    state.swap(next);
    if (std::none_of(any.begin(), any.end(), [](char c) { return c; })) break;
  }
  for (auto& c : state) c = c == 1;
  return state;
}

struct Placer {
  const Json& s;
  const uint32_t seed;
  const Land& land;
  const Maps& maps;
  const DecorMap& map;
  Decor* out;
  float heldFrom, freeRing;
  std::vector<Spot> rocks;  // the larger ones: no tree stands in them

  float Ran(int i, int j, uint32_t k) const { return Hash01(i, j, seed + 7000 + k * 131); }
  double WX(double x) const { return map.x0 + x; }
  double WZ(double z) const { return map.z0 + z; }
  float Share(int k, double x, double z) const { return Sample(maps.share[k], WX(x), WZ(z)); }
  float Wet(double x, double z) const { return land.bed.v.empty() ? 0 : Sample(land.bed, WX(x), WZ(z)); }  // a river's bed: 2 in the water, 0 beside its gravel
  float Rock(double x, double z) const { return Share(1, x, z) + Share(2, x, z); }

  // Uphill, over 2 e.
  V3 Normal(double x, double z, float e) const {
    const float dx = (map.Height(x + e, z) - map.Height(x - e, z)) / (2 * e), dz = (map.Height(x, z + e) - map.Height(x, z - e)) / (2 * e);
    return Unit({-dx, 1, -dz});
  }
  static float Slope(V3 n) { return std::sqrt(n.x * n.x + n.z * n.z) / n.y; }
  // How far the ground lies below a place, d away from it on its lowest side: large at the brink of a wall.
  float Drop(double x, double z, float d) const {
    float low = 1e9f;
    for (int k = 0; k < 8; k++) low = std::min(low, map.Height(x + d * std::cos(k * 0.7853982), z + d * std::sin(k * 0.7853982)));
    return map.Height(x, z) - low;
  }
  bool Free(double x, double z, float room) const {
    if (x < 1 + room || z < 1 + room || x > map.cells - 1 - room || z > map.cells - 1 - room) return false;
    if (Sample(land.holding, WX(x), WZ(z)) > heldFrom) return false;
    if (room > 0.6f)
      for (int k = 0; k < 8; k++)
        if (Sample(land.holding, WX(x + room * std::cos(k * 0.7853982)), WZ(z + room * std::sin(k * 0.7853982))) > heldFrom) return false;
    for (auto& p : map.points) if (std::hypot(p.first - x, p.second - z) < freeRing + room) return false;
    return true;
  }

  // Pushes a rock into the ground against `out` (the way its face looks) until no point of its rim is in the air; first by `sink` of its height.
  // Returns how far its body still stands out of the ground, as a share of `sink`-less height; -1 when the ground is too uneven for it.
  float Bed(DecorEntry* e, V3 away, float sink, float most) const {
    const Model& m = kAll[e->model];
    const float tall = (m.hi.y - m.lo.y) * e->scale[1];
    float t = 0;
    const V3 at{e->pos[0], e->pos[1], e->pos[2]};
    for (; t <= most; t += 0.04f * std::max(0.5f, tall)) {
      const V3 p = at - away * (sink + t);
      e->pos[0] = p.x; e->pos[1] = p.y; e->pos[2] = p.z;
      bool in = true;
      for (int k = 0; k < m.rims && in; k++) {
        const V3 q = Place(*e, Of(m.rim[k]));
        in = q.y < map.Height(q.x, q.z) - 0.03f;
      }
      if (!in) continue;
      float up = 0;
      for (int k = 0; k < m.bodies; k++) {
        const V3 q = Place(*e, Of(m.body[k]));
        up = std::max(up, (q.y - map.Height(q.x, q.z)) * away.y);
      }
      return up;
    }
    return -1;
  }

  void Faces();
  void Falls();
  void Loose();
  void Woods();
  // A single stone about `size` wide, turned at random, leaning with the ground, sunk by a fifth to under a half.
  bool Stone(double x, double z, float size, int i, int j, uint32_t k, int what);
  std::map<std::pair<int, int>, std::vector<std::array<float, 3>>> laid;  // stones so far: no two in one place (Stone is called in a fixed order)
};

// Rock set against the steepest bare rock, along the hard beds.
void Placer::Faces() {
  const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  const Json* found = s.Find("cliffs");
  const Json& c = found ? *found : none;
  if (!c.Flag("on", true)) return;
  const float from = float(c.Num("slope_from", 1.25)), hardFrom = float(c.Num("hard_from", 0.55)), amount = float(c.Num("amount", 1.3));
  const float least = float(c.Num("smallest", 0.45)), most = float(c.Num("largest", 1.9)), group = float(c.Num("group_width", 32));
  const float overlap = float(c.Num("overlap", 0.34));
  const std::vector<int> faces = ModelsOf("face");
  struct Try { DecorEntry e; Spot at; bool ok = false; };
  const float step = 1.5f;
  const int i0 = int(std::floor(map.x0 / step)), j0 = int(std::floor(map.z0 / step)), n = int(map.cells / step) + 1;
  std::vector<Try> all(size_t(n) * n);
  Parallel(n, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < n; i++) {
        const int wi = i0 + i, wj = j0 + j;
        const double x = (wi + Ran(wi, wj, 1)) * step - map.x0, z = (wj + Ran(wi, wj, 2)) * step - map.z0;
        if (x < 3 || z < 3 || x > map.cells - 3 || z > map.cells - 3) continue;
        V3 nrm = Normal(x, z, 1.5f);
        if (Slope(nrm) < from || Rock(x, z) < 0.45f) continue;
        const float y = map.Height(x, z);
        const double wx = WX(x), wz = WZ(z);
        float through = 0;
        land.beds.Bed(wx, wz, y, &through);
        const float hard = land.beds.Hard(wx, wz, y);
        // Groups along the bed; gullies, where water runs, stay free.
        const float clump = Fbm(wx / group, wz / group, seed + 7101, 3);
        const float hollow = Sample(maps.hollow, wx, wz);
        const float sea = land.cliff.v.empty() ? 0 : Sample(land.cliff, wx, wz), large = most * (1 + 0.9f * sea);  // (the waves keep a cliff fresh: open rock nearly everywhere, in large faces)
        const float want = std::max(0.85f * sea * Smooth(-0.35f, 0.1f, clump), amount * Smooth(hardFrom - 0.2f, hardFrom + 0.15f, hard) * Smooth(0.06f, 0.16f, clump) * Smooth(-4.5f, -1.5f, hollow));
        if (Ran(wi, wj, 3) > want) continue;
        // How high the steep part is here.
        const V3 down = Unit({nrm.x, 0, nrm.z});
        float high = 0;
        for (int way = -1; way <= 1; way += 2)
          for (float d = 1; d <= 14; d++) {
            const float here = map.Height(x + way * down.x * d, z + way * down.z * d), before = map.Height(x + way * down.x * (d - 1), z + way * down.z * (d - 1));
            if (std::fabs(here - before) < 0.75f) break;
            high += std::fabs(here - before);
          }
        if (high < 2.5f) continue;
        Try& t = all[size_t(j) * n + i];
        DecorEntry& e = t.e;
        const V3 up{0, 1, 0};
        // An open rock face, scanned: the way it looks goes to the way the ground looks. Of all models and a few sizes the one that shows most rock
        // once its whole rim is in the ground.
        const V3 broad = Normal(x, z, 2.6f);
        float best = 0, wide = 0;
        for (int k = 0; k < int(faces.size()) * 3; k++) {
          DecorEntry q;
          q.what = Decor::kFace;
          q.model = faces[k % faces.size()];
          const Model& m = kAll[q.model];
          const float natural = high * (0.5f + 0.25f * float(k / int(faces.size())) + 0.2f * Ran(wi, wj, 6 + k)) / (m.hi.y - m.lo.y);
          const float size = std::clamp(natural, least, large);
          if (size > natural * 1.5f) continue;  // the wall is too low for it
          // The wall has to run straight for as long as the face is, or its ends stand out like a shelf.
          const float half = 0.4f * (m.hi.x - m.lo.x) * size;
          const V3 side = Unit(Cross(up, broad)), one = Normal(x + side.x * half, z + side.z * half, 1.6f), two = Normal(x - side.x * half, z - side.z * half, 1.6f);
          if (Dot(one, broad) < 0.82f || Dot(two, broad) < 0.82f) continue;
          const V3 l = Unit({0, m.looks.y, m.looks.z}), mx{1, 0, 0}, my = Cross(l, mx);  // the model's: along, up the face, out of it
          const V3 o = Unit(broad + V3{0, -0.1f, 0}), u = Unit(up - o * o.y), w = Cross(u, o);
          auto turn = [&](V3 p) { return w * Dot(p, mx) + u * Dot(p, my) + o * Dot(p, l); };
          const Frame f{turn({1, 0, 0}), turn({0, 1, 0}), turn({0, 0, 1})};
          SetFrame(&q, f);
          q.scale[0] = size * (0.85f + 0.35f * Ran(wi, wj, 26 + k)); q.scale[1] = size; q.scale[2] = size * 1.3f;
          const V3 mid = Turn(f, {(m.lo.x + m.hi.x) / 2 * q.scale[0], (m.lo.y + m.hi.y) / 2 * q.scale[1], (m.lo.z + m.hi.z) / 2 * q.scale[2]});
          const V3 p = V3{float(x), y, float(z)} - mid + o * (0.8f * size);
          q.pos[0] = p.x; q.pos[1] = p.y; q.pos[2] = p.z;
          const float shows = Bed(&q, o, 0, 3.2f * size);
          if (shows < 0.35f || shows > 0.3f * (m.hi.y - m.lo.y) * size + 0.6f) continue;
          if (sea > 0 && map.Height(q.pos[0], q.pos[2]) < land.water + 0.05f) continue;  // (its middle on dry ground)
          int seen = 0;
          for (int g = 0; g < m.bodies; g++) { const V3 v = Place(q, Of(m.body[g])); seen += v.y > map.Height(v.x, v.z); }
          const float share = float(seen) / m.bodies, across = (m.hi.x - m.lo.x) * q.scale[0];
          const float good = share * std::sqrt(across * (m.hi.y - m.lo.y) * q.scale[1]) * (0.7f + 0.6f * Ran(wi, wj, 46 + k));
          if (share > 0.22f && good > best) { best = good; e = q; wide = across * std::min(1.0f, 0.35f + share); }
        }
        if (best <= 0) continue;
        if (!Free(x, z, wide * 0.55f) || Wet(x, z) > 0.5f) continue;
        t.ok = true;
        t.at = {float(x), float(z), wide * overlap, Hash(wi, wj, seed + 7102) / 4 * 3 + uint32_t(std::min(8.0f, best) * 1.3e8f), 0};  // large ones first, mostly
      }
  });
  std::vector<Spot> spots;
  for (size_t q = 0; q < all.size(); q++) if (all[q].ok) { spots.push_back(all[q].at); spots.back().id = int(q); }
  const std::vector<char> keep = Spread(spots, map.cells);
  // Never one alone on a bare wall: rock that stands out has rock beside it.
  std::vector<Spot> stay;
  for (size_t q = 0; q < spots.size(); q++) if (keep[q]) stay.push_back(spots[q]);
  for (auto& a : stay) {
    int beside = 0;
    for (auto& b : stay) beside += &a != &b && std::hypot(a.x - b.x, a.z - b.z) < 0.95f * (a.r + b.r) + 0.5f;
    if (beside < 1 && a.r < 4) continue;
    out->entries.push_back(all[a.id].e);
    rocks.push_back(a);
  }
  // Blocks lying on the ledges: only where one could lie, in small companies.
  const float ledges = float(c.Num("ledge_blocks", 0.05)), blockMost = float(c.Num("largest_block", 2.0));
  const int bi = int(std::floor(map.x0 / 2)), bj = int(std::floor(map.z0 / 2)), bn = map.cells / 2;
  for (int j = 0; j < bn; j++)
    for (int i = 0; i < bn; i++) {
      const int wi = bi + i, wj = bj + j;
      if (Ran(wi, wj, 80) > ledges * 2) continue;
      const double x = (wi + Ran(wi, wj, 81)) * 2 - map.x0, z = (wj + Ran(wi, wj, 82)) * 2 - map.z0;
      if (x < 3 || z < 3 || x > map.cells - 3 || z > map.cells - 3) continue;
      if (Ran(wi, wj, 80) > ledges * 2 * Smooth(-0.1f, 0.3f, Fbm(WX(x) / 14, WZ(z) / 14, seed + 7103, 2)) || Slope(Normal(x, z, 1.2f)) > 0.85f) continue;
      float wall = 0;  // steep rock beside it
      for (int k = 0; k < 8; k++) {
        const double px = x + 3 * std::cos(k * 0.7853982), pz = z + 3 * std::sin(k * 0.7853982);
        wall = std::max(wall, Slope(Normal(px, pz, 1)) * Rock(px, pz));
      }
      if (wall < 1.1f) continue;
      const float size = std::min(blockMost, 0.7f * std::pow(std::max(1e-3f, Ran(wi, wj, 83)), -0.5f));
      if (size > 1.1f && Slope(Normal(x, z, 0.6f * size + 1)) > 0.7f) continue;  // a large one needs a wide ledge
      Stone(x, z, size, wi, wj, 400, Decor::kBlock);
      for (int k = 0; k < int(3.99f * Ran(wi, wj, 84)); k++) {
        const float a = 6.2831853f * Ran(wi, wj, 85 + k), d = size * (0.6f + 0.6f * Ran(wi, wj, 88 + k));
        const double px = x + d * std::cos(a), pz = z + d * std::sin(a);
        if (Slope(Normal(px, pz, 1)) < 0.95f) Stone(px, pz, size * (0.25f + 0.35f * Ran(wi, wj, 91 + k)), wi, wj, 410 + 10 * k, Decor::kBlock);
      }
    }
}

bool Placer::Stone(double x, double z, float size, int i, int j, uint32_t k, int what) {
  static const std::vector<int> boulders = ModelsOf("boulder"), stones = ModelsOf("stone");
  if (!Free(x, z, size * 0.5f)) return false;
  if (size > 0.7f && Drop(x, z, 0.75f * size) > 0.85f * size) return false;  // it would have rolled on
  DecorEntry e;
  e.what = uint8_t(what);
  e.wet = true;
  for (int v = int(z) - 1; v <= int(z) + 1; v++)
    for (int u = int(x) - 1; u <= int(x) + 1; u++)
      if (auto it = laid.find({u, v}); it != laid.end())
        for (auto& o : it->second) if (std::hypot(o[0] - x, o[1] - z) < 0.35f * std::min(o[2], size) + 0.06f) return false;
  // Large ones from the large scans, small ones from the small.
  const float r = Ran(i, j, k + 1);
  if (size > 1.7f) e.model = boulders[3 + std::min(2, int(r * 3))];
  else if (size > 0.75f) e.model = r < 0.5f ? boulders[std::min(2, int(r * 6))] : stones[std::min(int(stones.size()) - 1, int((r - 0.5f) * 2 * stones.size()))];
  else e.model = stones[std::min(int(stones.size()) - 1, int(r * stones.size()))];
  const Model& m = kAll[e.model];
  const float unit = size / std::max(m.hi.x - m.lo.x, m.hi.z - m.lo.z);
  const V3 n = Normal(x, z, std::max(0.5f, size * 0.5f)), up{0, 1, 0};
  const float yaw = 6.2831853f * Ran(i, j, k + 2), lean = 0.22f * Ran(i, j, k + 3), way = 6.2831853f * Ran(i, j, k + 4);
  Frame f;
  f.y = Unit(n * 0.8f + up * 0.2f + V3{lean * std::cos(way), 0, lean * std::sin(way)});
  const V3 to{std::cos(yaw), 0, std::sin(yaw)};
  f.x = Unit(to - f.y * Dot(to, f.y));
  f.z = Cross(f.x, f.y);
  SetFrame(&e, f);
  for (int q = 0; q < 3; q++) e.scale[q] = unit * (0.85f + 0.35f * Ran(i, j, k + 5 + q));
  const float tall = (m.hi.y - m.lo.y) * e.scale[1];
  const V3 p = V3{float(x), map.Height(x, z), float(z)} - f.y * (m.lo.y * e.scale[1]);
  e.pos[0] = p.x; e.pos[1] = p.y; e.pos[2] = p.z;
  const float shows = Bed(&e, f.y, (0.2f + 0.2f * Ran(i, j, k + 8)) * tall, 0.35f * tall);
  if (shows < 0.2f * tall) return false;
  out->entries.push_back(e);
  laid[{int(x), int(z)}].push_back({float(x), float(z), size});
  if (size > 0.9f) rocks.push_back({float(x), float(z), size, 0, 0});
  return true;
}

// Blocks that broke off steep rock run down the way water would, slow down on gentler ground and stay there.
void Placer::Falls() {
  const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  const Json* found = s.Find("rockfall");
  const Json& c = found ? *found : none;
  if (!c.Flag("on", true)) return;
  const float from = float(c.Num("slope_from", 1.15)), per = float(c.Num("amount", 0.12)), least = float(c.Num("smallest", 0.32)), most = float(c.Num("largest", 3.4));
  const float rub = float(c.Num("friction", 0.62)), many = float(c.Num("small_ones", 1.7));
  const int i0 = int(std::floor(map.x0)), j0 = int(std::floor(map.z0));
  struct Fall { float x, z, size; int i, j; };
  std::vector<std::vector<Fall>> rows(map.cells);
  Parallel(map.cells, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < map.cells; i++) {
        const int wi = i0 + i, wj = j0 + j;
        const float u = Ran(wi, wj, 40);
        if (u > per * 1.7f) continue;
        double x = i + Ran(wi, wj, 41), z = j + Ran(wi, wj, 42);
        if (Slope(Normal(x, z, 1)) < from || Rock(x, z) < 0.4f) continue;
        // Some walls crumble, others stand.
        if (u > per * 1.7f * Smooth(-0.35f, 0.45f, Fbm(WX(x) / 18, WZ(z) / 18, seed + 7201, 3))) continue;
        float size = std::min(most, least * std::pow(std::max(1e-4f, Ran(wi, wj, 43)), -1 / many));
        float speed = 0, run = 0;  // speed: height it could still climb
        bool gone = false;
        const float drift = (Ran(wi, wj, 44) - 0.5f) * 0.9f;
        for (int k = 0; k < 160; k++) {
          const V3 n = Normal(x, z, 1.2f);
          V3 d = Unit({n.x, 0, n.z});
          const float w = drift + 0.5f * Noise(x * 0.31 + size, z * 0.31, seed + 7202);
          d = {d.x * std::cos(w) - d.z * std::sin(w), 0, d.x * std::sin(w) + d.z * std::cos(w)};
          const float h = map.Height(x, z), h2 = map.Height(x + d.x * 0.8, z + d.z * 0.8);
          speed = std::min(6.0f, speed + (h - h2) - rub * 0.8f);
          if (speed < 0 && run > 1) break;
          speed = std::max(speed, 0.0f);
          x += d.x * 0.8; z += d.z * 0.8;
          run += Slope(n) < 0.9f ? 0.8f : 0;  // counted from the foot of the face
          if (x < 2 || z < 2 || x > map.cells - 2 || z > map.cells - 2 || h2 < land.water - 1.6f) { gone = true; break; }
        }
        if (gone || Slope(Normal(x, z, 1)) > 1.0f) continue;
        size = std::max(least * 0.8f, size * Mix(1, 0.45f, Smooth(0, 14, run)));
        rows[j].push_back({float(x), float(z), size, wi, wj});
      }
  });
  // Large ones first; no two in one place.
  std::vector<Spot> spots;
  std::vector<Fall> falls;
  for (auto& r : rows) for (auto& f : r) {
    spots.push_back({f.x, f.z, f.size * 0.8f, uint32_t(std::min(4.0f, f.size) * 1e9f), int(falls.size())});
    falls.push_back(f);
  }
  const std::vector<char> keep = Spread(spots, map.cells);
  for (size_t q = 0; q < falls.size(); q++) {
    if (!keep[q]) continue;
    const Fall& f = falls[q];
    if (!Stone(f.x, f.z, f.size, f.i, f.j, 50, Decor::kBoulder)) continue;
    // Splinters round a large one.
    const int bits = f.size > 1.2f ? int(1 + Ran(f.i, f.j, 60) * std::min(5.0f, 2 * f.size)) : 0;
    for (int k = 0; k < bits; k++) {
      const float w = 6.2831853f * Ran(f.i, f.j, 61 + k), d = f.size * (0.5f + 0.55f * Ran(f.i, f.j, 71 + k));
      Stone(f.x + d * std::cos(w), f.z + d * std::sin(w), std::max(0.25f, f.size * (0.12f + 0.2f * Ran(f.i, f.j, 81 + k))), f.i, f.j, 90 + 10 * k, Decor::kBoulder);
    }
  }
}

// Stones of the scree, the stream beds and the rocky shore.
void Placer::Loose() {
  const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  const Json* found = s.Find("stones");
  const Json& c = found ? *found : none;
  if (!c.Flag("on", true)) return;
  const float scree = float(c.Num("scree", 0.085)), stream = float(c.Num("streams", 0.13)), shore = float(c.Num("shore", 0.3)), lone = float(c.Num("alone", 0.0007));
  const int i0 = int(std::floor(map.x0)), j0 = int(std::floor(map.z0));
  struct Bit { float x, z, size; int i, j, what; };
  std::vector<std::vector<Bit>> rows(map.cells);
  Parallel(map.cells, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < map.cells; i++) {
        const int wi = i0 + i, wj = j0 + j;
        const float u = Ran(wi, wj, 200);
        if (u > 0.4f) continue;
        const double x = i + Ran(wi, wj, 201), z = j + Ran(wi, wj, 202);
        const float over = map.Height(x, z) - land.water, slope = Slope(Normal(x, z, 1));
        const float clump = Smooth(-0.3f, 0.5f, Fbm(WX(x) / 7, WZ(z) / 7, seed + 7301, 3)), r = Ran(wi, wj, 203);
        int what = -1;
        float size = 0;
        if (over > 1.6f && slope < 1.0f && u < stream * Share(7, x, z) * (0.4f + 1.2f * clump)) { what = Decor::kStream; size = 0.28f + 0.75f * r * r * r; }
        else if (over > 0.6f && slope < 1.05f && u < scree * Share(3, x, z) * (0.25f + 1.6f * clump)) { what = Decor::kScree; size = 0.3f + 0.9f * r * r * r; }
        else if (over > 1.6f && slope < 0.4f && u < lone * Share(0, x, z) * (0.35f + 9 * Smooth(0.3f, 0.6f, Fbm(WX(x) / 40, WZ(z) / 40, seed + 7302, 2)))) { what = Decor::kBoulder; size = 0.5f + 1.6f * r * r; }  // the ice left them
        else if (over < 1.2f && over > -1.3f) {
          // By the sea: only where rock is near.
          float near = 0;
          for (int k = 0; k < 8; k++) near = std::max(near, Rock(x + 5 * std::cos(k * 0.785), z + 5 * std::sin(k * 0.785)));
          const float shelf = land.shelf.v.empty() ? 0 : Sample(land.shelf, WX(x), WZ(z));
          if (u < shore * near * (0.2f + 1.8f * clump) * (1 + 0.8f * shelf)) { what = Decor::kShore; size = 0.4f + 1.5f * r * r + 1.6f * shelf * r * r * r; }
        }
        if (what >= 0) rows[j].push_back({float(x), float(z), size, wi, wj, what});
      }
  });
  for (auto& r : rows) for (auto& b : r) Stone(b.x, b.z, b.size, b.i, b.j, 210, b.what);
}

// Where woods stand and how well: from the land only, so the ground under them (WoodFloor) and the trees agree.
struct WoodRule {
  const Land& land;
  const Maps& maps;
  uint32_t seed;
  float line, cover, width, soilFrom, soilAll, thin, steepFrom, steepTo, shoreFrom, groves, byWater;
  Field hilly, depth, bare, green, damp;
  struct Here {
    float site = 0;    // could a tree live here, 0..1
    float ragged = 0;  // how far inside a stand (over 0)
    float stand = 0, gap = 0, edge = 0, high = 0, cold = 0, dry = 0, hollow = 0, rock = 0, sand = 0, live = 0, shade = 0;
  };
  WoodRule(const Json& c, uint32_t s, const Land& l, const Maps& m) : land(l), maps(m), seed(s) {
    line = float(c.Num("tree_line", 62)); cover = float(c.Num("cover", 0.42)); width = float(c.Num("stand_width", 85));
    soilFrom = float(c.Num("soil_from", 0.08)); soilAll = float(c.Num("soil_all", 0.5)); thin = float(c.Num("thin_soil", 0.85));
    steepFrom = float(c.Num("slope_from", 0.8)); steepTo = float(c.Num("slope_to", 1.2)); shoreFrom = float(c.Num("over_water", 1.8)); groves = float(c.Num("groves", 1));
    byWater = float(c.Num("by_streams", 0.8));
    if (byWater > 0 && !land.bed.v.empty()) {  // roots reach the water: trees line the streams, however open the land beside them
      damp = land.bed;
      for (float& v : damp.v) v = std::min(v, 1.0f);
      damp = Blur(damp, 7);
    }
    hilly = Blur(maps.slope, 12);
    depth = Blur(land.soil, 0.8);
    bare = green = Field(land.a);
    for (size_t i = 0; i < bare.v.size(); i++) {
      bare.v[i] = maps.share[1].v[i] + maps.share[2].v[i];
      green.v[i] = maps.share[0].v[i] + maps.share[4].v[i] + maps.share[5].v[i];
    }
    bare = Blur(bare, 1.4);
    green = Blur(green, 0.8);
  }
  // wx, wz: the world's; h: the ground there; n: its normal.
  Here At(double wx, double wz, float h, V3 n) const {
    Here r;
    const float over = h - land.water, slope = Placer_Slope(n);
    r.rock = Sample(bare, wx, wz);
    r.sand = Sample(maps.share[6], wx, wz) + 0.9f * Sample(maps.share[7], wx, wz) + 0.55f * Sample(maps.share[3], wx, wz);
    r.hollow = Sample(maps.hollow, wx, wz);
    r.shade = -n.z;  // 1: looks north
    // Roots need loose ground, or green ground at least: there is a thin soil on it.
    const float soil = std::max(Smooth(soilFrom, soilAll, Sample(depth, wx, wz)), thin * Smooth(0.35f, 0.75f, Sample(green, wx, wz)));
    const float dryLand = Smooth(shoreFrom - 0.3f, shoreFrom + 0.5f, over);
    r.high = over + 16 * Fbm(wx / 30, wz / 30, seed + 7401, 3) - 9 * r.shade - 2 * r.hollow;  // the tree line climbs in hollows and on the shaded side
    r.cold = Smooth(line * 0.72f, line, r.high);
    r.live = soil * dryLand * (1 - Smooth(0.45f, 0.85f, r.rock)) * (1 - Smooth(0.15f, 0.5f, r.sand));
    r.site = r.live * (1 - Smooth(steepFrom, steepTo, slope)) * (1 - r.cold);
    // Broad stands, more of them on the mountains' lower slopes, in hollows and on the shaded side; the flat stays more open.
    const double bx = wx + 22 * Noise(wx / 40, wz / 40, seed + 7402), bz = wz + 22 * Noise(wx / 40, wz / 40, seed + 7403);
    const float hills = Smooth(0.12f, 0.55f, Sample(hilly, wx, wz));
    r.ragged = Fbm(bx / width, bz / width, seed + 7404, 4) + (cover - 0.5f) * 1.2f + 0.36f * (hills - 0.35f) + 0.3f * r.shade * Smooth(0.1f, 0.6f, slope) +
               0.16f * std::clamp(-r.hollow / 4, -1.0f, 1.0f) - 0.2f * r.cold + 0.16f * Fbm(wx / 7, wz / 7, seed + 7405, 3);
    // Ragged at the size of a few dozen trees too; and groves of their own out in the open.
    r.ragged += 0.22f * Fbm(wx / 21, wz / 21, seed + 7413, 2);
    const float grove = Fbm(wx / 11, wz / 11, seed + 7414, 2) + 0.35f * Noise(wx / 50, wz / 50, seed + 7415);
    r.ragged = std::max(r.ragged, groves * 0.9f * (grove - 0.42f) + 0.6f * std::min(0.0f, r.ragged + 0.35f));
    if (!damp.v.empty()) {  // in rows and groups with open banks between them, thicker in one stretch than in the next
      const float near = Smooth(0.02f, 0.2f, Sample(damp, wx, wz));
      if (near > 0) r.ragged = std::max(r.ragged, byWater * near * (0.42f + 0.75f * Fbm(wx / 16, wz / 16, seed + 7416, 3) + 0.5f * Fbm(wx / 75, wz / 75, seed + 7417, 2)) - 0.3f);
    }
    r.stand = Smooth(-0.08f, 0.12f, r.ragged);
    r.gap = Smooth(0.36f, 0.52f, Fbm(wx / 13, wz / 13, seed + 7406, 2));  // clearings
    r.edge = 1 - std::fabs(2 * r.stand - 1);
    // Spruce where it is damp and shaded, pine where it is dry, high or near the sand.
    r.dry = 0.55f * Fbm(wx / 38, wz / 38, seed + 7408, 3) + 0.03f * r.hollow - 0.25f * r.shade * std::min(1.0f, slope) + 0.3f * Smooth(6, 2, over) + 0.12f * r.cold - 0.05f;
    return r;
  }
  static float Placer_Slope(V3 n) { return std::sqrt(n.x * n.x + n.z * n.z) / n.y; }
};

const Json& Woods_Settings(const Json& s) {
  static const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  const Json* found = s.Find("woods");
  return found ? *found : none;
}

void Placer::Woods() {
  const Json& c = Woods_Settings(s);
  if (!c.Flag("on", true)) return;
  const WoodRule rule(c, seed, land, maps);
  const float space = float(c.Num("spacing", 0.92)), size = float(c.Num("size", 1)), singles = float(c.Num("singles", 0.03));
  const float bushes = float(c.Num("bushes", 0.06)), under = float(c.Num("undergrowth", 0.03)), clumpSpace = float(c.Num("clump_spacing", 2.3)), fill = float(c.Num("fill", 0.3)), brink = float(c.Num("brink", 1.35)), thickets = float(c.Num("thickets", 0.5));  // fill: single trees between the clumps
  const std::vector<int> spruce = ModelsOf("spruce"), pine = ModelsOf("tallpine"), youngSpruce = ModelsOf("fir"), youngPine = ModelsOf("pine");
  const std::vector<int> spruces = ModelsOf("spruces"), pines = ModelsOf("tallpines"), mixed = ModelsOf("mixed");
  const std::vector<int> bush = ModelsOf("bush"), heath = ModelsOf("heath"), fern = ModelsOf("fern"), logs = ModelsOf("log");
  auto pick = [](const std::vector<int>& of, float r) { return of[std::min(int(of.size()) - 1, int(r * of.size()))]; };
  // Circles nothing grows in: the larger rocks; later the trees of the clumps too.
  const int rn = map.cells / 8 + 1;
  struct Circle { float x, z, r; };
  std::vector<std::vector<Circle>> taken(size_t(rn) * rn);
  auto take = [&](float x, float z, float r) { taken[size_t(std::clamp(int(z / 8), 0, rn - 1)) * rn + std::clamp(int(x / 8), 0, rn - 1)].push_back({x, z, r}); };
  auto isTaken = [&](double x, double z) {
    for (int j = std::max(0, int(z / 8) - 1); j <= std::min(rn - 1, int(z / 8) + 1); j++)
      for (int i = std::max(0, int(x / 8) - 1); i <= std::min(rn - 1, int(x / 8) + 1); i++)
        for (auto& o : taken[size_t(j) * rn + i]) if ((o.x - x) * (o.x - x) + (o.z - z) * (o.z - z) < o.r * o.r) return true;
    return false;
  };
  for (auto& r : rocks) take(r.x, r.z, r.r * 0.5f + 0.15f);
  struct Plant { DecorEntry e; Spot at; bool ok = false; };
  auto one = [](std::vector<std::vector<Plant>>* rows) {
    std::vector<Plant> all;
    for (auto& r : *rows) { for (auto& p : r) if (p.ok) all.push_back(p); std::vector<Plant>().swap(r); }
    return all;
  };
  auto keep = [&](const std::vector<Plant>& all, auto&& each) {
    std::vector<Spot> spots;
    for (size_t q = 0; q < all.size(); q++) if (all[q].ok) { spots.push_back(all[q].at); spots.back().id = int(q); }
    const std::vector<char> stays = Spread(spots, map.cells);
    for (size_t q = 0; q < spots.size(); q++) if (stays[q]) { out->entries.push_back(all[spots[q].id].e); each(out->entries.back()); }
  };

  // Inside the stands: clumps of trees in one model. The model is sheared along the slope, so that every tree stands upright on its own ground.
  {
    const float step = 1.3f;
    const int i0 = int(std::floor(map.x0 / step)), j0 = int(std::floor(map.z0 / step)), n = int(map.cells / step) + 1;
    std::vector<Plant> all(size_t(n) * n);
    Parallel(n, [&](int a, int b) {
      for (int j = a; j < b; j++)
        for (int i = 0; i < n; i++) {
          const int wi = i0 + i, wj = j0 + j;
          const double x = (wi + Ran(wi, wj, 400)) * step - map.x0, z = (wj + Ran(wi, wj, 401)) * step - map.z0;
          if (x < 4 || z < 4 || x > map.cells - 4 || z > map.cells - 4) continue;
          const V3 nrm = Normal(x, z, 1.4f);
          const WoodRule::Here h = rule.At(WX(x), WZ(z), map.Height(x, z), nrm);
          if (h.stand < 0.75f || h.site < 0.42f || h.gap > 0.35f) continue;
          Plant& t = all[size_t(j) * n + i];
          DecorEntry& e = t.e;
          e.what = Decor::kClump;
          const float dry = h.dry + 0.16f * (Ran(wi, wj, 402) - 0.5f);
          e.model = pick(dry < -0.07f ? spruces : dry > 0.09f ? pines : mixed, Ran(wi, wj, 403));
          const float well = Clamp01(0.35f + 0.65f * Smooth(0.05f, 0.35f, h.ragged)) * (1 - 0.35f * Smooth(rule.line * 0.4f, rule.line, h.high));
          const float big = size * Mix(0.72f, 1.06f, well) * (0.9f + 0.2f * Ran(wi, wj, 404)), yaw = 6.2831853f * Ran(wi, wj, 405);
          const float sx = -nrm.x / nrm.y, sz = -nrm.z / nrm.y, cy = std::cos(yaw), sy = std::sin(yaw);
          SetFrame(&e, {{cy, sx * cy + sz * sy, sy}, {0, 1, 0}, {-sy, -sx * sy + sz * cy, cy}});
          e.scale[0] = e.scale[2] = big;
          e.scale[1] = big * (0.92f + 0.22f * Ran(wi, wj, 406));
          e.pos[0] = float(x); e.pos[1] = 0; e.pos[2] = float(z);
          const Model& m = kAll[e.model];
          float least = 1e9f, most = -1e9f;
          bool good = true;
          for (int k = 0; k < m.rims && good; k++) {
            const V3 q = Place(e, {m.rim[k].x, 0, m.rim[k].z});
            const float up = map.Height(q.x, q.z) - q.y;
            least = std::min(least, up); most = std::max(most, up);
            good = Free(q.x, q.z, 0.4f) && !isTaken(q.x, q.z) && Drop(q.x, q.z, 0.7f) < brink * 0.7f && Wet(q.x, q.z) < 0.4f && map.Height(q.x, q.z) > land.water + rule.shoreFrom - 0.3f && Sample(rule.bare, WX(q.x), WZ(q.z)) < 0.6f;
          }
          if (!good || most - least > 0.6f) continue;
          e.pos[1] = std::min(0.5f * (least + most), least + 0.3f * big);  // no trunk's end over its ground
          t.at = {float(x), float(z), clumpSpace * big, Hash(wi, wj, seed + 7412), 0};
          t.ok = true;
        }
    });
    keep(all, [&](const DecorEntry& e) {
      const Model& m = kAll[e.model];
      for (int k = 0; k < m.rims; k++) { const V3 q = Place(e, {m.rim[k].x, 0, m.rim[k].z}); take(q.x, q.z, 0.62f * e.scale[0]); }
    });
  }

  const float step = 0.7f;
  const int i0 = int(std::floor(map.x0 / step)), j0 = int(std::floor(map.z0 / step)), n = int(map.cells / step) + 1;
  std::vector<std::vector<Plant>> treesOf(n), lowOf(n);  // (a list a row: most places stay empty)
  Parallel(n, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < n; i++) {
        const int wi = i0 + i, wj = j0 + j;
        const double x = (wi + Ran(wi, wj, 300)) * step - map.x0, z = (wj + Ran(wi, wj, 301)) * step - map.z0;
        if (x < 1 || z < 1 || x > map.cells - 1 || z > map.cells - 1) continue;
        const float y = map.Height(x, z);
        if (y < land.water + 1.2f) continue;
        const double wx = WX(x), wz = WZ(z);
        const V3 nrm = Normal(x, z, 1);
        const float slope = Slope(nrm);
        if (slope > rule.steepTo * 1.2f) continue;
        const WoodRule::Here h = rule.At(wx, wz, y, nrm);
        const float alone = singles * Smooth(-0.2f, 0.4f, Noise(wx / 24, wz / 24, seed + 7407)) * (1 + 7 * h.edge);
        const float want = h.site * std::max(h.stand * (1 - 0.93f * h.gap) * Mix(1, fill, Smooth(0.6f, 0.95f, h.stand)), alone);
        if (Ran(wi, wj, 302) < want) {
          // Tall inside a stand on good ground, short at the edge, near rock and near the tree line.
          const float well = Clamp01(0.3f + 0.7f * Smooth(0.02f, 0.3f, h.ragged)) * Mix(0.55f, 1, h.site) * (1 - 0.45f * Smooth(rule.line * 0.45f, rule.line, h.high));
          const float tall = size * Mix(1.05f, 2.45f, well) * (0.55f + 0.5f * std::sqrt(Ran(wi, wj, 304)));
          const bool isPine = Ran(wi, wj, 305) < Smooth(-0.12f, 0.12f, h.dry) * 0.86f + 0.07f;
          Plant& t = treesOf[j].emplace_back();
          DecorEntry& e = t.e;
          if (tall < 1.05f) e.model = pick(isPine ? youngPine : youngSpruce, Ran(wi, wj, 303));
          else e.model = isPine ? pine[tall > 1.8f ? 0 : 1] : spruce[tall > 2.0f ? 0 : tall > 1.55f ? 1 : 2];
          e.what = uint8_t(tall < 1.05f ? Decor::kSmallTree : Decor::kTree);
          const float yaw = 6.2831853f * Ran(wi, wj, 306), lean = 0.05f * Ran(wi, wj, 307), way = 6.2831853f * Ran(wi, wj, 308);
          Frame f;
          f.y = Unit(V3{lean * std::cos(way), 1, lean * std::sin(way)});
          const V3 to{std::cos(yaw), 0, std::sin(yaw)};
          f.x = Unit(to - f.y * Dot(to, f.y));
          f.z = Cross(f.x, f.y);
          SetFrame(&e, f);
          const float big = tall / kAll[e.model].hi.y;
          e.scale[0] = e.scale[2] = big * (0.9f + 0.22f * Ran(wi, wj, 309));
          e.scale[1] = big;
          e.pos[0] = float(x); e.pos[1] = 0; e.pos[2] = float(z);
          float foot = y;  // so low that no side of its stem's end is over the ground
          for (int k = 0; k < kAll[e.model].rims; k++) { const V3 q = Place(e, Of(kAll[e.model].rim[k])); foot = std::min(foot, map.Height(q.x, q.z) - std::max(0.0f, q.y)); }
          for (int k = 0; k < 4; k++) foot = std::min(foot, map.Height(x + 0.1 * (k == 0) - 0.1 * (k == 1), z + 0.1 * (k == 2) - 0.1 * (k == 3)));
          e.pos[1] = foot - 0.02f;
          t.at = {float(x), float(z), space * size * Mix(0.6f, 1.05f, Clamp01(tall / 2.2f)) * (1 + 0.5f * (1 - h.stand)), Hash(wi, wj, seed + 7409), 0};
          t.ok = Free(x, z, 0.4f) && !isTaken(x, z) && Drop(x, z, 0.6f) < brink * 0.6f && Wet(x, z) < 0.5f;
        }
        // Between and beside them.
        const float v = Ran(wi, wj, 320), dryHigh = Smooth(rule.line * 0.45f, rule.line * 0.9f, h.high) * (1 - Smooth(rule.line * 1.1f, rule.line * 1.4f, h.high));
        const float live = h.live * (1 - Smooth(0.9f, 1.25f, slope));
        const float patch = Smooth(0.0f, 0.4f, Fbm(wx / 9, wz / 9, seed + 7410, 3));
        float pBush = bushes * live * (1 - h.cold) * patch * (0.12f + 1.6f * h.edge + 0.5f * Smooth(1, 4, -h.hollow)), pHeath = bushes * live * dryHigh * patch * 1.3f;
        const float pFern = under * live * (h.edge + 0.4f * h.stand) * (1 - h.cold) * (0.3f + 0.9f * patch), pLog = under * 0.12f * live * std::max(h.edge, h.gap * h.stand) * (1 - h.cold);
        // Out in the open: thickets, several bushes thick, more of them in one part of the country than in the next; tufts in the dry patches.
        const float country = 0.5f * Fbm(wx / 95, wz / 95, seed + 7418, 2), open = thickets * live * (1 - h.stand) * (1 - h.cold) * (1 - Smooth(0.35f, 0.7f, slope));
        pBush += open * 0.42f * Smooth(0.34f, 0.62f, Fbm(wx / 12, wz / 12, seed + 7419, 3) + country);
        pHeath += open * 0.10f * Smooth(0.2f, 0.55f, Fbm(wx / 17, wz / 17, seed + 7420, 3) - country) * Smooth(0.2f, 0.7f, Sample(maps.share[4], wx, wz));
        int what = -1;
        const std::vector<int>* of = nullptr;
        if (v < pBush) what = Decor::kBush, of = &bush;
        else if (v < pBush + pHeath) what = Decor::kHeath, of = &heath;
        else if (v < pBush + pHeath + pFern) what = Decor::kFern, of = &fern;
        else if (v < pBush + pHeath + pFern + pLog && slope < 0.6f) what = Decor::kLog, of = &logs;
        if (what >= 0) {
          Plant& t = lowOf[j].emplace_back();
          DecorEntry& e = t.e;
          e.what = uint8_t(what);
          e.model = pick(*of, Ran(wi, wj, 321));
          const Model& m = kAll[e.model];
          const float big = (what == Decor::kBush ? 0.6f : what == Decor::kHeath ? 0.7f : what == Decor::kFern ? 1.3f : 0.8f) * (0.8f + 0.55f * Ran(wi, wj, 322));
          const float yaw = 6.2831853f * Ran(wi, wj, 323);
          Frame f;
          f.y = Unit(nrm * 0.8f + V3{0, 0.2f, 0});
          const V3 to{std::cos(yaw), 0, std::sin(yaw)};
          f.x = Unit(to - f.y * Dot(to, f.y));
          f.z = Cross(f.x, f.y);
          SetFrame(&e, f);
          e.scale[0] = e.scale[1] = e.scale[2] = big;
          const V3 p = V3{float(x), y, float(z)} - f.y * (m.lo.y * big);
          e.pos[0] = p.x; e.pos[1] = p.y; e.pos[2] = p.z;
          const float tallest = (m.hi.y - m.lo.y) * big;
          t.ok = Bed(&e, {0, 1, 0}, 0.06f * tallest, 0.4f * tallest) > 0.35f * tallest && Free(x, z, 0.4f) && !isTaken(x, z) && Wet(x, z) < 0.8f;
          t.at = {float(x), float(z), 0.7f * big * (m.hi.x - m.lo.x), Hash(wi, wj, seed + 7411), 0};
        }
      }
  });
  keep(one(&treesOf), [](const DecorEntry&) {});
  keep(one(&lowOf), [](const DecorEntry&) {});
}

}  // namespace

void WoodFloor(const Json& s, uint32_t seed, const Land& land, Maps* maps, Field* woods) {
  const Json& c = Woods_Settings(s);
  if (!s.Flag("on", true) || !c.Flag("on", true)) return;
  const float under = float(c.Num("floor", 0.6)), bare = float(c.Num("floor_elsewhere", 0.2));
  const WoodRule rule(c, seed, land, *maps);
  const Area a = land.a;
  const Field g = land.Ground();
  Field wood(a);
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const float dx = (g.Near(i + 2, j) - g.Near(i - 2, j)) / float(4 * a.cell), dz = (g.Near(i, j + 2) - g.Near(i, j - 2)) / float(4 * a.cell);
        const WoodRule::Here h = rule.At(a.X(i), a.Z(j), g.at(i, j), Unit({-dx, 1, -dz}));
        wood.at(i, j) = h.site * h.stand * (1 - 0.8f * h.gap) * (1 - Clamp01(20 * land.holding.at(i, j)));
      }
  });
  wood = Blur(wood, 0.8);
  if (woods) *woods = wood;
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        float &grass = maps->share[0].at(i, j), &dry = maps->share[4].at(i, j), &floor = maps->share[5].at(i, j);
        const float all = grass + dry + floor;
        if (all <= 1e-6f) continue;
        const float k = under * Smooth(0.2f, 0.7f, wood.at(i, j) + 0.18f * Fbm(a.X(i) / 5, a.Z(j) / 5, seed + 7501, 3));
        const float now = std::max(k * all, bare * floor), rest = (all - now) / std::max(1e-6f, grass + dry);
        if (grass + dry > 1e-6f) { grass *= rest; dry *= rest; floor = now; }
      }
  });
}

void PlaceDecor(const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, Decor* out) {
  if (map.heights.size() != size_t(map.cells + 1) * (map.cells + 1)) throw std::runtime_error("scenery: the map's heights are missing");
  Placer p{s, seed, land, maps, map, out, float(s.Num("held_from", 0.05)), float(s.Num("free_ring", 7)), {}, {}};
  p.Faces();
  p.Falls();
  p.Loose();
  p.Woods();
}

int CheckDecor(const Json& s, const Decor& d, const Land& land, const DecorMap& map, std::vector<std::string>* findings) {
  enum { kAir, kHeld, kWater, kNear, kOut, kDouble, kFaults };
  static const char* const names[kFaults] = {"in the air", "on held ground", "in water", "too near a start or mass point", "outside the map", "twice in one place"};
  const float held = float(s.Num("held_from", 0.05));
  auto inRiver = [&](float x, float z) { return !land.bed.v.empty() && Sample(land.bed, map.x0 + x, map.z0 + z) > 1.6f; };
  int count[kFaults] = {}, bad = 0;
  std::map<std::pair<int, int>, std::vector<int>> cells;
  for (int i = 0; i < int(d.entries.size()); i++) {
    const DecorEntry& e = d.entries[i];
    const Model& m = kAll[e.model];
    const float x = e.pos[0], z = e.pos[2];
    char where[160];
    int fault = -1;
    float how = 0;
    // Its foot: every rim point of a rock or plant has to be in the ground; of a tree every side of its stem's end, and its middle.
    const bool tree = e.what == Decor::kTree || e.what == Decor::kSmallTree;
    if (e.what == Decor::kClump)  // (every trunk: its own ground)
      for (int k = 0; k < m.rims; k++) {
        const V3 q = Place(e, Of(m.rim[k]));
        if (Sample(land.holding, map.x0 + q.x, map.z0 + q.z) > held + 0.02f) fault = kHeld;
        for (auto& p : map.points) if (std::hypot(p.first - q.x, p.second - q.z) < 5) fault = kNear;
        if (map.Height(q.x, q.z) < land.water || inRiver(q.x, q.z)) fault = kWater;
      }
    {
      how = tree ? e.pos[1] - map.Height(x, z) : -1e9f;
      for (int k = 0; k < m.rims; k++) { const V3 q = Place(e, Of(m.rim[k])); how = std::max(how, q.y - map.Height(q.x, q.z)); }
    }
    if (how > 0) fault = kAir;
    if (Sample(land.holding, map.x0 + x, map.z0 + z) > held + 0.02f && std::string(m.kind) != "face") fault = kHeld, how = Sample(land.holding, map.x0 + x, map.z0 + z);
    if (!e.wet && inRiver(x, z)) fault = kWater;
    if (!e.wet && map.Height(x, z) < land.water) fault = kWater, how = land.water - map.Height(x, z);
    for (auto& p : map.points) if (std::hypot(p.first - x, p.second - z) < 5) fault = kNear, how = float(std::hypot(p.first - x, p.second - z));
    if (x < 0 || z < 0 || x > map.cells || z > map.cells) fault = kOut;
    for (int o : cells[{int(x), int(z)}]) if (d.entries[o].model == e.model && std::hypot(d.entries[o].pos[0] - x, d.entries[o].pos[2] - z) < 0.05) fault = kDouble;
    cells[{int(x), int(z)}].push_back(i);
    if (fault < 0) continue;
    bad++;
    if (++count[fault] > 20 || !findings) continue;
    std::snprintf(where, sizeof where, "%s: entry %d, %s (%s) at %.1f, %.1f: %.2f", names[fault], i, Decor::kKinds[e.what], m.name, x, z, how);
    findings->push_back(where);
  }
  return bad;
}

bool WriteDecor(const std::string& path, const std::string& models, const std::string& trees, const Decor& d, std::string* why) {
  std::string b("MDECOR1\0", 8);
  auto put = [&](const void* p, size_t n) { b.append(static_cast<const char*>(p), n); };
  auto num = [&](uint32_t v) { put(&v, 4); };
  std::vector<int> index(std::size(kAll), -1);
  std::vector<std::string> names;
  std::map<std::string, int> byName;  // (a model may stand in the table under two kinds)
  for (size_t i = 0; i < std::size(kAll); i++)
    if (std::any_of(d.entries.begin(), d.entries.end(), [&](const DecorEntry& e) { return e.model == int(i); })) {
      auto [it, fresh] = byName.emplace(kAll[i].name, int(names.size()));
      if (fresh) names.push_back((kAll[i].ours ? trees : models) + kAll[i].name + "_prop.bp");
      index[i] = it->second;
    }
  num(1); num(uint32_t(names.size())); num(uint32_t(d.entries.size()));
  for (auto& n : names) { const uint16_t l = uint16_t(n.size()); put(&l, 2); put(n.data(), n.size()); }
  for (auto& e : d.entries) { num(uint32_t(index[e.model])); put(e.pos, 12); put(e.axis, 36); put(e.scale, 12); }
  try { WriteWhole(path, b.data(), b.size()); } catch (const std::exception& e) { return *why = e.what(), false; }
  return true;
}

void DecorateMap(const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, const std::string& mapFolder, const std::string& mapName) {
  const std::string models = s.GamePath("models", "/maps/SETONS_R/env/props/"), trees = s.GamePath("tree_models", "/maps/TX_SCENERY/env/trees/"), fault = s.Text("planted_fault", "");
  if (!s.Flag("on", true)) return;
  Decor d;
  PlaceDecor(s, seed, land, maps, map, &d);
  if (!fault.empty() && !d.entries.empty()) {  // for the check's own test
    DecorEntry& e = d.entries[d.entries.size() / 2];
    if (fault == "air") e.pos[1] += 1;
    else if (fault == "held" || fault == "near") {
      if (map.points.empty()) throw std::runtime_error("scenery: planted_fault needs a start or mass point");
      e.pos[0] = map.points[0].first + (fault == "held" ? 6 : 1); e.pos[2] = map.points[0].second; e.pos[1] = map.Height(e.pos[0], e.pos[2]) - 0.5f;
    } else if (fault == "water") {
      for (int q = 0; q < map.cells * map.cells; q++)
        if (map.heights[size_t(q)] < land.water - 2 && q % (map.cells + 1) < map.cells) { e = d.entries.back(); e.pos[0] = float(q % (map.cells + 1)); e.pos[2] = float(q / (map.cells + 1)); e.pos[1] = map.heights[size_t(q)] - 1; d.entries.push_back(e); break; }
    } else throw std::runtime_error("scenery: planted_fault is air, held, near or water");
  }
  std::string text;
  char line[200];
  int inClumps = 0;
  for (auto& e : d.entries) if (e.what == Decor::kClump) inClumps += kAll[e.model].rims;
  std::snprintf(line, sizeof line, "trees in all  %6d\n", inClumps + d.Of(Decor::kTree) + d.Of(Decor::kSmallTree)); text += line;
  for (int k = 0; k < Decor::kCount; k++) { std::snprintf(line, sizeof line, "%-13s %6d\n", Decor::kKinds[k], d.Of(k)); text += line; }
  std::map<std::string, int> by;
  for (auto& e : d.entries) by[kAll[e.model].name]++;
  for (auto& [name, n] : by) { std::snprintf(line, sizeof line, "  %-16s %6d\n", name.c_str(), n); text += line; }
  std::string shown;
  for (int k = 0; k < Decor::kCount; k++) shown += std::string(k ? ", " : "") + std::to_string(d.Of(k)) + " " + Decor::kKinds[k];
  std::printf("scenery: %zu entries, %d trees: %s\n", d.entries.size(), inClumps + d.Of(Decor::kTree) + d.Of(Decor::kSmallTree), shown.c_str());
  std::vector<std::string> findings;
  const int bad = CheckDecor(s, d, land, map, &findings);
  std::printf("scenery check: %d faults\n", bad);
  for (auto& f : findings) std::printf("  %s\n", f.c_str());
  if (bad) throw std::runtime_error("the scenery's check found " + std::to_string(bad) + " faults; nothing written");
  std::string why;
  const std::string base = mapFolder + "/" + mapName + "/" + mapName + "_decor";
  if (!WriteDecor(base + ".bin", models, trees, d, &why)) throw std::runtime_error("scenery: " + why);
  WriteWhole(base + ".txt", text.data(), text.size());
}

void DecorateAround(const Json& scenery, const Json& s, uint32_t seed, const Land& land, const Maps& maps, const DecorMap& map, int reach, const std::string& path) {
  Decor all, d;
  PlaceDecor(s, seed, land, maps, map, &all);
  const float lo = float(reach), hi = float(map.cells - reach);
  for (auto& e : all.entries)
    if (e.pos[0] < lo - 1 || e.pos[2] < lo - 1 || e.pos[0] > hi + 1 || e.pos[2] > hi + 1) d.entries.push_back(e);
  std::vector<std::string> findings;
  const int bad = CheckDecor(s, d, land, map, &findings);
  std::printf("scenery outside the map: %zu entries, %d faults\n", d.entries.size(), bad);
  for (auto& f : findings) std::printf("  %s\n", f.c_str());
  if (bad) throw std::runtime_error("the outside scenery's check found faults; nothing written");
  for (auto& e : d.entries) { e.pos[0] -= lo; e.pos[2] -= lo; }
  std::string why;
  if (!WriteDecor(path, scenery.GamePath("models", "/maps/SETONS_R/env/props/"), scenery.GamePath("tree_models", "/maps/TX_SCENERY/env/trees/"), d, &why)) throw std::runtime_error("scenery: " + why);
}

}  // namespace terrain
