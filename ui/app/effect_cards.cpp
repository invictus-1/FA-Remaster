// effect_cards.cpp - see effect_cards.h (ours).
#include "app/effect_cards.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace moho::ui::cards {
namespace {

using Plane = std::vector<float>;
constexpr float kPi = 3.14159265358979f;

float Clamp01(float x) { return std::min(1.0f, std::max(0.0f, x)); }

enum class Edge { Reflect, Nearest, Wrap };

// The place `i` of a line of `n` that goes on past its ends.
int Beyond(int i, int n, Edge edge) {
  if (i >= 0 && i < n) return i;
  if (edge == Edge::Nearest) return i < 0 ? 0 : n - 1;
  if (edge == Edge::Wrap) return ((i % n) + n) % n;
  const int two = 2 * n;
  i = ((i % two) + two) % two;
  return i < n ? i : two - 1 - i;
}

std::vector<float> Bell(float sigma) {
  const int r = static_cast<int>(4.0f * sigma + 0.5f);
  std::vector<float> k(static_cast<size_t>(2 * r + 1));
  double sum = 0;
  for (int i = -r; i <= r; ++i) sum += k[static_cast<size_t>(i + r)] = std::exp(-0.5f * static_cast<float>(i * i) / (sigma * sigma));
  for (float& x : k) x = static_cast<float>(x / sum);
  return k;
}

// Blurred along x, along y or both.
void Blur(Plane* p, int w, int h, float sigma, Edge edge, bool alongX = true, bool alongY = true) {
  const std::vector<float> k = Bell(sigma);
  const int r = static_cast<int>(k.size() / 2);
  if (r == 0) return;
  if (alongX) {
    std::vector<float> line(static_cast<size_t>(w + 2 * r));
    for (int y = 0; y < h; ++y) {
      float* row = p->data() + static_cast<size_t>(y) * w;
      for (int i = -r; i < w + r; ++i) line[static_cast<size_t>(i + r)] = row[Beyond(i, w, edge)];
      for (int x = 0; x < w; ++x) {
        const float* from = &line[static_cast<size_t>(x)];
        float sum = 0;
        for (int i = 0; i <= 2 * r; ++i) sum += from[i] * k[static_cast<size_t>(i)];
        row[x] = sum;
      }
    }
  }
  if (alongY) {
    Plane out(p->size());
    for (int y = 0; y < h; ++y) {
      float* to = out.data() + static_cast<size_t>(y) * w;
      for (int i = -r; i <= r; ++i) {
        const float* from = p->data() + static_cast<size_t>(Beyond(y + i, h, edge)) * w;
        const float f = k[static_cast<size_t>(i + r)];
        for (int x = 0; x < w; ++x) to[x] += from[x] * f;
      }
    }
    p->swap(out);
  }
}

Plane Blurred(Plane p, int w, int h, float sigma, Edge edge = Edge::Reflect) {
  Blur(&p, w, h, sigma, edge);
  return p;
}

// The slope from the two neighbours, one-sided at the ends.
void Slope(const Plane& p, int w, int h, Plane* gy, Plane* gx) {
  gy->resize(p.size()), gx->resize(p.size());
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const size_t at = static_cast<size_t>(y) * w + x;
      const int u = std::max(0, y - 1), d = std::min(h - 1, y + 1), l = std::max(0, x - 1), r = std::min(w - 1, x + 1);
      (*gy)[at] = d > u ? (p[static_cast<size_t>(d) * w + x] - p[static_cast<size_t>(u) * w + x]) / static_cast<float>(d - u) : 0;
      (*gx)[at] = r > l ? (p[static_cast<size_t>(y) * w + r] - p[static_cast<size_t>(y) * w + l]) / static_cast<float>(r - l) : 0;
    }
}

