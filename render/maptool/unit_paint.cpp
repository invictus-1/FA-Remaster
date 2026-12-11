// (unit_paint.h)
#include "unit_paint.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <numeric>
#include <set>

#include "../jobs.h"
#include "../view.h"
#include "map_lights.h"
#include "unit_faces.h"
#include "unit_marks.h"
#include "unit_seams.h"

namespace maptool {

using render::Vec3;
namespace gfx = render::gfx;

namespace {

constexpr float kDegree = 3.14159265f / 180;
constexpr int kGutter = 6;  // pixels painted on round each piece of the texture

float Step(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}
float StepSlope(float x) { return x <= 0 || x >= 1 ? 0 : 6 * x * (1 - x); }
Vec3 Mirrored(Vec3 v) { return {-v.x, v.y, v.z}; }
bool Same(Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

// A stroke's path as pieces: each a run of joined points.
std::vector<std::vector<PaintPoint>> Runs(const std::vector<PaintPoint>& points) {
  std::vector<std::vector<PaintPoint>> out;
  for (const PaintPoint& p : points) {
    if (out.empty() || p.starts) out.emplace_back();
    out.back().push_back(p);
  }
  return out;
}

// Where a path's bolts, or its vents, sit.
std::vector<PaintPoint> Bolts(const std::vector<PaintPoint>& points, float spacing, int count) {
  std::vector<PaintPoint> out;
  for (const std::vector<PaintPoint>& run : Runs(points)) {
    float length = 0;
    for (size_t i = 1; i < run.size(); ++i) length += Length(run[i].at - run[i - 1].at);
    const int gaps = count > 0 ? (run.size() > 1 ? count - 1 : 0) : static_cast<int>(std::clamp(std::round(length / std::max(spacing, 1e-6f)), run.size() > 1 ? 1.0f : 0.0f, 2000.0f));
    size_t piece = 1;
    float before = 0;
    for (int k = 0; k <= gaps; ++k) {
      const float at = gaps ? length * static_cast<float>(k) / static_cast<float>(gaps) : 0;
      while (piece + 1 < run.size() && before + Length(run[piece].at - run[piece - 1].at) < at) before += Length(run[piece].at - run[piece - 1].at), ++piece;
      PaintPoint p = run[0];
      if (run.size() > 1) {
        const PaintPoint &a = run[piece - 1], &b = run[piece];
        const float t = std::clamp((at - before) / std::max(Length(b.at - a.at), 1e-9f), 0.0f, 1.0f);
        p = t < 0.5f ? a : b;
        p.at = Lerp(a.at, b.at, t), p.normal = Normalize(Lerp(a.normal, b.normal, t));
      }
      p.starts = true;
      out.push_back(p);
    }
  }
  return out;
}

// Lines side by side along a path, sharp at its corners.
std::vector<PaintPoint> Bundle(const std::vector<PaintPoint>& points, int lines, float spacing) {
  std::vector<PaintPoint> out;
  for (int k = 0; k < lines; ++k) {
    const float off = (static_cast<float>(k) - static_cast<float>(lines - 1) * 0.5f) * spacing;
    for (const std::vector<PaintPoint>& run : Runs(points)) {
      const size_t n = run.size();
      const bool round = n > 3 && Length(run[0].at - run[n - 1].at) < spacing * 0.01f;
      auto side = [&](size_t i) { return Normalize(Cross(run[i].normal + run[i + 1].normal, run[i + 1].at - run[i].at)); };  // (of the piece from i on)
      const size_t first = out.size();
      for (size_t i = 0; i < n; ++i) {
        PaintPoint p = run[i];
        if (n > 1) {
          const Vec3 a = side(i ? i - 1 : round ? n - 2 : 0), b = side(i + 1 < n ? i : round ? 0 : n - 2);
          p.at = p.at + (a + b) * (off / std::max(1 + Dot(a, b), 0.3f));
          if (i && i + 1 < n && Dot(p.at - out.back().at, run[i].at - run[i - 1].at) <= 0) continue;  // (within a bend narrower than the lines)
        }
        p.starts = out.size() == first;
        out.push_back(p);
      }
    }
  }
  return out;
}

// A vent's own directions: up the unit (on what faces up or down: ahead), then turned.
void VentAxes(const PaintPoint& p, float turn, Vec3* across, Vec3* up, bool slope = false) { SurfaceAxes(p.normal, turn, across, up, slope ? 0.96f : 0.7f); }

// A fill laid flat: its corners along two directions from its middle.
struct Flat {
  Vec3 middle, normal, across, up;
  std::vector<std::array<float, 2>> corners;
  float round = 0, off = 0, narrow = 0;  // its radius; how far off its plane its points lie; its smaller side
};
Flat FlatOf(const UnitStroke& s, float scale) {
  Flat f;
  const std::vector<PaintPoint>& p = s.points;
  if (p.empty()) return f;
  Vec3 out, area;
  for (size_t i = 0; i < p.size(); ++i) f.middle = f.middle + p[i].at * (1 / static_cast<float>(p.size())), out = out + p[i].normal;
  for (size_t i = 0; i < p.size(); ++i) area = area + Cross(p[i].at - f.middle, p[(i + 1) % p.size()].at - f.middle);
  f.normal = Length(area) > 1e-12f ? Normalize(area) : Normalize(out);
  if (Dot(f.normal, out) < 0) f.normal = f.normal * -1.0f;
  PaintPoint at;
  at.normal = f.normal;
  VentAxes(at, p.size() < 3 ? s.turn : 0, &f.across, &f.up, s.slopeUp);
  auto add = [&](float x, float y) { f.corners.push_back({x, y}), f.round = std::max(f.round, std::hypot(x, y)); };
  for (const PaintPoint& k : p) {
    const Vec3 v = k.at - f.middle;
    f.off = std::max(f.off, std::fabs(Dot(v, f.normal)));
    if (p.size() > 2) add(Dot(v, f.across), Dot(v, f.up));
  }
  if (p.size() < 3) {
    const Vec3 v = p.back().at - f.middle;
    const float x = p.size() == 2 ? Dot(v, f.across) : s.size * scale * 0.5f, y = p.size() == 2 ? Dot(v, f.up) : s.height * scale * 0.5f;
    add(-x, -y), add(x, -y), add(x, y), add(-x, y);
  }
  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const auto& c : f.corners)
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], c[k]), high[k] = std::max(high[k], c[k]);
  f.narrow = std::min(high[0] - low[0], high[1] - low[1]);
  return f;
}
// How far a place is from a fill's edge (below 0: inside it), and which way is out.
float ShapeEdge(const std::vector<std::array<float, 2>>& c, float x, float y, float out[2]) {
  float best = 1e30f, bx = 0, by = 0;
  bool inside = false;
  for (size_t i = 0, j = c.size() - 1; i < c.size(); j = i++) {
    const float ex = c[j][0] - c[i][0], ey = c[j][1] - c[i][1], wx = x - c[i][0], wy = y - c[i][1];
    const float t = std::clamp((wx * ex + wy * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f), dx = wx - ex * t, dy = wy - ey * t;
    if (const float d = std::hypot(dx, dy); d < best) best = d, bx = dx, by = dy;
    if ((c[i][1] > y) != (c[j][1] > y) && x < ex * (y - c[i][1]) / ey + c[i][0]) inside = !inside;
  }
  const float one = (inside ? -1.0f : 1.0f) / std::max(best, 1e-12f);
  out[0] = bx * one, out[1] = by * one;
  return inside ? -best : best;
}

float SpacingOf(const UnitStroke& s) { return s.spacing > 0 ? s.spacing : s.size * (s.Boxed() ? 1.5f : s.kind == "contour" ? 12.0f : 3.0f); }
// How far off a curved skin the outer ones of lines side by side may lie.
float BundleSlack(const UnitStroke& s) { return s.Lined() && s.lines > 1 ? SpacingOf(s) * static_cast<float>(s.lines - 1) * 0.15f : 0; }

// How far a contour's raised sides reach from its path, world units (as its size).
float ContourReach(const UnitStroke& s) { return s.kind == "contour" ? std::max(s.raise[0], s.raise[1]) * 3.5f + s.size * 0.5f : 0; }

uint32_t Mix(uint32_t a, uint32_t b) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
  h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
  return h;
}
float Share(uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }  // 0..1

// A plating's plates over its flat's corners (model units): rows across its long way, each cut into plates along it, of the stroke's sizes
// (`scale`: world units to model units), 40000 at most (past that all of them larger).
struct PlateRows {
  int longWay = 0;
  std::vector<float> rows;
  std::vector<std::vector<float>> cuts;
};
PlateRows LayPlates(const UnitStroke& s, const std::vector<std::array<float, 2>>& corners, float scale) {
  PlateRows p;
  if (corners.empty()) return p;
  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const auto& c : corners)
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], c[k]), high[k] = std::max(high[k], c[k]);
  p.longWay = high[1] - low[1] > high[0] - low[0] ? 1 : 0;
  const size_t L = static_cast<size_t>(p.longWay), S = 1 - L;
  float a = std::max(s.smallest * scale, 1e-6f), b = std::max(s.largest * scale, a);
  auto mix = [](float x, float y, float t) { return x + (y - x) * t; };
  const float count = (high[0] - low[0]) * (high[1] - low[1]) / std::max(mix(a, b, 0.3f) * mix(a, b, 0.65f), 1e-20f);
  if (count > 40000) a *= std::sqrt(count / 40000), b *= std::sqrt(count / 40000);
  const float u = std::clamp(s.uneven, 0.0f, 1.0f);
  auto pick = [&](float lo, float hi, uint32_t h) { return mix((lo + hi) * 0.5f, mix(lo, hi, Share(h)), u); };
  const uint32_t seed = Mix(static_cast<uint32_t>(s.seed), 0x51A7u);
  for (float at = low[S]; at < high[S] && p.rows.size() < 4000;) {
    p.rows.push_back(at);
    at += std::max(pick(a, mix(a, b, 0.6f), Mix(seed, static_cast<uint32_t>(p.rows.size()))), 1e-6f);
    if (at >= high[S]) p.rows.push_back(at);
  }
  for (size_t r = 0; r + 1 < p.rows.size(); ++r) {
    const uint32_t h = Mix(seed ^ 0xC0FFEEu, static_cast<uint32_t>(r));
    const float mean = mix(a, b, 0.65f), stagger = s.style == "uef" ? (r % 2 ? 0.5f : 0.0f) * mean + Share(h) * mean * 0.3f * u : Share(h) * mean;
    std::vector<float> cut;
    for (float at = low[L] - stagger; at < high[L] && cut.size() < 4000;) {
      cut.push_back(at);
      at += std::max(pick(mix(a, b, 0.3f), b, Mix(h, static_cast<uint32_t>(cut.size()))), 1e-6f);
      if (at >= high[L]) cut.push_back(at);
    }
    p.cuts.push_back(std::move(cut));
  }
  return p;
}

}  // namespace

bool PaintPoint::operator==(const PaintPoint& o) const { return bone == o.bone && starts == o.starts && Same(at, o.at) && Same(normal, o.normal); }

const PaintLayer* UnitPaint::Layer(uint32_t id) const {
  const auto at = std::find_if(layers.begin(), layers.end(), [id](const PaintLayer& l) { return l.id == id; });
  return at == layers.end() ? nullptr : &*at;
}
const UnitStroke* UnitPaint::Stroke(uint32_t id) const {
  const auto at = std::find_if(strokes.begin(), strokes.end(), [id](const UnitStroke& s) { return s.id == id; });
  return at == strokes.end() ? nullptr : &*at;
}
size_t UnitPaint::Bytes() const {
  size_t n = sizeof *this + layers.size() * sizeof(PaintLayer);
  for (const UnitStroke& s : strokes) n += std::accumulate(s.more.begin(), s.more.end(), sizeof s + s.points.size() * sizeof(PaintPoint), [](size_t b, const auto& m) { return b + m.size() * sizeof(PaintPoint); });
  return n;
}

void SurfaceAxes(Vec3 normal, float turn, Vec3* across, Vec3* up, float level) {
  const Vec3 to = std::fabs(normal.y) < level ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
  const Vec3 u = Normalize(to - normal * Dot(to, normal)), a = Cross(u, normal);
  const float c = std::cos(turn * kDegree), s = std::sin(turn * kDegree);
  *up = u * c + a * s, *across = a * c - u * s;
}

std::vector<UnitStroke> PaintCopies(const UnitStroke& stroke) {
  std::vector<UnitStroke> out(stroke.more.size() + 1, stroke);
  for (size_t i = 0; i < out.size(); ++i) {
    if (i) out[i].points = stroke.more[i - 1];
    out[i].more.clear();
  }
  return out;
}

std::vector<std::vector<PaintPoint>> PaintSides(const UnitStroke& stroke, const render::Model& model) {
  std::vector<std::vector<PaintPoint>> out = {stroke.Lined() && stroke.lines > 1 ? Bundle(stroke.points, stroke.lines, SpacingOf(stroke) / std::max(model.scale, 1e-6f)) : stroke.points};
  if (!stroke.mirror) return out;
  const float wide = std::max(model.boundsMax.x - model.boundsMin.x, 1e-4f);
  std::map<int, int> twins;
  auto twin = [&](int bone) {
    const auto [at, fresh] = twins.try_emplace(bone, bone);
    if (!fresh || bone < 0 || static_cast<size_t>(bone) >= model.bones.size()) return at->second;
    const render::ModelBone& own = model.bones[static_cast<size_t>(bone)];
    LightEntry named;
    named.bone = own.name;
    named = Twin(named, model.bones);
    float nearest = wide * 0.02f;
    const bool middle = std::fabs(own.position.x) < nearest;
    for (size_t i = 0; i < model.bones.size(); ++i) {
      if (model.bones[i].name == named.bone && named.bone != own.name) return at->second = static_cast<int>(i);
      const float away = Length(model.bones[i].position - Mirrored(own.position));
      if (!middle && away < nearest) nearest = away, at->second = static_cast<int>(i);  // (no name that says so: the bone in the place over there)
    }
    return at->second;
  };
  const std::vector<PaintPoint> own = out[0];
  for (PaintPoint& p : out.emplace_back(own)) p.at = Mirrored(p.at), p.normal = Mirrored(p.normal), p.bone = twin(p.bone);
  return out;
}

// The nearest point of a triangle (its first corner's place in UnitSurface::corners): inside it, or on one of its edges. False: no area.
static bool OnTriangle(const render::UnitSurface& s, size_t i, Vec3 place, float* u, float* v, Vec3* at) {
  const Vec3 a = s.points[s.corners[i]], ab = s.points[s.corners[i + 1]] - a, ac = s.points[s.corners[i + 2]] - a, n = Cross(ab, ac);
  const float nn = Dot(n, n);
  if (nn <= 0) return false;
  const Vec3 ap = place - a;
  *u = Dot(Cross(ap, ac), n) / nn, *v = Dot(Cross(ab, ap), n) / nn;
  if (*u < 0 || *v < 0 || *u + *v > 1) {
    float edge = 1e30f, bu = 0, bv = 0;
    const float ends[3][4] = {{0, 0, 1, 0}, {1, 0, 0, 1}, {0, 1, 0, 0}};
    for (const auto& e : ends) {
      const Vec3 from = a + ab * e[0] + ac * e[1], along = a + ab * e[2] + ac * e[3] - from;
      const float t = std::clamp(Dot(place - from, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
      if (const float d = Length(from + along * t - place); d < edge) edge = d, bu = e[0] + (e[2] - e[0]) * t, bv = e[1] + (e[3] - e[1]) * t;
    }
    *u = bu, *v = bv;
  }
  *at = a + ab * *u + ac * *v;
  return true;
}

static Vec3 NormalOn(const render::UnitSurface& s, size_t i, float u, float v) {
  return Normalize(s.normals[s.corners[i]] * (1 - u - v) + s.normals[s.corners[i + 1]] * u + s.normals[s.corners[i + 2]] * v);
}

Vec3 FlatNormalAt(const render::UnitSurface& s, const PaintPoint& point) {
  Vec3 best = point.normal;
  float nearest = 1e30f;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const Vec3 a = s.points[s.corners[i]], n = Cross(s.points[s.corners[i + 1]] - a, s.points[s.corners[i + 2]] - a);
    const float facing = Length(n) > 1e-14f ? Dot(Normalize(n), point.normal) : 0;
    if (std::fabs(facing) < 0.2f) continue;
    float u = 0, v = 0;
    Vec3 at;
    if (!OnTriangle(s, i, point.at, &u, &v, &at)) continue;
    if (const float off = Length(at - point.at); off < nearest) nearest = off, best = Normalize(n) * (facing < 0 ? -1.0f : 1.0f);
  }
  return best;
}

// Every place where a straight line goes through the surface: hit(triangle, u, v, how far along).
template <class Hit>
static void Through(const render::UnitSurface& s, Vec3 from, Vec3 along, Hit hit) {
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const Vec3 a = s.points[s.corners[i]], ab = s.points[s.corners[i + 1]] - a, ac = s.points[s.corners[i + 2]] - a, p = Cross(along, ac), o = from - a;
    const float d = Dot(ab, p);
    if (std::fabs(d) < 1e-20f) continue;
    const float u = Dot(o, p) / d;
    if (u < 0 || u > 1) continue;
    const Vec3 q = Cross(o, ab);
    const float v = Dot(along, q) / d;
    if (v >= 0 && u + v <= 1) hit(i, u, v, Dot(ac, q) / d);
  }
}

