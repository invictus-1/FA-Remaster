// (rock_maker.h)
#include "rock_maker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <queue>

#include "../dds.h"
#include "../jobs.h"
#include "../linalg.h"
#include "../models.h"
#include "draw/bc7.h"

namespace maptool {

using render::Clamp;
using render::Cross;
using render::Dot;
using render::Length;
using render::Normalize;
using render::Vec3;

const std::vector<RockKind>& RockKinds() {
  auto values = [](const char* kind, float width, float height, float roughness, float cracks, float flat) {
    RockValues v;
    v.kind = kind, v.width = width, v.height = height, v.roughness = roughness, v.cracks = cracks, v.flat = flat;
    return v;
  };
  static const std::vector<RockKind> kinds = {
      {"boulder", "a round, cut block", values("boulder", 2, 1.4f, 0.5f, 0.3f, 0.15f)},
      {"slab", "a wide, low plate in layers", values("slab", 3.5f, 0.7f, 0.4f, 0.4f, 0.7f)},
      {"spire", "a leaning tooth with a lower shoulder", values("spire", 3.6f, 6, 0.5f, 0.3f, 0.1f)},
      {"cliff", "a piece of a rock wall, long and shallow; several overlap to a cliff", values("cliff", 10, 4.5f, 0.5f, 0.25f, 0.3f)},
      {"outcrop", "tilted layers that come out of the ground", values("outcrop", 6, 1.8f, 0.45f, 0.35f, 0.4f)},
      {"group", "a large rock with smaller ones round it", values("group", 4.5f, 1.8f, 0.5f, 0.3f, 0.15f)},
      {"pebbles", "a group of small stones", values("pebbles", 1.6f, 0.22f, 0.35f, 0.1f, 0.1f)},
      {"scree", "a fan of broken stones for the foot of a cliff", values("scree", 8, 1.2f, 0.4f, 0.2f, 0.1f)},
      {"columns", "basalt: six-sided columns side by side", values("columns", 6, 3, 0.2f, 0.1f, 0.4f)},
      {"crystal", "shards that lean out from one foot", values("crystal", 3, 2.6f, 0.05f, 0.1f, 0)},
  };
  return kinds;
}

const RockKind* FindRockKind(const std::string& name) {
  for (const RockKind& k : RockKinds())
    if (name == k.name) return &k;
  return nullptr;
}

namespace {

constexpr float kPi = 3.14159265f;

uint32_t Hash(uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
  uint32_t h = a * 0x9E3779B1u ^ (b * 0x85EBCA77u + 0x165667B1u);
  h = (h ^ (h >> 15)) * 0xC2B2AE3Du ^ c * 0x27D4EB2Fu;
  h = (h ^ (h >> 13)) * 0x9E3779B1u ^ d * 0x165667B1u;
  h = (h ^ (h >> 16)) * 0x85EBCA6Bu;
  h = (h ^ (h >> 13)) * 0xC2B2AE35u;
  return h ^ (h >> 16);
}
float Unit(uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }

struct Random {
  uint32_t seed, n = 0;
  float operator()(float lo = 0, float hi = 1) { return lo + (hi - lo) * Unit(Hash(seed, ++n, 77)); }
};

float Smooth(float lo, float hi, float v) {
  const float t = Clamp((v - lo) / (hi - lo), 0, 1);
  return t * t * (3 - 2 * t);
}

// Gradient noise, about -1..1.
float Noise(Vec3 p, uint32_t seed) {
  const float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
  const int x = static_cast<int>(fx), y = static_cast<int>(fy), z = static_cast<int>(fz);
  p.x -= fx, p.y -= fy, p.z -= fz;
  auto fade = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
  const float u = fade(p.x), v = fade(p.y), w = fade(p.z);
  auto corner = [&](int i, int j, int k) {
    const uint32_t h = Hash(static_cast<uint32_t>(x + i), static_cast<uint32_t>(y + j), static_cast<uint32_t>(z + k), seed) & 15;
    const float dx = p.x - static_cast<float>(i), dy = p.y - static_cast<float>(j), dz = p.z - static_cast<float>(k);
    const float a = h < 8 ? dx : dy, b = h < 4 ? dy : (h == 12 || h == 14 ? dx : dz);
    return ((h & 1) ? -a : a) + ((h & 2) ? -b : b);
  };
  auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  return mix(mix(mix(corner(0, 0, 0), corner(1, 0, 0), u), mix(corner(0, 1, 0), corner(1, 1, 0), u), v),
             mix(mix(corner(0, 0, 1), corner(1, 0, 1), u), mix(corner(0, 1, 1), corner(1, 1, 1), u), v), w);
}
float Fbm(Vec3 p, uint32_t seed, int octaves, float keep = 0.5f) {
  float sum = 0, a = 1;
  for (int i = 0; i < octaves; ++i, a *= keep, p = p * 2.03f + Vec3{17.1f, 3.7f, 9.2f}) sum += a * Noise(p, seed + static_cast<uint32_t>(i));
  return sum;
}
// How far a place is from the nearest wall between two cells (0 on it), in cells. `cell`: its own cell's number.
float CellWall(Vec3 p, uint32_t seed, uint32_t* cell = nullptr) {
  const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y)), z = static_cast<int>(std::floor(p.z));
  float first = 9, second = 9;
  for (int k = -1; k <= 1; ++k)
    for (int j = -1; j <= 1; ++j)
      for (int i = -1; i <= 1; ++i) {
        const uint32_t h = Hash(static_cast<uint32_t>(x + i), static_cast<uint32_t>(y + j), static_cast<uint32_t>(z + k), seed);
        const Vec3 at{static_cast<float>(x + i) + 0.15f + 0.7f * Unit(h), static_cast<float>(y + j) + 0.15f + 0.7f * Unit(Hash(h, 1)), static_cast<float>(z + k) + 0.15f + 0.7f * Unit(Hash(h, 2))};
        const Vec3 d = at - p;
        const float l = Dot(d, d);
        if (l < first) {
          second = first, first = l;
          if (cell) *cell = h;
        } else if (l < second) {
          second = l;
        }
      }
  return std::sqrt(second) - std::sqrt(first);
}

// ---- one stone's shape

