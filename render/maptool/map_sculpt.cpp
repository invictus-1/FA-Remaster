// (map_sculpt.h)
#include "map_sculpt.h"

#include <algorithm>
#include <cmath>

#include "sim/terrain.h"

namespace maptool {

namespace {

// Smooth noise of -1..1, a bump about every unit.
float Noise(float x, float z, uint32_t seed) {
  const float fx = std::floor(x), fz = std::floor(z);
  auto corner = [&](int dx, int dz) {
    uint32_t h = static_cast<uint32_t>(static_cast<int>(fx) + dx) * 0x8da6b343u ^ static_cast<uint32_t>(static_cast<int>(fz) + dz) * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    h ^= h >> 15;
    const float turn = static_cast<float>(h & 0xffff) * (6.2831853f / 65536.0f);
    return std::cos(turn) * (x - fx - static_cast<float>(dx)) + std::sin(turn) * (z - fz - static_cast<float>(dz));
  };
  auto ease = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
  const float u = ease(x - fx), v = ease(z - fz);
  const float a = corner(0, 0), b = corner(1, 0), c = corner(0, 1), d = corner(1, 1);
  return std::clamp(1.4142f * (a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v), -1.0f, 1.0f);
}

}  // namespace

// (ridged: the fine crests on the large ones)
float Bumps(float x, float z, uint32_t seed, bool ridged) {
  float sum = 0, most = 0, size = 1, weight = 1;
  for (int i = 0; i < 4; ++i) {
    float n = Noise(x, z, seed + static_cast<uint32_t>(i));
    if (ridged) {
      n = (1 - std::abs(n)) * (1 - std::abs(n)) * weight;
      weight = std::clamp(n * 1.6f, 0.0f, 1.0f);
    }
    sum += n * size;
    most += size;
    size *= 0.5f;
    const float turned = 1.6f * x + 1.2f * z;  // (each size turned against the last, so that no grid shows)
    z = 1.6f * z - 1.2f * x + 17.3f;
    x = turned;
  }
  return sum / most;
}

std::vector<float> AwayFromPath(const std::vector<std::pair<float, float>>& points, float radius, float per, float off, int across, int down, int* x0, int* z0, int* x1, int* z1) {
  // the samples within the radius of a box, held to the map
  struct Box {
    int x0, z0, x1, z1;
  };
  auto box = [&](float ax, float az, float bx, float bz) {
    return Box{std::max(0, static_cast<int>(std::floor((std::min(ax, bx) - radius) * per - off))), std::max(0, static_cast<int>(std::floor((std::min(az, bz) - radius) * per - off))),
               std::min(across - 1, static_cast<int>(std::ceil((std::max(ax, bx) + radius) * per - off))), std::min(down - 1, static_cast<int>(std::ceil((std::max(az, bz) + radius) * per - off)))};
  };
  Box all{across, down, -1, -1};
  if (!points.empty()) {
    auto [ax, az] = points[0];
    float bx = ax, bz = az;
    for (const auto& [x, z] : points) ax = std::min(ax, x), az = std::min(az, z), bx = std::max(bx, x), bz = std::max(bz, z);
    all = box(ax, az, bx, bz);
  }
  *x0 = all.x0, *z0 = all.z0, *x1 = all.x1, *z1 = all.z1;
  if (all.x0 > all.x1 || all.z0 > all.z1) return *x0 = *z0 = 0, *x1 = *z1 = -1, std::vector<float>();
  const size_t row = static_cast<size_t>(all.x1 - all.x0 + 1);
  std::vector<float> out(row * static_cast<size_t>(all.z1 - all.z0 + 1), 1e18f);
  for (size_t i = 0; i < points.size(); ++i) {  // (each piece of the path over its own surroundings)
    if (i + 1 == points.size() && i > 0) break;
    const auto [ax, az] = points[i];
    const auto [bx, bz] = points[std::min(i + 1, points.size() - 1)];
    const float dx = bx - ax, dz = bz - az, length = dx * dx + dz * dz;
    const Box b = box(ax, az, bx, bz);
    for (int z = b.z0; z <= b.z1; ++z)
      for (int x = b.x0; x <= b.x1; ++x) {
        const float px = (static_cast<float>(x) + off) / per - ax, pz = (static_cast<float>(z) + off) / per - az;
        const float t = length > 0 ? std::clamp((px * dx + pz * dz) / length, 0.0f, 1.0f) : 0;
        const float ox = px - dx * t, oz = pz - dz * t;
        float& best = out[static_cast<size_t>(z - all.z0) * row + static_cast<size_t>(x - all.x0)];
        best = std::min(best, ox * ox + oz * oz);
      }
  }
  return out;
}

namespace {

// The mean over (2 r + 1) x (2 r + 1), twice (a soft round shape), the edge's value going on outside.
void Blur(std::vector<float>* picture, int w, int h, int r) {
  std::vector<float> line;
  auto along = [&](size_t from, size_t step, int n) {
    line.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) line[static_cast<size_t>(i)] = (*picture)[from + step * static_cast<size_t>(i)];
    auto at = [&](int i) { return static_cast<double>(line[static_cast<size_t>(std::clamp(i, 0, n - 1))]); };
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += at(i);
    for (int i = 0; i < n; ++i) {
      (*picture)[from + step * static_cast<size_t>(i)] = static_cast<float>(sum / (2 * r + 1));
      sum += at(i + r + 1) - at(i - r);
    }
  };
  for (int pass = 0; pass < 2; ++pass) {
    for (int z = 0; z < h; ++z) along(static_cast<size_t>(z) * static_cast<size_t>(w), 1, w);
    for (int x = 0; x < w; ++x) along(static_cast<size_t>(x), static_cast<size_t>(w), h);
  }
}

}  // namespace

