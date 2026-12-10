// (unit_faces.h)
#include "unit_faces.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

#include "../jobs.h"

namespace maptool {

using render::Vec3;

static float Side(FlatPoint a, FlatPoint b, FlatPoint c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

float AreaOf(const std::vector<FlatPoint>& p) {
  float twice = 0;
  for (size_t i = 0; i < p.size(); ++i) twice += p[i][0] * p[(i + 1) % p.size()][1] - p[i][1] * p[(i + 1) % p.size()][0];
  return twice * 0.5f;
}

static bool Within(const std::vector<FlatPoint>& p, float x, float y) {
  bool in = false;
  for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
    if ((p[i][1] > y) != (p[j][1] > y) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) in = !in;
  return in;
}

// The corners that make no difference away, the least first.
static void Simplify(std::vector<FlatPoint>* p, float slack) {
  while (p->size() > 3) {
    size_t least = 0;
    float by = 1e30f;
    for (size_t i = 0; i < p->size(); ++i) {
      const FlatPoint a = (*p)[(i + p->size() - 1) % p->size()], b = (*p)[i], c = (*p)[(i + 1) % p->size()];
      const float off = std::fabs(Side(a, b, c)) / std::max(std::hypot(c[0] - a[0], c[1] - a[1]), 1e-9f);
      if (off < by) by = off, least = i;
    }
    if (by > slack) return;
    p->erase(p->begin() + static_cast<ptrdiff_t>(least));
  }
}

UnitFaces::UnitFaces(const render::UnitSurface& s, float scale, float extent, float bend) : scale_(scale), extent_(extent) {
  const float facing = bend > 0 ? std::cos(bend * 0.017453293f) : 0.9995f, off = bend > 0 ? 1e30f : extent * 0.0006f;
  // its points welded, each bone for itself
  std::map<std::array<int64_t, 4>, uint32_t> known;
  std::vector<Vec3> at;
  std::vector<uint32_t> of(s.points.size());
  const float cell = extent * 2e-5f;
  for (size_t i = 0; i < s.points.size(); ++i) {
    const Vec3 p = s.points[i] * scale;
    const auto [where, fresh] = known.try_emplace({std::llround(p.x / cell), std::llround(p.y / cell), std::llround(p.z / cell), s.bones[i]}, static_cast<uint32_t>(at.size()));
    if (fresh) at.push_back(p);
    of[i] = where->second;
  }
  struct Triangle {
    std::array<uint32_t, 3> c;
    Vec3 normal;
    float area;
    int bone;
    bool done;
    uint32_t number;
  };
  std::vector<Triangle> all;
  of_.assign(s.corners.size() / 3, -1);
  std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> beside;  // an edge's triangles
  std::map<std::array<uint32_t, 3>, bool> twice;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    Triangle t = {{of[s.corners[i]], of[s.corners[i + 1]], of[s.corners[i + 2]]}, {}, 0, s.bones[s.corners[i]], false, static_cast<uint32_t>(i / 3)};
    std::array<uint32_t, 3> sorted = t.c;
    std::sort(sorted.begin(), sorted.end());
    if (sorted[0] == sorted[1] || sorted[1] == sorted[2] || !twice.try_emplace(sorted, true).second) continue;
    Vec3 n = Cross(at[t.c[1]] - at[t.c[0]], at[t.c[2]] - at[t.c[0]]);
    if (Dot(n, s.normals[s.corners[i]] + s.normals[s.corners[i + 1]] + s.normals[s.corners[i + 2]]) < 0) n = n * -1.0f, std::swap(t.c[1], t.c[2]);
    t.area = Length(n) * 0.5f;
    if (t.area < extent * extent * 1e-11f) continue;
    t.normal = Normalize(n);
    for (size_t k = 0; k < 3; ++k) beside[std::minmax(t.c[k], t.c[(k + 1) % 3])].push_back(static_cast<uint32_t>(all.size()));
    all.push_back(t);
  }
  std::vector<uint32_t> order(all.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<uint32_t>(i);
  std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return all[a].area > all[b].area; });
  for (uint32_t first : order) {
    if (all[first].done) continue;
    const Vec3 n = all[first].normal;
    const float plane = Dot(n, at[all[first].c[0]]);
    std::vector<uint32_t> group = {first};
    all[first].done = true;
    UnitFace face;
    for (size_t g = 0; g < group.size(); ++g) {
      const Triangle& t = all[group[g]];
      face.area += t.area;
      for (size_t k = 0; k < 3; ++k)
        for (uint32_t o : beside[std::minmax(t.c[k], t.c[(k + 1) % 3])]) {
          Triangle& other = all[o];
          if (other.done || Dot(other.normal, n) < facing || std::any_of(other.c.begin(), other.c.end(), [&](uint32_t c) { return std::fabs(Dot(n, at[c]) - plane) > off; })) continue;
          other.done = true, group.push_back(o);
        }
    }
    if (face.area < extent * extent * 1e-6f) continue;
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (uint32_t g : group)
      for (size_t k = 0; k < 3; ++k) ++edges[{all[g].c[k], all[g].c[(k + 1) % 3]}];
    std::multimap<uint32_t, uint32_t> rim;
    for (const auto& [e, count] : edges)
      if (!edges.contains({e.second, e.first})) rim.insert(e);
    const std::multimap<uint32_t, uint32_t> every = rim;
    std::vector<uint32_t> outer;
    float longest = 0;
    size_t loops = 0;
    while (!rim.empty()) {
      const uint32_t begin = rim.begin()->first;
      uint32_t now = begin;
      std::vector<uint32_t> loop;
      float length = 0;
      for (auto e = rim.begin(); e != rim.end(); e = rim.find(now)) {
        loop.push_back(now), length += Length(at[e->second] - at[now]), now = e->second;
        rim.erase(e);
        if (now == begin) break;
      }
      ++loops;
      if (now == begin && length > longest) longest = length, outer = loop;
    }
    if (outer.size() < 3) continue;
    Vec3 facing_ = n;
    if (bend > 0) {  // (a ridge across the unit's middle lies level, not as its one slope does)
      Vec3 sum{};
      float left = 1e30f, right = -1e30f;
      for (uint32_t g : group) sum = sum + all[g].normal * all[g].area;
      for (uint32_t i : outer) left = std::min(left, at[i].x), right = std::max(right, at[i].x);
      if (std::fabs(left + right) < extent * 0.01f && right > extent * 0.01f && std::fabs(sum.x) < face.area * 0.03f) facing_ = Normalize(Vec3{0, sum.y, sum.z});
    }
    face.holes = loops > 1, face.bone = all[first].bone, face.normal = facing_;
    SurfaceAxes(facing_, 0, &face.across, &face.up);
    const Vec3 from = at[outer[0]];
    FlatPoint low = {1e30f, 1e30f}, high = {-1e30f, -1e30f};
    for (uint32_t i : outer) {
      const FlatPoint p = {Dot(at[i] - from, face.across), Dot(at[i] - from, face.up)};
      face.outline.push_back(p);
      low = {std::min(low[0], p[0]), std::min(low[1], p[1])}, high = {std::max(high[0], p[0]), std::max(high[1], p[1])};
    }
    face.wide = high[0] - low[0], face.high = high[1] - low[1];
    const FlatPoint m = {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f};
    for (FlatPoint& p : face.outline) p = {p[0] - m[0], p[1] - m[1]};
    face.middle = from + face.across * m[0] + face.up * m[1];
    for (const auto& [a, b] : every) {
      auto flat = [&](uint32_t i) { return FlatPoint{Dot(at[i] - face.middle, face.across), Dot(at[i] - face.middle, face.up)}; };
      face.rims.emplace_back(flat(a), flat(b));
    }
    Simplify(&face.outline, std::max(face.wide, face.high) * 0.004f);
    if (AreaOf(face.outline) <= 0) continue;
    for (uint32_t g : group) of_[all[g].number] = static_cast<int>(faces_.size());
    faces_.push_back(std::move(face));
  }
}

