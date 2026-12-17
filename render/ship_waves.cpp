// [shipwaves] (ship_waves.h)
#include "ship_waves.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr double kStep = 1.0 / 30;
constexpr int kMostSteps = 3;

const char kShader[] = R"hlsl(
cbuffer Waves : register(b1) {
  float4 cells;    // x cells a side; y a cell's size; z, w the first cell's corner (world x, z)
  int4 shift;      // x, y where cell i is read in the field read, less i; z the hulls; w 1: the field read is empty
  float4 wave;     // x gravity dt^2 / cell; y the motion kept a step; z the height kept a step; w the foam kept a step
  float4 mapInfo;  // x, y the map's width and height; z world units of the heights' largest value; w the water's level
  float4 from;     // x the field read's cell / this one's; y, z its first cell's corner; w how far between two steps it is shown
  float4 area;     // (Combine) the ripples' square: its first cell's corner, a cell's size, its side in cells
  float4 hulls[96];  // a hull: x, z, its way; its half length and half beam, how deep, the softness of its ends; how hard it churns
};
Texture2D<float> nowIn : register(t0);
Texture2D<float> beforeIn : register(t1);
Texture2D<float> foamIn : register(t2);
Texture2D<float> heights : register(t3);
Texture2D<float4> slopeIn : register(t4);
Texture2D<float4> rippleIn : register(t5);
RWTexture2D<float> nowOut : register(u0);
RWTexture2D<float> beforeOut : register(u1);
RWTexture2D<float> foamOut : register(u2);
RWTexture2D<float4> slopeOut : register(u3);
RWTexture2D<float4> bothOut : register(u4);

// (what the heights round a cell pull at it: the weights' answer to a wave is its wave number)
static const float kPull[49] = {
    2.086220, -0.279382, -0.011723, -0.011681, -0.001539, -0.003159, -0.004259,
    -0.279382, -0.111479, -0.017999, -0.000245, -0.006527, 0.003063, -0.005547,
    -0.011723, -0.017999, 0.002631, 0.000437, -0.004727, 0.007143, -0.003277,
    -0.011681, -0.000245, 0.000437, -0.005915, -0.006233, 0.003975, -0.007360,
    -0.001539, -0.006527, -0.004727, -0.006233, -0.006777, 0.001362, -0.007796,
    -0.003159, 0.003063, 0.007143, 0.003975, 0.001362, 0.011137, 0.001747,
    -0.004259, -0.005547, -0.003277, -0.007360, -0.007796, 0.001747, -0.015421};