const std::vector<std::string>& Sculpture::Tools() {
  static const std::vector<std::string> tools = {"raise", "lower", "smooth", "flatten", "noise", "ridges", "restore"};
  return tools;
}

bool Sculpture::Open(const moho::Vfs& vfs, const std::string& scmap, const std::string& keep, std::string* why) {
  const auto data = vfs.ReadFile(scmap);
  moho::TerrainMap map;
  if (!data) return *why = "its file cannot be read", false;
  if (!map.Load(*data, why)) return false;
  scale_ = map.heightScale();
  overlay.Begin(map.width(), map.height(), map.heightData());
  base_.assign(map.heightData(), map.heightData() + static_cast<size_t>(map.width() + 1) * static_cast<size_t>(map.height() + 1));
  // (the numbers of engine-ref/map_overlay.md: a margin of two, cut-off tops under 2000 cells are free)
  bool blocking[256] = {};
  blocking[9] = blocking[230] = true;
  walked_ = moho::WalkedVertices(map, blocking, 2, 2000);
  places_.assign(base_.size(), 0);
  if (map.hasWater)
    for (size_t i = 0; i < base_.size(); ++i)
      if (static_cast<float>(base_[i]) * scale_ <= map.waterElevation) {  // (not by height alone: X1CA_001's base is half a unit over the sea)
        const int across = map.width() + 1, x = static_cast<int>(i) % across, z = static_cast<int>(i) / across;
        for (int j = std::max(0, z - 3); j <= std::min(map.height(), z + 3); ++j)
          for (int k = std::max(0, x - 3); k <= std::min(map.width(), x + 3); ++k) places_[Index(k, j)] = 1;
      }
  water_ = places_;
  level_.assign(base_.size(), 0);
  if (const auto save = vfs.ReadFile(scmap.substr(0, scmap.rfind('.')) + "_save.lua"))
    for (const moho::MapPlace& p : moho::MapPlaces(*save)) {
      moho::ProtectAround(map, p.x, p.z, p.unit ? 6.0f : 2.0f, &walked_);
      if (p.unit || p.type == "Mass" || p.type == "Hydrocarbon") {
        moho::ProtectAround(map, p.x, p.z, p.unit ? 6.0f : 4.0f, &places_);
        moho::ProtectAround(map, p.x, p.z, p.unit ? 6.0f : 4.0f, &level_);
      }
    }
  for (const moho::TerrainMap::MapProp& p : map.props) moho::ProtectAround(map, p.position.x, p.position.z, 1, &walked_);
  Protect(keep);
  return true;
}

void Sculpture::Protect(const std::string& keep) {
  keep_ = keep;
  std::vector<uint8_t>& kept = overlay.protectedVertices;
  kept = keep == "walked" ? walked_ : keep == "places" ? places_ : keep == "water" ? water_ : std::vector<uint8_t>(base_.size(), 0);
  // the distance to it: there and back over the map, each vertex from its neighbours
  const int w = overlay.width(), h = overlay.height();
  away_.assign(base_.size(), 1e6f);
  for (size_t i = 0; i < kept.size(); ++i)
    if (kept[i]) away_[i] = 0;
  auto from = [&](int x, int z, int dx, int dz, float step) {
    if (x + dx < 0 || z + dz < 0 || x + dx > w || z + dz > h) return;
    away_[Index(x, z)] = std::min(away_[Index(x, z)], away_[Index(x + dx, z + dz)] + step);
  };
  for (int back = 0; back < 2; ++back)
    for (int j = 0; j <= h; ++j)
      for (int i = 0; i <= w; ++i) {
        const int x = back ? w - i : i, z = back ? h - j : j, s = back ? 1 : -1;
        from(x, z, s, 0, 1);
        from(x, z, 0, s, 1);
        from(x, z, s, s, 1.4142f);
        from(x, z, -s, s, 1.4142f);
      }
}

bool Sculpture::Keeps(const std::string& keep, float x, float z) const {
  if (x < 0 || z < 0 || x > static_cast<float>(overlay.width()) || z > static_cast<float>(overlay.height())) return false;
  const size_t at = Index(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(z)));
  return keep == "walked" ? walked_[at] != 0 : keep == "places" && level_[at] != 0;
}

