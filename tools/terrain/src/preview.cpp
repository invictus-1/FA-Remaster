// Pictures without the game: from any place, and from straight above. For judging shape, not colour.
#include <cstdio>
#include <cstring>

#include "land.h"
#include "zlib.h"

namespace terrain {
namespace {
struct V { float x, y, z; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
V operator*(V a, V b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Unit(V a) { return a * (1 / std::sqrt(std::max(1e-12f, Dot(a, a)))); }
V Mix3(V a, V b, float t) { return a * (1 - t) + b * t; }
const V kSun = Unit({-0.62f, 0.60f, 0.50f});  // from the south-west, as the camera of most views
const V kSunLight = {2.75f, 2.45f, 2.05f}, kSky = {0.42f, 0.55f, 0.78f}, kHaze = {0.60f, 0.70f, 0.82f};
// What each ground looks like from far, linear light.
const V kColor[9] = {{0.085f, 0.115f, 0.035f}, {0.20f, 0.185f, 0.165f}, {0.27f, 0.245f, 0.21f}, {0.29f, 0.27f, 0.24f}, {0.19f, 0.165f, 0.075f},
                     {0.075f, 0.068f, 0.035f}, {0.46f, 0.39f, 0.27f}, {0.30f, 0.28f, 0.25f}, {0.80f, 0.83f, 0.88f}};

struct Scene {
  const Land& land;
  const Maps* maps;
  Field g, sun;  // ground; 0 in shadow .. 1 lit
  float top = 0;
  bool clay;
  Scene(const Land& l, const Maps* m, bool c) : land(l), maps(m), g(l.Ground()), sun(l.a), clay(c) {
    for (float h : g.v) top = std::max(top, h);
    const Area& a = g.a;
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          float h = g.at(i, j), lit = 1;
          if (h < l.water) h = l.water;
          const float flat = std::hypot(kSun.x, kSun.z);
          for (float d = float(a.cell); ; d += float(a.cell) * 0.9f + d * 0.004f) {
            const float y = h + 0.03f + d * kSun.y / flat;
            if (y > top) break;
            const double x = a.X(i) + d * kSun.x / flat, z = a.Z(j) + d * kSun.z / flat;
            if (x < a.X(0) || z < a.Z(0) || x > a.X(a.nx - 1) || z > a.Z(a.nz - 1)) break;
            const float over = (y - Sample(g, x, z)) / (0.02f * d + 0.05f);  // a soft rim
            lit = std::min(lit, Clamp01(0.5f + 0.5f * over));
            if (lit <= 0) break;
          }
          sun.at(i, j) = lit;
        }
    });
  }
  V Normal(double x, double z) const {
    const double e = g.a.cell;
    const float ex = (SampleSmooth(g, x + e, z) - SampleSmooth(g, x - e, z)) / float(2 * e), ez = (SampleSmooth(g, x, z + e) - SampleSmooth(g, x, z - e)) / float(2 * e);
    return Unit({-ex, 1, -ez});
  }
  V Ground(double x, double z, float h) const {
    V n = Normal(x, z), c = {0.36f, 0.34f, 0.32f};
    if (!clay && maps) {
      c = {0, 0, 0};
      for (int k = 0; k < 9; k++) c = c + kColor[k] * Sample(maps->share[k], x, z);
      const float r = Sample(maps->share[1], x, z) + Sample(maps->share[2], x, z);
      if (r > 0.02f && land.beds.on) {  // the beds show in bare rock
        const float hard = land.beds.Hard(x, z, h + 0.4f * Noise(x / 2.5, z / 2.5, 5));
        c = Mix3(c, c * (0.82f + 0.36f * hard), r);
      }
      c = c * (1 + 0.22f * Fbm(x / 3.1, z / 3.1, 77, 4) + 0.12f * Fbm(x / 30, z / 30, 78, 3));
    }
    const float open = maps ? Sample(maps->sun, x, z) : 1;
    const float direct = std::max(0.0f, Dot(n, kSun)) * Sample(sun, x, z);
    V light = kSunLight * direct + kSky * (open * open * (0.55f + 0.45f * n.y)) + V{0.16f, 0.14f, 0.11f} * (open * 0.6f);
    return c * light;
  }
  V Sky(V d) const {
    float t = std::pow(Clamp01(1 - std::max(0.0f, d.y)), 3.0f);
    return Mix3({0.20f, 0.36f, 0.68f}, {0.72f, 0.80f, 0.88f}, t);
  }
  V Water(double x, double z, V dir) const {
    const float depth = std::max(0.0f, land.water - Sample(g, x, z));
    V n = Unit({0.05f * Fbm(x / 5, z / 5, 90, 3), 1, 0.05f * Fbm(x / 5, z / 5, 91, 3)});
    V bed = Ground(x, z, land.water - depth);
    V see = {std::exp(-depth * 0.55f), std::exp(-depth * 0.20f), std::exp(-depth * 0.16f)};
    const float lit = 0.35f + 0.65f * Sample(sun, x, z);
    V body = bed * see + V{0.012f, 0.075f, 0.105f} * (lit * (1 - std::exp(-depth * 0.3f)));
    const float c = std::max(0.0f, -Dot(dir, n));
    const float f = 0.02f + 0.98f * std::pow(1 - c, 5.0f);
    V r = {dir.x + 2 * c * n.x, std::fabs(dir.y + 2 * c * n.y), dir.z + 2 * c * n.z};
    return Mix3(body, Sky(Unit(r)), f);
  }
};
uint8_t Out(float v) {
  v *= 0.52f;
  v = std::pow(std::max(0.0f, v), 1.4f);
  v = v / (v + 0.25f);  // bright places run out softly, as on film
  return uint8_t(std::lround(255 * std::pow(Clamp01(v), 1 / 2.2f)));
}
}  // namespace