// Numbers by chance, the same for the same seed (splitmix64).
struct Chance {
  uint64_t s;
  explicit Chance(uint32_t seed) : s(0x9E3779B97F4A7C15ull * (seed + 1ull)) {}
  uint64_t Next() {
    uint64_t z = s += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  float Even() { return static_cast<float>(Next() >> 40) * (1.0f / 16777216.0f); }
};

void EvenOut(Plane* p) {  // spread 1
  double sum = 0, sq = 0;
  for (float x : *p) sum += x, sq += static_cast<double>(x) * x;
  const double n = static_cast<double>(p->size()), mean = sum / n;
  const float f = static_cast<float>(1.0 / std::sqrt(std::max(1e-20, sq / n - mean * mean)));
  for (float& x : *p) x *= f;
}

// Soft lumps of size `scale`, and `octaves` - 1 times finer ones on them; it repeats.
Plane Lumps(int w, int h, uint32_t seed, float scale, int octaves) {
  Chance chance(seed);
  Plane sum(static_cast<size_t>(w) * h);
  float strength = 1;
  for (int k = 0; k < octaves; ++k, strength *= 0.55f) {
    Plane one(sum.size());
    for (size_t i = 0; i < one.size(); i += 2) {
      const float r = std::sqrt(-2.0f * std::log(1.0f - chance.Even())), a = 2 * kPi * chance.Even();
      one[i] = r * std::cos(a);
      if (i + 1 < one.size()) one[i + 1] = r * std::sin(a);
    }
    Blur(&one, w, h, scale / static_cast<float>(1 << k), Edge::Wrap);
    EvenOut(&one);
    for (size_t i = 0; i < sum.size(); ++i) sum[i] += strength * one[i];
  }
  EvenOut(&sum);
  return sum;
}

// A line of numbers as the smooth curve (cubic B-spline) through them, `times` as fine; its ends go on level.
void FinerLine(const float* in, int n, int stride, int times, float* out, int outStride, std::vector<double>* room) {
  constexpr int kPad = 12;
  constexpr double kPole = -0.267949192431122706;  // sqrt(3) - 2
  std::vector<double>& c = *room;
  const int m = n + 2 * kPad;
  c.resize(static_cast<size_t>(m));
  for (int i = 0; i < m; ++i) c[static_cast<size_t>(i)] = 6.0 * in[static_cast<size_t>(std::clamp(i - kPad, 0, n - 1)) * stride];
  c[0] /= 1.0 - kPole;
  for (int i = 1; i < m; ++i) c[static_cast<size_t>(i)] += kPole * c[static_cast<size_t>(i - 1)];
  c[static_cast<size_t>(m - 1)] *= -kPole / (1.0 - kPole);
  for (int i = m - 2; i >= 0; --i) c[static_cast<size_t>(i)] = kPole * (c[static_cast<size_t>(i + 1)] - c[static_cast<size_t>(i)]);
  for (int i = 0; i < n * times; ++i) {
    const double x = (i + 0.5) / times - 0.5 + kPad, whole = std::floor(x), t = x - whole, u = 1 - t;
    const double* q = &c[static_cast<size_t>(whole) - 1];
    out[static_cast<size_t>(i) * outStride] =
        static_cast<float>((q[0] * u * u * u + q[1] * (4 - 6 * t * t + 3 * t * t * t) + q[2] * (4 - 6 * u * u + 3 * u * u * u) + q[3] * t * t * t) / 6.0);
  }
}

Plane Finer(const Plane& p, int w, int h, int times) {
  std::vector<double> room;
  Plane wide(static_cast<size_t>(w) * times * h), out(wide.size() * times);
  for (int y = 0; y < h; ++y) FinerLine(p.data() + static_cast<size_t>(y) * w, w, 1, times, wide.data() + static_cast<size_t>(y) * w * times, 1, &room);
  for (int x = 0; x < w * times; ++x) FinerLine(wide.data() + x, h, w * times, times, out.data() + x, w * times, &room);
  return out;
}

// Between the pixels by straight lines. `empty`: nothing past the edges (else the edge's own).
void Sample(const Picture& p, float x, float y, bool empty, float* to) {
  if (empty && (x < 0 || y < 0 || x > static_cast<float>(p.w - 1) || y > static_cast<float>(p.h - 1))) {
    to[0] = to[1] = to[2] = to[3] = 0;
    return;
  }
  x = std::clamp(x, 0.0f, static_cast<float>(p.w - 1)), y = std::clamp(y, 0.0f, static_cast<float>(p.h - 1));
  const int x0 = static_cast<int>(x), y0 = static_cast<int>(y), x1 = std::min(x0 + 1, p.w - 1), y1 = std::min(y0 + 1, p.h - 1);
  const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
  const float *a = p.At(x0, y0), *b = p.At(x1, y0), *c = p.At(x0, y1), *d = p.At(x1, y1);
  for (int i = 0; i < 4; ++i) to[i] = (a[i] * (1 - fx) + b[i] * fx) * (1 - fy) + (c[i] * (1 - fx) + d[i] * fx) * fy;
}

Plane Channel(const Picture& p, int c) {
  Plane out(p.v.size() / 4);
  for (size_t i = 0; i < out.size(); ++i) out[i] = p.v[i * 4 + static_cast<size_t>(c)];
  return out;
}
void SetChannel(Picture* p, int c, const Plane& from) {
  for (size_t i = 0; i < from.size(); ++i) p->v[i * 4 + static_cast<size_t>(c)] = from[i];
}
Plane Brightest(const Picture& p) {
  Plane out(p.v.size() / 4);
  for (size_t i = 0; i < out.size(); ++i) out[i] = std::max({p.v[i * 4], p.v[i * 4 + 1], p.v[i * 4 + 2]});
  return out;
}
void Multiplied(Picture* p) {
  for (size_t i = 0; i < p->v.size(); i += 4)
    for (size_t c = 0; c < 3; ++c) p->v[i + c] *= p->v[i + 3];
}
void Divided(float* q) {
  for (int c = 0; c < 3; ++c) q[c] = q[3] > 0.004f ? Clamp01(q[c] / q[3]) : 0;
}

// The empty pixels (alpha below 0.02) get the colour of the nearest drawn one, so that no dark border bleeds in.
void ColourTheEmpty(Picture* p) {
  const int w = p->w, h = p->h;
  const auto drawn = [&](int x, int y) { return p->At(x, y)[3] >= 0.02f; };
  bool some = false, all = true;
  for (int i = 0; i < w * h; ++i) (p->v[static_cast<size_t>(i) * 4 + 3] >= 0.02f ? some : all) = p->v[static_cast<size_t>(i) * 4 + 3] >= 0.02f;
  if (!some || all) return;
  // (the nearest drawn row in each column, then the lowest of the parabolas along each row)
  std::vector<int> row(static_cast<size_t>(w) * h, -1);
  for (int x = 0; x < w; ++x) {
    for (int y = 0, last = -1; y < h; ++y) row[static_cast<size_t>(y) * w + x] = last = drawn(x, y) ? y : last;
    for (int y = h - 1, last = -1; y >= 0; --y) {
      if (drawn(x, y)) last = y;
      int& r = row[static_cast<size_t>(y) * w + x];
      if (last >= 0 && (r < 0 || last - y < y - r)) r = last;
    }
  }
  const Picture from = *p;
  std::vector<int> stand(static_cast<size_t>(w));
  std::vector<double> begins(static_cast<size_t>(w) + 1);
  for (int y = 0; y < h; ++y) {
    const auto far = [&](int x) { const double d = row[static_cast<size_t>(y) * w + x] - y; return d * d; };
    int k = -1;
    for (int x = 0; x < w; ++x) {
      if (row[static_cast<size_t>(y) * w + x] < 0) continue;
      double at = -1e30;
      while (k >= 0) {
        const int v = stand[static_cast<size_t>(k)];
        at = ((far(x) + static_cast<double>(x) * x) - (far(v) + static_cast<double>(v) * v)) / (2.0 * (x - v));
        if (at > begins[static_cast<size_t>(k)]) break;
        --k;
      }
      if (k < 0) at = -1e30;
      stand[static_cast<size_t>(++k)] = x, begins[static_cast<size_t>(k)] = at;
    }
    for (int x = 0, j = 0; x < w; ++x) {
      while (j < k && begins[static_cast<size_t>(j) + 1] < x) ++j;
      if (drawn(x, y)) continue;
      const int sx = stand[static_cast<size_t>(j)];
      const float* c = from.At(sx, row[static_cast<size_t>(y) * w + sx]);
      std::copy(c, c + 3, p->At(x, y));
    }
  }
}

float Between(const std::vector<float>& xs, const std::vector<float>& ys, float x) {
  if (x <= xs.front()) return ys.front();
  const size_t i = static_cast<size_t>(std::upper_bound(xs.begin(), xs.end(), x) - xs.begin());
  if (i >= xs.size()) return ys.back();
  return ys[i - 1] + (ys[i] - ys[i - 1]) * (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
}

}  // namespace

Picture FromBytes(const uint8_t* rgba, int w, int h) {
  Picture p(w, h);
  for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = static_cast<float>(rgba[i]) / 255.0f;
  return p;
}

double Light(const Picture& p) {
  double sum = 0;
  for (size_t i = 0; i < p.v.size(); i += 4) sum += static_cast<double>(std::max({p.v[i], p.v[i + 1], p.v[i + 2]})) * p.v[i + 3];
  return sum / static_cast<double>(std::max<size_t>(1, p.v.size() / 4));
}

void Match(Picture* p, const Picture& like) {
  const double want = Light(like);
  float least = 1;
  for (size_t i = 3; i < like.v.size(); i += 4) least = std::min(least, like.v[i]);
  for (int n = 0; n < 4; ++n) {
    const double g = want / std::max(Light(*p), 1e-6);
    if (std::fabs(g - 1) < 0.004) break;
    const bool solid = least > 0.99f;
    const float f = static_cast<float>(solid ? g : std::sqrt(g));
    for (size_t i = 0; i < p->v.size(); ++i)
      if (i % 4 != 3 || !solid) p->v[i] = Clamp01(p->v[i] * f);
  }
}

Picture Enlarge(const Picture& a, int times, bool wrap) {
  constexpr int kPad = 8;
  Picture small(a.w + 2 * kPad, a.h + 2 * kPad);
  const Edge edge = wrap ? Edge::Wrap : Edge::Nearest;
  for (int y = 0; y < small.h; ++y)
    for (int x = 0; x < small.w; ++x) std::copy_n(a.At(Beyond(x - kPad, a.w, edge), Beyond(y - kPad, a.h, edge)), 4, small.At(x, y));
  Multiplied(&small);
  Picture p(small.w * times, small.h * times);
  for (int c = 0; c < 4; ++c) SetChannel(&p, c, Finer(Blurred(Channel(small, c), small.w, small.h, 0.55f), small.w, small.h, times));

  Plane lum = Brightest(p);
  double grain = 0, mean = 0;
  {
    const Plane soft = Blurred(lum, p.w, p.h, static_cast<float>(times) * 1.2f);
    for (size_t i = 0; i < lum.size(); ++i) grain += std::fabs(lum[i] - soft[i]), mean += lum[i];
    grain = grain / static_cast<double>(lum.size()) / std::max(mean / static_cast<double>(lum.size()), 1e-4);
  }
  const float soft = std::clamp(static_cast<float>(1.25 - grain * 2.2), 0.25f, 1.0f);  // (a grainy picture is left softer)
  Plane gy, gx, gyy, gyx, gxy, gxx;
  for (int n = 0; n < (times >= 4 ? 4 : 3); ++n) {  // each pixel takes a step along the slope, away from the edge's middle
    Slope(Blurred(lum, p.w, p.h, 1.0f), p.w, p.h, &gy, &gx);
    Slope(Blurred(gy, p.w, p.h, 0.6f), p.w, p.h, &gyy, &gyx);
    Slope(Blurred(gx, p.w, p.h, 0.6f), p.w, p.h, &gxy, &gxx);
    const Picture from = p;
    for (int y = 0; y < p.h; ++y)
      for (int x = 0; x < p.w; ++x) {
        const size_t i = static_cast<size_t>(y) * p.w + x;
        const float g = std::hypot(gx[i], gy[i]) + 1e-6f, ny = gy[i] / g, nx = gx[i] / g;
        const float bend = nx * nx * gxx[i] + 2 * nx * ny * gxy[i] + ny * ny * gyy[i];
        const float step = -0.55f * std::tanh(bend * 90) * std::min(1.0f, g * 25) * soft;
        Sample(from, static_cast<float>(x) + nx * step, static_cast<float>(y) + ny * step, false, p.At(x, y));
      }
    lum = Brightest(p);
  }
  Picture out(a.w * times, a.h * times);
  for (int y = 0; y < out.h; ++y)
    for (int x = 0; x < out.w; ++x) {
      const float* from = p.At(x + kPad * times, y + kPad * times);
      float* to = out.At(x, y);
      for (int c = 0; c < 4; ++c) to[c] = Clamp01(from[c]);
      Divided(to);
    }
  ColourTheEmpty(&out);
  return out;
}

namespace {
// What Detail multiplies the colours by.
Plane DetailOf(const Picture& p, float amount, uint32_t seed) {
  const float h = static_cast<float>(p.h);
  Plane veins = Lumps(p.w, p.h, seed, std::max(3.0f, h / 26), 3);
  const Plane fine = Lumps(p.w, p.h, seed + 1, std::max(2.0f, h / 50), 3);
  for (size_t i = 0; i < veins.size(); ++i) {
    const float r = 1 - std::min(1.6f, std::fabs(veins[i])) / 1.6f, *q = &p.v[i * 4];
    const float bright = Clamp01((std::max({q[0], q[1], q[2]}) * q[3] - 0.03f) / 0.22f);
    veins[i] = 1 + amount * bright * (0.75f * (r - 0.45f) + 0.16f * fine[i]);
  }
  return veins;
}
}  // namespace

void Detail(Picture* p, float amount, uint32_t seed) {
  const Plane k = DetailOf(*p, amount, seed);
  for (size_t i = 0; i < k.size(); ++i)
    for (size_t c = 0; c < 3; ++c) p->v[i * 4 + c] = Clamp01(p->v[i * 4 + c] * k[i]);
}

Picture Radial(const Picture& a, int side) {
  const int half = a.h / 2, n = half + 1;
  std::vector<std::array<double, 4>> ring(static_cast<size_t>(n));
  std::vector<double> count(static_cast<size_t>(n));
  Picture m = a;
  Multiplied(&m);
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < a.w; ++x) {
      const double middle = (a.h - 1) / 2.0, r = std::hypot(x - middle, y - middle) / (a.h / 2.0);
      const size_t i = static_cast<size_t>(std::clamp(static_cast<int>(std::floor(r * half)), 0, n - 1));
      count[i] += 1;
      for (size_t c = 0; c < 4; ++c) ring[i][c] += m.At(x, y)[c];
    }
  std::array<std::vector<float>, 4> line;
  std::vector<float> at(static_cast<size_t>(n));
  for (int i = 1; i < n; ++i) at[static_cast<size_t>(i)] = (static_cast<float>(i) + 0.5f) / static_cast<float>(half);
  for (size_t c = 0; c < 4; ++c) {
    line[c].resize(static_cast<size_t>(n));
    for (size_t i = 0; i < line[c].size(); ++i) line[c][i] = static_cast<float>(ring[i][c] / std::max(1.0, count[i]));
    Blur(&line[c], n, 1, 0.6f, Edge::Nearest, true, false);
  }
  std::array<float, 4> core{};  // the four pixels in the middle
  for (int y = half - 1; y <= half; ++y)
    for (int x = half - 1; x <= half; ++x)
      for (size_t c = 0; c < 4; ++c) core[c] += a.At(x, y)[c] / 4;
  for (size_t c = 0; c < 4; ++c) line[c][0] = c < 3 ? core[c] * core[3] : core[3];
  Picture out(side, side);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x) {
      const float middle = static_cast<float>(side - 1) / 2, r = std::hypot(static_cast<float>(x) - middle, static_cast<float>(y) - middle) / (static_cast<float>(side) / 2);
      float* to = out.At(x, y);
      const float rim = Clamp01((1 - r) * 20);
      for (size_t c = 0; c < 4; ++c) to[c] = r > at.back() ? 0 : Between(at, line[c], r) * rim;
      Divided(to);
      to[3] = Clamp01(to[3]);
    }
  return out;
}

