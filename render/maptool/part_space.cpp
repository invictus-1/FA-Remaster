// (part_space.h)
#include "part_space.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>

namespace maptool {

using render::Vec3;

static Vec3 Least(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
static Vec3 Most(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

Vec3 NearestOf(Vec3 p, Vec3 a, Vec3 ab, Vec3 ac) {
  const Vec3 ap = p - a;
  const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
  if (d1 <= 0 && d2 <= 0) return a;
  const Vec3 bp = ap - ab;
  const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
  if (d3 >= 0 && d4 <= d3) return a + ab;
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / std::max(d1 - d3, 1e-20f));
  const Vec3 cp = ap - ac;
  const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
  if (d6 >= 0 && d5 <= d6) return a + ac;
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / std::max(d2 - d6, 1e-20f));
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return a + ab + (ac - ab) * ((d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1e-20f));
  const float all = 1 / std::max(va + vb + vc, 1e-20f);
  return a + ab * (vb * all) + ac * (vc * all);
}

bool PartSpace::Cell(Vec3 p, int c[3]) const {
  const Vec3 q = (p - low_) * (1 / cell_);
  c[0] = static_cast<int>(std::floor(q.x)), c[1] = static_cast<int>(std::floor(q.y)), c[2] = static_cast<int>(std::floor(q.z));
  return In(c[0], c[1], c[2]);
}

bool PartSpace::Holds(Vec3 low, Vec3 high) const {
  const Vec3 end = low_ + Vec3{static_cast<float>(n_[0]), static_cast<float>(n_[1]), static_cast<float>(n_[2])} * cell_;
  return low.x >= low_.x && low.y >= low_.y && low.z >= low_.z && high.x <= end.x && high.y <= end.y && high.z <= end.z;
}

float PartSpace::Away(Vec3 p) const {
  const Vec3 q = (p - low_) * (1 / cell_) - Vec3{0.5f, 0.5f, 0.5f};
  if (q.x < -1 || q.y < -1 || q.z < -1 || q.x > static_cast<float>(n_[0]) || q.y > static_cast<float>(n_[1]) || q.z > static_cast<float>(n_[2])) return 1e9f;
  const int x = std::clamp(static_cast<int>(std::floor(q.x)), 0, n_[0] - 2), y = std::clamp(static_cast<int>(std::floor(q.y)), 0, n_[1] - 2), z = std::clamp(static_cast<int>(std::floor(q.z)), 0, n_[2] - 2);
  const float u = std::clamp(q.x - static_cast<float>(x), 0.0f, 1.0f), v = std::clamp(q.y - static_cast<float>(y), 0.0f, 1.0f), w = std::clamp(q.z - static_cast<float>(z), 0.0f, 1.0f);
  float all = 0;
  for (int k = 0; k < 8; ++k) all += away_[At(x + (k & 1), y + (k >> 1 & 1), z + (k >> 2))] * (k & 1 ? u : 1 - u) * (k & 2 ? v : 1 - v) * (k & 4 ? w : 1 - w);
  return all;
}

Vec3 PartSpace::Out(Vec3 p) const {
  const float h = cell_ * 0.75f;
  const Vec3 g{Away(p + Vec3{h, 0, 0}) - Away(p - Vec3{h, 0, 0}), Away(p + Vec3{0, h, 0}) - Away(p - Vec3{0, h, 0}), Away(p + Vec3{0, 0, h}) - Away(p - Vec3{0, 0, h})};
  return Length(g) < 1e-9f ? Vec3{0, 1, 0} : Normalize(g);
}

// From cell to cell, where it is not known yet.
void PartSpace::Spread(int by, float from) {
  auto each = [by](int n, auto&& go) {
    for (int i = 0; i < n; ++i) go(by > 0 ? i : n - 1 - i);
  };
  each(n_[2], [&](int z) {
    each(n_[1], [&](int y) {
      each(n_[0], [&](int x) {
        float& now = away_[At(x, y, z)];
        if (now < from) return;
        for (int k = 0; k < 13; ++k) {  // (the thirteen neighbours gone through before it)
          const int dx = k % 3 - 1, dy = k / 3 % 3 - 1, dz = k / 9 - 1;
          if (In(x + dx * by, y + dy * by, z + dz * by)) now = std::min(now, away_[At(x + dx * by, y + dy * by, z + dz * by)] + cell_ * std::sqrt(static_cast<float>(dx * dx + dy * dy + dz * dz)));
        }
      });
    });
  });
}

PartSpace::PartSpace(const render::UnitSurface& s, float scale, Vec3 low, Vec3 high, float cell, const PartSpace* whole, const std::function<bool(int)>& takes) : low_(low), cell_(cell) {
  const Vec3 box = (high - low) * (1 / cell);
  n_[0] = std::clamp(static_cast<int>(std::ceil(box.x)), 3, 200), n_[1] = std::clamp(static_cast<int>(std::ceil(box.y)), 3, 200), n_[2] = std::clamp(static_cast<int>(std::ceil(box.z)), 3, 200);
  const size_t all = static_cast<size_t>(n_[0]) * static_cast<size_t>(n_[1]) * static_cast<size_t>(n_[2]);
  const float band = cell * 2.1f, touched = cell * 0.56f, hair = cell * 1e-3f;
  away_.assign(all, 1e9f);
  outside_.assign(all, 0);
  std::vector<int8_t> side(all, 1);
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    if (!takes(s.bones[s.corners[i]])) continue;
    const Vec3 a = s.points[s.corners[i]] * scale, ab = s.points[s.corners[i + 1]] * scale - a, ac = s.points[s.corners[i + 2]] * scale - a;
    Vec3 normal = Cross(ab, ac);
    const float area = Length(normal);
    if (area < 1e-14f) continue;
    normal = normal * (1 / area);
    if (Dot(normal, s.normals[s.corners[i]] + s.normals[s.corners[i + 1]] + s.normals[s.corners[i + 2]]) < 0) normal = normal * -1.0f;
    const Vec3 lo = (Least(a, Least(a + ab, a + ac)) - low) * (1 / cell), hi = (Most(a, Most(a + ab, a + ac)) - low) * (1 / cell);
    const int x0 = static_cast<int>(std::max(std::floor(lo.x - 2.1f), 0.0f)), x1 = std::min(static_cast<int>(hi.x + 2.1f), n_[0] - 1);
    const int y0 = static_cast<int>(std::max(std::floor(lo.y - 2.1f), 0.0f)), y1 = std::min(static_cast<int>(hi.y + 2.1f), n_[1] - 1);
    const int z0 = static_cast<int>(std::max(std::floor(lo.z - 2.1f), 0.0f)), z1 = std::min(static_cast<int>(hi.z + 2.1f), n_[2] - 1);
    if (hi.x < -2.1f || hi.y < -2.1f || hi.z < -2.1f) continue;
    for (int z = z0; z <= z1; ++z)
      for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
          const Vec3 p = Middle(x, y, z);
          const float over = Dot(p - a, normal);
          float& now = away_[At(x, y, z)];
          if (std::fabs(over) > std::min(band, now + hair)) continue;
          const float off = Length(p - NearestOf(p, a, ab, ac));
          if (off > band || off > now + hair) continue;
          // (as near to two of them, at an edge: the one it lies over decides the side)
          if (off < now - hair || std::fabs(over) > off * 0.7f) side[At(x, y, z)] = over >= 0 ? 1 : -1;
          now = std::min(now, off);
        }
  }
  std::vector<std::array<int, 3>> next;
  auto reach = [&](int x, int y, int z) {
    if (!In(x, y, z) || outside_[At(x, y, z)] || away_[At(x, y, z)] <= touched) return;
    outside_[At(x, y, z)] = 1, next.push_back({x, y, z});
  };
  for (int z = 0; z < n_[2]; ++z)
    for (int y = 0; y < n_[1]; ++y)
      for (int x = 0; x < n_[0]; ++x) {
        int c[3];
        const bool rim = x == 0 || y == 0 || z == 0 || x == n_[0] - 1 || y == n_[1] - 1 || z == n_[2] - 1;
        if (whole ? !whole->Cell(Middle(x, y, z), c) || whole->outside_[whole->At(c[0], c[1], c[2])] : rim) reach(x, y, z);
      }
  while (!next.empty()) {
    const auto [x, y, z] = next.back();
    next.pop_back();
    reach(x - 1, y, z), reach(x + 1, y, z), reach(x, y - 1, z), reach(x, y + 1, z), reach(x, y, z - 1), reach(x, y, z + 1);
  }
  Spread(1, band), Spread(-1, band);
  for (int z = 0; z < n_[2]; ++z)
    for (int y = 0; y < n_[1]; ++y)
      for (int x = 0; x < n_[0]; ++x) {
        const size_t at = At(x, y, z);
        if (outside_[at]) continue;
        bool open = false;  // (touched by the surface, with the outside beside it)
        if (std::fabs(away_[at]) <= touched)
          for (int k = 0; k < 27 && !open; ++k) {
            const int px = x + k % 3 - 1, py = y + k / 3 % 3 - 1, pz = z + k / 9 - 1;
            open = In(px, py, pz) && outside_[At(px, py, pz)];
          }
        if (!open || side[at] < 0) away_[at] = -away_[at];
      }
}

