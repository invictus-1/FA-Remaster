#include "bounce.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "ray_scene.h"

namespace render {
namespace {

// What the passes share: this frame's turn of the rays' directions, the map's size, the frame's number, how far a ray
// looks, what a probe keeps; which probe a picture's tile holds now, and its number as the grid knows it (to tell a
// probe that has come in from one that was there).
const char kCommon[] = R"hlsl(
cbuffer Bounce : register(b1) {
  float4 turn0, turn1, turn2;  // the rays' turn this frame (rows)
  float4 map;                  // x, y: the map's width and height; z: the frame's number; w: how far a ray looks
  float4 blend;                // x: what a probe keeps of what it held; y: the spacing's step (in a probe's number)
};
float3 RayDirection(uint i) {  // ray i of 64: evenly over the sphere (spherical Fibonacci), turned
  float y = 1 - (2 * i + 1) / 64.0, r = sqrt(saturate(1 - y * y)), phi = i * 2.39996323;
  float3 d = float3(cos(phi) * r, y, sin(phi) * r);
  return normalize(float3(dot(turn0.xyz, d), dot(turn1.xyz, d), dot(turn2.xyz, d)));
}
int2 ColumnOfTile(int2 tile) {  // the grid's column a tile holds now
  int2 first = int2(bounce.zw);
  return first + (((tile - first) % 32) + 32) % 32;
}
uint Identity(int2 column) {  // (its column and the spacing's step: a probe of another is not the same probe)
  return (uint(column.x) & 0x3fff) | ((uint(column.y) & 0x3fff) << 14) | ((uint(blend.y) & 3) << 28) | 0x80000000u;
}
)hlsl";

// Each probe's rays (a thread each: x the ray, y the probe): what they meet lit by the sun and by the probes' light of
// the frame before, the sky where they meet nothing; with how far they went.
const char kTrace[] = R"hlsl(
TextureCube mapSkyCube : register(t29);  // (the map's own sky, where there is no computed one)
RWTexture2D<float4> rayResults : register(u0);
[numthreads(64, 1, 1)] void Trace(uint3 id : SV_DispatchThreadID) {
  uint ray = id.x, probe = id.y;
  int2 tile = int2(probe % 32, (probe / 32) % 32);
  int layer = probe / 1024;
  float3 from = BounceProbe(ColumnOfTile(tile), layer), d = RayDirection(ray);
  uint seed = RayHash(probe * 64 + ray + uint(map.z) * 7919);
  RayHit met;
  float t;
  float3 radiance;
  bool hit = RayTrace(from, d, 0.05, map.w, 0xff, seed, met);
  t = met.t;
  if (hit && !met.front && RayInstance(met.instance).a > 1.5) {
    radiance = 0;  // (the back of something, not a leaf: the probe may be inside it; its distance told as negative)
    t = -t;
  } else if (hit) {
    float3 p = from + d * t, albedo, n;
    RaySurfaceAt(met, p, d, map.xy, albedo, n);
    radiance = RayLitAt(p, n, albedo, seed, 48);  // (round about by the probes of the frame before: light bounces again)
  } else {
    t = map.w;
    radiance = (skyZenith.w > 0.5 ? ComputedSky(d) : RayLinear(mapSkyCube.SampleLevel(samplerLinear, d, 3).rgb)) * modern.y;
  }
  rayResults[uint2(ray, probe)] = float4(radiance, t);
}
)hlsl";

// [softbounce] The probes' rays without ray tracing, for every card (Chris, 2026-12-21: "lumen like lighting"): they walk over
// the ground's heights (the terrain's own picture of them) and through what stands on it as seen from above (above_map.h).
// What stands there takes light on the way as leaves do, the more the longer the way through it, so a wood shades softly
// and a building nearly wholly; a ray stops in it by chance, by how much it took. What is met is lit as the traced rays
// light it: by the sun (a short walk toward it), the small lights and the probes' own light of the frame before. The world a
// ray sees so has no undersides and no gaps under a crown: the probes ask for no more. A quarter of the probes a frame.
const char kSoftBlock[] = R"hlsl(
#define TURNS 1
StructuredBuffer<float4> lightData : register(t1, space1);  // the small lights and their grid (lights.h)
)hlsl" RENDER_LIGHT_SHADE_BLOCK R"hlsl(
float3 RayLinear(float3 c) { return pow(max(c, 0), 2.2); }  // (lighting.h's ToLinear)
float3 RaySunLight() { return RayLinear(sunColor) * (lightMultiplier * modern.x); }
uint RayHash(uint x) {
  x ^= x >> 16;
  x *= 0x7feb352d;
  x ^= x >> 15;
  x *= 0x846ca68b;
  x ^= x >> 16;
  return x;
}
)hlsl" RENDER_RAY_SMALL_LIGHTS;

