// [lines] Armour lines by hand (map_commands.h): the original's own painted lines found in its texture and laid over the unit as a guide
// (lines_trace), a line or contour drawn snapped to that guide and to the lines already there (SnapToLines, in paint_add), lines changed point
// by point (paint_point) and two joined into one (paint_join), and a layout of plates (a file of polygons on the original's texture) or the
// guide itself made into contours (lines_import). The unit's files are only read.
//
// The guide: the texture's thin dark strokes (darker than the brightest round them: a black-hat, so wide dark fields and shading are no
// line), thinned to one pixel, followed into chains, each chain laid on the original model through every triangle that wears that piece
// of texture (so a texture shared by both sides gives a chain on each side), in our model's units.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>

#include "../dds.h"
#include "../jobs.h"
#include "../world.h"
#include "map_commands.h"
#include "map_textures.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

struct MapCommands::Trace {
  std::string unit, from;                                // from: "original", or the layout's file
  std::vector<std::vector<Vec3>> chains, normals;        // our model's units, at rest; each point's face's outward normal
  std::vector<uint8_t> closed;                           // the chain is a loop
  float texel = 0;                                       // model units a pixel of the picture read covers (the middle one)
  int width = 0, height = 0;                             // the picture's
  size_t pixels = 0;                                     // line pixels found
  float round = 1;                                       // our model's size, world units
};

namespace {

using Px = std::array<float, 2>;

std::string Num(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string LowerOf(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Tri(Vec3 v) { return "[" + Num(v.x) + "," + Num(v.y) + "," + Num(v.z) + "]"; }
bool YesOf(const JsonValue& v, bool fallback) { return v.kind == JsonValue::Bool ? v.boolean : fallback; }
bool PlainId(const std::string& s) {
  if (s.empty() || s.size() > 32) return false;
  for (const char c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
  return true;
}
render::Quat TurnOf(const render::World::Figure& f) { return {0, -std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}; }

// The largest (grow) or smallest value within r pixels along x, then along y: a square's.
std::vector<float> Spread(const std::vector<float>& in, int w, int h, int r, bool grow) {
  std::vector<float> a(in.size()), b(in.size());
  auto better = [grow](float x, float y) { return grow ? std::max(x, y) : std::min(x, y); };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      float v = in[static_cast<size_t>(y) * w + x];
      for (int k = std::max(0, x - r); k <= std::min(w - 1, x + r); ++k) v = better(v, in[static_cast<size_t>(y) * w + k]);
      a[static_cast<size_t>(y) * w + x] = v;
    }
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      float v = a[static_cast<size_t>(y) * w + x];
      for (int k = std::max(0, y - r); k <= std::min(h - 1, y + r); ++k) v = better(v, a[static_cast<size_t>(k) * w + x]);
      b[static_cast<size_t>(y) * w + x] = v;
    }
  return b;
}

// Thin dark strokes of an RGBA picture: darker by `contrast` (0..1) than the closing within `reach` pixels round them, and no brighter
// than `darkest`.
std::vector<uint8_t> DarkLines(const std::vector<uint8_t>& rgba, int w, int h, int reach, float contrast, float darkest) {
  std::vector<float> l(static_cast<size_t>(w) * h);
  for (size_t i = 0; i < l.size(); ++i) l[i] = (0.299f * rgba[i * 4] + 0.587f * rgba[i * 4 + 1] + 0.114f * rgba[i * 4 + 2]) / 255;
  const std::vector<float> closed = Spread(Spread(l, w, h, reach, true), w, h, reach, false);
  std::vector<uint8_t> m(l.size());
  for (size_t i = 0; i < l.size(); ++i) m[i] = closed[i] - l[i] > contrast && l[i] <= darkest;
  return m;
}

// Zhang and Suen's thinning to lines one pixel wide, then the corners of their stairs taken out (each is a needless pixel that would make a
// fork of three).
void Thin(std::vector<uint8_t>* mask, int w, int h) {
  std::vector<uint8_t>& m = *mask;
  for (int x = 0; x < w; ++x) m[static_cast<size_t>(x)] = m[static_cast<size_t>(h - 1) * w + x] = 0;
  for (int y = 0; y < h; ++y) m[static_cast<size_t>(y) * w] = m[static_cast<size_t>(y) * w + w - 1] = 0;
  auto around = [&](size_t i, uint8_t p[8]) {  // N, NE, E, SE, S, SW, W, NW
    p[0] = m[i - w], p[1] = m[i - w + 1], p[2] = m[i + 1], p[3] = m[i + w + 1], p[4] = m[i + w], p[5] = m[i + w - 1], p[6] = m[i - 1], p[7] = m[i - w - 1];
  };
  auto turns = [](const uint8_t p[8]) {
    int a = 0;
    for (int k = 0; k < 8; ++k) a += !p[k] && p[(k + 1) % 8];
    return a;
  };
  std::vector<size_t> gone;
  for (bool changed = true; changed;) {
    changed = false;
    for (int pass = 0; pass < 2; ++pass) {
      gone.clear();
      for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) {
          const size_t i = static_cast<size_t>(y) * w + x;
          if (!m[i]) continue;
          uint8_t p[8];
          around(i, p);
          const int b = p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + p[7];
          if (b < 2 || b > 6 || turns(p) != 1) continue;
          if (pass == 0 ? (p[0] && p[2] && p[4]) || (p[2] && p[4] && p[6]) : (p[0] && p[2] && p[6]) || (p[0] && p[4] && p[6])) continue;
          gone.push_back(i);
        }
      for (const size_t i : gone) m[i] = 0;
      changed = changed || !gone.empty();
    }
  }
  for (int y = 1; y + 1 < h; ++y)
    for (int x = 1; x + 1 < w; ++x) {
      const size_t i = static_cast<size_t>(y) * w + x;
      if (!m[i]) continue;
      uint8_t p[8];
      around(i, p);
      const int b = p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + p[7];
      if (b >= 2 && b <= 3 && turns(p) == 1 && ((p[0] && p[2]) || (p[2] && p[4]) || (p[4] && p[6]) || (p[6] && p[0]))) m[i] = 0;
    }
}

struct Chain2 {
  std::vector<int64_t> at;  // pixels
  bool closed = false;
};

// The one pixel wide lines followed into chains: from each end or fork to the next, and loops whole. Spurs shorter than `spur` off a fork are
// left out, and two chains meeting at a fork that has no third left are joined.
std::vector<Chain2> Follow(const std::vector<uint8_t>& m, int w, int h, int spur) {
  const int64_t step[8] = {-w, -w + 1, 1, w + 1, w, w - 1, -1, -w - 1};
  std::vector<uint8_t> degree(m.size()), seen(m.size());
  for (int y = 1; y + 1 < h; ++y)
    for (int x = 1; x + 1 < w; ++x) {
      const int64_t i = static_cast<int64_t>(y) * w + x;
      if (!m[static_cast<size_t>(i)]) continue;
      for (const int64_t s : step) degree[static_cast<size_t>(i)] += m[static_cast<size_t>(i + s)];
    }
  auto node = [&](int64_t i) { return degree[static_cast<size_t>(i)] != 2; };
  std::vector<Chain2> out;
  std::map<std::pair<int64_t, int64_t>, bool> pairs;
  for (int64_t i = 0; i < static_cast<int64_t>(m.size()); ++i) {
    if (!m[static_cast<size_t>(i)] || !node(i)) continue;
    for (const int64_t s : step) {
      int64_t cur = i + s, prev = i;
      if (!m[static_cast<size_t>(cur)]) continue;
      if (node(cur)) {
        if (pairs.try_emplace(std::minmax(i, cur), true).second) out.push_back({{i, cur}, false});
        continue;
      }
      if (seen[static_cast<size_t>(cur)]) continue;
      Chain2 c;
      c.at.push_back(i);
      for (;;) {
        c.at.push_back(cur);
        if (node(cur)) break;
        seen[static_cast<size_t>(cur)] = 1;
        int64_t next = -1;
        for (const int64_t t : step)
          if (cur + t != prev && m[static_cast<size_t>(cur + t)] && (node(cur + t) || !seen[static_cast<size_t>(cur + t)])) next = cur + t;
        if (next < 0) break;
        prev = cur, cur = next;
      }
      out.push_back(std::move(c));
    }
  }
  for (int64_t i = 0; i < static_cast<int64_t>(m.size()); ++i) {  // loops
    if (!m[static_cast<size_t>(i)] || node(i) || seen[static_cast<size_t>(i)]) continue;
    Chain2 c;
    c.closed = true;
    int64_t prev = -1, cur = i;
    for (;;) {
      c.at.push_back(cur);
      seen[static_cast<size_t>(cur)] = 1;
      int64_t next = -1;
      for (const int64_t t : step)
        if (cur + t != prev && m[static_cast<size_t>(cur + t)] && !seen[static_cast<size_t>(cur + t)]) next = cur + t;
      if (next < 0) break;
      prev = cur, cur = next;
    }
    if (c.at.size() >= 3) out.push_back(std::move(c));
  }
  // (spurs off forks away; then two chains that alone meet at a fork made one, again and again)
  for (int round = 0; round < 4; ++round) {
    std::map<int64_t, int> ends;
    for (const Chain2& c : out)
      if (!c.closed && !c.at.empty()) ++ends[c.at.front()], ++ends[c.at.back()];
    std::vector<Chain2> kept;
    for (Chain2& c : out) {
      const bool free = !c.closed && (ends[c.at.front()] == 1 || ends[c.at.back()] == 1), fork = !c.closed && (ends[c.at.front()] > 2 || ends[c.at.back()] > 2);
      if (free && fork && static_cast<int>(c.at.size()) < spur) continue;
      kept.push_back(std::move(c));
    }
    out = std::move(kept);
    std::map<int64_t, std::vector<std::pair<size_t, bool>>> at;  // a fork's chains: which, and whether it is their end
    for (size_t k = 0; k < out.size(); ++k)
      if (!out[k].closed) at[out[k].at.front()].push_back({k, false}), at[out[k].at.back()].push_back({k, true});
    std::vector<uint8_t> used(out.size());
    bool joined = false;
    for (const auto& [pixel, list] : at) {
      if (list.size() != 2 || list[0].first == list[1].first || used[list[0].first] || used[list[1].first]) continue;
      Chain2 &a = out[list[0].first], &b = out[list[1].first];
      std::vector<int64_t> x = a.at, y = b.at;
      if (!list[0].second) std::reverse(x.begin(), x.end());  // (x ends at the fork)
      if (list[1].second) std::reverse(y.begin(), y.end());   // (y begins there)
      x.insert(x.end(), y.begin() + 1, y.end());
      a.at = std::move(x);
      a.closed = a.at.front() == a.at.back();
      if (a.closed) a.at.pop_back();
      b.at.clear();
      used[list[0].first] = used[list[1].first] = 1;
      joined = true;
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const Chain2& c) { return c.at.empty(); }), out.end());
    if (!joined) break;
  }
  return out;
}