float GroundAt(float2 xz) {
  float2 p = clamp(xz, 0, mapInfo.xy);
  return heights.Load(int3(int2(p + 0.5), 0)) * mapInfo.z;
}
bool Out(int2 at) { return shift.w != 0 || any(at < 0) || any(at >= int(cells.x)); }
// (the field read at a cell of this step's: the same cells shifted, or cells of another size)
float Read(Texture2D<float> field, int2 i) {
  if (from.x == 1) {
    int2 at = i + shift.xy;
    return Out(at) ? 0 : field.Load(int3(at, 0));
  }
  float2 at = ((cells.zw + (float2(i) + 0.5) * cells.y) - from.yz) / (cells.y * from.x) - 0.5;
  int2 c = int2(floor(at));
  float2 t = at - floor(at);
  float a = Out(c) ? 0 : field.Load(int3(c, 0)), b = Out(c + int2(1, 0)) ? 0 : field.Load(int3(c + int2(1, 0), 0));
  float d = Out(c + int2(0, 1)) ? 0 : field.Load(int3(c + int2(0, 1), 0)), e = Out(c + int2(1, 1)) ? 0 : field.Load(int3(c + int2(1, 1), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}
// How deep the hulls press the water at a place; `churned`: how hard the water there is being churned.
float Pressed(float2 world, out float churned) {
  float deep = 0;
  churned = 0;
  for (int k = 0; k < shift.z; ++k) {
    float4 a = hulls[k * 3], b = hulls[k * 3 + 1];
    float2 off = world - a.xy;
    float along = dot(off, a.zw), across = dot(off, float2(a.w, -a.z));
    float w = across / b.y;
    if (abs(along) > b.x + b.w || abs(w) >= 1) continue;
    float end = smoothstep(0, 1, (b.x + b.w * 0.5 - abs(along)) / b.w);
    deep += end * (1 - w * w) * b.z;
    churned = max(churned, hulls[k * 3 + 2].x * end * saturate(1.6 - 2.4 * abs(w)) * saturate(0.5 - along / b.x));
  }
  return deep;
}

#define REACH 6
#define TILE 28
groupshared float tile[TILE * TILE];

[numthreads(16, 16, 1)] void Step(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint index : SV_GroupIndex, uint3 local : SV_GroupThreadID) {
  int2 corner = int2(group.xy) * 16 - REACH;
  [unroll] for (uint part = 0; part < 4; ++part) {
    uint k = index + part * 256;
    if (k < TILE * TILE) {
      int2 i = corner + int2(k % TILE, k / TILE);
      float unused;
      tile[k] = Read(nowIn, i) + Pressed(cells.zw + (float2(i) + 0.5) * cells.y, unused);
    }
  }
  GroupMemoryBarrierWithGroupSync();
  int2 i = int2(id.xy);
  int at = (int(local.y) + REACH) * TILE + int(local.x) + REACH;
  float pull = 0;
  [unroll] for (int y = -REACH; y <= REACH; ++y)
    [unroll] for (int x = -REACH; x <= REACH; ++x) pull += kPull[abs(y) * 7 + abs(x)] * tile[at + y * TILE + x];
  float2 world = cells.zw + (float2(i) + 0.5) * cells.y;
  float h = Read(nowIn, i), was = Read(beforeIn, i);
  float depth = mapInfo.w - GroundAt(world);
  float churned, here = Pressed(world, churned);
  // (at the square's edges and at the shore the waves die out)
  float edge = float(min(min(i.x, i.y), int(cells.x) - 1 - max(i.x, i.y)));
  float kept = lerp(0.8, 1.0, saturate(edge / 32)) * lerp(0.7, 1.0, saturate(depth / 0.6));
  // (it comes to rest pressed down under a hull, not level: what is left round a ship lying still is then that hollow alone)
  float next = depth <= 0 ? 0 : (h + here + (h - was) * wave.y - wave.x * pull) * wave.z * kept - here;
  nowOut[i] = clamp(next, -1, 1);
  beforeOut[i] = h;  // (as it was shown)
  // the foam: where a crest stands too steep, and where a hull has churned the water; left where it is
  float2 slope = float2(tile[at + 1] - tile[at - 1], tile[at + TILE] - tile[at - TILE]) / (2 * cells.y);
  float breaks = here > 0 ? 0 : 0.9 * smoothstep(0.20, 0.50, length(slope)) * saturate(h * 14);
  foamOut[i] = depth <= 0 ? 0 : max(Read(foamIn, i) * wave.w, max(breaks, churned));
}

// What is shown: between the last two steps, its slopes, the foam. The hollow a hull presses is filled by the hull itself, so
// it is not shown: round a ship lying still the sea is as it was, round one under way only what it makes there.
#define SHOWN 10
groupshared float shown[SHOWN * SHOWN];
float Shown(int2 i) {
  i = clamp(i, 0, int(cells.x) - 1);
  float h = lerp(beforeIn.Load(int3(i, 0)), nowIn.Load(int3(i, 0)), from.w), unused;
  float2 world = cells.zw + (float2(i) + 0.5) * cells.y;
  float deep = Pressed(world, unused);
  return h < 0 ? min(h + deep, 0) : h;  // (filled up to the sea's level at most: never higher than the wave itself)
}
[numthreads(8, 8, 1)] void Slopes(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint index : SV_GroupIndex, uint3 local : SV_GroupThreadID) {
  [unroll] for (uint part = 0; part < 2; ++part) {
    uint k = index + part * 64;
    if (k < SHOWN * SHOWN) shown[k] = Shown(int2(group.xy) * 8 - 1 + int2(k % SHOWN, k / SHOWN));
  }
  GroupMemoryBarrierWithGroupSync();
  int2 i = int2(id.xy);
  int at = (int(local.y) + 1) * SHOWN + int(local.x) + 1;
  float l = shown[at - 1], r = shown[at + 1], d = shown[at - SHOWN], u = shown[at + SHOWN];
  float ld = shown[at - SHOWN - 1], rd = shown[at - SHOWN + 1], lu = shown[at + SHOWN - 1], ru = shown[at + SHOWN + 1];
  slopeOut[i] = float4(shown[at], (2 * (r - l) + (rd - ld) + (ru - lu)) / (8 * cells.y), (2 * (u - d) + (lu - ld) + (ru - rd)) / (8 * cells.y), foamIn.Load(int3(i, 0)));
}

[numthreads(8, 8, 1)] void Combine(uint3 id : SV_DispatchThreadID) {
  int2 i = int2(id.xy);
  if (any(i >= int(area.w))) return;
  float2 world = area.xy + (float2(i) + 0.5) * area.z;
  float2 at = (world - cells.zw) / cells.y - 0.5;
  float4 sum = 0;
  if (all(at > 2) && all(at < cells.x - 3)) {  // (smoothly between the cells: they are coarser than the ripples' close in)
    float2 t = frac(at);
    int2 c = int2(floor(at));
    float2 w[4] = {(1 - t) * (1 - t) * (1 - t) / 6, (4 - 6 * t * t + 3 * t * t * t) / 6, (1 + 3 * t + 3 * t * t - 3 * t * t * t) / 6, t * t * t / 6};
    [unroll] for (int y = 0; y < 4; ++y)
      [unroll] for (int x = 0; x < 4; ++x) sum += slopeIn.Load(int3(c + int2(x - 1, y - 1), 0)) * (w[x].x * w[y].y);
  }
  float3 ripple = rippleIn.Load(int3(i, 0)).xyz;
  // the fourth part: up to 1 how much of the slope is the ships' (the water makes that much of it stronger, not the rings of a
  // splash); over 1 their foam, which lies on their waves alone
  float ships = dot(sum.yz, sum.yz), foam = saturate(sum.w), foamy = saturate(foam * 8);
  bothOut[i] = float4(ripple + sum.xyz, lerp(ships / (ships + dot(ripple.yz, ripple.yz) + 1e-6), 1, foamy) + foam * foamy);
}
)hlsl";

struct Constants {
  float cells[4];
  int32_t shift[4];
  float wave[4];
  float mapInfo[4];
  float from[4];
  float area[4];
  float hulls[ShipWaves::kMostHulls * 3][4];
};

}  // namespace