const char kSoftTrace[] = R"hlsl(
cbuffer SoftScene : register(b2) {
  float4 above;      // xy the picture from above: its corner (least x, z); z 1 / its side; w the height it looks from
  float4 aboveMore;  // x how deep it looks; y nothing stands higher than this; z a height as stored to world units; w the water's level
};
TextureCube mapSkyCube : register(t29);  // (the map's own sky, where there is no computed one)
Texture2D<uint> identitiesNow : register(t4);
Texture2D<float> aboveDepth : register(t5);
Texture2D<float> groundHeights : register(t6);
Texture2D rayGroundNormals : register(t38);
Texture2D rayGroundColours : register(t39);
RWTexture2D<float4> rayResults : register(u0);
static const float kTakes = 0.4;  // (how much light a unit of way through what stands there takes)
float GroundAt(float2 xz) { return groundHeights.SampleLevel(samplerLinearClamp, (xz + 0.5) / (map.xy + 1), 0) * aboveMore.z; }
float TopAt(float2 xz) {  // how high what stands there reaches (nothing: far down)
  float2 at = (xz - above.xy) * above.z;
  if (any(at < 0) || any(at > 1)) return -1e4;
  float z = aboveDepth.SampleLevel(samplerLinearClamp, at, 0);
  return z > 0 ? above.w - (1 - z) * aboveMore.x : -1e4;
}
float SunReaches(float3 p) {
  if (sunDirection.y <= 0.01) return 0;
  float through = 1, t = 0;
  for (int i = 0; i < 7; ++i) {
    float span = 0.7 * exp2(i * 0.95), at = t + span * 0.5;
    float3 q = p + sunDirection * at;
    if (q.y > aboveMore.y) break;
    float g = GroundAt(q.xz);
    if (q.y < g - 0.15) return 0;
    if (q.y < TopAt(q.xz) - 0.3) through *= exp(-span * kTakes);
    t += span;
  }
  return through;
}
float3 SoftLitAt(float3 p, float3 n, float3 albedo) {
  float inside;
  float3 around = SkyAmbient(n), gathered = BounceAt(p, n, inside);
  around = lerp(around, gathered / max(modern.y, 1e-4), inside);
  float3 fill = RayLinear(shadowFill) * 0.5;
  return albedo * (RaySunLight() * (saturate(dot(n, sunDirection)) * SunReaches(p + n * 0.1)) + (around + fill) * modern.y + RaySmallLights(p, n, 24));
}
[numthreads(64, 1, 1)] void Trace(uint3 id : SV_DispatchThreadID) {
  uint ray = id.x, probe = id.y;
  int2 tile = int2(probe % 32, (probe / 32) % 32);
  int layer = probe / 1024;
  if (!ProbeTurn(tile, layer, identitiesNow.Load(int3(tile.x, tile.y + layer * 32, 0)))) return;
  float3 from = BounceProbe(ColumnOfTile(tile), layer), d = RayDirection(ray);
  uint seed = RayHash(probe * 64 + ray + uint(map.z) * 7919);
  float chance = (seed & 0xffff) / 65536.0, start = ((seed >> 16) & 0xffff) / 65536.0;
  float t = 0, span = 0.5 + 0.5 * start, through = 1;
  // (a probe inside what stands there tells it by its distances, as the traced ones do: all but passed over, Blend)
  const float side = TopAt(from.xz) > from.y + 0.5 ? -1 : 1;
  float over = max(from.y - GroundAt(from.xz), 0);
  int met = 0;  // 1 the ground, 2 something on it, 3 the water
  float3 p = from;
  for (int i = 0; i < 24 && t < map.w; ++i) {
    float to = t + span;
    p = from + d * to;
    if (p.y > aboveMore.y && d.y >= 0) break;
    float g = GroundAt(p.xz), floorHere = max(g, aboveMore.w);
    if (p.y < floorHere) {  // (gone in somewhere on this step: by the heights over it at both ends)
      t = lerp(t, to, saturate(over / max(over + floorHere - p.y, 1e-3)));
      p = from + d * t;
      met = aboveMore.w > g ? 3 : 1;
      break;
    }
    if (p.y < TopAt(p.xz) && TopAt(p.xz) > g + 0.4) {
      through *= exp(-span * kTakes);
      if (through < chance) {
        t = to;
        met = 2;
        break;
      }
    }
    over = p.y - floorHere;
    t = to;
    span = max(0.7, t * 0.24);
  }
  if (met == 0 && d.y < -0.05) met = 1;  // (looking down past where it walks: the land out there)
  float3 radiance;
  if (met == 0) {
    t = map.w;
    radiance = (skyZenith.w > 0.5 ? ComputedSky(d) : RayLinear(mapSkyCube.SampleLevel(samplerLinear, d, 3).rgb)) * modern.y;
  } else {
    float3 n = float3(0, 1, 0), albedo = float3(0.02, 0.05, 0.08);
    if (met == 1) {
      float2 at = p.xz / map.xy;
      float4 stored = rayGroundNormals.SampleLevel(samplerLinearClamp, at, 0);
      n.xz = stored.ag * 2 - 1;
      n.y = sqrt(saturate(1 - dot(n.xz, n.xz)));
      albedo = RayLinear(rayGroundColours.SampleLevel(samplerLinearClamp, at, 0).rgb);
    } else if (met == 2) {  // (what stands there has no colour in the picture from above: a wood's dark green, all but grey)
      n = normalize(float3(0, 0.6, 0) - d);
      albedo = float3(0.075, 0.085, 0.055);
    }
    radiance = SoftLitAt(p, n, albedo);
  }
  rayResults[uint2(ray, probe)] = float4(radiance, max(t, 0.01) * side);
}
)hlsl";
// (put after kCommon: whether a probe is worked out this frame: its turn, or it has just come in)
const char kSoftTurns[] = R"hlsl(
bool ProbeTurn(int2 tile, int layer, uint identity) {
  return identity != Identity(ColumnOfTile(tile)) || (uint(tile.x + tile.y * 2 + layer * 3) & 3) == uint(blend.w);
}
)hlsl";

