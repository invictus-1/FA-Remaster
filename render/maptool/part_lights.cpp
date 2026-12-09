// (part_lights.h)
#include "part_lights.h"

#include <algorithm>
#include <cmath>

#include "../json.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

namespace {

using Flat = std::array<float, 2>;
constexpr float kPi = 3.14159265f;

const std::vector<ShapeWord<LightShape>> kWords = {{"pane", &LightShape::pane}, {"frame", &LightShape::frame}, {"play", &LightShape::play}, {"runs", &LightShape::runs}, {"inside", &LightShape::inside}};
const std::vector<ShapeValue<LightShape>> kValues = {
    {"height", &LightShape::height, 0, 20}, {"scale", &LightShape::scale, 0.1f, 20}, {"width", &LightShape::width, 0.2f, 60}, {"columns", &LightShape::columns, 0, 200}, {"alone", &LightShape::alone, 1, 60},
    {"rows", &LightShape::rows, 1, 30}, {"gap", &LightShape::gap, 0.05f, 40}, {"row_gap", &LightShape::rowGap, 0.05f, 20}, {"rim", &LightShape::rim, 0.05f, 3}, {"raise", &LightShape::raise, 0.02f, 4},
    {"depth", &LightShape::depth, 0, 3}, {"corner", &LightShape::corner, 0, 1}, {"corner_sides", &LightShape::cornerSides, 1, 6}, {"hood", &LightShape::hood, 0, 2}, {"bulge", &LightShape::bulge, 0, 1},
    {"slant", &LightShape::slant, -1.5f, 1.5f}, {"lit", &LightShape::lit, 0, 1}, {"vary", &LightShape::vary, 0, 1}, {"seed", &LightShape::seed, 1, 1000}, {"period", &LightShape::period, 0.1f, 60},
    {"low", &LightShape::low, 0, 1}, {"steps", &LightShape::steps, 2, 12}};

bool OneOf(const std::string& what, std::initializer_list<const char*> all) {
  return std::any_of(all.begin(), all.end(), [&](const char* a) { return what == a; });
}

float Chance(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = c * 83492791u;
  for (uint32_t k : {a, b, c}) h = (h ^ k) * 2654435769u, h = (h ^ (h >> 15)) * 2246822519u, h = (h ^ (h >> 13)) * 3266489917u, h ^= h >> 16;
  return static_cast<float>(h & 0xffffff) / 16777216.0f;
}

// A box with its corners cut (sides 1) or round, anticlockwise from its lower left; `more`: places along its length that have a point too.
std::vector<Flat> Box(float x, float y, float wide, float high, float corner, int sides, const std::vector<float>& more) {
  const float hx = wide * 0.5f, hy = high * 0.5f, c = std::min({corner, hx, hy});
  std::vector<Flat> out;
  auto put = [&](Flat p) {
    if (out.empty() || std::hypot(out.back()[0] - p[0], out.back()[1] - p[1]) > high * 1e-3f) out.push_back(p);
  };
  for (int k = 0; k < 4; ++k) {
    const float sx = k == 1 || k == 2 ? 1.0f : -1.0f, sy = k < 2 ? -1.0f : 1.0f, from = (static_cast<float>(k) - 2) * kPi * 0.5f;
    for (int i = 0; i <= (c > high * 1e-3f ? sides : 0); ++i) {
      const float a = from + kPi * 0.5f * (c > high * 1e-3f ? static_cast<float>(i) / static_cast<float>(sides) : 0);
      put(c > high * 1e-3f ? Flat{x + sx * (hx - c) + c * std::cos(a), y + sy * (hy - c) + c * std::sin(a)} : Flat{x + sx * hx, y + sy * hy});
    }
    for (size_t i = 0; i < more.size() && k % 2 == 0; ++i)
      if (const float at = more[k ? more.size() - 1 - i : i]; std::fabs(at - x) < hx - c - high * 0.02f) put({at, y + sy * hy});
  }
  while (out.size() > 3 && std::hypot(out.back()[0] - out[0][0], out.back()[1] - out[0][1]) <= high * 1e-3f) out.pop_back();
  return out;
}

struct Loop {
  std::vector<uint32_t> at;
  std::vector<Flat> flat;
};

}  // namespace

