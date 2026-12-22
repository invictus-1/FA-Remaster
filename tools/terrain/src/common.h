// Shared by every step of the terrain tool: a grid of numbers over a piece of land, work shared between threads, and
// noise that depends on the place and the seed only (so it stays the same when the area or the fineness changes).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace terrain {

// A rectangle of land, a point every `cell` world units; x to the east, z to the south (row 0 is the northern edge).
struct Area {
  double x0 = 0, z0 = 0, cell = 1;
  int nx = 0, nz = 0;  // points, not cells
  double X(int i) const { return x0 + i * cell; }
  double Z(int j) const { return z0 + j * cell; }
  size_t size() const { return size_t(nx) * nz; }
};

template <class T>
struct Grid {
  Area a;
  std::vector<T> v;
  Grid() = default;
  explicit Grid(const Area& area, T fill = T()) : a(area), v(area.size(), fill) {}
  T& at(int i, int j) { return v[size_t(j) * a.nx + i]; }
  const T& at(int i, int j) const { return v[size_t(j) * a.nx + i]; }
  // Held to the edge outside.
  const T& Near(int i, int j) const { return at(std::clamp(i, 0, a.nx - 1), std::clamp(j, 0, a.nz - 1)); }
};
using Field = Grid<float>;

// The value between the points: straight lines, or a smooth curve through them (Catmull-Rom).
float Sample(const Field& f, double x, double z);
float SampleSmooth(const Field& f, double x, double z);
// The same land at another fineness.
Field Resample(const Field& f, const Area& to);

void SetThreads(int n);
int Threads();
// Calls fn(first, last) for pieces of 0..count, shared out in fixed pieces: the result never depends on who does what
// as long as a piece writes only its own rows.
void Parallel(int count, const std::function<void(int, int)>& fn);

inline float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline float Smooth(float a, float b, float v) {  // 0 at a, 1 at b
  if (a == b) return v < a ? 0.0f : 1.0f;
  float t = Clamp01((v - a) / (b - a));
  return t * t * (3 - 2 * t);
}
inline float Mix(float a, float b, float t) { return a + (b - a) * t; }

// Writes a whole file or throws: under another name first, so that a failure never leaves half a file.
void WriteWhole(const std::string& path, const void* data, size_t size);

uint32_t Hash(int32_t x, int32_t y, uint32_t seed);
inline float Hash01(int32_t x, int32_t y, uint32_t seed) { return Hash(x, y, seed) * (1.0f / 4294967296.0f); }
// Gradient noise, about -1..1, one bump per unit of x and z.
float Noise(double x, double z, uint32_t seed);
// Octaves of it, each half as large (gain) and twice as fine; about -1..1.
float Fbm(double x, double z, uint32_t seed, int octaves, float gain = 0.5f);
// Sharp crests: 0..1.
float Ridged(double x, double z, uint32_t seed, int octaves, float gain = 0.5f);

// A fair map is the same turned half round its middle (x, z). Fields for it are made of two reads, here and at the turned
// place, that go over into each other along the middle line; far outside the map the land may differ again.
struct Turn {
  bool on = false;
  double x = 512, z = 512;
  double half = 512, let = 140;  // the map's half size, and over how many units outside it the land gets its own way
  // 1: only what is here counts; 0: only what is at the turned place.
  float Here(double px, double pz) const {
    if (!on) return 1;
    const float u = 1 - Smooth(-60, 60, float(pz - z));  // the turned place's number is 1 minus this
    return u + (1 - u) * Free(px, pz);
  }
  float Free(double px, double pz) const {  // 0 on the map, 1 where the land is free
    return on ? Smooth(10, float(let), float(std::max(std::fabs(px - x), std::fabs(pz - z)) - half)) : 1;
  }
  template <class F>
  float Even(double px, double pz, const F& f) const {  // the same at both places
    const float u = Here(px, pz);
    return u >= 1 ? f(px, pz) : u <= 0 ? f(2 * x - px, 2 * z - pz) : Mix(f(2 * x - px, 2 * z - pz), f(px, pz), u);
  }
  template <class F>
  float Odd(double px, double pz, const F& f) const {  // the opposite at the turned place: for shifts of a place
    const float u = Here(px, pz);
    return u >= 1 ? f(px, pz) : u <= 0 ? -f(2 * x - px, 2 * z - pz) : Mix(-f(2 * x - px, 2 * z - pz), f(px, pz), u);
  }
};
// Makes a field that is nearly the same turned round exactly so, on the map. Returns how far two places had differed.
struct Apart {
  float most = 0;
  size_t points = 0;  // more than 1 apart
};
Apart Even(const Turn& t, Field* f);

// Distance from every point where `in` is not 0 to the nearest one where it is 0, in world units (exact).
Field DistanceInside(const Grid<uint8_t>& in);
// A soft average over `radius` world units (three box passes, near a Gaussian).
Field Blur(const Field& f, double radius);

}  // namespace terrain
