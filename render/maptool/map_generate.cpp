// [generate] lines_generate (map_commands.h): armour lines made by rules (line_maker.h) on the plates of the open unit. A plate here: the surface
// that turns no more than `bend` degrees from its largest triangle, flattened along that one's normal; what is made there is laid back on it.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "../jobs.h"
#include "../world.h"
#include "line_maker.h"
#include "map_commands.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

namespace {

std::string Num(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string LowerOf(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool YesOf(const JsonValue& v, bool fallback) { return v.kind == JsonValue::Bool ? v.boolean : fallback; }
Vec3 Over(Vec3 v) { return {-v.x, v.y, v.z}; }

// One plate's triangles in its own plane, to lay what was made flat back on it.
class Sheet {
 public:
  Sheet(const render::UnitSurface& s, const UnitFaces& faces, int which, float scale) : face_(faces.All()[static_cast<size_t>(which)]), scale_(scale) {
    for (uint32_t t = 0; t * 3 + 2 < s.corners.size(); ++t) {
      if (faces.Of(t) != which) continue;
      Corner c[3];
      Vec3 at[3], n{};
      for (size_t k = 0; k < 3; ++k) {
        const uint32_t i = s.corners[t * 3 + k];
        at[k] = s.points[i] * scale, n = n + s.normals[i];
        const Vec3 q = at[k] - face_.middle;
        c[k] = {Dot(q, face_.across), Dot(q, face_.up), Dot(q, face_.normal), s.places[i][0], s.places[i][1]};
      }
      Vec3 flat = Normalize(Cross(at[1] - at[0], at[2] - at[0]));
      if (Dot(flat, n) < 0) flat = flat * -1.0f;
      if (std::fabs((c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (c[1].y - c[0].y)) > 1e-14f) triangles_.push_back({{c[0], c[1], c[2]}, flat});
    }
  }
  const UnitFace& Face() const { return face_; }
  // `slack`: how far beside it a place still counts (its nearest triangle's plane goes on so far).
  bool Lift(FlatPoint p, float slack, PaintPoint* out, float* height = nullptr, FlatPoint* worn = nullptr) const {  // (worn: the place of the texture)
    float best = slack;
    bool found = false;
    for (const Triangle& t : triangles_) {
      const float ax = t.c[1].x - t.c[0].x, ay = t.c[1].y - t.c[0].y, bx = t.c[2].x - t.c[0].x, by = t.c[2].y - t.c[0].y, den = ax * by - bx * ay;
      const float px = p[0] - t.c[0].x, py = p[1] - t.c[0].y, u = (px * by - bx * py) / den, v = (ax * py - px * ay) / den;
      float off = 0;
      if (u < 0 || v < 0 || u + v > 1) {
        off = 1e30f;
        for (size_t k = 0; k < 3; ++k) {
          const Corner &a = t.c[k], &b = t.c[(k + 1) % 3];
          const float ex = b.x - a.x, ey = b.y - a.y, f = std::clamp(((p[0] - a.x) * ex + (p[1] - a.y) * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f);
          off = std::min(off, std::hypot(a.x + ex * f - p[0], a.y + ey * f - p[1]));
        }
      }
      if (off > best || (found && off >= best)) continue;
      best = off, found = true;
      const float z = t.c[0].z + (t.c[1].z - t.c[0].z) * u + (t.c[2].z - t.c[0].z) * v;
      if (height) *height = z;
      if (worn) *worn = {t.c[0].u + (t.c[1].u - t.c[0].u) * u + (t.c[2].u - t.c[0].u) * v, t.c[0].v + (t.c[1].v - t.c[0].v) * u + (t.c[2].v - t.c[0].v) * v};
      if (out) *out = {face_.bone, (face_.Place(p) + face_.normal * z) * (1 / scale_), t.normal, false};
      if (off <= 0) break;
    }
    return found;
  }
  // How far a pixel of a texture so large goes on it.
  float Texel(int wide, int high) const {
    float worn = 0, real = 0;
    for (const Triangle& t : triangles_) {
      worn += std::fabs((t.c[1].u - t.c[0].u) * (t.c[2].v - t.c[0].v) - (t.c[2].u - t.c[0].u) * (t.c[1].v - t.c[0].v)) * static_cast<float>(wide) * static_cast<float>(high);
      real += std::fabs((t.c[1].x - t.c[0].x) * (t.c[2].y - t.c[0].y) - (t.c[2].x - t.c[0].x) * (t.c[1].y - t.c[0].y));
    }
    return std::sqrt(real / std::max(worn, 1e-6f));
  }
  // Each square of a raster whose middle lies on it, with the place of the texture worn there.
  template <typename F>
  void Worn(float x0, float y0, float step, int wide, int high, const F& each) const {
    for (const Triangle& t : triangles_) {
      const float ax = t.c[1].x - t.c[0].x, ay = t.c[1].y - t.c[0].y, bx = t.c[2].x - t.c[0].x, by = t.c[2].y - t.c[0].y, den = ax * by - bx * ay;
      const auto [l, r] = std::minmax({t.c[0].x, t.c[1].x, t.c[2].x});
      const auto [d, u] = std::minmax({t.c[0].y, t.c[1].y, t.c[2].y});
      for (int y = std::max(static_cast<int>((d - y0) / step - 0.5f), 0); y < high && y0 + (static_cast<float>(y) + 0.5f) * step <= u; ++y)
        for (int x = std::max(static_cast<int>((l - x0) / step - 0.5f), 0); x < wide && x0 + (static_cast<float>(x) + 0.5f) * step <= r; ++x) {
          const float px = x0 + (static_cast<float>(x) + 0.5f) * step - t.c[0].x, py = y0 + (static_cast<float>(y) + 0.5f) * step - t.c[0].y, a = (px * by - bx * py) / den, b = (ax * py - px * ay) / den;
          if (a < -1e-4f || b < -1e-4f || a + b > 1.0001f) continue;
          each(x, y, FlatPoint{t.c[0].u + (t.c[1].u - t.c[0].u) * a + (t.c[2].u - t.c[0].u) * b, t.c[0].v + (t.c[1].v - t.c[0].v) * a + (t.c[2].v - t.c[0].v) * b});
        }
    }
  }
  FlatPoint Flat(Vec3 at, float* height = nullptr) const {  // (model units)
    const Vec3 q = at * scale_ - face_.middle;
    if (height) *height = Dot(q, face_.normal);
    return {Dot(q, face_.across), Dot(q, face_.up)};
  }

 private:
  struct Corner {
    float x, y, z, u, v;
  };
  struct Triangle {
    Corner c[3];
    Vec3 normal;
  };
  UnitFace face_;
  float scale_;
  std::vector<Triangle> triangles_;
};

// [layouts] The plates with lines of their own that lie over or under a plate so closely that what is painted on the one shows on the other: two
// layouts would cross there. The upper plate's stays, of two level ones the larger's; this one's lines end at its edge.
class OtherLayouts {
 public:
  // `rank`: each plate's place in the order of who stays (-1: no lines on it).
  OtherLayouts(const render::UnitSurface& s, const UnitFaces& faces, int which, const std::vector<int>& rank, float scale, float reach, float level) : reach_(reach), level_(level) {
    const UnitFace& f = faces.All()[static_cast<size_t>(which)];
    const int own = rank[static_cast<size_t>(which)];
    float low[2] = {1e30f, 1e30f}, most[2] = {-1e30f, -1e30f};
    for (const FlatPoint& p : f.outline)
      for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], p[k]), most[k] = std::max(most[k], p[k]);
    for (uint32_t t = 0; t * 3 + 2 < s.corners.size(); ++t) {
      const int of = faces.Of(t), other = of < 0 ? -1 : rank[static_cast<size_t>(of)];
      if (other < 0 || other == own || s.bones[s.corners[t * 3]] != f.bone) continue;
      Piece o;
      o.first = other < own;
      Vec3 n{};
      for (size_t k = 0; k < 3; ++k) {
        const uint32_t i = s.corners[t * 3 + k];
        const Vec3 at = s.points[i] * scale - f.middle;
        n = n + s.normals[i];
        o.x[k] = Dot(at, f.across), o.y[k] = Dot(at, f.up), o.z[k] = Dot(at, f.normal);
      }
      if (Dot(Normalize(n), f.normal) < 0.3f) continue;
      const auto [x0, x1] = std::minmax({o.x[0], o.x[1], o.x[2]});
      const auto [y0, y1] = std::minmax({o.y[0], o.y[1], o.y[2]});
      const float den = (o.x[1] - o.x[0]) * (o.y[2] - o.y[0]) - (o.x[2] - o.x[0]) * (o.y[1] - o.y[0]);
      if (x1 < low[0] || x0 > most[0] || y1 < low[1] || y0 > most[1] || std::fabs(den) < 1e-12f) continue;
      o.inverse = 1 / den;
      pieces_.push_back(o);
    }
  }
  bool At(FlatPoint p, float z) const {
    return std::any_of(pieces_.begin(), pieces_.end(), [&](const Piece& o) {
      const float px = p[0] - o.x[0], py = p[1] - o.y[0];
      const float u = (px * (o.y[2] - o.y[0]) - (o.x[2] - o.x[0]) * py) * o.inverse, v = ((o.x[1] - o.x[0]) * py - px * (o.y[1] - o.y[0])) * o.inverse;
      if (u < -1e-4f || v < -1e-4f || u + v > 1 + 1e-4f) return false;
      const float over = o.z[0] + (o.z[1] - o.z[0]) * u + (o.z[2] - o.z[0]) * v - z;
      return over < reach_ && over > (o.first ? -level_ : level_);
    });
  }
  bool None() const { return pieces_.empty(); }

 private:
  struct Piece {
    float x[3], y[3], z[3], inverse;
    bool first = false;
  };
  float reach_, level_;
  std::vector<Piece> pieces_;
};

float ToOutline(const std::vector<FlatPoint>& outline, FlatPoint p) {
  float best = 1e30f;
  for (size_t i = 0; i < outline.size(); ++i) {
    const FlatPoint a = outline[i], b = outline[(i + 1) % outline.size()];
    const float ex = b[0] - a[0], ey = b[1] - a[1], t = std::clamp(((p[0] - a[0]) * ex + (p[1] - a[1]) * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f);
    best = std::min(best, std::hypot(a[0] + ex * t - p[0], a[1] + ey * t - p[1]));
  }
  return best;
}

// A plate across the unit's middle whose two halves are alike.
bool HalvesAlike(const UnitFace& f, float extent) {
  const Vec3 m = f.middle;
  if (std::fabs(m.x) > extent * 0.01f || std::fabs(f.normal.x) > 0.05f) return false;
  for (const FlatPoint& p : f.outline) {
    const Vec3 q = Over(f.Place(p)) - f.middle;
    if (ToOutline(f.outline, {Dot(q, f.across), Dot(q, f.up)}) > std::max(std::max(f.wide, f.high) * 0.02f, extent * 0.002f)) return false;
  }
  return true;
}

// The face that is this one's on the unit's other side (-1: none).
int TwinOf(const UnitFaces& faces, int which, float extent) {
  const UnitFace& f = faces.All()[static_cast<size_t>(which)];
  int best = -1;
  float nearest = extent * 0.012f;
  for (size_t i = 0; i < faces.All().size(); ++i) {
    const UnitFace& g = faces.All()[i];
    if (static_cast<int>(i) == which || std::fabs(g.area - f.area) > f.area * 0.1f || Dot(Over(f.normal), g.normal) < 0.97f) continue;
    if (const float d = Length(g.middle - Over(f.middle)); d < nearest) nearest = d, best = static_cast<int>(i);
  }
  return best;
}

// A plate this one faces as in a mirror that stands halfway between the two (not the unit's own middle: TwinOf), and that mirror. The first such in
// the list, -1: none, or it is itself the first. What is made on the one is made on the other turned over.
struct Mirror {
  Vec3 middle, way;
  Vec3 Place(Vec3 p) const { return p - way * (2 * Dot(p - middle, way)); }
  Vec3 Way(Vec3 v) const { return v - way * (2 * Dot(v, way)); }
};
int FacingOf(const UnitFaces& faces, int which, float extent, Mirror* mirror) {
  const UnitFace& f = faces.All()[static_cast<size_t>(which)];
  const float size = std::max(f.wide, f.high), slack = std::max(size * 0.03f, extent * 0.002f);
  for (int i = 0; i < which; ++i) {
    const UnitFace& g = faces.All()[static_cast<size_t>(i)];
    if (std::fabs(g.area - f.area) > f.area * 0.05f || g.bone != f.bone || g.outline.size() > f.outline.size() * 2 + 4) continue;
    const Vec3 to = f.middle - g.middle;
    const float far = Length(to);
    if (far < slack || far > size * 4) continue;
    const Mirror m = {(f.middle + g.middle) * 0.5f, to * (1 / far)};
    if (std::fabs(m.way.x) > 0.9f || Dot(m.Way(g.normal), f.normal) < 0.98f) continue;
    auto lies = [&](const UnitFace& a, const UnitFace& b) {  // (each corner of the one, mirrored, on the other's outline)
      return std::all_of(a.outline.begin(), a.outline.end(), [&](FlatPoint p) {
        const Vec3 q = m.Place(a.Place(p)) - b.middle;
        return std::fabs(Dot(q, b.normal)) < slack && ToOutline(b.outline, {Dot(q, b.across), Dot(q, b.up)}) < slack;
      });
    };
    if (!lies(g, f) || !lies(f, g)) continue;
    *mirror = m;
    return i;
  }
  return -1;
}

FlatPoint InnerPlace(const std::vector<FlatPoint>& p, float by) {  // (a place within an anticlockwise outline, close to its longest side)
  size_t longest = 0;
  float most = -1;
  for (size_t i = 0; i < p.size(); ++i)
    if (const FlatPoint a = p[i], b = p[(i + 1) % p.size()]; std::hypot(b[0] - a[0], b[1] - a[1]) > most) most = std::hypot(b[0] - a[0], b[1] - a[1]), longest = i;
  const FlatPoint a = p[longest], b = p[(longest + 1) % p.size()];
  const float l = std::max(most, 1e-12f);
  return {(a[0] + b[0]) * 0.5f - (b[1] - a[1]) / l * by, (a[1] + b[1]) * 0.5f + (b[0] - a[0]) / l * by};
}

// Where one painted colour field of a plate meets another: the plate drawn flat in small squares (`grain` across), a square's field by the texture
// it wears, small fields to what is round them; the sides between two fields followed into lines, a little over the plate's edge.
template <typename F>
std::vector<std::array<FlatPoint, 2>> BordersOf(const Sheet& sheet, int wide, int high, const F& fieldAt, float* grain) {
  std::vector<std::array<FlatPoint, 2>> out;
  const std::vector<FlatPoint>& outline = sheet.Face().outline;
  float low[2] = {1e30f, 1e30f}, most[2] = {-1e30f, -1e30f};
  for (const FlatPoint& p : outline)
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], p[k]), most[k] = std::max(most[k], p[k]);
  const float longest = std::max(most[0] - low[0], most[1] - low[1]), g = std::clamp(sheet.Texel(wide, high), longest / 384, longest / 16);
  constexpr int kRim = 4;  // squares round it
  const int w = static_cast<int>((most[0] - low[0]) / g) + 1 + kRim * 2, h = static_cast<int>((most[1] - low[1]) / g) + 1 + kRim * 2;
  low[0] -= kRim * g, low[1] -= kRim * g;
  constexpr uint8_t kNone = 255;
  std::vector<uint8_t> field(static_cast<size_t>(w) * static_cast<size_t>(h), kNone);
  auto at = [&](int x, int y) -> uint8_t& { return field[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]; };
  sheet.Worn(low[0], low[1], g, w, h, [&](int x, int y, FlatPoint worn) { at(x, y) = fieldAt(worn); });
  size_t full = 0;
  for (const uint8_t f : field) full += f != kNone;
  constexpr std::array<std::array<int, 2>, 4> kSides = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
  std::vector<uint8_t> seen(field.size(), 0);
  std::vector<std::array<int, 2>> part;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t f = at(x, y);
      if (f == kNone || seen[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) continue;
      part.assign(1, {x, y}), seen[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = 1;
      std::array<size_t, 3> round{};
      for (size_t n = 0; n < part.size(); ++n)
        for (const auto& [dx, dy] : kSides) {
          const int a = part[n][0] + dx, b = part[n][1] + dy;
          if (a < 0 || b < 0 || a >= w || b >= h || at(a, b) == kNone) continue;
          if (at(a, b) != f) ++round[at(a, b)];
          else if (uint8_t& s = seen[static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a)]; !s) s = 1, part.push_back({a, b});
        }
      const size_t to = static_cast<size_t>(std::max_element(round.begin(), round.end()) - round.begin());
      if (part.size() * 40 < full && round[to])
        for (const auto& [a, b] : part) at(a, b) = static_cast<uint8_t>(to);
    }
  if (const auto first = std::find_if(field.begin(), field.end(), [](uint8_t f) { return f != kNone; }); first == field.end() || std::none_of(first, field.end(), [&](uint8_t f) { return f != kNone && f != *first; })) return out;
  for (int n = 0; n < kRim; ++n) {  // (the fields go on over the edge)
    const std::vector<uint8_t> was = field;
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        if (at(x, y) != kNone) continue;
        for (const auto& [dx, dy] : kSides)
          if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h && at(x, y) == kNone) at(x, y) = was[static_cast<size_t>(y + dy) * static_cast<size_t>(w) + static_cast<size_t>(x + dx)];
      }
  }
  // the sides between two squares of two fields, from corner to corner; each corner's ways: right, left, up, down
  const int across = w + 1;
  std::vector<uint8_t> ways(static_cast<size_t>(across) * static_cast<size_t>(h + 1), 0);
  auto way = [&](int x, int y) -> uint8_t& { return ways[static_cast<size_t>(y) * static_cast<size_t>(across) + static_cast<size_t>(x)]; };
  auto differ = [](uint8_t a, uint8_t b) { return a != b && a != kNone && b != kNone; };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      if (x + 1 < w && differ(at(x, y), at(x + 1, y))) way(x + 1, y) |= 4, way(x + 1, y + 1) |= 8;
      if (y + 1 < h && differ(at(x, y), at(x, y + 1))) way(x, y + 1) |= 1, way(x + 1, y + 1) |= 2;
    }
  auto count = [](uint8_t v) { return (v & 1) + (v >> 1 & 1) + (v >> 2 & 1) + (v >> 3 & 1); };
  auto walk = [&](int x, int y, int k) {
    std::vector<FlatPoint> line = {{low[0] + static_cast<float>(x) * g, low[1] + static_cast<float>(y) * g}};
    const int fromX = x, fromY = y;
    for (;;) {
      way(x, y) &= static_cast<uint8_t>(~(1 << k));
      x += kSides[static_cast<size_t>(k)][0], y += kSides[static_cast<size_t>(k)][1];
      uint8_t& here = way(x, y);
      const bool through = count(here) == 2;
      here &= static_cast<uint8_t>(~(1 << (k ^ 1)));
      line.push_back({low[0] + static_cast<float>(x) * g, low[1] + static_cast<float>(y) * g});
      if (!through || (x == fromX && y == fromY)) break;
      k = here & 1 ? 0 : here & 2 ? 1 : here & 4 ? 2 : 3;
    }
    const bool loop = x == fromX && y == fromY && line.size() > 4;
    {  // (its stairs: each place the middle of the five round it)
      const std::vector<FlatPoint> was = line;
      const int n = static_cast<int>(was.size()), turns = n - 1;
      for (int i = loop ? 0 : 1; i < (loop ? n : n - 1); ++i) {
        const int far = loop ? 2 : std::min({2, i, n - 1 - i});
        FlatPoint sum{};
        for (int d = -far; d <= far; ++d) {
          const FlatPoint& q = was[static_cast<size_t>(loop ? ((i + d) % turns + turns) % turns : i + d)];
          sum = {sum[0] + q[0], sum[1] + q[1]};
        }
        line[static_cast<size_t>(i)] = {sum[0] / static_cast<float>(far * 2 + 1), sum[1] / static_cast<float>(far * 2 + 1)};
      }
    }
    const size_t half = line.size() / 2;  // (a loop has no two ends to be straight between)
    if (loop) {
      std::vector<FlatPoint> a = Straight({line.begin(), line.begin() + static_cast<std::ptrdiff_t>(half) + 1}, g * 1.1f), b = Straight({line.begin() + static_cast<std::ptrdiff_t>(half), line.end()}, g * 1.1f);
      a.insert(a.end(), b.begin() + 1, b.end()), line = std::move(a);
    } else line = Straight(line, g * 1.1f);
    for (size_t i = 1; i < line.size(); ++i) out.push_back({line[i - 1], line[i]});
  };
  for (const bool loops : {false, true})
    for (int y = 0; y <= h; ++y)
      for (int x = 0; x <= w; ++x)
        for (int k = 0; k < 4; ++k)
          if ((way(x, y) & (1 << k)) && (loops || count(way(x, y)) != 2)) walk(x, y, k);
  *grain = g;
  return out;
}