bool ReadLight(const JsonValue& v, LightShape* shape, std::string* why) {
  LightShape s = *shape;
  ReadShape(v, kValues, kWords, &s);
  if (!OneOf(s.pane, {"square", "cut", "round", "strip"})) return *why = "pane is square, cut, round or strip", false;
  if (!OneOf(s.frame, {"shared", "each", "none"})) return *why = "frame is shared, each or none", false;
  if (!OneOf(s.play, {"steady", "pulse", "blink", "run", "alternate"})) return *why = "play is steady, pulse, blink, run or alternate", false;
  if (!OneOf(s.runs, {"forward", "reverse"})) return *why = "runs is forward or reverse", false;
  for (float LightShape::*k : {&LightShape::columns, &LightShape::alone, &LightShape::rows, &LightShape::cornerSides, &LightShape::seed, &LightShape::steps}) s.*k = std::round(s.*k);
  return *shape = s, true;
}
std::string LightJson(const LightShape& s) { return ShapeJson(s, kValues, kWords); }
int LightGroups(const LightShape& s) { return s.play == "run" ? static_cast<int>(s.steps) : s.play == "alternate" ? 2 : 1; }

float FrameHeight(const LightShape& s, float height, int rows) {
  return height * (static_cast<float>(rows) + s.rowGap * static_cast<float>(rows - 1) + 2 * (s.frame == "none" ? 0.1f : s.rim));
}
float FrameEnd(const LightShape& s, float height, int rows) {
  // (so far in that the first pane's corner lies inside the frame's)
  const float rim = height * (s.frame == "none" ? 0.1f : s.rim), c = s.corner * FrameHeight(s, height, rows) * 0.5f, down = c - rim * 0.7f;
  if (s.frame != "shared" || down <= 0) return rim;
  return std::max(rim, (s.cornerSides < 1.5f ? down : c - std::sqrt(c * c - down * down)) + rim * 0.5f);
}

