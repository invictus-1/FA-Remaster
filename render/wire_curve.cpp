// (wire_curve.h)
#include "wire_curve.h"

#include <algorithm>
#include <cmath>

namespace render {

namespace {

constexpr size_t kSteps = 32;

struct Curve {
  Vec3 p[4];
  Vec3 At(float t) const {
    const float u = 1 - t;
    return p[0] * (u * u * u) + p[1] * (3 * u * u * t) + p[2] * (3 * u * t * t) + p[3] * (t * t * t);
  }
  Vec3 Way(float t) const {
    const float u = 1 - t;
    return (p[1] - p[0]) * (u * u) + (p[2] - p[1]) * (2 * u * t) + (p[3] - p[2]) * (t * t);
  }
  float Long(size_t steps) const {
    float all = 0;
    Vec3 was = p[0];
    for (size_t i = 1; i <= steps; ++i) {
      const Vec3 now = At(static_cast<float>(i) / static_cast<float>(steps));
      all += Length(now - was);
      was = now;
    }
    return all;
  }
};

Curve CurveOf(const WireEnds& e, float length, float sag) {
  const Vec3 a = Normalize(e.wayA + e.down * (sag * 0.8f)), b = Normalize(e.wayB + e.down * (sag * 0.8f));
  auto with = [&](float k) { return Curve{{e.a, e.a + a * k, e.b + b * k, e.b}}; };
  float low = length * 0.06f, high = length * 2;
  if (with(low).Long(16) >= length) return with(low);
  for (int i = 0; i < 14; ++i) {
    const float k = (low + high) * 0.5f;
    (with(k).Long(16) < length ? low : high) = k;
  }
  return with((low + high) * 0.5f);
}

// Where along t each share of its length lies.
float Along(const Curve& c, float to[kSteps + 1]) {
  to[0] = 0;
  Vec3 was = c.p[0];
  for (size_t i = 1; i <= kSteps; ++i) {
    const Vec3 now = c.At(static_cast<float>(i) / static_cast<float>(kSteps));
    to[i] = to[i - 1] + Length(now - was);
    was = now;
  }
  return to[kSteps];
}
float Find(const float to[kSteps + 1], float at) {
  size_t i = 1;
  while (i < kSteps && to[i] < at) ++i;
  return (static_cast<float>(i - 1) + std::clamp((at - to[i - 1]) / std::max(to[i] - to[i - 1], 1e-9f), 0.0f, 1.0f)) / static_cast<float>(kSteps);
}

}  // namespace

Quat TurnOf(Vec3 x, Vec3 y, Vec3 z) {
  const float trace = x.x + y.y + z.z;
  Quat q;
  if (trace > 0) {
    const float s = std::sqrt(trace + 1) * 2;
    q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s * 0.25f};
  } else if (x.x > y.y && x.x > z.z) {
    const float s = std::sqrt(std::max(1 + x.x - y.y - z.z, 1e-12f)) * 2;
    q = {s * 0.25f, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
  } else if (y.y > z.z) {
    const float s = std::sqrt(std::max(1 + y.y - x.x - z.z, 1e-12f)) * 2;
    q = {(y.x + x.y) / s, s * 0.25f, (z.y + y.z) / s, (z.x - x.z) / s};
  } else {
    const float s = std::sqrt(std::max(1 + z.z - x.x - y.y, 1e-12f)) * 2;
    q = {(z.x + x.z) / s, (z.y + y.z) / s, s * 0.25f, (x.y - y.x) / s};
  }
  return q;
}

float WireJoints(const WireEnds& ends, float length, float sag, size_t count, WireJoint* joints) {
  const Curve c = CurveOf(ends, length, sag);
  float to[kSteps + 1];
  const float all = Along(c, to);
  Vec3 was = Normalize(ends.wayA), x = ends.side;
  for (size_t i = 0; i < count; ++i) {
    const float t = Find(to, all * (static_cast<float>(i) + 0.5f) / static_cast<float>(count));
    Vec3 y = c.Way(t);
    y = Length(y) < 1e-9f ? was : Normalize(y);
    // (its x turned along with the bend, by the shortest way)
    const Vec3 round = Cross(was, y);
    const float cosine = std::clamp(Dot(was, y), -0.9999f, 1.0f);
    x = x * cosine + Cross(round, x) + round * (Dot(round, x) / (1 + cosine));
    x = x - y * Dot(x, y);
    x = Length(x) < 1e-6f ? Normalize(Cross(y, std::fabs(y.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0})) : Normalize(x);
    joints[i].at = c.At(t), joints[i].turn = TurnOf(x, y, Cross(x, y));
    was = y;
  }
  return all;
}

void WireLine(const WireEnds& ends, float length, float sag, size_t count, Vec3* line) {
  const Curve c = CurveOf(ends, length, sag);
  float to[kSteps + 1];
  const float all = Along(c, to);
  for (size_t i = 0; i < count; ++i) line[i] = c.At(Find(to, all * static_cast<float>(i) / static_cast<float>(std::max<size_t>(count, 2) - 1)));
}

}  // namespace render