ShipWaves::~ShipWaves() {
  for (gfx::Texture t : {now_[0], now_[1], before_[0], before_[1], foam_[0], foam_[1], slope_, both_})
    if (t) device_->Destroy(t);
  for (gfx::Pipeline p : {step_, slopes_, combine_})
    if (p) device_->Destroy(p);
}

void ShipWaves::Clear() {
  fresh_ = true;
  hulls_.clear();
  seen_.clear();
  hullsAt_ = -1;
  last_ = -1e9;
  stepped_ = -1;
  due_ = 0;
}

void ShipWaves::Begin(double clock) {
  // (the clock went back or leapt: calm water again)
  if (stepped_ < 0 || clock < stepped_ - 0.25 || clock - stepped_ > 2) {
    Clear();
    stepped_ = clock;
  }
  hulls_.clear();
  clock_ = clock;
  due_ = std::max(static_cast<int>(std::floor((clock - stepped_) / kStep + 1e-3)), 0);
  stepped_ += due_ * kStep;
  if (due_ > kMostSteps) {
    due_ = kMostSteps;
    stepped_ = clock;
  }
}

bool ShipWaves::Near(const Camera& camera) const {
  for (const Hull& h : hulls_)  // (the widest square drawn, and a little past it)
    if (std::max(std::fabs(h.x - camera.target.x), std::fabs(h.z - camera.target.z)) < kCells * 0.25f + 32) return true;
  return false;
}

bool ShipWaves::Ready(int side) {
  if (tried_) return made_;
  tried_ = true;
  std::string error;
  gfx::ComputeDesc cd;
  cd.source = kShader;
  cd.name = "ships' waves: step";
  cd.entry = "Step";
  step_ = device_->CreateCompute(cd, &error);
  if (step_) {
    cd.name = "ships' waves: slopes";
    cd.entry = "Slopes";
    slopes_ = device_->CreateCompute(cd, &error);
  }
  if (slopes_) {
    cd.name = "ships' waves: over the ripples";
    cd.entry = "Combine";
    combine_ = device_->CreateCompute(cd, &error);
  }
  if (combine_) {
    gfx::TargetDesc td;
    td.storage = true;
    td.width = td.height = kCells;
    for (int k = 0; k < 2; ++k) {
      td.format = gfx::Format::R32F;
      now_[k] = device_->CreateTarget(td);
      before_[k] = device_->CreateTarget(td);
      td.format = gfx::Format::R16F;
      foam_[k] = device_->CreateTarget(td);
    }
    td.format = gfx::Format::RGBA16F;
    slope_ = device_->CreateTarget(td);
    td.width = td.height = side;
    both_ = device_->CreateTarget(td);
    made_ = now_[0] && now_[1] && before_[0] && before_[1] && foam_[0] && foam_[1] && slope_ && both_;
    if (!made_) error = "its storage targets cannot be made";
  }
  if (!made_) fprintf(stderr, "render: the ships' waves cannot be used (%s)\n", error.c_str());
  return made_;
}

