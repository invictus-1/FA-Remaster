// (unit_seams.h; the measures are from visuals' trial on the Fatboy)
#include "unit_seams.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "shape_values.h"

namespace maptool {

using render::Vec3;

namespace {

const std::vector<ShapeWord<PanelSeams>> kWords = {{"pattern", &PanelSeams::pattern}, {"rivets", &PanelSeams::rivets}};
const std::vector<ShapeValue<PanelSeams>> kValues = {{"row", &PanelSeams::row, 0.2f, 10},    {"length", &PanelSeams::length, 0.2f, 10}, {"vary", &PanelSeams::vary, 0, 1},      {"skip", &PanelSeams::skip, 0, 1},
                                                     {"slant", &PanelSeams::slant, -60, 60}, {"turn", &PanelSeams::turn, -180, 180},    {"width", &PanelSeams::width, 0.2f, 10}, {"dark", &PanelSeams::dark, 0, 1.8f},
                                                     {"relief", &PanelSeams::relief, 0, 3},  {"rivet", &PanelSeams::rivet, 0.2f, 10},   {"pitch", &PanelSeams::pitch, 0.3f, 10}, {"inset", &PanelSeams::inset, 0.2f, 10},
                                                     {"least", &PanelSeams::least, 0.1f, 20}, {"scale", &PanelSeams::scale, 0.1f, 10},  {"seed", &PanelSeams::seed, 1, 9999}};

float Chance(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 1) * 0x85EBCA77u ^ (c + 7) * 0xC2B2AE3Du;
  h = (h ^ h >> 15) * 0x2C1B3C6Du, h = (h ^ h >> 12) * 0x297A2D39u, h ^= h >> 15;
  return static_cast<float>(h & 0xFFFF) / 65536;
}

float Away(FlatPoint a, FlatPoint b, float x, float y) {
  const float ex = b[0] - a[0], ey = b[1] - a[1], wx = x - a[0], wy = y - a[1], t = std::clamp((wx * ex + wy * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f);
  return std::hypot(wx - ex * t, wy - ey * t);
}

}  // namespace

bool SeamsPreset(const std::string& name, PanelSeams* s) {
  const int on = s->on;
  const float seed = s->seed;
  *s = {};
  s->on = on, s->seed = seed;
  if (name == "uef") return true;  // plates laid like bricks, riveted along their edges
  if (name == "cybran") return s->vary = 0.7f, s->skip = 0.3f, s->slant = 35, s->rivets = "none", s->dark = 1.2f, true;
  if (name == "aeon") return s->pattern = "rows", s->row = 1.6f, s->vary = 0, s->rivets = "none", s->dark = 0.7f, true;
  if (name == "seraphim") return s->pattern = "edge", s->rivets = "none", s->dark = 0.8f, true;
  return false;
}

bool ReadSeams(const render::JsonValue& v, PanelSeams* seams, std::string* why) {
  PanelSeams s = *seams;
  const std::string preset = v["preset"].StringOr(""), on = v["on"].StringOr("");
  if (!preset.empty() && !SeamsPreset(preset, &s)) return *why = "preset is uef, cybran, aeon or seraphim", false;
  if (!on.empty() && on != "unit" && on != "part" && on != "face") return *why = "on is unit, part or face", false;
  if (!on.empty()) s.on = on == "unit" ? 0 : on == "part" ? 1 : 2;
  ReadShape(v, kValues, kWords, &s);
  s.seed = std::round(s.seed);
  if (s.pattern != "bricks" && s.pattern != "grid" && s.pattern != "rows" && s.pattern != "edge" && s.pattern != "none") return *why = "pattern is bricks, grid, rows, edge or none", false;
  if (s.rivets != "edge" && s.rivets != "seams" && s.rivets != "both" && s.rivets != "none") return *why = "rivets is edge, seams, both or none", false;
  return *seams = s, true;
}
std::string SeamsJson(const PanelSeams& s) { return ShapeJson(s, kValues, kWords); }

FaceSeams SeamsOn(const PanelSeams& s, const UnitFace& face, float unit, SeamMarks marks) {
  FaceSeams out;
  out.marks = std::move(marks);
  const float one = unit * s.scale, small = std::min(face.wide, face.high);
  if (small < 0.5f * one * s.least || face.outline.size() < 3) return out;
  // a plate ends where its rim is; a facet of something round goes on into the next one
  float ends = 0, round = 0;
  for (const FaceEdge& k : face.edges) ends += std::hypot(k.b[0] - k.a[0], k.b[1] - k.a[1]);
  for (const auto& [a, b] : face.rims) round += std::hypot(b[0] - a[0], b[1] - a[1]);
  if (ends < round * 0.6f) return out;
  const bool left = face.middle.x < -one * 0.02f, middle = std::fabs(face.middle.x) <= one * 0.02f && std::fabs(face.normal.x) < 0.02f;
  // the rows run along the longest edge; the same way on both sides of the unit
  float longest = 0;
  FlatPoint e = {1, 0};
  for (size_t i = 0; i < face.outline.size(); ++i) {
    const FlatPoint a = face.outline[i], b = face.outline[(i + 1) % face.outline.size()];
    if (const float l = std::hypot(b[0] - a[0], b[1] - a[1]); l > longest * 1.02f) longest = l, e = {(b[0] - a[0]) / l, (b[1] - a[1]) / l};
  }
  Vec3 along = face.across * e[0] + face.up * e[1];
  if (Dot(along, Vec3{left ? -0.17f : 0.17f, 0.41f, 1}) < 0) along = along * -1.0f;
  Vec3 over = Cross(face.normal, along) * (left ? -1.0f : 1.0f);
  if (s.turn != 0) {
    const float c = std::cos(s.turn * 0.017453293f), n = std::sin(s.turn * 0.017453293f);
    const Vec3 was = along;
    along = was * c + over * n, over = over * c - was * n;
  }
  const FlatPoint ax = {Dot(along, face.across), Dot(along, face.up)}, ay = {Dot(over, face.across), Dot(over, face.up)};
  auto in = [&](FlatPoint p) { return FlatPoint{p[0] * ax[0] + p[1] * ax[1], p[0] * ay[0] + p[1] * ay[1]}; };
  auto back = [&](float u, float v) { return FlatPoint{ax[0] * u + ay[0] * v, ax[1] * u + ay[1] * v}; };
  std::vector<std::pair<FlatPoint, FlatPoint>> rims;
  for (const auto& [a, b] : face.rims) rims.emplace_back(in(a), in(b));
  std::vector<SeamMark> bars;
  for (const SeamMark& b : out.marks.bars) bars.push_back({in(b.a), in(b.b), b.r});
  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const FlatPoint& q : face.outline) {
    const FlatPoint p = in(q);
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
  }
  // the face in small cells: what is neither off it nor on something drawn, and which of those hang together
  const float row = std::max(0.42f * one, std::min(small * 0.25f, 1.2f * one)) * s.row, cell = std::max({row / 10, (high[0] - low[0]) / 400, (high[1] - low[1]) / 400});
  const int wide = static_cast<int>((high[0] - low[0]) / cell) + 1, tall = static_cast<int>((high[1] - low[1]) / cell) + 1;
  std::vector<int> panel(static_cast<size_t>(wide) * static_cast<size_t>(tall), -1);  // -1: none
  auto fill = [&](const std::vector<std::pair<FlatPoint, FlatPoint>>& edges, int value) {  // (even and odd)
    std::vector<float> cuts;
    for (int y = 0; y < tall; ++y) {
      const float v = low[1] + (static_cast<float>(y) + 0.5f) * cell;
      cuts.clear();
      for (const auto& [a, b] : edges)
        if ((a[1] > v) != (b[1] > v)) cuts.push_back(a[0] + (b[0] - a[0]) * (v - a[1]) / (b[1] - a[1]));
      std::sort(cuts.begin(), cuts.end());
      for (size_t k = 0; k + 1 < cuts.size(); k += 2)
        for (int x = std::max(static_cast<int>(std::ceil((cuts[k] - low[0]) / cell - 0.5f)), 0); x < wide && low[0] + (static_cast<float>(x) + 0.5f) * cell < cuts[k + 1]; ++x) panel[static_cast<size_t>(y * wide + x)] = value;
    }
  };
  fill(rims, 0);
  for (const auto& f : out.marks.fields) {
    std::vector<std::pair<FlatPoint, FlatPoint>> edges;
    for (size_t i = 0; i < f.size(); ++i) edges.emplace_back(in(f[i]), in(f[(i + 1) % f.size()]));
    fill(edges, -1);
  }
  for (const SeamMark& b : bars) {
    const float r = std::max(b.r, cell * 0.75f);
    for (int y = std::max(static_cast<int>((std::min(b.a[1], b.b[1]) - r - low[1]) / cell), 0); y < tall && low[1] + static_cast<float>(y) * cell < std::max(b.a[1], b.b[1]) + r; ++y)
      for (int x = std::max(static_cast<int>((std::min(b.a[0], b.b[0]) - r - low[0]) / cell), 0); x < wide && low[0] + static_cast<float>(x) * cell < std::max(b.a[0], b.b[0]) + r; ++x)
        if (Away(b.a, b.b, low[0] + (static_cast<float>(x) + 0.5f) * cell, low[1] + (static_cast<float>(y) + 0.5f) * cell) < r) panel[static_cast<size_t>(y * wide + x)] = -1;
  }
  auto of = [&](float u, float v) {
    const int x = static_cast<int>(std::floor((u - low[0]) / cell)), y = static_cast<int>(std::floor((v - low[1]) / cell));
    return x < 0 || y < 0 || x >= wide || y >= tall ? -1 : panel[static_cast<size_t>(y * wide + x)];
  };
  // from a place inside a panel on to the next thing drawn, no farther than `most`
  auto reach = [&](float u, float v, float du, float dv, float most) {
    const float step = cell * 0.125f;
    float far_ = 0;
    while (far_ < most) {
      const float x = u + du * (far_ + step), y = v + dv * (far_ + step);
      if (std::any_of(bars.begin(), bars.end(), [&](const SeamMark& b) { return Away(b.a, b.b, x, y) < b.r; })) break;
      far_ += step;
    }
    return std::min(far_, most);
  };
  auto add = [&](float u0, float v0, float u1, float v1) { out.pieces.push_back({back(u0, v0), back(u1, v1), false}); };
  const uint32_t key = static_cast<uint32_t>(s.seed) * 7919u + static_cast<uint32_t>(std::lround(std::fabs(face.middle.x) / one * 2) * 31 + std::lround(face.middle.y / one * 2) * 1013 + std::lround(face.middle.z / one * 2) * 9973);
  const bool lines = s.pattern == "bricks" || s.pattern == "grid" || s.pattern == "rows";
  int panels = 0;
  for (size_t first = 0; first < panel.size() && lines && small >= 0.8f * one * s.least; ++first) {
    if (panel[first]) continue;
    const int number = ++panels;
    std::vector<size_t> open = {first};
    panel[first] = number;
    int x0 = wide, x1 = 0, y0 = tall, y1 = 0;
    for (size_t k = 0; k < open.size(); ++k) {
      const int x = static_cast<int>(open[k]) % wide, y = static_cast<int>(open[k]) / wide;
      x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
        if (x + dx >= 0 && x + dx < wide && y + dy >= 0 && y + dy < tall)
          if (const size_t to = static_cast<size_t>((y + dy) * wide + x + dx); !panel[to]) panel[to] = number, open.push_back(to);
    }
    const float u0 = low[0] + static_cast<float>(x0) * cell, u1 = low[0] + static_cast<float>(x1 + 1) * cell, v0 = low[1] + static_cast<float>(y0) * cell, v1 = low[1] + static_cast<float>(y1 + 1) * cell;
    if (static_cast<float>(open.size()) * cell * cell < row * row * 0.8f) continue;
    const int rows = std::clamp(static_cast<int>(std::lround((v1 - v0) / row)), 1, 400);
    // on a face in the unit's middle the pattern is the same to both sides
    const float x = face.Place(back((u0 + u1) * 0.5f, (v0 + v1) * 0.5f)).x;
    const bool by = middle && std::fabs(along.x) > 0.9f, cross = middle && std::fabs(over.x) > 0.9f, centre = std::fabs(x) < cell * 1.5f, other = (over.x < 0) != (x < 0);
    auto index = [&](int k, int all) { return !cross ? k : centre ? std::min(k, all - k) : other ? all - k : k; };
    std::vector<float> at(static_cast<size_t>(rows) + 1);
    for (int k = 0; k <= rows; ++k) {
      const int twin = index(k, rows);
      float play = k && k < rows && !(cross && centre && k * 2 == rows) ? (Chance(key, static_cast<uint32_t>(twin), 901) - 0.5f) * s.vary * 0.6f : 0;
      if (twin != k) play = -play;
      at[static_cast<size_t>(k)] = v0 + (static_cast<float>(k) + play) * (v1 - v0) / static_cast<float>(rows);
    }
    std::vector<std::vector<std::pair<float, float>>> laid(at.size());
    for (size_t k = 1; k + 1 < at.size(); ++k) {
      std::vector<std::pair<float, float>> runs;
      for (int i = x0; i <= x1; ++i) {
        const float u = low[0] + (static_cast<float>(i) + 0.5f) * cell;
        if (of(u, at[k]) != number) continue;
        if (i == x0 || of(u - cell, at[k]) != number) runs.emplace_back(u, u);
        runs.back().second = u;
      }
      // (a groove that ends on the plate: the seam stays on one side of it)
      if (!bars.empty() && runs.size() > 1) runs = {*std::max_element(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.second - a.first < b.second - b.first; })};
      for (auto& [a, b] : runs) {
        if (b - a < row * 0.5f) continue;
        a -= reach(a, at[k], -1, 0, cell * 1.5f), b += reach(b, at[k], 1, 0, cell * 1.5f);
        add(a, at[k], b, at[k]), laid[k].emplace_back(a, b);
      }
    }
    if (s.pattern == "rows") continue;
    const float lean = std::tan(s.slant * 0.017453293f);
    auto joint = [&](float u, int k, float way) {
      const float a = at[static_cast<size_t>(k)], b = at[static_cast<size_t>(k) + 1], v = (a + b) * 0.5f, slope = lean * way, norm = std::sqrt(1 + slope * slope);
      if (of(u, v) != number || of(u - row * 0.3f, v) != number || of(u + row * 0.3f, v) != number) return;
      float ends[2];
      for (size_t i = 0; i < 2; ++i) {  // to the row's line where there is one, else as far as the panel goes
        const float to = i ? b - v : v - a, sign = i ? 1.0f : -1.0f, meet = u + slope * to * sign;
        const auto& runs = laid[static_cast<size_t>(k) + i];
        const bool meets = std::any_of(runs.begin(), runs.end(), [&](const auto& r) { return meet >= r.first && meet <= r.second; });
        const float most = meets ? to : to * 1.7f;
        float far_ = 0;
        while (far_ < most && of(u + slope * far_ * sign, v + far_ * sign) == number) far_ += cell * 0.5f;
        if (far_ < most) {
          far_ = std::max(far_ - cell, 0.0f);
          far_ += reach(u + slope * far_ * sign, v + far_ * sign, slope * sign / norm, sign / norm, cell * 2.5f * norm) / norm;
        } else if (!meets) return;  // (it would end in the open)
        ends[i] = std::min(far_, most) * sign;
      }
      if (ends[1] - ends[0] > (b - a) * 0.4f) add(u + slope * ends[0], v + ends[0], u + slope * ends[1], v + ends[1]);
    };
    for (int k = 0; k < rows; ++k) {
      const int twin = index(k, rows - 1);
      const uint32_t i = static_cast<uint32_t>(s.pattern == "grid" ? 0 : twin);
      const float begin = row * (0.9f + 0.8f * static_cast<float>(i % 2)) * s.length, step = row * (i % 3 ? 2.1f : 1.6f) * s.length, length = u1 - u0;
      const bool both = by && centre, end = by && !centre && (along.x < 0) != (x < 0);
      for (int j = 0; j < 400; ++j) {
        const bool heart = both && !j && i % 2;  // (one right in the middle)
        const float play = heart ? 0 : (Chance(key, i, static_cast<uint32_t>(j) * 2) - 0.5f) * s.vary * step * 0.7f, t = (!both ? begin : i % 2 ? 0 : step * 0.5f) + step * static_cast<float>(j) + play;
        if (t > (both ? length * 0.5f : length)) break;
        if (Chance(key, i, static_cast<uint32_t>(j) * 2 + 1) < s.skip) continue;
        if (both) {
          joint((u0 + u1) * 0.5f + t, k, 1);
          if (!heart) joint((u0 + u1) * 0.5f - t, k, -1);
        } else joint(end ? u1 - t : u0 + t, k, end || twin != k ? -1.0f : 1.0f);
      }
    }
  }
  if (s.pattern == "edge" && small >= 0.8f * one * s.least) {  // one line inside the face's edge
    const std::vector<FlatPoint> ring = RoomFor(face.outline, 0.12f * one * s.row);
    for (size_t i = 0; i < ring.size(); ++i) {  // (none over what is drawn)
      const FlatPoint a = in(ring[i]), b = in(ring[(i + 1) % ring.size()]);
      const int count = std::max(static_cast<int>(std::hypot(b[0] - a[0], b[1] - a[1]) / cell), 1);
      auto on = [&](float k) { return FlatPoint{a[0] + (b[0] - a[0]) * k / static_cast<float>(count), a[1] + (b[1] - a[1]) * k / static_cast<float>(count)}; };
      int from = -1;
      for (int k = 0; k <= count; ++k) {
        const FlatPoint m = on(static_cast<float>(k) + 0.5f);
        const bool open = k < count && of(m[0], m[1]) >= 0;
        if (open && from < 0) from = k;
        if (open || from < 0) continue;
        const FlatPoint p = on(static_cast<float>(from)), q = on(static_cast<float>(k));
        add(p[0], p[1], q[0], q[1]), from = -1;
      }
    }
  }
  const size_t seams = out.pieces.size();
  const float head = 0.013f * one * s.rivet, pitch = 0.17f * one * s.pitch;
  auto rivet = [&](FlatPoint p, size_t own) {  // `own`: the seam it goes along
    const FlatPoint q = in(p);
    if (of(q[0], q[1]) < 0 || std::any_of(bars.begin(), bars.end(), [&](const SeamMark& b) { return Away(b.a, b.b, q[0], q[1]) < b.r + head * 2.5f; })) return;
    for (size_t k = 0; k < seams; ++k)
      if (k != own && Away(out.pieces[k].a, out.pieces[k].b, p[0], p[1]) < head * 2.5f) return;
    out.pieces.push_back({p, p, true});
  };
  auto file = [&](FlatPoint a, FlatPoint b, float ends, float off, size_t own) {  // evenly along it, `off` to its left
    const float l = std::hypot(b[0] - a[0], b[1] - a[1]), room = l - 2 * ends;
    if (room <= 0) return;
    const int count = std::min(static_cast<int>(room / pitch), 2000);
    const FlatPoint d = {(b[0] - a[0]) / l, (b[1] - a[1]) / l};
    for (int i = 0; i <= count; ++i) {
      const float t = l * 0.5f + (static_cast<float>(i) - static_cast<float>(count) * 0.5f) * pitch;
      rivet({a[0] + d[0] * t - d[1] * off, a[1] + d[1] * t + d[0] * off}, own);
    }
  };
  if (s.rivets == "edge" || s.rivets == "both")
    for (size_t i = 0; i < face.outline.size(); ++i) {
      const FlatPoint a = face.outline[i], b = face.outline[(i + 1) % face.outline.size()];
      if (std::hypot(b[0] - a[0], b[1] - a[1]) > 0.9f * one) file(a, b, 0.14f * one, 0.062f * one * s.inset, seams);
    }
  if (s.rivets == "seams" || s.rivets == "both")
    for (size_t k = 0; k < seams; ++k)
      for (const float side : {-1.0f, 1.0f}) {
        const SeamPiece p = out.pieces[k];
        file(p.a, p.b, pitch * 0.6f, 0.05f * one * s.inset * side, k);
      }
  // which are near, by cells
  if (out.pieces.empty()) return out;
  const float more = 0.08f * one * std::max({s.width, s.rivet, 1.0f});
  FlatPoint top = {-1e30f, -1e30f};
  out.low = {1e30f, 1e30f};
  for (const FlatPoint& p : face.outline)
    for (size_t k = 0; k < 2; ++k) out.low[k] = std::min(out.low[k], p[k]), top[k] = std::max(top[k], p[k]);
  out.cell = std::max({0.25f * one, (top[0] - out.low[0]) / 200, (top[1] - out.low[1]) / 200});
  out.across = static_cast<int>((top[0] - out.low[0]) / out.cell) + 1, out.down = static_cast<int>((top[1] - out.low[1]) / out.cell) + 1;
  out.near_.resize(static_cast<size_t>(out.across) * static_cast<size_t>(out.down));
  for (size_t i = 0; i < out.pieces.size(); ++i) {
    const SeamPiece& p = out.pieces[i];
    auto to = [&](float v, size_t k, int most) { return std::clamp(static_cast<int>(std::floor((v - out.low[k]) / out.cell)), 0, most - 1); };
    for (int y = to(std::min(p.a[1], p.b[1]) - more, 1, out.down); y <= to(std::max(p.a[1], p.b[1]) + more, 1, out.down); ++y)
      for (int c = to(std::min(p.a[0], p.b[0]) - more, 0, out.across); c <= to(std::max(p.a[0], p.b[0]) + more, 0, out.across); ++c)
        if (Away(p.a, p.b, out.low[0] + (static_cast<float>(c) + 0.5f) * out.cell, out.low[1] + (static_cast<float>(y) + 0.5f) * out.cell) < out.cell * 0.71f + more) out.near_[static_cast<size_t>(y * out.across + c)].push_back(static_cast<uint32_t>(i));
  }
  return out;
}

