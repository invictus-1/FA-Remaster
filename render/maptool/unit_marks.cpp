// (unit_marks.h; the worn stencil after visuals' hull number on the Fatboy: pale paint, a gap through the middle of the letters)
#include "unit_marks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "unit_paint.h"

namespace maptool {

namespace {

// The letters on a grid 4 wide and 6 high, y up: each a list of lines, a line a list of x, y.
struct Glyph {
  char c;
  std::vector<std::vector<float>> lines;
};
const std::vector<Glyph> kGlyphs = {
    {'A', {{0, 0, 0, 5, 1, 6, 3, 6, 4, 5, 4, 0}, {0, 3, 4, 3}}},
    {'B', {{0, 0, 0, 6, 3, 6, 4, 5, 4, 4, 3, 3, 0, 3}, {3, 3, 4, 2, 4, 1, 3, 0, 0, 0}}},
    {'C', {{4, 5, 3, 6, 1, 6, 0, 5, 0, 1, 1, 0, 3, 0, 4, 1}}},
    {'D', {{0, 0, 0, 6, 3, 6, 4, 5, 4, 1, 3, 0, 0, 0}}},
    {'E', {{4, 6, 0, 6, 0, 0, 4, 0}, {0, 3, 3, 3}}},
    {'F', {{4, 6, 0, 6, 0, 0}, {0, 3, 3, 3}}},
    {'G', {{4, 5, 3, 6, 1, 6, 0, 5, 0, 1, 1, 0, 3, 0, 4, 1, 4, 3, 2, 3}}},
    {'H', {{0, 0, 0, 6}, {4, 0, 4, 6}, {0, 3, 4, 3}}},
    {'I', {{2, 0, 2, 6}, {1, 6, 3, 6}, {1, 0, 3, 0}}},
    {'J', {{4, 6, 4, 1, 3, 0, 1, 0, 0, 1}}},
    {'K', {{0, 0, 0, 6}, {4, 6, 0, 2}, {1.3f, 3.3f, 4, 0}}},
    {'L', {{0, 6, 0, 0, 4, 0}}},
    {'M', {{0, 0, 0, 6, 2, 3, 4, 6, 4, 0}}},
    {'N', {{0, 0, 0, 6, 4, 0, 4, 6}}},
    {'O', {{1, 0, 0, 1, 0, 5, 1, 6, 3, 6, 4, 5, 4, 1, 3, 0, 1, 0}}},
    {'P', {{0, 0, 0, 6, 3, 6, 4, 5, 4, 4, 3, 3, 0, 3}}},
    {'Q', {{1, 0, 0, 1, 0, 5, 1, 6, 3, 6, 4, 5, 4, 1, 3, 0, 1, 0}, {2.5f, 1.5f, 4, -0.2f}}},
    {'R', {{0, 0, 0, 6, 3, 6, 4, 5, 4, 4, 3, 3, 0, 3}, {2, 3, 4, 0}}},
    {'S', {{4, 5, 3, 6, 1, 6, 0, 5, 0, 4, 1, 3, 3, 3, 4, 2, 4, 1, 3, 0, 1, 0, 0, 1}}},
    {'T', {{0, 6, 4, 6}, {2, 6, 2, 0}}},
    {'U', {{0, 6, 0, 1, 1, 0, 3, 0, 4, 1, 4, 6}}},
    {'V', {{0, 6, 2, 0, 4, 6}}},
    {'W', {{0, 6, 1, 0, 2, 4, 3, 0, 4, 6}}},
    {'X', {{0, 6, 4, 0}, {0, 0, 4, 6}}},
    {'Y', {{0, 6, 2, 3, 4, 6}, {2, 3, 2, 0}}},
    {'Z', {{0, 6, 4, 6, 0, 0, 4, 0}}},
    {'0', {{1, 0, 0, 1, 0, 5, 1, 6, 3, 6, 4, 5, 4, 1, 3, 0, 1, 0}}},
    {'1', {{1, 5, 2, 6, 2, 0}, {1, 0, 3, 0}}},
    {'2', {{0, 5, 1, 6, 3, 6, 4, 5, 4, 4, 0, 0, 4, 0}}},
    {'3', {{0, 5, 1, 6, 3, 6, 4, 5, 4, 4, 3, 3, 1.5f, 3}, {3, 3, 4, 2, 4, 1, 3, 0, 1, 0, 0, 1}}},
    {'4', {{3, 0, 3, 6, 0, 2, 4, 2}}},
    {'5', {{4, 6, 0, 6, 0, 3.5f, 3, 3.5f, 4, 2.5f, 4, 1, 3, 0, 0, 0}}},
    {'6', {{4, 5, 3, 6, 1, 6, 0, 5, 0, 1, 1, 0, 3, 0, 4, 1, 4, 2, 3, 3, 0, 3}}},
    {'7', {{0, 6, 4, 6, 1.5f, 0}}},
    {'8', {{1, 3, 0, 4, 0, 5, 1, 6, 3, 6, 4, 5, 4, 4, 3, 3, 1, 3, 0, 2, 0, 1, 1, 0, 3, 0, 4, 1, 4, 2, 3, 3}}},
    {'9', {{4, 3, 1, 3, 0, 4, 0, 5, 1, 6, 3, 6, 4, 5, 4, 1, 3, 0, 1, 0, 0, 1}}},
    {'-', {{1, 3, 3, 3}}},
    {'.', {{2, 0.3f, 2, 0.31f}}},
    {'/', {{0, 0, 4, 6}}},
    {' ', {}},
};
constexpr float kAdvance = 5.6f, kHalf = 0.5f;  // from letter to letter; a line's half width (grid units)

struct Segment {
  float ax, ay, bx, by;
  bool cut;  // it goes through the middle: the stencil's gap there
};
const std::array<std::vector<Segment>, 128>& Segments() {
  static const std::array<std::vector<Segment>, 128> all = [] {
    std::array<std::vector<Segment>, 128> out;
    for (const Glyph& g : kGlyphs)
      for (const auto& line : g.lines)
        for (size_t i = 2; i + 1 < line.size(); i += 2) {
          const float ay = line[i - 1], by = line[i + 1];
          out[static_cast<size_t>(g.c)].push_back({line[i - 2], ay, line[i], by, std::min(ay, by) < 2.4f && std::max(ay, by) > 3.6f});
        }
    return out;
  }();
  return all;
}

float Hash(int x, int y, uint32_t seed) {
  uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(y) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
  h = (h ^ h >> 15) * 0x2C1B3C6Du, h = (h ^ h >> 12) * 0x297A2D39u, h ^= h >> 15;
  return static_cast<float>(h & 0xFFFF) / 65536;
}
float Noise(float x, float y, uint32_t seed) {
  const float fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy, su = u * u * (3 - 2 * u), sv = v * v * (3 - 2 * v);
  const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
  const float a = Hash(ix, iy, seed), b = Hash(ix + 1, iy, seed), c = Hash(ix, iy + 1, seed), d = Hash(ix + 1, iy + 1, seed);
  return a + (b - a) * su + (c - a) * sv + (a - b - c + d) * su * sv;
}

// How much of the paint is left: chips where it is worn, more of them near its edges (`inside`: how far in, model units), specks, a fade.
float Left(const UnitStroke& s, float x, float y, float inside, float grain) {
  if (s.wear <= 0) return 0.95f;
  const float gx = x / grain, gy = y / grain;
  const float big = 0.5f * Noise(gx, gy, 11) + 0.3f * Noise(gx * 2.1f + 5, gy * 2.1f, 12) + 0.2f * Noise(gx * 4.3f, gy * 4.3f + 7, 13);
  const float near = std::clamp(1 - inside / (grain * 1.2f), 0.0f, 1.0f);
  const float chip = std::clamp((big + near * 0.25f * s.wear - (1 - 0.55f * s.wear)) / 0.035f, 0.0f, 1.0f);
  const float speck = std::clamp((Noise(gx * 3.7f + 9, gy * 3.7f + 3, 14) - (1 - 0.16f * s.wear)) / 0.03f, 0.0f, 1.0f);
  const float fade = 1 - 0.35f * s.wear * Noise(gx * 0.27f, gy * 0.27f + 2, 15);
  return 0.95f * (1 - std::max(chip, speck)) * fade;
}

}  // namespace

float MarkTextWidth(const std::string& text) { return text.empty() ? 0 : (static_cast<float>(text.size()) * kAdvance - (kAdvance - 4)) / 6; }

bool MarkTextOk(const std::string& text, std::string* why) {
  for (const char c : text) {
    const char u = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
    if (u > 0 && std::any_of(kGlyphs.begin(), kGlyphs.end(), [u](const Glyph& g) { return g.c == u; })) continue;
    return *why = std::string("a mark cannot write ") + (c > 32 && c < 127 ? std::string(1, c) : "that letter") + ": A to Z, 0 to 9, space, - . / only", false;
  }
  return true;
}

bool MarkShapeOk(const std::string& shape) { return shape == "text" || shape == "stripes" || shape == "chevrons" || shape == "band" || shape == "arrow" || shape == "ring"; }

MarkInk MarkAt(const UnitStroke& s, float x, float y, float grain) {
  MarkInk out;
  const float w = s.size * 0.5f, h = s.height * 0.5f, box = std::min(w - std::fabs(x), h - std::fabs(y));
  if (box < 0) return out;
  const int bands = std::max(s.stripes, 1);
  float inside = -1;  // how far in from the paint's edge; below 0: no paint here
  if (s.shape == "text") {
    const float unit = s.height / 6, gx = (x + w) / unit, gy = (y + h) / unit;
    const int at = static_cast<int>(std::floor(gx / kAdvance));
    if (at < 0 || at >= static_cast<int>(s.text.size())) return out;
    const char c = s.text[static_cast<size_t>(at)];
    const float lx = gx - static_cast<float>(at) * kAdvance;
    float d = 1e9f;
    for (const Segment& g : Segments()[static_cast<size_t>(c >= 'a' && c <= 'z' ? c - 32 : c) & 127]) {
      if (s.stencil && g.cut && std::fabs(gy - 3) < 0.24f) continue;
      const float ex = g.bx - g.ax, ey = g.by - g.ay, t = std::clamp(((lx - g.ax) * ex + (gy - g.ay) * ey) / std::max(ex * ex + ey * ey, 1e-9f), 0.0f, 1.0f);
      d = std::min(d, std::hypot(lx - g.ax - ex * t, gy - g.ay - ey * t));
    }
    inside = (kHalf - d) * unit;
  } else if (s.shape == "band") {
    inside = box;
  } else if (s.shape == "stripes" || s.shape == "chevrons") {  // (half the bands in the second colour, or none)
    const float period = s.shape == "stripes" ? (s.size + s.height) / static_cast<float>(bands) : s.size / static_cast<float>(bands);
    const float along = s.shape == "stripes" ? x + y + w + h : x + w - std::fabs(y) * 0.8f + s.height;
    const float phase = along / period - std::floor(along / period);
    out.second = phase >= 0.5f;
    if (out.second && s.color2[0] < 0) return out;
    inside = std::min(box, out.second ? std::min(phase - 0.5f, 1 - phase) * period * 0.7071f : std::min(phase, 0.5f - phase) * period * 0.7071f);
  } else if (s.shape == "arrow") {
    const float head = std::min(s.height * 0.9f, s.size * 0.45f), shaft = h * 0.36f;
    const float body = std::min({shaft - std::fabs(y), x + w, w - head * 0.5f - x});
    const float tip = x >= w - head ? std::min(((w - x) / head * h - std::fabs(y)) * head / std::hypot(head, h), x - (w - head)) : -1;
    inside = std::max(body, tip);
  } else if (s.shape == "ring") {
    const float r = std::min(w, h), at = std::hypot(x, y);
    if (at <= r && at >= r * 0.62f) inside = std::min(r - at, at - r * 0.62f);
    else if (at < r * 0.42f && s.color2[0] >= 0) inside = r * 0.42f - at, out.second = true;
  }
  if (inside <= 0) return out;
  out.cover = std::min(inside / std::max(grain * 0.08f, 1e-9f), 1.0f) * Left(s, x, y, inside, grain);
  return out;
}

}  // namespace maptool