bool ShipWaves::Update(const Camera& camera, const Ground& ground, gfx::Texture surface, int side, const float* area) {
  if (Near(camera)) last_ = clock_;
  if (!Live(camera) || !ground.heights || !surface || !Ready(side)) {
    fresh_ = true;
    return false;
  }
  const float before = cell_ > 0 ? cell_ : 0.25f;
  const float cell = camera.distance > 130 ? 0.5f : camera.distance < 100 ? 0.25f : before;  // (128 or 256 units across)
  const int ox = static_cast<int>(std::floor(camera.target.x / cell)) - kCells / 2, oz = static_cast<int>(std::floor(camera.target.z / cell)) - kCells / 2;
  static thread_local Constants k;
  std::memset(&k, 0, sizeof k);
  auto set = [](float (&to)[4], float a, float b, float c, float d) { to[0] = a, to[1] = b, to[2] = c, to[3] = d; };
  const float n = static_cast<float>(kCells), dt = static_cast<float>(kStep);
  const float x0 = static_cast<float>(ox) * cell, z0 = static_cast<float>(oz) * cell;
  k.wave[0] = gravity * dt * dt / cell;
  k.wave[1] = std::exp(-0.925f * dt / halfLife);
  k.wave[2] = std::exp(-0.4625f * dt / halfLife);
  k.wave[3] = std::exp(-dt / 3.2f);
  set(k.mapInfo, ground.wide, ground.tall, ground.unit, ground.level);
  // the hulls, those listed no more among them while their weight leaves the water
  if (hullsAt_ >= 0 && clock_ - hullsAt_ > 2) fresh_ = true;  // (not asked for a while: what it held is of then)
  const float gone = hullsAt_ < 0 || fresh_ ? 0.0f : static_cast<float>(std::clamp(clock_ - hullsAt_, 0.0, 0.5));
  hullsAt_ = clock_;
  for (const Hull& h : hulls_) {
    auto [it, made] = seen_.try_emplace(h.id);
    Seen& s = it->second;
    const double since = clock_ - s.clock;
    if (made || since > 1 || since < -0.5) {
      s = Seen{h, h.x, h.z};
    } else if (since > 0) {
      const float speed = std::hypot(h.x - s.hull.x, h.z - s.hull.z) / static_cast<float>(since);
      if (speed > 25) s = Seen{h, h.x, h.z};  // (set there, not sailed)
      else s.speed += (std::min(speed, 20.0f) - s.speed) * std::min(1.0f, static_cast<float>(since) * 5);
      s.hull = h;
    } else if (since < 0) {
      s.hull = h;  // (wound back a little: from here on)
    }
    s.clock = clock_;
  }
  // which of them the water feels: those in the square, the nearest its middle when there are too many; one the field did not
  // reach before (the camera moved there) begins with no weight, so that it does not fall into the water
  auto inside = [](const Hull& h, float x, float z, float wide) { return h.x > x && h.z > z && h.x < x + wide && h.z < z + wide; };
  const float oldX = static_cast<float>(originX_) * cell_, oldZ = static_cast<float>(originZ_) * cell_, wide = n * cell;
  std::vector<std::pair<float, Seen*>> near;
  for (auto& [id, s] : seen_) {
    if (fresh_ || !inside(s.hull, oldX, oldZ, n * cell_) || !inside(s.hull, x0, z0, wide)) s.press = 0, s.stepX = s.hull.x, s.stepZ = s.hull.z;
    s.goal = 0;
    if (s.clock == clock_ && inside(s.hull, x0, z0, wide)) {
      const float dx = s.hull.x - camera.target.x, dz = s.hull.z - camera.target.z;
      near.push_back({dx * dx + dz * dz, &s});
    }
  }
  std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->hull.id < b.second->hull.id; });
  for (size_t i = 0; i < near.size() && i < static_cast<size_t>(kMostHulls - 6); ++i) near[i].second->goal = 1;
  std::vector<Seen*> use;
  for (auto& [id, s] : seen_) {
    s.press += std::clamp(s.goal - s.press, -gone, gone);
    if (s.press > 0) use.push_back(&s);
  }
  std::sort(use.begin(), use.end(), [](const Seen* a, const Seen* b) { return a->goal != b->goal ? a->goal > b->goal : a->press != b->press ? a->press > b->press : a->hull.id < b->hull.id; });
  if (use.size() > static_cast<size_t>(kMostHulls)) use.resize(kMostHulls);
  for (auto it = seen_.begin(); it != seen_.end();) it = clock_ - it->second.clock > 2 && it->second.press <= 0 ? seen_.erase(it) : std::next(it);  // (none of `use`)
  auto size = [&](size_t i, float cells) {  // (how wide, deep and soft a hull presses, as finely as the field's cells take it)
    const Hull& h = use[i]->hull;
    const float press = use[i]->press * use[i]->press * (3 - 2 * use[i]->press), beam = std::max(h.halfBeam + 0.15f, 1.6f * cells);
    set(k.hulls[i * 3 + 1], h.halfLength, beam, std::min(0.11f + draught * 2 * h.halfBeam, 0.6f) * press * (h.halfBeam + 0.15f) / beam, std::max(0.22f * std::sqrt(2 * h.halfLength), 1.8f * cells));
  };
  for (size_t i = 0; i < use.size(); ++i) {
    const Hull& h = use[i]->hull;
    const float press = use[i]->press * use[i]->press * (3 - 2 * use[i]->press);
    set(k.hulls[i * 3], h.x, h.z, h.forwardX, h.forwardZ);
    size(i, cell);
    set(k.hulls[i * 3 + 2], press * std::clamp((use[i]->speed - 0.5f) / 3.5f, 0.0f, 0.85f), 0, 0, 0);
  }
  k.shift[2] = static_cast<int32_t>(use.size());
  auto bind = [&](int texture, gfx::Texture t) { device_->SetTexture(texture, t); };
  device_->SetTexture(3, ground.heights);
  if (due_ > 0 || fresh_) {
    device_->SetPipeline(step_);
    const int steps = std::max(due_, 1);
    for (int s = 0; s < steps; ++s) {
      const bool first = s == 0;
      set(k.cells, n, cell, x0, z0);
      const bool other = first && !fresh_ && cell != cell_;
      set(k.from, other ? cell_ / cell : 1, static_cast<float>(originX_) * cell_, static_cast<float>(originZ_) * cell_, 0);
      k.shift[0] = first && !fresh_ && !other ? ox - originX_ : 0;
      k.shift[1] = first && !fresh_ && !other ? oz - originZ_ : 0;
      k.shift[3] = first && fresh_ ? 1 : 0;
      for (size_t i = 0; i < use.size(); ++i) {  // (each hull on its way since the last step: several steps in a slow frame)
        const float t = static_cast<float>(s + 1) / static_cast<float>(steps);
        k.hulls[i * 3][0] = use[i]->stepX + (use[i]->hull.x - use[i]->stepX) * t;
        k.hulls[i * 3][1] = use[i]->stepZ + (use[i]->hull.z - use[i]->stepZ) * t;
      }
      device_->SetConstants(1, &k, sizeof k);
      bind(0, now_[cur_]), bind(1, before_[cur_]), bind(2, foam_[cur_]);
      device_->SetStorage(0, now_[1 - cur_]);
      device_->SetStorage(1, before_[1 - cur_]);
      device_->SetStorage(2, foam_[1 - cur_]);
      device_->Dispatch(kCells / 16, kCells / 16);
      cur_ = 1 - cur_;
    }
    for (Seen* u : use) u->stepX = u->hull.x, u->stepZ = u->hull.z;
    due_ = 0;
    fresh_ = false;
    originX_ = ox, originZ_ = oz, cell_ = cell;
    for (int slot = 0; slot < 3; ++slot) device_->SetStorage(slot, {});
  }
  set(k.cells, n, cell_, static_cast<float>(originX_) * cell_, static_cast<float>(originZ_) * cell_);
  set(k.from, 1, 0, 0, std::clamp(static_cast<float>((clock_ - stepped_) / kStep), 0.0f, 1.0f));
  set(k.area, area[0], area[1], area[3], static_cast<float>(side));
  for (size_t i = 0; i < use.size(); ++i) {  // (the hulls where they were at the time shown: a step ago)
    const Hull& h = use[i]->hull;
    const float back = use[i]->speed * static_cast<float>(kStep);
    k.hulls[i * 3][0] = h.x - h.forwardX * back, k.hulls[i * 3][1] = h.z - h.forwardZ * back;
    size(i, cell_);  // (the field shown may still be of the other cells)
  }
  device_->SetPipeline(slopes_);
  device_->SetConstants(1, &k, sizeof k);
  bind(0, now_[cur_]), bind(1, before_[cur_]), bind(2, foam_[cur_]);
  device_->SetStorage(3, slope_);
  device_->Dispatch(kCells / 8, kCells / 8);
  device_->SetStorage(3, {});
  device_->SetPipeline(combine_);
  bind(4, slope_), bind(5, surface);
  device_->SetStorage(4, both_);
  device_->Dispatch(side / 8, side / 8);
  device_->SetStorage(4, {});
  for (int slot = 0; slot < 6; ++slot) bind(slot, {});
  return true;
}

}  // namespace render