Picture Column(const Picture& a, int side) {
  const int times = std::max(1, side / a.w);
  Picture out(side, side / 2);
  for (int c = 0; c < 4; ++c) {
    Plane line(static_cast<size_t>(a.w));
    for (int y = 0; y < a.h; ++y)
      for (int x = 0; x < a.w; ++x) line[static_cast<size_t>(x)] += a.At(x, y)[c] / static_cast<float>(a.h);
    Blur(&line, a.w, 1, 0.35f, Edge::Reflect, true, false);
    std::vector<double> room;
    std::vector<float> fine(static_cast<size_t>(a.w) * times);
    FinerLine(line.data(), a.w, 1, times, fine.data(), 1, &room);
    for (int y = 0; y < out.h; ++y)
      for (int x = 0; x < side; ++x) out.At(x, y)[c] = Clamp01(fine[static_cast<size_t>(std::min(x, a.w * times - 1))]);
  }
  return out;
}

Picture Flow(const Picture& a, const Motion& motion, uint32_t seed) {
  constexpr int kSide = 4, kFrames = kSide * kSide;
  const int w = a.w, h = a.h;
  const float fw = static_cast<float>(w), fh = static_cast<float>(h);
  std::array<Plane, 6> q;
  for (uint32_t i = 0; i < 6; ++i) q[i] = Lumps(w, h, seed + i, fh / 9, 2);
  std::array<Plane, 4> quick;
  if (motion.jagged)
    for (uint32_t i = 0; i < 4; ++i) quick[i] = Lumps(w, h, seed + 9 + i, fh / 40, 1);
  Picture base = a;
  const Plane k = DetailOf(a, motion.detail, seed);
  Multiplied(&base);
  for (size_t i = 0; i < k.size(); ++i)
    for (size_t c = 0; c < 3; ++c) base.v[i * 4 + c] = Clamp01(base.v[i * 4 + c] * k[i]);
  Picture out(w * kSide, h * kSide);
  for (int f = 0; f < kFrames; ++f) {
    const float t = 2 * kPi * static_cast<float>(f) / kFrames, c = std::cos(t), s = std::sin(t);
    const float c3 = std::cos(3 * t), s3 = std::sin(3 * t);
    Picture one(w, h);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(y) * w + x;
        const float v = (static_cast<float>(y) - fh / 2) / (fh / 2), u = (static_cast<float>(x) - fw / 2) / (fw / 2), r = std::hypot(u, v);
        const float hold = std::clamp(1.02f - r, 0.0f, 0.35f) / 0.35f;  // (the border stands still)
        const float turn = motion.swirl * 1.1f * std::sin(t + r * 2.2f) * Clamp01(1.1f - r);
        float dy = (q[0][i] * c + q[1][i] * s) * motion.wander * fh * 0.55f + u * turn * fh / 2;
        float dx = (q[2][i] * c + q[3][i] * s) * motion.wander * fw * 0.55f - v * turn * fw / 2;
        if (motion.jagged) dy += (quick[0][i] * c3 + quick[1][i] * s3) * fh * 0.006f, dx += (quick[2][i] * c3 + quick[3][i] * s3) * fw * 0.006f;
        float* to = one.At(x, y);
        Sample(base, static_cast<float>(x) + dx * hold, static_cast<float>(y) + dy * hold, true, to);
        const float run = 1 + motion.run * std::tanh(q[4][i] * std::cos(t + q[5][i] * 1.3f) + q[5][i] * std::sin(t + q[4][i] * 1.3f));
        for (int n = 0; n < 3; ++n) to[n] = Clamp01(to[n] * run);
        to[3] = std::max({Clamp01(to[3]), to[0], to[1], to[2]});
        Divided(to);
      }
    Match(&one, a);
    for (int y = 0; y < h; ++y) std::copy_n(one.At(0, y), static_cast<size_t>(w) * 4, out.At(f % kSide * w, f / kSide * h + y));
  }
  return out;
}

Picture Ramp(const Picture& a) {
  constexpr int kWide = 512;
  Picture first(a.w, 1);  // the mean of the rows
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < a.w; ++x)
      for (int c = 0; c < 4; ++c) first.At(x, 0)[c] += a.At(x, y)[c] / static_cast<float>(a.h);
  float apart = 0;
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < a.w; ++x)
      for (int c = 0; c < 4; ++c) apart = std::max(apart, std::fabs(a.At(x, y)[c] - first.At(x, 0)[c]) * std::max(a.At(x, y)[3], 0.05f));
  const bool oneStrip = a.h <= 8 && apart < 0.12f;
  Picture m(a.w, oneStrip ? 1 : a.h);
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < a.w; ++x) {
      const float *from = a.At(x, y), share = oneStrip ? 1.0f / static_cast<float>(a.h) : 1.0f;
      float* to = m.At(x, oneStrip ? 0 : y);
      for (int c = 0; c < 3; ++c) to[c] += from[c] * (from[3] + 0.02f) * share;
      to[3] += (from[3] + 0.02f) * share;
    }
  Picture out(kWide, oneStrip ? 8 : a.h);
  const float sigma = std::max(1.0f, static_cast<float>(a.w) / 170);
  for (int c = 0; c < 4; ++c) {
    Plane p = Channel(m, c);
    Blur(&p, m.w, m.h, sigma, Edge::Nearest, true, false);
    SetChannel(&m, c, p);
  }
  for (int y = 0; y < out.h; ++y)
    for (int x = 0; x < kWide; ++x) {
      float* to = out.At(x, y);
      Sample(m, (static_cast<float>(x) + 0.5f) * static_cast<float>(a.w) / kWide - 0.5f, static_cast<float>(oneStrip ? 0 : y), false, to);
      for (int c = 0; c < 3; ++c) to[c] /= to[3];
      to[3] -= 0.02f;
      const float* old = oneStrip ? first.At(0, 0) : a.At(0, y);
      for (int c = 0; c < 4; ++c) {
        if (x == 0 && std::fabs(to[c] - old[c]) > 0.05f) to[c] = old[c];  // (its first pixel is what a new particle shows)
        to[c] = Clamp01(to[c]);
      }
    }
  return out;
}