struct Stone {
  struct Cut {
    Vec3 n;
    float d;
  };
  std::vector<Cut> cuts;  // of the ball of radius 1
  float edge = 30;        // how sharp the cuts meet
  Vec3 half{1, 1, 1};     // its half sizes, world units
  Vec3 centre;            // its middle, the ground at 0
  Vec3 ways[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // where its own x, y and z point
  Vec3 fit{1, 1, 1};                                  // the whole rock's sizes put right (FitAll)
  uint32_t seed = 1;
  float rough = 0.5f, cracks = 0.3f;
  float layers = 0, layerDepth = 0;  // world units: a layer's height, how far one stands back
  Vec3 layerUp{0, 1, 0};
  uint32_t layerSeed = 0;  // (not 0: the same for stones whose layers run on from one to the next)
  float layerFrom = 0;     // where its middle lies in them, world units
  float crackSize = 1;           // world units between two cracks
  float crackTall = 1;           // a block between cracks is so many times as tall as wide
  float blocks = 0;              // world units: how far a block stands out or back
  float texture[3] = {0, 0, 1};  // its cell of the texture: left, top, side
  bool twin = false;             // another has its shape and its cell
  bool small = false;            // left out of the last level
  int grid = 36;                 // how fine its mesh begins
  float share = 1;               // of the rock's triangles
  float Size() const { return std::cbrt(half.x * half.y * half.z); }
  Vec3 Turned(Vec3 p) const {
    return ways[0] * p.x + ways[1] * p.y + ways[2] * p.z;
  }
  // `turn` round the upright, then the top leaned by `over` toward the direction `toward`
  void Stand(float turn, float over = 0, float toward = 0) {
    const Vec3 axis{std::sin(toward), 0, -std::cos(toward)};  // (turned round: the upright goes toward (cos, sin))
    const float c = std::cos(over), s = std::sin(over);
    const Vec3 flat[3] = {{std::cos(turn), 0, -std::sin(turn)}, {0, 1, 0}, {std::sin(turn), 0, std::cos(turn)}};
    for (int i = 0; i < 3; ++i) ways[i] = flat[i] * c + Cross(axis, flat[i]) * s + axis * (Dot(axis, flat[i]) * (1 - c));
  }
  // about the way its surface looks along a direction
  Vec3 Out(Vec3 dir) const { return Normalize(Vec3{dir.x / half.x, dir.y / half.y, dir.z / half.z}); }
};

struct Place {
  Vec3 at;          // world units, the ground at 0
  float crack = 0;  // how deep in a crack, 0..1
  float edge = 0;   // how near where two cuts meet, 0..1
  float ledge = 0;  // how far back its layer stands, 0..1
};

// The stone's surface along a direction. `fine`: with what only the textures show.
Place Surface(const Stone& s, Vec3 dir, bool fine) {
  // the ball, cut: a soft minimum over the cuts' distances
  float nearest = 1, next = 1.3f;
  for (const Stone::Cut& c : s.cuts)
    if (const float along = Dot(c.n, dir); along >= 0.05f) {
      const float r = c.d / along;
      if (r < nearest) next = nearest, nearest = r;
      else if (r < next) next = r;
    }
  float sum = std::exp(-s.edge * (1 - nearest));  // (told from the nearest: a sharp stone's numbers would be too small else)
  for (const Stone::Cut& c : s.cuts)
    if (const float along = Dot(c.n, dir); along >= 0.05f && c.d < 1.7f * along) sum += std::exp(-s.edge * (c.d / along - nearest));
  const float r = nearest - std::log(sum) / s.edge;
  Place p;
  p.edge = 1 - Smooth(0, 0.07f, next - nearest);
  Vec3 at{dir.x * r * s.half.x, dir.y * r * s.half.y, dir.z * r * s.half.z};
  const Vec3 out = s.Out(dir);
  const float size = s.Size();
  const Vec3 q = at * (1 / size);  // (the stone's own measure: a large one is as rough as a small one)
  float move = s.rough * 0.16f * Fbm(q * 1.1f, s.seed + 10, 3);
  // furrows worn by weather: only inward, so the outline keeps its cuts
  const float ridge = 1 - std::fabs(Fbm(q * 2.1f + Vec3{5, 1, 3}, s.seed + 20, fine ? 5 : 3, 0.55f));
  move -= s.rough * 0.09f * ridge * ridge;
  if (fine) move += s.rough * 0.035f * Fbm(q * 7.0f, s.seed + 30, 5, 0.6f);
  move *= size;
  if (s.layers > 0) {  // ledges: each layer stands back by its own lot
    const Vec3 bent = at + s.layerUp * (0.45f * s.layers * Fbm(q * 0.9f, s.seed + 40, 2));
    const float h = (Dot(bent, s.layerUp) + s.layerFrom) / s.layers + 100;
    const int n = static_cast<int>(std::floor(h));
    auto lot = [&](int k) { return Unit(Hash(static_cast<uint32_t>(k), s.layerSeed ? s.layerSeed : s.seed, 5)); };
    const float back = lot(n) + (lot(n + 1) - lot(n)) * Smooth(0.78f, 0.97f, h - static_cast<float>(n));
    const float side = Smooth(0.15f, 0.6f, 1 - std::fabs(Dot(out, s.layerUp)));
    move -= s.layerDepth * back * side;
    p.ledge = back * side;
    if (fine)  // thin beds inside a layer
      move -= s.layerDepth * 0.14f * side * std::fabs(Noise(Vec3{q.x * 0.8f, Dot(bent, s.layerUp) / s.layers * 5.5f, q.z * 0.8f}, s.seed + 41));
  }
  if (s.cracks > 0) {
    const Vec3 cell{at.x / s.crackSize, at.y / (s.crackSize * s.crackTall), at.z / s.crackSize};
    const Vec3 bend{Noise(cell * 1.7f, s.seed + 50), Noise(cell * 1.7f, s.seed + 51), Noise(cell * 1.7f, s.seed + 52)};
    const Vec3 c = cell + bend * 0.28f;
    // (not every wall between two cells has opened)
    const float open = Smooth(0.55f - 0.75f * s.cracks, 1.0f - 0.75f * s.cracks, 0.5f + 0.7f * Noise(cell * 0.8f + Vec3{9, 9, 9}, s.seed + 54));
    uint32_t block = 0;
    const float wall = CellWall(c, s.seed + 53, &block);
    const float wide = (0.05f + 0.07f * s.cracks) * (1 + 0.8f * Noise(cell * 2.3f, s.seed + 56));  // (here a hair, there a hand wide)
    p.crack = (1 - Smooth(0.2f * wide, wide, wall)) * open;
    move -= p.crack * s.crackSize * (0.04f + 0.08f * s.cracks);
    move += s.blocks * (Unit(Hash(block, 3)) - 0.6f) * Smooth(0, 0.16f, wall);
    if (fine) {  // hairlines
      const float hair = (1 - Smooth(0.0f, 0.05f, CellWall(c * 2.6f + bend * 0.6f, s.seed + 55))) * open * Smooth(0, 0.4f, s.cracks);
      p.crack = std::max(p.crack, 0.6f * hair);
      move -= hair * s.crackSize * 0.014f;
    }
  }
  at += out * std::max(move, -0.6f * std::min({s.half.x, s.half.y, s.half.z}));
  p.at = s.centre + s.Turned(at);
  p.at = {p.at.x * s.fit.x, p.at.y * s.fit.y, p.at.z * s.fit.z};
  return p;
}

std::vector<Stone> Stones(const RockValues& v) {
  std::vector<Stone> all;
  Random random{Hash(static_cast<uint32_t>(v.seed), 1234)};
  auto cut = [&](Stone* s, Vec3 n, float d) { s->cuts.push_back({Normalize(n), d}); };
  auto block = [&](Stone* s, int cuts, float lo, float hi, float up) {  // cuts all round, evenly strewn and shaken
    const float start = random(0, 2 * kPi);
    for (int i = 0; i < cuts; ++i) {
      const float y = (1 - 2 * (static_cast<float>(i) + 0.5f) / static_cast<float>(cuts)) * up, a = start + 2.39996f * static_cast<float>(i) + random(-0.5f, 0.5f);
      const float r = std::sqrt(std::max(0.0f, 1 - y * y));
      const float dx = random(-0.2f, 0.2f), dy = random(-0.2f, 0.2f), dz = random(-0.2f, 0.2f);
      cut(s, {r * std::cos(a) + dx, y + dy, r * std::sin(a) + dz}, random(lo, hi));
    }
  };
  auto level = [&](Stone* s, float lean, float d) {  // the top's cut
    const float dx = random(-lean, lean), dz = random(-lean, lean);
    cut(s, {dx, 1, dz}, d);
  };
  auto lean = [&](float most) {
    const float dx = random(-most, most), dz = random(-most, most);
    return Normalize(Vec3{dx, 1, dz});
  };
  // `ground`: where the ground lies in the stone, -1 (its foot) to 0 (its middle)
  auto stand = [&](Stone* s, float width, float depth, float ground, float foot) {
    cut(s, {0, -1, 0}, foot);
    s->half = {width * 0.5f, v.height / (1 - ground), depth * 0.5f};
    s->centre = {0, -ground * s->half.y, 0};
  };
  const float flat = Clamp(v.flat, 0, 1);
  Stone s;
  s.seed = Hash(static_cast<uint32_t>(v.seed), 99) & 0xFFFFFF;
  s.rough = v.roughness, s.cracks = v.cracks;
  s.edge = 46 - 26 * v.roughness;
  if (v.kind == "pebbles") {
    std::vector<std::array<float, 3>> there;
    for (int i = 0; i < 9; ++i) {
      Stone p = s;
      p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
      const float big = i == 0 ? 1 : random(0.35f, 0.8f);
      const float width = std::min(v.height * big * random(1.5f, 2.3f), v.width * 0.45f), depth = width * random(0.65f, 1), r = 0.5f * width;
      p.edge = 16;  // (rolled round)
      block(&p, 10, 0.7f, 0.95f, 1);
      level(&p, 0.2f, 1 - 0.5f * flat);
      stand(&p, width, depth, -0.35f, 0.6f);
      p.half.y *= big, p.centre.y *= big;
      for (int tries = 0; tries < 60; ++tries) {  // beside the others
        const float a = random(0, 2 * kPi), far = std::sqrt(random()) * std::max(0.0f, v.width * 0.5f - r) * (i == 0 ? 0.3f : 1);
        p.centre.x = far * std::cos(a), p.centre.z = far * std::sin(a);
        if (std::none_of(there.begin(), there.end(), [&](const auto& o) { return std::hypot(o[0] - p.centre.x, o[1] - p.centre.z) < (o[2] + r) * 0.9f; })) break;
      }
      there.push_back({p.centre.x, p.centre.z, r});
      p.Stand(random(0, 2 * kPi));
      p.grid = 12;
      p.crackSize = v.height * big;
      p.texture[0] = static_cast<float>(i % 3) / 3, p.texture[1] = static_cast<float>(i / 3) / 3, p.texture[2] = 1.0f / 3;
      all.push_back(std::move(p));
    }
    return all;
  }
  if (v.kind == "slab") {
    block(&s, 9, 0.72f, 0.92f, 0.35f);
    level(&s, 0.12f, 0.9f - 0.35f * flat);
    stand(&s, v.width, v.width * random(0.65f, 0.95f), -0.3f, 0.75f);
    s.layers = std::max(v.height * 0.38f, 0.08f), s.layerDepth = 0.045f * v.width, s.layerUp = lean(0.1f);
    s.crackSize = 0.4f * v.width, s.crackTall = 0.5f, s.blocks = 0.02f * v.width;
  } else if (v.kind == "spire") {
    // the tooth, a lower one at its shoulder, and blocks at their foot
    const float toward = random(0, 2 * kPi), over = random(0.06f, 0.16f), beside = toward + kPi + random(-0.7f, 0.7f);
    static const float cells[5][3] = {{0, 0, 2 / 3.0f}, {2 / 3.0f, 0, 1 / 3.0f}, {2 / 3.0f, 1 / 3.0f, 1 / 3.0f}, {2 / 3.0f, 2 / 3.0f, 1 / 3.0f}, {0, 2 / 3.0f, 1 / 3.0f}};
    for (int i = 0; i < 5; ++i) {
      Stone p = s;
      p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
      std::copy(cells[i], cells[i] + 3, p.texture);
      if (i < 2) {
        for (int k = 0; k < 7; ++k) {  // its sides lean in towards the top
          const float a = 2 * kPi * (static_cast<float>(k) + random(0.1f, 0.9f)) / 7, up = random(0.3f, 0.6f);
          cut(&p, {std::cos(a), up, std::sin(a)}, random(0.5f, 0.68f));
        }
        for (int k = 0; k < 4; ++k) {
          const float a = random(0, 2 * kPi), up = random(0.8f, 1.5f);
          cut(&p, {std::cos(a), up, std::sin(a)}, random(0.55f, 0.75f));
        }
        level(&p, 0.4f, 0.95f - 0.45f * flat);
        cut(&p, {0, -1, 0}, 0.6f);
        const float tall = v.height * (i ? random(0.42f, 0.62f) : 1), wide = v.width * (i ? random(0.6f, 0.75f) : 0.85f);
        p.half = {0.5f * wide, tall / 1.45f, 0.5f * wide * random(0.75f, 1)};
        p.centre = {i ? 0.24f * v.width * std::cos(beside) : 0, 0.45f * p.half.y, i ? 0.24f * v.width * std::sin(beside) : 0};
        p.Stand(random(0, 2 * kPi), i ? 0.6f * over : over, i ? beside : toward);
        p.grid = i ? 32 : 48, p.share = i ? 0.3f : 1;
        p.layers = std::max(v.height * 0.14f, 0.1f), p.layerDepth = 0.04f * v.width, p.layerUp = lean(0.25f);
        p.crackSize = 0.3f * v.width, p.crackTall = 2, p.blocks = 0.07f * v.width;
      } else {
        block(&p, 11, 0.66f, 0.92f, 1);
        cut(&p, {0, -1, 0}, 0.6f);
        const float wide = v.width * random(0.3f, 0.5f), a = beside + kPi + (static_cast<float>(i) - 3) * 1.5f + random(-0.4f, 0.4f);
        p.half = {0.5f * wide, 0.4f * wide * random(0.7f, 1.2f), 0.5f * wide * random(0.7f, 1)};
        p.centre = {0.3f * v.width * std::cos(a), 0.2f * p.half.y, 0.3f * v.width * std::sin(a)};
        p.Stand(random(0, 2 * kPi), random(0, 0.3f), a);
        p.grid = 18, p.share = 0.1f, p.small = true;
        p.crackSize = 0.6f * wide, p.blocks = 0.04f * wide;
      }
      all.push_back(std::move(p));
    }
    return all;
  } else if (v.kind == "cliff") {
    // upright blocks side by side, their faces about in one wall (it looks along z), the layers running on through all of them
    const Vec3 up = lean(0.05f);
    const float deep = 0.3f * v.width;
    for (int i = 0; i < 4; ++i) {
      Stone p = s;
      p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
      p.texture[0] = 0.5f * static_cast<float>(i % 2), p.texture[1] = 0.5f * static_cast<float>(i / 2), p.texture[2] = 0.5f;
      const bool end = i == 0 || i == 3;
      for (int k = 0; k < 4; ++k) {  // its four sides
        const float a = 0.5f * kPi * static_cast<float>(k) + random(-0.2f, 0.2f), rise = random(0.04f, 0.2f);
        cut(&p, {std::cos(a), rise, std::sin(a)}, random(0.58f, 0.66f));
      }
      for (int k = 0; k < 5; ++k) {  // corners broken off
        const float a = 0.5f * kPi * (static_cast<float>(k) + 0.5f) + random(-0.4f, 0.4f), rise = random(0.1f, 1);
        cut(&p, {std::cos(a), rise, std::sin(a)}, random(0.7f, 0.84f));
      }
      level(&p, 0.35f * (1 - 0.7f * flat), 0.7f);
      cut(&p, {0, -1, 0}, 0.7f);
      const float tall = v.height * (1 - (1 - flat) * random(0, 0.38f)) * (end ? 0.86f : 1), wide = 0.36f * v.width * random(0.85f, 1.2f);
      p.half = {0.5f * wide / 0.62f, tall / 1.05f, 0.5f * deep / 0.62f};
      p.centre = {v.width * ((static_cast<float>(i) - 1.5f) * 0.235f + random(-0.02f, 0.02f)), 0.35f * p.half.y, deep * ((end ? -0.16f : 0) + random(-0.1f, 0.1f))};
      p.Stand(random(-0.14f, 0.14f), random(0, 0.05f), -0.5f * kPi);
      p.edge = 60 - 26 * v.roughness;
      p.grid = 34;
      p.layers = v.height * 0.2f, p.layerDepth = 0.03f * v.width, p.layerUp = up, p.layerSeed = s.seed | 1, p.layerFrom = Dot(p.centre, up);
      p.crackSize = 0.16f * v.width, p.crackTall = 1.6f, p.blocks = 0.035f * v.width;
      all.push_back(std::move(p));
    }
    return all;
  } else if (v.kind == "outcrop") {
    // beds one on the other, all tilted the same way: they rise toward +z and break off there
    const float over = 0.66f - 0.42f * flat + random(-0.05f, 0.05f);
    const float step = 0.3f * v.height / std::cos(over);
    for (int i = 0; i < 4; ++i) {
      Stone p = s;
      p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
      p.texture[0] = 0.5f * static_cast<float>(i % 2), p.texture[1] = 0.5f * static_cast<float>(i / 2), p.texture[2] = 0.5f;
      for (int k = 0; k < 8; ++k) {  // a broken outline
        const float a = 0.25f * kPi * static_cast<float>(k) + random(-0.25f, 0.25f);
        cut(&p, {std::cos(a), random(-0.1f, 0.15f), std::sin(a)}, random(0.6f, 0.82f));
      }
      level(&p, 0.07f, 0.6f);
      cut(&p, {0, -1, 0}, 0.6f);
      const float wide = v.width * (i == 1 ? 1 : random(0.6f, 0.95f)), deep = 0.62f * v.width * random(0.85f, 1.1f);
      p.half = {0.68f * wide, 0.95f * step * random(0.85f, 1.15f), 0.68f * deep};
      p.Stand(random(-0.12f, 0.12f), over, -0.5f * kPi);  // (the top leans away from the broken side)
      const float from = (static_cast<float>(i) - 0.5f) * step, back = -0.11f * v.width * static_cast<float>(i);
      p.centre = p.ways[1] * from + p.ways[2] * back + Vec3{v.width * random(-0.12f, 0.12f), 0.02f * v.height, 0};
      p.edge = 60 - 26 * v.roughness;
      p.grid = 30;
      p.layers = 0.6f * step, p.layerDepth = 0.12f * step;
      p.crackSize = 0.2f * v.width, p.crackTall = 0.8f, p.blocks = 0.012f * v.width;
      all.push_back(std::move(p));
    }
    return all;
  } else if (v.kind == "group") {
    // a large one, two middle ones leaning on it, small ones round them (some of them twice)
    static const float cells[7][3] = {{0, 0, 0.5f}, {0.5f, 0, 0.5f}, {0, 0.5f, 0.5f}, {0.5f, 0.5f, 0.25f}, {0.75f, 0.5f, 0.25f}, {0.5f, 0.75f, 0.25f}, {0.75f, 0.75f, 0.25f}};
    const float start = random(0, 2 * kPi);
    for (int i = 0; i < 12; ++i) {
      const bool twin = i >= 7;
      Stone p = twin ? all[static_cast<size_t>(i - 4)] : s;
      if (!twin) {
        p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
        std::copy(cells[i], cells[i] + 3, p.texture);
        block(&p, 13, 0.66f, 0.92f, 1);
        level(&p, 0.3f, 0.98f - 0.45f * flat);
        cut(&p, {0, -1, 0}, 0.7f);
        const float big = i == 0 ? 1 : i < 3 ? random(0.5f, 0.68f) : random(0.14f, 0.28f), wide = 0.56f * v.width * big;
        p.half = {0.5f * wide, v.height * big / 1.4f, 0.5f * wide * random(0.7f, 1)};
        p.grid = i == 0 ? 36 : i < 3 ? 26 : 12, p.share = i == 0 ? 1 : i < 3 ? 0.5f : 0.08f, p.small = i >= 3;
        p.crackSize = 0.6f * wide, p.blocks = 0.05f * wide;
      }
      p.twin = twin;
      const float a = i < 3 ? start + static_cast<float>(i) * random(1.8f, 2.6f) : start + 2.39996f * static_cast<float>(i) + random(-0.3f, 0.3f);
      const float far = i == 0 ? 0 : i < 3 ? 0.27f * v.width : v.width * random(0.3f, 0.46f);
      p.centre = {far * std::cos(a), 0.4f * p.half.y, far * std::sin(a)};
      p.Stand(random(0, 2 * kPi), i == 0 ? 0 : random(0, 0.35f), a + kPi);
      all.push_back(std::move(p));
    }
    return all;
  } else if (v.kind == "scree") {
    // a fan that runs down toward +z: a rough heap, and broken stones all over it, the larger ones at its foot
    const float long_ = 0.8f * v.width;
    auto heap = [&](float x, float t) { return v.height * 0.8f * std::pow(std::max(0.0f, 1 - t), 1.4f) * std::max(0.0f, 1 - x * x); };  // x: -1..1 across, t: 0 the wall, 1 the foot
    for (int i = 0; i < 61; ++i) {
      const bool twin = i > 12;
      Stone p = twin ? all[static_cast<size_t>(1 + (i - 1) % 12)] : s;
      if (i == 0) {
        p.texture[2] = 0.5f;
        for (int k = 0; k < 10; ++k) {  // a cone down to the ground on the side it runs to, steep behind
          const float a = kPi / 5 * static_cast<float>(k) + random(-0.15f, 0.15f), c = std::cos(a), z = std::sin(a), rise = z > -0.4f ? 1 : 0.3f;
          cut(&p, {c, rise, z}, (0.94f - 0.12f * rise) / std::sqrt(1 + rise * rise) * (rise < 1 ? 0.55f : random(0.94f, 1.04f)));
        }
        cut(&p, {0, -1, 0}, 0.5f);
        p.half = {0.46f * v.width, 0.9f * v.height, 0.85f * long_};
        p.centre = {0, 0.1f * v.height, -0.3f * long_};
        p.rough = 1, p.cracks = 1, p.edge = 14, p.grid = 30, p.share = 3;
        p.crackSize = 0.09f * v.width, p.blocks = 0.02f * v.width;
        all.push_back(std::move(p));
        continue;
      }
      if (!twin) {
        const int k = i - 1;  // the twelve cells of a quarter's side that the heap leaves
        static const int at[12][2] = {{2, 0}, {3, 0}, {2, 1}, {3, 1}, {0, 2}, {1, 2}, {2, 2}, {3, 2}, {0, 3}, {1, 3}, {2, 3}, {3, 3}};
        p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
        p.texture[0] = 0.25f * static_cast<float>(at[k][0]), p.texture[1] = 0.25f * static_cast<float>(at[k][1]), p.texture[2] = 0.25f;
        block(&p, 10, 0.62f, 0.9f, 1);
        const float wide = v.width * (0.05f + 0.075f * static_cast<float>(i) / 12 * random(0.7f, 1));
        p.half = {0.5f * wide, 0.5f * wide * random(0.45f, 0.8f), 0.5f * wide * random(0.6f, 1)};
        p.edge = 55, p.grid = 9, p.share = 1, p.small = i < 9;
        p.crackSize = wide;
      }
      p.twin = twin;
      const float large = static_cast<float>(1 + (i - 1) % 12) / 12;
      const float t = Clamp(std::sqrt(random()) * 0.75f + 0.3f * large * random(), 0.03f, 1), x = random(-1, 1);
      const float across = x * v.width * (0.2f + 0.3f * t);
      p.centre = {across, heap(x * (0.4f + 0.6f * t), t) + p.half.y * random(0, 0.35f), long_ * (t - 0.5f)};
      p.Stand(random(0, 2 * kPi), random(0, 0.5f), random(0, 2 * kPi));
      all.push_back(std::move(p));
    }
    return all;
  } else if (v.kind == "columns") {
    // six-sided columns in a honeycomb, the tallest inside
    const float r = v.width / 10.2f, tall = 1.3f * v.height, ox = random(-1.2f, 1.2f), oz = random(-1.2f, 1.2f);
    const Vec3 slope = lean(0.06f);
    int made = 0;
    for (int j = -2; j <= 2; ++j)
      for (int i = -2; i <= 2; ++i) {
        if (std::abs(i + j) > 2) continue;
        const float x = 2 * r * (static_cast<float>(i) + 0.5f * static_cast<float>(j)), z = 1.7320508f * r * static_cast<float>(j);
        const float out = std::hypot(x - ox * r, z - oz * r) / (4.4f * r);
        const float high = (1 - (1 - 0.55f * flat) * Clamp(out * out, 0, 1) * 0.85f) * (1 - (0.3f - 0.22f * flat) * random());
        if (out > 1 && random() < 0.5f) continue;  // (an uneven outline)
        Stone p = s;
        p.seed = Hash(s.seed, static_cast<uint32_t>(made)) & 0xFFFFFF;
        p.texture[0] = 0.2f * static_cast<float>(made % 5), p.texture[1] = 0.2f * static_cast<float>(made / 5), p.texture[2] = 0.2f;
        for (int k = 0; k < 6; ++k) cut(&p, {std::cos(kPi / 3 * static_cast<float>(k)), 0, std::sin(kPi / 3 * static_cast<float>(k))}, 0.6f * random(0.97f, 1.04f));
        level(&p, 0.12f, 0.7f);
        cut(&p, {0, -1, 0}, 0.7f);
        p.half = {r / 0.6f, tall / 1.4f, r / 0.6f};
        p.rough = 0.35f * v.roughness, p.edge = 90 - 40 * v.roughness, p.grid = 24;
        p.layers = 1.6f * r, p.layerDepth = 0.09f * r;
        p.crackSize = 1.9f * r, p.crackTall = 0.8f, p.blocks = 0.03f * r;
        p.Stand(kPi / 3 * std::floor(random(0, 6)), std::acos(Clamp(slope.y, -1, 1)), std::atan2(slope.z, slope.x));
        p.centre = {x, v.height * std::max(high, 0.08f) - 0.5f * tall, z};
        all.push_back(std::move(p));
        ++made;
      }
    return all;
  } else if (v.kind == "crystal") {
    // a tall shard, others round it that lean out, small ones at the foot
    static const float cells[7][3] = {{0, 0, 0.5f}, {0.5f, 0, 0.5f}, {0, 0.5f, 0.5f}, {0.5f, 0.5f, 0.25f}, {0.75f, 0.5f, 0.25f}, {0.5f, 0.75f, 0.25f}, {0.75f, 0.75f, 0.25f}};
    const float start = random(0, 2 * kPi);
    for (int i = 0; i < 14; ++i) {
      const bool twin = i >= 7;
      Stone p = twin ? all[static_cast<size_t>(1 + (i - 1) % 6)] : s;
      if (!twin) {
        p.seed = Hash(s.seed, static_cast<uint32_t>(i)) & 0xFFFFFF;
        std::copy(cells[i], cells[i] + 3, p.texture);
        const int sides = 5 + static_cast<int>(random(0, 1.99f));
        const float first = random(0, 2 * kPi);
        for (int k = 0; k < sides; ++k) {
          const float a = first + 2 * kPi * static_cast<float>(k) / static_cast<float>(sides) + random(-0.16f, 0.16f);
          cut(&p, {std::cos(a), random(-0.02f, 0.06f), std::sin(a)}, random(0.34f, 0.44f));
          const float steep = random(0.8f, 1.7f);  // its point: each side bent in
          cut(&p, {std::cos(a), steep, std::sin(a)}, random(0.86f, 0.95f) * steep / std::sqrt(1 + steep * steep));
        }
        cut(&p, {0, -1, 0}, 0.6f);
        const float big = i == 0 ? 1 : i < 3 ? random(0.6f, 0.8f) : random(0.28f, 0.5f);
        const float thick = 0.2f * v.width * (0.35f + 0.65f * big);
        p.half = {0.5f * thick / 0.4f, v.height * big / 1.25f, 0.5f * thick / 0.4f};
        p.edge = 130, p.grid = i < 3 ? 24 : 14, p.share = i < 3 ? 1 : 0.4f, p.small = i >= 3;
        p.crackSize = 0.5f * v.height, p.crackTall = 1.4f;
      }
      p.twin = twin;
      const float a = start + 2.39996f * static_cast<float>(i) + random(-0.3f, 0.3f), over = i == 0 ? random(0, 0.12f) : random(0.25f, 0.75f);
      const float far = i == 0 ? 0 : v.width * random(0.08f, 0.2f);
      p.Stand(random(0, 2 * kPi), over, a);
      p.centre = Vec3{far * std::cos(a), -0.12f * v.height, far * std::sin(a)} + p.ways[1] * (0.3f * p.half.y);
      all.push_back(std::move(p));
    }
    return all;
  } else {
    block(&s, 13, 0.66f, 0.92f, 1);
    level(&s, 0.25f, 0.98f - 0.45f * flat);
    stand(&s, v.width, v.width * random(0.7f, 1), -0.4f, 0.7f);
    s.crackSize = 0.6f * v.width, s.blocks = 0.05f * v.width;
  }
  all.push_back(std::move(s));
  return all;
}

// A single stone as tall and as wide as asked: the cuts and the weather take some of it, so its sizes are put right by what it measures.
void Fit(Stone* s, const RockValues& v) {
  for (int again = 0; again < 3; ++again) {
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (int i = 0; i < 1200; ++i) {
      const float y = 1 - 2 * (static_cast<float>(i) + 0.5f) / 1200, r = std::sqrt(1 - y * y), a = 2.39996f * static_cast<float>(i);
      const Vec3 p = Surface(*s, {r * std::cos(a), y, r * std::sin(a)}, false).at;
      lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}, hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const float wide = Clamp(v.width / std::max(0.01f, std::max(hi.x - lo.x, hi.z - lo.z)), 0.5f, 2), tall = Clamp(v.height / std::max(0.01f, hi.y), 0.4f, 2.5f);
    s->half = {s->half.x * wide, s->half.y * tall, s->half.z * wide};
    s->centre = {s->centre.x - 0.5f * (lo.x + hi.x), s->centre.y * tall, s->centre.z - 0.5f * (lo.z + hi.z)};
  }
}

// The same for a rock of several stones: all of it made wider and taller about the place it stands on.
void FitAll(std::vector<Stone>* stones, const RockValues& v) {
  Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  for (const Stone& s : *stones)
    for (int i = 0; i < 300; ++i) {
      const float y = 1 - 2 * (static_cast<float>(i) + 0.5f) / 300, r = std::sqrt(1 - y * y), a = 2.39996f * static_cast<float>(i);
      const Vec3 p = Surface(s, {r * std::cos(a), y, r * std::sin(a)}, false).at;
      lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}, hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
  const float wide = Clamp(v.width / std::max(0.01f, std::max(hi.x - lo.x, hi.z - lo.z)), 0.4f, 2.5f), tall = Clamp(v.height / std::max(0.01f, hi.y), 0.4f, 2.5f);
  for (Stone& s : *stones) {
    s.centre.x -= 0.5f * (lo.x + hi.x), s.centre.z -= 0.5f * (lo.z + hi.z);
    s.fit = {wide, tall, wide};
  }
}

// ---- the cube round a stone, and where its six sides lie in the stone's cell of the texture

// side 0..3: +x, +z, -x, -z; 4: up; 5: down. a, b: -1..1 (a little past it: the neighbour's surface goes on there)
Vec3 CubeWay(int side, float a, float b) {
  a = std::tan(a * kPi / 4), b = std::tan(b * kPi / 4);  // (even steps on the ball)
  switch (side) {
    case 0: return Normalize(Vec3{1, b, -a});
    case 1: return Normalize(Vec3{a, b, 1});
    case 2: return Normalize(Vec3{-1, b, a});
    case 3: return Normalize(Vec3{-a, b, -1});
    case 4: return Normalize(Vec3{a, 1, -b});
    default: return Normalize(Vec3{a, -1, b});
  }
}

struct Sheet {
  struct Box {
    float x, y, w, h;
    bool turned;  // its b runs along the texture's x
  };
  Box box[6];
};
// Two columns of two sides each, by how large they are, and a third for the top and (small: it is buried) the foot.
Sheet SheetOf(const Stone& s) {
  const float across = 0.5f * (s.half.x + s.half.z), up = s.half.y, sides = 4 * across * up, top = across * across;
  const float a = Clamp(0.5f * sides / (sides + 1.4f * top), 0.2f, 0.42f);
  const bool turned = up < across;  // (a low stone's sides lie down)
  return {{{0, 0, a, 0.5f, turned}, {a, 0, a, 0.5f, turned}, {0, 0.5f, a, 0.5f, turned}, {a, 0.5f, a, 0.5f, turned}, {2 * a, 0, 1 - 2 * a, 0.78f, false}, {2 * a, 0.78f, 1 - 2 * a, 0.22f, false}}};
}
constexpr float kGutter = 5.0f / 1024;  // round each side, in the whole texture's measure

// A side's a, b (-1..1) to the texture, and back.
void ToTexture(const Stone& s, const Sheet& t, int side, float a, float b, float uv[2]) {
  const Sheet::Box& k = t.box[side];
  const float x = (a + 1) * 0.5f, y = (1 - b) * 0.5f, p = k.turned ? y : x, q = k.turned ? x : y;
  uv[0] = s.texture[0] + s.texture[2] * k.x + kGutter + p * (s.texture[2] * k.w - 2 * kGutter);
  uv[1] = s.texture[1] + s.texture[2] * k.y + kGutter + q * (s.texture[2] * k.h - 2 * kGutter);
}
void FromTexture(const Stone& s, const Sheet& t, int side, float u, float v, float* a, float* b) {
  const Sheet::Box& k = t.box[side];
  const float p = (u - s.texture[0] - s.texture[2] * k.x - kGutter) / (s.texture[2] * k.w - 2 * kGutter), q = (v - s.texture[1] - s.texture[2] * k.y - kGutter) / (s.texture[2] * k.h - 2 * kGutter);
  *a = 2 * (k.turned ? q : p) - 1, *b = 1 - 2 * (k.turned ? p : q);
}

// ---- the levels of detail

struct Mesh {
  struct Point {
    Vec3 at, normal;
    uint8_t sides = 0;    // which of the cube's sides it lies on (a bit each)
    float ab[6][2] = {};  // and where on each
  };
  struct Triangle {
    int p[3];
    uint8_t side;
  };
  std::vector<Point> points;
  std::vector<Triangle> triangles;
};

Mesh FineMesh(const Stone& s, int grid) {
  Mesh m;
  const int n = grid + 1;
  std::vector<int> index(static_cast<size_t>(6 * n * n));
  std::vector<std::pair<Vec3, int>> rims;  // (points shared by two sides or three are one point: found by where they lie on the ball)
  for (int side = 0; side < 6; ++side)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        const float a = 2 * static_cast<float>(i) / static_cast<float>(grid) - 1, b = 2 * static_cast<float>(j) / static_cast<float>(grid) - 1;
        int to = -1;
        if (i == 0 || j == 0 || i == grid || j == grid) {
          const Vec3 way = CubeWay(side, a, b);
          for (const auto& [w, p] : rims)
            if (const Vec3 d = w - way; Dot(d, d) < 1e-7f) to = p;
          if (to < 0) rims.push_back({way, static_cast<int>(m.points.size())});
        }
        if (to < 0) to = static_cast<int>(m.points.size()), m.points.emplace_back();
        index[static_cast<size_t>((side * n + j) * n + i)] = to;
        Mesh::Point& p = m.points[static_cast<size_t>(to)];
        p.sides = static_cast<uint8_t>(p.sides | 1 << side);
        p.ab[side][0] = a, p.ab[side][1] = b;
      }
  render::Jobs::Shared().Run(32, [&](int piece) {
    for (size_t i = static_cast<size_t>(piece); i < m.points.size(); i += 32) {
      Mesh::Point& p = m.points[i];
      int side = 0;
      while (!(p.sides >> side & 1)) ++side;
      p.at = Surface(s, CubeWay(side, p.ab[side][0], p.ab[side][1]), false).at;
    }
  });
  auto at = [&](int p) { return m.points[static_cast<size_t>(p)].at; };
  for (int side = 0; side < 6; ++side)
    for (int j = 0; j < grid; ++j)
      for (int i = 0; i < grid; ++i) {
        auto point = [&](int x, int y) { return index[static_cast<size_t>((side * n + y) * n + x)]; };
        const int p00 = point(i, j), p10 = point(i + 1, j), p01 = point(i, j + 1), p11 = point(i + 1, j + 1);
        const Vec3 d1 = at(p11) - at(p00), d2 = at(p10) - at(p01);
        const uint8_t k = static_cast<uint8_t>(side);
        if (Dot(d1, d1) <= Dot(d2, d2)) m.triangles.push_back({{p00, p10, p11}, k}), m.triangles.push_back({{p00, p11, p01}, k});  // (cut the shorter way)
        else m.triangles.push_back({{p00, p10, p01}, k}), m.triangles.push_back({{p10, p11, p01}, k});
      }
  for (const Mesh::Triangle& t : m.triangles) {
    const Vec3 looks = Cross(at(t.p[1]) - at(t.p[0]), at(t.p[2]) - at(t.p[0]));
    for (const int p : t.p) m.points[static_cast<size_t>(p)].normal += looks;
  }
  for (Mesh::Point& p : m.points) p.normal = Normalize(p.normal);
  return m;
}