bool PlaceOn(const render::UnitSurface& s, Vec3 place, const std::string& from, PaintPoint* point) {
  if (from.empty() || from == "nearest") return NearestOn(s, place, -1, point, nullptr);
  auto take = [&](size_t i, float u, float v) {
    const Vec3 a = s.points[s.corners[i]];
    point->at = a + (s.points[s.corners[i + 1]] - a) * u + (s.points[s.corners[i + 2]] - a) * v;
    point->normal = NormalOn(s, i, u, v), point->bone = s.bones[s.corners[i]];
  };
  if (from != "outside") {
    const Vec3 to = from == "front" ? Vec3{0, 0, 1} : from == "back" ? Vec3{0, 0, -1} : from == "left" ? Vec3{1, 0, 0} : from == "right" ? Vec3{-1, 0, 0} : from == "above" ? Vec3{0, 1, 0} : Vec3{0, -1, 0};
    float far = -1e30f;
    Through(s, place, to, [&](size_t i, float u, float v, float t) {
      if (t > far && Dot(NormalOn(s, i, u, v), to) > 0) far = t, take(i, u, v);
    });
    return far > -1e30f;
  }
  Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
  for (const Vec3& p : s.points) low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)}, high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
  const float extent = std::max({high.x - low.x, high.y - low.y, high.z - low.z, 1e-4f});
  struct Near {
    float cost, u, v;
    size_t triangle;
  };
  std::vector<Near> near;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    float u = 0, v = 0;
    Vec3 at;
    if (!OnTriangle(s, i, place, &u, &v, &at)) continue;
    const Vec3 off = place - at, n = NormalOn(s, i, u, v);
    const float over = Dot(off, n);
    near.push_back({std::fabs(over) + 4 * Length(off - n * over), u, v, i});  // (what lies right over or under the place, before what lies beside it)
  }
  if (near.empty()) return false;
  const size_t most = std::min<size_t>(near.size(), 64);
  std::partial_sort(near.begin(), near.begin() + static_cast<ptrdiff_t>(most), near.end(), [](const Near& a, const Near& b) { return a.cost < b.cost; });
  for (size_t k = 0; k < most && near[k].cost < near[0].cost + extent * 0.05f; ++k) {
    take(near[k].triangle, near[k].u, near[k].v);
    const Vec3 n = point->normal;
    float first = 1e30f;
    bool hidden = false, inside = false;
    Through(s, point->at, n, [&](size_t i, float u, float v, float t) {
      if (i == near[k].triangle || t < -extent * 0.0005f) return;
      const bool leaves = Dot(NormalOn(s, i, u, v), n) > 0;  // (out of something solid, or into it)
      if (leaves ? t > extent * 0.0005f && t < extent * 0.04f : t < extent * 0.003f) hidden = true;  // (a plate over it; or another face touches it)
      if (t > extent * 0.0005f && t < first) first = t, inside = leaves;
    });
    if (!hidden && !inside) return true;
  }
  take(near[0].triangle, near[0].u, near[0].v);
  return true;
}

bool NearestOn(const render::UnitSurface& s, Vec3 place, int bone, PaintPoint* point, float uv[2]) {
  float best = 1e30f;
  auto apart = [](float p, float a, float b, float c) { return std::max({std::min({a, b, c}) - p, p - std::max({a, b, c}), 0.0f}); };
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const uint32_t c[3] = {s.corners[i], s.corners[i + 1], s.corners[i + 2]};
    if (bone >= 0 && s.bones[c[0]] != bone) continue;
    const Vec3 &a = s.points[c[0]], &b = s.points[c[1]], &d = s.points[c[2]];
    const Vec3 gap = {apart(place.x, a.x, b.x, d.x), apart(place.y, a.y, b.y, d.y), apart(place.z, a.z, b.z, d.z)};
    if (Dot(gap, gap) > best * best * 1.0001f) continue;  // (the box round it is further off already)
    float u = 0, v = 0;
    Vec3 at;
    if (!OnTriangle(s, i, place, &u, &v, &at)) continue;
    const float away = Length(at - place);
    if (away >= best) continue;
    best = away;
    point->at = at, point->bone = s.bones[c[0]];
    point->normal = NormalOn(s, i, u, v);
    for (size_t k = 0; uv && k < 2; ++k) uv[k] = s.places[c[0]][k] * (1 - u - v) + s.places[c[1]][k] * u + s.places[c[2]][k] * v;
  }
  return best < 1e30f;
}

std::vector<PaintStray> StraysOf(const render::UnitSurface& surface, const std::vector<PaintPoint>& path, float least) {
  struct Run {
    size_t first, last;
    float level, length;
  };
  std::vector<PaintStray> out;
  std::vector<Run> runs = {{0, 0, 0, 0}};
  for (size_t i = 1; i < path.size(); ++i) {
    const PaintPoint &a = path[i - 1], &b = path[i];
    const Vec3 way = b.at - a.at;
    float over = 0;
    if (b.starts) {
      out.push_back({a.at, b.at, 0, b.bone});
    } else if (std::max(std::fabs(Dot(way, a.normal)), std::fabs(Dot(way, b.normal))) > least * 0.5f) {
      // (round an edge, out or in, it leaves the one face forward and comes to the other from behind: only a step has both the same way)
      const float from = Dot(way, FlatNormalAt(surface, a)), to = Dot(way, FlatNormalAt(surface, b));
      if (from * to > 0 && std::min(std::fabs(from), std::fabs(to)) > least) over = (from + to) / 2;
    }
    if (over != 0) runs.push_back({i, i, runs.back().level + over, 0});
    else runs.back().last = i, runs.back().length += b.starts ? 0 : Length(way);
  }
  const float level = std::max_element(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.length < b.length; })->level;
  for (const Run& r : runs)
    if (std::fabs(r.level - level) > least) out.push_back({path[r.first].at, path[r.last].at, r.level - level, path[r.first].bone});
  return out;
}