// The least of the parts a place lies in (-1: in none).
int ClosedAt(const std::vector<std::vector<FlatPoint>>& parts, FlatPoint at) {
  int best = -1;
  for (size_t i = 0; i < parts.size(); ++i)
    if (InOutline(parts[i], at) && (best < 0 || AreaOf(parts[i]) < AreaOf(parts[static_cast<size_t>(best)]))) best = static_cast<int>(i);
  return best;
}

std::vector<FlatPoint> ConvexOf(std::vector<FlatPoint> p) {  // (anticlockwise)
  std::sort(p.begin(), p.end());
  std::vector<FlatPoint> h;
  auto side = [](FlatPoint a, FlatPoint b, FlatPoint c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); };
  for (int way = 0; way < 2; ++way) {
    const size_t begin = h.size();
    for (const FlatPoint& q : p) {
      while (h.size() >= begin + 2 && side(h[h.size() - 2], h.back(), q) <= 0) h.pop_back();
      h.push_back(q);
    }
    h.pop_back();
    std::reverse(p.begin(), p.end());
  }
  return h;
}

// The cells of the texture (256 by 256) a face wears.
std::vector<uint32_t> CellsOf(const render::UnitSurface& s, const UnitFaces& faces, int which) {
  constexpr float n = 256;
  std::vector<uint32_t> cells;
  for (uint32_t t = 0; t * 3 + 2 < s.corners.size(); ++t) {
    if (faces.Of(t) != which) continue;
    const auto &a = s.places[s.corners[t * 3]], &b = s.places[s.corners[t * 3 + 1]], &c = s.places[s.corners[t * 3 + 2]];
    const int parts = std::clamp(static_cast<int>(std::max({std::fabs(b[0] - a[0]), std::fabs(b[1] - a[1]), std::fabs(c[0] - a[0]), std::fabs(c[1] - a[1])}) * n * 2) + 1, 1, 512);
    for (int i = 0; i < parts; ++i)
      for (int k = 0; k < parts - i; ++k) {
        const float u = (static_cast<float>(i) + 0.33f) / static_cast<float>(parts), v = (static_cast<float>(k) + 0.33f) / static_cast<float>(parts);
        float x = a[0] + (b[0] - a[0]) * u + (c[0] - a[0]) * v, y = a[1] + (b[1] - a[1]) * u + (c[1] - a[1]) * v;
        x -= std::floor(x), y -= std::floor(y);
        cells.push_back(static_cast<uint32_t>(std::min(y * n, n - 1)) * 256 + static_cast<uint32_t>(std::min(x * n, n - 1)));
      }
  }
  std::sort(cells.begin(), cells.end());
  cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
  return cells;
}