bool WritePng(const std::string& path, int w, int h, int channels, const uint8_t* pixels, int bits) {
  const size_t row = size_t(w) * channels * (bits / 8);
  std::vector<uint8_t> raw((row + 1) * h);
  for (int y = 0; y < h; y++) {  // each row as the difference to the one above
    raw[y * (row + 1)] = 2;
    for (size_t i = 0; i < row; i++) raw[y * (row + 1) + 1 + i] = uint8_t(pixels[y * row + i] - (y ? pixels[(y - 1) * row + i] : 0));
  }
  z_stream s{};
  if (deflateInit(&s, 4) != Z_OK) return false;
  std::vector<uint8_t> z(deflateBound(&s, uLong(raw.size())));
  s.next_in = raw.data(); s.avail_in = uInt(raw.size());
  s.next_out = z.data(); s.avail_out = uInt(z.size());
  const bool whole = deflate(&s, Z_FINISH) == Z_STREAM_END;
  const size_t size = s.total_out;
  deflateEnd(&s);
  if (!whole) return false;
  std::string f;
  auto be = [](uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; };
  auto chunk = [&](const char* name, const uint8_t* data, uint32_t n) {
    uint8_t b[4];
    be(b, n);
    f.append(reinterpret_cast<const char*>(b), 4);
    f.append(name, 4);
    if (n) f.append(reinterpret_cast<const char*>(data), n);
    uLong c = crc32(0, reinterpret_cast<const Bytef*>(name), 4);
    if (n) c = crc32(c, data, n);
    be(b, uint32_t(c));
    f.append(reinterpret_cast<const char*>(b), 4);
  };
  f.append("\x89PNG\r\n\x1a\n", 8);
  uint8_t head[13] = {};
  be(head, w); be(head + 4, h);
  head[8] = uint8_t(bits);
  head[9] = channels == 1 ? 0 : channels == 3 ? 2 : 6;
  chunk("IHDR", head, 13);
  chunk("IDAT", z.data(), uint32_t(size));
  chunk("IEND", nullptr, 0);
  try { WriteWhole(path, f.data(), f.size()); } catch (const std::exception&) { return false; }
  return true;
}