// Points taken away one at a time, each into the neighbour where the surface changes least, until `wanted` triangles are left. A point
// goes only to one that lies on every side of the cube it lies on itself: so each side's piece of the texture keeps its outline, and
// every level wears the same textures. Each call goes on from where the last one stopped.
class Thinner {
 public:
  explicit Thinner(Mesh mesh) : mesh_(std::move(mesh)), of_(mesh_.points.size()), error_(mesh_.points.size()), version_(mesh_.points.size()), gone_(mesh_.triangles.size()) {
    left_ = static_cast<int>(mesh_.triangles.size());
    for (size_t i = 0; i < mesh_.triangles.size(); ++i) {
      const Mesh::Triangle& t = mesh_.triangles[i];
      const Vec3 looks = Cross(At(t.p[1]) - At(t.p[0]), At(t.p[2]) - At(t.p[0])), n = Normalize(looks);
      const Quadric q = Plane(n, -Dot(n, At(t.p[0])), Length(looks));
      for (const int p : t.p) of_[static_cast<size_t>(p)].push_back(static_cast<int>(i)), error_[static_cast<size_t>(p)].Add(q);
    }
    for (size_t p = 0; p < mesh_.points.size(); ++p) Ask(static_cast<int>(p));
  }

  void To(int wanted) {
    while (left_ > wanted && !queue_.empty()) {
      const Step s = queue_.top();
      queue_.pop();
      const size_t from = static_cast<size_t>(s.from), to = static_cast<size_t>(s.to);
      if (s.fromVersion != version_[from] || s.toVersion != version_[to] || !Allowed(s.from, s.to)) continue;
      for (const int t : of_[from]) {
        if (gone_[static_cast<size_t>(t)]) continue;
        Mesh::Triangle& k = mesh_.triangles[static_cast<size_t>(t)];
        if (k.p[0] == s.to || k.p[1] == s.to || k.p[2] == s.to) {
          gone_[static_cast<size_t>(t)] = true, --left_;
          continue;
        }
        std::replace(k.p, k.p + 3, s.from, s.to);
        of_[to].push_back(t);
      }
      of_[from].clear();
      std::erase_if(of_[to], [&](int t) { return gone_[static_cast<size_t>(t)]; });
      error_[to].Add(error_[from]);
      ++version_[from], ++version_[to];
      Ask(s.to);
      for (const int p : Round(s.to)) Ask(p);
    }
  }
  std::vector<Mesh::Triangle> Triangles() const {
    std::vector<Mesh::Triangle> out;
    for (size_t i = 0; i < mesh_.triangles.size(); ++i)
      if (!gone_[i]) out.push_back(mesh_.triangles[i]);
    return out;
  }
  const Mesh& Whole() const { return mesh_; }