// [smears] How far the sheet's pixel goes on a triangle the way it goes farthest, world units (huge where it wears a point or a line of the
// texture only): a line narrower than that is none there but a smear.
float PixelReach(const render::UnitSurface& s, size_t t, int wide, int high, float scale) {
  const uint32_t* c = &s.corners[t * 3];
  const Vec3 e = (s.points[c[1]] - s.points[c[0]]) * scale, f = (s.points[c[2]] - s.points[c[0]]) * scale;
  const float w = static_cast<float>(wide), h = static_cast<float>(high);
  const float eu = (s.places[c[1]][0] - s.places[c[0]][0]) * w, ev = (s.places[c[1]][1] - s.places[c[0]][1]) * h, fu = (s.places[c[2]][0] - s.places[c[0]][0]) * w, fv = (s.places[c[2]][1] - s.places[c[0]][1]) * h;
  const float det = eu * fv - fu * ev;
  if (std::fabs(det) < 1e-5f) return 1e9f;
  const Vec3 u = (e * fv - f * ev) * (1 / det), v = (f * eu - e * fu) * (1 / det);
  const float a = Dot(u, u), b = Dot(v, v), m = Dot(u, v);
  return std::sqrt((a + b) * 0.5f + std::sqrt((a - b) * (a - b) * 0.25f + m * m));
}

// The middle of a line's longest piece: well within its plate (its ends lie on the edge, where two plates are as near).
PaintPoint MiddleOf(const UnitStroke& s) {
  PaintPoint out = s.points.front();
  float most = 0;
  for (size_t i = 1; i < s.points.size(); ++i)
    if (const float l = Length(s.points[i].at - s.points[i - 1].at); !s.points[i].starts && l > most) most = l, out = s.points[i], out.at = (s.points[i].at + s.points[i - 1].at) * 0.5f;
  return out;
}

// The plate a place is on.
int PlateOf(const UnitFaces& faces, const render::UnitSurface& surface, const PaintPoint& at) { return faces.Nearest(surface, at); }

}  // namespace

std::string MapCommands::LineSetsJson(const UnitPaint& paint, const render::Model& model, bool points) {
  auto list = [&](const std::vector<PaintPoint>& of) {
    std::string out;
    for (const PaintPoint& p : of)
      out += std::string(out.empty() ? "" : ",") + "{\"bone\":" + Quoted(static_cast<size_t>(p.bone) < model.bones.size() ? model.bones[static_cast<size_t>(p.bone)].name : "") + ",\"at\":[" + Num(p.at.x) + "," + Num(p.at.y) + "," + Num(p.at.z) +
             "],\"normal\":[" + Num(p.normal.x) + "," + Num(p.normal.y) + "," + Num(p.normal.z) + "]}";
    return "[" + out + "]";
  };
  std::string json;
  for (const LineSet& s : paint.sets) {
    const LineRule& r = s.rule;
    const auto lines = std::count_if(paint.strokes.begin(), paint.strokes.end(), [&](const UnitStroke& k) { return k.set == s.id; });
    json += std::string(json.empty() ? "" : ",") + "{\"set\":" + std::to_string(s.id) + ",\"layer\":" + std::to_string(s.layer) + ",\"lines\":" + std::to_string(lines) + ",\"faction\":" + Quoted(r.faction) + ",\"pattern\":" + Quoted(r.pattern) +
            ",\"density\":" + Num(r.density) + ",\"inset\":" + Num(r.inset) + ",\"border\":" + std::to_string(r.border) + ",\"corners\":" + Num(r.corners) + ",\"angle\":" + Num(r.angle) + ",\"cut\":" + Num(r.cut) + ",\"bands\":" + std::to_string(r.bands) + ",\"open\":" + Num(r.open) +
            ",\"slots\":" + std::to_string(r.slots) + ",\"grilles\":" + std::to_string(r.grilles) + ",\"cell\":" + (s.cell ? "true" : "false") +
            ",\"gap\":" + Num(r.gap) + ",\"raise\":" + Num(r.raise) + ",\"seed\":" + std::to_string(r.seed) + ",\"bend\":" + Num(s.bend) + ",\"least\":" + Num(s.least) + ",\"whole\":" + (s.whole ? "true" : "false") + ",\"mirror\":" + (s.mirror ? "true" : "false") +
            ",\"section\":" + (points ? list(s.section) : s.section.empty() ? "false" : "true") + (points ? ",\"plates\":" + list(s.plates) : ",\"plates\":" + std::to_string(s.plates.size())) + "}";
  }
  return "[" + json + "]";
}