// Douglas and Peucker: the points a line needs to stay within `off` of all of them.
template <class P, class D>
void Keep(const std::vector<P>& p, size_t a, size_t b, float off, D away, std::vector<uint8_t>* keep) {
  if (b <= a + 1) return;
  float most = -1;
  size_t at = a;
  for (size_t i = a + 1; i < b; ++i)
    if (const float d = away(p[a], p[b], p[i]); d > most) most = d, at = i;
  if (most <= off) return;
  (*keep)[at] = 1;
  Keep(p, a, at, off, away, keep);
  Keep(p, at, b, off, away, keep);
}
float AwayFromSegment(Vec3 a, Vec3 b, Vec3 p) {
  const Vec3 ab = b - a;
  const float t = std::clamp(Dot(p - a, ab) / std::max(Dot(ab, ab), 1e-20f), 0.0f, 1.0f);
  return Length(a + ab * t - p);
}

// Where a piece of texture lies on a model: the triangles under a texture place, by a grid over the texture.
struct UvIndex {
  static constexpr int kGrid = 256;
  const render::UnitSurface* surface = nullptr;
  float scale = 1;  // its units to ours
  std::vector<std::vector<uint32_t>> cells;
  std::vector<float> texel;  // per triangle: our units a pixel of a width x height picture covers there
  struct Hit {
    Vec3 at, out;
    float texel = 0;
  };
  UvIndex(const render::UnitSurface& s, float toOurs, int w, int h) : surface(&s), scale(toOurs), cells(kGrid * kGrid) {
    const size_t n = s.corners.size() / 3;
    texel.resize(n);
    for (size_t t = 0; t < n; ++t) {
      const uint32_t* c = &s.corners[t * 3];
      float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
      for (int k = 0; k < 3; ++k)
        for (int a = 0; a < 2; ++a) lo[a] = std::min(lo[a], s.places[c[k]][a]), hi[a] = std::max(hi[a], s.places[c[k]][a]);
      const Vec3 e1 = (s.points[c[1]] - s.points[c[0]]) * toOurs, e2 = (s.points[c[2]] - s.points[c[0]]) * toOurs;
      const float u1 = (s.places[c[1]][0] - s.places[c[0]][0]) * w, v1 = (s.places[c[1]][1] - s.places[c[0]][1]) * h;
      const float u2 = (s.places[c[2]][0] - s.places[c[0]][0]) * w, v2 = (s.places[c[2]][1] - s.places[c[0]][1]) * h;
      const float flat = std::fabs(u1 * v2 - u2 * v1);
      if (flat < 1e-6f || hi[0] < 0 || lo[0] > 1 || hi[1] < 0 || lo[1] > 1) continue;
      texel[t] = std::sqrt(Length(Cross(e1, e2)) / flat);
      const int x0 = std::clamp(static_cast<int>(lo[0] * kGrid), 0, kGrid - 1), x1 = std::clamp(static_cast<int>(hi[0] * kGrid), 0, kGrid - 1);
      const int y0 = std::clamp(static_cast<int>(lo[1] * kGrid), 0, kGrid - 1), y1 = std::clamp(static_cast<int>(hi[1] * kGrid), 0, kGrid - 1);
      for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) cells[static_cast<size_t>(y) * kGrid + x].push_back(static_cast<uint32_t>(t));
    }
  }
  // Every place of the model that wears texture place (u, v); one of those that lie together (a seam's twins).
  std::vector<Hit> At(float u, float v, float together) const {
    std::vector<Hit> out;
    if (u < 0 || u > 1 || v < 0 || v > 1) return out;
    const auto& list = cells[static_cast<size_t>(std::min(static_cast<int>(v * kGrid), kGrid - 1)) * kGrid + std::min(static_cast<int>(u * kGrid), kGrid - 1)];
    const render::UnitSurface& s = *surface;
    for (const uint32_t t : list) {
      if (texel[t] <= 0) continue;
      const uint32_t* c = &s.corners[static_cast<size_t>(t) * 3];
      const float ax = s.places[c[0]][0], ay = s.places[c[0]][1];
      const float bx = s.places[c[1]][0] - ax, by = s.places[c[1]][1] - ay, cx = s.places[c[2]][0] - ax, cy = s.places[c[2]][1] - ay;
      const float d = bx * cy - cx * by;
      if (std::fabs(d) < 1e-12f) continue;
      const float px = u - ax, py = v - ay, b1 = (px * cy - cx * py) / d, b2 = (bx * py - px * by) / d, b0 = 1 - b1 - b2;
      const float slack = -1e-4f;
      if (b0 < slack || b1 < slack || b2 < slack) continue;
      Hit hit;
      hit.at = (s.points[c[0]] * b0 + s.points[c[1]] * b1 + s.points[c[2]] * b2) * scale;
      Vec3 face = Cross(s.points[c[1]] - s.points[c[0]], s.points[c[2]] - s.points[c[0]]);
      const Vec3 smooth = s.normals[c[0]] + s.normals[c[1]] + s.normals[c[2]];
      if (Dot(face, smooth) < 0) face = face * -1.0f;
      hit.out = Normalize(face);
      hit.texel = texel[t];
      if (std::none_of(out.begin(), out.end(), [&](const Hit& o) { return Length(o.at - hit.at) < together; })) out.push_back(hit);
    }
    return out;
  }
};

// The chains of a texture laid on the model (UvIndex): each texture chain walked half a pixel at a time, every place of the model that wears
// it followed on as its own chain.
void Lift(const std::vector<Chain2>& chains, int w, int h, const UvIndex& index, float together, float least, MapCommands::Trace* trace);

}  // namespace

namespace {

void Lift(const std::vector<Chain2>& chains, int w, int h, const UvIndex& index, float together, float least, MapCommands::Trace* trace) {
  std::vector<float> texels;
  for (const Chain2& c : chains) {
    // (the pixels, their stairs smoothed away, in texture places)
    std::vector<Px> px;
    for (const int64_t i : c.at) px.push_back({static_cast<float>(i % w) + 0.5f, static_cast<float>(i / w) + 0.5f});
    if (c.closed && !px.empty()) px.push_back(px.front());
    if (px.size() < 2) continue;
    std::vector<uint8_t> keep(px.size());
    keep.front() = keep.back() = 1;
    Keep(px, 0, px.size() - 1, 0.75f, [](const Px& a, const Px& b, const Px& p) {
      const float dx = b[0] - a[0], dy = b[1] - a[1], l = dx * dx + dy * dy;
      const float t = l > 0 ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l, 0.0f, 1.0f) : 0;
      return std::hypot(a[0] + dx * t - p[0], a[1] + dy * t - p[1]);
    }, &keep);
    std::vector<Px> line;
    for (size_t i = 0; i < px.size(); ++i)
      if (keep[i]) line.push_back(px[i]);
    // (walked half a pixel at a time; each place of the model that wears it goes on the chain whose last place is nearest)
    struct Open {
      size_t chain;
      bool used;
    };
    std::vector<Open> open;
    std::vector<std::vector<Vec3>> made, out;
    std::vector<std::vector<float>> tex;
    auto add = [&](float x, float y) {
      for (Open& o : open) o.used = false;
      for (const UvIndex::Hit& hit : index.At(x / w, y / h, together)) {
        float best = hit.texel * 3;
        Open* to = nullptr;
        for (Open& o : open)
          if (!o.used)
            if (const float d = Length(made[o.chain].back() - hit.at); d < best && Dot(out[o.chain].back(), hit.out) > 0.2f) best = d, to = &o;
        if (!to) {
          open.push_back({made.size(), false});
          made.emplace_back(), out.emplace_back(), tex.emplace_back();
          to = &open.back();
        }
        to->used = true;
        made[to->chain].push_back(hit.at), out[to->chain].push_back(hit.out), tex[to->chain].push_back(hit.texel);
      }
      open.erase(std::remove_if(open.begin(), open.end(), [](const Open& o) { return !o.used; }), open.end());
    };
    for (size_t i = 0; i + 1 < line.size(); ++i) {
      const float l = std::hypot(line[i + 1][0] - line[i][0], line[i + 1][1] - line[i][1]);
      const int n = std::max(1, static_cast<int>(std::ceil(l / 0.5f)));
      for (int k = 0; k < n; ++k) add(line[i][0] + (line[i + 1][0] - line[i][0]) * k / n, line[i][1] + (line[i + 1][1] - line[i][1]) * k / n);
    }
    if (!line.empty()) add(line.back()[0], line.back()[1]);
    for (size_t k = 0; k < made.size(); ++k) {
      std::vector<float> t = tex[k];
      std::nth_element(t.begin(), t.begin() + static_cast<ptrdiff_t>(t.size() / 2), t.end());
      const float texel = t[t.size() / 2];
      float length = 0;
      for (size_t i = 1; i < made[k].size(); ++i) length += Length(made[k][i] - made[k][i - 1]);
      if (made[k].size() < 2 || length < least * texel) continue;
      std::vector<uint8_t> kept(made[k].size());
      kept.front() = kept.back() = 1;
      Keep(made[k], 0, made[k].size() - 1, texel * 0.3f, AwayFromSegment, &kept);
      std::vector<Vec3> at, normal;
      for (size_t i = 0; i < kept.size(); ++i)
        if (kept[i]) at.push_back(made[k][i]), normal.push_back(out[k][i]);
      const bool loop = c.closed && at.size() > 3 && Length(at.front() - at.back()) < texel * 1.5f;
      if (loop) at.pop_back(), normal.pop_back();
      trace->chains.push_back(std::move(at)), trace->normals.push_back(std::move(normal)), trace->closed.push_back(loop);
      texels.push_back(texel);
    }
  }
  if (!texels.empty()) {
    std::nth_element(texels.begin(), texels.begin() + static_cast<ptrdiff_t>(texels.size() / 2), texels.end());
    trace->texel = texels[texels.size() / 2];
  }
}