 private:
  struct Quadric {
    double m[10] = {};
    void Add(const Quadric& o) {
      for (int i = 0; i < 10; ++i) m[i] += o.m[i];
    }
    double At(Vec3 p) const {
      const double x = p.x, y = p.y, z = p.z;
      return m[0] * x * x + 2 * m[1] * x * y + 2 * m[2] * x * z + 2 * m[3] * x + m[4] * y * y + 2 * m[5] * y * z + 2 * m[6] * y + m[7] * z * z + 2 * m[8] * z + m[9];
    }
  };
  static Quadric Plane(Vec3 n, float d, float w) {
    const double a = n.x, b = n.y, c = n.z, e = d, k = w;
    return {{k * a * a, k * a * b, k * a * c, k * a * e, k * b * b, k * b * c, k * b * e, k * c * c, k * c * e, k * e * e}};
  }
  struct Step {
    double cost;
    int from, to;
    uint32_t fromVersion, toVersion;
    bool operator<(const Step& o) const { return cost > o.cost; }
  };
  Vec3 At(int p) const { return mesh_.points[static_cast<size_t>(p)].at; }
  std::vector<int> Round(int p) const {
    std::vector<int> out;
    for (const int t : of_[static_cast<size_t>(p)])
      if (!gone_[static_cast<size_t>(t)])
        for (const int q : mesh_.triangles[static_cast<size_t>(t)].p)
          if (q != p && std::find(out.begin(), out.end(), q) == out.end()) out.push_back(q);
    return out;
  }
  void Ask(int from) {
    const size_t f = static_cast<size_t>(from);
    for (const int to : Round(from)) {
      const size_t t = static_cast<size_t>(to);
      if (mesh_.points[f].sides & ~mesh_.points[t].sides) continue;
      Quadric q = error_[f];
      q.Add(error_[t]);
      const Vec3 d = At(to) - At(from);
      queue_.push({q.At(At(to)) + 1e-6 * static_cast<double>(Dot(d, d)), from, to, version_[f], version_[t]});
    }
  }
  bool Allowed(int from, int to) const {
    // the two share exactly two neighbours (else the surface would fold onto itself)
    const std::vector<int> a = Round(from), b = Round(to);
    if (std::count_if(a.begin(), a.end(), [&](int p) { return std::find(b.begin(), b.end(), p) != b.end(); }) != 2) return false;
    for (const int t : of_[static_cast<size_t>(from)]) {
      if (gone_[static_cast<size_t>(t)]) continue;
      const Mesh::Triangle& k = mesh_.triangles[static_cast<size_t>(t)];
      if (k.p[0] == to || k.p[1] == to || k.p[2] == to) continue;
      Vec3 is[3];
      const float* on[3];
      for (int i = 0; i < 3; ++i) {
        const int p = k.p[i] == from ? to : k.p[i];
        is[i] = At(p), on[i] = mesh_.points[static_cast<size_t>(p)].ab[k.side];
      }
      const Vec3 was = Normalize(Cross(At(k.p[1]) - At(k.p[0]), At(k.p[2]) - At(k.p[0]))), now = Cross(is[1] - is[0], is[2] - is[0]);
      if (Length(now) < 1e-9f || Dot(was, now) < 0.25f * Length(now)) return false;
      // (nor may it turn over or close up in the texture)
      if ((on[1][0] - on[0][0]) * (on[2][1] - on[0][1]) - (on[2][0] - on[0][0]) * (on[1][1] - on[0][1]) < 1e-4f) return false;
    }
    return true;
  }
  Mesh mesh_;
  std::vector<std::vector<int>> of_;  // each point's triangles
  std::vector<Quadric> error_;
  std::vector<uint32_t> version_;
  std::vector<bool> gone_;
  std::priority_queue<Step> queue_;
  int left_ = 0;
};