int MapCommands::ReadLineSets(const JsonValue& list, const render::Model& model, UnitPaint* paint) {
  int left = 0;
  for (const JsonValue& v : list.items) {
    LineSet s;
    s.id = static_cast<uint32_t>(v["set"].NumberOr(0)), s.layer = static_cast<uint32_t>(v["layer"].NumberOr(0));
    if (!s.id) continue;
    LineRule& r = s.rule;
    auto number = [&](const char* name, float was) { return static_cast<float>(v[name].NumberOr(was)); };
    r.faction = v["faction"].StringOr(r.faction), r.pattern = v["pattern"].StringOr(r.pattern);
    r.density = number("density", r.density), r.inset = number("inset", r.inset), r.corners = number("corners", r.corners), r.angle = number("angle", r.angle), r.cut = number("cut", r.cut);
    r.gap = number("gap", r.gap), r.raise = number("raise", r.raise), r.border = static_cast<int>(number("border", 1)), r.bands = static_cast<int>(number("bands", 1)), r.seed = static_cast<int>(number("seed", 1));
    r.open = number("open", 0), r.slots = static_cast<int>(number("slots", 0)), r.grilles = static_cast<int>(number("grilles", 0)), s.cell = YesOf(v["cell"], false);  // (none in a file of before these: as it was)
    s.bend = number("bend", s.bend), s.least = number("least", s.least), s.whole = YesOf(v["whole"], false), s.mirror = YesOf(v["mirror"], true);
    bool whole = true;
    auto read = [&](const JsonValue& of, std::vector<PaintPoint>* to) {
      for (const JsonValue& p : of.items) {
        if (p["at"].items.size() < 3 || p["normal"].items.size() < 3) continue;
        const std::string bone = p["bone"].StringOr("");
        const auto at = std::find_if(model.bones.begin(), model.bones.end(), [&](const render::ModelBone& b) { return b.name == bone; });
        auto three = [](const JsonValue& t) { return Vec3{static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number), static_cast<float>(t.items[2].number)}; };
        if (at != model.bones.end()) to->push_back({static_cast<int>(at - model.bones.begin()), three(p["at"]), three(p["normal"]), false});
        else whole = false;
      }
    };
    read(v["plates"], &s.plates), read(v["section"], &s.section);
    paint->next = std::max(paint->next, s.id + 1);
    paint->sets.push_back(std::move(s));
    left += !whole;
  }
  return left;
}