// A layout of plates (lines_import's file: {"H": its picture's side, "cells": [{"uv": [[u, v], ...], "holes": [[[u, v], ...], ...]}, ...]})
// as a picture: 1 inside a plate. `up`: its v runs up from the picture's foot (Blender's), else down from its top (the game's).
bool Cells(const JsonValue& file, bool up, int* side, std::vector<uint8_t>* inside, std::string* why) {
  const int h = static_cast<int>(file["H"].NumberOr(2048));
  if (h < 64 || h > 8192) return *why = "the layout's H is 64 to 8192", false;
  if (file["cells"].items.empty()) return *why = "the layout has no cells", false;
  *side = h;
  inside->assign(static_cast<size_t>(h) * h, 0);
  std::vector<std::vector<Px>> rings;
  for (const JsonValue& cell : file["cells"].items) {
    std::vector<const JsonValue*> lists = {&cell["uv"]};
    for (const JsonValue& hole : cell["holes"].items) lists.push_back(&hole);
    rings.clear();
    for (const JsonValue* list : lists) {
      std::vector<Px>& ring = rings.emplace_back();
      for (const JsonValue& p : list->items)
        if (p.items.size() >= 2 && std::abs(p.items[0].number) < 1000 && std::abs(p.items[1].number) < 1000) ring.push_back({static_cast<float>(p.items[0].number) * h, static_cast<float>(up ? 1 - p.items[1].number : p.items[1].number) * h});
      if (ring.size() < 3) rings.pop_back();
    }
    if (rings.empty()) continue;
    float lo = 1e9f, hi = -1e9f;
    for (const Px& p : rings[0]) lo = std::min(lo, p[1]), hi = std::max(hi, p[1]);
    std::vector<float> cross;
    for (int y = std::max(0, static_cast<int>(lo)); y <= std::min(h - 1, static_cast<int>(hi)); ++y) {
      const float at = static_cast<float>(y) + 0.5f;
      cross.clear();
      for (const std::vector<Px>& ring : rings)
        for (size_t i = 0; i < ring.size(); ++i) {
          const Px &a = ring[i], &b = ring[(i + 1) % ring.size()];
          if ((a[1] <= at) != (b[1] <= at)) cross.push_back(a[0] + (at - a[1]) / (b[1] - a[1]) * (b[0] - a[0]));
        }
      std::sort(cross.begin(), cross.end());
      for (size_t k = 0; k + 1 < cross.size(); k += 2)
        for (int x = std::max(0, static_cast<int>(std::ceil(cross[k] - 0.5f))); x <= std::min(h - 1, static_cast<int>(std::floor(cross[k + 1] - 0.5f))); ++x) (*inside)[static_cast<size_t>(y) * h + x] = 1;
    }
  }
  return true;
}

// The nearest place on a polyline to q: how far, which piece and how far along it.
float NearOn(const std::vector<Vec3>& run, bool loop, Vec3 q, size_t* piece, float* t) {
  float best = 1e30f;
  const size_t n = run.size();
  if (n == 1) return *piece = 0, *t = 0, Length(run[0] - q);
  for (size_t i = 0; i + 1 < n + (loop ? 1 : 0); ++i) {
    const Vec3 a = run[i], b = run[(i + 1) % n], ab = b - a;
    const float s = std::clamp(Dot(q - a, ab) / std::max(Dot(ab, ab), 1e-20f), 0.0f, 1.0f);
    if (const float d = Length(a + ab * s - q); d < best) best = d, *piece = i, *t = s;
  }
  return best;
}

// The lines a drawn one may join: every shown line's and contour's runs on the unit, both sides of a mirrored one; and the guide's chains.
struct Snaps {
  struct Run {
    std::vector<Vec3> at;
    uint32_t id = 0;
  };
  std::vector<Run> runs;
  const MapCommands::Trace* guide = nullptr;
  float reach = 0;
};

Snaps SnapsOf(const UnitPaint& paint, const render::Model& model, uint32_t besides) {
  Snaps out;
  for (const UnitStroke& s : paint.strokes) {
    const PaintLayer* layer = paint.Layer(s.layer);
    if (!s.Lined() || s.id == besides || (layer && !layer->show)) continue;
    for (const std::vector<PaintPoint>& side : PaintSides(s, model)) {
      Snaps::Run* run = nullptr;
      for (const PaintPoint& p : side) {
        if (!run || p.starts) run = &out.runs.emplace_back(), run->id = s.id;
        run->at.push_back(p.at);
      }
    }
  }
  return out;
}

// A line's end moved onto another line's end, else onto another line's side, else onto the guide. False: none within reach.
bool SnapEnd(const Snaps& snaps, Vec3* at, int* what) {
  float best = snaps.reach;
  Vec3 to = *at;
  *what = 0;
  for (const Snaps::Run& r : snaps.runs)
    for (const Vec3* end : {&r.at.front(), &r.at.back()})
      if (const float d = Length(*end - *at); d < best) best = d, to = *end, *what = 1;
  if (*what) return *at = to, true;
  for (const Snaps::Run& r : snaps.runs) {
    size_t piece;
    float t;
    if (const float d = NearOn(r.at, false, *at, &piece, &t); d < best) best = d, to = r.at.size() > 1 ? r.at[piece] + (r.at[piece + 1] - r.at[piece]) * t : r.at[0], *what = 2;
  }
  if (*what) return *at = to, true;
  if (!snaps.guide) return false;
  for (size_t k = 0; k < snaps.guide->chains.size(); ++k) {
    const std::vector<Vec3>& c = snaps.guide->chains[k];
    size_t piece;
    float t;
    if (const float d = NearOn(c, snaps.guide->closed[k], *at, &piece, &t); d < best) best = d, to = c[piece] + (c[(piece + 1) % c.size()] - c[piece]) * t, *what = 3;
  }
  return *what ? (*at = to, true) : false;
}

}  // namespace

float MapCommands::SnapReach(const JsonValue& v, const render::Camera& from, float height, const std::string& unit) const {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const float scale = 1 / std::max(model->scale, 1e-6f);
  if (v["reach"].kind == JsonValue::Number) return static_cast<float>(v["reach"].number) * scale;
  if (height > 0) return 10 * from.distance * 2 * std::tan(from.fovY * 0.5f) / height * scale;  // (ten pixels on the screen)
  return Length(model->boundsMax - model->boundsMin) * 0.006f;
}

std::string MapCommands::SnapToLines(const JsonValue& v, const std::string& unit, float reach, UnitStroke* s) const {
  const std::string mode = LowerOf(v["snap_to"].StringOr("all"));
  if (mode == "none" || !s->Lined() || s->points.size() < 2 || reach <= 0 || YesOf(v["outline"], false) || v["inside"].kind == JsonValue::Number || s->ran) return "";
  render::ModelCache& models = picture_->world()->models;
  const render::Model* model = models.Unit(unit);
  const auto surface = models.Surface(unit);
  if (!surface) return "";
  Snaps snaps = mode == "guide" ? Snaps{} : SnapsOf(*PaintOf(unit), *model, 0);
  snaps.reach = reach;
  if (mode != "lines" && traceShown_ && trace_ && trace_->unit == unit) snaps.guide = trace_.get();
  auto onSurface = [&](PaintPoint* p, Vec3 at) {
    PaintPoint put;
    float uv[2];
    if (NearestOn(*surface, at, -1, &put, uv)) put.starts = p->starts, *p = put;
  };
  std::vector<PaintPoint>& pts = s->points;
  int first = 0, last = 0;
  Vec3 a = pts.front().at, b = pts.back().at;
  const bool snapA = SnapEnd(snaps, &a, &first), snapB = SnapEnd(snaps, &b, &last);
  std::string note;
  // (both ends on one guide chain: the path follows it between them, the shorter way round a loop)
  bool followed = false;
  if (snaps.guide && YesOf(v["follow"], true) && (first == 3 || !snapA) && (last == 3 || !snapB)) {
    const Trace& g = *snaps.guide;
    size_t pa = 0, pb = 0, chain = g.chains.size();
    float ta = 0, tb = 0, best = 1e30f;
    for (size_t k = 0; k < g.chains.size(); ++k) {
      size_t i, j;
      float s1, s2;
      const float da = NearOn(g.chains[k], g.closed[k], pts.front().at, &i, &s1), db = NearOn(g.chains[k], g.closed[k], pts.back().at, &j, &s2);
      if (da < reach && db < reach && da + db < best) best = da + db, chain = k, pa = i, ta = s1, pb = j, tb = s2;
    }
    if (chain < g.chains.size()) {
      const std::vector<Vec3>& c = g.chains[chain];
      const size_t n = c.size();
      auto place = [&](size_t i, float t) { return c[i] + (c[(i + 1) % n] - c[i]) * t; };
      const float drawn = [&] {
        float l = 0;
        for (size_t i = 1; i < pts.size(); ++i) l += Length(pts[i].at - pts[i - 1].at);
        return l;
      }();
      auto walk = [&](bool forward) {  // (from a to b along the chain)
        std::vector<Vec3> way = {place(pa, ta)};
        if (forward) {
          for (size_t i = pa; i != pb; i = (i + 1) % n) {
            way.push_back(c[(i + 1) % n]);
            if (!g.closed[chain] && i + 1 >= n) break;
          }
        } else {
          for (size_t i = pa; i != pb; i = (i + n - 1) % n) {
            way.push_back(c[i]);
            if (!g.closed[chain] && i == 0) break;
          }
        }
        way.push_back(place(pb, tb));
        return way;
      };
      std::vector<Vec3> way;
      const bool along = pa < pb || (pa == pb && ta <= tb);
      if (!g.closed[chain]) way = walk(along);
      else {
        const std::vector<Vec3> one = walk(true), other = walk(false);
        auto length = [](const std::vector<Vec3>& w) {
          float l = 0;
          for (size_t i = 1; i < w.size(); ++i) l += Length(w[i] - w[i - 1]);
          return l;
        };
        way = std::fabs(length(one) - drawn) <= std::fabs(length(other) - drawn) ? one : other;
      }
      if (way.size() >= 2 && Length(way.front() - way.back()) > reach * 0.25f) {
        std::vector<PaintPoint> along2;
        for (const Vec3& p : way) {
          PaintPoint q = pts.front();
          onSurface(&q, p);
          q.starts = along2.empty();
          along2.push_back(q);
        }
        pts = std::move(along2);
        followed = true;
        note = "it follows the guide line";
      }
    }
  }
  if (!followed && snaps.guide)  // (the rest of a drawn path hugs the guide where it runs near one)
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
      Vec3 at = pts[i].at;
      float best = reach * 0.6f;
      bool near = false;
      for (size_t k = 0; k < snaps.guide->chains.size(); ++k) {
        size_t piece;
        float t;
        const std::vector<Vec3>& c = snaps.guide->chains[k];
        if (const float d = NearOn(c, snaps.guide->closed[k], pts[i].at, &piece, &t); d < best) best = d, at = c[piece] + (c[(piece + 1) % c.size()] - c[piece]) * t, near = true;
      }
      if (near) onSurface(&pts[i], at);
    }
  const char* kinds[4] = {"", "joined to another line's end", "joined to another line's side", "on the guide"};
  if (snapA) onSurface(&pts.front(), a);
  if (snapB) onSurface(&pts.back(), b);
  if (!followed) {
    if (snapA) note = std::string("its first place ") + kinds[first];
    if (snapB) note += std::string(note.empty() ? "its" : "; its") + " last place " + kinds[last];
  } else {
    if (first == 1 || first == 2) note += std::string("; its first place ") + kinds[first];
    if (last == 1 || last == 2) note += std::string("; its last place ") + kinds[last];
  }
  return note;
}