Picture Smaller(const Picture& a, int most) {
  if (a.h <= most) return a;
  const float f = static_cast<float>(a.h) / static_cast<float>(most);
  Picture out(std::max(1, static_cast<int>(std::lround(static_cast<float>(a.w) / f))), most);
  for (int y = 0; y < out.h; ++y)
    for (int x = 0; x < out.w; ++x) {
      Sample(a, (static_cast<float>(x) + 0.5f) * f - 0.5f, (static_cast<float>(y) + 0.5f) * f - 0.5f, false, out.At(x, y));
      for (int c = 0; c < 4; ++c) out.At(x, y)[c] = Clamp01(out.At(x, y)[c]);
    }
  return out;
}

namespace {

double Cubic(double x, double a) {
  x = std::fabs(x);
  if (x < 1) return ((a + 2) * x - (a + 3)) * x * x + 1;
  return x < 2 ? (((x - 5) * x + 8) * x - 4) * a : 0;
}
double Lanczos(double x) {
  if (x <= -3 || x >= 3) return 0;
  if (x == 0) return 1;
  const double p = x * 3.14159265358979323846;
  return std::sin(p) / p * std::sin(p / 3) / (p / 3);
}

// One line's weights: for each of `to` places the first of the `from` pixels it takes, and their shares.
struct Taps {
  std::vector<int> first;
  std::vector<std::vector<float>> share;
};
Taps TapsFor(int from, int to, bool cubic) {
  Taps t;
  const double scale = static_cast<double>(from) / to, wide = std::max(1.0, scale), support = (cubic ? 2.0 : 3.0) * wide;
  for (int i = 0; i < to; ++i) {
    const double middle = (i + 0.5) * scale;
    const int a = std::max(0, static_cast<int>(middle - support + 0.5)), b = std::min(from, static_cast<int>(middle + support + 0.5));
    std::vector<float> w;
    double sum = 0;
    for (int x = a; x < b; ++x) {
      const double at = (x - middle + 0.5) / wide, v = cubic ? Cubic(at, -0.5) : Lanczos(at);
      w.push_back(static_cast<float>(v)), sum += v;
    }
    for (float& v : w) v = static_cast<float>(v / sum);
    t.first.push_back(a), t.share.push_back(std::move(w));
  }
  return t;
}

float Lum(const float* q) { return std::max({q[0], q[1], q[2]}) * q[3]; }
float Glow(float d, float s) { return std::exp(-(d / s) * (d / s)); }

// Between the numbers of a line that stand at 0, 1, 2 ...
float LineAt(const std::vector<float>& v, float x) {
  x = std::clamp(x, 0.0f, static_cast<float>(v.size() - 1));
  const size_t i = std::min(static_cast<size_t>(x), v.size() - 1), j = std::min(i + 1, v.size() - 1);
  return v[i] + (v[j] - v[i]) * (x - static_cast<float>(i));
}

float Swell(int i, int n, const float (&q)[3][3]) {  // three slow waves along a length that repeats
  float sum = 0;
  for (const auto& w : q) sum += w[0] * std::sin(w[1] * (static_cast<float>(i) + 0.5f) / static_cast<float>(n) * 2 * kPi + w[2]);
  return sum;
}

// Our own noise in six sizes for the marks on the ground, 0 to 1, repeating.
Plane Rough(int n, uint32_t seed, int octaves, int first) {
  Chance chance(seed);
  Plane out(static_cast<size_t>(n) * n);
  float strength = 1, all = 0;
  std::vector<float> wide;
  for (int o = 0; o < octaves; ++o, strength *= 0.55f) {
    const int g = first << o;
    std::vector<float> grid(static_cast<size_t>(g) * g);
    for (float& x : grid) x = chance.Even();
    std::vector<int> at(static_cast<size_t>(n));
    std::vector<std::array<float, 4>> w(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
      const double x = (i + n / 2 + 0.5) * g / n - 0.5, whole = std::floor(x);
      at[static_cast<size_t>(i)] = static_cast<int>(whole);
      for (int k = 0; k < 4; ++k) w[static_cast<size_t>(i)][static_cast<size_t>(k)] = static_cast<float>(Cubic(x - whole - (k - 1), -0.75));
    }
    wide.assign(static_cast<size_t>(g) * n, 0);
    for (int y = 0; y < g; ++y)
      for (int x = 0; x < n; ++x)
        for (int k = 0; k < 4; ++k)
          wide[static_cast<size_t>(y) * n + x] += w[static_cast<size_t>(x)][static_cast<size_t>(k)] * grid[static_cast<size_t>(y) * g + Beyond(at[static_cast<size_t>(x)] + k - 1, g, Edge::Wrap)];
    for (int y = 0; y < n; ++y)
      for (int k = 0; k < 4; ++k) {
        const float f = strength * w[static_cast<size_t>(y)][static_cast<size_t>(k)];
        const float* from = &wide[static_cast<size_t>(Beyond(at[static_cast<size_t>(y)] + k - 1, g, Edge::Wrap)) * n];
        float* to = &out[static_cast<size_t>(y) * n];
        for (int x = 0; x < n; ++x) to[x] += f * from[x];
      }
    all += strength;
  }
  for (float& x : out) x /= all;
  return out;
}

float Fine(const float* q) { return (std::round(q[0] * 255) * 256 + std::round(q[1] * 255)) / 65535; }  // (sixteen bits in red and green)

}  // namespace

Picture Resized(const Picture& a, int w, int h, bool cubic) {
  if (a.w == w && a.h == h) return a;
  Picture m = a;
  Multiplied(&m);
  Picture wide(w, a.h);
  const Taps across = TapsFor(a.w, w, cubic), down = TapsFor(a.h, h, cubic);
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < w; ++x) {
      float* to = wide.At(x, y);
      const auto& s = across.share[static_cast<size_t>(x)];
      for (size_t k = 0; k < s.size(); ++k) {
        const float* from = m.At(across.first[static_cast<size_t>(x)] + static_cast<int>(k), y);
        for (int c = 0; c < 4; ++c) to[c] += s[k] * from[c];
      }
      for (int c = 0; c < 4; ++c) to[c] = Clamp01(to[c]);
    }
  Picture out(w, h);
  for (int y = 0; y < h; ++y) {
    const auto& s = down.share[static_cast<size_t>(y)];
    for (size_t k = 0; k < s.size(); ++k) {
      const float* from = wide.At(0, down.first[static_cast<size_t>(y)] + static_cast<int>(k));
      float* to = out.At(0, y);
      for (int i = 0; i < w * 4; ++i) to[i] += s[k] * from[i];
    }
    for (int x = 0; x < w; ++x) {
      float* q = out.At(x, y);
      for (int c = 0; c < 4; ++c) q[c] = Clamp01(q[c]);
      if (q[3] > 0.5f / 255)
        for (int c = 0; c < 3; ++c) q[c] = Clamp01(q[c] / q[3]);
    }
  }
  return out;
}

void Soften(Picture* p, float sigma) {
  for (int c = 0; c < 4; ++c) {
    Plane q = Channel(*p, c);
    Blur(&q, p->w, p->h, sigma, Edge::Nearest);
    SetChannel(p, c, q);
  }
}

void Sharpen(Picture* p, float sigma, float share, float least) {
  Picture soft = *p;
  Soften(&soft, sigma);
  for (size_t i = 0; i < p->v.size(); ++i) {
    const float d = p->v[i] - soft.v[i];
    if (std::fabs(d) * 255 > least) p->v[i] = Clamp01(p->v[i] + d * share);
  }
}

void MatchColour(Picture* p, const Picture& like) {
  const float f = static_cast<float>(Light(like) / std::max(Light(*p), 1e-6));
  for (size_t i = 0; i < p->v.size(); ++i)
    if (i % 4 != 3) p->v[i] = Clamp01(p->v[i] * f);
}