std::vector<PaintPoint> Simpler(const std::vector<PaintPoint>& points, float least) {
  std::vector<PaintPoint> out;
  for (const std::vector<PaintPoint>& run : Runs(points)) {
    std::vector<bool> keep(run.size());
    keep.front() = keep.back() = true;
    std::vector<std::pair<size_t, size_t>> open = {{0, run.size() - 1}};
    while (!open.empty()) {
      const auto [from, to] = open.back();
      open.pop_back();
      float most = 1;
      size_t at = 0;
      const Vec3 along = run[to].at - run[from].at;
      for (size_t i = from + 1; i < to; ++i) {
        const float t = std::clamp(Dot(run[i].at - run[from].at, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
        const float off = std::max(Length(run[from].at + along * t - run[i].at) / least, (1 - Dot(Normalize(Lerp(run[from].normal, run[to].normal, t)), run[i].normal)) * 20);
        const float bone = run[i].bone != run[from].bone && run[i].bone != run[to].bone ? 2.0f : 0.0f;  // (each bone it lies on keeps a point)
        if (std::max(off, bone) > most) most = std::max(off, bone), at = i;
      }
      if (!at) continue;
      keep[at] = true;
      open.emplace_back(from, at);
      open.emplace_back(at, to);
    }
    for (size_t i = 0; i < run.size(); ++i)
      if (keep[i]) out.push_back(run[i]), out.back().starts = i == 0;
  }
  return out;
}

uint32_t StrokeOn(const UnitPaint& paint, const render::Model& model, const PaintPoint& at, float more) {
  const float scale = 1 / std::max(model.scale, 1e-6f);
  for (auto layer = paint.layers.rbegin(); layer != paint.layers.rend(); ++layer)
    for (auto s = paint.strokes.rbegin(); layer->show && s != paint.strokes.rend(); ++s) {
      if (s->layer != layer->id) continue;
      if (s->Over()) continue;  // (it is all over the place: the list picks it)
      if (!s->more.empty()) {
        if (StrokeOn({{*layer}, PaintCopies(*s)}, model, at, more)) return s->id;
        continue;
      }
      const auto sides = PaintSides(*s, model);
      if (s->Area()) {
        const Flat f = FlatOf(*s, scale);
        for (size_t k = 0; k < sides.size() && !f.corners.empty(); ++k) {
          const Vec3 to = k ? Mirrored(at.at) : at.at, out = k ? Mirrored(at.normal) : at.normal, v = to - f.middle;
          float way[2];
          if (Dot(out, f.normal) > 0.2f && std::any_of(sides[k].begin(), sides[k].end(), [&](const PaintPoint& p) { return p.bone == at.bone; }) &&
              std::fabs(Dot(v, f.normal)) <= f.off * 1.5f + f.narrow * 0.2f + more + 1e-4f && ShapeEdge(f.corners, Dot(v, f.across), Dot(v, f.up), way) <= more)
            return s->id;
        }
        continue;
      }
      for (const std::vector<PaintPoint>& side : sides) {
        const std::vector<PaintPoint> points = s->kind == "bolts" || s->Boxed() ? Bolts(side, SpacingOf(*s) * scale, s->count) : side;
        for (size_t i = 0; i < points.size(); ++i) {
          const PaintPoint &a = points[i], &b = i + 1 < points.size() && !points[i + 1].starts ? points[i + 1] : a;
          if ((a.bone != at.bone && b.bone != at.bone) || (Dot(a.normal, at.normal) < 0.2f && Dot(b.normal, at.normal) < 0.2f)) continue;
          if (s->Boxed()) {
            Vec3 across, up;
            PaintPoint own = a;
            if (&side != &sides[0]) own.normal = Mirrored(own.normal);
            VentAxes(own, s->turn, &across, &up, s->slopeUp);
            if (&side != &sides[0]) across = Mirrored(across), up = Mirrored(up);
            const Vec3 v = at.at - a.at;
            if (std::fabs(Dot(v, across)) <= s->size * scale * 0.5f + more && std::fabs(Dot(v, up)) <= s->height * scale * 0.5f + more) return s->id;
            continue;
          }
          const Vec3 along = b.at - a.at;
          const float t = std::clamp(Dot(at.at - a.at, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
          if (Length(a.at + along * t - at.at) <= s->size * scale * 0.5f + more) return s->id;
        }
      }
    }
  return 0;
}

int SharedPlaces(const render::UnitSurface& s, const UnitStroke& stroke, const render::Model& model, bool* folds) {
  if (folds) *folds = false;
  const float scale = 1 / std::max(model.scale, 1e-6f);
  const float reach = (stroke.Boxed() || stroke.Area() ? std::hypot(stroke.size, stroke.height) * 0.5f : stroke.size * 0.5f) * scale;
  std::vector<PaintPoint> at;
  std::vector<int> sideOf;  // (which copy or side of the stroke each point is of)
  for (const UnitStroke& one : PaintCopies(stroke))
    for (const auto& side : PaintSides(one, model)) {
      at.insert(at.end(), side.begin(), side.end());
      sideOf.insert(sideOf.end(), side.size(), static_cast<int>(sideOf.empty() ? 0 : sideOf.back() + 1));
    }
  if (at.empty() || at.size() > 400 || s.places.size() != s.points.size()) return 0;
  struct Box {
    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
    float Area() const { return std::max(u1 - u0, 0.0f) * std::max(v1 - v0, 0.0f); }
  };
  const size_t count = s.corners.size() / 3;
  auto box = [&](size_t t) {
    Box b;
    for (size_t k = 0; k < 3; ++k) {
      const auto& q = s.places[s.corners[t * 3 + k]];
      b.u0 = std::min(b.u0, q[0]), b.v0 = std::min(b.v0, q[1]), b.u1 = std::max(b.u1, q[0]), b.v1 = std::max(b.v1, q[1]);
    }
    return b;
  };
  auto middle = [&](size_t t) { return (s.points[s.corners[t * 3]] + s.points[s.corners[t * 3 + 1]] + s.points[s.corners[t * 3 + 2]]) * (1.0f / 3); };
  auto near = [&](Vec3 p, float r, Vec3 n) {
    for (const PaintPoint& q : at)
      if (Length(q.at - p) < r && (Length(n) == 0 || Dot(n, q.normal) > 0.5f)) return true;
    return false;
  };
  auto sidesNear = [&](Vec3 p, float r) {  // (a bit for each of the first 32 sides it lies near)
    uint32_t bits = 0;
    for (size_t k = 0; k < at.size(); ++k)
      if (Length(at[k].at - p) < r) bits |= 1u << std::min(sideOf[k], 31);
    return bits;
  };
  using Flat3 = std::array<std::array<float, 2>, 3>;
  auto flat = [&](size_t t) {
    Flat3 f;
    for (size_t k = 0; k < 3; ++k) f[k] = {s.places[s.corners[t * 3 + k]][0], s.places[s.corners[t * 3 + k]][1]};
    return f;
  };
  auto inside = [](const Flat3& f, float x, float y) {
    float sign[3];
    for (size_t k = 0; k < 3; ++k) {
      const auto &a = f[k], &b = f[(k + 1) % 3];
      sign[k] = (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
    }
    return (sign[0] >= 0 && sign[1] >= 0 && sign[2] >= 0) || (sign[0] <= 0 && sign[1] <= 0 && sign[2] <= 0);
  };
  auto overlap = [&](const Flat3& a, const Flat3& b) {  // (a point well inside one lies in the other)
    for (int k = 0; k < 2; ++k) {
      const Flat3 &p = k ? b : a, &q = k ? a : b;
      const float mx = (p[0][0] + p[1][0] + p[2][0]) / 3, my = (p[0][1] + p[1][1] + p[2][1]) / 3;
      if (inside(q, mx, my)) return true;
      for (size_t c = 0; c < 3; ++c)
        if (inside(q, mx + (p[c][0] - mx) * 0.7f, my + (p[c][1] - my) * 0.7f)) return true;
    }
    return false;
  };
  std::vector<Box> under;
  std::vector<Flat3> shapes;
  std::vector<uint32_t> sides;
  Box all;
  for (size_t t = 0; t < count; ++t) {
    const Vec3 a = s.points[s.corners[t * 3]], n = Cross(s.points[s.corners[t * 3 + 1]] - a, s.points[s.corners[t * 3 + 2]] - a);
    if (Length(n) < 1e-12f || !near(middle(t), reach, Normalize(n))) continue;
    const Box b = box(t);
    if (b.Area() <= 0) continue;
    under.push_back(b), shapes.push_back(flat(t)), sides.push_back(sidesNear(middle(t), reach));
    all.u0 = std::min(all.u0, b.u0), all.v0 = std::min(all.v0, b.v0), all.u1 = std::max(all.u1, b.u1), all.v1 = std::max(all.v1, b.v1);
    if (under.size() > 4000) return 0;
  }
  // the stroke's own stretch twice on the texture: two of its triangles of one side, apart, over each other on the sheet
  if (folds && under.size() <= 1500)
    for (size_t i = 0; i < under.size() && !*folds; ++i)
      for (size_t k = i + 1; k < under.size(); ++k) {
        const Box &a = under[i], &b = under[k];
        if ((sides[i] & sides[k]) == 0) continue;
        if (a.u1 <= b.u0 || a.u0 >= b.u1 || a.v1 <= b.v0 || a.v0 >= b.v1 || !overlap(shapes[i], shapes[k])) continue;
        *folds = true;
        break;
      }
  std::vector<Vec3> places;  // one for each other place found
  for (size_t t = 0; t < count && !under.empty(); ++t) {
    const Box b = box(t);
    if (b.u1 <= all.u0 || b.u0 >= all.u1 || b.v1 <= all.v0 || b.v0 >= all.v1 || b.Area() <= 0) continue;
    const Vec3 m = middle(t);
    if (near(m, reach * 2, {})) continue;
    const Flat3 own = flat(t);
    for (size_t k = 0; k < under.size(); ++k) {
      const Box& u = under[k];
      if (b.u1 <= u.u0 || b.u0 >= u.u1 || b.v1 <= u.v0 || b.v0 >= u.v1 || !overlap(own, shapes[k])) continue;
      if (std::none_of(places.begin(), places.end(), [&](Vec3 p) { return Length(p - m) < reach * 2; })) places.push_back(m);
      break;
    }
  }
  return static_cast<int>(places.size());
}

int PlateCount(const UnitStroke& s, const render::Model& model) {
  if (s.kind != "plating") return 0;
  const float scale = 1 / std::max(model.scale, 1e-6f);
  const PlateRows laid = LayPlates(s, FlatOf(s, scale).corners, scale);
  int n = 0;
  for (const auto& c : laid.cuts) n += std::max(static_cast<int>(c.size()) - 1, 0);
  return n;
}

float BoxOnFace(const render::UnitSurface& s, const UnitStroke& stroke, const render::Model& model) {
  if (!stroke.Boxed() || stroke.points.size() > 2) return 1;
  const auto sides = PaintSides(stroke, model);
  if (sides.empty() || sides[0].empty()) return 1;
  const PaintPoint& at = sides[0][0];
  const float scale = 1 / std::max(model.scale, 1e-6f), half = stroke.size * scale * 0.5f, high = stroke.height * scale * 0.5f;
  // (as PaintSheet::DropAt lays it: within this of the box's plane, on a face turned within 72 degrees of it)
  const float slack = std::min(stroke.size, stroke.height) * scale * 0.12f + std::max(half, high) * 0.01f;
  Vec3 across, up;
  VentAxes(at, stroke.turn, &across, &up, stroke.slopeUp);
  const Vec3 n = at.normal;
  const float reach = std::hypot(half, high) + slack;
  std::vector<size_t> near;
  for (size_t t = 0; t + 2 < s.corners.size(); t += 3) {
    const Vec3 a = s.points[s.corners[t]], b = s.points[s.corners[t + 1]], c = s.points[s.corners[t + 2]];
    const Vec3 f = Cross(b - a, c - a);
    if (Length(f) < 1e-14f || Dot(Normalize(f), n) < 0.3f) continue;
    const Vec3 q{std::clamp(at.at.x, std::min({a.x, b.x, c.x}), std::max({a.x, b.x, c.x})), std::clamp(at.at.y, std::min({a.y, b.y, c.y}), std::max({a.y, b.y, c.y})),
                 std::clamp(at.at.z, std::min({a.z, b.z, c.z}), std::max({a.z, b.z, c.z}))};  // (the nearest point of its box)
    if (Length(q - at.at) <= reach) near.push_back(t);
  }
  const int nx = 16, ny = std::clamp(static_cast<int>(16 * high / std::max(half, 1e-9f)), 3, 16);
  int on = 0;
  for (int j = 0; j < ny; ++j)
    for (int i = 0; i < nx; ++i) {
      const Vec3 q = at.at + across * (half * ((i + 0.5f) / nx * 2 - 1)) + up * (high * ((j + 0.5f) / ny * 2 - 1));
      for (size_t t : near) {  // (Moller and Trumbore: the line through q along the normal meets the triangle within the slack)
        const Vec3 a = s.points[s.corners[t]], e1 = s.points[s.corners[t + 1]] - a, e2 = s.points[s.corners[t + 2]] - a;
        const Vec3 h = Cross(n, e2);
        const float det = Dot(e1, h);
        if (std::fabs(det) < 1e-14f) continue;
        const Vec3 w = q - a;
        const float u = Dot(w, h) / det;
        if (u < 0 || u > 1) continue;
        const Vec3 k = Cross(w, e1);
        const float v = Dot(n, k) / det;
        if (v < 0 || u + v > 1) continue;
        if (std::fabs(Dot(e2, k) / det) <= slack) {
          ++on;
          break;
        }
      }
    }
  return static_cast<float>(on) / static_cast<float>(nx * ny);
}

std::vector<std::vector<PaintPoint>> PaintOutline(const UnitStroke& s, const render::Model& model) {
  std::vector<std::vector<PaintPoint>> out;
  if (s.Over()) return out;
  if (!s.more.empty()) {
    for (const UnitStroke& one : PaintCopies(s)) std::ranges::move(PaintOutline(one, model), std::back_inserter(out));
    return out;
  }
  const float scale = 1 / std::max(model.scale, 1e-6f), r = s.size * scale * 0.5f;
  auto ring = [&](const PaintPoint& p) {
    Vec3 a, u;
    VentAxes(p, 0, &a, &u);
    std::vector<PaintPoint> circle(25, p);
    for (size_t k = 0; k < circle.size(); ++k) circle[k].at = p.at + a * (r * std::cos(static_cast<float>(k) * 15 * kDegree)) + u * (r * std::sin(static_cast<float>(k) * 15 * kDegree));
    out.push_back(circle);
  };
  const auto sides = PaintSides(s, model);
  for (size_t k = 0; k < sides.size(); ++k) {
    if (s.Area() && !s.points.empty()) {
      const Flat f = FlatOf(s, scale);
      std::vector<PaintPoint> line(f.corners.size() + 1, sides[k][0]);
      for (size_t i = 0; i < line.size(); ++i) {
        const auto& c = f.corners[i % f.corners.size()];
        line[i].at = f.middle + f.across * c[0] + f.up * c[1];
        if (s.points.size() > 2) line[i].at = s.points[i % s.points.size()].at, line[i].bone = sides[k][i % s.points.size()].bone;
        if (k) line[i].at = Mirrored(line[i].at);
      }
      out.push_back(line);
      continue;
    }
    if (s.Boxed() && !sides[k].empty()) {
      for (const PaintPoint& p : Bolts(sides[k], SpacingOf(s) * scale, s.count)) {
        Vec3 a, u;
        PaintPoint own = p;
        if (k) own.normal = Mirrored(own.normal);
        VentAxes(own, s.turn, &a, &u, s.slopeUp);
        if (k) a = Mirrored(a), u = Mirrored(u);
        std::vector<PaintPoint> box(5, p);
        const float h = s.height * scale * 0.5f, x[5] = {-r, r, r, -r, -r}, y[5] = {-h, -h, h, h, -h};
        for (size_t i = 0; i < 5; ++i) box[i].at = box[i].at + a * x[i] + u * y[i];
        out.push_back(box);
      }
      continue;
    }
    if (s.kind == "bolts") {
      for (const PaintPoint& p : Bolts(sides[k], SpacingOf(s) * scale, s.count)) ring(p);
      continue;
    }
    for (const std::vector<PaintPoint>& run : Runs(sides[k])) {
      if (run.size() < 2) {
        ring(run[0]);
        continue;
      }
      std::vector<PaintPoint> line = run;  // one side there, the other back
      line.insert(line.end(), run.rbegin(), run.rend());
      for (size_t i = 0; i < run.size(); ++i) {
        const Vec3 along = run[std::min(i + 1, run.size() - 1)].at - run[i ? i - 1 : 0].at, off = Normalize(Cross(run[i].normal, along)) * r;
        line[i].at = line[i].at + off;
        line[line.size() - 1 - i].at = line[line.size() - 1 - i].at - off;
      }
      line.push_back(line[0]);
      out.push_back(line);
    }
  }
  return out;
}

// What a stroke leaves at one pixel.
struct PaintSheet::Drop {
  float weight = -1;  // (of two of its drops at one pixel the heavier one stays)
  float cover = 0, color[3] = {};
  Vec3 slope;  // up its relief, model units a model unit
  float height = 0, flat = 0;  // flat: how much of the relief under it goes
  float material = 0, army = 0;
  void Colour(float c, const float* rgb) {
    if (c <= cover) return;
    cover = c;
    std::copy(rgb, rgb + 3, color);
  }
};

PaintSheet::PaintSheet(std::shared_ptr<const render::UnitSurface> surface, int width, int height, bool second, unsigned inks)
    : surface_(std::move(surface)), width_(width), height_(height), second_(second) {
  while (tile_ > 1 && (width_ % tile_ || height_ % tile_)) tile_ /= 2;
  across_ = width_ / tile_;
  kept_.resize(static_cast<size_t>(across_) * static_cast<size_t>(height_ / tile_));
  const size_t count = static_cast<size_t>(width_) * static_cast<size_t>(height_);
  for (int k = 0; k < Inks; ++k)
    if (inks >> k & 1) {
      pictures_[k].assign(count * 4, 0);
      for (size_t i = 0; i < count * 4; ++i)
        if ((k == Relief && i % 4 < 3) || (k == Material && i % 4 == 2)) pictures_[k][i] = 128;
    }
  const render::UnitSurface& s = *surface_;
  Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
  for (const Vec3& p : s.points) {
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
  }
  extent_ = std::max({high.x - low.x, high.y - low.y, high.z - low.z, 1e-4f});
  std::vector<float> texels;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    Triangle t;
    t.number = static_cast<uint32_t>(i / 3);
    for (size_t k = 0; k < 3; ++k) {
      t.corner[k] = s.corners[i + k];
      t.u[k] = (second ? s.places[t.corner[k]][2] : s.places[t.corner[k]][0]) * static_cast<float>(width_);
      t.v[k] = (second ? s.places[t.corner[k]][3] : s.places[t.corner[k]][1]) * static_cast<float>(height_);
    }
    const float area = (t.u[1] - t.u[0]) * (t.v[2] - t.v[0]) - (t.u[2] - t.u[0]) * (t.v[1] - t.v[0]);
    const float real = Length(Cross(s.points[t.corner[1]] - s.points[t.corner[0]], s.points[t.corner[2]] - s.points[t.corner[0]]));
    if (std::fabs(area) < 1e-6f || real <= 0) continue;
    t.inverse = 1 / area;
    t.texel = std::sqrt(real / std::fabs(area));
    triangles_.push_back(t);
    texels.push_back(t.texel);
  }
  if (!texels.empty()) {
    std::nth_element(texels.begin(), texels.begin() + static_cast<ptrdiff_t>(texels.size() / 2), texels.end());
    texel_ = texels[texels.size() / 2];
  }
  // which pixels lie in a piece of the unit, and from those outward the way back to one
  constexpr uint16_t kHere = 64 << 8 | 64;
  near_.assign(count, 0);
  auto wrap = [](int x, int size) { return ((x % size) + size) % size; };
  const int chunks = static_cast<int>(triangles_.size() / 256) + 1;
  render::Jobs::Shared().Run(chunks, [&](int chunk) {
    for (size_t i = static_cast<size_t>(chunk) * 256; i < std::min(triangles_.size(), static_cast<size_t>(chunk + 1) * 256); ++i) {
      const Triangle& t = triangles_[i];
      const auto [u0, u1] = std::minmax({t.u[0], t.u[1], t.u[2]});
      const auto [v0, v1] = std::minmax({t.v[0], t.v[1], t.v[2]});
      if (u1 - u0 > static_cast<float>(width_) * 4 || v1 - v0 > static_cast<float>(height_) * 4) continue;  // (a texture laid over and over: not one to paint on)
      for (int y = static_cast<int>(std::floor(v0)); y <= static_cast<int>(v1); ++y)
        for (int x = static_cast<int>(std::floor(u0)); x <= static_cast<int>(u1); ++x) {
          const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
          const float b = ((px - t.u[0]) * (t.v[2] - t.v[0]) - (t.u[2] - t.u[0]) * (py - t.v[0])) * t.inverse;
          const float c = ((t.u[1] - t.u[0]) * (py - t.v[0]) - (px - t.u[0]) * (t.v[1] - t.v[0])) * t.inverse;
          if (b < -1e-4f || c < -1e-4f || b + c > 1.0001f) continue;
          std::atomic_ref<uint16_t>(near_[static_cast<size_t>(wrap(y, height_)) * static_cast<size_t>(width_) + static_cast<size_t>(wrap(x, width_))]).store(kHere, std::memory_order_relaxed);
        }
    }
  });
  std::vector<uint32_t> front, next;
  auto spread = [&](uint32_t at) {
    const int x = static_cast<int>(at % static_cast<uint32_t>(width_)), y = static_cast<int>(at / static_cast<uint32_t>(width_));
    for (int k = 0; k < 9; ++k) {
      const int dx = k % 3 - 1, dy = k / 3 - 1;
      const size_t to = static_cast<size_t>(wrap(y + dy, height_)) * static_cast<size_t>(width_) + static_cast<size_t>(wrap(x + dx, width_));
      if (near_[to]) continue;
      near_[to] = static_cast<uint16_t>(((near_[at] >> 8) - dx) << 8 | ((near_[at] & 255) - dy));
      next.push_back(static_cast<uint32_t>(to));
    }
  };
  for (size_t i = 0; i < count; ++i)
    if (near_[i] == kHere) {
      const size_t x = i % static_cast<size_t>(width_);
      if (x == 0 || x + 1 == static_cast<size_t>(width_) || i < static_cast<size_t>(width_) || i + static_cast<size_t>(width_) >= count || !near_[i - 1] || !near_[i + 1] || !near_[i - static_cast<size_t>(width_)] ||
          !near_[i + static_cast<size_t>(width_)])
        front.push_back(static_cast<uint32_t>(i));
    }
  for (int k = 0; k < kGutter; ++k) {
    next.clear();
    for (const uint32_t at : front) spread(at);
    front.swap(next);
  }
}

std::shared_ptr<const PaintSheet::Made> PaintSheet::Make(const UnitStroke& whole, const render::Model& model) const {
  const auto made = std::make_shared<Made>();
  made->of = made->from = whole, made->scale = model.scale, made->number = ++numbers_;
  const float scale = 1 / std::max(model.scale, 1e-6f);
  made->of.size *= scale, made->of.height *= scale, made->slack = BundleSlack(whole) * scale;
  made->of.raise[0] *= scale, made->of.raise[1] *= scale, made->of.gap *= scale, made->of.smallest *= scale, made->of.largest *= scale;
  if (whole.Over()) {
    const UnitFaces& faces = Faces();
    made->measure = extent_ * 0.026f / std::sqrt(std::max(extent_ * model.scale, 1e-3f) / 8.27f);  // (patterns grow less than the unit does)
    std::bitset<256> bones;
    std::set<int> on;
    for (const UnitStroke& one : PaintCopies(whole))
      for (const auto& points : PaintSides(one, model))
        for (const PaintPoint& p : points) bones.set(static_cast<size_t>(std::clamp(p.bone, 0, 255))), on.insert(faces.At(p));
    if (whole.kind == "seams")
      for (size_t k = 0; k < faces.All().size(); ++k) {
        const UnitFace& face = faces.All()[k];
        if ((whole.On() == 1 && !bones[static_cast<size_t>(std::clamp(face.bone, 0, 255))]) || (whole.On() == 2 && !on.contains(static_cast<int>(k)))) continue;
        if (auto laid = std::make_shared<FaceSeams>(SeamsOn(whole.seams, face, made->measure, {})); !laid->pieces.empty()) made->seams[static_cast<int>(k)] = std::move(laid);
      }
    for (size_t i = 0; i < triangles_.size(); ++i) {
      const Triangle& t = triangles_[i];
      if (whole.kind == "seams" && !made->seams.contains(faces.Of(t.number))) continue;
      if ((whole.On() == 1 && !bones[surface_->bones[t.corner[0]]]) || (whole.On() == 2 && (faces.Of(t.number) < 0 || !on.contains(faces.Of(t.number))))) continue;
      const auto [u0, u1] = std::minmax({t.u[0], t.u[1], t.u[2]});
      const auto [v0, v1] = std::minmax({t.v[0], t.v[1], t.v[2]});
      if (u1 - u0 > static_cast<float>(width_) * 4 || v1 - v0 > static_cast<float>(height_) * 4) continue;
      const int down = height_ / tile_;
      Entry e;
      e.triangle = static_cast<uint32_t>(i);
      for (e.ty = static_cast<int>(std::floor(v0 / static_cast<float>(tile_))); e.ty <= static_cast<int>(std::floor(v1 / static_cast<float>(tile_))); ++e.ty)
        for (e.tx = static_cast<int>(std::floor(u0 / static_cast<float>(tile_))); e.tx <= static_cast<int>(std::floor(u1 / static_cast<float>(tile_))); ++e.tx)
          e.tile = static_cast<uint32_t>((e.ty % down + down) % down * across_ + (e.tx % across_ + across_) % across_), made->entries.push_back(e);
    }
    std::stable_sort(made->entries.begin(), made->entries.end(), [](const Entry& a, const Entry& b) { return a.tile < b.tile; });
    return made;
  }
  for (const UnitStroke& stroke : PaintCopies(whole)) {
  const size_t before = made->sides.size();
  const Flat flat = stroke.Area() ? FlatOf(stroke, scale) : Flat();
  if (stroke.kind == "plating" && made->rows.empty()) {
    PlateRows laid = LayPlates(stroke, flat.corners, scale);
    made->longWay = laid.longWay, made->rows = std::move(laid.rows), made->cuts = std::move(laid.cuts);
  }
  const float round = stroke.Area() ? flat.round + extent_ * 0.01f : stroke.Boxed() ? std::hypot(stroke.size, stroke.height) * scale * 0.6f : stroke.Brushed() ? stroke.size * scale * 0.5f : stroke.size * scale * 0.9f + (BundleSlack(stroke) + ContourReach(stroke)) * scale;
  for (const std::vector<PaintPoint>& points : PaintSides(stroke, model)) {
    Side side;
    for (const PaintPoint& p : points) side.bones.set(static_cast<size_t>(std::clamp(p.bone, 0, 255)));
    side.twin = made->sides.size() > before;
    if (stroke.Area()) {
      const bool twin = made->sides.size() > before;
      const Vec3 middle = twin ? Mirrored(flat.middle) : flat.middle, normal = twin ? Mirrored(flat.normal) : flat.normal;
      side.axes.emplace_back(twin ? Mirrored(flat.across) : flat.across, twin ? Mirrored(flat.up) : flat.up);
      side.corners = flat.corners, side.narrow = flat.narrow, side.slack = flat.off * 1.5f + flat.narrow * 0.2f + extent_ * 0.004f;
      if (!flat.corners.empty()) side.prims.push_back({middle, middle, normal, normal});
    } else if (stroke.Boxed() && !stroke.points.empty()) {
      for (PaintPoint p : Bolts(points, SpacingOf(stroke) * scale, stroke.count)) {
        Vec3 across, up;
        side.prims.push_back({p.at, p.at, p.normal, p.normal});
        if (made->sides.size() > before) p.normal = Mirrored(p.normal);
        VentAxes(p, stroke.turn, &across, &up, stroke.slopeUp);
        if (made->sides.size() > before) across = Mirrored(across), up = Mirrored(up);
        if (made->sides.size() > before && stroke.kind == "mark" && stroke.shape == "text") across = across * -1.0f;  // (letters read the right way round on both sides)
        side.axes.emplace_back(across, up);
      }
    } else if (stroke.kind == "bolts") {
      for (const PaintPoint& p : Bolts(points, SpacingOf(stroke) * scale, stroke.count)) side.prims.push_back({p.at, p.at, p.normal, p.normal});
    } else {
      for (const std::vector<PaintPoint>& run : Runs(points)) {
        if (run.size() == 1) side.prims.push_back({run[0].at, run[0].at, run[0].normal, run[0].normal});
        for (size_t i = 1; i < run.size(); ++i) side.prims.push_back({run[i - 1].at, run[i].at, run[i - 1].normal, run[i].normal});
      }
      if (stroke.kind == "heat") {  // (how far along its path each piece is)
        side.along.assign(side.prims.size(), {0.0f, 0.0f});
        for (size_t i = 0, first = 0; i <= side.prims.size(); ++i) {
          if (i < side.prims.size() && (i == first || Same(side.prims[i - 1].b, side.prims[i].a))) continue;
          float total = 0, at = 0;
          for (size_t k = first; k < i; ++k) total += Length(side.prims[k].b - side.prims[k].a);
          for (size_t k = first; k < i; ++k) {
            const float len = Length(side.prims[k].b - side.prims[k].a);
            side.along[k] = {total > 0 ? at / total : 0.0f, total > 0 ? (at + len) / total : 1.0f};
            at += len;
          }
          first = i;
        }
      }
      if (stroke.kind == "contour") {  // (where its path begins and ends: its raised sides fade out past there)
        side.ends.assign(side.prims.size(), 0);
        for (size_t i = 0; i < side.prims.size(); ++i) {
          bool before = false, after = false;
          for (const Prim& o : side.prims) before = before || Same(o.b, side.prims[i].a), after = after || Same(o.a, side.prims[i].b);
          side.ends[i] = static_cast<uint8_t>((before ? 0 : 1) | (after ? 0 : 2));
        }
      }
    }
    Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
    for (const Prim& p : side.prims)
      for (const Vec3& e : {p.a, p.b}) {
        low = {std::min(low.x, e.x), std::min(low.y, e.y), std::min(low.z, e.z)};
        high = {std::max(high.x, e.x), std::max(high.y, e.y), std::max(high.z, e.z)};
      }
    const uint32_t which = static_cast<uint32_t>(made->sides.size());
    auto away = [](const Prim& p, Vec3 at) {
      const Vec3 along = p.b - p.a;
      return Length(p.a + along * std::clamp(Dot(at - p.a, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f) - at);
    };
    std::vector<uint32_t> close;
    for (size_t i = 0; i < triangles_.size() && !side.prims.empty(); ++i) {
      const Triangle& t = triangles_[i];
      if (!side.bones[surface_->bones[t.corner[0]]]) continue;
      const Vec3 a = surface_->points[t.corner[0]], b = surface_->points[t.corner[1]], c = surface_->points[t.corner[2]], middle = (a + b + c) * (1.0f / 3);
      const float size = std::sqrt(std::max({Dot(a - middle, a - middle), Dot(b - middle, b - middle), Dot(c - middle, c - middle)})), reach = round + t.texel * 4 + extent_ * 0.005f;
      const float most = size + reach;
      if (middle.x < low.x - most || middle.y < low.y - most || middle.z < low.z - most || middle.x > high.x + most || middle.y > high.y + most || middle.z > high.z + most) continue;
      close.clear();
      for (uint32_t k = 0; k < side.prims.size(); ++k)
        if (away(side.prims[k], middle) <= most) close.push_back(k);
      if (close.empty()) continue;
      const Vec3 ab = b - a, ac = c - a;
      const Vec3 du = (ab * (t.v[2] - t.v[0]) - ac * (t.v[1] - t.v[0])) * t.inverse, dv = (ac * (t.u[1] - t.u[0]) - ab * (t.u[2] - t.u[0])) * t.inverse;
      const float half = static_cast<float>(tile_) * 0.5f, span = (Length(du) + Length(dv)) * half;
      const auto [u0, u1] = std::minmax({t.u[0], t.u[1], t.u[2]});
      const auto [v0, v1] = std::minmax({t.v[0], t.v[1], t.v[2]});
      if (u1 - u0 > static_cast<float>(width_) * 4 || v1 - v0 > static_cast<float>(height_) * 4) continue;
      const float side1 = static_cast<float>(tile_);
      for (int ty = static_cast<int>(std::floor(v0 / side1)); ty <= static_cast<int>(std::floor(v1 / side1)); ++ty)
        for (int tx = static_cast<int>(std::floor(u0 / side1)); tx <= static_cast<int>(std::floor(u1 / side1)); ++tx) {
          const Vec3 at = a + du * ((static_cast<float>(tx) + 0.5f) * side1 - t.u[0]) + dv * ((static_cast<float>(ty) + 0.5f) * side1 - t.v[0]);
          Entry e;
          e.first = static_cast<uint32_t>(made->prims.size());
          for (const uint32_t k : close)
            if (away(side.prims[k], at) <= span + reach) made->prims.push_back(k);
          e.count = static_cast<uint32_t>(made->prims.size()) - e.first;
          if (!e.count) continue;
          const int down = height_ / tile_;
          e.tx = tx, e.ty = ty;
          e.tile = static_cast<uint32_t>((ty % down + down) % down * across_ + (tx % across_ + across_) % across_);
          e.triangle = static_cast<uint32_t>(i), e.side = which;
          made->entries.push_back(e);
        }
    }
    made->sides.push_back(std::move(side));
  }
  }
  std::stable_sort(made->entries.begin(), made->entries.end(), [](const Entry& a, const Entry& b) { return a.tile < b.tile; });
  return made;
}

float PaintSheet::Slack(const Made& made, const Side& side) const {
  const UnitStroke& s = made.of;
  return s.Area() ? side.slack : extent_ * 0.004f + (s.Brushed() ? s.size * 0.25f : s.Boxed() ? std::min(s.size, s.height) * 0.12f : s.size * 0.25f + made.slack);
}

// (DropAt's own bounds, the widest there can be, and a little more: a piece passed over for it would have been nothing there, or not the nearest)
float PaintSheet::Far2(const Made& made, const Side& side, float texel) const {
  const UnitStroke& s = made.of;
  float most = 0;
  if (s.kind == "contour") {
    const float r = std::max(s.size * 0.5f, texel * 1.3f), high = std::max({s.raise[0], s.raise[1], 0.0f});
    const float bevel = std::max({high, r * 0.8f, texel * 1.5f}), shade = std::max({high * 2.5f, r * 2, texel * 3});
    const float aside = r + std::max({bevel * 1.3f, shade, r * 0.7f}) + texel * 2, beyond = std::max(std::max(bevel, shade) * 1.5f, texel * 3);
    most = std::max(std::hypot(aside, beyond), aside * 2) + r + texel * 2;
  } else if (s.kind == "line") {
    const float r = std::max(s.size * 0.5f, texel * 1.3f);
    most = r + std::max(r * 0.7f, texel * 2);
  } else if (s.kind == "bolts") {
    const float r = std::max(s.size * 0.5f, texel * 1.2f);
    most = r + std::max(r * 0.5f, texel * 1.2f);
  } else {
    return 1e30f;
  }
  const float slack = Slack(made, side);
  return (most * most + slack * slack) * 1.01f;
}

// The stroke at a place of the surface. False: nothing of it there. (Whoever changes how wide a kind reaches here changes it in Far2 above too.)
bool PaintSheet::DropAt(const Made& made, const Entry& entry, Vec3 p, Vec3 n, float texel, float far2, Drop* drop) const {
  static const float kDark[3] = {0.02f, 0.02f, 0.022f}, kPale[3] = {0.86f, 0.87f, 0.88f};
  const UnitStroke& s = made.of;
  const Side& side = made.sides[entry.side];
  const bool own = s.color[0] >= 0;
  const float slack = Slack(made, side);
  float d = 1e30f, beside = 0;
  Vec3 off;
  size_t which = 0;
  const bool contour = s.kind == "contour";
  for (uint32_t k = entry.first; k < entry.first + entry.count; ++k) {
    const Prim& prim = side.prims[made.prims[k]];
    const Vec3 along = prim.b - prim.a;
    const float t = std::clamp(Dot(p - prim.a, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
    Vec3 v = p - (prim.a + along * t);
    if (Dot(v, v) > far2) continue;
    if (Dot(n, Normalize(Lerp(prim.na, prim.nb, t))) < 0.3f) continue;  // (the other face of a thin plate)
    const Vec3& flat = s.Area() ? prim.na : n;
    const float over = Dot(v, flat);
    if (std::fabs(over) > slack) continue;
    v = v - flat * over;
    const float away = Length(v);
    if (contour) {  // (past a corner both its pieces are as near: the one it lies further to the side of, so that the two sides meet there)
      const float l = std::fabs(Dot(v, Normalize(Cross(n, along)))), same = d * 1e-4f + extent_ * 1e-6f;
      if (away < d - same || (away <= d + same && l > beside)) d = away, off = v, which = made.prims[k], beside = l;
    } else if (away < d) {
      d = away, off = v, which = made.prims[k];
    }
  }
  if (d > 1e29f) return false;
  const Vec3 across = side.axes.empty() ? Vec3{} : side.axes[which].first, up = side.axes.empty() ? Vec3{} : side.axes[which].second;
  Drop o;
  const Vec3 out = d > 1e-9f ? off * (1 / d) : Vec3{};
  if (s.kind == "contour") {
    // An armour joint: a groove of its size, and from its edges each side rises to its own height over a bevel (a step where one stays low),
    // the low side shaded by the high one; past the ends of its path the rises fade.
    const Prim& prim = side.prims[which];
    const Vec3 along = prim.b - prim.a;
    const float span = Length(along), t = Dot(p - prim.a, along) / std::max(span * span, 1e-20f);
    const Vec3 lateral = Normalize(Cross(n, span > 1e-9f ? along * (1 / span) : out));
    const float lat = Dot(off, lateral);
    const uint8_t end = which < side.ends.size() ? side.ends[which] : 0;
    const bool past = (t < 0 && (end & 1)) || (t > 1 && (end & 2)), sharp = !past && std::fabs(lat) < d * 0.5f;
    const float x0 = sharp ? d * 0.5f : std::fabs(lat);  // (no side further than twice its width from the path: past a sharp corner, or on a face the path leaves steeply, it would run on)
    const Vec3 away = sharp ? out * 0.5f : lateral * (lat < 0 ? -1.0f : 1.0f);
    const bool left = (lat >= 0) != side.twin;  // (mirrored, its left is the other side's right)
    const float beyond = past ? std::sqrt(std::max(d * d - lat * lat, 0.0f)) : 0;
    const float r = std::max(s.size * 0.5f, texel * 1.3f), wall = std::clamp(texel * 1.8f, r * 0.5f, r), deep = s.depth * r * 0.9f;
    const float mine = left ? s.raise[0] : s.raise[1], theirs = left ? s.raise[1] : s.raise[0];
    const float bevel = std::max({mine, r * 0.8f, texel * 1.5f}), shade = std::max({theirs * 2.5f, r * 2, texel * 3});  // (a chamfer of about 45 degrees)
    const float fade = 1 - Step(beyond / std::max(std::max(bevel, shade) * 1.5f, texel * 3));
    if (x0 > r + std::max({mine > 0 ? bevel * 1.3f : 0.0f, theirs > mine ? shade : 0.0f, r * 0.7f}) + texel * 2 || (fade <= 0 && d > r + texel * 2)) return false;
    const float u = (d - (r - wall)) / wall, in = 1 - Step(u), x = std::max(x0 - r, 0.0f);
    o.height = -deep * in;
    o.slope = out * (deep * StepSlope(u) / wall);
    if (mine > 0) {
      const float k = x / bevel, high = mine * fade;
      o.height += high * Step(k);
      o.slope = o.slope + away * (high * StepSlope(k) / bevel);
      o.Colour(s.edge * 0.4f * Step((k - 0.45f) / 0.45f) * (1 - Step((k - 1) / 0.35f)) * fade, kPale);  // (a thin worn line along its top)
    }
    if (theirs > mine) o.Colour(0.4f * std::min((theirs - mine) / r, 1.0f) * (1 - Step(x / shade)) * fade * (1 - in), kDark);
    if (own) o.Colour(in, s.color);
    else o.Colour(0.62f * std::min(std::fabs(s.depth), 1.0f) * in, kDark);
    o.weight = std::max(in, mine > 0 ? 0.3f * fade : 0.0f) + 0.01f, o.material = in;
  } else if (s.kind == "plating") {
    // Small raised plates on a dark bed, in rows along the area's long way (made.rows, made.cuts); cybran: chamfered, some with a corner
    // stepped down (an L) or a step across; uef: rectangles with a row of rivets along each long side.
    float way[2];
    const float fx = Dot(off, across), fy = Dot(off, up), e = ShapeEdge(side.corners, fx, fy, way);
    if (e > 0 || made.rows.size() < 2) return false;
    const bool lup = made.longWay == 1;
    const float l = lup ? fy : fx, w = lup ? fx : fy;
    const Vec3 axisL = lup ? up : across, axisW = lup ? across : up;
    const long row = std::upper_bound(made.rows.begin(), made.rows.end(), w) - made.rows.begin() - 1;
    if (row < 0 || row + 1 >= static_cast<long>(made.rows.size())) return false;
    const std::vector<float>& cut = made.cuts[static_cast<size_t>(row)];
    const long j = std::upper_bound(cut.begin(), cut.end(), l) - cut.begin() - 1;
    if (j < 0 || j + 1 >= static_cast<long>(cut.size())) return false;
    const float l0 = cut[static_cast<size_t>(j)], l1 = cut[static_cast<size_t>(j) + 1], w0 = made.rows[static_cast<size_t>(row)], w1 = made.rows[static_cast<size_t>(row) + 1];
    const uint32_t h = Mix(Mix(static_cast<uint32_t>(s.seed), static_cast<uint32_t>(row)), static_cast<uint32_t>(j));
    const float half = std::max(s.gap * 0.5f, texel * 0.75f);
    struct Edge {
      float d;
      Vec3 out;
    };
    auto box = [&](float a0, float a1, float b0, float b1, float inset, float chamfer) {  // (how far out of it, and which way is out)
      const float cl = (a0 + a1) * 0.5f, cw = (b0 + b1) * 0.5f, dl = std::fabs(l - cl) - ((a1 - a0) * 0.5f - inset), dw = std::fabs(w - cw) - ((b1 - b0) * 0.5f - inset);
      const float sl = l < cl ? -1.0f : 1.0f, sw = w < cw ? -1.0f : 1.0f;
      Edge o2 = dl > dw ? Edge{dl, axisL * sl} : Edge{dw, axisW * sw};
      if (chamfer > 0)
        if (const float c = (dl + dw + chamfer) * 0.7071f; c > o2.d) o2 = {c, (axisL * sl + axisW * sw) * 0.7071f};
      return o2;
    };
    const bool cyb = s.style != "uef";
    const float small = std::min(l1 - l0, w1 - w0), chamfer = cyb ? small * (0.2f + 0.2f * Share(Mix(h, 7))) : 0;
    float lift = 1 - std::clamp(s.uneven, 0.0f, 1.0f) * 0.6f * Share(Mix(h, 3));
    Edge edge = box(l0, l1, w0, w1, half, chamfer);
    if (cyb && Share(Mix(h, 1)) < 0.3f) {  // a corner of it a plate of its own, lower: an L
      const uint32_t q = Mix(h, 2);
      const float nl = (l1 - l0) * (0.3f + 0.25f * Share(Mix(h, 4))), nw = (w1 - w0) * (0.4f + 0.2f * Share(Mix(h, 5)));
      const float a0 = q & 1 ? l1 - nl : l0, a1 = q & 1 ? l1 : l0 + nl, b0 = q & 2 ? w1 - nw : w0, b1 = q & 2 ? w1 : w0 + nw;
      if (l >= a0 && l <= a1 && w >= b0 && w <= b1) {
        edge = box(a0, a1, b0, b1, half, chamfer * 0.5f), lift *= 0.45f;
      } else {
        const Edge notch = box(a0 - half * 2, a1 + half * 2, b0 - half * 2, b1 + half * 2, half, 0);
        if (-notch.d > edge.d) edge = {-notch.d, notch.out * -1.0f};
      }
    }
    if (const float a = e + half; a > edge.d) edge = {a, across * way[0] + up * way[1]};  // (cut by the area's edge)
    const float bevel = std::max({s.raise[0] * lift, s.gap * 0.6f, texel * 1.5f}), raise = s.raise[0] * lift;
    if (edge.d > 0) {  // the bed between them
      o.height = -s.depth * half;
      o.Colour(0.6f, kDark);
    } else {
      const float k = -edge.d / bevel;
      o.height = raise * Step(k);
      o.slope = edge.out * (-raise * StepSlope(k) / bevel);
      if (cyb && Share(Mix(h, 1)) >= 0.3f && Share(Mix(h, 6)) < 0.3f) {  // a step across it
        const float at = l0 + (l1 - l0) * (0.3f + 0.4f * Share(Mix(h, 8))), side2 = Share(Mix(h, 9)) < 0.5f ? 1.0f : -1.0f, q = ((l - at) * side2) / bevel + 0.5f;
        o.height += raise * 0.6f * Step(q);
        o.slope = o.slope + axisL * (side2 * raise * 0.6f * StepSlope(q) / bevel);
      }
      const float rr = std::max(s.gap * 0.6f, texel * 1.2f);
      if (!cyb && w1 - w0 > half * 2 + rr * 7) {  // rivets along its long sides
        const float from = l0 + half + rr * 2.5f, to = l1 - half - rr * 2.5f;
        if (to > from) {
          const int n2 = std::max(static_cast<int>((to - from) / (rr * 5)), 0);
          const float step = n2 ? (to - from) / static_cast<float>(n2) : 0, at = n2 ? from + std::round(std::clamp((l - from) / step, 0.0f, static_cast<float>(n2))) * step : (from + to) * 0.5f;
          const float rw = std::fabs(w - (w0 + half + rr * 2.2f)) < std::fabs(w - (w1 - half - rr * 2.2f)) ? w0 + half + rr * 2.2f : w1 - half - rr * 2.2f;
          const float dl = l - at, dw = w - rw, dd = std::sqrt(dl * dl + dw * dw);
          if (dd < rr) {
            o.height += rr * 0.5f * (1 - dd * dd / (rr * rr));
            o.slope = o.slope - (axisL * dl + axisW * dw) * (1.0f / rr);
            o.Colour(s.edge * 0.3f, kPale);
          }
        }
      }
      o.Colour(s.edge * 0.35f * Step((k - 0.45f) / 0.45f) * (1 - Step((k - 1) / 0.35f)), kPale);
      if (own) o.Colour(0.9f, s.color);
      else o.Colour(0.08f * std::clamp(s.uneven, 0.0f, 1.0f) * Share(Mix(h, 10)), kDark);
    }
    o.army = 1, o.material = 1, o.weight = 1.01f, o.flat = s.plain;
  } else if (s.kind == "line") {
    const float r = std::max(s.size * 0.5f, texel * 1.3f), wall = std::clamp(texel * 1.8f, r * 0.5f, r), band = std::max(r * 0.7f, texel * 2);  // (narrower ones would step where they slant)
    if (d > r + band) return false;
    const float u = (d - (r - wall)) / wall, in = 1 - Step(u), deep = s.depth * std::max(s.size * 0.5f, texel * 0.8f) * 0.9f;
    o.height = -deep * in;
    o.slope = out * (deep * StepSlope(u) / wall);
    const float x = (d - r) / band;
    if (x > 0) o.Colour((s.depth > 0 ? s.edge * 0.4f : 0.25f) * (1 - std::fabs(2 * x - 1)), s.depth > 0 ? kPale : kDark);
    if (s.depth < 0) o.Colour(s.edge * 0.3f * in, kPale);
    else if (!own) o.Colour(0.62f * std::min(s.depth, 1.0f) * in, kDark);
    if (own) o.Colour(in, s.color);
    o.weight = in + 0.01f, o.material = in;
  } else if (s.kind == "bolts") {
    const float r = std::max(s.size * 0.5f, texel * 1.2f), wall = std::clamp(texel * 0.8f, r * 0.45f, r), band = std::max(r * 0.5f, texel * 1.2f);
    if (d > r + band) return false;
    const float u = (d - (r - wall)) / wall, in = 1 - Step(u), high = s.depth * r * 0.6f;
    o.height = high * in;
    o.slope = out * (-high * StepSlope(u) / wall);
    o.flat = in;
    if (d > r - wall * 0.3f) o.Colour(0.55f * std::min(std::fabs(s.depth), 1.0f) * std::clamp(1 - (d - r) / band, 0.0f, 1.0f), kDark);
    if (!own) o.Colour(s.edge * 0.25f * in, kPale);
    else o.Colour(in, s.color);
    o.weight = in + 0.01f, o.material = in;
  } else if (s.kind == "vent") {
    const float x = Dot(off, across), y = Dot(off, up), rim = std::clamp(texel * 1.6f, std::min(s.size, s.height) * 0.11f, std::min(s.size, s.height) * 0.3f);
    const float dx = std::fabs(x) - s.size * 0.5f, dy = std::fabs(y) - s.height * 0.5f, edge = std::max(dx, dy);
    if (edge > rim * 0.8f) return false;
    const Vec3 outward = dx > dy ? across * (x < 0 ? -1.0f : 1.0f) : up * (y < 0 ? -1.0f : 1.0f);
    if (edge > 0) {  // the shade round it
      o.Colour(0.4f * (1 - edge / (rim * 0.8f)), kDark);
      o.weight = 0.01f;
    } else if (edge > -rim) {  // its raised rim
      const float k = -edge / rim, high = 0.4f * rim * s.depth;
      o.height = high * std::sin(k * 3.14159f);
      o.slope = outward * (-high * 3.14159f / rim * std::cos(k * 3.14159f));
      o.flat = 1, o.weight = 1, o.material = 1;
      if (own) o.Colour(0.9f, s.color);
      else o.Colour(s.edge * 0.3f * std::sin(k * 3.14159f), kPale);
    } else {  // the slats: each leans back under the one above it, a dark gap between them
      const float span = std::max(s.height - rim * 2, 1e-9f), period = span / static_cast<float>(std::max(s.slats, 1)), along = (y + span * 0.5f) / period, ph = along - std::floor(along);
      const float seen = std::clamp(period / std::max(texel, 1e-9f) / 4, 0.0f, 1.0f), soft = std::max(texel / period, 0.02f);
      const float gap = Step((ph - 0.7f) / soft + 0.5f) * (1 - Step((ph - 1) / soft + 1));
      o.slope = up * (-0.75f * s.depth * (1 - gap) * seen);
      o.height = -0.25f * s.depth * period * (ph + gap);
      o.flat = 1, o.weight = 2, o.material = 1 - gap;
      const float dark = 0.5f + (0.22f + 0.2f * ph + (0.95f - 0.22f - 0.2f * ph) * gap - 0.5f) * seen;
      o.cover = dark;
      for (int c = 0; c < 3; ++c) o.color[c] = own ? s.color[c] * (1 - gap) : kDark[c];
      if (own) o.cover = std::max(0.9f, gap);
    }
  } else if (s.kind == "mark") {
    const float x = Dot(off, across), y = Dot(off, up);
    if (std::fabs(x) > s.size * 0.5f + texel * 1.5f || std::fabs(y) > s.height * 0.5f + texel * 1.5f) return false;
    const MarkInk ink = MarkAt(s, x, y, extent_ * 0.0022f);
    const float* rgb = ink.second ? s.color2 : s.color;
    if (ink.cover > 0 && rgb[0] >= 0) o.Colour(ink.cover, rgb);
    o.material = o.army = ink.cover, o.weight = 0.01f + ink.cover;
  } else if (s.kind == "fill") {
    float way[2];
    const float e = ShapeEdge(side.corners, Dot(off, across), Dot(off, up), way), soft = s.softness * side.narrow * 0.5f, wall = std::max({std::min(extent_ * 0.004f, side.narrow * 0.2f), soft, texel * 1.5f}), band = std::max(wall * 0.7f, texel * 1.5f);
    if (e > (s.depth != 0 ? band : 0)) return false;
    const float in = e > 0 ? 0 : soft > 0 ? Step(-e / soft) : 1;  // (sharp: PaintTile takes the mean over the pixel)
    if (s.depth != 0) {
      const float u = e / wall + 1, down = 1 - Step(u), deep = s.depth * wall * 0.9f, x = e / band;
      o.height = -deep * down;
      o.slope = (across * way[0] + up * way[1]) * (deep * StepSlope(u) / wall);
      if (own) o.Colour(in, s.color);
      else if (s.depth > 0) o.Colour(0.62f * std::min(s.depth, 1.0f) * 4 * down * (1 - down) * in, kDark);
      else o.Colour(s.edge * 0.4f * 4 * down * (1 - down) * in, kPale);
      if (x > 0) o.Colour((s.depth > 0 ? s.edge * 0.4f : 0.4f) * (1 - x), s.depth > 0 ? kPale : kDark);
    } else if (own) {
      o.Colour(in, s.color);
    }
    o.army = in, o.material = in, o.weight = in + 0.01f, o.flat = s.plain * in;
  } else if (s.kind == "heat") {
    // Metal stained by heat: from the nozzle (its first place) out, soot, then the colours a hot plate takes as it cools, blue, purple,
    // straw, fading to nothing at its last place.
    const float r = std::max(s.size * 0.5f, texel * 0.8f), inner = std::min(r * (1 - s.softness), r - texel);
    const float in = 1 - Step((d - inner) / (r - inner));
    if (in <= 0) return false;
    const Prim& prim = side.prims[which];
    const Vec3 way = prim.b - prim.a;
    const float t = std::clamp(Dot(p - prim.a, way) / std::max(Dot(way, way), 1e-20f), 0.0f, 1.0f);
    const float far = which < side.along.size() ? side.along[which].first + (side.along[which].second - side.along[which].first) * t : 0;
    static const float kStops[6][5] = {{0, 0.03f, 0.03f, 0.035f, 0.92f}, {0.15f, 0.06f, 0.08f, 0.16f, 0.88f}, {0.35f, 0.10f, 0.17f, 0.44f, 0.82f},
                                        {0.55f, 0.36f, 0.15f, 0.40f, 0.78f}, {0.76f, 0.60f, 0.43f, 0.17f, 0.7f}, {1, 0.60f, 0.43f, 0.17f, 0}};
    size_t k = 0;
    while (k < 4 && far > kStops[k + 1][0]) ++k;
    const float m = std::clamp((far - kStops[k][0]) / (kStops[k + 1][0] - kStops[k][0]), 0.0f, 1.0f);
    float rgb[3];
    for (int c = 0; c < 3; ++c) rgb[c] = kStops[k][c + 1] + (kStops[k + 1][c + 1] - kStops[k][c + 1]) * m;
    o.Colour((kStops[k][4] + (kStops[k + 1][4] - kStops[k][4]) * m) * in * std::clamp(s.amount * 1.5f, 0.0f, 1.0f), rgb);
    o.army = in, o.material = in, o.weight = in;
  } else {  // brush
    const float r = std::max(s.size * 0.5f, texel * 0.8f), inner = std::min(r * (1 - s.softness), r - texel);
    const float in = 1 - Step((d - inner) / (r - inner));
    if (in <= 0) return false;
    if (own) o.Colour(in, s.color);
    o.army = in, o.material = in, o.weight = in;
  }
  if (o.weight <= drop->weight) return false;
  *drop = o;
  return true;
}

struct PaintSheet::Pixel {
  float color[4] = {}, slope[2] = {}, height = 0, flat = 0, rough = 0, metal = 0, material = 0, army = 0, armyCover = 0, tint[3] = {1, 1, 1}, sharpen = 0;
};

// The pixels of a triangle within a tile: which one there, and the shares of its three corners.
template <class F>
void PaintSheet::Each(const Entry& e, F&& pixel) const {
  const Triangle& t = triangles_[e.triangle];
  const auto [u0, u1] = std::minmax({t.u[0], t.u[1], t.u[2]});
  const auto [v0, v1] = std::minmax({t.v[0], t.v[1], t.v[2]});
  const int left = e.tx * tile_, top = e.ty * tile_;
  for (int y = std::max(top, static_cast<int>(std::floor(v0))); y < std::min(top + tile_, static_cast<int>(std::floor(v1)) + 1); ++y)
    for (int x = std::max(left, static_cast<int>(std::floor(u0))); x < std::min(left + tile_, static_cast<int>(std::floor(u1)) + 1); ++x) {
      const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
      const float b = ((px - t.u[0]) * (t.v[2] - t.v[0]) - (t.u[2] - t.u[0]) * (py - t.v[0])) * t.inverse;
      const float c = ((t.u[1] - t.u[0]) * (py - t.v[0]) - (px - t.u[0]) * (t.v[1] - t.v[0])) * t.inverse, a = 1 - b - c;
      if (b < -1e-4f || c < -1e-4f || a < -1e-4f) continue;
      pixel(static_cast<size_t>(y - top) * static_cast<size_t>(tile_) + static_cast<size_t>(x - left), a, b, c);
    }
}

const UnitFaces& PaintSheet::Faces() const {
  if (!faces_) {
    const auto faces = std::make_shared<UnitFaces>(*surface_, 1.0f, extent_);
    faces->FindEdges(*surface_);
    faces_ = faces;
  }
  return *faces_;
}

void PaintSheet::LayFinish(const Made& made, uint32_t tile, float strength, const std::vector<float>& worn, std::vector<Pixel>* pixels) const {
  auto e = std::lower_bound(made.entries.begin(), made.entries.end(), tile, [](const Entry& a, uint32_t t) { return a.tile < t; });
  std::vector<bool> done(pixels->size(), false);
  const MetalFinish& f = made.of.finish;
  const float part = strength * made.of.strength;
  for (; e != made.entries.end() && e->tile == tile; ++e) {
    const Triangle& t = triangles_[e->triangle];
    const render::UnitSurface& s = *surface_;
    const int number = faces_->Of(t.number);
    const UnitFace* face = number < 0 ? nullptr : &faces_->All()[static_cast<size_t>(number)];
    Each(*e, [&](size_t at, float a, float b, float c) {
      if (done[at]) return;
      done[at] = true;
      auto mix = [&](const std::vector<Vec3>& of) { return of[t.corner[0]] * a + of[t.corner[1]] * b + of[t.corner[2]] * c; };
      MetalFinish g = f;  // (the wear brush's: more or less of the wear here)
      if (const float w = worn[at]; w != 0) {
        const float k = w > 0 ? 1 + 1.6f * w : 1 + w;
        g.chips *= k, g.scratches *= k, g.grime *= k;
        if (w > 0) g.width *= 1 + 0.7f * w;
      }
      FinishSpot o = FinishAt(g, face, number, mix(s.points), Normalize(mix(s.normals)), t.texel, made.measure, made.of.roughness, made.of.metal);
      if (f.sharpen > 0) {  // a grain as fine as the pixels; the rest of the sharpening is done on the finished colour (kLay)
        const uint32_t h = (static_cast<uint32_t>(at) * 0x9E3779B1u ^ (tile + 1) * 0x85EBCA77u ^ static_cast<uint32_t>(f.seed) * 0x27D4EB2Fu), q = (h ^ h >> 15) * 0x2C1B3C6Du, k = (q ^ q >> 12) * 0x297A2D39u;
        const float fine = (static_cast<float>(k & 255) + static_cast<float>(k >> 8 & 255) + static_cast<float>(k >> 16 & 255) - 382.5f) / 128 * f.sharpen;  // (about 1 strong)
        for (float& c : o.tint) c = std::clamp(c * (1 + 0.04f * fine), 0.0f, 1.99f);
        o.rough = std::clamp(o.rough + 0.022f * fine, 0.12f, 0.9f);
      }
      Pixel& p = (*pixels)[at];
      const float bare = o.bare * part, m = o.cover * part;
      for (size_t k = 0; k < 3; ++k) {
        const float tint = 1 + (o.tint[k] - 1) * part;
        p.tint[k] *= tint;
        p.color[k] = p.color[k] * tint * (1 - bare) + f.steel[k] * bare;
      }
      p.color[3] = p.color[3] * (1 - bare) + bare;
      p.sharpen = std::max(p.sharpen, f.sharpen * part);
      p.slope[0] -= Dot(o.slope, Normalize(mix(s.tangents))) * part, p.slope[1] -= Dot(o.slope, Normalize(mix(s.binormals))) * part;
      p.rough = p.rough * (1 - m) + o.rough * m, p.metal = p.metal * (1 - m) + o.metal * m, p.material = p.material * (1 - m) + m;
      p.army *= 1 - bare, p.armyCover = p.armyCover * (1 - bare) + bare;
    });
  }
}

void PaintSheet::LaySeams(const Made& made, uint32_t tile, float strength, std::vector<Pixel>* pixels) const {
  auto e = std::lower_bound(made.entries.begin(), made.entries.end(), tile, [](const Entry& a, uint32_t t) { return a.tile < t; });
  std::vector<bool> done(pixels->size(), false);
  const float part = strength * made.of.strength;
  for (; e != made.entries.end() && e->tile == tile; ++e) {
    const Triangle& t = triangles_[e->triangle];
    const render::UnitSurface& s = *surface_;
    const int number = faces_->Of(t.number);
    const UnitFace& face = faces_->All()[static_cast<size_t>(number)];
    const FaceSeams& laid = *made.seams.at(number);
    if (laid.pieces.empty()) continue;
    Each(*e, [&](size_t at, float a, float b, float c) {
      if (done[at]) return;
      done[at] = true;
      auto mix = [&](const std::vector<Vec3>& of) { return of[t.corner[0]] * a + of[t.corner[1]] * b + of[t.corner[2]] * c; };
      const Vec3 v = mix(s.points) - face.middle;
      const SeamSpot o = SeamsAt(made.of.seams, laid, Dot(v, face.across), Dot(v, face.up), t.texel, made.measure);
      if (o.tint == 1 && o.slope[0] == 0 && o.slope[1] == 0) return;
      Pixel& p = (*pixels)[at];
      const float tint = 1 + (o.tint - 1) * part;
      for (size_t k = 0; k < 3; ++k) p.tint[k] = std::min(p.tint[k] * tint, 1.99f), p.color[k] *= tint;
      const Vec3 slope = face.across * o.slope[0] + face.up * o.slope[1];
      p.slope[0] -= Dot(slope, Normalize(mix(s.tangents))) * part, p.slope[1] -= Dot(slope, Normalize(mix(s.binormals))) * part;
    });
  }
}

// What the strokes have drawn on the faces that have seams: grooves, bolts, vents, sunk, raised and plain fields.
std::map<int, SeamMarks> PaintSheet::MarksOn(const Made& seams, const std::vector<std::pair<std::shared_ptr<const Made>, float>>& strokes) const {
  std::map<int, SeamMarks> out;
  for (const auto& [made, strength] : strokes) {
    const UnitStroke& s = made->of;
    if (s.Over() || s.Brushed() || s.kind == "mark" || (s.kind == "fill" && s.depth == 0 && s.plain < 0.5f)) continue;
    for (const Side& side : made->sides)
      for (size_t i = 0; i < side.prims.size(); ++i) {
        const Prim& prim = side.prims[i];
        const float r = s.size * 0.5f, off = extent_ * 0.004f + (s.Area() ? side.slack : r), wide = s.Area() ? extent_ : s.kind == "vent" ? std::hypot(s.size, s.height) : r;
        for (const auto& [number, laid] : seams.seams) {
          const UnitFace& face = faces_->All()[static_cast<size_t>(number)];
          if (!side.bones[static_cast<size_t>(std::clamp(face.bone, 0, 255))] || Dot(prim.na, face.normal) < 0.8f) continue;
          const Vec3 a = prim.a - face.middle, b = prim.b - face.middle;
          if (std::min(std::fabs(Dot(a, face.normal)), std::fabs(Dot(b, face.normal))) > off) continue;
          const FlatPoint p = {Dot(a, face.across), Dot(a, face.up)}, q = {Dot(b, face.across), Dot(b, face.up)};
          if (std::min(p[0], q[0]) > face.wide * 0.5f + wide || std::max(p[0], q[0]) < face.wide * -0.5f - wide || std::min(p[1], q[1]) > face.high * 0.5f + wide || std::max(p[1], q[1]) < face.high * -0.5f - wide) continue;
          SeamMarks& m = out[number];
          if (side.axes.empty()) {
            m.bars.push_back({p, q, r});
            continue;
          }
          std::vector<FlatPoint> field;
          const auto& [across, up] = side.axes[i];
          auto corner = [&, &across = across, &up = up](float x, float y) {
            const Vec3 at = a + across * x + up * y;
            field.push_back({Dot(at, face.across), Dot(at, face.up)});
          };
          if (s.Area())
            for (const auto& c : side.corners) corner(c[0], c[1]);
          else
            for (int k = 0; k < 4; ++k) corner(k == 0 || k == 3 ? s.size * -0.5f : s.size * 0.5f, k < 2 ? s.height * -0.5f : s.height * 0.5f);
          for (size_t k = 0; k < field.size(); ++k) m.bars.push_back({field[k], field[(k + 1) % field.size()], extent_ * 0.0005f});
          m.fields.push_back(std::move(field));
        }
      }
  }
  return out;
}

// What a stroke leaves in a tile, whatever lies under or over it.
void PaintSheet::Work(const Made& made, uint32_t tile, std::vector<Drop>* scratch, std::vector<Laid>* laid) const {
  const size_t count = static_cast<size_t>(tile_) * static_cast<size_t>(tile_);
  std::vector<Drop>& drops = *scratch;
  drops.assign(count, Drop());
  for (auto e = std::lower_bound(made.entries.begin(), made.entries.end(), tile, [](const Entry& a, uint32_t t) { return a.tile < t; }); e != made.entries.end() && e->tile == tile; ++e) {
    const Triangle& t = triangles_[e->triangle];
    const render::UnitSurface& s = *surface_;
    const Side& side = made.sides[e->side];
    const float far2 = Far2(made, side, t.texel);
    auto off = [&](Vec3 p) {
      for (uint32_t k = e->first; k < e->first + e->count; ++k) {
        const Prim& prim = side.prims[made.prims[k]];
        const Vec3 along = prim.b - prim.a, v = p - (prim.a + along * std::clamp(Dot(p - prim.a, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f));
        if (Dot(v, v) <= far2) return false;
      }
      return true;
    };
    Each(*e, [&](size_t at, float a, float b, float c) {
        auto mix = [&](const std::vector<Vec3>& of) { return of[t.corner[0]] * a + of[t.corner[1]] * b + of[t.corner[2]] * c; };
        // the mean of four places in the pixel: a slanted edge does not step
        const Vec3 middle = mix(s.points);
        if (far2 < 1e29f && off(middle)) return;
        const Vec3 n = Normalize(mix(s.normals));
        const Vec3 ab = s.points[t.corner[1]] - s.points[t.corner[0]], ac = s.points[t.corner[2]] - s.points[t.corner[0]];
        const Vec3 du = (ab * (t.v[2] - t.v[0]) - ac * (t.v[1] - t.v[0])) * t.inverse, dv = (ac * (t.u[1] - t.u[0]) - ab * (t.u[2] - t.u[0])) * t.inverse;
        static const float kIn[4][2] = {{-0.125f, -0.375f}, {0.375f, -0.125f}, {0.125f, 0.375f}, {-0.375f, 0.125f}};
        Drop mean;
        if (Drop d; !made.of.Area() && !DropAt(made, *e, middle, n, t.texel, far2, &d)) return;  // (off it)
        mean.weight = 0;
        for (const auto& in : kIn) {
          Drop d;
          if (!DropAt(made, *e, middle + du * in[0] + dv * in[1], n, t.texel, far2, &d)) continue;
          for (int k = 0; k < 3; ++k) mean.color[k] += d.color[k] * d.cover;
          mean.cover += d.cover, mean.slope = mean.slope + d.slope * 0.25f, mean.height += d.height * 0.25f, mean.flat += d.flat * 0.25f;
          mean.material += d.material * 0.25f, mean.army += d.army * 0.25f, mean.weight += d.weight * 0.25f;
        }
        if (mean.weight <= 0 || mean.weight <= drops[at].weight) return;
        for (float& k : mean.color) k = mean.cover > 0 ? k / mean.cover : 0;
        mean.cover *= 0.25f;
        drops[at] = mean;
        drops[at].slope = {-Dot(mean.slope, Normalize(mix(s.tangents))), -Dot(mean.slope, Normalize(mix(s.binormals))), 0};  // (from here along the texture's u and v)
    });
  }
  laid->clear();
  laid->reserve(static_cast<size_t>(std::count_if(drops.begin(), drops.end(), [](const Drop& d) { return d.weight > 0; })));
  for (size_t i = 0; i < count; ++i)
    if (const Drop& d = drops[i]; d.weight > 0) laid->push_back({static_cast<uint32_t>(i), d.cover, {d.color[0], d.color[1], d.color[2]}, d.slope.x, d.slope.y, d.height, d.flat, d.material, d.army});
}

void PaintSheet::PaintTile(uint32_t tile, const std::vector<std::pair<const Made*, float>>& strokes) {
  const size_t count = static_cast<size_t>(tile_) * static_cast<size_t>(tile_);
  std::vector<Pixel> pixels(count);
  std::vector<Drop> scratch;
  std::vector<Laid> once;
  // [kept] Worked out again and again, a stroke drawn or dragged over many others would wait for all of them at each step. From the second time a
  // tile is painted on (a unit only opened and looked at keeps nothing) each stroke's part of it is kept, for as long as the stroke is as it is.
  Kept& kept = kept_[tile];
  const bool keep = kept.painted++ > 0;
  kept.when = round_;
  std::map<uint64_t, std::vector<Laid>> had;
  had.swap(kept.strokes);
  std::vector<float> worn(count, 0.0f);  // the wear brushes' first, wherever they are: more (up to 1) or less (down to -1) of the finish's wear
  for (int pass = 0; pass < 2; ++pass)
  for (const auto& [made, strength] : strokes) {
    if ((made->of.kind == "wear") != (pass == 0)) continue;
    auto e = std::lower_bound(made->entries.begin(), made->entries.end(), tile, [](const Entry& a, uint32_t t) { return a.tile < t; });
    if (e == made->entries.end() || e->tile != tile) continue;
    if (made->of.kind == "finish") {
      LayFinish(*made, tile, strength, worn, &pixels);
      continue;
    }
    if (made->of.kind == "seams") {
      LaySeams(*made, tile, strength, &pixels);
      continue;
    }
    std::vector<Laid>* laid = &once;
    if (keep) {
      laid = &kept.strokes[made->number];
      if (const auto was = had.find(made->number); was != had.end()) laid->swap(was->second);
      else Work(*made, tile, &scratch, laid);
    } else {
      Work(*made, tile, &scratch, laid);
    }
    const UnitStroke& of = made->of;
    if (pass == 0) {
      for (const Laid& d : *laid) worn[d.at] = std::clamp(worn[d.at] + of.amount * d.material * strength * of.strength, -1.0f, 1.0f);
      continue;
    }
    for (const Laid& d : *laid) {
      Pixel& p = pixels[d.at];
      const float part = strength * of.strength, cover = d.cover * part, flat = d.flat * part;
      for (int c = 0; c < 4; ++c) p.color[c] = p.color[c] * (1 - cover) + (c < 3 ? d.color[c] : 1.0f) * cover;
      for (float& t : p.tint) t = t * (1 - cover) + cover;
      p.slope[0] = p.slope[0] * (1 - flat) + d.leanU * part;
      p.slope[1] = p.slope[1] * (1 - flat) + d.leanV * part;
      p.height = p.height * (1 - flat) + d.height * part;
      p.flat = p.flat * (1 - flat) + flat;
      if (of.roughness >= 0 || of.metal >= 0) {
        const float m = d.material * part;
        p.rough = p.rough * (1 - m) + (of.roughness >= 0 ? of.roughness : 0.5f) * m;
        p.metal = p.metal * (1 - m) + std::max(of.metal, 0.0f) * m;
        p.material = p.material * (1 - m) + m;
      }
      // (a colour painted over the army's colour takes its place)
      if (const int army = of.kind == "heat" ? 0 : of.army >= 0 ? of.army : of.color[0] >= 0 ? 0 : -1; army >= 0) {  // (a heat stain: where it covers)
        const float m = (of.kind == "brush" ? d.army : of.kind == "heat" ? d.cover : d.material) * part;
        p.army = p.army * (1 - m) + static_cast<float>(army) * m;
        p.armyCover = p.armyCover * (1 - m) + m;
      }
    }
  }
  kept.bytes = 0;
  for (const auto& [number, laid] : kept.strokes) kept.bytes += laid.capacity() * sizeof(Laid) + 64;
  auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v * 255 + 0.5f, 0.0f, 255.0f)); };
  auto about = [](float v) { return static_cast<uint8_t>(std::clamp(128 + v * 127 + (v < 0 ? -0.5f : 0.5f), 1.0f, 255.0f)); };
  const size_t x0 = tile % static_cast<uint32_t>(across_) * static_cast<size_t>(tile_), y0 = tile / static_cast<uint32_t>(across_) * static_cast<size_t>(tile_);
  for (size_t i = 0; i < count; ++i) {
    const size_t to = ((y0 + i / static_cast<size_t>(tile_)) * static_cast<size_t>(width_) + x0 + i % static_cast<size_t>(tile_)) * 4;
    const Pixel& p = pixels[i];
    if (!pictures_[Color].empty()) {
      const float one = p.color[3] > 0 ? 1 / p.color[3] : 0;
      const uint8_t v[4] = {byte(p.color[0] * one), byte(p.color[1] * one), byte(p.color[2] * one), byte(p.color[3])};
      std::memcpy(&pictures_[Color][to], v, 4);
    }
    if (!pictures_[Tint].empty()) {
      const uint8_t v[4] = {byte(p.tint[0] * 0.50196f), byte(p.tint[1] * 0.50196f), byte(p.tint[2] * 0.50196f), byte(p.sharpen / 3)};
      std::memcpy(&pictures_[Tint][to], v, 4);
    }
    if (!pictures_[Relief].empty()) {
      const float one = 1 / std::sqrt(1 + p.slope[0] * p.slope[0] + p.slope[1] * p.slope[1]);
      const uint8_t v[4] = {about(p.slope[0] * one), about(p.slope[1] * one), about(p.height / (extent_ * 0.01f)), byte(p.flat)};
      std::memcpy(&pictures_[Relief][to], v, 4);
    }
    if (!pictures_[Material].empty()) {
      const float one = p.material > 0 ? 1 / p.material : 0;
      const uint8_t v[4] = {byte(p.rough * one), byte(p.metal * one), about(2 * p.army - p.armyCover), byte(p.material)};
      std::memcpy(&pictures_[Material][to], v, 4);
    }
  }
}

// Past so much of it what was painted longest ago is let go, down to three quarters.
void PaintSheet::LetKeptGo() {
  constexpr size_t kMost = size_t{256} << 20;
  size_t bytes = 0;
  for (const Kept& k : kept_) bytes += k.bytes;
  if (bytes <= kMost) return;
  std::vector<Kept*> old;
  for (Kept& k : kept_)
    if (k.bytes) old.push_back(&k);
  std::sort(old.begin(), old.end(), [](const Kept* a, const Kept* b) { return a->when < b->when; });
  for (Kept* k : old) {
    if (bytes <= kMost / 4 * 3) break;
    bytes -= k->bytes;
    k->strokes.clear(), k->bytes = 0;
  }
}

void PaintSheet::FillGutter(uint32_t tile) {
  const int x0 = static_cast<int>(tile % static_cast<uint32_t>(across_)) * tile_, y0 = static_cast<int>(tile / static_cast<uint32_t>(across_)) * tile_;
  for (int y = y0; y < y0 + tile_; ++y)
    for (int x = x0; x < x0 + tile_; ++x) {
      const size_t to = static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x);
      const int way = near_[to], dx = (way >> 8) - 64, dy = (way & 255) - 64;
      if (!way || (!dx && !dy)) continue;
      const size_t from = static_cast<size_t>((y + dy + height_) % height_) * static_cast<size_t>(width_) + static_cast<size_t>((x + dx + width_) % width_);
      for (std::vector<uint8_t>& p : pictures_)
        if (!p.empty()) std::memcpy(&p[to * 4], &p[from * 4], 4);
    }
}

std::vector<PaintSheet::Rect> PaintSheet::Paint(const UnitPaint& paint, const render::Model& model) {
  std::vector<std::pair<std::shared_ptr<const Made>, float>> next;
  std::map<uint32_t, std::shared_ptr<const Made>> kept;
  for (const PaintLayer& layer : paint.layers)
    for (const UnitStroke& s : paint.strokes) {
      if (s.layer != layer.id) continue;
      const auto had = made_.find(s.id);
      bool same = false;
      if (had != made_.end() && had->second->scale == model.scale) {
        UnitStroke was = had->second->from;
        was.layer = s.layer;
        same = was == s;
      }
      const std::shared_ptr<const Made> made = same ? had->second : Make(s, model);
      kept[s.id] = made;
      if (layer.show && layer.strength > 0) next.emplace_back(made, layer.strength);
    }
  if (next == now_) return made_.swap(kept), std::vector<Rect>();
  std::set<uint32_t> dirty;
  // seams keep clear of what is drawn: only the faces where that changed are laid anew
  for (auto& [made, strength] : next) {
    if (made->of.kind != "seams") continue;
    const std::map<int, SeamMarks> marks = MarksOn(*made, next);
    std::vector<std::pair<int, SeamMarks>> other;
    for (const auto& [number, laid] : made->seams) {
      const auto m = marks.find(number);
      const SeamMarks is = m == marks.end() ? SeamMarks() : m->second;
      if (!(laid->marks == is)) other.emplace_back(number, is);
    }
    if (other.empty()) continue;
    const auto fresh = std::make_shared<Made>(*made);
    std::vector<std::shared_ptr<const FaceSeams>> laid(other.size());
    const Made& old = *made;
    render::Jobs::Shared().Run(static_cast<int>(other.size()), [&](int i) {
      const auto& one = other[static_cast<size_t>(i)];
      laid[static_cast<size_t>(i)] = std::make_shared<FaceSeams>(SeamsOn(old.of.seams, faces_->All()[static_cast<size_t>(one.first)], old.measure, one.second));
    });
    std::set<int> changed;
    for (size_t i = 0; i < other.size(); ++i) {
      if (laid[i]->pieces != old.seams.at(other[i].first)->pieces) changed.insert(other[i].first);
      fresh->seams[other[i].first] = laid[i];
    }
    for (const Entry& e : old.entries)
      if (changed.contains(faces_->Of(triangles_[e.triangle].number))) dirty.insert(e.tile);
    for (auto& [was, f] : now_)
      if (was == made) was = fresh;
    made = fresh, kept[fresh->of.id] = fresh;
  }
  made_.swap(kept);
  if (pictures_[Tint].empty() && !pictures_[Color].empty() && std::any_of(next.begin(), next.end(), [](const auto& m) { return m.first->of.Over(); })) {
    pictures_[Tint].assign(pictures_[Color].size(), 128);
    for (size_t i = 3; i < pictures_[Tint].size(); i += 4) pictures_[Tint][i] = 0;  // (how much is sharpened)
  }
  // the tiles of what is new, gone, stronger or weaker; or, where the order changed, of everything
  auto add = [&](const Made& m) {
    for (const Entry& e : m.entries) dirty.insert(e.tile);
  };
  std::map<const Made*, float> before, after;
  for (const auto& [m, f] : now_) before[m.get()] = f;
  for (const auto& [m, f] : next) after[m.get()] = f;
  std::vector<const Made*> orderWas, orderIs;
  for (const auto& [m, f] : now_) {
    const auto at = after.find(m.get());
    if (at == after.end() || at->second != f) add(*m);
    if (at != after.end()) orderWas.push_back(m.get());
  }
  for (const auto& [m, f] : next) {
    if (!before.contains(m.get())) add(*m);
    else orderIs.push_back(m.get());
  }
  if (orderWas != orderIs)
    for (const auto& [m, f] : next) add(*m);
  now_ = next;
  std::vector<std::pair<const Made*, float>> strokes;
  for (const auto& [m, f] : now_) strokes.emplace_back(m.get(), f);
  const std::vector<uint32_t> tiles(dirty.begin(), dirty.end());
  ++round_;
  render::Jobs::Shared().Run(static_cast<int>(tiles.size()), [&](int i) { PaintTile(tiles[static_cast<size_t>(i)], strokes); });
  LetKeptGo();
  const int down = height_ / tile_;
  for (const uint32_t t : tiles)
    for (int k = 0; k < 9; ++k) {
      const int x = static_cast<int>(t) % across_ + k % 3 - 1, y = static_cast<int>(t) / across_ + k / 3 - 1;
      dirty.insert(static_cast<uint32_t>((y + down) % down * across_ + (x + across_) % across_));
    }
  const std::vector<uint32_t> round(dirty.begin(), dirty.end());
  render::Jobs::Shared().Run(static_cast<int>(round.size()), [&](int i) { FillGutter(round[static_cast<size_t>(i)]); });
  std::vector<Rect> out;
  for (const uint32_t t : round) {
    const int x = static_cast<int>(t) % across_ * tile_, y = static_cast<int>(t) / across_ * tile_;
    if (!out.empty() && out.back().y == y && out.back().x + out.back().width == x) out.back().width += tile_;
    else out.push_back({x, y, tile_, tile_});
  }
  return out;
}

namespace {

// [lines] The unit's own texture without its old painted lines, as both shaders below read it.
#define MOHO_OWN_PAINT \
  R"hlsl(// [lines] The unit's own texture, its old painted lines wiped: a pixel of them takes the mean of the plain plate round it (nearer, more).
float2 Gone(int2 at, int2 own2, int2 mask2) {  // (y: its side of the army's colour)
  return wiped.Load(int3(clamp(at * mask2 / own2, 0, mask2 - 1), 0)).rg;
}
float4 Own(int2 at) {
  float4 b = own.Load(int3(at, 0));
  if (wipe.x <= 0) return b;
  int2 own2, mask2;
  own.GetDimensions(own2.x, own2.y);
  wiped.GetDimensions(mask2.x, mask2.y);
  float2 gone = Gone(at, own2, mask2);
  if (gone.x <= 0) return b;
  int reach = clamp((int)ceil((wipe.y + 2) * own2.x / mask2.x), 1, 8);
  float4 sum = 0;
  float weight = 0;
  for (int y = -reach; y <= reach; ++y)
    for (int x = -reach; x <= reach; ++x) {
      int2 to = at + int2(x, y);
      if ((!x && !y) || any(to < 0) || any(to >= own2)) continue;
      float2 there = Gone(to, own2, mask2);
      float w = (1 - there.x) * (abs(there.y - gone.y) < 0.5 ? 1 : 0.002) / (x * x + y * y);
      sum += own.Load(int3(to, 0)) * w, weight += w;
    }
  return weight > 0 ? lerp(b, sum / weight, saturate(gone.x * wipe.x)) : b;
}
)hlsl"

const char kLay[] = R"hlsl(
cbuffer LayConstants : register(b1) {
  float4 lay;  // x: 0 the colour, 1 the relief, 2 the material; y: 1 the remaster's textures, z: the army's colour is in the colour's alpha; w: 1 = the second level
  float4 game;  // z: 1 = there is a finish; w: 1 = gloss is there  // x: 1 Aeon, 2 Cybran: the game's own textures, whose colours the models' shader lifts (the Seraphim's alloy shows through any paint); y: 1 = material is there
  float4 wipe;  // [lines] x: how much of the old painted lines is wiped (0: none), y: how far round the plain plate is looked for, in the mask's pixels
};
Texture2D wiped : register(t11);
Texture2D own : register(t6);
Texture2D ink : register(t7);
Texture2D material : register(t8);
Texture2D gloss : register(t9);
Texture2D tint : register(t10);
RWTexture2D<float4> worn : register(u0);
float Army(float was, float ink) {
  float v = (ink * 255 - 128) / 127;
  return abs(v) < 0.005 ? was : lerp(was, v > 0 ? 1 : 0, saturate(abs(v)));
}
// What to put in the game's own texture for a colour to come out as it was picked (mesh_renderer.cpp, whose look it is: "faction").
float3 Unlifted(float3 color, int2 at) {
  if (game.x < 0.5) return color;
  int2 own2, gloss2;
  own.GetDimensions(own2.x, own2.y);
  gloss.GetDimensions(gloss2.x, gloss2.y);
  float4 g = gloss.Load(int3(at * gloss2 / own2, 0));
  if (game.y > 0.5) {
    float4 m = material.Load(int3(at, 0));
    g.rg = lerp(g.rg, float2(m.g * 0.6, (1 - m.r) * 0.6), m.a);
    g.a = Army(g.a, m.b);
  }
  if (game.x < 1.5) return color / (0.85 + 0.6 * saturate(g.r * 2));
  return color / (2.2 + 0.9 * saturate(g.r + max(g.g - 0.1, 0) * 0.9 - g.a * 2));
}
)hlsl"
MOHO_OWN_PAINT R"hlsl(
float4 Plain(int2 at) {
  float4 b = Own(at), i = ink.Load(int3(at, 0));
  if (lay.x < 0.5) {
    if (game.z > 0.5) {  // (lamps stay as they are, the army's paint wears less)
      int2 own2, gloss2;
      own.GetDimensions(own2.x, own2.y);
      gloss.GetDimensions(gloss2.x, gloss2.y);
      float4 g = game.w > 0.5 ? gloss.Load(int3(at * gloss2 / own2, 0)) : 0;
      b.rgb = saturate(b.rgb * lerp(tint.Load(int3(at, 0)).rgb * (255.0 / 128), 1, max(saturate(g.b * 4 - 0.1), g.a * 0.45)));
    }
    b.rgb = lerp(b.rgb, i.a > 0 ? Unlifted(i.rgb, at) : 0, i.a);
    if (lay.z > 0.5) b.a = Army(b.a, material.Load(int3(at, 0)).b);
    return b;
  }
  if (lay.x < 1.5) {  // (the models read a normal's parts along the binormal from green, along the tangent from alpha)
    float2 n = b.ga * 2 - 1, m = (i.gr * 255 - 128) / 127;
    float2 slope = n / sqrt(max(1 - dot(n, n), 0.02)) * (1 - i.a) + m / sqrt(max(1 - dot(m, m), 0.02));
    n = slope / sqrt(1 + dot(slope, slope));
    return float4(0, n.x * 0.5 + 0.5, 1, n.y * 0.5 + 0.5);
  }
  float2 own2 = lay.y > 0.5 ? i.gr : float2(i.g * 0.6, (1 - i.r) * 0.6);
  b.rg = lerp(b.rg, own2, i.a);
  if (lay.z < 0.5) b.a = Army(b.a, i.b);
  return b;
}
float Lit(int2 at) {
  if (game.w < 0.5) return 0;
  int2 own2, gloss2;
  own.GetDimensions(own2.x, own2.y);
  gloss.GetDimensions(gloss2.x, gloss2.y);
  return saturate(gloss.Load(int3(at * gloss2 / own2, 0)).b * 4 - 0.1);
}
// The finish's sharpening: the colour away from the mean round it, lamps left out.
float4 Laid(int2 at) {
  float4 b = Plain(at);
  if (lay.x > 0.5 || game.z < 0.5) return b;
  float much = tint.Load(int3(at, 0)).a * 3 * 0.85 * (1 - Lit(at));
  if (much <= 0.004) return b;
  int2 size;
  own.GetDimensions(size.x, size.y);
  float4 sum = float4(b.rgb, 1);
  for (int y = -2; y <= 2; ++y)
    for (int x = -2; x <= 2; ++x) {
      int2 to = at + int2(x, y);
      if ((!x && !y) || any(to < 0) || any(to >= size) || tint.Load(int3(to, 0)).a <= 0) continue;
      float w = exp(-(x * x + y * y) / 2.88) * (1 - Lit(to));
      sum += float4(Plain(to).rgb, 1) * w;
    }
  b.rgb = saturate(b.rgb + (b.rgb - sum.rgb / sum.w) * much);
  return b;
}
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  int2 at = id.xy;
  worn[at] = lay.w < 0.5 ? Laid(at) : (Laid(at * 2) + Laid(at * 2 + int2(1, 0)) + Laid(at * 2 + int2(0, 1)) + Laid(at * 2 + 1)) / 4;
}
)hlsl";

// [finer] The unit's own picture with more pixels, as the card draws it from near: between the middles of its pixels.
const char kFiner[] = R"hlsl(
cbuffer LayConstants : register(b1) {
  float4 lay, game;
  float4 wipe;  // (x and y as below; z: how many times finer)
};
Texture2D wiped : register(t11);
Texture2D own : register(t6);
RWTexture2D<float4> to : register(u0);
)hlsl" MOHO_OWN_PAINT R"hlsl(
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  int2 size;
  own.GetDimensions(size.x, size.y);
  float2 at = (id.xy + 0.5) / wipe.z - 0.5, part = frac(at);
  int2 a = (int2)floor(at), b = (a + 1) % size;
  a = (a + size) % size;
  to[id.xy] = lerp(lerp(Own(a), Own(int2(b.x, a.y)), part.x), lerp(Own(int2(a.x, b.y)), Own(b), part.x), part.y);
}
)hlsl";