void MapCommands::LayTrace(const render::Camera& from) {
  render::World& world = *picture_->world();
  if (!traceShown_ || !trace_) return;
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == trace_->unit; });
  if (f == world.figures.end() || unitShown_ != trace_->unit) return;
  const render::Model* model = world.models.Unit(trace_->unit);
  const float scale = model->scale;
  const render::Quat turn = TurnOf(*f);
  const Vec3 eye = Rotate(turn, from.Eye() - f->position);
  const bool alone = world.toolLines.empty();
  for (size_t k = 0; k < trace_->chains.size(); ++k) {
    const std::vector<Vec3>& c = trace_->chains[k];
    const std::vector<Vec3>& n = trace_->normals[k];
    const size_t pieces = c.size() - 1 + (trace_->closed[k] ? 1 : 0);
    for (size_t i = 0; i < pieces; ++i) {
      const Vec3 a = c[i] * scale, b = c[(i + 1) % c.size()] * scale;
      if (Dot(n[i], eye - a) <= 0 && Dot(n[(i + 1) % c.size()], eye - b) <= 0) continue;
      world.toolLines.push_back({f->position + Rotate(Conjugate(turn), a), f->position + Rotate(Conjugate(turn), b), 0xff5cff3cu, 1.6f});
    }
  }
  if (alone) world.toolPull = std::max(trace_->texel * scale * 1.5f, trace_->round * 0.002f);  // (just over the surface: what lies under another part stays hidden)
}

constexpr float kVentCrowd = 0.42f;  // a vent: so much of the square round it is dark strokes

// Of a picture's marked pixels, those within r pixels each way: a share of the square, 0..1.
static std::vector<float> Crowd(const std::vector<uint8_t>& m, int w, int h, int r) {
  std::vector<uint32_t> sum(static_cast<size_t>(w + 1) * static_cast<size_t>(h + 1), 0);
  auto at = [&](int x, int y) -> uint32_t& { return sum[static_cast<size_t>(y) * static_cast<size_t>(w + 1) + static_cast<size_t>(x)]; };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) at(x + 1, y + 1) = at(x, y + 1) + at(x + 1, y) - at(x, y) + (m[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] ? 1u : 0u);
  std::vector<float> share(m.size());
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const int x0 = std::max(x - r, 0), x1 = std::min(x + r + 1, w), y0 = std::max(y - r, 0), y1 = std::min(y + r + 1, h);
      share[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = static_cast<float>(at(x1, y1) + at(x0, y0) - at(x1, y0) - at(x0, y1)) / static_cast<float>((x1 - x0) * (y1 - y0));
    }
  return share;
}

// Rows of equal straight strokes side by side, four and more at even steps, along the texture's axes: a grille's slats, a ladder, also where a frame
// joins them; or three thick short ones close together. Marks in `keep` what of `lines` lies in such a row, its frame too.
static void KeepSlats(const std::vector<uint8_t>& lines, int w, int h, int reach, std::vector<float>* keep) {
  struct Stroke {
    int from, to, first, last;  // along it; across it
  };
  for (const bool across : {false, true}) {  // (strokes along x, then along y)
    const int L = across ? h : w, N = across ? w : h;
    auto at = [&](int along, int line) { return across ? static_cast<size_t>(along) * static_cast<size_t>(w) + static_cast<size_t>(line) : static_cast<size_t>(line) * static_cast<size_t>(w) + static_cast<size_t>(along); };
    std::vector<Stroke> all, open;  // (open: they reach into the line before)
    for (int n = 0; n < N; ++n) {
      std::vector<Stroke> now;
      for (int a = 0; a < L; ++a) {
        if (!lines[at(a, n)]) continue;
        int b = a;
        while (b < L && lines[at(b, n)]) ++b;
        if (b - a >= reach * 3) {
          Stroke s{a, b, n, n + 1};
          for (size_t i = 0; i < open.size();)
            if (open[i].from <= b && open[i].to >= a) s.from = std::min(s.from, open[i].from), s.to = std::max(s.to, open[i].to), s.first = std::min(s.first, open[i].first), open.erase(open.begin() + static_cast<long>(i));
            else ++i;
          now.push_back(s);
        }
        a = b;
      }
      all.insert(all.end(), open.begin(), open.end());
      open = std::move(now);
    }
    all.insert(all.end(), open.begin(), open.end());
    std::erase_if(all, [&](const Stroke& s) { return s.last - s.first > reach * 3 || s.to - s.from >= reach * 40; });
    std::sort(all.begin(), all.end(), [](const Stroke& a, const Stroke& b) { return a.first != b.first ? a.first < b.first : a.from < b.from; });
    std::vector<int> next(all.size(), -1);
    std::vector<uint8_t> follows(all.size(), 0);
    for (size_t i = 0; i < all.size(); ++i) {
      const Stroke& a = all[i];
      const float l = static_cast<float>(a.to - a.from);
      for (size_t j = i + 1; j < all.size(); ++j) {
        const Stroke& b = all[j];
        const int gap = b.first - a.last;
        const float other = static_cast<float>(b.to - b.from);
        if (static_cast<float>(gap) > std::min(l * 0.6f, static_cast<float>(reach * 9))) break;
        if (gap < 1 || other < l * 0.7f || other > l * 1.43f || std::abs(a.from + a.to - b.from - b.to) > 0.3f * l) continue;
        next[i] = static_cast<int>(j), follows[j] = 1;
        break;
      }
    }
    auto close = [&](const std::vector<size_t>& row) {
      if (row.size() < 3) return;
      if (row.size() == 3 || std::any_of(row.begin(), row.end(), [&](size_t i) { return all[i].to - all[i].from < reach * 4; }))  // (three, or short ones, only where they are thick and close together: a painted mark)
        for (size_t k = 0; k < row.size(); ++k) {
          const Stroke& s = all[row[k]];
          const int thick = s.last - s.first;
          if (thick <= reach || s.to - s.from > thick * 8 || (k && s.first - all[row[k - 1]].last > thick * 2)) return;
        }
      int from = L, to = 0;
      for (const size_t i : row) from = std::min(from, all[i].from), to = std::max(to, all[i].to);
      const int out = reach + 1;
      for (int n = std::max(all[row.front()].first - out, 0); n < std::min(all[row.back()].last + out, N); ++n)
        for (int a = std::max(from - out, 0); a < std::min(to + out, L); ++a)
          if (lines[at(a, n)]) (*keep)[at(a, n)] = 1;
    };
    for (size_t i = 0; i < all.size(); ++i) {
      if (follows[i]) continue;
      std::vector<size_t> row = {i};
      for (int j = next[i]; j >= 0; j = next[static_cast<size_t>(j)]) {
        if (row.size() > 1) {
          const int was = all[row.back()].first - all[row[row.size() - 2]].first, step = all[static_cast<size_t>(j)].first - all[row.back()].first;
          if (std::abs(step - was) > std::max(1.5f, 0.25f * static_cast<float>(was))) close(row), row = {row.back()};  // (the steps change: another row)
        }
        row.push_back(static_cast<size_t>(j));
      }
      close(row);
    }
  }
}

// [smears] Nothing goes by halves: of `lines`, a short piece that goes and hangs on something larger that stays (a grille's frame, its outermost
// slat) stays with it; a crumb that stays in the midst of a line that goes, goes; and a band wider than any line (a dark seam between two) stays.
static void WholeParts(const std::vector<uint8_t>& lines, int w, int h, int reach, std::vector<float>* keep) {
  const size_t all = lines.size();
  const std::vector<float> core = Spread(Spread(std::vector<float>(lines.begin(), lines.end()), w, h, reach + 1, false), w, h, reach + 1, true);
  for (size_t i = 0; i < all; ++i)
    if (lines[i] && core[i] > 0) (*keep)[i] = 1;
  std::vector<int> of(all, -1);
  struct Part {
    bool stays;
    int wide;
    std::vector<size_t> pixels;
  };
  std::vector<Part> parts;
  auto around = [&](size_t i, int far, auto&& each) {
    const int x = static_cast<int>(i % static_cast<size_t>(w)), y = static_cast<int>(i / static_cast<size_t>(w));
    for (int b = std::max(y - far, 0); b <= std::min(y + far, h - 1); ++b)
      for (int a = std::max(x - far, 0); a <= std::min(x + far, w - 1); ++a) each(static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a));
  };
  for (size_t first = 0; first < all; ++first) {
    if (!lines[first] || of[first] >= 0) continue;
    const int number = static_cast<int>(parts.size());
    Part p{(*keep)[first] > 0, 0, {first}};
    of[first] = number;
    int x0 = w, x1 = 0, y0 = h, y1 = 0;
    for (size_t k = 0; k < p.pixels.size(); ++k) {
      const int x = static_cast<int>(p.pixels[k] % static_cast<size_t>(w)), y = static_cast<int>(p.pixels[k] / static_cast<size_t>(w));
      x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      around(p.pixels[k], 1, [&](size_t to) {
        if (lines[to] && of[to] < 0 && ((*keep)[to] > 0) == p.stays) of[to] = number, p.pixels.push_back(to);
      });
    }
    p.wide = std::max(x1 - x0, y1 - y0) + 1;
    parts.push_back(std::move(p));
  }
  for (const bool crumbs : {true, false})  // (first what would stay alone, then what hangs on what still stays)
    for (Part& p : parts) {
      if (p.stays != crumbs || p.wide > reach * (crumbs ? 5 : 12) || (crumbs && p.pixels.size() > static_cast<size_t>(reach * reach * 10))) continue;
      size_t largest = 0;
      for (const size_t i : p.pixels)
        around(i, 2, [&](size_t to) {  // (a wiped pixel takes its neighbours along)
          if (const int o = of[to]; o >= 0 && parts[static_cast<size_t>(o)].stays != p.stays) largest = std::max(largest, parts[static_cast<size_t>(o)].pixels.size());
        });
      if (largest < p.pixels.size() * (crumbs ? 2 : 3)) continue;
      p.stays = !p.stays;
      for (const size_t i : p.pixels) (*keep)[i] = p.stays ? 1.0f : 0.0f;
    }
}

