// Step 3 on the card: the same sliding as gravity.cpp, line for line; read that first.
#include "gpu.h"

namespace terrain {
namespace {
#define SHARED R"(
cbuffer C : register(b0) { SIZE float cell, slant, rest, crumble, kept, total, scale; }
static const int2 way[8] = {int2(1, 0), int2(1, 1), int2(0, 1), int2(-1, 1), int2(-1, 0), int2(-1, -1), int2(0, -1), int2(1, -1)};
float Far(int k) { return (k & 1) ? slant : cell; }
)"
const char* const kBreak = SHARED R"(
FIELD(0, rock); FIELD(1, soil); FIELD(2, rock2); FIELD(3, soil2); FIELD(4, holding); FIELD(5, bedAt); FIELD(6, bedValue);
[numthreads(8, 8, 1)] void Break(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  const float r = rock[q];
  float at = bedAt[q] + r;
  at -= total * floor(at / total);
  at *= scale;
  const int n = clamp(int(at), 0, 16383);
  const float steep = bedValue[n] + (bedValue[n + 1] - bedValue[n]) * (at - float(n));
  float over = 0;
  for (int k = 0; k < 8; k++) {
    const uint o = uint(clamp(j + way[k].y, 0, int(nz) - 1)) * nx + uint(clamp(i + way[k].x, 0, int(nx) - 1));
    over = max(over, r - rock[o] - steep * Far(k));
  }
  const float b = over > 0 ? over * crumble * (1 - holding[q]) : 0;
  rock2[q] = r - b;
  soil2[q] = soil[q] + b * kept;
}
)";
const char* const kGive = SHARED R"(
FIELD(0, rock); FIELD(1, soil); FIELD(2, gives); FIELD(3, share);
[numthreads(8, 8, 1)] void Give(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  const float h = rock[q] + soil[q], have = soil[q];
  float sum = 0;
  for (int k = 0; k < 8; k++) {
    const int u = i + way[k].x, v = j + way[k].y;
    if (!Inside(u, v, nx, nz)) continue;
    const uint o = uint(v) * nx + uint(u);
    const float over = h - rock[o] - soil[o] - rest * Far(k);
    sum += over > 0 ? over * 0.12f : 0;
  }
  gives[q] = min(sum, have);
  share[q] = sum > have ? have / sum : 1;
}
)";
const char* const kTake = SHARED R"(
FIELD(0, rock); FIELD(1, soil); FIELD(2, gives); FIELD(3, share); FIELD(4, soil2);
[numthreads(8, 8, 1)] void Take(uint3 id : SV_DispatchThreadID) {
  POINT(id)
  const float r = rock[q], l = soil[q];
  float s = l - gives[q];
  for (int k = 0; k < 8; k++) {
    const int u = i + way[k].x, v = j + way[k].y;
    if (!Inside(u, v, nx, nz)) continue;
    const uint o = uint(v) * nx + uint(u);
    const float over = rock[o] + soil[o] - r - l - rest * Far(k);
    s += (over > 0 ? over * 0.12f : 0) * share[o];
  }
  soil2[q] = max(0.0f, s);
}
)";
}  // namespace

void Slide(Gpu& gpu, const Json& g, Land* land) {
  if (!g.Flag("on", true)) return;
  const SlideSettings n(g);
  const Area a = land->a;
  const Gpu::Kernel breaks = gpu.Compile(kBreak, "Break"), give = gpu.Compile(kGive, "Give"), take = gpu.Compile(kTake, "Take");
  const BedTable beds(land->beds, a, [&](float hard) { return n.steepSoft + (n.steepHard - n.steepSoft) * hard * hard; });
  std::vector<Gpu::Buffer> made;
  struct Free { Gpu& g; std::vector<Gpu::Buffer>& b; ~Free() { try { for (int i : b) g.Free(i); } catch (...) {} } } later{gpu, made};
  auto make = [&](size_t floats, const float* data) { made.push_back(gpu.Make(floats, data)); return made.back(); };
  Gpu::Buffer rock = make(a.size(), land->rock.v.data()), soil = make(a.size(), land->soil.v.data()), rock2 = make(a.size(), nullptr), soil2 = make(a.size(), nullptr);
  const Gpu::Buffer gives = make(a.size(), nullptr), share = make(a.size(), nullptr), holding = make(a.size(), land->holding.v.data());
  const Gpu::Buffer bedAt = make(a.size(), beds.at.v.data()), bedValue = make(beds.value.size(), beds.value.data());
  const struct { float cell, slant, rest, crumble, kept, total, scale; } c = {
      float(a.cell), float(a.cell * std::sqrt(2.0)), n.rest, n.crumble, 1 - n.lost, beds.total, beds.scale};
  for (int round = 0; round < n.rounds; round++) {
    gpu.Run(breaks, {rock, soil, rock2, soil2, holding, bedAt, bedValue}, &c, sizeof c, a.nx, a.nz);
    std::swap(rock, rock2);
    std::swap(soil, soil2);
    gpu.Run(give, {rock, soil, gives, share}, &c, sizeof c, a.nx, a.nz);
    gpu.Run(take, {rock, soil, gives, share, soil2}, &c, sizeof c, a.nx, a.nz);
    std::swap(soil, soil2);
  }
  Field r(a), l(a);
  gpu.Read(rock, &r);
  gpu.Read(soil, &l);
  land->rock.v.swap(r.v);
  land->soil.v.swap(l.v);
  Even(land->turn, &land->rock);
  Even(land->turn, &land->soil);
}

}  // namespace terrain
