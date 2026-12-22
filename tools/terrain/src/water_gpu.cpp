// Step 2b on the card: the same moving water as water.cpp, line for line; read that first. Three programs a step, each
// writes only its own point and reads its neighbours as they were before: no races, the same bytes every run.
#include "gpu.h"

namespace terrain {
namespace {
const char* const kPipes = R"(
cbuffer C : register(b0) { SIZE float dtCellG, dt, cell; }
FIELD(0, rock); FIELD(1, soil); FIELD(2, d); FIELD4(3, f); FIELD4(4, f2);
static const int2 way[4] = {int2(1, 0), int2(0, 1), int2(-1, 0), int2(0, -1)};
[numthreads(8, 8, 1)] void Pipes(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  const float h = rock[q] + soil[q] + d[q];
  const float4 old = f[q];
  float4 r = 0;
  float sum = 0;
  for (int k = 0; k < 4; k++) {
    const int u = i + way[k].x, v = j + way[k].y;
    if (Inside(u, v, nx, nz)) {
      const uint o = uint(v) * nx + uint(u);
      r[k] = max(0.0f, old[k] * 0.995f + dtCellG * (h - rock[o] - soil[o] - d[o]));
    }
    sum += r[k];
  }
  const float have = d[q] * cell * cell;
  if (sum * dt > have && sum > 0) r *= have / (sum * dt);
  f2[q] = r;
}
)";

const char* const kFlow = R"(
cbuffer C : register(b0) { SIZE float dt, cell, rainDt; uint raining, even, seed; }
FIELD4(0, f); FIELD(1, d); FIELD(2, s); FIELD(3, d2); FIELD(4, s2); FIELD(5, vel);
static const int2 way[4] = {int2(1, 0), int2(0, 1), int2(-1, 0), int2(0, -1)};
[numthreads(8, 8, 1)] void Flow(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  float into = 0, bring = 0, leave = 0, vx = 0, vz = 0;
  const float4 own = f[q];
  for (int k = 0; k < 4; k++) {
    leave += own[k];
    const int u = i - way[k].x, v = j - way[k].y;
    float c = 0;
    if (Inside(u, v, nx, nz)) {
      const uint o = uint(v) * nx + uint(u);
      c = f[o][k];
      into += c;
      const float there = d[o];
      if (there > 1e-6f) bring += c * dt / (there * cell * cell) * s[o];
    }
    vx += float(way[k].x) * (c + own[k]) * 0.5f;
    vz += float(way[k].y) * (c + own[k]) * 0.5f;
  }
  const float before = d[q];
  float now = max(0.0f, before + dt * (into - leave) / (cell * cell));
  const float keep = before > 1e-6f ? max(0.0f, 1 - leave * dt / (before * cell * cell)) : 1.0f;
  s2[q] = s[q] * keep + bring;
  const float mean = max(0.02f, 0.5f * (before + now));
  vel[q] = min(8.0f, sqrt(vx * vx + vz * vz) / (cell * mean));
  if (raining) {
    const float drops = even ? 0.5f * (Hash01(i, j, seed) + Hash01(int(nx) - 1 - i, int(nz) - 1 - j, seed)) : Hash01(i, j, seed);
    now += rainDt * (0.6f + 0.8f * drops);
  }
  d2[q] = now;
}
)";

const char* const kCarve = R"(
cbuffer C : register(b0) { SIZE float dt, cell, sea, carry, takeRock, takeSoil, lay, thin, deepest, dries, total, scale, flat, least, gather; uint shaped, noPits; }
FIELD(0, rock); FIELD(1, soil); FIELD(2, rock2); FIELD(3, soil2); FIELD(4, d); FIELD(5, s); FIELD(6, vel);
FIELD(7, holding); FIELD(8, stream); FIELD(9, bedAt); FIELD(10, bedValue);
uint Near(int u, int v) { return uint(clamp(v, 0, int(nz) - 1)) * nx + uint(clamp(u, 0, int(nx) - 1)); }
float Rise(uint o, uint p) { return (rock[o] + soil[o] - rock[p] - soil[p]) / (2 * cell); }
[numthreads(8, 8, 1)] void Carve(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  float r = rock[q], l = soil[q], w = d[q], c = s[q];
  const float h = r + l, free = 1 - holding[q];
  const float ex = Rise(Near(i + 1, j), Near(i - 1, j)), ez = Rise(Near(i, j + 1), Near(i, j - 1));
  const float tilt = sqrt(ex * ex + ez * ez), sine = tilt / sqrt(1 + tilt * tilt);
  const bool drowned = h < sea - 0.5f;
  float can = drowned ? 0 : carry * max(flat, sine) * vel[q] * min(w, deepest) * w / max(1e-6f, w + thin);
  if (shaped && !drowned) can = max(0.0f, can * pow(vel[q] * w * 10, gather - 1) - least);
  if (can > c) {
    const float need = can - c;
    float most = 1e9f;
    if (noPits) {
      float low = h;
      for (int v = -1; v <= 1; v++) for (int u = -1; u <= 1; u++) { const uint o = Near(i + u, j + v); low = min(low, rock[o] + soil[o]); }
      most = 0.5f * (h - low);
    }
    const float loose = min(l, min(most, need * takeSoil * dt * 10)) * free;
    l -= loose;
    float at = bedAt[q] + h;
    at -= total * floor(at / total);
    at *= scale;
    const int n = clamp(int(at), 0, 16383);
    const float weak = bedValue[n] + (bedValue[n + 1] - bedValue[n]) * (at - float(n));
    float solid = loose < need ? (need - loose) * takeRock * weak * dt * 10 * free : 0;
    if (noPits) solid = min(solid, max(0.0f, most - loose));
    r -= solid;
    c += loose + solid;
  } else {
    const float down = (c - can) * min(1.0f, lay * dt * 10) * free;
    l += down;
    c -= down;
  }
  s[q] = c;
  rock2[q] = r;
  soil2[q] = l;
  stream[q] += vel[q] * w * dt;
  w *= dries;
  if (drowned) w = max(0.0f, sea - h);
  d[q] = w;
}
)";