void DrawView(const std::string& png, const Land& land, const Maps* maps, const View& v, int w, int h, bool clay) {
  Scene s(land, maps, clay);
  const Area& a = land.a;
  // heading 0 looks north, 90 east; pitch is how far the view looks down; distance to the place looked at
  const float turn = float(v.heading * 0.017453293), tip = float(v.pitch * 0.017453293);
  const V look = {std::sin(turn) * std::cos(tip), -std::sin(tip), -std::cos(turn) * std::cos(tip)};
  const V right = Unit({-look.z, 0, look.x}), up = {right.y * look.z - right.z * look.y, right.z * look.x - right.x * look.z, right.x * look.y - right.y * look.x};
  const V up2 = up.y < 0 ? up * -1.0f : up;
  const float at = std::max(land.water, Sample(s.g, v.x, v.z));
  const V eye = V{float(v.x), at, float(v.z)} + look * float(-v.distance);
  const float wide = 0.41421f;  // half of 45 degrees, upright
  std::vector<uint8_t> out(size_t(w) * h * 3);
  Parallel(h, [&](int from, int to) {
    for (int y = from; y < to; y++)
      for (int x = 0; x < w; x++) {
        V sum = {0, 0, 0};
        for (int k = 0; k < 4; k++) {
          const float px = (2 * (x + 0.25f + 0.5f * (k & 1)) / w - 1) * wide * w / h, py = (1 - 2 * (y + 0.25f + 0.5f * (k >> 1)) / h) * wide;
          const V d = Unit(look + right * px + up2 * py);
          float t = 0;
          if (eye.y > s.top && d.y < 0) t = (s.top - eye.y) / d.y;
          V c = s.Sky(d);
          float before = t;
          bool hit = false, wet = false;
          for (int n = 0; n < 6000 && t < 3000; n++) {
            const V p = eye + d * t;
            if (p.y > s.top + 0.1f && d.y >= 0) break;
            const bool inside = p.x >= a.X(0) && p.z >= a.Z(0) && p.x <= a.X(a.nx - 1) && p.z <= a.Z(a.nz - 1);
            const float gh = inside ? Sample(s.g, p.x, p.z) : land.water - 20;
            if (p.y < gh) { hit = true; break; }
            if (p.y < land.water) { wet = true; break; }
            before = t;
            t += std::max(float(a.cell) * 0.35f, 0.28f * std::min(p.y - gh, 60.0f)) + t * 0.0002f;
          }
          if (hit || wet) {
            if (hit) {
              float lo = before, hi = t;
              for (int n = 0; n < 9; n++) {
                float m = 0.5f * (lo + hi);
                V p = eye + d * m;
                (p.y < Sample(s.g, p.x, p.z) ? hi : lo) = m;
              }
              t = hi;
            }
            V p = eye + d * t;
            if (p.y < land.water) { t = (land.water - eye.y) / d.y; p = eye + d * t; wet = true; hit = false; }
            const bool inside = p.x >= a.X(0) && p.z >= a.Z(0) && p.x <= a.X(a.nx - 1) && p.z <= a.Z(a.nz - 1);
            if (wet) c = inside ? s.Water(p.x, p.z, d) : Mix3({0.012f, 0.075f, 0.105f}, s.Sky({d.x, -d.y, d.z}), 0.02f + 0.98f * std::pow(1 + d.y, 5.0f));
            else c = s.Ground(p.x, p.z, p.y);
            c = Mix3(kHaze, c, std::exp(-t * 0.00042f));
          }
          sum = sum + c;
        }
        uint8_t* o = &out[(size_t(y) * w + x) * 3];
        o[0] = Out(sum.x / 4); o[1] = Out(sum.y / 4); o[2] = Out(sum.z / 4);
      }
  });
  if (!WritePng(png, w, h, 3, out.data())) throw std::runtime_error("cannot write " + png);
}

void DrawPlan(const std::string& png, const Land& land, const Maps* maps, const Area& part, int size, bool clay) {
  Scene s(land, maps, clay);
  const double span = (part.nx - 1) * part.cell, high = (part.nz - 1) * part.cell;
  const int w = size, h = int(std::lround(size * high / span));
  std::vector<uint8_t> out(size_t(w) * h * 3);
  Parallel(h, [&](int from, int to) {
    for (int y = from; y < to; y++)
      for (int x = 0; x < w; x++) {
        const double px = part.x0 + (x + 0.5) * span / w, pz = part.z0 + (y + 0.5) * high / h;
        const float g = Sample(s.g, px, pz);
        V c = g < land.water ? s.Water(px, pz, {0, -1, 0}) : s.Ground(px, pz, g);
        uint8_t* o = &out[(size_t(y) * w + x) * 3];
        o[0] = Out(c.x); o[1] = Out(c.y); o[2] = Out(c.z);
      }
  });
  if (!WritePng(png, w, h, 3, out.data())) throw std::runtime_error("cannot write " + png);
}

}  // namespace terrain