static Vec3 Closest(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
  const Vec3 ab = b - a, ac = c - a, n = Cross(ab, ac), ap = p - a;
  const float area = std::max(Dot(n, n), 1e-30f), v = Dot(Cross(ap, ac), n) / area, w = Dot(Cross(ab, ap), n) / area;
  if (v >= 0 && w >= 0 && v + w <= 1) return a + ab * v + ac * w;
  Vec3 best;
  float nearest = 1e30f;
  for (const auto& [x, y] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
    const Vec3 q = x + (y - x) * std::clamp(Dot(p - x, y - x) / std::max(Dot(y - x, y - x), 1e-30f), 0.0f, 1.0f);
    if (const float d = Dot(q - p, q - p); d < nearest) nearest = d, best = q;
  }
  return best;
}

// Where a face's rim is an edge one sees: another surface close by stands at 40 degrees or more to it (a bevel's far side counts, the next facet of a round body does not).
void UnitFaces::FindEdges(const render::UnitSurface& s) {
  const float reach = extent_ * 0.005f, cell = reach * 3;
  auto key = [](int64_t x, int64_t y, int64_t z) { return (x + 4096) << 40 | (y + 4096) << 20 | (z + 4096); };
  auto in = [cell](float v) { return static_cast<int64_t>(std::floor(v / cell)); };
  std::unordered_map<int64_t, std::vector<uint32_t>> grid;
  auto corner = [&](uint32_t t, size_t k) { return s.points[s.corners[t * 3 + k]] * scale_; };
  std::vector<Vec3> normals(s.corners.size() / 3);
  for (uint32_t t = 0; t < normals.size(); ++t) {
    const Vec3 a = corner(t, 0), b = corner(t, 1), c = corner(t, 2);
    Vec3 n = Cross(b - a, c - a);
    if (Length(n) < extent_ * extent_ * 1e-9f) continue;
    n = Normalize(n);
    normals[t] = Dot(n, s.normals[s.corners[t * 3]] + s.normals[s.corners[t * 3 + 1]] + s.normals[s.corners[t * 3 + 2]]) < 0 ? n * -1.0f : n;
    for (int64_t x = in(std::min({a.x, b.x, c.x})); x <= in(std::max({a.x, b.x, c.x})); ++x)
      for (int64_t y = in(std::min({a.y, b.y, c.y})); y <= in(std::max({a.y, b.y, c.y})); ++y)
        for (int64_t z = in(std::min({a.z, b.z, c.z})); z <= in(std::max({a.z, b.z, c.z})); ++z) {
          const Vec3 m = Vec3{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f} * cell;
          if (std::fabs(Dot(m - a, n)) < cell * 0.9f && Length(Closest(m, a, b, c) - m) < cell * 0.9f) grid[key(x, y, z)].push_back(t);
        }
  }
  render::Jobs::Shared().Run(static_cast<int>(faces_.size()), [&](int number) {
    UnitFace& f = faces_[static_cast<size_t>(number)];
    f.edges.clear();
    for (const auto& [a, b] : f.rims) {
      const float length = std::hypot(b[0] - a[0], b[1] - a[1]);
      const int parts = static_cast<int>(std::clamp(length / (reach * 4), 1.0f, 12.0f));
      for (int i = 0, last = 0; i < parts; ++i) {  // (last: 1 stands out, 2 rises, 0 neither)
        auto along = [&](float t) { return FlatPoint{a[0] + (b[0] - a[0]) * t / static_cast<float>(parts), a[1] + (b[1] - a[1]) * t / static_cast<float>(parts)}; };
        const Vec3 p = f.Place(along(static_cast<float>(i) + 0.5f));
        int kind = 0;
        for (int64_t x = in(p.x - reach); x <= in(p.x + reach); ++x)
          for (int64_t y = in(p.y - reach); y <= in(p.y + reach); ++y)
            for (int64_t z = in(p.z - reach); z <= in(p.z + reach); ++z) {
              const auto there = grid.find(key(x, y, z));
              if (there == grid.end() || kind == 2) continue;
              for (uint32_t t : there->second) {
                if (Dot(normals[t], f.normal) > 0.766f || s.bones[s.corners[t * 3]] != f.bone) continue;
                const Vec3 c0 = corner(t, 0), c1 = corner(t, 1), c2 = corner(t, 2);
                if (Length(Closest(p, c0, c1, c2) - p) > reach) continue;
                const float most = std::max({Dot(c0 - p, f.normal), Dot(c1 - p, f.normal), Dot(c2 - p, f.normal)});
                kind = std::max(kind, most > reach * 0.6f ? 2 : 1);
              }
            }
        if (kind && kind == last) f.edges.back().b = along(static_cast<float>(i) + 1);
        else if (kind) f.edges.push_back({along(static_cast<float>(i)), along(static_cast<float>(i) + 1), kind == 1});
        last = kind;
      }
    }
  });
}