// A probe's light (a thread for each texel inside its 6 x 6) or sight (14 x 14): its rays toward that side, each by
// how much it faces it (the light) or sharply (the sight: its distance and its square), blended with what it held -
// nothing of that where the probe has just come into the grid.
const char kBlend[] = R"hlsl(
Texture2D rayResults : register(t3);
Texture2D<uint> identities : register(t4);
#ifdef SIGHT
RWTexture2D<float2> atlas : register(u0);
static const uint kInside = 14, kTile = 16;
#else
RWTexture2D<float4> atlas : register(u0);
static const uint kInside = 6, kTile = 8;
#endif
[numthreads(8, 8, 1)] void Blend(uint3 id : SV_DispatchThreadID) {
  uint2 tile = id.xy / kInside, local = id.xy % kInside;
  if (tile.x >= 32 || tile.y >= 128) return;
#ifdef TURNS
  if (!ProbeTurn(int2(tile.x, tile.y % 32), int(tile.y / 32), identities.Load(int3(tile, 0)))) return;  // [softbounce]
#endif
  uint probe = tile.x + tile.y * 32;
  float3 dir = BounceDir((local + 0.5) / kInside * 2 - 1);
  float3 sum = 0;
  float weight = 0, backs = 0;
  for (uint r = 0; r < 64; ++r) {
    float4 got = rayResults.Load(int3(r, probe, 0));
    float facing = max(dot(dir, RayDirection(r)), 0);
    backs += got.a < 0 ? 1 : 0;
#ifdef SIGHT
    float w = pow(facing, 50);
    float d = min(got.a < 0 ? -got.a * 0.2 : got.a, map.w);  // (a back seen: a wall close by)
    sum += float3(d, d * d, 0) * w;
#else
    float w = facing;
    sum += got.rgb * w;
#endif
    weight += w;
  }
  float outside = backs > 16 ? 0 : 1;  // (more than a quarter of its rays met backs: the probe is inside something)
  bool fresh = identities.Load(int3(tile, 0)) != Identity(ColumnOfTile(int2(tile.x, tile.y % 32)));
  uint2 at = tile * kTile + 1 + local;
  // (what it held, when not a number, is not kept: else it would be kept for good)
  fresh = fresh || !all(isfinite(atlas[at]));
  float keep = fresh ? 0 : blend.x;
#ifdef SIGHT
  float2 now = weight > 0 ? sum.xy / weight : float2(map.w, map.w * map.w);
  if (!all(isfinite(now))) now = float2(map.w, map.w * map.w);
  atlas[at] = fresh ? now : lerp(now, atlas[at], keep);  // [views] (fresh: what the atlas held not read at all - a new
  // atlas holds whatever the card's memory held, on Vulkan, and lerp's 0 times a NaN is a NaN)
#else
  float3 now = weight > 0 ? sum / weight : 0;
  if (!all(isfinite(now))) now = 0;
  atlas[at] = float4(fresh ? now : lerp(now, atlas[at].rgb, keep), outside);  // [views] (as above)
#endif
}
)hlsl";

