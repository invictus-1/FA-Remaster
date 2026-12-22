#include "common.h"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace terrain {

float Sample(const Field& f, double x, double z) {
  double u = std::clamp((x - f.a.x0) / f.a.cell, 0.0, double(f.a.nx - 1)), w = std::clamp((z - f.a.z0) / f.a.cell, 0.0, double(f.a.nz - 1));
  int i = std::min(int(u), f.a.nx - 2), j = std::min(int(w), f.a.nz - 2);
  float s = float(u - i), t = float(w - j);
  const float* p = &f.v[size_t(j) * f.a.nx + i];
  const float* q = p + f.a.nx;
  return (p[0] * (1 - s) + p[1] * s) * (1 - t) + (q[0] * (1 - s) + q[1] * s) * t;
}

float SampleSmooth(const Field& f, double x, double z) {
  double u = std::clamp((x - f.a.x0) / f.a.cell, 0.0, double(f.a.nx - 1)), w = std::clamp((z - f.a.z0) / f.a.cell, 0.0, double(f.a.nz - 1));
  int i = int(u), j = int(w);
  float s = float(u - i), t = float(w - j);
  auto weights = [](float s, float* o) {
    o[0] = 0.5f * (-s + 2 * s * s - s * s * s);
    o[1] = 0.5f * (2 - 5 * s * s + 3 * s * s * s);
    o[2] = 0.5f * (s + 4 * s * s - 3 * s * s * s);
    o[3] = 0.5f * (-s * s + s * s * s);
  };
  float a[4], b[4], r = 0;
  weights(s, a);
  weights(t, b);
  for (int n = 0; n < 4; n++)
    for (int m = 0; m < 4; m++) r += a[m] * b[n] * f.Near(i + m - 1, j + n - 1);
  return r;
}

Field Resample(const Field& f, const Area& to) {
  Field r(to);
  Parallel(to.nz, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < to.nx; i++) r.at(i, j) = SampleSmooth(f, to.X(i), to.Z(j));
  });
  return r;
}

void Even(const Turn& t, Field* f) {
  if (!t.on) return;
  const Area& a = f->a;
  Field r = *f;
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const double x = a.X(i), z = a.Z(j);
        const float free = t.Free(x, z);
        if (free >= 1) continue;
        const int u = int(std::lround((2 * t.x - x - a.x0) / a.cell)), v = int(std::lround((2 * t.z - z - a.z0) / a.cell));
        if (u < 0 || v < 0 || u >= a.nx || v >= a.nz) continue;
        const float mean = 0.5f * (f->at(i, j) + f->at(u, v));
        r.at(i, j) = Mix(mean, f->at(i, j), free);
      }
  });
  f->v.swap(r.v);
}

namespace {
int g_threads = 8;

class Pool {
 public:
  ~Pool() {
    { std::lock_guard<std::mutex> l(m_); stop_ = true; }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
  }
  void Run(int count, const std::function<void(int, int)>& fn) {
    int want = std::max(1, g_threads) - 1;
    while (int(threads_.size()) < want) threads_.emplace_back([this, now = round_] { Loop(now); });
    int piece = std::max(1, count / (std::max(1, g_threads) * 4));
    {
      std::lock_guard<std::mutex> l(m_);
      fn_ = &fn; count_ = count; piece_ = piece; next_ = 0; busy_ = int(threads_.size()); round_++;
    }
    wake_.notify_all();
    Work();
    std::unique_lock<std::mutex> l(m_);
    done_.wait(l, [this] { return busy_ == 0; });
  }

 private:
  void Work() {
    for (;;) {
      int a = next_.fetch_add(piece_);
      if (a >= count_) return;
      (*fn_)(a, std::min(count_, a + piece_));
    }
  }
  void Loop(uint64_t seen) {  // (seen: the rounds before it was there are not its own)
    for (;;) {
      {
        std::unique_lock<std::mutex> l(m_);
        wake_.wait(l, [&] { return stop_ || round_ != seen; });
        if (stop_) return;
        seen = round_;
      }
      Work();
      std::lock_guard<std::mutex> l(m_);
      if (--busy_ == 0) done_.notify_all();
    }
  }
  std::vector<std::thread> threads_;
  std::mutex m_;
  std::condition_variable wake_, done_;
  const std::function<void(int, int)>* fn_ = nullptr;
  int count_ = 0, piece_ = 1, busy_ = 0;
  std::atomic<int> next_{0};
  uint64_t round_ = 0;
  bool stop_ = false;
};
}  // namespace

void SetThreads(int n) { g_threads = std::clamp(n, 1, 64); }
int Threads() { return g_threads; }

void Parallel(int count, const std::function<void(int, int)>& fn) {
  if (count <= 0) return;
  if (g_threads <= 1) return fn(0, count);
  static Pool pool;
  pool.Run(count, fn);
}

void WriteWhole(const std::string& path, const void* data, size_t size) {
  const std::string part = path + ".part";
  FILE* f = std::fopen(part.c_str(), "wb");
  if (!f) throw std::runtime_error("cannot write " + path);
  const bool all = std::fwrite(data, 1, size, f) == size;
  std::error_code no;
  if (std::fclose(f) != 0 || !all) { std::filesystem::remove(part, no); throw std::runtime_error("cannot write all of " + path); }
  std::filesystem::rename(part, path, no);
  if (no) {
    const std::string why = no.message();
    std::filesystem::remove(part, no);
    throw std::runtime_error("cannot write " + path + ": " + why);
  }
}