// A Seraphim's lines are strokes of the army's colour (`army`, 0..255): `bands`, the strokes no wider than about 2k + 1 pixels, with the small
// rings and dots they run into; `fields`, its wide areas.
static void BandsOf(const std::vector<uint8_t>& army, int w, int h, int k, std::vector<uint8_t>* bands, std::vector<uint8_t>* fields) {
  auto disc = [&](const std::vector<uint8_t>& in, int r, uint8_t look) {  // (the pixels with one of `look` within r of them)
    std::vector<std::array<int, 2>> round;
    for (int y = -r; y <= r; ++y)
      for (int x = -r; x <= r; ++x)
        if (x * x + y * y <= r * r + r) round.push_back({x, y});
    std::vector<uint8_t> out(in.size(), 0);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
        if (in[i] == look) {
          out[i] = 1;
          continue;
        }
        for (const auto& [a, b] : round)
          if (x + a >= 0 && y + b >= 0 && x + a < w && y + b < h && in[static_cast<size_t>(y + b) * static_cast<size_t>(w) + static_cast<size_t>(x + a)] == look) {
            out[i] = 1;
            break;
          }
      }
    return out;
  };
  // what hangs together, in either of two: too small, it goes
  auto drop = [&](std::vector<uint8_t>* of, int least) {
    std::vector<uint8_t> met(of->size(), 0);
    std::vector<size_t> part;
    for (size_t first = 0; first < of->size(); ++first) {
      if (!(*of)[first] || met[first]) continue;
      part.assign(1, first), met[first] = 1;
      int x0 = w, x1 = 0, y0 = h, y1 = 0;
      for (size_t n = 0; n < part.size(); ++n) {
        const int x = static_cast<int>(part[n] % static_cast<size_t>(w)), y = static_cast<int>(part[n] / static_cast<size_t>(w));
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        for (int b = std::max(y - 1, 0); b <= std::min(y + 1, h - 1); ++b)
          for (int a = std::max(x - 1, 0); a <= std::min(x + 1, w - 1); ++a)
            if (const size_t to = static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a); (*of)[to] && !met[to]) met[to] = 1, part.push_back(to);
      }
      if (std::max(x1 - x0, y1 - y0) + 1 < least)
        for (const size_t i : part) (*of)[i] = 0;
    }
  };
  std::vector<uint8_t> full(army.size());
  for (size_t i = 0; i < army.size(); ++i) full[i] = army[i] > 70;
  std::vector<uint8_t> in = disc(full, k, 0);  // (its wide areas: what a disc of k fits in)
  for (uint8_t& b : in) b = !b;
  *fields = disc(in, k, 1);
  drop(fields, k * 7);  // (a dot at a line's end, a ring's middle)
  const std::vector<uint8_t> by = disc(*fields, 2, 1);
  bands->resize(army.size());
  for (size_t i = 0; i < army.size(); ++i) (*bands)[i] = army[i] > 24 && !by[i];
}