// The border round each probe's tile (for reading it smoothly): each border texel the inside texel that lies next to
// it across the octahedral square's edge.
const char kBorder[] = R"hlsl(
#ifdef SIGHT
RWTexture2D<float2> atlas : register(u0);
static const int kInside = 14, kTile = 16;
#else
RWTexture2D<float4> atlas : register(u0);
static const int kInside = 6, kTile = 8;
#endif
[numthreads(8, 8, 1)] void Border(uint3 id : SV_DispatchThreadID) {
  int2 tile = id.xy / kTile, p = id.xy % kTile;
  if (tile.x >= 32 || tile.y >= 128) return;
  const int n = kInside, last = kInside + 1;
  bool edgeX = p.x == 0 || p.x == last, edgeY = p.y == 0 || p.y == last;
  if (!edgeX && !edgeY) return;
  int2 from;
  if (edgeX && edgeY) from = int2(p.x == 0 ? n : 1, p.y == 0 ? n : 1);
  else if (edgeY) from = int2(last - p.x, p.y == 0 ? 1 : n);
  else from = int2(p.x == 0 ? 1 : n, last - p.y);
  atlas[tile * kTile + p] = atlas[tile * kTile + from];
}
)hlsl";

// Each probe's number, kept for the next frame (a thread each).
const char kKeep[] = R"hlsl(
RWTexture2D<uint> identities : register(u0);
[numthreads(8, 8, 1)] void Keep(uint3 id : SV_DispatchThreadID) {
  if (id.x >= 32 || id.y >= 128) return;
  identities[id.xy] = Identity(ColumnOfTile(int2(id.x, id.y % 32)));
}
)hlsl";

// A turn of directions, different every frame (from its number): rows of a rotation about an axis.
void Turn(uint32_t frame, float rows[3][4]) {
  auto hash = [](uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0xffffff) / 16777216.0f;
  };
  const float u = hash(frame * 3 + 1), v = hash(frame * 3 + 2), w = hash(frame * 3 + 3);
  const float z = 2 * u - 1, r = std::sqrt(std::max(1 - z * z, 0.0f)), phi = 6.2831853f * v;
  const Vec3 axis{r * std::cos(phi), r * std::sin(phi), z};
  const float angle = 6.2831853f * w, c = std::cos(angle), s = std::sin(angle), t = 1 - c;
  const float m[3][3] = {{t * axis.x * axis.x + c, t * axis.x * axis.y - s * axis.z, t * axis.x * axis.z + s * axis.y},
                         {t * axis.x * axis.y + s * axis.z, t * axis.y * axis.y + c, t * axis.y * axis.z - s * axis.x},
                         {t * axis.x * axis.z - s * axis.y, t * axis.y * axis.z + s * axis.x, t * axis.z * axis.z + c}};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) rows[i][j] = m[i][j];
    rows[i][3] = 0;
  }
}

}  // namespace

BounceLight::~BounceLight() {
  for (gfx::Pipeline p : {trace_, light_, sight_, lightBorder_, sightBorder_, keep_}) device_->Destroy(p);
  for (gfx::Texture t : {rays_, lightAtlas_, sightAtlas_, columns_, identities_}) device_->Destroy(t);
}