uint32_t Hash(int32_t x, int32_t y, uint32_t seed) {
  uint32_t h = seed * 0x9E3779B1u ^ uint32_t(x) * 0x85EBCA77u ^ uint32_t(y) * 0xC2B2AE3Du;
  h ^= h >> 15; h *= 0x2C1B3C6Du;
  h ^= h >> 12; h *= 0x297A2D39u;
  return h ^ (h >> 15);
}

float Noise(double x, double z, uint32_t seed) {
  double fx = std::floor(x), fz = std::floor(z);
  int32_t i = int32_t(fx), j = int32_t(fz);
  float s = float(x - fx), t = float(z - fz);
  auto grad = [&](int a, int b) {
    float w = Hash01(i + a, j + b, seed) * 6.2831853f;
    return std::cos(w) * (s - a) + std::sin(w) * (t - b);
  };
  auto ease = [](float v) { return v * v * v * (v * (v * 6 - 15) + 10); };
  float u = ease(s), v = ease(t);
  return 1.45f * Mix(Mix(grad(0, 0), grad(1, 0), u), Mix(grad(0, 1), grad(1, 1), u), v);
}

float Fbm(double x, double z, uint32_t seed, int octaves, float gain) {
  float sum = 0, amp = 1, norm = 0;
  for (int o = 0; o < octaves; o++) {
    sum += amp * Noise(x, z, seed + 101 * o);
    norm += amp;
    amp *= gain;
    double a = x * 1.6 + z * 1.2, b = -x * 1.2 + z * 1.6;  // turned and doubled, so that no lattice lines up
    x = a + 17.3; z = b - 9.1;
  }
  return sum / norm;
}

float Ridged(double x, double z, uint32_t seed, int octaves, float gain) {
  float sum = 0, amp = 1, norm = 0, weight = 1;
  for (int o = 0; o < octaves; o++) {
    float n = 1 - std::fabs(Noise(x, z, seed + 131 * o));
    n *= n;
    sum += amp * n * weight;
    norm += amp;
    weight = Clamp01(n * 1.6f);
    amp *= gain;
    double a = x * 1.6 + z * 1.2, b = -x * 1.2 + z * 1.6;
    x = a - 5.7; z = b + 21.9;
  }
  return sum / norm;
}

// The lower envelope of parabolas, first along the columns, then along the rows (Felzenszwalb and Huttenlocher's method).
Field DistanceInside(const Grid<uint8_t>& in) {
  const int nx = in.a.nx, nz = in.a.nz;
  const double far = 1e12;
  std::vector<double> g(in.v.size());
  auto line = [](const std::vector<double>& f, std::vector<double>& d, int n, std::vector<int>& v, std::vector<double>& z) {
    int k = 0;
    v[0] = 0; z[0] = -1e300; z[1] = 1e300;
    for (int q = 1; q < n; q++) {
      double s;
      for (;;) {
        s = ((f[q] + double(q) * q) - (f[v[k]] + double(v[k]) * v[k])) / (2.0 * (q - v[k]));
        if (s > z[k] || k == 0) break;
        k--;
      }
      if (s <= z[k]) { v[k] = q; z[k + 1] = 1e300; continue; }
      k++;
      v[k] = q; z[k] = s; z[k + 1] = 1e300;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
      while (z[k + 1] < q) k++;
      d[q] = double(q - v[k]) * (q - v[k]) + f[v[k]];
    }
  };
  Parallel(nx, [&](int a, int b) {
    std::vector<double> f(nz), d(nz), z(nz + 1);
    std::vector<int> v(nz);
    for (int i = a; i < b; i++) {
      for (int j = 0; j < nz; j++) f[j] = in.at(i, j) ? far : 0;
      line(f, d, nz, v, z);
      for (int j = 0; j < nz; j++) g[size_t(j) * nx + i] = d[j];
    }
  });
  Field r(in.a);
  Parallel(nz, [&](int a, int b) {
    std::vector<double> f(nx), d(nx), z(nx + 1);
    std::vector<int> v(nx);
    for (int j = a; j < b; j++) {
      for (int i = 0; i < nx; i++) f[i] = g[size_t(j) * nx + i];
      line(f, d, nx, v, z);
      for (int i = 0; i < nx; i++) r.at(i, j) = float(std::sqrt(d[i]) * in.a.cell);
    }
  });
  return r;
}

Field Blur(const Field& f, double radius) {
  int r = std::max(0, int(std::lround(radius / f.a.cell / 1.7)));
  if (r == 0) return f;
  Field a = f, b(f.a);
  const int nx = f.a.nx, nz = f.a.nz;
  const float k = 1.0f / (2 * r + 1);
  for (int pass = 0; pass < 3; pass++) {
    Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++) {
        double s = 0;
        for (int i = -r; i <= r; i++) s += a.Near(i, j);
        for (int i = 0; i < nx; i++) {
          b.at(i, j) = float(s * k);
          s += a.Near(i + r + 1, j) - a.Near(i - r, j);
        }
      }
    });
    Parallel(nx, [&](int from, int to) {
      for (int i = from; i < to; i++) {
        double s = 0;
        for (int j = -r; j <= r; j++) s += b.Near(i, j);
        for (int j = 0; j < nz; j++) {
          a.at(i, j) = float(s * k);
          s += b.Near(i, j + r + 1) - b.Near(i, j - r);
        }
      }
    });
  }
  return a;
}

}  // namespace terrain
