// (unit_finish.h; the numbers are from visuals' trial on the Fatboy)
#include "unit_finish.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "unit_faces.h"

namespace maptool {

using render::Vec3;

bool FinishPreset(const std::string& name, MetalFinish* f) {
  const int on = f->on, seed = f->seed;
  *f = {};
  f->on = on, f->seed = seed;
  auto set = [](float* to, float r, float g, float b) { to[0] = r, to[1] = g, to[2] = b; };
  if (name == "uef") return true;  // worn blue steel
  if (name == "cybran") {          // black armour, cleaner, its edges dark steel with a little warmth
    f->blotches = 0.9f, f->hue = 0.5f, f->grain = 0.8f, f->chips = 0.75f, f->width = 0.8f, f->grime = 0.8f, f->scratches = 1.2f, f->sharpen = 0.7f;
    return set(f->steel, 0.42f, 0.41f, 0.42f), set(f->cast, 1, -0.2f, -0.3f), true;
  }
  if (name == "aeon") {  // polished, hardly worn
    f->blotches = 0.5f, f->hue = 0.7f, f->grain = 0.4f, f->chips = 0.25f, f->grime = 0.5f, f->scratches = 0.3f, f->sharpen = 0.5f;
    return set(f->steel, 0.80f, 0.82f, 0.80f), set(f->cast, -0.4f, 0.8f, 0.1f), true;
  }
  if (name == "seraphim") {  // a smooth alloy that plays in colour
    f->blotches = 0.6f, f->hue = 1.8f, f->grain = 0.2f, f->chips = 0.1f, f->grime = 0.4f, f->scratches = 0.15f, f->shine = 1.4f, f->sharpen = 0.4f;
    return set(f->steel, 0.75f, 0.78f, 0.86f), set(f->cast, 0.7f, -0.6f, 1), true;
  }
  return false;
}

static uint32_t Hash(int x, int y, int z, uint32_t seed) {
  uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(y) * 0x85EBCA77u ^ static_cast<uint32_t>(z) * 0xC2B2AE3Du ^ seed * 0x27D4EB2Fu;
  h = (h ^ h >> 15) * 0x2C1B3C6Du, h = (h ^ h >> 12) * 0x297A2D39u;
  return h ^ h >> 15;
}

// Soft noise about 0, mostly within -2 and 2.
static float Noise(float x, float y, float z, uint32_t seed) {
  const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
  const int ix = static_cast<int>(fx), iy = static_cast<int>(fy), iz = static_cast<int>(fz);
  x -= fx, y -= fy, z -= fz;
  auto ease = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
  auto corner = [&](int a, int b, int c) {
    const uint32_t h = Hash(ix + a, iy + b, iz + c, seed);
    const float px = x - static_cast<float>(a), py = y - static_cast<float>(b), pz = z - static_cast<float>(c), u = (h & 15) < 8 ? px : py, v = (h & 15) < 4 ? py : (h & 15) == 12 || (h & 15) == 14 ? px : pz;
    return (h & 16 ? -u : u) + (h & 32 ? -v : v);
  };
  const float u = ease(x), v = ease(y), w = ease(z);
  auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  return 3.6f * mix(mix(mix(corner(0, 0, 0), corner(1, 0, 0), u), mix(corner(0, 1, 0), corner(1, 1, 0), u), v), mix(mix(corner(0, 0, 1), corner(1, 0, 1), u), mix(corner(0, 1, 1), corner(1, 1, 1), u), v), w);
}

static float Share(float v) { return std::clamp(v, 0.0f, 1.0f); }

FinishSpot FinishAt(const MetalFinish& f, const UnitFace* face, int number, Vec3 at, Vec3 n, float texel, float unit, float roughness, float metal) {
  FinishSpot o;
  const uint32_t seed = static_cast<uint32_t>(f.seed) * 7919u, own = seed + static_cast<uint32_t>(number + 1) * 31u;
  const float one = 1 / (unit * f.scale), seen = texel * one;  // a pixel, in the patterns' measure
  auto patch = [&](Vec3 p, float size, uint32_t s) {  // (what a pixel cannot show fades)
    const float k = one / (size * 2.2f), in = Share(size * 2.2f / std::max(seen, 1e-6f) * 0.5f - 0.6f);
    return in > 0 ? in * Noise(p.x * k, p.y * k, p.z * k, s) : 0.0f;
  };
  const float b1 = patch(at, 0.9f, seed + 1), b2 = patch(at, 0.26f, seed + 2), b3 = patch(at, 0.07f, seed + 3);
  // the grain runs along a plate's longer side; on what is no plate, along the unit
  const Vec3 way = face ? (face->wide >= face->high ? face->across : face->up) : Vec3{0, 0, 1};
  const float fine = std::max(0.035f, seen * 2.2f);
  auto grain = [&](Vec3 p) {
    const float along = Dot(p, way) * one;
    const Vec3 across = p * one - way * along;
    return Noise(across.x / fine + way.x * along / 0.6f, across.y / fine + way.y * along / 0.6f, across.z / fine + way.z * along / 0.6f, own);
  };
  const float g = f.grain > 0 ? grain(at) : 0;
  // how far it is to the nearest edge that stands out, and to the nearest corner with another surface
  float edge = 1e9f, corner = 1e9f, scratch = 0;
  if (face) {
    const Vec3 v = at - face->middle;
    const float x = Dot(v, face->across), y = Dot(v, face->up);
    for (const FaceEdge& e : face->edges) {
      const float ex = e.b[0] - e.a[0], ey = e.b[1] - e.a[1], wx = x - e.a[0], wy = y - e.a[1], t = Share((wx * ex + wy * ey) / std::max(ex * ex + ey * ey, 1e-20f)), d = std::hypot(wx - ex * t, wy - ey * t) * one;
      (e.out ? edge : corner) = std::min(e.out ? edge : corner, d);
    }
    constexpr float kCell = 0.5f;
    const float sx = x * one / kCell, sy = y * one / kCell, thin = std::max(0.007f, seen * 0.6f);
    for (int k = 0; k < 9 && f.scratches > 0; ++k) {
      const int cx = static_cast<int>(std::floor(sx)) + k % 3 - 1, cy = static_cast<int>(std::floor(sy)) + k / 3 - 1;
      const uint32_t h = Hash(cx, cy, number, seed + 9);
      if (static_cast<float>(h & 255) > 140 * f.scratches) continue;
      auto part = [&](int shift) { return static_cast<float>(h >> shift & 63) / 63; };
      const float angle = part(8) * 3.14159f, half = (0.04f + 0.18f * part(14) * part(14)), dx = (sx - static_cast<float>(cx) - part(20)) * kCell, dy = (sy - static_cast<float>(cy) - part(26)) * kCell;
      const float l = dx * std::cos(angle) + dy * std::sin(angle), away = std::fabs(dy * std::cos(angle) - dx * std::sin(angle));
      if (std::fabs(l) < half && away < thin) scratch = std::max(scratch, (1 - away / thin) * (1 - std::fabs(l) / half) * (0.35f + 0.65f * part(11)) * std::min(1.0f, 0.007f / thin * 1.5f));
    }
  }
  const float light = f.blotches * (0.10f * b1 + 0.085f * b2 + 0.05f * b3) + f.grain * 0.085f * g, hue = f.hue * 0.028f * (b2 * 0.6f + b1 * 0.4f);
  const float grime = Share(f.grime * std::max(std::exp(-edge / 0.13f), std::min(1.6f * std::exp(-corner / 0.16f), 1.5f)) * Share(0.55f + 0.45f * b2));
  const float soft = std::max(0.014f, seen * 0.8f), wide = 0.030f * f.width * (1 + 0.55f * b2 + 0.55f * b3);
  const float chip = Share((wide - edge) / soft + 0.3f) * 0.80f * std::min(f.chips, 1.2f);
  const float spot = Share((b3 * 0.6f + b2 * 0.6f - 2.15f + 0.9f * std::exp(-edge / 0.16f)) / 0.25f) * 0.6f * f.chips;
  o.bare = Share(chip + spot);
  for (int c = 0; c < 3; ++c) o.tint[c] = std::clamp((1 + light + hue * f.cast[c]) * (1 - 0.38f * grime) * (1 + 0.9f * scratch), 0.0f, 1.99f);
  const float base = roughness >= 0 ? roughness : 0.48f;
  o.rough = std::clamp(base + f.shine * (0.05f * b1 + 0.05f * b2 + 0.03f * g + 0.14f * grime - 0.08f * scratch) - 0.12f * o.bare, 0.12f, 0.9f);
  o.metal = (metal >= 0 ? metal : 0.5f) * (1 - o.bare) + 0.72f * o.bare;
  o.cover = std::max(roughness >= 0 || metal >= 0 ? 1.0f : 0.45f * std::min(f.shine, 1.5f), o.bare);
  if (f.relief > 0 && f.grain > 0) {
    const Vec3 a = face ? face->across : Normalize(Cross(std::fabs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n)), b = Cross(n, a);
    const float step = fine * 0.5f / one, deep = 0.035f * f.relief * f.grain;
    o.slope = a * ((grain(at + a * step) - g) * deep) + b * ((grain(at + b * step) - g) * deep);
  }
  return o;
}

}  // namespace maptool