bool BounceLight::Init(std::string* error, bool soft) {
  for (gfx::Pipeline* p : {&trace_, &light_, &sight_, &lightBorder_, &sightBorder_, &keep_}) {  // ([softbounce] the other way of tracing taken)
    if (*p) device_->Destroy(*p);
    *p = {};
  }
  for (gfx::Texture* t : {&rays_, &lightAtlas_, &sightAtlas_, &columns_, &identities_}) {
    if (*t) device_->Destroy(*t);
    *t = {};
  }
  soft_ = soft;
  if (!soft && !device_->RayTracing()) {
    if (error) *error = "no ray tracing on this device or backend";
    return false;
  }
  const std::string common = std::string(kViewShaderBlock) + (soft ? std::string(kSoftBlock) + kCommon + kSoftTurns : std::string(kRayShaderBlock) + kCommon);
  const std::string trace = common + (soft ? kSoftTrace : kTrace), light = common + kBlend, sight = common + "#define SIGHT 1\n" + kBlend,
                    lightBorder = common + kBorder, sightBorder = common + "#define SIGHT 1\n" + kBorder, keep = common + kKeep;
  auto make = [&](const char* name, const std::string& source, const char* entry) {
    gfx::ComputeDesc cd;
    cd.name = name;
    cd.source = source;
    cd.entry = entry;
    return device_->CreateCompute(cd, error);
  };
  trace_ = make("bounce light: the probes' rays", trace, "Trace");
  light_ = trace_ ? make("bounce light: the probes' light", light, "Blend") : gfx::Pipeline{};
  sight_ = light_ ? make("bounce light: the probes' sight", sight, "Blend") : gfx::Pipeline{};
  lightBorder_ = sight_ ? make("bounce light: the light's borders", lightBorder, "Border") : gfx::Pipeline{};
  sightBorder_ = lightBorder_ ? make("bounce light: the sight's borders", sightBorder, "Border") : gfx::Pipeline{};
  keep_ = sightBorder_ ? make("bounce light: the probes' numbers", keep, "Keep") : gfx::Pipeline{};
  if (!keep_) return false;
  gfx::TargetDesc td;
  td.storage = true;
  td.width = kRays;
  td.height = kColumns * kColumns * kLayers;
  td.format = gfx::Format::RGBA16F;
  rays_ = device_->CreateTarget(td);
  td.width = kColumns * 8;
  td.height = kColumns * kLayers * 8;
  lightAtlas_ = device_->CreateTarget(td);
  td.width = kColumns * 16;
  td.height = kColumns * kLayers * 16;
  td.format = gfx::Format::RG16F;
  sightAtlas_ = device_->CreateTarget(td);
  td.width = kColumns;
  td.height = kColumns * kLayers;
  td.format = gfx::Format::R32UI;
  identities_ = device_->CreateTarget(td);
  gfx::TextureDesc cd;
  cd.width = cd.height = kColumns;
  cd.format = gfx::Format::R32F;
  cd.data = heights_;
  cd.dataSize = sizeof heights_;
  columns_ = device_->CreateTexture(cd);
  return rays_ && lightAtlas_ && sightAtlas_ && identities_ && columns_;
}

void BounceLight::Place(Vec3 target, float distance, const std::function<float(float, float)>& groundHeight, ViewConstants* c) {
  if (followZoom) {  // (a step taken a fifth past its line, either way)
    const float lines[3] = {30, 60, 120};
    while (level_ < 3 && distance > lines[level_] * 1.2f) ++level_;
    while (level_ > 0 && distance < lines[level_ - 1] / 1.2f) --level_;
    spacing = 4.0f * static_cast<float>(1 << level_);
  }
  firstX_ = static_cast<int>(std::floor(target.x / spacing)) - kColumns / 2 + 1;
  firstZ_ = static_cast<int>(std::floor(target.z / spacing)) - kColumns / 2 + 1;
  for (int j = 0; j < kColumns; ++j)
    for (int i = 0; i < kColumns; ++i) {
      const int cx = firstX_ + i, cz = firstZ_ + j;
      const int tx = ((cx % kColumns) + kColumns) % kColumns, tz = ((cz % kColumns) + kColumns) % kColumns;
      heights_[tz * kColumns + tx] = groundHeight(static_cast<float>(cx) * spacing, static_cast<float>(cz) * spacing);
    }
  c->bounce[0] = 1;
  c->bounce[1] = spacing;
  c->bounce[2] = static_cast<float>(firstX_);
  c->bounce[3] = static_cast<float>(firstZ_);
  std::copy(layers, layers + kLayers, c->bounceLayers);
  placed_ = true;
}