bool MapCommands::DoGenerate(const std::string& name, const JsonValue& v) {
  if (name != "lines_generate") return false;
  render::ModelCache& models = picture_->world()->models;
  const std::string unit = LowerOf(v["unit"].StringOr(paintOpen_));
  if (unit.empty() || paintOpen_ != unit) return Failed(unit.empty() ? "no unit is open: paint_open first" : unit + " is not open: paint_open first"), true;
  std::string why;
  if (!ReadPaint(unit, &why)) return Failed(why), true;
  const render::Model* model = models.Unit(unit);
  const auto surface = models.Surface(unit);
  if (!surface) return Failed("the model of " + unit + " cannot be painted on"), true;
  const Vec3 box = (model->boundsMax - model->boundsMin) * model->scale;
  const float size = std::max({box.x, box.y, box.z}), extent = Length(box), scale = model->scale;
  const uint32_t id = static_cast<uint32_t>(v["set"].NumberOr(0));
  const bool again = YesOf(v["again"], false), last = !undo_.empty() && undo_.back().command == "unit_paint" && undo_.back().unit == unit;
  UnitPaint p = again && last && !id ? *undo_.back().unitPaintBefore : *PaintOf(unit);  // (as paint_add: the set this one is in place of was never there)

  auto emptied = [&p](uint32_t but) {  // (sets that have no line left, their layer taken away for one)
    std::erase_if(p.sets, [&](const LineSet& s) { return s.id != but && std::none_of(p.strokes.begin(), p.strokes.end(), [&](const UnitStroke& k) { return k.set == s.id; }); });
  };
  emptied(id);

  // the set: a new one, or that one with the values given
  LineSet set;
  auto at = std::find_if(p.sets.begin(), p.sets.end(), [id](const LineSet& s) { return s.id == id; });
  if (id && at == p.sets.end()) return Failed("there is no set " + std::to_string(id) + "; paint_list gives them"), true;
  if (id) set = *at;
  else set.rule.gap = size * 0.004f, set.rule.raise = set.rule.gap * 0.5f;
  if (id && (YesOf(v["remove"], false) || YesOf(v["keep"], false))) {
    const bool keep = YesOf(v["keep"], false);
    size_t count = 0;
    for (UnitStroke& s : p.strokes)
      if (s.set == id && keep) s.set = 0, ++count;
    if (!keep) count = std::erase_if(p.strokes, [id](const UnitStroke& s) { return s.set == id; });
    p.sets.erase(at);
    ChangePaint(unit, std::move(p), again);
    return Done("{\"set\":" + std::to_string(id) + (keep ? ",\"kept\":" : ",\"removed\":") + std::to_string(count) + "}"), true;
  }
  LineRule& r = set.rule;
  auto number = [&](const char* value, float was) { return static_cast<float>(v[value].NumberOr(was)); };
  const std::string was = r.faction;
  r.faction = LowerOf(v["faction"].StringOr(id ? r.faction : unit.size() > 1 && LowerOf(unit)[1] == 'e' ? "uef" : unit.size() > 1 && LowerOf(unit)[1] == 'a' ? "aeon" : unit.size() > 1 && LowerOf(unit).substr(0, 2) == "xs" ? "seraphim" : "cybran"));  // (UEL0201)
  if (r.faction != "cybran" && r.faction != "uef" && r.faction != "aeon" && r.faction != "seraphim") return Failed("faction is cybran, uef, aeon or seraphim"), true;
  const bool uef = r.faction == "uef", aeon = r.faction == "aeon", sera = r.faction == "seraphim", round = aeon || sera;  // (round: their hulls are)
  if (!id && (uef || round)) r.gap = size * (sera ? std::clamp(0.0075f * std::pow(2 / std::max(size, 0.1f), 0.45f), 0.003f, 0.0075f) : aeon ? 0.0035f : 0.003f), r.raise = r.gap * (round ? 0.25f : 0.5f);
  if (was != r.faction && std::fabs(r.angle - (was == "cybran" ? 30.0f : 45.0f)) < 1e-3f) r.angle = r.faction == "cybran" ? 30.0f : 45.0f;
  const bool wasRound = was == "aeon" || was == "seraphim";
  if ((!id || wasRound != round) && std::fabs(set.bend - (id && wasRound ? 45.0f : 20.0f)) < 1e-3f) set.bend = round ? 45.0f : 20.0f;
  if ((!id || (was == "seraphim") != sera) && std::fabs(set.least - (id && was == "seraphim" ? 0.014f : 0.025f)) < 1e-4f) set.least = sera ? 0.014f : 0.025f;  // (their pointed hulls have narrow sides)
  r.pattern = LowerOf(v["pattern"].StringOr(was != r.faction && r.pattern != "border" ? "full" : r.pattern));
  if (sera && r.pattern != "full" && r.pattern != "rings" && r.pattern != "ovals" && r.pattern != "veins" && r.pattern != "border") return Failed("pattern is full, rings, ovals, veins or border"), true;
  if (sera) {
  } else if (aeon ? r.pattern != "full" && r.pattern != "flow" && r.pattern != "brackets" && r.pattern != "sweeps" && r.pattern != "circuit" && r.pattern != "border"
      : uef ? r.pattern != "full" && r.pattern != "panels" && r.pattern != "ribs" && r.pattern != "border" : r.pattern != "full" && r.pattern != "traces" && r.pattern != "cuts" && r.pattern != "border" && r.pattern != "web")
    return Failed(aeon ? "pattern is full, flow, brackets, sweeps, circuit or border" : uef ? "pattern is full, panels, ribs or border" : "pattern is full, traces, cuts, border or web"), true;
  const float rises = std::fabs(r.raise - r.gap * 0.5f) < r.gap * 1e-3f ? 0.5f : std::fabs(r.raise - r.gap * 0.25f) < r.gap * 1e-3f ? 0.25f : 0.0f;  // (the usual share of the gap: it goes with it)
  r.density = number("density", r.density), r.inset = number("inset", r.inset), r.corners = number("corners", r.corners), r.angle = number("angle", r.angle), r.cut = number("cut", r.cut);
  r.gap = number("gap", r.gap), r.raise = number("raise", rises > 0 ? r.gap * rises : r.raise), r.border = static_cast<int>(number("border", static_cast<float>(r.border))), r.bands = static_cast<int>(number("bands", static_cast<float>(r.bands)));
  r.open = number("open", r.open), r.slots = static_cast<int>(number("slots", static_cast<float>(r.slots))), r.grilles = static_cast<int>(number("grilles", static_cast<float>(r.grilles)));
  r.seed = static_cast<int>(v["seed"].NumberOr(r.seed)) + (id && YesOf(v["next"], false) ? 1 : 0);
  set.bend = number("bend", set.bend), set.least = number("least", set.least), set.mirror = YesOf(v["mirror"], set.mirror), set.whole = YesOf(v["whole"], set.whole);

  // where
  std::vector<PaintPoint> named;
  if (!v["places"].items.empty()) {
    for (const JsonValue& t : v["places"].items) {
      PaintPoint q;
      if (t.items.size() < 3 || !PlaceOn(*surface, {static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number), static_cast<float>(t.items[2].number)}, "nearest", &q)) return Failed("nothing of " + unit + " is at that place"), true;
      named.push_back(q);
    }
  } else if (!v["pixels"].items.empty()) {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    const bool own = v["window"].items.size() == 3;
    if (!own && (which >= shots_.size() || shotMap_ != ground_.map)) return Failed("there is no such picture of this map: view_shot first"), true;
    const float across = own ? static_cast<float>(v["window"].items[0].number) : static_cast<float>(shotWidth_), down = own ? static_cast<float>(v["window"].items[1].number) : static_cast<float>(shotHeight_);
    for (const JsonValue& t : v["pixels"].items) {
      std::vector<PaintPoint> one;
      if (t.items.size() < 2 || !PaintPath(own ? camera : shots_[which].camera, {{static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number)}}, across, down, unit, "fill", &one, &why)) return Failed(why), true;
      named.push_back(one.front());
    }
  }
  for (PaintPoint& q : named) q.normal = FlatNormalAt(*surface, q), q.starts = false;
  const bool section = YesOf(v["section"], false), cell = YesOf(v["cell"], false);
  if (cell && (section || YesOf(v["whole"], false))) return Failed("cell is by itself: no section, not whole"), true;
  if (section && named.size() < 3) return Failed("a section has three corners or more: pixels or places"), true;
  if (!named.empty()) {
    set.whole = false, set.cell = cell;
    if (section) set.section = named, set.plates = {named[0]};
    else set.section.clear(), set.plates = named;
  }
  if (!id && named.empty() && !set.whole) return Failed("pixels or places of the plates, or whole, are needed"), true;
  if (set.whole) set.cell = false;

  if (plates_.first != surface) plates_ = {surface, {}};
  std::shared_ptr<const UnitFaces>& kept = plates_.second[set.bend];
  if (!kept) kept = std::make_shared<const UnitFaces>(*surface, scale, extent, set.bend);
  const std::shared_ptr<const UnitFaces> faces = kept;

  // its lines before go; and those of other sets on a plate named now (whole plates of theirs and of this one)
  if (!id) set.id = p.next++;
  std::erase_if(p.strokes, [&](const UnitStroke& s) { return s.set == set.id; });
  std::vector<int> on;  // the plates
  size_t shared = 0, coarse = 0;
  if (set.whole) {
    std::erase_if(p.strokes, [&](const UnitStroke& s) { return s.set && std::any_of(p.sets.begin(), p.sets.end(), [&](const LineSet& k) { return k.id == s.set && k.whole; }); });  // (the whole unit once: in place of the last)
    emptied(set.id);
    std::set<int> theirs;
    for (const LineSet& s : p.sets)
      if (s.id != set.id)
        for (const PaintPoint& q : s.plates)
          if (const int f = PlateOf(*faces, *surface, q); f >= 0) {
            theirs.insert(f);
            if (const int t = TwinOf(*faces, f, extent); s.mirror && t >= 0) theirs.insert(t);
          }
    std::vector<int> order(faces->All().size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    auto seen = [&](int i) {  // (of two alike that wear the same part, a wing's top and its underside, the upper one)
      const UnitFace& f = faces->All()[static_cast<size_t>(i)];
      return f.area * (aeon && f.normal.y > 0.3f ? 1.1f : 1.0f);
    };
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return seen(a) > seen(b); });
    std::vector<uint8_t> blurred(order.size());  // (more than half of it has pixels as wide as a line: none there)
    if (const auto skin = skins_.find(unit); skin != skins_.end() && skin->second->Sheet(PaintSheet::Color)) {
      const PaintSheet& sheet = *skin->second->Sheet(PaintSheet::Color);
      std::vector<std::array<float, 2>> area(order.size());
      for (size_t t = 0; t * 3 + 2 < surface->corners.size(); ++t) {
        const int f = faces->Of(static_cast<uint32_t>(t));
        if (f < 0) continue;
        const uint32_t* c = &surface->corners[t * 3];
        const float a = Length(Cross(surface->points[c[1]] - surface->points[c[0]], surface->points[c[2]] - surface->points[c[0]]));
        area[static_cast<size_t>(f)][0] += a;
        if (PixelReach(*surface, t, sheet.Width(), sheet.Height(), scale) > r.gap) area[static_cast<size_t>(f)][1] += a;
      }
      for (size_t i = 0; i < area.size(); ++i) blurred[i] = area[i][1] > area[i][0] * 0.5f;
    }
    std::vector<uint8_t> worn(256 * 256);  // (where plates wear the same part of the texture the largest gets the lines, the others show them too: two layouts there would cross)
    for (const int i : order) {
      const UnitFace& f = faces->All()[static_cast<size_t>(i)];
      if (f.area / std::max({f.wide, f.high, 1e-9f}) < set.least * size || theirs.contains(i)) continue;
      const int twin = set.mirror ? TwinOf(*faces, i, extent) : -1;
      if (f.middle.x < -extent * 0.01f && twin >= 0) continue;  // (its twin wears the lines for both)
      if (blurred[static_cast<size_t>(i)]) {
        ++coarse;
        continue;
      }
      const std::vector<uint32_t> cells = CellsOf(*surface, *faces, i);
      if (static_cast<size_t>(std::count_if(cells.begin(), cells.end(), [&](uint32_t c) { return worn[c]; })) > cells.size() / 3) {
        ++shared;
        continue;
      }
      for (const uint32_t c : cells) worn[c] = 1;
      if (twin >= 0)
        for (const uint32_t c : CellsOf(*surface, *faces, twin)) worn[c] = 1;
      on.push_back(i);
    }
    if (on.empty()) return Failed("no plate of " + unit + " is as wide as that: a smaller least, or a larger bend"), true;
  } else {
    for (const PaintPoint& q : set.plates)
      if (const int f = PlateOf(*faces, *surface, q); f >= 0 && std::find(on.begin(), on.end(), f) == on.end()) on.push_back(f);
    if (on.empty()) return Failed("there is no plate there"), true;
    const bool plain = set.section.empty() && !set.cell;
    if (plain)
      for (LineSet& s : p.sets) {
        if (s.id == set.id || s.whole || s.cell || !s.section.empty()) continue;
        std::erase_if(s.plates, [&](const PaintPoint& q) {
          const int f = PlateOf(*faces, *surface, q);
          return std::any_of(on.begin(), on.end(), [&](int o) { return o == f || (s.mirror && set.mirror && TwinOf(*faces, o, extent) == f); });
        });
        if (s.plates.empty()) std::erase_if(p.strokes, [&](const UnitStroke& k) { return k.set == s.id; });  // (all its plates are named: all its lines go)
      }
    if (plain)
      std::erase_if(p.strokes, [&](const UnitStroke& s) {
        if (!s.set || s.points.empty()) return false;
        const auto of = std::find_if(p.sets.begin(), p.sets.end(), [&](const LineSet& k) { return k.id == s.set; });
        if (of != p.sets.end() && (of->cell || !of->section.empty())) return false;
        const int f = PlateOf(*faces, *surface, MiddleOf(s));
        return std::any_of(on.begin(), on.end(), [&](int o) { return o == f || (s.mirror && set.mirror && TwinOf(*faces, o, extent) == f); });
      });
  }

  const std::string layerName = v["layer"].StringOr("Lines");
  auto layer = v["layer"].kind != JsonValue::String && set.layer ? std::find_if(p.layers.begin(), p.layers.end(), [&](const PaintLayer& l) { return l.id == set.layer; }) : p.layers.end();
  if (layer == p.layers.end()) layer = std::find_if(p.layers.begin(), p.layers.end(), [&](const PaintLayer& l) { return l.name == layerName; });
  if (layer == p.layers.end()) p.layers.push_back({p.next++, layerName}), layer = p.layers.end() - 1;
  set.layer = layer->id;

  // the lines already there, both sides of a mirrored one
  auto linesThere = [&](bool cells) {
    std::vector<std::vector<PaintPoint>> lines;
    for (const UnitStroke& s : p.strokes) {
      const PaintLayer* l = p.Layer(s.layer);
      if (!s.Lined() || (l && !l->show)) continue;
      if (!cells && s.set && std::any_of(p.sets.begin(), p.sets.end(), [&](const LineSet& k) { return k.id == s.set && k.cell; })) continue;
      for (const UnitStroke& copy : PaintCopies(s))
        for (std::vector<PaintPoint>& side : PaintSides(copy, *model)) lines.push_back(std::move(side));
    }
    return lines;
  };
  // those on a plate, flat
  const float slack = std::max(r.gap * 0.5f, extent * 0.0005f), tall = extent * 0.006f, reach = std::max(r.gap * 2.5f, extent * 0.0015f);
  auto flatOn = [&](const Sheet& sheet, const std::vector<std::vector<PaintPoint>>& lines) {
    std::vector<std::array<FlatPoint, 2>> out;
    for (const std::vector<PaintPoint>& t : lines) {
      std::vector<FlatPoint> run;
      auto end = [&] {
        run = Straight(run, r.gap * 0.3f);  // (one of many places is as straight as the one it looks like)
        for (size_t i = 1; i < run.size(); ++i) out.push_back({run[i - 1], run[i]});
        run.clear();
      };
      FlatPoint last{};
      bool lastHere = false, lastUnder = false;
      for (size_t i = 0; i < t.size(); ++i) {
        float h = 0, z = 0;
        const FlatPoint a = sheet.Flat(t[i].at, &h);
        PaintPoint on;
        const bool over_ = sheet.Lift(a, slack, &on, &z);
        const bool here = over_ && Dot(t[i].normal, sheet.Face().normal) > 0.5f && std::fabs(z - h) < (Dot(t[i].normal, on.normal) > 0.85f ? tall : slack);
        const bool under = over_ && !here && std::fabs(z - h) > slack;  // (on a surface that only comes close to this one)
        if (t[i].starts || !i) end();
        else if ((here && !lastUnder) || (lastHere && !under)) {
          if (run.empty()) run.push_back(last);
          run.push_back(a);
        } else end();
        last = a, lastHere = here, lastUnder = under;
      }
      end();
    }
    return out;
  };
  if (set.cell)  // (a part named again: the lines that another set made in it go)
    for (const PaintPoint& q : set.plates) {
      const int which = PlateOf(*faces, *surface, q);
      if (which < 0) continue;
      const Sheet sheet(*surface, *faces, which, scale);
      const std::vector<std::vector<FlatPoint>> parts = ClosedParts(sheet.Face().outline, flatOn(sheet, linesThere(false)), reach);
      const int mine = ClosedAt(parts, sheet.Flat(q.at));
      if (mine < 0) continue;
      auto within = [&](Vec3 at) {  // (what lies in a smaller part inside it is not its own)
        float h = 0, z = 0;
        const FlatPoint a = sheet.Flat(at, &h);
        return ClosedAt(parts, a) == mine && sheet.Lift(a, slack, nullptr, &z) && std::fabs(z - h) < tall;
      };
      for (LineSet& k : p.sets) {
        if (!k.cell || k.id == set.id) continue;
        bool over = false;  // (its lines here are the mirrored ones of a cell on the other side)
        std::erase_if(p.strokes, [&](const UnitStroke& s) {
          if (s.set != k.id || s.points.empty()) return false;
          const Vec3 half = MiddleOf(s).at;
          if (within(half)) return true;
          const bool other = s.mirror && set.mirror && within(Over(half));
          over = over || other;
          return other;
        });
        std::erase_if(k.plates, [&](const PaintPoint& o) { return within(o.at) || (over && within(Over(o.at))); });
      }
    }
  const std::vector<std::vector<PaintPoint>> there = linesThere(true);
  // the original's own paint, where the unit still wears it: its marks, and an Aeon's colour fields (they part a plate as lines do)
  const std::shared_ptr<const OldLines> paint = OldLinesOf(unit, p.wipeContrast, p.wipeWidth);
  const bool fielded = aeon && !set.cell && !paint->field.empty();
  auto pixelOf = [&](FlatPoint worn) {
    return std::array<int, 2>{std::min(static_cast<int>((worn[0] - std::floor(worn[0])) * static_cast<float>(paint->w)), paint->w - 1), std::min(static_cast<int>((worn[1] - std::floor(worn[1])) * static_cast<float>(paint->h)), paint->h - 1)};
  };
  auto fieldAt = [&](FlatPoint worn) {
    const auto [x, y] = pixelOf(worn);
    return paint->field[static_cast<size_t>(y) * static_cast<size_t>(paint->w) + static_cast<size_t>(x)];
  };
  auto bordersOn = [&](const Sheet& sheet, float* grain) {
    std::vector<std::array<FlatPoint, 2>> out;
    *grain = 0;
    if (fielded) out = BordersOf(sheet, paint->w, paint->h, fieldAt, grain);
    return out;
  };
  const bool lampsOnly = paint->mask.empty() && !paint->marks.empty();  // (a remastered unit's: the groove's round end is to stop before the lamp too)
  auto marked = [&](FlatPoint worn, int reachOfMark) {
    if (paint->marks.empty()) return false;
    const auto [x, y] = pixelOf(worn);
    for (int b = std::max(y - reachOfMark, 0); b <= std::min(y + reachOfMark, paint->h - 1); ++b)
      for (int a = std::max(x - reachOfMark, 0); a <= std::min(x + reachOfMark, paint->w - 1); ++a)
        if (paint->marks[static_cast<size_t>(b) * static_cast<size_t>(paint->w) + static_cast<size_t>(a)]) return true;
    return false;
  };

  std::vector<std::array<Vec3, 3>> lamps;  // (a remastered unit's lamps are often small faces of their own lying on a plate: lines stop before them as well)
  if (lampsOnly)
    for (size_t t = 0; t * 3 + 2 < surface->corners.size(); ++t) {
      const uint32_t* c = &surface->corners[t * 3];
      int lit = 0;
      for (const auto& [a, b] : {std::pair{0.34f, 0.33f}, {0.6f, 0.2f}, {0.2f, 0.6f}, {0.2f, 0.2f}}) {
        const auto &p0 = surface->places[c[0]], &p1 = surface->places[c[1]], &p2 = surface->places[c[2]];
        const auto [x, y] = pixelOf({p0[0] + (p1[0] - p0[0]) * a + (p2[0] - p0[0]) * b, p0[1] + (p1[1] - p0[1]) * a + (p2[1] - p0[1]) * b});
        lit += paint->marks[static_cast<size_t>(y) * static_cast<size_t>(paint->w) + static_cast<size_t>(x)];
      }
      if (lit >= 2) lamps.push_back({surface->points[c[0]], surface->points[c[1]], surface->points[c[2]]});
    }

  JsonValue values;
  values.kind = JsonValue::Object;
  JsonValue kind;
  kind.kind = JsonValue::String, kind.text = "contour";
  values.members.push_back({"kind", kind});
  UnitStroke own;
  if (!NewStroke(values, unit, &own, &why)) return Failed(why), true;
  own.origin = "gen", own.layer = set.layer, own.set = set.id;
  own.raise[0] = own.raise[1] = r.raise;
  if (aeon) own.edge = 0.2f, own.color[0] = own.color[1] = 0.05f, own.color[2] = 0.055f;  // (its lines are thin and dark, not pale cuts)
  if (sera) own.army = 1, own.depth = 0.5f, own.edge = 0.8f;  // (its lines are inlaid in the army's colour)
  size_t lines = 0, plates = 0, bare = 0;
  float length = 0;
  struct PlateMade {
    std::vector<std::pair<MadeLine, bool>> made;
    std::vector<UnitStroke> strokes;
    bool bare = false;
  };
  std::vector<PlateMade> done(on.size());
  render::Jobs::Shared().Run(static_cast<int>(on.size()), [&](int number) {  // (each plate by itself: the same lines whatever order they are made in)
    const int itself = on[static_cast<size_t>(number)];
    PlateMade& mine = done[static_cast<size_t>(number)];
    const Sheet sheet(*surface, *faces, itself, scale);
    std::vector<std::pair<MadeLine, bool>>& made = mine.made;
    auto madeOn = [&](const int which, const Sheet& sheet) {
      const UnitFace& f = sheet.Face();
      PlateToLine plate;
      plate.outline = f.outline, plate.unit = size, plate.picked = !set.whole;
      plate.seed = static_cast<uint32_t>(std::lround((f.middle.x + 77) / extent * 900) * 73856093 ^ std::lround((f.middle.y + 77) / extent * 900) * 19349663 ^ std::lround((f.middle.z + 77) / extent * 900) * 83492791);
      plate.there = flatOn(sheet, there);
      float grain = 0;
      std::vector<std::array<FlatPoint, 2>> fields = bordersOn(sheet, &grain);
      plate.lead = {f.across.z, f.up.z};
      if (std::hypot(plate.lead[0], plate.lead[1]) < 0.5f) plate.lead = {f.across.x, f.up.x};
      bool mirror = set.mirror;
      const bool alike = mirror && HalvesAlike(f, extent);
      if (mirror && !alike && set.section.empty() && TwinOf(*faces, which, extent) < 0) mirror = false;
      plate.middle[0] = -f.across.x, plate.middle[1] = -f.up.x, plate.middle[2] = f.middle.x;
      const float l = std::max(std::hypot(plate.middle[0], plate.middle[1]), 1e-9f);
      for (float& m : plate.middle) m /= l;
      auto over = [&](std::vector<FlatPoint> part) {  // (on the other half)
        for (FlatPoint& q : part) {
          const float d = (q[0] * plate.middle[0] + q[1] * plate.middle[1] - plate.middle[2]) * 2;
          q = {q[0] - plate.middle[0] * d, q[1] - plate.middle[1] * d};
        }
        std::reverse(part.begin(), part.end());
        return part;
      };
      auto same = [&](const std::vector<FlatPoint>& a, const std::vector<FlatPoint>& b) {
        const float off = std::max(reach * 1.5f, extent * 0.012f);  // (lines traced or drawn by hand are not quite the same on both sides)
        return std::fabs(AreaOf(a) - AreaOf(b)) < AreaOf(a) * 0.12f && std::all_of(a.begin(), a.end(), [&](FlatPoint q) { return ToOutline(b, q) < off; }) && std::all_of(b.begin(), b.end(), [&](FlatPoint q) { return ToOutline(a, q) < off; });
      };

      const std::vector<std::array<FlatPoint, 2>> real = plate.there;
      if (alike)  // (lines there count on both halves: what is made is alike on them, whatever one's own lines are)
        for (size_t i = 0, n = plate.there.size(); i < n; ++i) {
          const std::vector<FlatPoint> t = over({plate.there[i][0], plate.there[i][1]});
          plate.there.push_back({t[0], t[1]});
        }

      if (alike && !fields.empty()) {  // (the one half's colour fields on both)
        std::vector<std::array<FlatPoint, 2>> both;
        for (const auto& [a, b] : fields) {
          const float da = a[0] * plate.middle[0] + a[1] * plate.middle[1] - plate.middle[2], db = b[0] * plate.middle[0] + b[1] * plate.middle[1] - plate.middle[2];
          if (da > 0 && db > 0) continue;
          const float t = da > 0 || db > 0 ? da / (da - db) : 0;
          const FlatPoint m = {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
          const std::array<FlatPoint, 2> piece = {da > 0 ? m : a, db > 0 ? m : b};
          const std::vector<FlatPoint> other = over({piece[0], piece[1]});
          both.push_back(piece), both.push_back({other[0], other[1]});
        }
        fields = std::move(both);
      }

      // its closed parts, where lines divide it: each is made by itself
      std::vector<std::array<FlatPoint, 2>> parting = set.cell ? real : plate.there;
      parting.insert(parting.end(), fields.begin(), fields.end());
      std::vector<std::vector<FlatPoint>> parts = ClosedParts(f.outline, parting, fields.empty() ? reach : std::max(reach, grain));
      if (!fields.empty())
        for (std::vector<FlatPoint>& part : parts) part = Smoother(part, grain);
      if (parts.empty()) parts = {f.outline};
      // a cell's lines go to the other side only where the same cell, with the same ones inside it, is there too
      std::vector<std::vector<FlatPoint>> across;  // (the other side's, as if on this one)
      if (set.cell && alike) across = parts;
      else if (const int twin = set.cell && mirror ? TwinOf(*faces, which, extent) : -1; twin >= 0) {
        const Sheet there_(*surface, *faces, twin, scale);
        across = ClosedParts(there_.Face().outline, flatOn(there_, there), reach);
        if (across.empty()) across = {there_.Face().outline};
        for (std::vector<FlatPoint>& part : across) {
          for (FlatPoint& q : part) q = sheet.Flat(Over(there_.Face().Place(q)) * (1 / scale));
          std::reverse(part.begin(), part.end());
        }
      }
      if (alike)
        for (std::vector<FlatPoint>& part : across) part = over(part);
      auto acrossToo = [&](size_t k) {
        auto has = [&](const std::vector<FlatPoint>& part) { return std::any_of(across.begin(), across.end(), [&](const std::vector<FlatPoint>& o) { return same(part, o); }); };
        auto inside = [&](const std::vector<std::vector<FlatPoint>>& of) {
          return std::count_if(of.begin(), of.end(), [&](const std::vector<FlatPoint>& o) { return AreaOf(o) < AreaOf(parts[k]) * 0.999f && InOutline(parts[k], InnerPlace(o, reach * 0.05f)) && !same(o, parts[k]); });
        };
        if (!has(parts[k]) || inside(parts) != inside(across)) return false;
        for (const std::vector<FlatPoint>& o : parts)
          if (AreaOf(o) < AreaOf(parts[k]) && InOutline(parts[k], InnerPlace(o, reach * 0.05f)) && !has(o)) return false;
        return true;
      };
      struct Part {
        PlateToLine plate;
        bool mirror;
      };
      std::vector<Part> make;
      const float wide = f.area / std::max({f.wide, f.high, 1e-9f});
      auto add = [&](std::vector<FlatPoint> outline, size_t of) {
        Part m{plate, mirror};
        m.plate.outline = std::move(outline);
        float gone = 0;
        for (size_t k = 0; k < parts.size(); ++k)
          if (k != of && AreaOf(parts[k]) < AreaOf(parts[of]) && InOutline(parts[of], InnerPlace(parts[k], reach * 0.05f))) m.plate.holes.push_back(parts[k]), gone += AreaOf(parts[k]);
        if (gone > AreaOf(parts[of]) * 0.5f) return;  // (what is left round it is a rim)
        if (parts.size() > 1) {
          FlatPoint c{};
          for (const FlatPoint& q : m.plate.outline) c = {c[0] + q[0], c[1] + q[1]};
          const float n = static_cast<float>(m.plate.outline.size()) * extent / 300;
          m.plate.seed ^= static_cast<uint32_t>(std::lround(c[0] / n)) * 2971215073u ^ static_cast<uint32_t>(std::lround(c[1] / n)) * 433494437u;
          if (set.section.empty() && !set.cell && !plate.there.empty()) m.plate.whole = wide;  // (one by its colour alone is a plate like others)
        }
        make.push_back(std::move(m));
      };
      if (!set.section.empty()) {
        std::vector<FlatPoint> corners;
        bool left = false, right = false;
        for (const PaintPoint& q : set.section) corners.push_back(sheet.Flat(q.at)), (q.at.x < 0 ? left : right) = true;
        if (left && right) mirror = false;
        const std::vector<FlatPoint> hull = ConvexOf(corners);
        for (size_t k = 0; k < parts.size(); ++k) {
          std::vector<FlatPoint> cut = parts[k];
          for (size_t i = 0; i < hull.size() && cut.size() > 2; ++i) {
            const FlatPoint a = hull[i], b = hull[(i + 1) % hull.size()];
            cut = CutOff(cut, b[1] - a[1], a[0] - b[0], (b[1] - a[1]) * a[0] - (b[0] - a[0]) * a[1]);
          }
          if (cut.size() < 3) continue;
          if (parts.size() > 1 && AreaOf(cut) > AreaOf(parts[k]) * 0.6f) add(parts[k], k);  // (nearly all of a part: that one)
          else if (AreaOf(cut) > AreaOf(hull) * 0.3f) add(std::move(cut), k);
        }
      } else {
        std::vector<size_t> named_;
        if (set.cell)
          for (const PaintPoint& q : set.plates)
            if (PlateOf(*faces, *surface, q) == which)
              if (const int k = ClosedAt(parts, sheet.Flat(q.at)); k >= 0 && std::find(named_.begin(), named_.end(), static_cast<size_t>(k)) == named_.end()) named_.push_back(static_cast<size_t>(k));
        for (size_t k = 0; k < parts.size(); ++k) {
          if (set.cell && std::find(named_.begin(), named_.end(), k) == named_.end()) continue;
          if (set.cell && mirror && !acrossToo(k)) {
            const size_t before = make.size();
            add(parts[k], k);
            if (make.size() > before) make.back().mirror = false, make.back().plate.there = real;
            continue;
          }
          if (!alike) {
            add(parts[k], k);
            continue;
          }
          const std::vector<FlatPoint> other = over(parts[k]);
          const size_t before = make.size();
          if (same(parts[k], other)) {
            add(parts[k], k);
            if (make.size() > before) make.back().plate.halved = true;
            continue;
          }
          size_t twin = parts.size();
          for (size_t i = 0; i < parts.size(); ++i)
            if (i != k && same(parts[i], other)) twin = i;
          const FlatPoint m = InnerPlace(parts[k], reach * 0.05f);
          const bool left = m[0] * plate.middle[0] + m[1] * plate.middle[1] > plate.middle[2];
          if (twin < parts.size() && left && (!set.cell || std::find(named_.begin(), named_.end(), twin) != named_.end())) continue;  // (its twin's lines are for both)
          add(parts[k], k);
          if (make.size() > before && twin == parts.size()) make.back().mirror = false;
        }
      }
      std::vector<std::pair<MadeLine, bool>> out;
      for (const Part& part : make)
        for (MadeLine& line : MakeLines(part.plate, r)) out.emplace_back(std::move(line), part.mirror);
      return out;
    };
    Mirror glass;
    if (const int other = set.section.empty() && !set.cell && !fielded ? FacingOf(*faces, itself, extent, &glass) : -1; other >= 0) {  // (one's own lines, where there are any, the same on both)
      const Sheet first(*surface, *faces, other, scale);
      auto over = [&](FlatPoint p) { return sheet.Flat(glass.Place(first.Face().Place(p)) * (1 / scale)); };
      const std::vector<std::array<FlatPoint, 2>> here = flatOn(sheet, there), theirs = flatOn(first, there);
      const float off = std::max(reach * 1.5f, extent * 0.012f);
      auto near = [&](FlatPoint a, FlatPoint b) { return std::hypot(a[0] - b[0], a[1] - b[1]) < off; };
      const bool alike = here.size() == theirs.size() && std::all_of(theirs.begin(), theirs.end(), [&](const std::array<FlatPoint, 2>& t) {
        const FlatPoint a = over(t[0]), b = over(t[1]);
        return std::any_of(here.begin(), here.end(), [&](const std::array<FlatPoint, 2>& h) { return (near(a, h[0]) && near(b, h[1])) || (near(a, h[1]) && near(b, h[0])); });
      });
      if (alike) {
        made = madeOn(other, first);
        for (auto& [line, both] : made)
          for (FlatPoint& p : line.at) p = over(p);
      } else made = madeOn(itself, sheet);
    } else made = madeOn(itself, sheet);
    mine.bare = made.empty();
  });
  std::vector<int> order(on.size()), rank(faces->All().size(), -1);
  for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
  auto areaOf = [&](int i) { return faces->All()[static_cast<size_t>(on[static_cast<size_t>(i)])].area; };
  std::sort(order.begin(), order.end(), [&](int a, int b) { return areaOf(a) != areaOf(b) ? areaOf(a) > areaOf(b) : on[static_cast<size_t>(a)] < on[static_cast<size_t>(b)]; });
  for (size_t i = 0; i < order.size(); ++i) {
    const PlateMade& d = done[static_cast<size_t>(order[i])];
    const int which = on[static_cast<size_t>(order[i])];
    if (d.bare) continue;
    rank[static_cast<size_t>(which)] = static_cast<int>(i);
    if (std::any_of(d.made.begin(), d.made.end(), [](const auto& m) { return m.second; }))
      if (const int twin = TwinOf(*faces, which, extent); twin >= 0 && rank[static_cast<size_t>(twin)] < 0) rank[static_cast<size_t>(twin)] = static_cast<int>(i);
  }
  render::Jobs::Shared().Run(static_cast<int>(on.size()), [&](int number) {
    const int itself = on[static_cast<size_t>(number)];
    PlateMade& mine = done[static_cast<size_t>(number)];
    if (mine.bare) return;
    const Sheet sheet(*surface, *faces, itself, scale);
    const OtherLayouts others(*surface, *faces, itself, rank, scale, extent * 0.004f + r.gap, extent * 3e-4f);  // (PaintSheet::Slack, and a little)
    const int reachOfMark = lampsOnly ? std::clamp(static_cast<int>(std::ceil((r.gap * 0.5f + r.raise) / std::max(sheet.Texel(paint->w, paint->h), 1e-6f))), 1, 8) : sera ? 0 : paint->reach / 2;
    std::vector<std::vector<FlatPoint>> lit;  // (those on this plate)
    for (const std::array<Vec3, 3>& l : lamps) {
      const Vec3 n = Normalize(Cross(l[1] - l[0], l[2] - l[0])), m = (l[0] + l[1] + l[2]) * (1.0f / 3);
      float h = 0, z = 0;
      const FlatPoint at = sheet.Flat(m, &h);
      if (std::fabs(Dot(n, sheet.Face().normal)) > 0.85f && sheet.Lift(at, slack, nullptr, &z) && std::fabs(h - z) < extent * 0.004f + r.gap) lit.push_back({sheet.Flat(l[0]), sheet.Flat(l[1]), sheet.Flat(l[2])});
    }
    const float off = r.gap * 0.5f + r.raise;
    const float shortest = r.gap * 4;  // (a piece that is left of a line; beside a painted mark it is to be longer, or it looks like part of the mark)
    float aside = 0;  // (which side of the unit its lines are on: one that reaches over the middle, where its own mirrored ones lie, stops there)
    for (const auto& [line, both] : mine.made)
      for (size_t i = 1; both && i < line.at.size(); ++i)
        aside += (sheet.Face().Place(line.at[i]).x + sheet.Face().Place(line.at[i - 1]).x) * std::hypot(line.at[i][0] - line.at[i - 1][0], line.at[i][1] - line.at[i - 1][1]);
    const float step = std::max(extent * 0.006f, r.gap), least = std::max(r.gap * 0.05f, extent * 2e-4f) / scale;
    for (const auto& [line, both] : mine.made) {
      UnitStroke s = own;
      s.size = r.gap * line.wide, s.mirror = both;
      bool going = false;
      FlatPoint last{};
      bool lastUnder = false, cut = false, met = false;  // (met: a painted mark)
      int field = -1;  // (the painted field most of it lies in: in another it is not drawn)
      if (fielded) {
        std::array<float, 3> in{};
        for (size_t i = 0; i + 1 < line.at.size(); ++i) {
          const FlatPoint a = line.at[i], b = line.at[i + 1];
          const float l = std::hypot(b[0] - a[0], b[1] - a[1]);
          const int parts = std::clamp(static_cast<int>(l / step) + 1, 1, 400);
          for (int k = 0; k < parts; ++k) {
            const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(parts);
            FlatPoint worn;
            if (sheet.Lift({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t}, slack, nullptr, nullptr, &worn)) in[fieldAt(worn)] += l / static_cast<float>(parts);
          }
        }
        field = static_cast<int>(std::max_element(in.begin(), in.end()) - in.begin());
      }
      auto strange = [&](FlatPoint worn) {
        if (field < 0) return false;
        const auto [x, y] = pixelOf(worn);
        for (int b = std::max(y - 1, 0); b <= std::min(y + 1, paint->h - 1); ++b)
          for (int a = std::max(x - 1, 0); a <= std::min(x + 1, paint->w - 1); ++a)
            if (paint->field[static_cast<size_t>(b) * static_cast<size_t>(paint->w) + static_cast<size_t>(a)] == field) return false;
        return true;
      };
      auto under = [&](FlatPoint p) {
        float z = 0;
        FlatPoint worn{};
        const Vec3 at = sheet.Face().Place(p);
        const bool beyond = s.mirror && std::fabs(at.x) > r.gap * 0.5f && at.x * aside < 0;
        if ((others.None() && !beyond && paint->marks.empty()) || !sheet.Lift(p, slack, nullptr, &z, &worn)) return false;
        if (others.At(p, z) || strange(worn)) return true;
        if (marked(worn, reachOfMark) || std::any_of(lit.begin(), lit.end(), [&](const std::vector<FlatPoint>& l) { return InOutline(l, p) || ToOutline(l, p) < off; })) return met = true;
        float h = 0, w = 0;
        const FlatPoint o = beyond ? sheet.Flat(Over(at + sheet.Face().normal * z) * (1 / scale), &h) : p;
        return beyond && sheet.Lift(o, slack, nullptr, &w) && std::fabs(w - h) < tall;
      };
      auto put = [&](FlatPoint p) {
        PaintPoint q;
        if (!sheet.Lift(p, slack, &q)) return going = false, void();  // (a hole in the plate)
        q.starts = !going, going = true;
        s.points.push_back(q);
      };
      for (size_t i = 0; i + 1 < line.at.size(); ++i) {
        const FlatPoint a = line.at[i], b = line.at[i + 1];
        const int parts = std::clamp(static_cast<int>(std::hypot(b[0] - a[0], b[1] - a[1]) / step) + 1, 1, 400);
        for (int k = i ? 1 : 0; k <= parts; ++k) {
          const float t = static_cast<float>(k) / static_cast<float>(parts);
          const FlatPoint here = {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
          const bool hid = under(here);
          if (hid != lastUnder && (i || k)) {  // (the other plate's edge between the two)
            FlatPoint out = hid ? last : here, in = hid ? here : last;
            for (int n = 0; n < 12; ++n) {
              const FlatPoint m = {(out[0] + in[0]) * 0.5f, (out[1] + in[1]) * 0.5f};
              (under(m) ? in : out) = m;
            }
            put(out);
          }
          if (hid) going = false, cut = true;
          else put(here);
          last = here, lastUnder = hid;
        }
      }
      // (a place alone makes no line)
      std::vector<PaintPoint> whole;
      for (size_t i = 0; i < s.points.size(); ++i)
        if (!s.points[i].starts || (i + 1 < s.points.size() && !s.points[i + 1].starts)) whole.push_back(s.points[i]);
      if (cut)
        for (size_t i = 0; i < whole.size();) {
          size_t end = i + 1;
          float l = 0;
          for (; end < whole.size() && !whole[end].starts; ++end) l += Length(whole[end].at - whole[end - 1].at) * scale;
          if (l < shortest * (met && !sera ? 4.0f : 1.0f)) whole.erase(whole.begin() + static_cast<std::ptrdiff_t>(i), whole.begin() + static_cast<std::ptrdiff_t>(end));
          else i = end;
        }
      s.points = Simpler(whole, least);
      if (s.points.size() >= 2) mine.strokes.push_back(std::move(s));
    }
  });
  for (PlateMade& d : done) {
    ++(d.bare ? bare : plates);
    for (UnitStroke& s : d.strokes) {
      for (size_t i = 1; i < s.points.size(); ++i)
        if (!s.points[i].starts) length += Length(s.points[i].at - s.points[i - 1].at) * scale;
      if (p.strokes.size() >= 5000) return Failed("a unit has 5000 strokes at most: fewer plates (least), or less density"), true;
      s.id = p.next++;
      p.strokes.push_back(std::move(s));
      ++lines;
    }
  }
  if (!lines && !id) return Failed("that plate is too small or too narrow for lines of this gap and inset"), true;
  emptied(set.id);
  at = std::find_if(p.sets.begin(), p.sets.end(), [&](const LineSet& s) { return s.id == set.id; });
  if (at == p.sets.end()) p.sets.push_back(set);
  else *at = set;
  ChangePaint(unit, std::move(p), again);
  return Done("{\"set\":" + std::to_string(set.id) + ",\"layer\":" + std::to_string(set.layer) + ",\"lines\":" + std::to_string(lines) + ",\"plates\":" + std::to_string(plates) + (coarse ? ",\"coarse\":" + std::to_string(coarse) : "") + (bare ? ",\"too_small\":" + std::to_string(bare) : "") + (shared ? ",\"shared\":" + std::to_string(shared) : "") + ",\"length\":" + Num(length) +
              ",\"density\":" + Num(r.density) + ",\"gap\":" + Num(r.gap) + ",\"raise\":" + Num(r.raise) + ",\"seed\":" + std::to_string(r.seed) + "}"),
         true;
}

}  // namespace maptool