std::vector<Vec3> PartSpace::Way(Vec3 a, Vec3 b, float thick) const {
  auto free = [&](Vec3 p, int c[3]) {  // (the nearest free cell)
    if (!Cell(p, c)) return false;
    if (outside_[At(c[0], c[1], c[2])]) return true;
    float best = 1e9f;
    int found[3] = {};
    for (int z = std::max(c[2] - 4, 0); z <= std::min(c[2] + 4, n_[2] - 1); ++z)
      for (int y = std::max(c[1] - 4, 0); y <= std::min(c[1] + 4, n_[1] - 1); ++y)
        for (int x = std::max(c[0] - 4, 0); x <= std::min(c[0] + 4, n_[0] - 1); ++x)
          if (const float off = Length(Middle(x, y, z) - p); outside_[At(x, y, z)] && off < best) best = off, found[0] = x, found[1] = y, found[2] = z;
    std::copy(found, found + 3, c);
    return best < 1e9f;
  };
  int from[3], to[3];
  if (!free(a, from) || !free(b, to)) return {};
  struct Open {
    float guess;
    uint32_t at;
    bool operator<(const Open& o) const { return guess > o.guess; }
  };
  const Vec3 goal = Middle(to[0], to[1], to[2]);
  std::vector<float> cost(away_.size(), 1e30f);
  std::vector<uint8_t> by(away_.size(), 255);
  std::priority_queue<Open> open;
  const uint32_t start = static_cast<uint32_t>(At(from[0], from[1], from[2])), end = static_cast<uint32_t>(At(to[0], to[1], to[2]));
  cost[start] = 0;
  open.push({Length(Middle(from[0], from[1], from[2]) - goal), start});
  while (!open.empty()) {
    const Open top = open.top();
    open.pop();
    if (top.at == end) break;
    const int x = static_cast<int>(top.at) % n_[0], y = static_cast<int>(top.at) / n_[0] % n_[1], z = static_cast<int>(top.at) / n_[0] / n_[1];
    if (top.guess > cost[top.at] + Length(Middle(x, y, z) - goal) + cell_ * 0.01f) continue;
    for (int k = 0; k < 27; ++k) {
      const int dx = k % 3 - 1, dy = k / 3 % 3 - 1, dz = k / 9 - 1;
      if (k == 13 || !In(x + dx, y + dy, z + dz)) continue;
      const size_t next = At(x + dx, y + dy, z + dz);
      if (!outside_[next]) continue;
      const float tight = std::clamp(1.2f - away_[next] / std::max(thick, 1e-6f), 0.0f, 1.0f);
      const float now = cost[top.at] + cell_ * std::sqrt(static_cast<float>(dx * dx + dy * dy + dz * dz)) * (1 + 3 * tight);
      if (now >= cost[next] - cell_ * 1e-4f) continue;
      cost[next] = now, by[next] = static_cast<uint8_t>(k);
      open.push({now + Length(Middle(x + dx, y + dy, z + dz) - goal), static_cast<uint32_t>(next)});
    }
  }
  if (cost[end] > 1e29f) return {};
  std::vector<Vec3> way = {b};
  for (int c[3] = {to[0], to[1], to[2]};;) {
    const size_t at = At(c[0], c[1], c[2]);
    way.push_back(Middle(c[0], c[1], c[2]));
    if (at == start) break;
    c[0] -= by[at] % 3 - 1, c[1] -= by[at] / 3 % 3 - 1, c[2] -= by[at] / 9 - 1;
  }
  way.push_back(a);
  std::reverse(way.begin(), way.end());
  return way;
}

}  // namespace maptool