struct Level {
  std::vector<render::ScmVertex> vertices;
  std::vector<uint16_t> indices;
};

void AddTo(Level* level, const Stone& s, const Sheet& sheet, const Mesh& m, const std::vector<Mesh::Triangle>& triangles) {
  std::vector<std::array<int, 6>> made(m.points.size(), {-1, -1, -1, -1, -1, -1});
  const size_t first = level->vertices.size(), begin = level->indices.size();
  for (const Mesh::Triangle& t : triangles)
    for (const int at : t.p) {
      int& to = made[static_cast<size_t>(at)][t.side];
      if (to < 0) {
        to = static_cast<int>(level->vertices.size());
        render::ScmVertex v = {};
        const Mesh::Point& from = m.points[static_cast<size_t>(at)];
        std::memcpy(v.position, &from.at, sizeof v.position);
        std::memcpy(v.normal, &from.normal, sizeof v.normal);
        ToTexture(s, sheet, t.side, from.ab[t.side][0], from.ab[t.side][1], v.uv0);
        std::copy(v.uv0, v.uv0 + 2, v.uv1);
        level->vertices.push_back(v);
      }
      level->indices.push_back(static_cast<uint16_t>(to));
    }
  // along the texture's two ways
  std::vector<Vec3> along(level->vertices.size() - first), down(along.size());
  for (size_t i = begin; i < level->indices.size(); i += 3) {
    const render::ScmVertex* v[3];
    for (size_t k = 0; k < 3; ++k) v[k] = &level->vertices[level->indices[i + k]];
    auto at = [](const render::ScmVertex* p) { return Vec3{p->position[0], p->position[1], p->position[2]}; };
    const Vec3 e1 = at(v[1]) - at(v[0]), e2 = at(v[2]) - at(v[0]);
    const float u1 = v[1]->uv0[0] - v[0]->uv0[0], v1 = v[1]->uv0[1] - v[0]->uv0[1], u2 = v[2]->uv0[0] - v[0]->uv0[0], v2 = v[2]->uv0[1] - v[0]->uv0[1];
    const float sign = u1 * v2 - u2 * v1 < 0 ? -1.0f : 1.0f;
    for (size_t k = 0; k < 3; ++k) {
      along[level->indices[i + k] - first] += (e1 * v2 - e2 * v1) * sign;
      down[level->indices[i + k] - first] += (e2 * u1 - e1 * u2) * sign;
    }
  }
  for (size_t i = 0; i < along.size(); ++i) {
    render::ScmVertex& v = level->vertices[first + i];
    const Vec3 n{v.normal[0], v.normal[1], v.normal[2]};
    Vec3 t = Normalize(along[i] - n * Dot(n, along[i]));
    if (!(Length(t) > 0.5f)) t = Normalize(Cross(n, std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
    Vec3 b = Cross(n, t);
    if (Dot(b, down[i]) < 0) b = -b;
    std::memcpy(v.tangent, &t, sizeof v.tangent);
    std::memcpy(v.binormal, &b, sizeof v.binormal);
  }
}

// ---- the textures

// The material's five numbers at a place of it, between a size's texels, added by `weight`.
void Texel(const RockSurface::Level& l, float u, float v, float weight, float out[5]) {
  u = (u - std::floor(u)) * static_cast<float>(l.size) - 0.5f, v = (v - std::floor(v)) * static_cast<float>(l.size) - 0.5f;
  const int x = static_cast<int>(std::floor(u)), y = static_cast<int>(std::floor(v));
  const float fx = u - static_cast<float>(x), fy = v - static_cast<float>(y);
  for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 2; ++i) {
      const float w = weight * (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
      const float* t = &l.texels[static_cast<size_t>((((y + j) & (l.size - 1)) * l.size + ((x + i) & (l.size - 1))) * 5)];
      for (int k = 0; k < 5; ++k) out[k] += w * t[k];
    }
}

struct Baked {
  std::vector<uint8_t> albedo, normal, spec, ao;  // BGRA
};

struct Frame {
  Vec3 n, t, b;
};

// The finest level's own frame at every texel of the whole texture (what the normals are told against): its triangles drawn into it.
// A frame without a normal: no triangle there.
std::vector<Frame> Frames(const Level& finest, size_t indices, int size) {  // (`indices`: the first so many; twins come after them)
  std::vector<Frame> frames(static_cast<size_t>(size) * static_cast<size_t>(size));
  for (size_t i = 0; i < indices; i += 3) {
    const render::ScmVertex* p[3];
    float x[3], y[3];
    for (size_t k = 0; k < 3; ++k) p[k] = &finest.vertices[finest.indices[i + k]], x[k] = p[k]->uv0[0] * static_cast<float>(size) - 0.5f, y[k] = p[k]->uv0[1] * static_cast<float>(size) - 0.5f;
    const float area = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
    if (std::fabs(area) < 1e-9f) continue;
    const int lx = std::max(0, static_cast<int>(std::floor(std::min({x[0], x[1], x[2]})))), hx = std::min(size - 1, static_cast<int>(std::ceil(std::max({x[0], x[1], x[2]}))));
    const int ly = std::max(0, static_cast<int>(std::floor(std::min({y[0], y[1], y[2]})))), hy = std::min(size - 1, static_cast<int>(std::ceil(std::max({y[0], y[1], y[2]}))));
    for (int j = ly; j <= hy; ++j)
      for (int k = lx; k <= hx; ++k) {
        const float dx = static_cast<float>(k) - x[2], dy = static_cast<float>(j) - y[2];
        const float a = ((y[1] - y[2]) * dx + (x[2] - x[1]) * dy) / area, b = ((y[2] - y[0]) * dx + (x[0] - x[2]) * dy) / area, share[3] = {a, b, 1 - a - b};
        if (a < -0.01f || b < -0.01f || share[2] < -0.01f) continue;
        Frame f;
        for (int q = 0; q < 3; ++q) {
          f.n += Vec3{p[q]->normal[0], p[q]->normal[1], p[q]->normal[2]} * share[q];
          f.t += Vec3{p[q]->tangent[0], p[q]->tangent[1], p[q]->tangent[2]} * share[q];
          f.b += Vec3{p[q]->binormal[0], p[q]->binormal[1], p[q]->binormal[2]} * share[q];
        }
        frames[static_cast<size_t>(j * size + k)] = {Normalize(f.n), Normalize(f.t), Normalize(f.b)};
      }
  }
  return frames;
}

void BakeStone(const Stone& s, const std::vector<Frame>& frames, const RockValues& v, const RockSurface& surface, const RockSurface* ground, int size, Baked* out) {
  const Sheet sheet = SheetOf(s);
  const float whole = static_cast<float>(size), stone = s.Size();
  const Vec3 shift{Unit(Hash(s.seed, 61)) * 50, Unit(Hash(s.seed, 62)) * 50, Unit(Hash(s.seed, 63)) * 50};
  // how much of the stone lies under one texel: which of the material's sizes is read
  const float across = 3.5f * stone / (s.texture[2] * whole);
  size_t pick = 0;
  while (pick + 1 < surface.levels.size() && surface.tile / static_cast<float>(surface.levels[pick].size) < 0.7f * across) ++pick;
  const RockSurface::Level& material = surface.levels[pick];
  const RockSurface::Level* soil = nullptr;
  if (ground && v.soil > 0)
    for (const RockSurface::Level& l : ground->levels)
      if (soil = &l; ground->tile / static_cast<float>(l.size) >= 0.7f * across) break;
  const float relief = std::min(0.012f * surface.tile, 0.05f * stone) * (v.kind == "crystal" ? 0.1f : 0.6f + 0.8f * v.roughness);
  const int gutter = static_cast<int>(std::ceil(kGutter * whole));
  for (int side = 0; side < 6; ++side) {
    const Sheet::Box& k = sheet.box[side];
    auto texel = [&](int way, float at) { return static_cast<int>(std::lround((s.texture[way] + s.texture[2] * at) * whole)); };
    const int x0 = texel(0, k.x), y0 = texel(1, k.y), x1 = std::min(size, texel(0, k.x + k.w)), y1 = std::min(size, texel(1, k.y + k.h));
    const int w = x1 - x0, h = y1 - y0, row = w + 2;  // (one texel more all round, for the slopes)
    struct Cell {
      Place place;
      Vec3 at;  // with the material's relief
      float look[5];
    };
    std::vector<Cell> cells(static_cast<size_t>(row) * static_cast<size_t>(h + 2));
    render::Jobs::Shared().Run(h + 2, [&](int y) {
      for (int x = 0; x < row; ++x) {
        float a, b;
        FromTexture(s, sheet, side, (static_cast<float>(x0 + x) - 0.5f) / whole, (static_cast<float>(y0 + y) - 0.5f) / whole, &a, &b);
        const Vec3 way = CubeWay(side, Clamp(a, -1.9f, 1.9f), Clamp(b, -1.9f, 1.9f));
        Cell& c = cells[static_cast<size_t>(y * row + x)];
        c.place = Surface(s, way, true);
        // the material from three sides, by which way the stone looks there (the ball's way: the same on both sides of a seam)
        const Vec3 n = s.Turned(s.Out(way));
        float wx = std::pow(std::fabs(n.x), 5.0f), wy = std::pow(std::fabs(n.y), 5.0f), wz = std::pow(std::fabs(n.z), 5.0f);
        const float all = 1 / (wx + wy + wz);
        wx *= all, wy *= all, wz *= all;
        const Vec3 q = (c.place.at + shift) * (1 / surface.tile);
        std::fill(c.look, c.look + 5, 0.0f);
        if (wx > 0.005f) Texel(material, q.z, q.y, wx, c.look);
        if (wy > 0.005f) Texel(material, q.x, q.z, wy, c.look);
        if (wz > 0.005f) Texel(material, q.x + 0.37f, q.y, wz, c.look);
        c.at = c.place.at + n * (relief * (c.look[4] - 0.5f));
      }
    });
    render::Jobs::Shared().Run(h, [&](int y) {
      for (int x = 0; x < w; ++x) {
        const Cell* c = &cells[static_cast<size_t>((y + 1) * row + x + 1)];
        const Vec3 du = c[1].at - c[-1].at, dv = c[row].at - c[-row].at;
        Vec3 n = Normalize(Cross(dv, du));
        // (the frame in the gutter: the nearest texel's that a triangle covers)
        const int inX = std::clamp(x0 + x, x0 + gutter, std::max(x0 + gutter, x1 - 1 - gutter)), inY = std::clamp(y0 + y, y0 + gutter, std::max(y0 + gutter, y1 - 1 - gutter));
        Frame f = frames[static_cast<size_t>(inY * size + inX)];
        if (Dot(f.n, f.n) < 0.5f) f = {Dot(n, c->place.at - s.centre) < 0 ? -n : n, Normalize(du), Normalize(dv)};
        if (Dot(n, f.n) < 0) n = -n;
        // what lies on it: by which way it looks, more in hollows, in patches
        const Place& p = c->place;
        const Vec3 q = p.at * (1 / stone);
        const float patch = 0.5f * Fbm(q * 2.3f, s.seed + 70, 4, 0.6f), hollow = 0.35f * p.crack + 0.2f * p.ledge, up = 0.65f * n.y + 0.35f * f.n.y;
        const float moss = v.moss <= 0 ? 0 : Smooth(0, 0.22f, up + 0.55f * patch + hollow - (1.25f - 1.6f * v.moss));
        const float snow = v.snow <= 0 ? 0 : Smooth(0, 0.12f, up + 0.3f * patch + 0.5f * hollow - (1.05f - v.snow));
        const float grain = Noise(p.at * 38.0f, s.seed + 80), soft = Fbm(q * 1.3f + Vec3{3, 3, 3}, s.seed + 90, 3);
        // the stone: darker in cracks and where a layer stands back, paler along its worn edges, a little soil at its foot
        const float foot = Smooth(-0.1f * v.height, 0.35f * v.height, p.at.y);
        const float shade = (1 + 0.16f * soft) * (1 - 0.5f * p.crack) * (1 + 0.16f * p.edge * v.roughness * (1 - p.crack)) * (1 - 0.1f * p.ledge) * (0.8f + 0.2f * foot);
        float colour[3] = {c->look[0] * shade, c->look[1] * shade, c->look[2] * shade}, rough = Clamp(c->look[3], 0.45f, 1);
        if (v.kind == "crystal") {  // clear and smooth: little of the stone's grain, paler toward its points and along its edges
          const float light = 0.3f * (c->look[0] + c->look[1] + c->look[2]), high = Clamp(p.at.y / v.height, 0, 1);
          for (int i = 0; i < 3; ++i) colour[i] = (0.3f * colour[i] + 0.7f * light) * (0.75f + 0.6f * high + 0.5f * p.edge + 0.25f * soft);
          rough = Clamp(0.16f + 0.25f * v.roughness + 0.1f * soft + 0.3f * p.crack, 0.08f, 1);
        }
        if (moss > 0) {
          const float t = Clamp(0.5f + 0.5f * Fbm(p.at * 6.0f, s.seed + 100, 3) + 0.2f * grain, 0, 1);
          const float dark[3] = {0.155f, 0.20f, 0.075f}, light[3] = {0.36f, 0.40f, 0.16f};
          for (int i = 0; i < 3; ++i) colour[i] += (dark[i] + (light[i] - dark[i]) * t - colour[i]) * moss * 0.92f;
          rough += (0.96f - rough) * moss;
          n = Normalize(n + (f.n - n) * (0.45f * moss) + Vec3{grain, 0, Noise(p.at * 38.0f + Vec3{7, 7, 7}, s.seed + 81)} * (0.22f * moss));
        }
        if (snow > 0) {
          const float white[3] = {0.86f, 0.885f, 0.92f};
          for (int i = 0; i < 3; ++i) colour[i] += (white[i] * (1 + 0.04f * soft) - colour[i]) * snow;
          rough += (0.72f - rough) * snow;
          n = Normalize(n + (f.n - n) * (0.75f * snow) + Vec3{grain, 0, -grain} * (0.04f * snow));
        }
        if (soil) {  // the ground's own material, thrown and washed up its foot: highest in hollows and on what faces up
          const float most = v.soil * std::min(0.7f * v.height, 0.35f * v.width);
          const float high = most * (0.55f + 0.5f * patch + 0.5f * hollow + 0.35f * std::max(0.0f, n.y)) + 0.1f * most * grain;
          if (const float t = 0.95f * (1 - Smooth(0.35f * high, high + 0.001f, p.at.y)); t > 0.003f) {
            float g[5] = {};
            Texel(*soil, p.at.x / ground->tile, p.at.z / ground->tile, 0.5f, g), Texel(*soil, (p.at.x + p.at.z) / ground->tile, p.at.y / ground->tile, 0.5f, g);
            for (int i = 0; i < 3; ++i) colour[i] += (g[i] - colour[i]) * t;
            rough += (Clamp(g[3], 0.5f, 1) - rough) * t;
            n = Normalize(n + (f.n - n) * (0.5f * t));
          }
        }
        // the normal told as the shader puts it together: so much of the binormal, of the tangent, of the normal
        const float det = Dot(f.b, Cross(f.t, f.n));
        Vec3 told{0, 0, 1};
        if (std::fabs(det) > 1e-4f) told = {Dot(n, Cross(f.t, f.n)) / det, Dot(n, Cross(f.n, f.b)) / det, Dot(n, Cross(f.b, f.t)) / det};
        told.z = std::max(told.z, 0.05f);
        told = Normalize(told);
        const float open = (1 - 0.75f * p.crack * (1 - 0.6f * snow)) * (1 - 0.25f * p.ledge) * (0.6f + 0.4f * foot) * (0.9f + 0.1f * c->look[4]);
        auto byte = [](float f01) { return static_cast<uint8_t>(Clamp(f01, 0, 1) * 255 + 0.5f); };
        const size_t to = static_cast<size_t>(((y0 + y) * size + x0 + x) * 4);
        const float light = v.glow <= 0 ? 0 : v.glow * (v.kind == "crystal" ? 0.35f + 0.3f * soft + 0.35f * p.edge : p.crack * Smooth(0.45f, 0.95f, p.crack) * Clamp(0.75f + 0.6f * soft, 0, 1));
        if (light > 0 && v.kind != "crystal") {  // (embers in its cracks)
          const float hot[3] = {1, 0.33f, 0.06f}, t = std::min(1.0f, 1.3f * light);
          for (int i = 0; i < 3; ++i) colour[i] += (hot[i] - colour[i]) * t;
        }
        const uint8_t albedo[4] = {byte(colour[2]), byte(colour[1]), byte(colour[0]), 255}, normal[4] = {0, byte(told.x * 0.5f + 0.5f), 0, byte(told.y * 0.5f + 0.5f)};
        const uint8_t spec[4] = {byte(light), byte(rough), 0, 0}, ao[4] = {byte(open), byte(open), byte(open), 255};
        std::copy(albedo, albedo + 4, &out->albedo[to]);
        std::copy(normal, normal + 4, &out->normal[to]);
        std::copy(spec, spec + 4, &out->spec[to]);
        std::copy(ao, ao + 4, &out->ao[to]);
      }
    });
  }
}

// ---- the files

void Put(std::string* out, const void* data, size_t size) { out->append(static_cast<const char*>(data), size); }

std::string Scm(const Level& level) {
  std::string f(48, '\0');
  auto part = [&f](const char* tag) {
    while ((f.size() + 4) % 32) f += '\xC5';
    f += tag;
    return static_cast<int32_t>(f.size());
  };
  const int32_t name = part("NAME");
  f.append("rock", 5);
  const int32_t bones = part("SKEL");
  const float rest[23] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};  // the inverse rest, the place, the turn (w first)
  const int32_t more[4] = {name, -1, 0, 0};
  Put(&f, rest, sizeof rest);
  Put(&f, more, sizeof more);
  const int32_t vertices = part("VTXL");
  Put(&f, level.vertices.data(), level.vertices.size() * sizeof(render::ScmVertex));
  const int32_t indices = part("TRIS");
  Put(&f, level.indices.data(), level.indices.size() * 2);
  const int32_t info = part("INFO");
  f.append("Takumi rock", 12);
  const int32_t head[11] = {5, bones, 1, vertices, 0, static_cast<int32_t>(level.vertices.size()), indices, static_cast<int32_t>(level.indices.size()), info, static_cast<int32_t>(f.size()) - info, 1};
  std::memcpy(f.data(), "MODL", 4);
  std::memcpy(f.data() + 4, head, sizeof head);
  return f;
}

std::vector<uint8_t> Half(const std::vector<uint8_t>& from, int size) {
  const int n = size / 2;
  std::vector<uint8_t> to(from.size() / 4);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x)
      for (int c = 0; c < 4; ++c) {
        const uint8_t* at = &from[static_cast<size_t>((2 * y * size + 2 * x) * 4 + c)];
        to[static_cast<size_t>((y * n + x) * 4 + c)] = static_cast<uint8_t>((at[0] + at[4] + at[size * 4] + at[size * 4 + 4] + 2) / 4);
      }
  return to;
}