void Strand(Picture* p, const Strands& s, uint32_t seed) {
  const int w = p->w, h = p->h;
  Plane f(static_cast<size_t>(w) * h);
  if (s.reach > 0) {
    Plane light(f.size());
    for (size_t i = 0; i < f.size(); ++i) light[i] = Lum(&p->v[i * 4]) * 255;
    Blur(&light, w, h, s.blur, Edge::Nearest);
    Plane gy, gx, noise(f.size());
    Slope(light, w, h, &gy, &gx);
    Chance chance(seed);
    for (float& x : noise) x = chance.Even();
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(y) * w + x;
        const float m = std::sqrt(gx[i] * gx[i] + gy[i] * gy[i]) + 1e-6f, tx = -gy[i] / m, ty = gx[i] / m;
        for (int k = -s.reach; k <= s.reach; ++k) {
          const int sx = std::clamp(static_cast<int>(std::lround(static_cast<float>(x) + static_cast<float>(k) * tx)), 0, w - 1);
          const int sy = std::clamp(static_cast<int>(std::lround(static_cast<float>(y) + static_cast<float>(k) * ty)), 0, h - 1);
          f[i] += noise[static_cast<size_t>(sy) * w + sx];
        }
      }
  } else {
    const int big = std::max(w, h) * 2, rows = std::max(1, big / 20), columns = big / 2;
    for (int half = 0; half < (s.halves ? 2 : 1); ++half) {
      Chance chance(seed + static_cast<uint32_t>(half));
      Plane grid(static_cast<size_t>(rows) * columns);
      for (float& x : grid) x = chance.Even();
      const float a = s.angle[half] * kPi / 180, c = std::cos(a), n = std::sin(a);
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          if (s.halves && (2 * x >= w) != (half == 1)) continue;
          const float dx = static_cast<float>(x - w / 2) + 0.5f, dy = static_cast<float>(y - h / 2) + 0.5f, b = static_cast<float>(big) / 2;
          const float u = (b + c * dx - n * dy) * static_cast<float>(columns) / static_cast<float>(big) - 0.5f;
          const float v = (b + n * dx + c * dy) * static_cast<float>(rows) / static_cast<float>(big) - 0.5f;
          const int u0 = static_cast<int>(std::floor(u)), v0 = static_cast<int>(std::floor(v));
          float sum = 0;
          for (int j = -1; j < 3; ++j)
            for (int i = -1; i < 3; ++i)
              sum += static_cast<float>(Cubic(u - static_cast<float>(u0 + i), -0.5) * Cubic(v - static_cast<float>(v0 + j), -0.5)) *
                     grid[static_cast<size_t>(std::clamp(v0 + j, 0, rows - 1)) * columns + static_cast<size_t>(std::clamp(u0 + i, 0, columns - 1))];
          f[static_cast<size_t>(y) * w + x] = sum;
        }
    }
  }
  // (each half's own mean and spread where two angles meet)
  for (int half = 0; half < (s.halves ? 2 : 1); ++half) {
    double sum = 0, sq = 0, n = 0;
    const auto mine = [&](size_t i) { return !s.halves || (2 * static_cast<int>(i % static_cast<size_t>(w)) >= w) == (half == 1); };
    for (size_t i = 0; i < f.size(); ++i)
      if (mine(i)) sum += f[i], sq += static_cast<double>(f[i]) * f[i], ++n;
    const double mean = sum / n, spread = std::sqrt(std::max(1e-12, sq / n - mean * mean));
    for (size_t i = 0; i < f.size(); ++i)
      if (mine(i)) f[i] = Clamp01(0.5f + s.strength * static_cast<float>((f[i] - mean) / spread));
  }
  double alpha = 0;
  for (size_t i = 0; i < f.size(); ++i) {
    float* q = &p->v[i * 4];
    f[i] = 1 + s.gain * (f[i] - 0.5f) * Clamp01((Lum(q) - s.from) / s.over);
    for (int c = 0; c < 3; ++c) q[c] = Clamp01(q[c] * f[i]);
    alpha += q[3];
  }
  if (alpha / static_cast<double>(f.size()) < s.alphaBelow)
    for (size_t i = 0; i < f.size(); ++i) p->v[i * 4 + 3] = Clamp01(p->v[i * 4 + 3] * f[i]);
}

void Recolour(Picture* p, const Hue& c) {
  for (size_t i = 0; i < p->v.size(); i += 4) {
    float* q = &p->v[i];
    const float v = std::max({q[0], q[1], q[2]}), d = v - std::min({q[0], q[1], q[2]}), s = v > 0 ? d / v : 0;
    float h = 0;
    if (d > 0) h = q[0] == v ? (q[1] - q[2]) / d : q[1] == v ? 2 + (q[2] - q[0]) / d : 4 + (q[0] - q[1]) / d;
    h /= 6, h -= std::floor(h);
    float h2 = c.hue, s2 = std::max(s * c.satGain, c.tintShare * c.sat);
    if (!c.tint) {
      float away = h - c.from + 0.5f;
      away -= std::floor(away) + 0.5f;
      if (s > 0.05f) h2 += std::clamp(c.keep * away, -c.limit, c.limit), h2 -= std::floor(h2);
      s2 = std::min(1.0f, s * c.satExtra * c.satGain);
    }
    h2 -= std::floor(h2);
    const float bright = v * (1 - (1 - c.valueGain) * std::min(1.0f, s2 / std::max(c.sat, 1e-6f)));
    const float x = h2 * 6, part = x - std::floor(x), low = bright * (1 - s2), down = bright * (1 - s2 * part), up = bright * (1 - s2 * (1 - part));
    const float to[6][3] = {{bright, up, low}, {down, bright, low}, {low, bright, up}, {low, down, bright}, {up, low, bright}, {bright, low, down}};
    std::copy_n(to[static_cast<int>(std::floor(x)) % 6], 3, q);
  }
}

Picture Contrail(const Picture& a, int side) {
  static const float kWaves[3][3] = {{0.5f, 1, 0.7f}, {0.3f, 2, 2.1f}, {0.2f, 3, 4.0f}};
  Picture out(side, side);
  for (int c = 0; c < 4; ++c) {
    std::vector<float> mean(static_cast<size_t>(a.w));
    for (int y = 0; y < a.h; ++y)
      for (int x = 0; x < a.w; ++x) mean[static_cast<size_t>(x)] += a.At(x, y)[c] / static_cast<float>(a.h);
    Plane line(static_cast<size_t>(side));
    for (int x = 0; x < side; ++x) line[static_cast<size_t>(x)] = LineAt(mean, (static_cast<float>(x) + 0.5f) / static_cast<float>(side) * static_cast<float>(a.w) - 0.5f);
    Blur(&line, side, 1, 1.2f, Edge::Reflect, true, false);
    for (int y = 0; y < side; ++y)
      for (int x = 0; x < side; ++x) out.At(x, y)[c] = Clamp01(line[static_cast<size_t>(x)] * (c == 3 ? 1 + 0.08f * Swell(y, side, kWaves) : 1));
  }
  MatchColour(&out, a);
  return out;
}

Picture Beam(const Picture& a, uint32_t seed) {
  static const float kWaves[3][3] = {{0.5f, 1, 0.4f}, {0.3f, 2, 1.9f}, {0.2f, 3, 3.3f}};
  Picture three(a.w, a.h * 3);
  for (int y = 0; y < three.h; ++y) std::copy_n(a.At(0, y % a.h), a.w * 4, three.At(0, y));
  Picture p = Resized(three, a.w * 2, a.h * 6, false);
  Soften(&p, 1.5f);
  Sharpen(&p, 3.0f, 0.45f, 2);
  Picture out(a.w * 2, a.h * 2);
  std::copy_n(p.At(0, out.h), out.v.size(), out.v.begin());
  Chance chance(seed);
  std::vector<float> threads(static_cast<size_t>(out.w / 2));
  for (float& x : threads) x = chance.Even();
  for (int y = 0; y < out.h; ++y)
    for (int x = 0; x < out.w; ++x) {
      float* q = out.At(x, y);
      const float t = LineAt(threads, static_cast<float>(x) * static_cast<float>(threads.size() - 1) / static_cast<float>(out.w - 1));
      const float f = 1 + 0.4f * (Clamp01(t + 0.15f * Swell(y, out.h, kWaves)) - 0.5f) * Clamp01((Lum(q) - 0.04f) / 0.25f);
      for (int c = 0; c < 3; ++c) q[c] = Clamp01(q[c] * f);
    }
  MatchColour(&out, a);
  return out;
}