// The original's own painted lines in its colour texture, one pixel wider all round (their soft edges), found once for these values. 255: a line
// on a plain plate. 128: one of many side by side (a vent, a tread), a mark or a speck: wiped only where a line is drawn along it. Never near a lamp or a marking's
// colour (the black between a hazard's yellow too). `side`: where the army's colour lies, the lines across it filled.
std::shared_ptr<const MapCommands::OldLines> MapCommands::OldLinesOf(const std::string& unit, float contrast, int width) {
  const auto had = oldLines_.find(unit);
  if (had != oldLines_.end() && had->second->contrast == contrast && had->second->width == width) return had->second;
  auto made = std::make_shared<OldLines>();
  made->contrast = contrast, made->width = width;
  render::ModelCache& models = picture_->world()->models;
  const render::Model* old = models.Unit(unit, true);
  const std::string file = old->ok ? models.OriginalTexture(old, false) : std::string();
  const std::optional<std::string> bytes = file.empty() ? std::nullopt : vfs_->ReadFile(file);
  render::DdsImage image;
  std::vector<uint8_t> rgba;
  std::string why;
  if (vfs_->Exists("/preview/" + unit + "/" + unit + "_lod0.scm")) {
    made->why = unit + " is remastered: its own textures are not the game's, wipe their lines where they are made";
    // [generate] its lamps, for made lines to keep off: the glow in its own pictures (_lab_spec's blue)
    const std::string from = "/preview/" + unit + "/", glow = from + (vfs_->Exists(from + "textures/" + unit + "_lab_spec.dds") ? "textures/" : "") + unit + "_lab_spec.dds";
    const std::optional<std::string> spec = vfs_->ReadFile(glow);
    if (spec && DdsPixels(*spec, 1024, &rgba, &made->w, &made->h)) {
      made->marks.resize(rgba.size() / 4);
      for (size_t i = 0; i < made->marks.size(); ++i) made->marks[i] = rgba[i * 4 + 2] > 60 ? 1 : 0;
      if (std::find(made->marks.begin(), made->marks.end(), 1) == made->marks.end()) made->marks.clear();
    }
  } else if (!bytes || !render::ParseDds(*bytes, &image, &why) || !render::DecodeRgba(image, 0, &rgba)) {
    made->why = "the game's own texture of " + unit + " (" + file + ") cannot be read" + (why.empty() ? "" : ": " + why);
  } else {
    made->w = image.width, made->h = image.height;
    const int reach = width > 0 ? std::clamp(width, 1, 8) : made->w >= 2048 ? 3 : 2;
    std::vector<uint8_t> lines = DarkLines(rgba, made->w, made->h, reach, contrast, 1);
    for (size_t i = 0; i < lines.size(); ++i) {  // (painted lines are grey: a coloured pixel is a lamp or a marking, and stays)
      const uint8_t* c = &rgba[i * 4];
      if (std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}) > 48) lines[i] = 0;
    }
    const int w = made->w, h = made->h;
    const size_t all = lines.size();
    render::DdsImage second;  // (glow in blue, the army's colour in alpha; a Seraphim's in its colour's)
    std::vector<uint8_t> shine;
    const std::string low = LowerOf(file);
    const size_t tail = low.rfind("_albedo.dds");
    const std::optional<std::string> more = tail == std::string::npos ? std::nullopt : vfs_->ReadFile(file.substr(0, tail) + "_SpecTeam.dds");
    std::string no;
    if (!more || !render::ParseDds(*more, &second, &no) || !render::DecodeRgba(second, 0, &shine)) shine.clear();
    auto shineAt = [&](size_t i, int channel) -> int {
      if (shine.empty()) return 0;
      const int x = static_cast<int>(i % static_cast<size_t>(w)) * second.width / w, y = static_cast<int>(i / static_cast<size_t>(w)) * second.height / h;
      return shine[(static_cast<size_t>(y) * static_cast<size_t>(second.width) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(channel)];
    };
    const bool inColor = !old->lods.empty() && old->lods[0].faction == 3;
    std::vector<uint8_t> bands, fields;  // (a Seraphim's: its lines by the army's colour; the grain of its metal stays)
    int band = 0;
    if (inColor) {
      std::vector<uint8_t> own(all);
      for (size_t i = 0; i < all; ++i) own[i] = rgba[i * 4 + 3];
      band = width > 0 ? std::clamp(width, 1, 6) : w >= 2048 ? 6 : w >= 1024 ? 4 : w >= 512 ? 3 : 2;
      BandsOf(own, w, h, band, &bands, &fields), lines = bands;
      const std::vector<float> near = Spread(std::vector<float>(bands.begin(), bands.end()), w, h, 2, true);  // (their faint glow, spilt a pixel or two over their sides)
      for (size_t i = 0; i < all; ++i) lines[i] = bands[i] || (near[i] > 0 && shineAt(i, 2) > 16 && !fields[i]);
    }
    std::vector<uint8_t> shines(all);
    for (size_t i = 0; i < all; ++i) shines[i] = shineAt(i, 2) > (inColor ? 60 : 8);
    if (inColor) {  // (its lines glow a little themselves: a lamp is an area)
      const std::vector<float> round = Crowd(shines, w, h, reach * 2);
      for (size_t i = 0; i < all; ++i) shines[i] = shines[i] && round[i] > 0.7f;
    }
    std::vector<float> lamp(all), army(all);
    std::vector<uint8_t> marked(all);
    for (size_t i = 0; i < all; ++i) {
      const uint8_t* c = &rgba[i * 4];
      const int most = std::max({c[0], c[1], c[2]}), least = std::min({c[0], c[1], c[2]});
      lamp[i] = shines[i] || most > 200 ? 1.0f : 0.0f;
      marked[i] = most - least > 48 && c[2] < most - 24;  // (yellow, red, orange; not the blue of steel)
      army[i] = (inColor ? c[3] : shineAt(i, 3)) > 24 ? 1.0f : 0.0f;
    }
    const std::vector<float> colour = Crowd(marked, w, h, reach);
    std::vector<float> marking(all);
    for (size_t i = 0; i < all; ++i) marking[i] = colour[i] > 0.2f ? 1.0f : 0.0f;
    lamp = Spread(lamp, w, h, reach + 2, true), marking = Spread(marking, w, h, reach * 3 + 1, true);
    for (size_t i = 0; i < all; ++i)
      if (lamp[i] > 0 || marking[i] > 0) lines[i] = 0;
    army = Spread(Spread(army, w, h, reach + 1, true), w, h, reach + 1, false);
    // what stands close together is a vent or a tread
    const int wide = reach * 4;
    const std::vector<float> crowd = Crowd(lines, w, h, wide);
    std::vector<float> vent(all);
    for (size_t i = 0; i < all; ++i) vent[i] = crowd[i] > kVentCrowd ? 1.0f : 0.0f;
    vent = Spread(vent, w, h, wide / 2, true);
    // what hangs together and is nowhere longer than a few line widths is a speck or a bolt; a short, thick, straight stroke a slot or a spoke
    std::vector<uint8_t> seen(all, 0);
    std::vector<size_t> part;
    for (size_t first = 0; first < all; ++first) {
      if (!lines[first] || seen[first]) continue;
      part.assign(1, first), seen[first] = 1;
      int x0 = w, x1 = 0, y0 = h, y1 = 0;
      double sx = 0, sy = 0, xx = 0, yy = 0, xy = 0;
      for (size_t k = 0; k < part.size(); ++k) {
        const int x = static_cast<int>(part[k] % static_cast<size_t>(w)), y = static_cast<int>(part[k] / static_cast<size_t>(w));
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        const double px = x - static_cast<int>(first % static_cast<size_t>(w)), py = y - static_cast<int>(first / static_cast<size_t>(w));
        sx += px, sy += py, xx += px * px, yy += py * py, xy += px * py;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) continue;
            const size_t to = static_cast<size_t>(y + dy) * static_cast<size_t>(w) + static_cast<size_t>(x + dx);
            if (lines[to] && !seen[to]) seen[to] = 1, part.push_back(to);
          }
      }
      // (the sides of the rectangle with the same spread as these pixels, and how much of it they fill: a bent or branching line fills little)
      const double n = static_cast<double>(part.size()), a = xx / n - sx * sx / n / n, c = yy / n - sy * sy / n / n, b = xy / n - sx * sy / n / n;
      const double middle = (a + c) / 2, off = std::sqrt((a - c) * (a - c) / 4 + b * b);
      const double along = std::sqrt(12 * std::max(middle + off, 1.0 / 12)), across = std::sqrt(12 * std::max(middle - off, 1.0 / 12));
      const bool slot = across >= 2.2 && along >= reach * 2 && along < across * 14 && n > along * across * 0.66;
      if (slot || std::max(x1 - x0, y1 - y0) + 1 < reach * 5)
        for (const size_t i : part) vent[i] = 1;
    }
    // what is three pixels thick stays whole where a good part of it stays (a vent's outer bars, with the thin panel lines that run into them)
    std::vector<uint8_t> thick(all, 0);
    for (int y = 1; y + 1 < h; ++y)
      for (int x = 1; x + 1 < w; ++x) {
        const size_t at = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
        bool full = true;
        for (int dy = -1; dy <= 1 && full; ++dy)
          for (int dx = -1; dx <= 1 && full; ++dx) full = lines[at + static_cast<size_t>(dy * w + dx)] != 0;
        for (int dy = -1; dy <= 1 && full; ++dy)
          for (int dx = -1; dx <= 1; ++dx) thick[at + static_cast<size_t>(dy * w + dx)] = 1;
      }
    const std::vector<float> stays = vent;
    struct Bar {
      double x, y, ux, uy, along, across;
      std::vector<size_t> pixels;
    };
    std::vector<Bar> bars;  // (the thick parts that are straight and slim)
    for (size_t first = 0; first < all; ++first) {
      if (thick[first] != 1) continue;
      part.assign(1, first), thick[first] = 2;
      int x0 = w, x1 = 0, y0 = h, y1 = 0;
      size_t kept = 0;
      double sx = 0, sy = 0, xx = 0, yy = 0, xy = 0;
      auto around = [&](size_t i, auto&& each) {
        const int x = static_cast<int>(i % static_cast<size_t>(w)), y = static_cast<int>(i / static_cast<size_t>(w));
        for (int b = std::max(y - 1, 0); b <= std::min(y + 1, h - 1); ++b)
          for (int a = std::max(x - 1, 0); a <= std::min(x + 1, w - 1); ++a) each(static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a));
      };
      for (size_t k = 0; k < part.size(); ++k) {
        const int x = static_cast<int>(part[k] % static_cast<size_t>(w)), y = static_cast<int>(part[k] / static_cast<size_t>(w));
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        kept += stays[part[k]] > 0;
        sx += x, sy += y, xx += double(x) * x, yy += double(y) * y, xy += double(x) * y;
        around(part[k], [&](size_t to) {
          if (thick[to] == 1) thick[to] = 2, part.push_back(to);
        });
      }
      const double n = static_cast<double>(part.size()), a = xx / n - sx * sx / n / n, c = yy / n - sy * sy / n / n, b = xy / n - sx * sy / n / n, turn = 0.5 * std::atan2(2 * b, a - c);
      const double middle = (a + c) / 2, off = std::sqrt((a - c) * (a - c) / 4 + b * b), along = std::sqrt(12 * std::max(middle + off, 1.0 / 12)), across = std::sqrt(12 * std::max(middle - off, 1.0 / 12));
      if (along >= reach * 3 && along < reach * 40 && across < along * 0.45) bars.push_back({sx / n, sy / n, std::cos(turn), std::sin(turn), along, across, part});
      if (kept * 10 < part.size() * 3 || std::max(x1 - x0, y1 - y0) + 1 >= reach * 20) continue;
      for (const size_t i : part)
        around(i, [&](size_t to) {
          if (lines[to]) vent[to] = 1;
        });
    }
    // four and more equal thick bars side by side (a track's ribs), also where thin lines join them
    for (const Bar& a : bars) {
      int mates = 0;
      for (const Bar& b : bars) {
        const double dx = b.x - a.x, dy = b.y - a.y, near = a.along * 2.2 + reach * 4;
        if (&a == &b || std::abs(dx) > near || std::abs(dy) > near || std::abs(a.ux * b.ux + a.uy * b.uy) < 0.96) continue;
        if (b.along < a.along * 0.75 || b.along > a.along * 1.34 || b.across < a.across * 0.6 || b.across > a.across * 1.67) continue;
        mates += std::abs(dx * a.ux + dy * a.uy) < a.along * 0.2;
      }
      if (mates < 3) continue;
      for (const size_t i : a.pixels) {
        const int x = static_cast<int>(i % static_cast<size_t>(w)), y = static_cast<int>(i / static_cast<size_t>(w));
        for (int d = std::max(y - 1, 0); d <= std::min(y + 1, h - 1); ++d)
          for (int e = std::max(x - 1, 0); e <= std::min(x + 1, w - 1); ++e)
            if (const size_t to = static_cast<size_t>(d) * static_cast<size_t>(w) + static_cast<size_t>(e); lines[to]) vent[to] = 1;
      }
    }
    if (inColor) std::fill(vent.begin(), vent.end(), 0.0f);
    else KeepSlats(lines, w, h, reach, &vent), WholeParts(lines, w, h, reach, &vent);
    std::vector<float> f(all);
    for (size_t i = 0; i < all; ++i) f[i] = !lines[i] ? 0.0f : vent[i] > 0 ? 1.0f : 2.0f;
    f = Spread(f, w, h, 1, true);
    made->mask.resize(all), made->side.resize(all);
    for (size_t i = 0; i < all; ++i) {
      made->mask[i] = lamp[i] > 0 || marking[i] > 0 ? 0 : f[i] > 1 ? 255 : f[i] > 0 ? 128 : 0;
      made->side[i] = (inColor ? fields[i] > 0 : army[i] > 0) ? 255 : 0;
    }
    // [generate] what a made line keeps off: the lamps, and what stays of the strokes where it stands out from its plate (not a circuit's grey on grey)
    std::vector<float> plain(all);
    for (size_t i = 0; i < all; ++i) plain[i] = (rgba[i * 4] * 0.299f + rgba[i * 4 + 1] * 0.587f + rgba[i * 4 + 2] * 0.114f) / 255;
    const std::vector<float> closed = Spread(Spread(plain, w, h, reach + 1, true), w, h, reach + 1, false);
    made->marks.resize(all);
    std::vector<float> pale(inColor ? all : 0);  // (glass, pale inlays and treads between a Seraphim's dark metal)
    if (inColor) {
      auto bright = [&](size_t i) { return std::max({rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]}); };
      std::array<size_t, 256> many{};
      for (size_t i = 0; i < all; ++i) ++many[bright(i)];
      int middle = 0;
      for (size_t n = many[0]; n * 2 < all && middle < 255;) n += many[static_cast<size_t>(++middle)];
      for (size_t i = 0; i < all; ++i) pale[i] = bright(i) > std::max(75, middle * 4) ? 1.0f : 0.0f;
    }
    if (inColor) pale = Spread(Spread(pale, w, h, reach * 5, true), w, h, reach * 4, false);
    for (size_t i = 0; i < all; ++i) made->marks[i] = ((inColor ? shines[i] > 0 : shineAt(i, 2) > 60) || (inColor && pale[i] > 0) || (lines[i] && vent[i] > 0 && closed[i] - plain[i] > 0.12f) || (inColor && fields[i])) ? 1 : 0;
    std::vector<uint8_t> met(all, 0);
    for (size_t first = 0; first < all; ++first) {  // (a speck is no mark)
      if (!made->marks[first] || met[first]) continue;
      part.assign(1, first), met[first] = 1;
      for (size_t k = 0; k < part.size(); ++k) {
        const int x = static_cast<int>(part[k] % static_cast<size_t>(w)), y = static_cast<int>(part[k] / static_cast<size_t>(w));
        for (int b = std::max(y - 1, 0); b <= std::min(y + 1, h - 1); ++b)
          for (int a = std::max(x - 1, 0); a <= std::min(x + 1, w - 1); ++a)
            if (const size_t to = static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a); made->marks[to] && !met[to]) met[to] = 1, part.push_back(to);
      }
      if (part.size() < static_cast<size_t>(reach * reach * 3))
        for (const size_t i : part) made->marks[i] = 0;
    }
    if (!old->lods.empty() && old->lods[0].faction == 1) {
      // the painted colour fields: the army's colour, light plates, dark works; a small one counts to what is round it
      std::vector<uint8_t>& field = made->field;
      field.resize(all);
      std::array<std::vector<float>, 3> share;
      for (uint8_t k = 0; k < 3; ++k) {
        std::vector<uint8_t> of(all);
        for (size_t i = 0; i < all; ++i) of[i] = (army[i] > 0 ? 2 : closed[i] > 0.28f ? 1 : 0) == k;
        share[k] = Crowd(of, w, h, reach);
      }
      for (size_t i = 0; i < all; ++i) field[i] = share[2][i] >= share[1][i] && share[2][i] >= share[0][i] ? 2 : share[1][i] >= share[0][i] ? 1 : 0;
      for (uint8_t k = 0; k < 3; ++k) {
        std::fill(met.begin(), met.end(), uint8_t(0));
        for (size_t first = 0; first < all; ++first) {
          if (field[first] != k || met[first]) continue;
          part.assign(1, first), met[first] = 1;
          std::array<size_t, 3> round{};
          for (size_t n = 0; n < part.size(); ++n) {
            const int x = static_cast<int>(part[n] % static_cast<size_t>(w)), y = static_cast<int>(part[n] / static_cast<size_t>(w));
            for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
              if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) continue;
              const size_t to = static_cast<size_t>(y + dy) * static_cast<size_t>(w) + static_cast<size_t>(x + dx);
              if (field[to] != k) ++round[field[to]];
              else if (!met[to]) met[to] = 1, part.push_back(to);
            }
          }
          if (part.size() >= static_cast<size_t>(reach * reach * 25)) continue;
          const uint8_t to = static_cast<uint8_t>(std::max_element(round.begin(), round.end()) - round.begin());
          if (round[to])
            for (const size_t i : part) field[i] = to;
        }
      }
    }
    made->reach = std::max(reach, band + 1);
  }
  oldLines_[unit] = made;
  return made;
}