int UnitFaces::Nearest(const render::UnitSurface& s, const PaintPoint& p) const {
  int best = -1;
  float nearest = 1e30f;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const int on = of_[i / 3];
    if (on < 0 || s.bones[s.corners[i]] != p.bone || Dot(faces_[static_cast<size_t>(on)].normal, p.normal) < 0.2f) continue;
    if (const float d = Length(Closest(p.at, s.points[s.corners[i]], s.points[s.corners[i + 1]], s.points[s.corners[i + 2]]) - p.at); d < nearest) nearest = d, best = on;
  }
  return nearest * scale_ < extent_ * 0.01f ? best : -1;
}

int UnitFaces::At(const PaintPoint& p) const {
  int best = -1;
  float nearest = extent_ * 0.004f;
  for (size_t i = 0; i < faces_.size(); ++i) {
    const UnitFace& f = faces_[i];
    const Vec3 v = p.at * scale_ - f.middle;
    const float off = std::fabs(Dot(v, f.normal));
    if (f.bone == p.bone && off < nearest && Dot(f.normal, p.normal) > 0.7f && Within(f.outline, Dot(v, f.across), Dot(v, f.up))) nearest = off, best = static_cast<int>(i);
  }
  return best;
}

std::vector<int> UnitFaces::Alike(int face) const {
  const UnitFace& a = faces_[static_cast<size_t>(face)];
  std::vector<int> out = {face};
  const float size = std::max(a.wide, a.high);
  for (size_t i = 0; i < faces_.size(); ++i) {
    const UnitFace& b = faces_[i];
    if (static_cast<int>(i) != face && std::fabs(a.area - b.area) < a.area * 0.05f && std::fabs(a.wide - b.wide) < size * 0.04f && std::fabs(a.high - b.high) < size * 0.04f && std::fabs(a.middle.y - b.middle.y) < extent_ * 0.02f &&
        std::fabs(a.normal.y - b.normal.y) < 0.04f)
      out.push_back(static_cast<int>(i));
  }
  return out;
}