const char* const kLevel = R"(
cbuffer C : register(b0) { SIZE float by, wetAt; }
FIELD(0, rock); FIELD(1, soil); FIELD(2, d); FIELD(3, holding); FIELD(4, soil2);
static const int2 way[4] = {int2(1, 0), int2(0, 1), int2(-1, 0), int2(0, -1)};
float Wet(uint o) { return min(1.0f, d[o] / wetAt) * (1 - holding[o]); }
[numthreads(8, 8, 1)] void Level(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  const float l = soil[q], h = rock[q] + l, w = Wet(q);
  float now = l;
  for (int k = 0; k < 4; k++) {
    const int u = i + way[k].x, v = j + way[k].y;
    if (!Inside(u, v, nx, nz)) continue;
    const uint o = uint(v) * nx + uint(u);
    const float there = soil[o], wet = min(w, Wet(o));
    now -= clamp((h - rock[o] - there) * by * wet, -0.25f * there, 0.25f * l);
  }
  soil2[q] = max(0.0f, now);
}
)";
}  // namespace

void RunWater(Gpu& gpu, const Json& w, uint32_t seed, Land* land, WaterState* state) {
  if (!w.Flag("on", true)) return;
  const Area a = land->a;
  const WaterSettings n(w, a);
  const float dt = n.dt, cell = float(a.cell);

  const Gpu::Kernel pipes = gpu.Compile(kPipes, "Pipes"), flow = gpu.Compile(kFlow, "Flow"), carve = gpu.Compile(kCarve, "Carve"), level = n.level > 0 ? gpu.Compile(kLevel, "Level") : -1;
  const BedTable beds(land->beds, a, [](float hard) { return std::pow(6.0f, 0.5f - hard); });
  std::vector<Gpu::Buffer> made;
  struct Free { Gpu& g; std::vector<Gpu::Buffer>& b; ~Free() { try { for (int i : b) g.Free(i); } catch (...) {} } } later{gpu, made};
  auto make = [&](size_t floats, const float* data) { made.push_back(gpu.Make(floats, data)); return made.back(); };
  auto field = [&](const Field& f) { return make(f.v.size(), f.v.data()); };
  auto empty = [&](int each) { return make(a.size() * each, nullptr); };
  Gpu::Buffer rock = field(land->rock), soil = field(land->soil), rock2 = empty(1), soil2 = empty(1);
  Gpu::Buffer d = state->depth.v.size() == a.size() ? field(state->depth) : empty(1), d2 = empty(1);
  Gpu::Buffer s = state->carried.v.size() == a.size() ? field(state->carried) : empty(1), s2 = empty(1), f = empty(4), f2 = empty(4);
  const Gpu::Buffer vel = empty(1), holding = field(land->holding), stream = field(land->stream);
  const Gpu::Buffer bedAt = field(beds.at), bedValue = make(beds.value.size(), beds.value.data());

  const struct { float dtCellG, dt, cell; } forPipes = {dt * cell * 9.81f, dt, cell};
  struct { float dt, cell, rainDt; uint32_t raining, even, seed; } forFlow = {dt, cell, dt * n.rain, 0, land->turn.on, 0};
  const struct { float dt, cell, sea, carry, takeRock, takeSoil, lay, thin, deepest, dries, total, scale, flat, least, gather; uint32_t shaped, noPits; } forCarve = {
      dt, cell, land->water, n.carry, n.takeRock, n.takeSoil, n.lay, n.thin, n.deepest, std::max(0.0f, 1 - n.dry * dt * 10), beds.total, beds.scale,
      n.flat, n.least, n.gather, n.Shaped(), n.noPits};
  const struct { float by, wetAt; } forLevel = {n.Creep(a.cell), n.kWet};
  for (int step = 0; step < n.steps; step++) {
    gpu.Run(pipes, {rock, soil, d, f, f2}, &forPipes, sizeof forPipes, a.nx, a.nz);
    std::swap(f, f2);
    forFlow.raining = step < n.steps * 0.8;
    forFlow.seed = seed + 900 + step;
    gpu.Run(flow, {f, d, s, d2, s2, vel}, &forFlow, sizeof forFlow, a.nx, a.nz);
    std::swap(d, d2);
    std::swap(s, s2);
    gpu.Run(carve, {rock, soil, rock2, soil2, d, s, vel, holding, stream, bedAt, bedValue}, &forCarve, sizeof forCarve, a.nx, a.nz);
    std::swap(rock, rock2);
    std::swap(soil, soil2);
    if (n.level > 0) {
      gpu.Run(level, {rock, soil, d, holding, soil2}, &forLevel, sizeof forLevel, a.nx, a.nz);
      std::swap(soil, soil2);
    }
  }
  Field r(a), l(a), t(a), carried(a), depth(a);  // (the land is changed only when all of it has come back)
  gpu.Read(rock, &r);
  gpu.Read(soil, &l);
  gpu.Read(stream, &t);
  gpu.Read(s, &carried);
  gpu.Read(d, &depth);
  const Field start = land->Ground();
  land->rock.v.swap(r.v);
  land->soil.v.swap(l.v);
  land->stream.v.swap(t.v);
  SettleWater(start, carried, land);
  *state = {depth, carried};
}

}  // namespace terrain