bool MapCommands::DoLines(const std::string& name, const JsonValue& v) {
  if (name != "lines_trace" && name != "lines_import" && name != "paint_point" && name != "paint_join" && name != "lines_wipe") return false;
  render::ModelCache& models = picture_->world()->models;
  const std::string unit = LowerOf(v["unit"].StringOr(name == "lines_trace" ? (paintOpen_.empty() ? unitShown_ : paintOpen_) : paintOpen_));
  if (unit.empty() || !PlainId(unit) || !models.Unit(unit)->ok) return Failed("no unit is open: paint_open first"), true;
  const render::Model* own = models.Unit(unit);
  const float size = Length(own->boundsMax - own->boundsMin);  // (model units)
  std::string why;

  if (name == "lines_wipe") {
    UnitPaint paint = *PaintOf(unit);
    paint.wipe = std::clamp(static_cast<float>(v["strength"].NumberOr(1)), 0.0f, 1.0f);
    if (v["contrast"].kind == JsonValue::Number) paint.wipeContrast = std::clamp(static_cast<float>(v["contrast"].number), 0.005f, 1.0f);
    if (v["width"].kind == JsonValue::Number) paint.wipeWidth = std::clamp(static_cast<int>(v["width"].number), 0, 8);
    if (v["near"].kind == JsonValue::Number) paint.wipeNear = std::clamp(static_cast<int>(v["near"].number), 0, 32);
    if (v["where"].kind == JsonValue::String) {
      const std::string where = LowerOf(v["where"].text);
      if (where != "under" && where != "all") return Failed("where is under or all"), true;
      paint.wipeAll = where == "all";
    }
    size_t count = 0;
    const std::shared_ptr<const OldLines> old = OldLinesOf(unit, paint.wipeContrast, paint.wipeWidth);
    if (paint.wipe > 0) {
      if (old->mask.empty()) return Failed(old->why), true;
      count = static_cast<size_t>(std::count(old->mask.begin(), old->mask.end(), uint8_t(255)));
    }
    ChangePaint(unit, paint, YesOf(v["again"], false));
    return Done("{\"unit\":" + Quoted(unit) + ",\"wipe\":" + Num(paint.wipe) + ",\"contrast\":" + Num(paint.wipeContrast) + ",\"width\":" + std::to_string(paint.wipeWidth) + ",\"near\":" + std::to_string(paint.wipeNear) + ",\"where\":" + (paint.wipeAll ? "\"all\"" : "\"under\"") +
                ",\"line_pixels\":" + std::to_string(count) + (old->mask.empty() ? std::string() : ",\"picture\":[" + std::to_string(old->w) + "," + std::to_string(old->h) + "]") + "}"), true;
  }

  if (name == "lines_trace" || name == "lines_import") {
    // (the guide anew when its source or values are given or it is of another unit)
    const std::string from = LowerOf(v["from"].StringOr(v["file"].kind == JsonValue::String ? "file" : name == "lines_import" && trace_ && trace_->unit == unit ? "shown" : "original"));
    if (from != "original" && from != "file" && from != "shown") return Failed("from is original, file or shown"), true;
    std::shared_ptr<const Trace> made = trace_;
    if (from == "shown") {
      if (!trace_ || trace_->unit != unit) return Failed("no guide of " + unit + " is there: lines_trace first, or from original or file"), true;
    } else if (name == "lines_import" || v["show"].kind != JsonValue::Bool || v["show"].boolean) {
      const render::Model* old = models.Unit(unit, true);
      const auto was = old->ok ? models.ReadSurface(old) : nullptr;
      if (!was || was->corners.size() < 3) return Failed("the game's own model of " + unit + " cannot be read"), true;
      auto trace = std::make_shared<Trace>();
      trace->unit = unit, trace->round = size * own->scale;
      std::vector<uint8_t> mask;
      int w = 0, h = 0;
      const float least = static_cast<float>(v["least"].NumberOr(8));
      if (from == "original") {
        const std::string file = models.OriginalTexture(old, false);
        const std::optional<std::string> bytes = file.empty() ? std::nullopt : vfs_->ReadFile(file);
        render::DdsImage image;
        std::vector<uint8_t> rgba;
        if (!bytes || !render::ParseDds(*bytes, &image, &why) || !render::DecodeRgba(image, 0, &rgba))
          return Failed("the game's own texture of " + unit + " (" + file + ") cannot be read" + (why.empty() ? "" : ": " + why)), true;
        w = image.width, h = image.height;
        const int reach = std::clamp(static_cast<int>(v["width"].NumberOr(w >= 2048 ? 3 : 2)), 1, 8);
        mask = DarkLines(rgba, w, h, reach, static_cast<float>(v["contrast"].NumberOr(0.05)), static_cast<float>(v["darkest"].NumberOr(1)));
        trace->from = "original";
      } else {
        const std::string file = v["file"].StringOr("");
        std::ifstream in(file, std::ios::binary);
        if (file.empty() || !in) return Failed("the layout file " + (file.empty() ? std::string("(file)") : file) + " cannot be read"), true;
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        JsonValue layout;
        if (!render::ReadJson(text, &layout, &why)) return Failed(file + " is no JSON: " + why), true;
        std::vector<uint8_t> inside;
        if (!Cells(layout, LowerOf(v["v"].StringOr("up")) != "down", &w, &inside, &why)) return Failed(why), true;
        h = w;
        // (the lines: every pixel within `width` of a plate and in none; thinned, that is the middle between two plates, or round one)
        const int reach = std::clamp(static_cast<int>(v["width"].NumberOr(std::max(2.0, 6.0 * w / 2048))), 1, 32);
        std::vector<float> f(inside.begin(), inside.end());
        const std::vector<float> near = Spread(f, w, h, reach, true);
        mask.resize(inside.size());
        for (size_t i = 0; i < mask.size(); ++i) mask[i] = near[i] > 0.5f && !inside[i];
        trace->from = file;
      }
      trace->width = w, trace->height = h;
      for (const uint8_t m : mask) trace->pixels += m;
      Thin(&mask, w, h);
      const std::vector<Chain2> chains = Follow(mask, w, h, 4);
      const UvIndex index(*was, old->scale / std::max(own->scale, 1e-6f), w, h);
      Lift(chains, w, h, index, size * 1e-5f, least, trace.get());
      made = trace;
      if (name == "lines_trace") trace_ = made;
    }
    if (name == "lines_trace") {
      traceShown_ = YesOf(v["show"], true) && trace_ && trace_->unit == unit;
      if (!trace_ || trace_->unit != unit) return Done("{\"unit\":" + Quoted(unit) + ",\"shown\":false,\"lines\":0}"), true;
      if (const std::string save = v["save"].StringOr(""); !save.empty()) {  // (the lines as they lie on the model, for a study of them)
        std::ofstream out(save, std::ios::binary);
        if (!out) return Failed("cannot write " + save), true;
        out << "{\"unit\":" << Quoted(unit) << ",\"from\":" << Quoted(trace_->from) << ",\"round\":" << Num(trace_->round) << ",\"texel\":" << Num(trace_->texel)
            << ",\"picture\":[" << trace_->width << "," << trace_->height << "],\"lines\":[";
        for (size_t c = 0; c < trace_->chains.size(); ++c) {
          out << (c ? ",\n" : "\n") << "{\"closed\":" << (c < trace_->closed.size() && trace_->closed[c] ? "true" : "false") << ",\"at\":[";
          for (size_t i = 0; i < trace_->chains[c].size(); ++i) {
            const Vec3 p = trace_->chains[c][i], n = i < trace_->normals[c].size() ? trace_->normals[c][i] : Vec3{};
            out << (i ? "," : "") << "[" << Num(p.x) << "," << Num(p.y) << "," << Num(p.z) << "," << Num(n.x) << "," << Num(n.y) << "," << Num(n.z) << "]";
          }
          out << "]}";
        }
        out << "\n]}\n";
        if (!out) return Failed("cannot write " + save), true;
      }
      float length = 0;
      size_t points = 0;
      for (const std::vector<Vec3>& c : trace_->chains) {
        points += c.size();
        for (size_t i = 1; i < c.size(); ++i) length += Length(c[i] - c[i - 1]);
      }
      return Done("{\"unit\":" + Quoted(unit) + ",\"shown\":" + (traceShown_ ? "true" : "false") + ",\"from\":" + Quoted(trace_->from) + ",\"lines\":" + std::to_string(trace_->chains.size()) +
                  ",\"points\":" + std::to_string(points) + ",\"length\":" + Num(length * own->scale) + ",\"line_pixels\":" + std::to_string(trace_->pixels) + ",\"picture\":[" + std::to_string(trace_->width) +
                  "," + std::to_string(trace_->height) + "],\"texel\":" + Num(trace_->texel * own->scale) + "}"),
             true;
    }
    // lines_import: each chain a contour on a layer of its own
    if (paintOpen_ != unit) return Failed(unit + " is not open: paint_open first"), true;
    if (!ReadPaint(unit, &why)) return Failed(why), true;
    const auto surface = models.Surface(unit);
    if (!surface) return Failed("the model of " + unit + " cannot be painted on"), true;
    UnitPaint p = *PaintOf(unit);
    const std::string layerName = v["layer"].StringOr("Lines");
    auto layer = std::find_if(p.layers.begin(), p.layers.end(), [&](const PaintLayer& l) { return l.name == layerName; });
    if (YesOf(v["replace"], false) && layer != p.layers.end()) {
      const uint32_t id = layer->id;
      p.strokes.erase(std::remove_if(p.strokes.begin(), p.strokes.end(), [&](const UnitStroke& s) { return s.layer == id && s.origin == "import"; }), p.strokes.end());
    }
    if (layer == p.layers.end()) p.layers.push_back({p.next++, layerName}), layer = p.layers.end() - 1;
    JsonValue values;
    values.kind = JsonValue::Object;
    JsonValue kind;
    kind.kind = JsonValue::String, kind.text = "contour";
    values.members.push_back({"kind", kind});
    UnitStroke model;
    if (!NewStroke(values, unit, &model, &why)) return Failed(why), true;
    // (by the lines' own width: a layout's line as wide as its `width`, the original's a pixel and a half; each side raised half that)
    const float lineWidth = made->texel * own->scale * (made->from == "original" ? 1.5f : static_cast<float>(v["width"].NumberOr(std::max(2.0, 6.0 * made->width / 2048))));
    if (lineWidth > 0) model.size = lineWidth;
    if (v["gap"].kind == JsonValue::Number) model.size = static_cast<float>(v["gap"].number);
    const float raise = static_cast<float>(v["raise"].NumberOr(model.size * 0.5f));
    model.raise[0] = model.raise[1] = std::clamp(raise, 0.0f, 10.0f);
    model.origin = "import";
    model.layer = layer->id;
    const float off = size * 0.03f;  // (a guide place further than this from our model is not on it)
    size_t made2 = 0, points = 0, dropped = 0;
    std::vector<std::vector<PaintPoint>> lain(made->chains.size());
    std::vector<size_t> astray(made->chains.size(), 0);
    render::Jobs::Shared().Run(static_cast<int>(lain.size()), [&](int n) {
      const size_t k = static_cast<size_t>(n);
      for (size_t i = 0; i <= made->chains[k].size(); ++i) {
        if (i == made->chains[k].size() && !made->closed[k]) break;
        PaintPoint q;
        float uv[2];
        const Vec3 at = made->chains[k][i % made->chains[k].size()];
        if (!NearestOn(*surface, at, -1, &q, uv) || Length(q.at - at) > off) {
          ++astray[k];
          continue;
        }
        q.starts = lain[k].empty();
        lain[k].push_back(q);
      }
    });
    for (size_t k = 0; k < made->chains.size(); ++k) {
      UnitStroke s = model;
      s.points = std::move(lain[k]), dropped += astray[k];
      if (s.points.size() < 2) continue;
      if (p.strokes.size() >= 5000) return Failed("a unit has 5000 strokes at most: " + std::to_string(made2) + " made before that"), true;
      s.id = p.next++;
      p.strokes.push_back(std::move(s));
      ++made2, points += p.strokes.back().points.size();
    }
    if (!made2) return Failed("no line of " + std::string(from == "file" ? "that layout" : "the guide") + " lies on " + unit), true;
    ChangePaint(unit, std::move(p), false);
    return Done("{\"unit\":" + Quoted(unit) + ",\"layer\":" + std::to_string(model.layer) + ",\"strokes\":" + std::to_string(made2) + ",\"points\":" + std::to_string(points) +
                (dropped ? ",\"places_off_the_model\":" + std::to_string(dropped) : "") + ",\"gap\":" + Num(model.size) + ",\"raise\":" + Num(model.raise[0]) + "}"),
           true;
  }

  // paint_point, paint_join
  if (paintOpen_ != unit) return Failed(unit + " is not open: paint_open first"), true;
  if (!ReadPaint(unit, &why)) return Failed(why), true;
  const auto surface = models.Surface(unit);
  if (!surface) return Failed("the model of " + unit + " cannot be painted on"), true;
  UnitPaint p = *PaintOf(unit);
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  auto s = std::find_if(p.strokes.begin(), p.strokes.end(), [id](const UnitStroke& k) { return k.id == id; });
  if (!id || s == p.strokes.end()) return Failed("there is no stroke " + std::to_string(id) + "; paint_list gives them"), true;
  if (s->Over() || s->points.empty()) return Failed("stroke " + std::to_string(id) + " has no places of its own to change"), true;
  const bool again = YesOf(v["again"], false);
  s->set = 0;  // [generate] (one's own now)
  const float together = std::max(size * 1e-4f, 1e-6f);

  if (name == "paint_join") {
    const uint32_t with = static_cast<uint32_t>(v["with"].NumberOr(0));
    auto o = std::find_if(p.strokes.begin(), p.strokes.end(), [with](const UnitStroke& k) { return k.id == with; });
    if (!with || with == id || o == p.strokes.end()) return Failed("with: another stroke's id"), true;
    if (o->kind != s->kind || s->Area() || !s->more.empty() || !o->more.empty()) return Failed("only two lines, or two contours, each on one face, are joined"), true;
    std::vector<PaintPoint> a = s->points, b = o->points;
    const float d[4] = {Length(a.back().at - b.front().at), Length(a.back().at - b.back().at), Length(a.front().at - b.back().at), Length(a.front().at - b.front().at)};
    const int k = static_cast<int>(std::min_element(d, d + 4) - d);
    if (k == 1 || k == 3) std::reverse(b.begin(), b.end());
    if (k >= 2) std::swap(a, b);  // (b's end meets a's start: b first)
    if (Length(a.back().at - b.front().at) < together) b.erase(b.begin());
    for (PaintPoint& q : b) q.starts = false;
    a.insert(a.end(), b.begin(), b.end());
    a.front().starts = true;
    s->points = std::move(a);
    s->ran = 0;
    p.strokes.erase(o);
    s = std::find_if(p.strokes.begin(), p.strokes.end(), [id](const UnitStroke& k) { return k.id == id; });
    ChangePaint(unit, std::move(p), again);
    return Done("{\"id\":" + std::to_string(id) + ",\"points\":" + std::to_string(PaintOf(unit)->Stroke(id)->points.size()) + ",\"gone\":" + std::to_string(with) + "}"), true;
  }

  // paint_point
  const std::string what = LowerOf(v["do"].StringOr("move"));
  if (what != "move" && what != "insert" && what != "remove" && what != "split") return Failed("do is move, insert, remove or split"), true;
  const int count = static_cast<int>(s->points.size());
  const int at = static_cast<int>(v["point"].NumberOr(0));
  if (at < (what == "insert" ? 0 : 1) || at > count) return Failed("point is 1 to " + std::to_string(count) + (what == "insert" ? " (0: before the first)" : "")), true;
  const size_t i = static_cast<size_t>(at - 1);
  if (what == "remove") {
    if (s->points.size() <= (s->Area() ? 3u : 2u)) return Failed("too few places would be left: paint_remove takes the stroke away"), true;
    const bool starts = s->points[i].starts;
    s->points.erase(s->points.begin() + static_cast<ptrdiff_t>(i));
    if (starts && i < s->points.size()) s->points[i].starts = true;
    s->ran = 0;
    ChangePaint(unit, std::move(p), again);
    return Done("{\"id\":" + std::to_string(id) + ",\"points\":" + std::to_string(count - 1) + "}"), true;
  }
  if (what == "split") {
    if (s->Area() || !s->more.empty() || i == 0 || static_cast<int>(i) + 1 >= count) return Failed("a line or contour on one face is split at a place between its first and last"), true;
    UnitStroke tail = *s;
    tail.points.assign(s->points.begin() + static_cast<ptrdiff_t>(i), s->points.end());
    tail.points.front().starts = true;
    tail.id = p.next++;
    tail.ran = 0;
    s->points.resize(i + 1);
    s->ran = 0;
    const uint32_t made = tail.id;
    p.strokes.insert(s + 1, std::move(tail));
    ChangePaint(unit, std::move(p), again);
    return Done("{\"id\":" + std::to_string(id) + ",\"new\":" + std::to_string(made) + "}"), true;
  }
  // (move, insert: the new place, from places or a pixel)
  PaintPoint q;
  if (!v["places"].items.empty()) {
    const JsonValue& t = v["places"].items[0];
    if (t.items.size() < 3 || !PlaceOn(*surface, {static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number), static_cast<float>(t.items[2].number)}, "nearest", &q))
      return Failed("nothing of " + unit + " is at that place"), true;
  } else {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    const JsonValue& window = v["window"];
    const bool ownView = window.items.size() == 3;
    if (v["pixels"].items.empty() || v["pixels"].items[0].items.size() < 2) return Failed("places: [[x, y, z]] on the model, or pixels: [[x, y]] are needed"), true;
    if (!ownView && which >= shots_.size()) return Failed("there is no such picture: view_shot first"), true;
    const float across = ownView ? static_cast<float>(window.items[0].number) : static_cast<float>(shotWidth_), down = ownView ? static_cast<float>(window.items[1].number) : static_cast<float>(shotHeight_);
    std::vector<PaintPoint> one;
    if (!PaintPath(ownView ? camera : shots_[which].camera, {{static_cast<float>(v["pixels"].items[0].items[0].number), static_cast<float>(v["pixels"].items[0].items[1].number)}}, across, down, unit, s->kind, &one, &why))
      return Failed(why), true;
    q = one.front();
  }
  // (an end moved snaps as a drawn one's does, the other lines' joints with it kept)
  const bool end = s->Lined() && what == "move" && (i == 0 || static_cast<int>(i) + 1 == count);
  if (s->Lined() && LowerOf(v["snap_to"].StringOr("all")) != "none") {
    Snaps snaps = SnapsOf(p, *own, id);
    snaps.reach = SnapReach(v, camera, v["window"].items.size() == 3 ? static_cast<float>(v["window"].items[1].number) : v["pixels"].items.empty() ? 0.0f : static_cast<float>(shotHeight_), unit);
    if (traceShown_ && trace_ && trace_->unit == unit) snaps.guide = trace_.get();
    Vec3 to = q.at;
    int kind = 0;
    if (!end) snaps.runs.clear();  // (a place inside a line goes onto the guide only)
    if (SnapEnd(snaps, &to, &kind)) {
      PaintPoint put;
      float uv[2];
      if (NearestOn(*surface, to, -1, &put, uv)) q = put;
    }
  }
  if (what == "insert") {
    q.starts = false;
    const size_t to = static_cast<size_t>(at);  // (after point `at`; 0: first)
    if (to == 0) s->points.front().starts = false, q.starts = true;
    s->points.insert(s->points.begin() + static_cast<ptrdiff_t>(to), q);
    s->ran = 0;
    ChangePaint(unit, std::move(p), again);
    return Done("{\"id\":" + std::to_string(id) + ",\"point\":" + std::to_string(to + 1) + ",\"points\":" + std::to_string(count + 1) + "}"), true;
  }
  // move: the lines whose end lay at the old place go with it; those whose end lay on a piece next to it stay on that piece
  const Vec3 old = s->points[i].at;
  const Vec3 before = i > 0 ? s->points[i - 1].at : old, after = static_cast<int>(i) + 1 < count ? s->points[i + 1].at : old;
  q.starts = s->points[i].starts;
  s->points[i] = q;
  s->ran = 0;
  int kept = 0;
  if (s->Lined())
    for (UnitStroke& o : p.strokes) {
      if (o.id == id || !o.Lined() || !o.more.empty()) continue;
      for (PaintPoint* e : {&o.points.front(), &o.points.back()}) {
        Vec3 to;
        bool moved = false;
        if (Length(e->at - old) < together) to = q.at, moved = true;
        else
          for (int side = 0; side < 2 && !moved; ++side) {
            const Vec3 from = side ? after : before;
            if (Length(from - old) < together) continue;
            const Vec3 ab = old - from;
            const float t = std::clamp(Dot(e->at - from, ab) / std::max(Dot(ab, ab), 1e-20f), 0.0f, 1.0f);
            if (t > 0.001f && t < 0.999f && Length(from + ab * t - e->at) < together) to = from + (q.at - from) * t, moved = true;
          }
        if (!moved) continue;
        PaintPoint put;
        float uv[2];
        if (NearestOn(*surface, to, -1, &put, uv)) put.starts = e->starts, *e = put, o.ran = 0, ++kept;
      }
    }
  ChangePaint(unit, std::move(p), again);
  return Done("{\"id\":" + std::to_string(id) + ",\"point\":" + std::to_string(at) + ",\"place\":" + Tri(q.at) + (kept ? ",\"joints_kept\":" + std::to_string(kept) : "") + "}"), true;
}

}  // namespace maptool