Picture Trail(const Picture& a, uint32_t seed) {
  const int w = a.w * 4, half = a.h / 2, rows = a.h * 2;
  Picture out(w, rows * 2);
  Chance chance(seed);
  const auto between = [&chance](float lo, float hi) { return lo + (hi - lo) * chance.Even(); };
  const float u = static_cast<float>(w) / 64;
  for (int k = 0; k < 2; ++k) {
    // where the light's middle is in each row, how strong it is, and its colour
    std::vector<float> middle(static_cast<size_t>(half), -1.0f), strong(static_cast<size_t>(half));
    double colour[3] = {}, all = 0;
    for (int y = 0; y < half; ++y) {
      double sum = 0, at = 0;
      for (int x = 0; x < a.w; ++x) {
        const float *q = a.At(x, y + k * half), l = Lum(q);
        sum += l, at += static_cast<double>(l) * x;
        for (int c = 0; c < 3; ++c) colour[c] += static_cast<double>(q[c]) * l;
      }
      strong[static_cast<size_t>(y)] = static_cast<float>(sum), all += sum;
      if (sum > 0) middle[static_cast<size_t>(y)] = static_cast<float>(at / sum);
    }
    const float most = std::max(1e-6f, *std::max_element(strong.begin(), strong.end()));
    std::vector<float> xs, ys;
    for (int y = 0; y < half; ++y)
      if (strong[static_cast<size_t>(y)] > 0.06f * most) xs.push_back(static_cast<float>(y)), ys.push_back(middle[static_cast<size_t>(y)]);
    for (int y = 0; y < half; ++y) middle[static_cast<size_t>(y)] = xs.empty() ? static_cast<float>(a.w) / 2 : Between(xs, ys, static_cast<float>(y)), strong[static_cast<size_t>(y)] /= most;
    Blur(&middle, half, 1, 1.2f, Edge::Nearest, true, false);
    Blur(&strong, half, 1, 1.5f, Edge::Nearest, true, false);
    const double top = std::max({colour[0], colour[1], colour[2], 1e-9});
    const float phase = between(0, 6.28f);
    std::vector<float> bead(static_cast<size_t>(rows)), wide(static_cast<size_t>(rows));
    for (int i = 0; i < 5; ++i) {
      const float p = (static_cast<float>(i) + between(0.2f, 0.8f)) / 5, bright = between(0.5f, 1.1f);
      for (int y = 0; y < rows; ++y) {
        const float d = ((static_cast<float>(y) + 0.5f) / static_cast<float>(rows) - p) * static_cast<float>(rows) / u;
        bead[static_cast<size_t>(y)] += (d < 0 ? std::exp(d / 9) : Glow(d, 4.5f)) * bright;
      }
    }
    for (float& x : wide) {
      const float far = std::sqrt(-2 * std::log(1 - chance.Even()));  // (two statements: the order of the two numbers is fixed)
      x = far * std::cos(2 * kPi * chance.Even());
    }
    const float slow = static_cast<float>(rows) / 18;
    Blur(&wide, rows, 1, slow, Edge::Reflect, true, false);
    for (int y = 0; y < rows; ++y) {
      const float t = (static_cast<float>(y) + 0.5f) / static_cast<float>(rows), q = t * static_cast<float>(half) - 0.5f;
      const float cx = LineAt(middle, q) * 4, f = 2 * kPi * 3 * t + phase, near = 0.5f + 0.5f * std::cos(f), b = bead[static_cast<size_t>(y)];
      const float e = std::pow(std::max(0.0f, LineAt(strong, q)), 0.6f) * Clamp01(std::min(t, 1 - t) / 0.03f);
      const float w0 = std::clamp(u * (1.05f + 0.55f * wide[static_cast<size_t>(y)] * std::sqrt(slow)), u * 0.6f, u * 2.2f);
      const float x2 = cx + std::sin(f) * u * 4.2f, x3 = cx - std::sin(f * 0.66f + 1) * u * 7;
      for (int x = 0; x < w; ++x) {
        const float at = static_cast<float>(x) + 0.5f, rim = Clamp01(std::min(at, static_cast<float>(w) - at) / (static_cast<float>(w) * 0.06f));
        const float thread = Glow(at - cx, w0) * (0.62f + 0.6f * b) * e, second = Glow(at - x2, u * (0.45f + 0.45f * near)) * (0.22f + 0.62f * near) * e * (0.7f + 0.6f * b);
        const float rest = Glow(at - x3, u * 0.42f) * 0.30f * e + Glow(at - cx, u * 5.5f) * (0.13f + 0.16f * b) * e;
        float* to = out.At(x, y + k * rows);
        for (int c = 0; c < 3; ++c) {
          const float col = static_cast<float>(colour[c] / top);
          to[c] = (1 - std::exp(-1.25f * (thread * (col * 0.35f + 0.65f) + second * (col * 0.6f + 0.4f) + rest * col))) * rim;
        }
        to[3] = 1;
      }
    }
  }
  Match(&out, a);
  return out;
}

bool Merge(Picture* game, const Picture* own, const std::string (&channels)[4]) {
  if (own && (own->w != game->w || own->h != game->h)) return false;
  int from[4];
  for (int c = 0; c < 4; ++c) {
    const std::string& s = channels[c];
    static const std::string kAll = "rgba";
    const size_t n = s.empty() ? std::string::npos : kAll.find(s.back());
    if (s == "max") from[c] = 8;
    else if (s == "curve") from[c] = 9;
    else if (s.rfind("own.", 0) == 0 && n != std::string::npos) from[c] = static_cast<int>(n) + 4;
    else if (s.rfind("game.", 0) == 0 && n != std::string::npos) from[c] = static_cast<int>(n);
    else return false;
    if (!own && from[c] >= 4 && from[c] <= 8) return false;
  }
  for (size_t i = 0; i < game->v.size(); i += 4) {
    float* q = &game->v[i];
    const float g[4] = {q[0], q[1], q[2], q[3]};
    const float* o = own ? &own->v[i] : nullptr;
    for (int c = 0; c < 4; ++c)
      q[c] = from[c] < 4 ? g[from[c]] : from[c] < 8 ? o[from[c] - 4] : from[c] == 8 ? std::max(o[0], g[0]) : std::pow(Clamp01((g[1] - 0.15f) * 1.6f), 1.4f);
  }
  return true;
}

void Relief(Picture* p, const Picture& like, const Picture& colour, const Picture& alpha, float gain) {
  const auto spread = [](const Picture& q, int c, double* mean) {
    double sum = 0, sq = 0;
    for (size_t i = static_cast<size_t>(c); i < q.v.size(); i += 4) sum += q.v[i], sq += static_cast<double>(q.v[i]) * q.v[i];
    const double n = static_cast<double>(q.v.size() / 4);
    *mean = sum / n;
    return std::sqrt(std::max(0.0, sq / n - *mean * *mean));
  };
  for (int c = 0; c < 4; ++c) {
    const Picture& relief = c == 3 ? alpha : colour;
    for (size_t i = 0; i < p->v.size(); i += 4) p->v[i + static_cast<size_t>(c)] *= 1 + gain * (Fine(&relief.v[i]) - 0.5f);
    double m0, m1;
    const double s0 = spread(*p, c, &m0), s1 = spread(like, c, &m1);
    for (size_t i = static_cast<size_t>(c); i < p->v.size(); i += 4) p->v[i] = Clamp01(static_cast<float>((p->v[i] - m0) / std::max(s0, 1e-6) * s1 + m1));
  }
}

Picture ScorchMark(const Picture& a, const Picture& ground, const Picture& height, const Scorch& s, uint32_t seed) {
  constexpr int n = 2048;
  const Picture big = Resized(a, n, n, false);
  const Plane a0 = Blurred(Channel(big, 3), n, n, 1.5f), nz = Rough(n, seed, 6, 16);
  const auto scan = [&](const Picture& p, int x, int y) { return p.At(((x - s.right) & (n - 1)) % p.w, ((y - s.down) & (n - 1)) % p.h); };
  const auto lin = [](float x) { return std::pow(Clamp01(x), 2.2f); };
  double most = 0, sum = 0, cy = 0, cx = 0, weight = 0, bright = 0, brights = 0;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const size_t i = static_cast<size_t>(y) * n + x;
      const double w = a0[i] + 1e-6;
      most = std::max<double>(most, a0[i]), sum += a0[i], cy += w * y, cx += w * x, weight += w;
      const float* q = &big.v[i * 4];
      if (a0[i] > 0.3f) bright += 0.3 * q[0] + 0.59 * q[1] + 0.11 * q[2], ++brights;
    }
  cy /= weight, cx /= weight;
  const float densest = s.relative ? static_cast<float>(std::max(most, 1e-3)) : 1, mean = brights > 0 ? static_cast<float>(std::max(bright / brights, 1e-3)) : 1;
  const bool bowl = s.bowl || sum / (static_cast<double>(n) * n) > 0.12;
  Picture out(n, n);
  Plane h(s.normals ? a0.size() : 0), alpha(a0.size());
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const size_t i = static_cast<size_t>(y) * n + x;
      const float sh = Fine(scan(height, x, y)), edge = 4 * a0[i] * (1 - a0[i]);  // (ragged where the game's alpha is mid-way)
      alpha[i] = Clamp01((Clamp01(a0[i] + (nz[i] - 0.5f) * 0.9f * edge + (sh - 0.5f) * 0.25f * edge) - 0.04f) / 0.96f);
      if (s.normals) {
        const float r = std::hypot(static_cast<float>(y - cy), static_cast<float>(x - cx)) / (n * 0.5f), in = Clamp01(1 - r / 0.45f);
        h[i] = sh * 0.6f + (bowl ? 2 * (-in * in + Glow(r - 0.48f, 0.07f) * 0.35f * (0.6f + 0.8f * nz[i])) : 0);
        continue;
      }
      const float an = a0[i] / densest, core = Clamp01((an - 0.35f) / 0.55f), *q = &big.v[i * 4], *soil = scan(ground, x, y);
      const float streak = std::clamp((0.3f * q[0] + 0.59f * q[1] + 0.11f * q[2]) / mean, 0.5f, 1.6f);
      const float ash = Clamp01((sh - 0.66f) * 4) * (0.25f + 0.5f * core) * 0.40f, rim = Clamp01(1 - std::fabs(an - 0.25f) / 0.22f) * (1 - core);
      static const float kAsh[3] = {0.30f, 0.29f, 0.27f}, kRim[3] = {0.22f, 0.13f, 0.07f};
      float* to = &out.v[i * 4];
      for (int c = 0; c < 3; ++c) {
        float v = lin(soil[c]) * (0.17f - 0.13f * core) * (0.70f + 0.30f * streak);
        v = v * (1 - ash) + lin(kAsh[c]) * ash * 0.6f;
        v = v * (1 - 0.35f * rim) + lin(kRim[c]) * 0.35f * rim;
        to[c] = std::pow(Clamp01(v), 1 / 2.2f);
      }
      to[3] = alpha[i];
    }
  if (!s.normals) return out;
  Blur(&h, n, n, 1.2f, Edge::Reflect);
  for (size_t i = 0; i < h.size(); ++i) h[i] *= alpha[i];
  Plane gy, gx;
  Slope(h, n, n, &gy, &gx);
  for (size_t i = 0; i < h.size(); ++i) {
    const float x = -gx[i] * 60, y = gy[i] * 60, f = 0.5f / std::sqrt(x * x + y * y + 1);
    float* to = &out.v[i * 4];
    to[0] = x * f + 0.5f, to[1] = y * f + 0.5f, to[2] = f + 0.5f, to[3] = 1;
  }
  return out;
}