std::string Dds(std::vector<uint8_t> bgra, int size) {  // 32 bits a texel, all its sizes
  uint32_t h[32] = {0x20534444, 124, 0x2100F, static_cast<uint32_t>(size), static_cast<uint32_t>(size), static_cast<uint32_t>(size * 4)};
  while (size >> h[7]) ++h[7];
  h[19] = 32, h[20] = 0x41, h[22] = 32, h[23] = 0xFF0000, h[24] = 0xFF00, h[25] = 0xFF, h[26] = 0xFF000000, h[27] = 0x401008;
  std::string out;
  Put(&out, h, sizeof h);
  for (;; size /= 2) {
    Put(&out, bgra.data(), bgra.size());
    if (size == 1) return out;
    bgra = Half(bgra, size);
  }
}

std::string Blueprint(const RockValues& v, const std::string& name, Vec3 lo, Vec3 hi) {
  const float wide = hi.x - lo.x, deep = hi.z - lo.z, tall = hi.y, far = Clamp(std::max({wide, deep, tall}) / 1.6f, 0.5f, 4);
  const bool small = v.kind == "pebbles" || v.kind == "scree";  // (nothing to build round or to take the mass of)
  const float cutoffs[4] = {60 * far, 140 * far, 320 * far, far > 2 ? 1800.0f : 700 * far};
  char line[600];
  std::string t = "PropBlueprint {\n    Categories = {\n";
  if (!small) t += "        'OBSTRUCTSBUILDING',\n        'RECLAIMABLE',\n";
  t += "    },\n    Defense = {\n        Health = 50,\n        MaxHealth = 50,\n    },\n    Display = {\n        Mesh = {\n            IconFadeInZoom = 4,\n            LODs = {\n";
  const char* n = name.c_str();
  for (int i = 0; i < 4; ++i) {
    std::snprintf(line, sizeof line,
                  "                {\n                    MeshName = '%s_lod%d.scm',\n                    AlbedoName = '%s_albedo.dds',\n                    NormalsName = '%s_normal.dds',\n"
                  "                    SpecularName = '%s_spec.dds',\n                    SecondaryName = '%s_ao.dds',\n                    LODCutoff = %.0f,\n                    ShaderName = 'LabPBR',\n                },\n",
                  n, i, n, n, n, n, static_cast<double>(cutoffs[i]));
    t += line;
  }
  const double mass = small ? 0 : std::min(60.0, 1.2 * static_cast<double>(wide * deep * tall));
  std::snprintf(line, sizeof line,
                "            },\n        },\n        UniformScale = 1,\n    },\n    Economy = {\n        ReclaimEnergyMax = 0,\n        ReclaimMassMax = %.1f,\n        ReclaimTime = %.0f,\n    },\n"
                "    Interface = {\n        HelpText = 'Rock',\n    },\n    Physics = {\n        BlockPath = false,\n    },\n    CollisionOffsetY = %.3f,\n    SizeX = %.2f,\n    SizeY = %.2f,\n    SizeZ = %.2f,\n}\n",
                mass, std::max(1.0, mass * 2.5), static_cast<double>(lo.y), static_cast<double>(wide), static_cast<double>(hi.y - lo.y), static_cast<double>(deep));
  return t + line;
}