void BounceLight::Update(const View& view, RayScene& rays, gfx::Texture groundNormals, gfx::Texture groundColours, gfx::Texture mapSky, const SoftScene* soft) {
  if (!placed_ || !keep_ || (soft_ ? !soft : !rays.Scene())) return;
  placed_ = false;
  device_->UpdateTexture(columns_, 0, 0, kColumns, kColumns, heights_, kColumns * sizeof(float));
  struct {
    float turn[3][4];
    float map[4], blend[4];
  } k = {};
  Turn(frame_++, k.turn);
  k.map[0] = soft_ ? soft->width : rays.MapWidth();
  k.map[1] = soft_ ? soft->height : rays.MapHeight();
  k.map[2] = static_cast<float>(frame_ & 0xffffff);
  k.map[3] = reach;
  k.blend[0] = std::pow(std::clamp(keep, 0.0f, 1.0f), frameShare);  // [cloudkeep]
  k.blend[1] = static_cast<float>(level_);
  if (soft_) {  // [softbounce] (a quarter of the probes a frame: each keeps as little as four frames would)
    k.blend[0] = std::pow(k.blend[0], 4.0f);
    k.blend[3] = static_cast<float>(frame_ & 3);
    k.map[3] = std::min(reach, 160.0f);
  }
  if (cut_ > 0) k.blend[0] = 0, --cut_;
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &k, sizeof k);
  // the rays, reading the probes as they were
  device_->SetPipeline(trace_);
  if (soft_) {
    device_->SetConstants(2, soft->numbers, sizeof soft->numbers);
    device_->SetTexture(4, identities_);
    device_->SetTexture(5, soft->above);
    device_->SetTexture(6, soft->heights);
    device_->SetTexture(kRayGroundSlot, groundNormals);
    device_->SetTexture(kRayGroundSlot + 1, groundColours);
  } else {
    rays.Bind(groundNormals, groundColours);
  }
  device_->SetTexture(kEnvironmentSlot, mapSky);
  Bind();
  device_->SetStorage(0, rays_);
  device_->Dispatch(1, kColumns * kColumns * kLayers, 1);
  device_->SetStorage(0, {});
  if (soft_) {
    for (int slot : {4, 5, 6, kRayGroundSlot, kRayGroundSlot + 1}) device_->SetTexture(slot, {});
  } else {
    rays.Unbind();
  }
  for (int slot : {kBounceLightSlot, kBounceSightSlot}) device_->SetTexture(slot, {});
  // their light and sight blended into the probes', then the tiles' borders, then the probes' numbers kept
  device_->SetTexture(3, rays_);
  device_->SetTexture(4, identities_);
  device_->SetPipeline(light_);
  device_->SetStorage(0, lightAtlas_);
  device_->Dispatch((kColumns * 6 + 7) / 8, (kColumns * kLayers * 6 + 7) / 8, 1);
  device_->SetPipeline(sight_);
  device_->SetStorage(0, sightAtlas_);
  device_->Dispatch((kColumns * 14 + 7) / 8, (kColumns * kLayers * 14 + 7) / 8, 1);
  device_->SetTexture(3, {});
  device_->SetTexture(4, {});
  device_->SetPipeline(lightBorder_);
  device_->SetStorage(0, lightAtlas_);
  device_->Dispatch(kColumns * 8 / 8, kColumns * kLayers * 8 / 8, 1);
  device_->SetPipeline(sightBorder_);
  device_->SetStorage(0, sightAtlas_);
  device_->Dispatch(kColumns * 16 / 8, kColumns * kLayers * 16 / 8, 1);
  device_->SetPipeline(keep_);
  device_->SetStorage(0, identities_);
  device_->Dispatch(kColumns / 8, kColumns * kLayers / 8, 1);
  device_->SetStorage(0, {});
}

void BounceLight::Bind() {
  device_->SetTexture(kBounceLightSlot, lightAtlas_);
  device_->SetTexture(kBounceSightSlot, sightAtlas_);
  device_->SetTexture(kBounceColumnsSlot, columns_);
}

}  // namespace render
