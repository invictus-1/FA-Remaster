// (unit_paint.h)
#include "unit_paint.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

#include "../jobs.h"
#include "../view.h"
#include "map_lights.h"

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

// Where a path's bolts sit.
std::vector<PaintPoint> Bolts(const std::vector<PaintPoint>& points, float spacing) {
  std::vector<PaintPoint> out;
  for (const std::vector<PaintPoint>& run : Runs(points)) {
    float length = 0;
    for (size_t i = 1; i < run.size(); ++i) length += Length(run[i].at - run[i - 1].at);
    const int gaps = static_cast<int>(std::clamp(std::round(length / std::max(spacing, 1e-6f)), run.size() > 1 ? 1.0f : 0.0f, 2000.0f));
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

// A vent's own directions: up the unit (on what faces up or down: ahead), then turned.
void VentAxes(const PaintPoint& p, float turn, Vec3* across, Vec3* up) {
  const Vec3 to = std::fabs(p.normal.y) < 0.7f ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
  const Vec3 u = Normalize(to - p.normal * Dot(to, p.normal)), a = Cross(u, p.normal);
  const float c = std::cos(turn * kDegree), s = std::sin(turn * kDegree);
  *up = u * c + a * s, *across = a * c - u * s;
}

float SpacingOf(const UnitStroke& s) { return s.spacing > 0 ? s.spacing : s.size * 3; }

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
  for (const UnitStroke& s : strokes) n += sizeof s + s.points.size() * sizeof(PaintPoint);
  return n;
}

std::vector<std::vector<PaintPoint>> PaintSides(const UnitStroke& stroke, const render::Model& model) {
  std::vector<std::vector<PaintPoint>> out = {stroke.points};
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
  for (PaintPoint& p : out.emplace_back(stroke.points)) p.at = Mirrored(p.at), p.normal = Mirrored(p.normal), p.bone = twin(p.bone);
  return out;
}

bool NearestOn(const render::UnitSurface& s, Vec3 place, int bone, PaintPoint* point, float uv[2]) {
  float best = 1e30f;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const uint32_t c[3] = {s.corners[i], s.corners[i + 1], s.corners[i + 2]};
    if (bone >= 0 && s.bones[c[0]] != bone) continue;
    const Vec3 a = s.points[c[0]], ab = s.points[c[1]] - a, ac = s.points[c[2]] - a, n = Cross(ab, ac);
    const float nn = Dot(n, n);
    if (nn <= 0) continue;
    // the nearest point of the triangle: inside it, or on one of its edges
    const Vec3 ap = place - a;
    float u = Dot(Cross(ap, ac), n) / nn, v = Dot(Cross(ab, ap), n) / nn;
    if (u < 0 || v < 0 || u + v > 1) {
      float edge = 1e30f, bu = 0, bv = 0;
      const float ends[3][4] = {{0, 0, 1, 0}, {1, 0, 0, 1}, {0, 1, 0, 0}};
      for (const auto& e : ends) {
        const Vec3 from = a + ab * e[0] + ac * e[1], along = a + ab * e[2] + ac * e[3] - from;
        const float t = std::clamp(Dot(place - from, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
        if (const float d = Length(from + along * t - place); d < edge) edge = d, bu = e[0] + (e[2] - e[0]) * t, bv = e[1] + (e[3] - e[1]) * t;
      }
      u = bu, v = bv;
    }
    const Vec3 at = a + ab * u + ac * v;
    const float away = Length(at - place);
    if (away >= best) continue;
    best = away;
    point->at = at, point->bone = s.bones[c[0]];
    point->normal = Normalize(s.normals[c[0]] * (1 - u - v) + s.normals[c[1]] * u + s.normals[c[2]] * v);
    for (size_t k = 0; uv && k < 2; ++k) uv[k] = s.places[c[0]][k] * (1 - u - v) + s.places[c[1]][k] * u + s.places[c[2]][k] * v;
  }
  return best < 1e30f;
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
      const auto sides = PaintSides(*s, model);
      for (const std::vector<PaintPoint>& side : sides) {
        const std::vector<PaintPoint> points = s->kind == "bolts" ? Bolts(side, SpacingOf(*s) * scale) : side;
        for (size_t i = 0; i < points.size(); ++i) {
          const PaintPoint &a = points[i], &b = i + 1 < points.size() && !points[i + 1].starts ? points[i + 1] : a;
          if ((a.bone != at.bone && b.bone != at.bone) || (Dot(a.normal, at.normal) < 0.2f && Dot(b.normal, at.normal) < 0.2f)) continue;
          if (s->kind == "vent") {
            Vec3 across, up;
            VentAxes(s->points[0], s->turn, &across, &up);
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

std::vector<std::vector<PaintPoint>> PaintOutline(const UnitStroke& s, const render::Model& model) {
  std::vector<std::vector<PaintPoint>> out;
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
    if (s.kind == "vent" && !sides[k].empty()) {
      Vec3 a, u;
      VentAxes(s.points[0], s.turn, &a, &u);
      if (k) a = Mirrored(a), u = Mirrored(u);
      std::vector<PaintPoint> box(5, sides[k][0]);
      const float h = s.height * scale * 0.5f, x[5] = {-r, r, r, -r, -r}, y[5] = {-h, -h, h, h, -h};
      for (size_t i = 0; i < 5; ++i) box[i].at = box[i].at + a * x[i] + u * y[i];
      out.push_back(box);
      continue;
    }
    if (s.kind == "bolts") {
      for (const PaintPoint& p : Bolts(sides[k], SpacingOf(s) * scale)) ring(p);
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

std::shared_ptr<const PaintSheet::Made> PaintSheet::Make(const UnitStroke& stroke, const render::Model& model) const {
  const auto made = std::make_shared<Made>();
  made->of = stroke;
  const float scale = 1 / std::max(model.scale, 1e-6f);
  made->of.size *= scale, made->of.height *= scale;
  const float round = stroke.kind == "vent" ? std::hypot(stroke.size, stroke.height) * scale * 0.6f : stroke.kind == "brush" ? stroke.size * scale * 0.5f : stroke.size * scale * 0.9f;
  for (const std::vector<PaintPoint>& points : PaintSides(stroke, model)) {
    Side side;
    for (const PaintPoint& p : points) side.bones.set(static_cast<size_t>(std::clamp(p.bone, 0, 255)));
    if (stroke.kind == "vent" && !stroke.points.empty()) {
      VentAxes(stroke.points[0], stroke.turn, &side.across, &side.up);
      if (!made->sides.empty()) side.across = Mirrored(side.across), side.up = Mirrored(side.up);
      side.prims.push_back({points[0].at, points[0].at, points[0].normal, points[0].normal});
    } else if (stroke.kind == "bolts") {
      for (const PaintPoint& p : Bolts(points, SpacingOf(stroke) * scale)) side.prims.push_back({p.at, p.at, p.normal, p.normal});
    } else {
      for (const std::vector<PaintPoint>& run : Runs(points)) {
        if (run.size() == 1) side.prims.push_back({run[0].at, run[0].at, run[0].normal, run[0].normal});
        for (size_t i = 1; i < run.size(); ++i) side.prims.push_back({run[i - 1].at, run[i].at, run[i - 1].normal, run[i].normal});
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
  std::stable_sort(made->entries.begin(), made->entries.end(), [](const Entry& a, const Entry& b) { return a.tile < b.tile; });
  return made;
}

// The stroke at a place of the surface. False: nothing of it there.
bool PaintSheet::DropAt(const Made& made, const Entry& entry, Vec3 p, Vec3 n, float texel, Drop* drop) const {
  static const float kDark[3] = {0.02f, 0.02f, 0.022f}, kPale[3] = {0.86f, 0.87f, 0.88f};
  const UnitStroke& s = made.of;
  const Side& side = made.sides[entry.side];
  const bool own = s.color[0] >= 0;
  const float slack = extent_ * 0.004f + (s.kind == "brush" ? s.size * 0.25f : s.kind == "vent" ? std::min(s.size, s.height) * 0.12f : s.size * 0.25f);
  float d = 1e30f;
  Vec3 off;
  for (uint32_t k = entry.first; k < entry.first + entry.count; ++k) {
    const Prim& prim = side.prims[made.prims[k]];
    const Vec3 along = prim.b - prim.a;
    const float t = std::clamp(Dot(p - prim.a, along) / std::max(Dot(along, along), 1e-20f), 0.0f, 1.0f);
    if (Dot(n, Normalize(Lerp(prim.na, prim.nb, t))) < 0.3f) continue;  // (the other face of a thin plate)
    Vec3 v = p - (prim.a + along * t);
    const float over = Dot(v, n);
    if (std::fabs(over) > slack) continue;
    v = v - n * over;
    if (const float away = Length(v); away < d) d = away, off = v;
  }
  if (d > 1e29f) return false;
  Drop o;
  const Vec3 out = d > 1e-9f ? off * (1 / d) : Vec3{};
  if (s.kind == "line") {
    const float r = std::max(s.size * 0.5f, texel * 0.8f), wall = std::clamp(texel, r * 0.5f, r), band = std::max(r * 0.7f, texel * 1.5f);
    if (d > r + band) return false;
    const float u = (d - (r - wall)) / wall, in = 1 - Step(u), deep = s.depth * r * 0.9f;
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
    const float x = Dot(off, side.across), y = Dot(off, side.up), rim = std::clamp(texel * 1.6f, std::min(s.size, s.height) * 0.11f, std::min(s.size, s.height) * 0.3f);
    const float dx = std::fabs(x) - s.size * 0.5f, dy = std::fabs(y) - s.height * 0.5f, edge = std::max(dx, dy);
    if (edge > rim * 0.8f) return false;
    const Vec3 outward = dx > dy ? side.across * (x < 0 ? -1.0f : 1.0f) : side.up * (y < 0 ? -1.0f : 1.0f);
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
      o.slope = side.up * (-0.75f * s.depth * (1 - gap) * seen);
      o.height = -0.25f * s.depth * period * (ph + gap);
      o.flat = 1, o.weight = 2, o.material = 1 - gap;
      const float dark = 0.5f + (0.22f + 0.2f * ph + (0.95f - 0.22f - 0.2f * ph) * gap - 0.5f) * seen;
      o.cover = dark;
      for (int c = 0; c < 3; ++c) o.color[c] = own ? s.color[c] * (1 - gap) : kDark[c];
      if (own) o.cover = std::max(0.9f, gap);
    }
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

void PaintSheet::PaintTile(uint32_t tile, const std::vector<std::pair<const Made*, float>>& strokes) {
  const size_t count = static_cast<size_t>(tile_) * static_cast<size_t>(tile_);
  struct Pixel {
    float color[4] = {}, slope[2] = {}, height = 0, flat = 0, rough = 0, metal = 0, material = 0, army = 0, armyCover = 0;
  };
  std::vector<Pixel> pixels(count);
  std::vector<Drop> drops(count);
  std::vector<std::pair<float, float>> leans(count);  // a drop's slope along the texture's u and v
  for (const auto& [made, strength] : strokes) {
    auto e = std::lower_bound(made->entries.begin(), made->entries.end(), tile, [](const Entry& a, uint32_t t) { return a.tile < t; });
    if (e == made->entries.end() || e->tile != tile) continue;
    std::fill(drops.begin(), drops.end(), Drop());
    for (; e != made->entries.end() && e->tile == tile; ++e) {
      const Triangle& t = triangles_[e->triangle];
      const render::UnitSurface& s = *surface_;
      const auto [u0, u1] = std::minmax({t.u[0], t.u[1], t.u[2]});
      const auto [v0, v1] = std::minmax({t.v[0], t.v[1], t.v[2]});
      const int left = e->tx * tile_, top = e->ty * tile_;
      for (int y = std::max(top, static_cast<int>(std::floor(v0))); y < std::min(top + tile_, static_cast<int>(std::floor(v1)) + 1); ++y)
        for (int x = std::max(left, static_cast<int>(std::floor(u0))); x < std::min(left + tile_, static_cast<int>(std::floor(u1)) + 1); ++x) {
          const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
          const float b = ((px - t.u[0]) * (t.v[2] - t.v[0]) - (t.u[2] - t.u[0]) * (py - t.v[0])) * t.inverse;
          const float c = ((t.u[1] - t.u[0]) * (py - t.v[0]) - (px - t.u[0]) * (t.v[1] - t.v[0])) * t.inverse, a = 1 - b - c;
          if (b < -1e-4f || c < -1e-4f || a < -1e-4f) continue;
          auto mix = [&](const std::vector<Vec3>& of) { return of[t.corner[0]] * a + of[t.corner[1]] * b + of[t.corner[2]] * c; };
          const size_t at = static_cast<size_t>(y - top) * static_cast<size_t>(tile_) + static_cast<size_t>(x - left);
          if (!DropAt(*made, *e, mix(s.points), Normalize(mix(s.normals)), t.texel, &drops[at])) continue;
          leans[at] = {-Dot(drops[at].slope, Normalize(mix(s.tangents))), -Dot(drops[at].slope, Normalize(mix(s.binormals)))};
        }
    }
    const UnitStroke& of = made->of;
    for (size_t i = 0; i < count; ++i) {
      const Drop& d = drops[i];
      if (d.weight < 0) continue;
      Pixel& p = pixels[i];
      const float part = strength * of.strength, cover = d.cover * part, flat = d.flat * part;
      for (int c = 0; c < 4; ++c) p.color[c] = p.color[c] * (1 - cover) + (c < 3 ? d.color[c] : 1.0f) * cover;
      p.slope[0] = p.slope[0] * (1 - flat) + leans[i].first * part;
      p.slope[1] = p.slope[1] * (1 - flat) + leans[i].second * part;
      p.height = p.height * (1 - flat) + d.height * part;
      p.flat = p.flat * (1 - flat) + flat;
      if (of.roughness >= 0 || of.metal >= 0) {
        const float m = d.material * part;
        p.rough = p.rough * (1 - m) + (of.roughness >= 0 ? of.roughness : 0.5f) * m;
        p.metal = p.metal * (1 - m) + std::max(of.metal, 0.0f) * m;
        p.material = p.material * (1 - m) + m;
      }
      // (a colour painted over the army's colour takes its place)
      if (const int army = of.army >= 0 ? of.army : of.color[0] >= 0 ? 0 : -1; army >= 0) {
        const float m = (of.kind == "brush" ? d.army : d.material) * part;
        p.army = p.army * (1 - m) + static_cast<float>(army) * m;
        p.armyCover = p.armyCover * (1 - m) + m;
      }
    }
  }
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
      if (had != made_.end()) {
        UnitStroke was = had->second->of, is = s;  // (its sizes are in model units there)
        const float scale = 1 / std::max(model.scale, 1e-6f);
        is.size *= scale, is.height *= scale;
        was.layer = is.layer;
        same = was == is;
      }
      const std::shared_ptr<const Made> made = same ? had->second : Make(s, model);
      kept[s.id] = made;
      if (layer.show && layer.strength > 0) next.emplace_back(made, layer.strength);
    }
  made_.swap(kept);
  if (next == now_) return {};
  // the tiles of what is new, gone, stronger or weaker; or, where the order changed, of everything
  std::set<uint32_t> dirty;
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
  render::Jobs::Shared().Run(static_cast<int>(tiles.size()), [&](int i) { PaintTile(tiles[static_cast<size_t>(i)], strokes); });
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

const char kLay[] = R"hlsl(
cbuffer LayConstants : register(b1) {
  float4 lay;  // x: 0 the colour, 1 the relief, 2 the material; y: 1 the remaster's textures, z: the army's colour is in the colour's alpha; w: 1 = the second level
  float4 game;  // x: 1 Aeon, 2 Cybran: the game's own textures, whose colours the models' shader lifts (the Seraphim's alloy shows through any paint); y: 1 = material is there
};
Texture2D own : register(t6);
Texture2D ink : register(t7);
Texture2D material : register(t8);
Texture2D gloss : register(t9);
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
float4 Laid(int2 at) {
  float4 b = own.Load(int3(at, 0)), i = ink.Load(int3(at, 0));
  if (lay.x < 0.5) {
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
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  int2 at = id.xy;
  worn[at] = lay.w < 0.5 ? Laid(at) : (Laid(at * 2) + Laid(at * 2 + int2(1, 0)) + Laid(at * 2 + int2(0, 1)) + Laid(at * 2 + 1)) / 4;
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

void UnitSkin::LetGo(gfx::Device& device, render::ModelCache& models) {
  models.SetSkin(unit_, worn_, own_);
  for (int k = 0; k < PaintSheet::Inks; ++k) {
    if (worn_[k]) device.Destroy(worn_[k]);
    if (ink_[k]) device.Destroy(ink_[k]);
    if (above_[k]) device.Destroy(above_[k]);
    worn_[k] = ink_[k] = own_[k] = above_[k] = {};
    at_[k] = -1;
  }
  for (gfx::Pipeline* p : {&lay_, &smaller_}) {
    if (*p) device.Destroy(*p);
    *p = {};
  }
  sheets_.clear();
  drawn_ = {};
}

void UnitSkin::Draw(gfx::Device& device, render::ModelCache& models, render::TextureCache& textures, const UnitPaint& paint) {
  const render::Model* model = models.Unit(unit_);
  if (!model->ok || model->lods.empty()) return;
  const render::ModelLod& lod = model->lods[0];
  const gfx::Texture now[PaintSheet::Inks] = {lod.albedo, lod.normals, lod.specular};
  bool worn = !sheets_.empty();
  for (int k = 0; k < PaintSheet::Inks; ++k) worn = worn && (!worn_[k] || worn_[k].id == now[k].id);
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
    for (int k = 0; k < PaintSheet::Inks; ++k) {
      Want w{0, 0, second && k == PaintSheet::Relief, 1u << k};
      if (!now[k] || !textures.Size(now[k], &w.width, &w.height, &levels_[k]) || w.width < 16 || w.height < 16) continue;
      own_[k] = now[k];
      const auto like = std::find_if(wants.begin(), wants.end(), [&](const Want& o) { return o.width == w.width && o.height == w.height && o.second == w.second; });
      at_[k] = static_cast<int>(like - wants.begin());
      if (like == wants.end()) wants.push_back(w);
      else like->inks |= w.inks;
    }
    for (const Want& w : wants) sheets_.push_back(std::make_unique<PaintSheet>(surface, w.width, w.height, w.second, w.inks));
    if (sheets_.empty()) return;
  } else if (paint == drawn_) {
    return;
  }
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
  auto upload = [&](int k) {
    const PaintSheet& s = *sheets_[static_cast<size_t>(at_[k])];
    const std::vector<uint8_t>& picture = s.Picture(static_cast<PaintSheet::Ink>(k));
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
  for (int k = 0; k < PaintSheet::Inks; ++k)
    if (at_[k] >= 0 && (!worn_[k] || !touched[static_cast<size_t>(at_[k])].empty())) upload(k);
  for (int k = 0; k < PaintSheet::Inks; ++k) {
    if (at_[k] < 0 || (worn_[k] && touched[static_cast<size_t>(at_[k])].empty())) continue;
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
      const bool lifted = !lod.labPbr && k == PaintSheet::Color && at_[PaintSheet::Material] >= 0;
      const float c[8] = {static_cast<float>(k), lod.labPbr ? 1.0f : 0.0f, inColor ? 1.0f : 0.0f, static_cast<float>(level), lifted && lod.faction < 3 ? static_cast<float>(lod.faction) : 0.0f, beside ? 1.0f : 0.0f, 0, 0};
      device.SetPipeline(lay_);
      device.SetConstants(1, c, sizeof c);
      device.SetTexture(6, own_[k]);
      device.SetTexture(7, ink_[k]);
      device.SetTexture(8, inColor || (lifted && beside) ? ink_[PaintSheet::Material] : ink_[k]);
      device.SetTexture(9, lifted ? own_[PaintSheet::Material] : ink_[k]);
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
    for (int t = 6; t < 10; ++t) device.SetTexture(t, {});
  }
  models.SetSkin(unit_, own_, worn_);
}

}  // namespace maptool