const char kSmaller[] = R"hlsl(
cbuffer SmallerConstants : register(b1) { float4 from; };  // x: the level read, y: 1 = its mean, for the next one
Texture2D above : register(t6);
RWTexture2D<float4> to : register(u0);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  int level = (int)from.x;
  if (from.y < 0.5) {
    to[id.xy] = above.Load(int3(id.xy, level));
    return;
  }
  uint w, h, levels;
  above.GetDimensions(level, w, h, levels);
  int2 most = int2(w, h) - 1, at = id.xy * 2;
  to[id.xy] = (above.Load(int3(min(at, most), level)) + above.Load(int3(min(at + int2(1, 0), most), level)) + above.Load(int3(min(at + int2(0, 1), most), level)) + above.Load(int3(min(at + 1, most), level))) / 4;
}
)hlsl";

}  // namespace

// [finer] How many times finer than its own textures a unit is painted: the game's have 1024 pixels or fewer for a whole unit, and a line three of
// them wide is a smear from near. The larger side comes to kFine, at most four times (the relief's, often half the colour's, eight).
constexpr int kFine = 2048;
int FinerOf(int width, int height, int most) {
  int f = 1;
  while (f < most && std::max(width, height) * f * 2 <= kFine) f *= 2;
  return f;
}

void UnitSkin::LetGo(gfx::Device& device, render::ModelCache& models) {
  models.SetSkin(unit_, worn_, own_);
  if (ink_[PaintSheet::Tint]) device.Destroy(ink_[PaintSheet::Tint]);
  ink_[PaintSheet::Tint] = {};
  for (int k = 0; k < PaintSheet::Worn; ++k) {
    if (worn_[k]) device.Destroy(worn_[k]);
    if (ink_[k]) device.Destroy(ink_[k]);
    if (above_[k]) device.Destroy(above_[k]);
    if (base_[k]) device.Destroy(base_[k]);
    worn_[k] = ink_[k] = own_[k] = above_[k] = base_[k] = {};
    at_[k] = -1, finer_[k] = 1;
  }
  for (gfx::Pipeline* p : {&lay_, &smaller_, &fine_}) {
    if (*p) device.Destroy(*p);
    *p = {};
  }
  if (wipe_) device.Destroy(wipe_);
  wipe_ = {};
  wipeShown_.clear();  // (made again at the next Draw)
  sheets_.clear();
  drawn_ = {};
}