PaintPoint UnitFaces::Moved(const PaintPoint& point, int from, int to) const {
  const UnitFace &a = faces_[static_cast<size_t>(from)], &b = faces_[static_cast<size_t>(to)];
  float fit = 1e30f, sx = 1, sy = 1;
  for (const FlatPoint way : {FlatPoint{1, 1}, FlatPoint{-1, 1}, FlatPoint{-1, -1}, FlatPoint{1, -1}}) {
    float off = 0;
    for (const FlatPoint& p : a.outline) {
      float nearest = 1e30f;
      for (const FlatPoint& q : b.outline) nearest = std::min(nearest, std::hypot(q[0] - p[0] * way[0], q[1] - p[1] * way[1]));
      off += nearest;
    }
    if (off < fit * 0.9f - extent_ * 1e-4f) fit = off, sx = way[0], sy = way[1];
  }
  auto turned = [&](Vec3 v) { return b.across * (Dot(v, a.across) * sx) + b.up * (Dot(v, a.up) * sy) + b.normal * Dot(v, a.normal); };
  PaintPoint p = point;
  p.bone = b.bone, p.at = (b.middle + turned(point.at * scale_ - a.middle)) * (1 / scale_), p.normal = turned(point.normal);
  return p;
}

std::vector<FlatPoint> DrawnIn(const std::vector<FlatPoint>& p, float by) {
  std::vector<FlatPoint> out(p.size());
  for (size_t i = 0; i < p.size(); ++i) {
    const FlatPoint a = p[(i + p.size() - 1) % p.size()], b = p[i], c = p[(i + 1) % p.size()];
    const float l0 = std::max(std::hypot(b[0] - a[0], b[1] - a[1]), 1e-9f), l1 = std::max(std::hypot(c[0] - b[0], c[1] - b[1]), 1e-9f);
    const FlatPoint m = {-(b[1] - a[1]) / l0 - (c[1] - b[1]) / l1, (b[0] - a[0]) / l0 + (c[0] - b[0]) / l1};
    const float half = std::max((m[0] * m[0] + m[1] * m[1]) * 0.5f, 0.2f);  // (1 + the cosine between its two sides)
    out[i] = {b[0] + m[0] / half * by, b[1] + m[1] / half * by};
  }
  return out;
}