// The size of a file's picture about 1024 wide, as RGBA.
bool Picture(const std::string& dds, std::vector<uint8_t>* out, int* size) {
  render::DdsImage image;
  std::string why;
  if (!render::ParseDds(dds, &image, &why) || image.cube || image.width != image.height || (image.width & (image.width - 1))) return false;
  const size_t unit = static_cast<size_t>(render::gfx::BytesPerPixelOrBlock(image.format));
  for (; image.mips > 1 && image.width > 1024; image.width /= 2, image.height /= 2, --image.mips) {
    const size_t side = static_cast<size_t>(image.width), bytes = render::gfx::IsBlockCompressed(image.format) ? (side / 4) * (side / 4) * unit : side * side * unit;
    if (bytes >= image.dataSize) return false;
    image.data += bytes, image.dataSize -= bytes;
  }
  *size = image.width;
  const size_t side = static_cast<size_t>(image.width);
  if (image.format != render::gfx::Format::BC7) return render::DecodeRgba(image, 0, out) && out->size() == side * side * 4;
  if (side < 4 || side * side > image.dataSize) return false;
  std::vector<uint32_t> texels(side * side);
  moho::ui::DecodeBc7(image.data, image.width, image.height, texels.data());
  out->clear();
  for (const uint32_t t : texels)
    for (const int shift : {16, 8, 0, 24}) out->push_back(static_cast<uint8_t>(t >> shift));
  return true;
}

}  // namespace