void UnitSkin::SetWipe(std::vector<uint8_t> mask, std::vector<uint8_t> side, int width, int height, int reach) {
  if (mask == wipeMask_ && side == wipeSide_ && width == wipeWidth_ && height == wipeHeight_ && reach == wipeReach_) return;
  wipeMask_ = std::move(mask), wipeSide_ = std::move(side), wipeWidth_ = width, wipeHeight_ = height, wipeReach_ = reach;
  wipeNew_ = true;
}

void UnitSkin::Draw(gfx::Device& device, render::ModelCache& models, render::TextureCache& textures, const UnitPaint& paint) {
  const render::Model* model = models.Unit(unit_);
  if (!model->ok || model->lods.empty()) return;
  const render::ModelLod& lod = model->lods[0];
  const gfx::Texture now[PaintSheet::Worn] = {lod.albedo, lod.normals, lod.specular};
  bool worn = !sheets_.empty();
  for (int k = 0; k < PaintSheet::Worn; ++k) worn = worn && (!worn_[k] || worn_[k].id == now[k].id);
  if (!worn) {  // (the first time, or the model was made anew: another map was opened)
    LetGo(device, models);
    const auto surface = models.Surface(unit_);
    if (!surface) return;
    bool second = false;
    for (const auto& p : surface->places) second = second || std::fabs(p[0] - p[2]) > 1e-5f || std::fabs(p[1] - p[3]) > 1e-5f;
    struct Want {
      int width, height;
      bool second;
      unsigned inks;
    };
    std::vector<Want> wants;
    for (int k = 0; k < PaintSheet::Worn; ++k) {
      Want w{0, 0, second && k == PaintSheet::Relief, 1u << k};
      if (!now[k] || !textures.Size(now[k], &w.width, &w.height, &levels_[k]) || w.width < 16 || w.height < 16) continue;
      own_[k] = now[k];
      finer_[k] = FinerOf(w.width, w.height, k == PaintSheet::Relief ? 8 : 4);
      w.width *= finer_[k], w.height *= finer_[k];
      for (int f = finer_[k]; f > 1; f /= 2) ++levels_[k];
      const auto like = std::find_if(wants.begin(), wants.end(), [&](const Want& o) { return o.width == w.width && o.height == w.height && o.second == w.second; });
      at_[k] = static_cast<int>(like - wants.begin());
      if (like == wants.end()) wants.push_back(w);
      else like->inks |= w.inks;
    }
    for (const Want& w : wants) sheets_.push_back(std::make_unique<PaintSheet>(surface, w.width, w.height, w.second, w.inks));
    if (sheets_.empty()) return;
  } else if (paint == drawn_ && !wipeNew_) {
    return;
  }
  // [lines] the old lines' mask anew, or the wipe's strength changed: every picture laid again, whole
  bool whole = wipeNew_ || paint.wipe != drawn_.wipe || paint.wipeNear != drawn_.wipeNear || paint.wipeAll != drawn_.wipeAll;
  wipeNew_ = false;
  std::string error;
  auto pass = [&](gfx::Pipeline* p, const char* name, const char* text) {
    const std::string source = std::string(render::kViewShaderBlock) + text;
    gfx::ComputeDesc cd;
    cd.name = name, cd.source = source;
    if (!*p) *p = device.CreateCompute(cd, &error);
    if (!*p) std::fprintf(stderr, "moho64map: %s\n", error.c_str());
    return static_cast<bool>(*p);
  };
  if (!pass(&lay_, "a unit's paint", kLay) || !pass(&smaller_, "a unit's paint, smaller", kSmaller)) return;
  drawn_ = paint;
  std::vector<std::vector<PaintSheet::Rect>> touched;
  for (const auto& s : sheets_) touched.push_back(s->Paint(paint, *model));
  {  // [lines] the old lines wiped now: all, or those within reach of a groove the relief picture has sunk
    std::vector<uint8_t> shown;
    const PaintSheet* relief = at_[PaintSheet::Relief] >= 0 ? sheets_[static_cast<size_t>(at_[PaintSheet::Relief])].get() : nullptr;
    if (paint.wipe > 0 && !wipeMask_.empty()) {
      shown = wipeMask_;
      {
        const std::vector<uint8_t>& r = relief ? relief->Picture(PaintSheet::Relief) : std::vector<uint8_t>();
        const int w = wipeWidth_, h = wipeHeight_, rw = relief ? relief->Width() : 0, rh = relief ? relief->Height() : 0, was = rw / finer_[PaintSheet::Relief];
        std::vector<uint8_t> near(shown.size(), 0);
        if (!r.empty())
          for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
              const size_t at = (static_cast<size_t>(y * rh / h) * static_cast<size_t>(rw) + static_cast<size_t>(x * rw / w)) * 4;
              near[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = r[at + 2] < 124;  // (sunk: a groove's joint, not its raised sides)
            }
        // (grown by a line's half width: a row pass, then a column pass)
        std::vector<uint8_t> grown(near.size(), 0);
        const int reach = paint.wipeNear > 0 ? std::clamp(paint.wipeNear * w / std::max(was, 1), 1, 32) : wipeReach_;
        for (int y = 0; y < h; ++y)
          for (int x = 0; x < w; ++x) {
            uint8_t any = 0;
            for (int k = std::max(x - reach, 0); k <= std::min(x + reach, w - 1) && !any; ++k) any = near[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(k)];
            grown[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = any;
          }
        for (int y = 0; y < h; ++y)
          for (int x = 0; x < w; ++x) {
            uint8_t any = 0;
            for (int k = std::max(y - reach, 0); k <= std::min(y + reach, h - 1) && !any; ++k) any = grown[static_cast<size_t>(k) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            uint8_t& here = shown[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            here = here == 128 && any ? 1 : here && (any || (paint.wipeAll && here == 255)) ? 255 : 0;
          }
        // of a vent's bar or a mark (128) goes what a line is drawn along, or nearly all over; one that only crosses it would cut a hole in it
        const int along = (reach * 2 + 3) * 3;
        std::vector<size_t> part;
        auto gather = [&](size_t first, auto&& in, auto&& take) {  // (what hangs together with it; the longer side of the box round it)
          part.assign(1, first), take(first);
          int x0 = w, x1 = 0, y0 = h, y1 = 0;
          for (size_t k = 0; k < part.size(); ++k) {
            const int x = static_cast<int>(part[k] % static_cast<size_t>(w)), y = static_cast<int>(part[k] / static_cast<size_t>(w));
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            for (int b = std::max(y - 1, 0); b <= std::min(y + 1, h - 1); ++b)
              for (int a = std::max(x - 1, 0); a <= std::min(x + 1, w - 1); ++a)
                if (const size_t to = static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a); in(to)) take(to), part.push_back(to);
          }
          return std::max(x1 - x0, y1 - y0) + 1;
        };
        std::vector<uint8_t> seen(shown.size(), 0);
        for (size_t i = 0; i < shown.size(); ++i) {  // (by the whole bar)
          if (shown[i] != 1 || seen[i]) continue;
          gather(i, [&](size_t to) { return wipeMask_[to] == 128 && !seen[to]; }, [&](size_t to) { seen[to] = 1; });
          size_t under = 0;
          for (const size_t k : part) under += shown[k] == 1;
          if (under * 10 >= part.size() * 6)
            for (const size_t k : part)
              if (shown[k] == 1) shown[k] = 255;
        }
        for (size_t i = 0; i < shown.size(); ++i) {
          if (shown[i] != 1) continue;
          const bool goes = gather(i, [&](size_t to) { return shown[to] == 1; }, [&](size_t to) { shown[to] = 2; }) >= along;
          for (const size_t k : part) shown[k] = goes ? 255 : 0;
        }
      }
      if (std::none_of(shown.begin(), shown.end(), [](uint8_t b) { return b != 0; })) shown.clear();
    }
    if (shown != wipeShown_ || (!shown.empty() && !wipe_)) {
      wipeShown_ = std::move(shown);
      whole = true;
      if (wipe_) device.Destroy(wipe_);
      wipe_ = {};
      if (!wipeShown_.empty()) {
        std::vector<uint8_t> rgba(wipeShown_.size() * 4, 255);
        for (size_t i = 0; i < wipeShown_.size(); ++i) rgba[i * 4] = wipeShown_[i], rgba[i * 4 + 1] = i < wipeSide_.size() ? wipeSide_[i] : 0;
        gfx::TextureDesc d;
        d.width = wipeWidth_, d.height = wipeHeight_;
        d.data = rgba.data(), d.dataSize = rgba.size();
        wipe_ = device.CreateTexture(d);
      }
    }
  }
  at_[PaintSheet::Tint] = at_[PaintSheet::Color];
  auto upload = [&](int k) {
    const PaintSheet& s = *sheets_[static_cast<size_t>(at_[k])];
    const std::vector<uint8_t>& picture = s.Picture(static_cast<PaintSheet::Ink>(k));
    if (picture.empty()) return;
    size_t area = 0;
    for (const PaintSheet::Rect& r : touched[static_cast<size_t>(at_[k])]) area += static_cast<size_t>(r.width) * static_cast<size_t>(r.height);
    if (ink_[k] && area * 8 < picture.size()) {
      for (const PaintSheet::Rect& r : touched[static_cast<size_t>(at_[k])])
        device.UpdateTexture(ink_[k], r.x, r.y, r.width, r.height, &picture[(static_cast<size_t>(r.y) * static_cast<size_t>(s.Width()) + static_cast<size_t>(r.x)) * 4], static_cast<uint32_t>(s.Width()) * 4);
      return;
    }
    if (ink_[k]) device.Destroy(ink_[k]);
    gfx::TextureDesc d;
    d.width = s.Width(), d.height = s.Height();
    d.data = picture.data(), d.dataSize = picture.size();
    ink_[k] = device.CreateTexture(d);
  };
  for (int k = 0; k < PaintSheet::Worn; ++k)
    if (at_[k] >= 0 && (!worn_[k] || whole || !touched[static_cast<size_t>(at_[k])].empty())) {
      upload(k);
      if (k == PaintSheet::Color) upload(PaintSheet::Tint);
    }
  // [finer] its own pictures in the sheets' size, the old lines wiped before
  const bool wiping = wipe_ && paint.wipe > 0;
  for (int k = 0; k < PaintSheet::Worn; ++k) {
    if (at_[k] < 0 || finer_[k] < 2 || (base_[k] && !whole)) continue;
    const PaintSheet& s = *sheets_[static_cast<size_t>(at_[k])];
    gfx::TargetDesc td;
    td.width = s.Width(), td.height = s.Height(), td.storage = true;
    if (!base_[k]) base_[k] = device.CreateTarget(td);
    if (!base_[k] || !pass(&fine_, "a unit's own paint, finer", kFiner)) return;
    const float c[12] = {0, 0, 0, 0, 0, 0, 0, 0, wiping ? std::min(paint.wipe, 1.0f) : 0.0f, static_cast<float>(wipeReach_), static_cast<float>(finer_[k]), 0};
    device.SetPipeline(fine_);
    device.SetConstants(1, c, sizeof c);
    device.SetTexture(6, own_[k]);
    device.SetTexture(11, wiping ? wipe_ : own_[k]);
    device.SetStorage(0, base_[k], 0);
    device.Dispatch(static_cast<uint32_t>((td.width + 7) / 8), static_cast<uint32_t>((td.height + 7) / 8), 1);
    device.SetStorage(0, {});
    device.SetTexture(6, {}), device.SetTexture(11, {});
  }
  auto under = [&](int k) { return base_[k] ? base_[k] : own_[k]; };
  for (int k = 0; k < PaintSheet::Worn; ++k) {
    if (at_[k] < 0 || (worn_[k] && !whole && touched[static_cast<size_t>(at_[k])].empty())) continue;
    const PaintSheet& s = *sheets_[static_cast<size_t>(at_[k])];
    gfx::TargetDesc td;
    td.width = s.Width(), td.height = s.Height(), td.mips = levels_[k], td.storage = true;
    if (!worn_[k]) worn_[k] = device.CreateTarget(td);
    // (a dispatch does not read what it writes: each level lies here too while the next is made from it)
    gfx::TargetDesc half = td;
    half.width = std::max(td.width / 2, 1), half.height = std::max(td.height / 2, 1), half.mips = std::max(td.mips - 1, 1);
    if (!above_[k] && td.mips > 2) above_[k] = device.CreateTarget(half);
    if (!worn_[k] || (td.mips > 2 && !above_[k])) return;
    auto run = [&](gfx::Texture to, int level, int size) {
      device.SetStorage(0, to, level);
      device.Dispatch(static_cast<uint32_t>((std::max(td.width >> size, 1) + 7) / 8), static_cast<uint32_t>((std::max(td.height >> size, 1) + 7) / 8), 1);
      device.SetStorage(0, {});
    };
    const bool inColor = lod.faction == 3 && !lod.labPbr && at_[PaintSheet::Material] == at_[PaintSheet::Color];
    for (int level = 0; level < std::min(td.mips, 2); ++level) {
      const bool beside = at_[PaintSheet::Material] == at_[PaintSheet::Color];
      const bool tinted = k == PaintSheet::Color && ink_[PaintSheet::Tint];
      const bool lifted = !lod.labPbr && k == PaintSheet::Color && at_[PaintSheet::Material] >= 0;
      const bool here = wiping && !base_[k];  // (else it is wiped already)
      const float c[12] = {static_cast<float>(k), lod.labPbr ? 1.0f : 0.0f, inColor ? 1.0f : 0.0f, static_cast<float>(level), lifted && lod.faction < 3 ? static_cast<float>(lod.faction) : 0.0f, beside ? 1.0f : 0.0f, tinted ? 1.0f : 0.0f, own_[PaintSheet::Material] ? 1.0f : 0.0f,
                           here ? std::min(paint.wipe, 1.0f) : 0.0f, static_cast<float>(wipeReach_), 0, 0};
      device.SetPipeline(lay_);
      device.SetConstants(1, c, sizeof c);
      device.SetTexture(6, under(k));
      device.SetTexture(7, ink_[k]);
      device.SetTexture(8, inColor || (lifted && beside) ? ink_[PaintSheet::Material] : ink_[k]);
      device.SetTexture(9, (lifted || tinted) && own_[PaintSheet::Material] ? under(PaintSheet::Material) : ink_[k]);
      device.SetTexture(10, tinted ? ink_[PaintSheet::Tint] : ink_[k]);
      device.SetTexture(11, here ? wipe_ : ink_[k]);
      run(worn_[k], level, level);
    }
    device.SetPipeline(smaller_);
    for (int level = 1; level + 1 < td.mips; ++level) {
      const float copy[4] = {static_cast<float>(level), 0, 0, 0}, mean[4] = {static_cast<float>(level - 1), 1, 0, 0};
      device.SetConstants(1, copy, sizeof copy);
      device.SetTexture(6, worn_[k]);
      run(above_[k], level - 1, level);
      device.SetConstants(1, mean, sizeof mean);
      device.SetTexture(6, above_[k]);
      run(worn_[k], level + 1, level + 1);
    }
    for (int t = 6; t < 12; ++t) device.SetTexture(t, {});
  }
  models.SetSkin(unit_, own_, worn_);
}

}  // namespace maptool