float Sculpture::KeptShare() const {
  size_t n = 0;
  for (const uint8_t v : overlay.protectedVertices) n += v != 0;
  return base_.empty() ? 0 : static_cast<float>(n) / static_cast<float>(base_.size());
}

Sculpture::Patch Sculpture::Apply(const Stroke& s) {
  Patch patch;
  Rect& r = patch.rect;
  const std::vector<float> near = AwayFromPath(s.points, s.radius, 1, 0, overlay.width() + 1, overlay.height() + 1, &r.x0, &r.z0, &r.x1, &r.z1);
  if (r.Empty()) return patch;

  // smooth: the ground around it, averaged (as it is before the stroke)
  std::vector<float> mean;
  Rect wide;
  if (s.tool == "smooth") {
    const int look = std::clamp(static_cast<int>(std::lround(s.grain / 2)), 1, 64);
    wide = {std::max(0, r.x0 - 2 * look), std::max(0, r.z0 - 2 * look), std::min(overlay.width(), r.x1 + 2 * look), std::min(overlay.height(), r.z1 + 2 * look)};
    const std::vector<uint16_t> now = Heights(wide, true);
    mean.assign(now.begin(), now.end());
    Blur(&mean, wide.Across(), wide.z1 - wide.z0 + 1, look);
  }

  patch.before.reserve(static_cast<size_t>(r.Across()) * static_cast<size_t>(r.z1 - r.z0 + 1));
  size_t i = 0;
  for (int z = r.z0; z <= r.z1; ++z)
    for (int x = r.x0; x <= r.x1; ++x, ++i) {
      const int was = overlay.Difference(x, z);
      patch.before.push_back(static_cast<int16_t>(was));
      const float px = static_cast<float>(x), pz = static_cast<float>(z);
      const float out = std::sqrt(near[i]) / s.radius;
      if (out < 1) {
        float share = std::clamp((1 - out) / std::max(1 - s.hardness, 0.001f), 0.0f, 1.0f);
        share *= share * (3 - 2 * share);
        const float away = away_[Index(x, z)];
        if (away <= 0) ++patch.refused;
        if (s.edge > 0 && away < s.edge) share *= away / s.edge * (away / s.edge) * (3 - 2 * away / s.edge);
        const float here = static_cast<float>(base_[Index(x, z)] + was);
        float change = 0;  // raw samples
        if (s.tool == "raise") change = s.amount / scale_ * share;
        else if (s.tool == "lower") change = -s.amount / scale_ * share;
        else if (s.tool == "noise" || s.tool == "ridges") change = s.amount / scale_ * share * Bumps(px / s.grain, pz / s.grain, static_cast<uint32_t>(s.seed) * 16, s.tool == "ridges");
        else if (s.tool == "smooth") change = (mean[static_cast<size_t>(z - wide.z0) * static_cast<size_t>(wide.Across()) + static_cast<size_t>(x - wide.x0)] - here) * share * s.share;
        else if (s.tool == "flatten") change = (s.height / scale_ - here) * share * s.share;
        else if (s.tool == "restore") change = static_cast<float>(-was) * share * s.share;
        const int wanted = was + static_cast<int>(std::lround(change));
        if (wanted != was && overlay.Change(x, z, wanted)) {
          const int did = overlay.Difference(x, z) - was;
          patch.changed += did != 0;
          patch.up = std::max(patch.up, static_cast<float>(did) * scale_);
          patch.down = std::max(patch.down, static_cast<float>(-did) * scale_);
        }
      }
      patch.after.push_back(static_cast<int16_t>(overlay.Difference(x, z)));
    }
  return patch;
}

void Sculpture::Put(const Patch& patch, bool after) {
  // (what was done is undone even where the ground has been protected since)
  std::vector<uint8_t> kept;
  kept.swap(overlay.protectedVertices);
  size_t i = 0;
  for (int z = patch.rect.z0; z <= patch.rect.z1; ++z)
    for (int x = patch.rect.x0; x <= patch.rect.x1; ++x, ++i) overlay.Change(x, z, after ? patch.after[i] : patch.before[i]);
  kept.swap(overlay.protectedVertices);
}

std::vector<uint16_t> Sculpture::Heights(const Rect& r, bool ours) const {
  std::vector<uint16_t> out;
  if (r.Empty()) return out;
  out.reserve(static_cast<size_t>(r.Across()) * static_cast<size_t>(r.z1 - r.z0 + 1));
  for (int z = r.z0; z <= r.z1; ++z)
    for (int x = r.x0; x <= r.x1; ++x) out.push_back(static_cast<uint16_t>(base_[Index(x, z)] + (ours ? overlay.Difference(x, z) : 0)));
  return out;
}

Sculpture::Rect Sculpture::Changed() const {
  Rect r{overlay.width() + 1, overlay.height() + 1, -1, -1};
  for (int z = 0; z <= overlay.height(); ++z)
    for (int x = 0; x <= overlay.width(); ++x)
      if (overlay.Difference(x, z)) r = {std::min(r.x0, x), std::min(r.z0, z), std::max(r.x1, x), std::max(r.z1, z)};
  return r;
}

}  // namespace maptool