SeamSpot SeamsAt(const PanelSeams& s, const FaceSeams& f, float x, float y, float texel, float unit) {
  SeamSpot o;
  if (f.near_.empty()) return o;
  const int cx = std::clamp(static_cast<int>(std::floor((x - f.low[0]) / f.cell)), 0, f.across - 1), cy = std::clamp(static_cast<int>(std::floor((y - f.low[1]) / f.cell)), 0, f.down - 1);
  const float one = unit * s.scale, seam = 0.012f * one * s.width, head = 0.013f * one * s.rivet;
  // (as wide as a pixel at least; on a coarse texture fainter for it)
  const float half = std::max(seam, texel) * 0.5f, faint = std::clamp(std::sqrt(seam * 2.5f / texel), 0.25f, 1.0f), soft = std::max(half * 1.2f, texel * 0.8f);
  const float r = std::max(head, texel * 0.9f), heads = std::clamp((0.17f * one * s.pitch / texel - 3) / 3, 0.0f, 1.0f) * std::clamp(head * 1.8f / r, 0.3f, 1.0f);
  float line = 0, dome = 0, ring = 0, best = 1e30f, bx = 0, by = 0;
  for (const uint32_t k : f.near_[static_cast<size_t>(cy * f.across + cx)]) {
    const SeamPiece& p = f.pieces[k];
    const float ex = p.b[0] - p.a[0], ey = p.b[1] - p.a[1], wx = x - p.a[0], wy = y - p.a[1], t = p.rivet ? 0 : std::clamp((wx * ex + wy * ey) / std::max(ex * ex + ey * ey, 1e-20f), 0.0f, 1.0f);
    const float dx = wx - ex * t, dy = wy - ey * t, d = std::hypot(dx, dy);
    if (p.rivet) {
      if (heads <= 0 || d > r + texel * 1.5f) continue;
      const float in = std::clamp((r - d) / texel + 0.5f, 0.0f, 1.0f);
      dome = std::max(dome, in), ring = std::max(ring, (1 - in) * std::clamp(1 - (d - r) / (texel * 1.5f), 0.0f, 1.0f));
      const float up = 0.5f * s.relief * heads * std::min(d / r, 1.0f) * std::clamp((r + texel * 0.5f - d) / texel, 0.0f, 1.0f) / std::max(d, 1e-9f);
      o.slope[0] -= dx * up, o.slope[1] -= dy * up;
    } else {
      line = std::max(line, std::clamp((half - d) / texel + 0.5f, 0.0f, 1.0f));
      if (d < best) best = d, bx = dx, by = dy;
    }
  }
  if (best < soft * 3) {  // (a round furrow)
    const float k = best / soft, up = 0.85f * k * std::exp(-k * k) * s.relief * faint / std::max(best, 1e-9f);
    o.slope[0] += bx * up, o.slope[1] += by * up;
  }
  o.tint = (1 - std::min(0.55f * s.dark * faint * line, 0.95f)) * (1 + 0.28f * heads * dome) * (1 - 0.32f * heads * ring);
  return o;
}

}  // namespace maptool