// ---- the file ----

namespace {

struct Bytes {
  int w = 0, h = 0;
  std::vector<uint8_t> v;
};

void Put32(std::string* s, uint32_t x) {
  for (int i = 0; i < 4; ++i) s->push_back(static_cast<char>(x >> (8 * i)));
}

// Sixteen bytes from the lowest bit on.
struct Block {
  uint64_t half[2] = {0, 0};
  int at = 0;
  void Put(uint32_t x, int bits) {
    for (int i = 0; i < bits; ++i, ++at) half[at / 64] |= static_cast<uint64_t>((x >> i) & 1) << (at % 64);
  }
  void To(std::string* s) const {
    for (uint64_t h : half)
      for (int i = 0; i < 8; ++i) s->push_back(static_cast<char>(h >> (8 * i)));
  }
};

// The line through a block's colours that leaves the least over: its two ends (4 channels, 0 to 255).
void Ends(const float (*px)[4], int channels, float* lo, float* hi) {
  float mean[4] = {}, least[4], most[4];
  for (int c = 0; c < channels; ++c) {
    least[c] = most[c] = px[0][c];
    for (int i = 0; i < 16; ++i) mean[c] += px[i][c] / 16, least[c] = std::min(least[c], px[i][c]), most[c] = std::max(most[c], px[i][c]);
  }
  float cov[4][4] = {}, axis[4] = {};
  for (int i = 0; i < 16; ++i)
    for (int a = 0; a < channels; ++a)
      for (int b = 0; b < channels; ++b) cov[a][b] += (px[i][a] - mean[a]) * (px[i][b] - mean[b]);
  int widest = 0;
  for (int c = 1; c < channels; ++c)
    if (cov[c][c] > cov[widest][widest]) widest = c;
  for (int c = 0; c < channels; ++c) axis[c] = cov[widest][c];
  for (int n = 0; n < 6; ++n) {
    float next[4] = {}, big = 0;
    for (int a = 0; a < channels; ++a) {
      for (int b = 0; b < channels; ++b) next[a] += cov[a][b] * axis[b];
      big = std::max(big, std::fabs(next[a]));
    }
    if (big <= 0) break;
    for (int c = 0; c < channels; ++c) axis[c] = next[c] / big;
  }
  float length = 0, t0 = 0, t1 = 0;
  for (int c = 0; c < channels; ++c) length += axis[c] * axis[c];
  if (length > 0)
    for (int i = 0; i < 16; ++i) {
      float t = 0;
      for (int c = 0; c < channels; ++c) t += (px[i][c] - mean[c]) * axis[c];
      t0 = std::min(t0, t / length), t1 = std::max(t1, t / length);
    }
  for (int c = 0; c < channels; ++c) lo[c] = std::clamp(mean[c] + axis[c] * t0, 0.0f, 255.0f), hi[c] = std::clamp(mean[c] + axis[c] * t1, 0.0f, 255.0f);
}

// The ends that fit best when each pixel keeps its share `t` of the way (least squares).
void Refit(const float (*px)[4], int channels, const float* t, float* lo, float* hi) {
  float aa = 0, ab = 0, bb = 0, ax[4] = {}, bx[4] = {};
  for (int i = 0; i < 16; ++i) {
    const float b = t[i], a = 1 - b;
    aa += a * a, ab += a * b, bb += b * b;
    for (int c = 0; c < channels; ++c) ax[c] += a * px[i][c], bx[c] += b * px[i][c];
  }
  const float det = aa * bb - ab * ab;
  if (std::fabs(det) < 1e-4f) return;
  for (int c = 0; c < channels; ++c) {
    lo[c] = std::clamp((ax[c] * bb - bx[c] * ab) / det, 0.0f, 255.0f);
    hi[c] = std::clamp((bx[c] * aa - ax[c] * ab) / det, 0.0f, 255.0f);
  }
}

// BC7's mode 6: one line through all four channels, 7 bits and a shared lowest one an end, 16 steps.
void Bc7(const float (*px)[4], std::string* out) {
  static const int kShare[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
  float lo[4], hi[4], bestError = std::numeric_limits<float>::max();
  Ends(px, 4, lo, hi);
  int best[2][4] = {}, low[2] = {}, index[16] = {};
  for (int round = 0; round < 3; ++round) {
    int ends[2][4], p[2];
    for (int e = 0; e < 2; ++e) {
      const float* want = e ? hi : lo;
      float least = std::numeric_limits<float>::max();
      for (int bit = 0; bit < 2; ++bit) {
        int q[4];
        float error = 0;
        for (int c = 0; c < 4; ++c) {
          q[c] = std::clamp(static_cast<int>(std::lround((want[c] - static_cast<float>(bit)) / 2)), 0, 127);
          const float d = static_cast<float>(q[c] * 2 + bit) - want[c];
          error += d * d;
        }
        if (error < least) least = error, p[e] = bit, std::copy(q, q + 4, ends[e]);
      }
    }
    float steps[16][4], error = 0, t[16];
    int pick[16];
    for (int s = 0; s < 16; ++s)
      for (int c = 0; c < 4; ++c) steps[s][c] = static_cast<float>(((64 - kShare[s]) * (ends[0][c] * 2 + p[0]) + kShare[s] * (ends[1][c] * 2 + p[1]) + 32) >> 6);
    for (int i = 0; i < 16; ++i) {
      float least = std::numeric_limits<float>::max();
      for (int s = 0; s < 16; ++s) {
        float d = 0;
        for (int c = 0; c < 4; ++c) d += (steps[s][c] - px[i][c]) * (steps[s][c] - px[i][c]);
        if (d < least) least = d, pick[i] = s;
      }
      error += least, t[i] = static_cast<float>(kShare[pick[i]]) / 64;
    }
    if (error < bestError) bestError = error, std::memcpy(best, ends, sizeof ends), std::copy(p, p + 2, low), std::copy(pick, pick + 16, index);
    if (error < 1) break;
    Refit(px, 4, t, lo, hi);
  }
  const bool turned = index[0] >= 8;  // (the first pixel's highest bit is not written: it must be 0)
  Block b;
  b.Put(1 << 6, 7);
  for (int c = 0; c < 4; ++c)
    for (int e = 0; e < 2; ++e) b.Put(static_cast<uint32_t>(best[turned ? 1 - e : e][c]), 7);
  for (int e = 0; e < 2; ++e) b.Put(static_cast<uint32_t>(low[turned ? 1 - e : e]), 1);
  for (int i = 0; i < 16; ++i) b.Put(static_cast<uint32_t>(turned ? 15 - index[i] : index[i]), i ? 4 : 3);
  b.To(out);
}

// One channel's eight steps between two ends.
void Eight(const float (*px)[4], int channel, Block* b) {
  float least = 255, most = 0;
  for (int i = 0; i < 16; ++i) least = std::min(least, px[i][channel]), most = std::max(most, px[i][channel]);
  const int a0 = static_cast<int>(std::lround(most)), a1 = static_cast<int>(std::lround(least));
  b->Put(static_cast<uint32_t>(a0), 8), b->Put(static_cast<uint32_t>(a1), 8);
  for (int i = 0; i < 16; ++i) {
    const int s = a0 > a1 ? std::clamp(static_cast<int>(std::lround((static_cast<float>(a0) - px[i][channel]) * 7 / static_cast<float>(a0 - a1))), 0, 7) : 0;
    b->Put(static_cast<uint32_t>(s == 0 ? 0 : s == 7 ? 1 : s + 1), 3);  // (0 the first end, 1 the other, 2 to 7 between)
  }
}

// BC5: red and green, each eight steps.
void Bc5(const float (*px)[4], std::string* out) {
  Block b;
  Eight(px, 0, &b), Eight(px, 1, &b);
  b.To(out);
}

// BC3: the alpha's eight steps, then the colours' four.
void Bc3(const float (*px)[4], std::string* out) {
  Block b;
  Eight(px, 3, &b);
  float lo[4], hi[4];
  Ends(px, 3, lo, hi);
  const auto pack = [](const float* c) {
    return static_cast<uint32_t>(std::lround(c[0] * 31 / 255)) << 11 | static_cast<uint32_t>(std::lround(c[1] * 63 / 255)) << 5 | static_cast<uint32_t>(std::lround(c[2] * 31 / 255));
  };
  const auto open = [](uint32_t v, float* c) {
    const uint32_t r = v >> 11, g = v >> 5 & 63, l = v & 31;
    c[0] = static_cast<float>(r << 3 | r >> 2), c[1] = static_cast<float>(g << 2 | g >> 4), c[2] = static_cast<float>(l << 3 | l >> 2);
  };
  uint32_t c0 = 0, c1 = 0, bits = 0;
  float bestError = std::numeric_limits<float>::max();
  for (int round = 0; round < 3; ++round) {
    uint32_t v0 = pack(hi), v1 = pack(lo);
    const bool swap = v0 < v1;
    if (swap) std::swap(v0, v1);
    float s[4][3], error = 0, t[16];
    open(v0, s[0]), open(v1, s[1]);
    for (int c = 0; c < 3; ++c) s[2][c] = (2 * s[0][c] + s[1][c]) / 3, s[3][c] = (s[0][c] + 2 * s[1][c]) / 3;
    uint32_t pick = 0;
    for (int i = 0; i < 16; ++i) {
      float nearest = std::numeric_limits<float>::max();
      uint32_t which = 0;
      for (uint32_t n = 0; n < (v0 == v1 ? 1u : 4u); ++n) {
        float d = 0;
        for (int c = 0; c < 3; ++c) d += (s[n][c] - px[i][c]) * (s[n][c] - px[i][c]);
        if (d < nearest) nearest = d, which = n;
      }
      error += nearest, pick |= which << (2 * i);
      const float share = which == 0 ? 1.0f : which == 1 ? 0.0f : which == 2 ? 2.0f / 3 : 1.0f / 3;  // (of the way to the first)
      t[i] = swap ? 1 - share : share;
    }
    if (error < bestError) bestError = error, c0 = v0, c1 = v1, bits = pick;
    Refit(px, 3, t, lo, hi);
  }
  b.Put(c0, 16), b.Put(c1, 16), b.Put(bits, 32);
  b.To(out);
}

}  // namespace

bool ToDds(const Picture& p, const std::string& format, int mips, uint32_t seed, std::string* out, const Sizes& sizes) {
  const bool plain = format == "rgba8", bc3 = format == "bc3", bc5 = format == "bc5", srgb = format == "bc7srgb", bc7 = format == "bc7" || srgb;
  if ((!plain && !bc3 && !bc5 && !bc7) || p.w < 1 || p.h < 1 || p.v.size() != static_cast<size_t>(p.w) * p.h * 4) return false;
  int levels = 1;
  while (levels < mips && (std::max(p.w, p.h) >> levels) > 0) ++levels;
  out->assign("DDS ");
  const uint32_t first = plain ? static_cast<uint32_t>(p.w) * 4 : static_cast<uint32_t>((p.w + 3) / 4 * ((p.h + 3) / 4) * 16);
  for (uint32_t x : {124u, 0x1007u | (plain ? 0x8u : 0x80000u) | (levels > 1 ? 0x20000u : 0u), static_cast<uint32_t>(p.h), static_cast<uint32_t>(p.w), first, 1u,
                     static_cast<uint32_t>(levels)})
    Put32(out, x);
  for (int i = 0; i < 11; ++i) Put32(out, 0);
  Put32(out, 32), Put32(out, plain ? 0x41u : 0x4u);
  out->append(plain ? std::string(4, '\0') : std::string(bc3 ? "DXT5" : "DX10"));
  for (uint32_t x : {32u, 0xFFu, 0xFF00u, 0xFF0000u, 0xFF000000u}) Put32(out, plain ? x : 0);
  Put32(out, 0x1000u | (levels > 1 ? 0x400008u : 0u));
  for (int i = 0; i < 4; ++i) Put32(out, 0);
  if (bc7 || bc5)
    for (uint32_t x : {bc5 ? 83u : srgb ? 99u : 98u, 3u, 0u, 1u, 0u}) Put32(out, x);

  Chance chance(seed);
  // (`level` is halved again and again, its colours times the alpha where the sizes ask for it; `shown` is what goes into the file)
  const bool weighed = sizes.kind != Sizes::Mean;
  Picture level = p, shown;
  if (weighed) Multiplied(&level);
  const double base = Light(p);
  float least = 1;
  for (size_t i = 3; i < p.v.size(); i += 4) least = std::min(least, p.v[i]);
  const auto game = [&](int k) { return sizes.light.empty() ? 0.0 : sizes.light[static_cast<size_t>(std::clamp(k, 0, static_cast<int>(sizes.light.size()) - 1))]; };
  for (int n = 0; n < levels; ++n) {
    if (n) {  // half the size: the mean of two by two, or of two where one side is 1 already
      Picture half(std::max(1, level.w / 2), std::max(1, level.h / 2));
      for (int y = 0; y < half.h; ++y)
        for (int x = 0; x < half.w; ++x)
          for (int c = 0; c < 4; ++c) {
            const int x1 = std::min(2 * x + 1, level.w - 1), y1 = std::min(2 * y + 1, level.h - 1), x0 = std::min(2 * x, level.w - 1), y0 = std::min(2 * y, level.h - 1);
            half.At(x, y)[c] = (level.At(x0, y0)[c] + level.At(x1, y0)[c] + level.At(x0, y1)[c] + level.At(x1, y1)[c]) / 4;
          }
      level = std::move(half);
      shown = level;
      if (weighed)
        for (size_t i = 0; i < shown.v.size(); i += 4)
          for (size_t c = 0; c < 3; ++c) shown.v[i + c] = shown.v[i + 3] > 1e-4f ? Clamp01(shown.v[i + c] / shown.v[i + 3]) : 0;
      double want = -1, low = 0, high = 0;
      if (sizes.kind == Sizes::Held) {
        const int width = std::max(1, p.w >> n);
        double own = 0;  // (the game's size of the same width; a wider one: its largest; none: nothing)
        for (size_t k = 0; k < sizes.light.size(); ++k)
          if (std::max(1, sizes.gameWidth >> k) == width) own = std::max(own, sizes.light[k]);
        if (width > sizes.gameWidth) own = game(0);
        want = std::max(sizes.factor * base, std::min(base, own)), low = 0.3, high = 2;
      } else if (sizes.kind == Sizes::Game && !sizes.light.empty()) {
        const double shift = std::log2(static_cast<double>(std::max(p.w, p.h)) / sizes.cells / std::max(1, sizes.gameSide));
        want = game(static_cast<int>(std::lround(n - shift))) * base / std::max(game(0), 1e-6) * sizes.factor, low = 0.6, high = 2.5;
      }
      for (int round = 0; want >= 0 && round < (sizes.kind == Sizes::Held ? 4 : 1); ++round) {
        const float f = static_cast<float>(std::clamp(want / std::max(Light(shown), 1e-6), low, high));
        for (size_t i = 0; i < shown.v.size(); ++i)
          if ((i % 4 != 3) == (least > 0.97f)) shown.v[i] = Clamp01(shown.v[i] * f);
      }
    } else {
      shown = p;
    }
    Bytes b{shown.w, shown.h, std::vector<uint8_t>(shown.v.size())};
    for (size_t i = 0; i < b.v.size(); ++i) {  // (a grain of half a step, so that a slow fade shows no bands)
      const float grain = n ? 0 : (chance.Even() + chance.Even() - 1) * 0.5f;
      b.v[i] = static_cast<uint8_t>(std::clamp(std::lround(shown.v[i] * 255 + grain), 0l, 255l));
    }
    if (plain) {
      out->append(reinterpret_cast<const char*>(b.v.data()), b.v.size());
      continue;
    }
    for (int by = 0; by < (b.h + 3) / 4; ++by)
      for (int bx = 0; bx < (b.w + 3) / 4; ++bx) {
        float px[16][4];
        for (int i = 0; i < 16; ++i) {
          const uint8_t* from = &b.v[(static_cast<size_t>(std::min(by * 4 + i / 4, b.h - 1)) * b.w + std::min(bx * 4 + i % 4, b.w - 1)) * 4];
          for (int c = 0; c < 4; ++c) px[i][c] = from[c];
        }
        bc7 ? Bc7(px, out) : bc5 ? Bc5(px, out) : Bc3(px, out);
      }
  }
  return true;
}

}  // namespace moho::ui::cards