std::vector<FlatPoint> RoomFor(std::vector<FlatPoint> p, float most) {
  while (p.size() >= 3) {
    const size_t n = p.size();
    const std::vector<FlatPoint> in = DrawnIn(p, most);
    size_t bad = n;
    for (size_t i = 0; i < n && bad == n; ++i) {
      const size_t j = (i + 1) % n;
      if ((in[j][0] - in[i][0]) * (p[j][0] - p[i][0]) + (in[j][1] - in[i][1]) * (p[j][1] - p[i][1]) > 0) continue;
      bad = Side(p[(i + n - 1) % n], p[i], p[j]) >= Side(p[i], p[j], p[(j + 1) % n]) ? i : j;  // (the one that sticks out: what is left lies within)
    }
    if (bad == n) {
      for (size_t i = 0; i < n; ++i)  // (a neck too narrow: it would cross itself)
        for (size_t k = i + 2; k < n; ++k) {
          if ((k + 1) % n == i) continue;
          const FlatPoint a = in[i], b = in[i + 1], c = in[k], d = in[(k + 1) % n];
          if (Side(a, b, c) * Side(a, b, d) < 0 && Side(c, d, a) * Side(c, d, b) < 0) return {};
        }
      return AreaOf(in) > 0 ? p : std::vector<FlatPoint>();
    }
    p.erase(p.begin() + static_cast<ptrdiff_t>(bad));
  }
  return {};
}

std::vector<FlatPoint> CutOff(const std::vector<FlatPoint>& p, float a, float b, float c) {
  std::vector<FlatPoint> out;
  for (size_t i = 0; i < p.size(); ++i) {
    const FlatPoint x = p[i], y = p[(i + 1) % p.size()];
    const float u = x[0] * a + x[1] * b - c, v = y[0] * a + y[1] * b - c;
    if (u <= 0) out.push_back(x);
    if ((u < 0 && v > 0) || (u > 0 && v < 0)) out.push_back({x[0] + (y[0] - x[0]) * u / (u - v), x[1] + (y[1] - x[1]) * u / (u - v)});
  }
  return out;
}

}  // namespace maptool