bool ReadRockSurface(const std::string& name, const std::string& albedo, const std::string& arh, RockSurface* out) {
  std::vector<uint8_t> colour, more;
  int size = 0, other = 0;
  if (!Picture(albedo, &colour, &size) || !Picture(arh, &more, &other) || other != size) return false;
  *out = {};
  out->name = name;
  if (name == "setonsr_rock") out->tile = 9;  // (a whole cliff's face: 50 m of it)
  const size_t all = static_cast<size_t>(size) * static_cast<size_t>(size);
  RockSurface::Level l{size, std::vector<float>(all * 5)};
  for (size_t i = 0; i < all; ++i) {
    for (size_t k = 0; k < 3; ++k) l.texels[i * 5 + k] = static_cast<float>(colour[i * 4 + k]) / 255;
    l.texels[i * 5 + 3] = static_cast<float>(more[i * 4 + 1]) / 255, l.texels[i * 5 + 4] = static_cast<float>(more[i * 4 + 2]) / 255;
  }
  out->levels.push_back(std::move(l));
  while (out->levels.back().size > 8) {
    const RockSurface::Level& from = out->levels.back();
    const int n = from.size / 2, line = from.size * 5;
    RockSurface::Level half{n, std::vector<float>(static_cast<size_t>(n * n * 5))};
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x)
        for (int k = 0; k < 5; ++k) {
          const float* at = &from.texels[static_cast<size_t>(2 * y * line + 2 * x * 5 + k)];
          half.texels[static_cast<size_t>((y * n + x) * 5 + k)] = 0.25f * (at[0] + at[5] + at[line] + at[line + 5]);
        }
    out->levels.push_back(std::move(half));
  }
  return true;
}

RockFiles MakeRock(const RockValues& v, const RockSurface& surface, const RockSurface* ground, const std::string& name, bool draft) {
  std::vector<Stone> stones = Stones(v);
  if (stones.size() == 1) Fit(&stones[0], v);
  else if (v.kind != "pebbles") FitAll(&stones, v);
  std::stable_partition(stones.begin(), stones.end(), [](const Stone& s) { return !s.twin; });
  const bool plain = v.kind == "boulder" || v.kind == "slab" || v.kind == "pebbles";
  const int texture = draft ? 512 : plain ? 1024 : 2048;
  static const struct {
    const char* kind;
    int wanted[4];
  } budgets[] = {{"pebbles", {1800, 630, 252, 126}}, {"boulder", {2500, 800, 200, 60}}, {"slab", {2500, 800, 200, 60}}, {"group", {5000, 1700, 560, 130}}, {"scree", {7000, 3000, 1300, 320}}, {"columns", {5000, 2000, 800, 380}}, {"crystal", {3000, 1300, 560, 150}}, {"", {6000, 2000, 560, 140}}};
  const int* wanted = budgets[0].wanted;
  for (const auto& b : budgets)
    if (wanted = b.wanted; v.kind == b.kind) break;
  // (each stone by itself, all at once)
  struct Part {
    Mesh mesh;
    std::vector<Mesh::Triangle> triangles[4];
  };
  std::vector<Part> parts(stones.size());
  render::Jobs::Shared().Run(static_cast<int>(stones.size()), [&](int i) {
    const Stone& s = stones[static_cast<size_t>(i)];
    Part& part = parts[static_cast<size_t>(i)];
    Thinner thin(FineMesh(s, draft ? std::max(6, s.grid / 2) : s.grid));
    for (int k = 0; k < 4; ++k) {
      float all = 0;
      for (const Stone& o : stones) all += k == 3 && o.small ? 0 : o.share;
      thin.To(std::max(12, static_cast<int>(static_cast<float>(wanted[k]) * s.share / all)));
      part.triangles[k] = thin.Triangles();
      if (k == 3) part.mesh = thin.Whole();
    }
  });
  Level levels[4];
  size_t own = 0;  // the first level's indices that are no twin's
  for (size_t i = 0; i < stones.size(); ++i) {
    const Sheet sheet = SheetOf(stones[i]);
    for (int k = 0; k < 4; ++k)
      if (k < 3 || !stones[i].small) AddTo(&levels[k], stones[i], sheet, parts[i].mesh, parts[i].triangles[k]);
    if (!stones[i].twin) own = levels[0].indices.size();
  }
  Baked baked;
  for (std::vector<uint8_t>* b : {&baked.albedo, &baked.normal, &baked.spec, &baked.ao}) b->assign(static_cast<size_t>(texture) * static_cast<size_t>(texture) * 4, 128);
  const std::vector<Frame> frames = Frames(levels[0], own, texture);
  for (const Stone& s : stones)
    if (!s.twin) BakeStone(s, frames, v, surface, ground, texture, &baked);
  RockFiles out;
  out.texture = texture;
  Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  for (const render::ScmVertex& p : levels[0].vertices) {
    lo = {std::min(lo.x, p.position[0]), std::min(lo.y, p.position[1]), std::min(lo.z, p.position[2])};
    hi = {std::max(hi.x, p.position[0]), std::max(hi.y, p.position[1]), std::max(hi.z, p.position[2])};
  }
  out.size[0] = hi.x - lo.x, out.size[1] = hi.y, out.size[2] = hi.z - lo.z;
  for (int k = 0; k < 4; ++k) {
    out.files.emplace_back(name + "_lod" + std::to_string(k) + ".scm", Scm(levels[k]));
    out.triangles.push_back(static_cast<int>(levels[k].indices.size() / 3));
  }
  std::string textures[4];
  render::Jobs::Shared().Run(4, [&](int i) {
    textures[i] = i == 0 ? Dds(std::move(baked.albedo), texture) : i == 1 ? Dds(std::move(baked.normal), texture) : Dds(Half(i == 2 ? baked.spec : baked.ao, texture), texture / 2);
  });
  static const char* const kinds[4] = {"_albedo.dds", "_normal.dds", "_spec.dds", "_ao.dds"};
  for (int i = 0; i < 4; ++i) out.files.emplace_back(name + kinds[i], std::move(textures[i]));
  out.files.emplace_back(name + "_prop.bp", Blueprint(v, name, lo, hi));
  return out;
}

}  // namespace maptool