void AddLights(const LightShape& s, const LightTones& tones, const LightField& f, int level, RawPart* raw, std::vector<Flat>* outline) {
  const float h = f.height, wide = f.length, high = FrameHeight(s, h, f.rows), end = FrameEnd(s, h, f.rows), rim = h * (s.frame == "none" ? 0.1f : s.rim), top = h * s.raise;
  const bool far = level >= 2, strip = s.pane == "strip", split = f.groups.size() > 1;
  int columns = std::max(f.columns, 1), rows = f.rows;
  float paneHigh = h, deep = far || s.frame == "none" ? 0 : std::min(h * s.depth, top * 0.8f), inner = wide - 2 * end;
  float pitch = strip ? inner / static_cast<float>(columns) : columns > 1 ? (inner - h * s.width) / static_cast<float>(columns - 1) : inner;
  float paneWide = strip ? pitch - (columns > 1 ? h * 0.1f : 0) : std::min(h * s.width, pitch);
  if (far) {  // (as much light on one line)
    const float shape = s.pane == "round" ? 0.8f : s.pane == "cut" ? 0.9f : 1, area = paneWide * h * shape * static_cast<float>(columns * rows) * s.lit;
    columns = split ? std::min(static_cast<int>(f.groups.size()), columns) : 1, rows = 1;
    pitch = paneWide = inner / static_cast<float>(columns), paneHigh = std::clamp(area / std::max(inner, 1e-6f), h * 0.08f, high * 0.85f);
  }
  const int round = level ? 2 : 4, cornerSides = far ? 1 : static_cast<int>(level ? std::min(s.cornerSides, 2.0f) : s.cornerSides);
  const float first = strip || far ? -inner * 0.5f + pitch * 0.5f : -static_cast<float>(columns - 1) * pitch * 0.5f, rowStep = h * (1 + s.rowGap), low = -static_cast<float>(rows - 1) * rowStep * 0.5f;
  auto lean = [&](Flat p) { return Flat{p[0] + p[1] * s.slant, p[1]}; };
  // where it needs points along it: between its panes, and more where the hull is round
  std::vector<float> cuts;
  auto halve = [&](auto&& self, float a, float b, int left) -> void {
    if (!left || !f.bent || !f.bent(a, b)) return;
    const float m = (a + b) * 0.5f;
    self(self, a, m, left - 1), cuts.push_back(m), self(self, m, b, left - 1);
  };
  for (int i = 0; i < columns; ++i) {
    const float a = first + (static_cast<float>(i) - 0.5f) * pitch;
    if (i) cuts.push_back(a);
    halve(halve, a, a + pitch, far ? 2 : 4);
  }
  auto ring = [&](const std::vector<Flat>& flat, float z, int bone) {
    Loop l;
    for (Flat p : flat) l.flat.push_back(lean(p)), l.at.push_back(raw->Add(f.place(l.flat.back()[0], l.flat.back()[1], z), bone));
    return l;
  };
  auto wall = [&](const Loop& a, const Loop& b, int role) {  // (as many points on both)
    for (size_t i = 0, n = a.at.size(); i < n; ++i) {
      const size_t j = (i + 1) % n;
      raw->Face(a.at[i], a.at[j], b.at[j], role, f.flip), raw->Face(a.at[i], b.at[j], b.at[i], role, f.flip);
    }
  };
  auto between = [&](const Loop& out, const Loop& in, int role) {  // the flat ring from one loop in to another
    const size_t n = out.at.size(), m = in.at.size();
    auto away = [&](size_t a, size_t b) { return std::hypot(out.flat[a % n][0] - in.flat[b % m][0], out.flat[a % n][1] - in.flat[b % m][1]); };
    size_t a = 0, b = 0;
    for (size_t i = 0; i < n * m; ++i)
      if (away(i / m, i % m) < away(a, b)) a = i / m, b = i % m;
    for (size_t i = 0, j = 0; i < n || j < m;) {
      if (j >= m || (i < n && away(a + i + 1, b + j) <= away(a + i, b + j + 1))) raw->Face(out.at[(a + i) % n], out.at[(a + i + 1) % n], in.at[(b + j) % m], role, f.flip), ++i;
      else raw->Face(out.at[(a + i) % n], in.at[(b + j + 1) % m], in.at[(b + j) % m], role, f.flip), ++j;
    }
  };
  auto filled = [&](const Loop& l, int role) {  // from its left end to its right
    const size_t n = l.at.size();
    size_t left = 0;
    for (size_t i = 1; i < n; ++i)
      if (l.flat[i][0] < l.flat[left][0] - h * 1e-4f || (l.flat[i][0] < l.flat[left][0] + h * 1e-4f && l.flat[i][1] > l.flat[left][1])) left = i;
    size_t a = 1, b = n - 1;  // below, above
    while (a < b) {
      const size_t lower = (left + a) % n, upper = (left + b) % n;
      const uint32_t p = l.at[(left + a - 1) % n], q = l.at[(left + b + 1) % n];
      const bool under = l.flat[lower][0] <= l.flat[upper][0];
      if (p != q) raw->Face(q, p, l.at[under ? lower : upper], role, f.flip);
      under ? ++a : --b;
    }
    raw->Face(l.at[(left + b + 1) % n], l.at[(left + a - 1) % n], l.at[(left + a) % n], role, f.flip);
  };
  auto pane = [&](float x, float y) {
    const float corner = far || strip || s.pane == "square" ? (s.pane == "strip" && s.cornerSides > 1.5f && !far ? paneHigh * 0.5f : 0) : s.pane == "round" ? paneHigh * 0.5f : paneHigh * 0.28f;
    return Box(x, y, paneWide, paneHigh, corner, s.pane == "cut" ? 1 : round, cuts);
  };

  if (level >= 3) {  // its light alone
    const int groups = static_cast<int>(std::max(f.groups.size(), size_t{1}));
    for (int i = 0; i < columns; ++i) {
      const int group = std::min(f.backward ? columns - 1 - i : i, groups - 1);
      filled(ring(Box(first + static_cast<float>(i) * pitch, 0, paneWide, paneHigh, 0, 1, cuts), top, f.groups.empty() ? f.bone : f.groups[static_cast<size_t>(group)]), tones.lit[s.vary > 0]);
    }
    if (outline) *outline = {{-wide * 0.5f, 0}, {wide * 0.5f, 0}};
    return;
  }
  // the frame: out of the hull, a cut edge, its face
  const std::vector<Flat> rimLoop = Box(0, 0, wide, far ? std::min(paneHigh + rim, high) : high, s.corner * high * 0.5f, cornerSides, cuts);
  Loop foot;
  for (Flat p : rimLoop) {
    const Flat q = lean(p);
    foot.flat.push_back(q), foot.at.push_back(raw->Add(f.place(q[0], q[1], f.foot(q[0], q[1])), f.bone));
    if (outline) outline->push_back(q);
  }
  const float cut = level ? 0 : std::min(rim * 0.35f, top * 0.5f);
  Loop face = ring(rimLoop, top - cut, f.bone);
  wall(foot, face, tones.own);
  if (cut > 0) {
    const std::vector<Flat> in = Box(0, 0, wide - 2 * cut, high - 2 * cut, std::max(s.corner * high * 0.5f - cut * 0.6f, 0.0f), cornerSides, cuts);
    const Loop next = ring(in, top, f.bone);
    if (next.at.size() == face.at.size()) wall(face, next, tones.own);
    else between(face, next, tones.own);
    face = next;
  }
  const bool alone = columns * rows == 1;
  std::vector<Loop> cells;
  if (!alone) {  // each pane in a cell of the face
    const float side = std::min(rim * 0.3f, h * 0.2f), x0 = first - paneWide * 0.5f - side, x1 = first + static_cast<float>(columns - 1) * pitch + paneWide * 0.5f + side;
    const float y0 = low - paneHigh * 0.5f - side, y1 = -y0;
    std::vector<float> xs = {x0}, ys = {y0};
    std::vector<size_t> begins = {0};
    for (int i = 0; i < columns; ++i) {
      const float a = i ? first + (static_cast<float>(i) - 0.5f) * pitch : x0, b = i + 1 < columns ? first + (static_cast<float>(i) + 0.5f) * pitch : x1;
      for (float c : cuts)
        if (c > a + h * 0.02f && c < b - h * 0.02f) xs.push_back(c);
      xs.push_back(b), begins.push_back(xs.size() - 1);
    }
    for (int j = 0; j < rows; ++j) ys.push_back(j + 1 < rows ? low + (static_cast<float>(j) + 0.5f) * rowStep : y1);
    std::vector<std::vector<uint32_t>> grid;
    for (float y : ys) {
      grid.emplace_back();
      for (float x : xs) {
        const Flat q = lean({x, y});
        grid.back().push_back(raw->Add(f.place(q[0], q[1], top), f.bone));
      }
    }
    auto go = [&](size_t i0, size_t i1, size_t j0, size_t j1, bool every) {
      Loop l;
      auto put = [&](size_t i, size_t j) { l.at.push_back(grid[j][i]), l.flat.push_back(lean({xs[i], ys[j]})); };
      for (size_t i = i0; i < i1; ++i) put(i, j0);
      for (size_t j = j0; j < j1; j += every ? 1 : j1 - j0) put(i1, j);
      for (size_t i = i1; i > i0; --i) put(i, j1);
      for (size_t j = j1; j > j0; j -= every ? 1 : j1 - j0) put(i0, j);
      return l;
    };
    between(face, go(0, xs.size() - 1, 0, ys.size() - 1, true), tones.own);
    for (size_t j = 0; j + 1 < ys.size(); ++j)
      for (size_t i = 0; i + 1 < begins.size(); ++i) cells.push_back(go(begins[i], begins[i + 1], j, j + 1, false));
  }
  const int groups = static_cast<int>(std::max(f.groups.size(), size_t{1}));
  for (int j = 0; j < rows; ++j)
    for (int i = 0; i < columns; ++i) {
      const float x = first + static_cast<float>(i) * pitch, y = low + static_cast<float>(j) * rowStep;
      const std::vector<Flat> flat = pane(x, y);
      Loop mouth;
      for (Flat p : flat) {
        const Flat q = lean(p);
        const float lip = far ? 0 : h * s.hood * std::clamp((p[1] - y) / paneHigh * 4, 0.0f, 1.0f);
        mouth.flat.push_back(q), mouth.at.push_back(raw->Add(f.place(q[0], q[1], top + lip), f.bone));
      }
      between(alone ? face : cells[static_cast<size_t>(j * columns + i)], mouth, tones.own);
      const int from = f.backward ? columns - 1 - i : i, number = f.first + from, group = s.play == "alternate" ? (number + j + f.row) % 2 : std::min(far ? from : number * groups / std::max(std::max(f.all, columns), 1), groups - 1);
      const int bone = f.groups.empty() ? f.bone : f.groups[static_cast<size_t>(group)];
      const uint32_t seed = static_cast<uint32_t>(s.seed), n = static_cast<uint32_t>(number), m = static_cast<uint32_t>(j + f.row);
      const bool on = far || Chance(n + 1, m + 1, seed) < s.lit;
      const int role = on ? tones.lit[far ? static_cast<size_t>(s.vary > 0) : s.vary > 0 ? static_cast<size_t>(Chance(m + 7, n + 3, seed + 11) * 3.999f) : 0] : tones.glass;
      const Loop glass = ring(flat, top - deep, bone);
      if (deep > 0 || s.hood > 0) wall(mouth, ring(flat, top - deep, f.bone), tones.inside);
      if (s.bulge <= 0 || level) {
        filled(glass, role);
        continue;
      }
      std::vector<Flat> half;
      for (Flat p : flat) half.push_back({x + (p[0] - x) * 0.6f, y + (p[1] - y) * 0.6f});
      const Loop rise = ring(half, top - deep + h * s.bulge * 0.7f, bone);
      wall(glass, rise, role);
      const Flat q = lean({x, y});
      const uint32_t middle = raw->Add(f.place(q[0], q[1], top - deep + h * s.bulge), bone);
      for (size_t k = 0; k < half.size(); ++k) raw->Face(rise.at[k], rise.at[(k + 1) % half.size()], middle, role, f.flip);
    }
}

}  // namespace maptool
