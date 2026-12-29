#include "stream_water.h"
#include "clear_stream.h"  // [clearstream]
#include "stream_ice.h"    // [streamice]

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#include "lighting.h"
#include "ray_scene.h"
#include "setons_astra_look.h"    // [setonsv123]
#include "setons_astra_stream.h"  // [setonsastra]
#include "water_glint.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// The streams' shaders (stream_water.h says what they draw). Both read the scene's depth themselves and say per sample
// of the pixel whether the stream lies over it there, as the sea's do (water.cpp): the water writes its finished colour,
// the white water is laid over it, premultiplied.
const char kShader[] = R"hlsl(
cbuffer StreamConstants : register(b1) {
  float4 row0, row1, row2;  // the prop's place: its world matrix's top three rows
  float4 cameraRight;       // w: tan(half the field of view)
  float4 cameraUp;          // w: aspect
  float4 cameraBack;        // w: near distance
  float4 mapInfo;           // x, y the map's width and height; z its height unit; w 1 for a white water ribbon
  float4 streamLook;        // x the deepest water, as a share of the half width; y how murky; z its speed, times; w a view for checking
  float4 seaInfo;           // [stream mouth] x the sea's level (below -1e8: no sea); [streamice] y 1: ice on them while snow lies
  // [streamjoin] the ribbons this one runs into or that run into it (two at most), where they lie near it
  float4 joinOwn;           // x how soon its own downstream end closes in, times (1: over the last unit and a half)
  float4 joinInfo[2];       // x how many of the other's cross-sections follow (0: none), y 1 where this ribbon is laid over the
                            // other; z as joinOwn.x, the other's
  float4 joinBox[2];        // the place they lie in: its least x, z and most x, z
  float4 joinAt[64];        // a cross-section (32 for each): x, z its middle; z its half width; w how far downstream
  float4 joinMore[64];      // x, y from its run's start and to its run's end; z, w toward its bank at u = 1
  float4 joinBed[64];       // x the bed's depth share ([streamuv1]); y its height
};
Texture2D behind : register(t0);  // (kStreamBehindSlot)
#if SAMPLES > 1
Texture2DMS<float> sceneDepth : register(t1);  // (kStreamDepthSlot)
#define SCENE_DEPTH(at, s) sceneDepth.Load(at, s)
#else
Texture2D<float> sceneDepth : register(t1);
#define SCENE_DEPTH(at, s) sceneDepth.Load(int3(at, 0))
#endif
Texture2D<float> heightMap : register(t2);  // (kStreamHeightsSlot)
Texture2D ripplesMap : register(t3);        // (kStreamRipplesSlot)
Texture2D foamMap : register(t4);           // (kStreamFoamSlot)

static const float kWetBank = 0.2;  // how far past the water's edge the bank is wet (world units)
static const float kPeriod = 1.7;   // seconds a layer of the flow is carried before it starts again

struct VIn {
  float3 position : POSITION;
  float3 across : TEXCOORD0;  // toward the bank at u = 1
  float3 along : TEXCOORD1;   // downstream
  float4 shape : TEXCOORD2;   // u; how far downstream; the half width; the drop per unit downstream
  float4 more : TEXCOORD3;    // [stream mouth] from its run's start, to its run's end; how far run on toward the sea (0..1); how steep its
                              // stretch is (the drop per unit over three units either side), -1 on a plume
  float4 lip : TEXCOORD4;     // [shore] x how near a mouth's lip (1 at the water's end and past it, 0 from kLipReach upstream)
                              // [streamuv1] y the bed's depth share here (1), z white water added here (0): the ribbon's uv1
};
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float3 across : TEXCOORD1;
  float3 along : TEXCOORD2;
  float4 shape : TEXCOORD3;  // x across from the middle (world units, toward u = 1); y how far downstream; z the half width; w the drop per unit
  float4 more : TEXCOORD4;   // [stream mouth] (as VIn's, the distances in world units)
  float4 lip : TEXCOORD5;    // [shore] (as VIn's)
};

float3 Turned(float3 d) { return float3(dot(row0.xyz, d), dot(row1.xyz, d), dot(row2.xyz, d)); }

VOut VS(VIn v) {
  VOut o;
  [branch] if (v.more.w < -1.5) {  // [stream] (an outlet's box, StreamWater::Outlet: placed in the world as it is, its numbers kept)
    o.world = v.position;
    o.position = mul(viewProj, float4(v.position, 1));
    o.across = v.across;
    o.along = v.along;
    o.shape = v.shape;
    o.more = v.more;
    o.lip = v.lip;
    return o;
  }
  float3 across = Turned(v.across), along = Turned(v.along);
  float scale = max(length(across), 1e-6);  // (the prop's own scale: the direction was of unit length)
  across /= scale;
  along = normalize(along);
  float side = v.shape.x * 2 - 1;  // -1 the bank at u = 0, +1 the other
  float halfW = v.shape.z * scale;
  // the water's ribbon reaches a little past its banks, and a little up (banks rise), for the wet ground there
  float reach = mapInfo.w > 0.5 ? 0 : kWetBank;
  float3 world = float3(dot(row0.xyz, v.position) + row0.w, dot(row1.xyz, v.position) + row1.w, dot(row2.xyz, v.position) + row2.w);
  world += across * (side * reach) + float3(0, abs(side) * reach * 0.5, 0);
  o.world = world;
  o.position = mul(viewProj, float4(world, 1));
  o.across = across;
  o.along = along;
  o.shape = float4(side * (halfW + reach), v.shape.y * scale, halfW, v.shape.w);
  o.more = float4(v.more.xy * scale, v.more.zw);
  o.lip = v.lip;
  return o;
}

// Where a pixel's depth lies in the world (as the sea's, water.cpp).
float3 WorldAt(float2 pixel, float depth) {
  float away = cameraBack.w / max(depth, 1e-6);
  float2 ndc = float2(pixel.x * viewport.z * 2 - 1, 1 - pixel.y * viewport.w * 2);
  return cameraPosition + (cameraRight.xyz * (ndc.x * cameraRight.w * cameraUp.w) + cameraUp.xyz * (ndc.y * cameraRight.w) - cameraBack.xyz) * away;
}

// The map's ground's height (its heights between their points, as the ground cover reads them).
float GroundAt(float2 xz) {
  float2 p = clamp(xz, 0, mapInfo.xy);
  float2 f = floor(p);
  float2 t = p - f;
  int2 c = int2(f);
  int2 most = int2(mapInfo.xy);
  float a = heightMap.Load(int3(min(c, most), 0)), b = heightMap.Load(int3(min(c + int2(1, 0), most), 0));
  float d = heightMap.Load(int3(min(c + int2(0, 1), most), 0)), e = heightMap.Load(int3(min(c + int2(1, 1), most), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y) * mapInfo.z;
}

// Which of the pixel's samples the stream lies over: those where what the scene has is behind its surface, or is the
// ground a hair over it (between the ribbon's points the ground can bulge through it: the water covers that too). And
// the depth of the farthest of them.
uint Covered(float4 position, float3 world, float distance, out float depthBehind) {
  int2 pixel = int2(position.xy);
  uint coverage = 0;
  depthBehind = 1;
  [unroll] for (int s = 0; s < SAMPLES; ++s) {
    float d = SCENE_DEPTH(pixel, s);
    bool under = d <= position.z;  // (a nearer thing has the larger depth)
    if (!under) {
      float3 p = WorldAt(position.xy, d);
      under = p.y < world.y + 0.03 && distance - length(p - cameraPosition) < 0.2;
    }
    if (under) {
      coverage |= 1u << s;
      depthBehind = min(depthBehind, d);
    }
  }
  return coverage;
}

// The flow's two layers: each carried downstream at `speed` for a period, then starting again from where it began, the
// second half a period behind; `offsets` how far each is carried now (world units), `weight` the first's share (the
// second's the rest): each is gone at the moment it starts again.
void FlowLayers(float speed, out float2 offsets, out float weight) {
  float2 phase = frac(time / kPeriod + float2(0, 0.5));
  offsets = (phase - 0.5) * (kPeriod * speed);
  weight = 1 - abs(phase.x * 2 - 1);
}

// Foam's lace on running water: noise of two sizes, drawn out along the flow, the finer turned against the first;
// 0..1, mostly about a half. q: across, downstream (world units). A size finer than two pixels is left at its mean.
float StreamLace(float2 q, float grain) {
  float t = time * 0.35;
  float2 shown = saturate(1.5 - grain * float2(3.4, 8.5) * 2);
  float n = 0.5, m = 0.5;
  if (shown.x > 0) n = CloudNoise(float3(q * float2(3.4, 1.4), t));
  if (shown.y > 0) m = CloudNoise(float3(float2(q.x * 0.8 - q.y * 0.6, q.x * 0.6 + q.y * 0.8) * float2(8.5, 3.6) + 17.0, t * 1.6));
  return lerp(0.5, n, shown.x) * 0.62 + lerp(0.5, m, shown.y) * 0.38;
}

// [shore] Froth where a stream pours over the lip of the beach into the sea (its mouth): clumps of foam of three sizes,
// each turned against the last, laid in the world's own frame. (Laid by the ribbon's across and downstream, as the lace
// and the white water's streaks are, they bend at every cross-section where a mouth fans out: kinked parallel bands; and
// the lace drawn out across and cut sharp lay as dotted rows along the lip.) 0..1, about a half. p: world x, z; a size finer
// than about two pixels is left at its mean.
float FrothAt(float2 p, float grain, float t) {
  float3 shown = saturate(1.5 - grain * float3(3.0, 7.0, 16.0) * 2);
  float a = 0.5, b = 0.5, c = 0.5;
  if (shown.x > 0) a = CloudNoise(float3(p * 3.0, t));
  // (the finer two swirled a little by the coarse, the middle one folded into a net of ridges: lace, not round blots)
  float2 r = p + (a - 0.5) * 0.25;
  // (CloudNoise's |2n - 1| has a mean of 0.30: the ridges' mean a half again)
  if (shown.y > 0) b = 0.894 - 1.3 * abs(CloudNoise(float3(float2(r.x * 0.8 - r.y * 0.6, r.x * 0.6 + r.y * 0.8) * 7.0 + 13.0, t * 1.5)) * 2 - 1);
  if (shown.z > 0) c = CloudNoise(float3(float2(r.x * 0.28 + r.y * 0.96, -r.x * 0.96 + r.y * 0.28) * 16.0 + 29.0, t * 2.2));
  return lerp(0.5, a, shown.x) * 0.45 + lerp(0.5, b, shown.y) * 0.33 + lerp(0.5, c, shown.z) * 0.22;
}
// The froth carried downstream (`along`) by the flow's two layers (FlowLayers' offsets and the first's share), as even in
// its contrast whichever layer shows most (two layers half and half would be a greyer, softer froth).
float MouthFroth(float3 world, float3 along, float2 offsets, float w, float grain) {
  float2 flow = normalize(along.xz + 1e-6);
  float t = time * 0.35;  // (its clumps change slowly as they go: carried, not boiling)
  float f = FrothAt(world.xz - flow * offsets.x, grain, t) * w + FrothAt(world.xz - flow * offsets.y + float2(5.3, 2.9), grain, t + 3.1) * (1 - w);
  return 0.5 + (f - 0.5) / max(sqrt(w * w + (1 - w) * (1 - w)), 0.5);
}

// The ripples' tilt (across, downstream) from the visuals track's ripple picture: its green the normal's lean down v, its
// alpha one minus its lean across u (stream_build.py); one picture every 2.5 world units, as the mesh lays it.
float2 RippleTilt(float2 q) {
  float4 t = ripplesMap.Sample(samplerAniso, q / 2.5);
  return float2(1 - 2 * t.a, 2 * t.g - 1);
}

// Whether something stands up out of the water at `p` (a place on its surface): what the picture shows there is in front
// of the surface, stands clear of the ground (a rock, a unit; not the bank, which is ground) and goes down into the water
// there. 0..1.
float StandsAt(float3 p) {
  float4 c = mul(viewProj, float4(p, 1));
  if (c.w <= 0) return 0;
  float2 at = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
  if (any(at < 0) || any(at > 1)) return 0;
  float there = SCENE_DEPTH(int2(at * viewport.xy), 0);
  if (there <= c.z / c.w) return 0;
  float3 q = WorldAt(at * viewport.xy, there);
  // (what the eye meets on the way to the place, just short of it: a rock's side going into the water there; not a leaf
  // hanging over it, which the eye meets well before)
  float stands = saturate((q.y - GroundAt(q.xz) - 0.05) * 20) * saturate(1.5 - length(q - p) / 0.12);
  [branch] if (stands > 0) {
    // (and is solid: a rock's face runs on smoothly from pixel to pixel; a tree's needles hanging over the water break
    // up into what lies behind them)
    int2 px = int2(at * viewport.xy);
    float3 right = WorldAt(float2(px + int2(2, 0)), SCENE_DEPTH(min(px + int2(2, 0), int2(viewport.xy) - 1), 0));
    float3 down = WorldAt(float2(px + int2(0, 2)), SCENE_DEPTH(min(px + int2(0, 2), int2(viewport.xy) - 1), 0));
    stands *= saturate(1.5 - max(length(right - q), length(down - q)) / (0.03 + length(q - cameraPosition) * 0.004));
  }
  [branch] if (stands > 0) {
    // (and it goes down into the water: what the picture shows straight under it, at the water's level, is itself; under
    // a branch hanging low over the water it is the water)
    float3 foot = float3(q.x, p.y, q.z);
    float4 f = mul(viewProj, float4(foot, 1));
    float2 under = float2(f.x / f.w * 0.5 + 0.5, 0.5 - f.y / f.w * 0.5);
    float below = SCENE_DEPTH(int2(saturate(under) * (viewport.xy - 1)), 0);
    if (f.w <= 0 || below <= f.z / f.w) return 0;
    stands *= saturate(1.5 - length(WorldAt(saturate(under) * (viewport.xy - 1), below).xz - foot.xz) / 0.25);
  }
  return stands;
}

// The shore's wavering along a bank (`side` -1 or 1), lapping a little.
float ShoreWaver(float downstream, float side, float halfW) {
  return (CloudNoise(float3(downstream * 1.3, side * 5.0, 0.5)) - 0.5) * min(0.16, halfW * 0.3) + sin(time * 1.7 + downstream * 2.3) * 0.006;
}
// The bed's depth across a ribbon: none at the banks, deepest in the middle; pools and shallows along it.
float BedAcross(float across, float downstream, float halfW) {
  float x = saturate(abs(across) / halfW);
  return streamLook.x * halfW * (1 - x * x) * (0.7 + 0.6 * CloudNoise(float3(downstream * 0.11, 3.7, 1.3)));
}

// [streamjoin] Another ribbon's water (the join `j`) at `p`: how far in from its edge (below 0: outside it) and how deep its
// bed is there, worked out as that ribbon's own pixels do. (Where it runs at another height, a fall over its pool, it is
// not there.)
void OtherWater(int j, float3 p, out float inside, out float bed) {
  float best = -1e9, away = 0;
  float4 at = 0, more = 0, rest = 0;
  int count = int(joinInfo[j].x);
  for (int n = 0; n + 1 < count; ++n) {
    int k = j * 32 + n;
    float2 a = joinAt[k].xy, b = joinAt[k + 1].xy;
    float t = saturate(dot(p.xz - a, b - a) / max(dot(b - a, b - a), 1e-6));
    float d = length(p.xz - lerp(a, b, t));
    float4 r = lerp(joinBed[k], joinBed[k + 1], t);
    float in_ = lerp(joinAt[k].z, joinAt[k + 1].z, t) - d - max(abs(p.y - r.y) - 0.25, 0) * 2;
    if (in_ > best) {
      best = in_;
      at = lerp(joinAt[k], joinAt[k + 1], t);
      more = lerp(joinMore[k], joinMore[k + 1], t);
      rest = r;
      away = d;
    }
  }
  float halfW = max(at.z, 0.05);
  float head = saturate(more.x / 2.0);
  float ends = head * saturate(more.y * joinInfo[j].z / 1.5);
  inside = best + ShoreWaver(at.w, dot(p.xz - at.xy, more.zw) >= 0 ? 1 : -1, halfW) - (1 - ends * (2 - ends)) * halfW;
  bed = BedAcross(away, at.w, halfW) * rest.x * (0.3 + 0.7 * head) * saturate(inside / 0.03);
}

float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  float3 toPixel = normalize(i.world - cameraPosition);
  float distance = length(i.world - cameraPosition);
  float depthBehind;
  coverage = Covered(i.position, i.world, distance, depthBehind);
  if (coverage == 0) discard;
  float across = i.shape.x, downstream = i.shape.y, halfW = max(i.shape.z, 0.05), slope = max(i.shape.w, 0);
  float3 acrossDir = normalize(i.across), alongDir = normalize(i.along);
  float grain = max(length(ddx(i.world)), length(ddy(i.world)));  // (the ground one pixel covers)
  float2 uv = i.position.xy * viewport.zw;
  float3 straight = behind.SampleLevel(samplerLinearClamp, uv, 0).rgb;

  // the water's edge, wavering along each bank and lapping a little; `inside`: how far in from it (below 0: the bank)
  float sideOf = across >= 0 ? 1 : -1;
  float waver = ShoreWaver(downstream, sideOf, halfW);
  float inside = halfW - abs(across) + waver;
  // [stream mouth] at both ends of its run it closes in, so no square end shows: at its head it spills out of the stone as
  // a trickle that widens over its first two units (white: StreamWater::Outlet wets the stone round it), at its end over
  // the last unit and a half
  float head = saturate(i.more.x / 2.0);
  float ends = head * saturate(i.more.y * joinOwn.x / 1.5);
  inside -= (1 - ends * (2 - ends)) * halfW;
  // [streamjoin] where another ribbon's water lies, the two are one water: the shore round both (the corner between them
  // rounded a little), the bed theirs together; of the ripples and the foam each has the share that it is the farther in
  // from its own edge, so that neither's edge or bank is drawn across the other
  float ownInside = inside, otherBed = 0, share = 1;
  [unroll] for (int j = 0; j < 2; ++j) {
    [branch] if (joinInfo[j].x > 1.5 && all(i.world.xz > joinBox[j].xy) && all(i.world.xz < joinBox[j].zw)) {
      float there, bed;
      OtherWater(j, i.world, there, bed);
      float corner = saturate(1 - abs(inside - there) / 0.3);
      inside = max(inside, there) + corner * corner * (0.3 / 4);
      otherBed = max(otherBed, bed);
      float mine = max(ownInside, 0);
      if (joinInfo[j].y > 0.5 && there > 0) share *= smoothstep(0, 1, mine / (mine + there));
    }
  }
  if (share < 0.002) {
    coverage = 0;
    discard;
  }
  // the bank it has wetted: darker, a little glossy
  float wet = saturate(1 + inside / kWetBank);
  wet *= wet;
  float outside = OutsideMap(i.world);  // [streamfar] (its wet bank too is gone where the land is lost in the distance)
  if (outside > 0) wet *= 1 - smoothstep(0, 1, saturate(outside * beyond.z));
  float3 up = float3(0, 1, 0);
  float shadow = SunShadow(i.world, up) * CloudShadow(i.world);
  float3 sunLight = SunOnWater();
  float3 skyLight = skyZenith.w > 0.5 ? SkyAmbient(up) : sunLight * 0.3;
  float3 sheenDir = reflect(toPixel, up);
  sheenDir.y = max(sheenDir.y, 0.02);
  float3 sky = skyZenith.w > 0.5 ? ComputedSky(normalize(sheenDir)) : ToLinear(environmentSky.SampleLevel(samplerLinear, sheenDir, 0).rgb) * (lightMultiplier * modern.x * 0.5);
  float3 wetBank = lerp(straight * lerp(1, 0.6, wet), ThroughAirTo(sky, i.world), wet * 0.06);
  if (inside <= 0) {
    // (the bank along its spilling head is the outlet's wet stone, drawn before: left to it)
    if (wet < 0.002 || streamLook.w > 0.5 || i.more.x < 2.2) {
      coverage = 0;
      discard;
    }
    return float4(wetBank, 1);
  }

  // the bed's shape across ([streamuv1] its depth painted)
  float bedDepth = BedAcross(across, downstream, halfW) * saturate(ownInside / 0.03) * i.lip.y;
  bedDepth *= (1 - 0.85 * i.more.z) * (0.3 + 0.7 * head);  // [stream mouth] (run on over the beach toward the sea, or near its spring: thin)
  [branch] if (otherBed > 0) bedDepth = pow(bedDepth * bedDepth * bedDepth + otherBed * otherBed * otherBed, 1.0 / 3);  // [streamjoin]
  // its speed: faster where it drops
  float speed = streamLook.z * min(0.14 + 1.5 * sqrt(slope), 2.4);
  float2 offsets;
  float w;
  FlowLayers(speed, offsets, w);
  float2 q = float2(across, downstream);

  // the surface: as steep as the stream runs; the ripples carried downstream on it, rougher where it runs fast
  float2 tilt = RippleTilt(q - float2(0, offsets.x)) * w + RippleTilt(q - float2(0, offsets.y) + float2(0.93, 1.71)) * (1 - w);
  tilt *= (0.7 + 1.6 * saturate(slope * 3)) / max(sqrt(w * w + (1 - w) * (1 - w)), 0.5);
  // near the eye: a finer chop, drifting
  float fine = saturate(1.5 - grain * 8.0);
  [branch] if (fine > 0) {
    const float e = 0.05;
    float t = time * 0.9;
    float2 p = float2(q.x * 4.5, (q.y - time * 0.3 * streamLook.z) * 2.6);
    float h = CloudNoise(float3(p, t));
    float2 g = float2(CloudNoise(float3(p + float2(e, 0), t)) - h, CloudNoise(float3(p + float2(0, e), t)) - h) / e;
    tilt += g * float2(4.5, 2.6) * (fine * 0.02 * (1 + 2 * saturate(slope * 3)));
  }
  float3 N = up + alongDir * slope + acrossDir * tilt.x + alongDir * tilt.y;
  // rain: rings where the drops fall, and the whole surface roughened
  float rings = 0;
  [branch] if (falling.x > 0 && distance < 160) {
    float2 g = i.world.xz * 3.0;
    float2 cell = floor(g);
    float h = CloudHash(float3(cell, 3.1));
    float age = frac(time * (0.9 + h) + h * 9.0);
    float2 from = g - (cell + 0.2 + 0.6 * float2(CloudHash(float3(cell, 6.7)), CloudHash(float3(cell, 11.3))));
    float away = length(from);
    float ring = saturate(1 - abs(away - age * 0.5) * 7) * (1 - age) * step(h, 0.1 + 0.35 * falling.x) * saturate(1 - distance / 160);
    N += float3(from.x, 0, from.y) * (ring * 0.9 / max(away, 0.05));
    N += float3(CloudNoise(float3(i.world.xz * 12, time * 3)) - 0.5, 0, CloudNoise(float3(i.world.xz * 12 + 5, time * 3)) - 0.5) * (0.3 * falling.x);
    rings = ring;
  }
  N = normalize(N);

  // what stands in it: foam where the water meets it (looks round the place), streaks downstream of it (looks upstream)
  float meet = 0, wake = 0;
  [branch] if (grain < 0.06) {
    float3 sideways = acrossDir * 0.15, ahead = alongDir * 0.15;
    meet = max(max(StandsAt(i.world + sideways), StandsAt(i.world - sideways)), max(StandsAt(i.world + ahead), StandsAt(i.world - ahead)));
    wake = max(max(StandsAt(i.world - alongDir * 0.3) * 0.9, StandsAt(i.world - alongDir * 0.6) * 0.65), StandsAt(i.world - alongDir * 1.0) * 0.4);
    float near = saturate(1.5 - grain / 0.04);  // (gone where the looks would be finer than a pixel or two)
    meet *= near;
    wake *= near;
  }

  // what lies under it, bent a little by the ripples (not where that would bring in something standing in front)
  float2 bent = uv + N.xz * (0.03 * saturate(bedDepth * 6) / (1 + distance * 0.03));
  // ((above water), as the sea's: not off the picture, and not where the picture shows the bank or something standing
  // above the stream's surface)
  bool bends = all(bent >= 0) && all(bent < 1);
  if (bends) {
    float depthBent = SCENE_DEPTH(int2(bent * viewport.xy), 0);
    bends = depthBent <= i.position.z && WorldAt(bent * viewport.xy, depthBent).y <= i.world.y;
  }
  if (!bends) bent = uv;
  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb * 0.7;  // (a wet bed is darker)
  // the bright net of light on a shallow bed in sunlight
  float n1 = CloudNoise(float3(i.world.xz * 2.6 + time * 0.30, time * 0.25));
  float n2 = CloudNoise(float3(i.world.xz * 2.6 - time * 0.25 + 7, time * 0.20 + 3));
  float net = pow(saturate(1 - abs(n1 - n2) * 6), 4);
  under *= 1 + net * 0.8 * saturate(bedDepth * 10) * exp(-bedDepth * 4) * shadow * saturate(sunDirection.y * 3);

  // the light on it
  float3 light = skyLight + sunLight * (saturate(sunDirection.y) * 0.6 * shadow);
#if RAYS
  rayLightsAtMost = 2;  // (two rays for the small lights' shadows on the water, as the sea's)
#endif
  float3 lamps = SmallLights(i.world, N, -toPixel, float3(0.5, 0.5, 0.5), float3(0.04, 0.04, 0.04), 0.0016, 0.1, saturate(dot(N, -toPixel)) + 1e-4);

  // what the water takes from the bed and its own colour in its place (the sea's, water.cpp), by how much of it the eye
  // looks through: down to the bed and back, along a path bent toward the upright
  float sinIn = sqrt(saturate(1 - toPixel.y * toPixel.y));
  float cosOut = sqrt(saturate(1 - sinIn * sinIn / 1.77));
  // (a stream is not the sea: what it carries hides its bed sooner, and its own colour is soon the deep end of the
  // sea's; it takes less of the bed's red than so much sea would, being shallow; the light reaching the bed is dimmed on
  // the way down too. Rain and the wet after it stir it up: murkier, its colour going over to the silt's.)
  float through = bedDepth / max(cosOut, 0.2) * streamLook.y * (1 + 0.8 * weather.x);
  float3 kept = exp(-through * 0.5 * float3(1 / 3.0, 1 / 8.0, 1 / 10.0)) * exp(-bedDepth * streamLook.y * 0.25);
  float hidden = 1 - exp(-through / 4.0);
  float3 own = lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), saturate(1 - exp(-through / 0.8)));
  own *= 1 + planetWater.rgb;
  own = lerp(own, float3(0.045, 0.04, 0.03), weather.x * 0.6);
  float3 color = lerp(under * kept, own * (light + lamps) * 0.6, hidden);
  float3 body = color;

  // foam: a lace carried downstream, white where it drops, where it meets what stands in it and behind that, and specks
  // everywhere
  // (finer where it runs fast or steep, and drawn out along it: streaming froth, not blots)
  float fast = saturate(slope * 3 + saturate((i.more.w - 0.15) * 2.5));
  float2 froth = float2(1 + 1.6 * fast, 1 + 0.2 * fast);
  float lace = StreamLace((q - float2(0, offsets.x)) * froth, grain) * w + StreamLace((q - float2(0, offsets.y)) * froth + float2(3.1, 7.7), grain) * (1 - w);
  // [shore] (over a mouth's last units and its lip: froth churned up by the drop, MouthFroth, in place of the lace drawn out
  // across, which lay in dotted rows along the lip from mid distance; it gathers toward the lip, where the water tumbles)
  float lip = i.lip.x;
  [branch] if (lip > 0) lace = lerp(lace, MouthFroth(i.world, alongDir, offsets, w, grain), saturate(lip * 2));
  float rough = saturate((slope - 0.05) * 2.5);
  // [stream mouth] (and where it runs into the sea: the surf's line, the sea's swell washing over it)
  float surf = seaInfo.x > -1e8 ? saturate(1 - (i.world.y - seaInfo.x) / 0.35) * saturate(i.more.z * 4) : 0;
  // (a stretch that drops steeply, its pools between the drops too, is white water all along: a cascade)
  float steep = saturate((i.more.w - 0.15) * 2.5);
  // (and where it comes out of the stone, and where a drop eases out below it, or at its lip: steeper round about than here)
  float spill = (1 - head) * (1 - head);
  float eases = saturate((i.more.w - slope) * 1.5);
  // (never all of it: white water is white in tufts and streaks, the water showing between)
  float much = min(0.05 + rough * 0.45 + steep * 0.4 + spill * 0.7 + eases * 0.35 + wake * 0.3 + meet * 0.35 + surf * 0.7 + lip * lip * 0.45, 0.65);
  much = min(much + i.lip.z * 0.5, 0.65 + 0.2 * i.lip.z);  // [streamuv1] (a painted riffle, ford or fall: whiter, up to 0.85)
  // (the lace lies about a half, a tenth either side: `much` 0.7 covers about half of it, 0.05 leaves specks)
  float cut = 0.75 - much * 0.35;
  float foam = smoothstep(cut - 0.05, cut + 0.05, lace) * (0.45 + 0.55 * much);
  // (from afar the lace is at its mean and would leave next to no foam: there the foam is as much of the water as the lace
  // would cover near by, so that a cascade still reads as white water from above, not as dashes)
  // (mottled, so that from above it is a fall of white water and not paint)
  float mottled = 0.6 + 0.8 * (CloudNoise(float3(i.world.xz * 1.7, time * 0.6)) - 0.5) + 0.4 * (CloudNoise(float3(i.world.xz * 4.1 + 9.0, time * 1.1)) - 0.5);
  // ([shore] at a mouth only from farther: the froth's clumps still show from mid distance)
  foam = lerp(foam, saturate(0.5 + (0.5 - cut) / 0.2) * (0.45 + 0.55 * much) * mottled,
              saturate((grain - 0.015) / 0.05) * (1 - 0.75 * lip * saturate(1.5 - grain * 15)));
  color = lerp(color, (light + lamps) * 0.85, foam * 0.92);
  color += lamps * 0.35;
  color += light * (rings * 0.04);

  // the mirror: the sky, and what the picture shows that way
  float3 R = reflect(toPixel, N);
  R.y = max(R.y, 0.02);
  R = normalize(R);
  float3 mirror = skyZenith.w > 0.5 ? ComputedSky(R) : ToLinear(environmentSky.SampleLevel(samplerLinear, R, 0).rgb) * (lightMultiplier * modern.x * 0.5);
  {
    // (what the picture shows that way, found from a calmer surface than the ripples': one look a pixel off every small
    // ripple broke a plant's mirror image into specks)
    float3 calm = reflect(toPixel, normalize(lerp(N, normalize(up + alongDir * slope), 0.75)));
    calm.y = max(calm.y, 0.02);
    calm = normalize(calm);
    float3 p = i.world;
    float stride = 0.12 + distance * 0.004;
    for (int k = 0; k < 12; ++k) {
      p += calm * stride;
      stride *= 1.4;
      float4 c = mul(viewProj, float4(p, 1));
      if (c.w <= 0) break;
      float2 at = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
      if (any(at < 0) || any(at > 1)) break;
      float there = SCENE_DEPTH(int2(at * viewport.xy), 0);
      float here = c.z / c.w;
      // the picture has something nearer than this place on the way: what stands on the mirrored side of the water (a
      // tree on the far bank, its crown hanging over the water) is what is mirrored, even where the way passes far
      // behind it (the sky there broke the trees' image into bright specks); what stands on the eye's side of it (a
      // fern on the near bank) is looked past
      if (there > here && dot(WorldAt(at * viewport.xy, there).xz - i.world.xz, calm.xz) >= 0) {
        float gap = cameraBack.w / here - cameraBack.w / there;
        float2 edge = min(at, 1 - at);
        float seen = saturate(min(edge.x, edge.y) * 10) * (1 - k / 12.0) * (gap < stride * 2 + 0.5 ? 1.0 : 0.8);
        mirror = lerp(mirror, behind.SampleLevel(samplerLinearClamp, at, 0).rgb, seen);
        break;
      }
    }
  }
  float facing = saturate(dot(-toPixel, N));
  float fresnel = 0.02 + 0.98 * pow(1 - facing, 5);
  color = lerp(color, mirror, fresnel * (1 - foam));
  // [sunlight] (drifting cloud shadows) darker in a cloud's shadow, its mirror of the sky too, as the sea
  [branch] if (cloudDrift.x > 0.5) color *= 1 - cloudDrift.w * saturate((1 - CloudShadow(i.world)) / max(cloudDrift.y, 1e-3));
  // the sun's (or the moon's) glint on the ripples ([shore] widened and dimmed by the ripples a pixel takes in: none on a
  // pixel of 0.008 world units, all on one of 0.15, the stream seen from the game's height: water_glint.h)
  float glint = pow(saturate(dot(R, sunDirection)), 500);
  [branch] if (grain > 0.008) glint = SoftGlint(dot(R, sunDirection), 500, grain, 0.008, 0.15, 0.006);  // (closer in exactly as before)
  color += sunLight * (glint * 0.9 * shadow * (1 - foam));
  color = ThroughAirTo(color, i.world);
  color = BeyondScenery(color, i.world);  // [streamfar] past the map's edge dimmed and lost in the distance with its land
  [branch] if (streamLook.w > 0.5) {  // (a view for checking: its depth; or its speed, white water and what it meets)
    if (streamLook.w < 1.5) return float4(saturate(bedDepth * 2.5).xxx * share, share);
    if (streamLook.w < 2.5) return float4(saturate(speed / 2.4), foam, max(meet, wake), 1);
    if (streamLook.w < 3.5) return float4(ThroughAirTo(body, i.world), 1);  // (3: the body alone)
    if (streamLook.w < 4.5) return float4(mirror, 1);                       // (4: the mirror alone)
    return float4(fresnel.xxx, 1);                                          // (5: how much it mirrors)
  }
  // at its edge the water thins out into the wet bank
  return float4(lerp(wetBank, color, smoothstep(0, min(0.12, halfW * 0.35), inside)) * share, share);
}

// [stream] The wet stone round a stream's outlet (StreamWater::Outlet: a box round its head, both its faces drawn): what the
// scene shows inside the box, rock face or ground or whatever stands there, is darkened as wet, in streaks running down
// the stone from the outlet (blotches where it lies flat), with the sky's sheen on it and the glint of trickles; most at
// and under the outlet, none toward the box's sides and top. i.shape.xyz: the head (the middle of its first cross-section,
// at the ground there), w: the head's half width; i.across, i.along: across it and downstream; i.more.x: the box's half
// width, y: how far it reaches back from the head.
static const float kOutletBelow = 2.0, kOutletAbove = 1.0, kOutletAhead = 2.5;  // (ahead: over the water's whole spilling head)
float4 SeepPS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  int2 pixel = int2(i.position.xy);
  float3 o = i.shape.xyz, a = normalize(i.across), b = normalize(i.along);
  float wide = i.more.x, back = i.more.y;
  coverage = 0;
  float3 p = 0;
  [unroll] for (int s = 0; s < SAMPLES; ++s) {
    float3 q = WorldAt(i.position.xy, SCENE_DEPTH(pixel, s));
    float3 l = float3(dot(q - o, a), q.y - o.y, dot(q - o, b));
    if (abs(l.x) < wide && l.y > -kOutletBelow && l.y < kOutletAbove && l.z > -back && l.z < kOutletAhead) {
      coverage |= 1u << s;
      p = q;
    }
  }
  if (coverage == 0) discard;
  float3 l = float3(dot(p - o, a), p.y - o.y, dot(p - o, b));
  // the stone's facing, from the picture's depth round the pixel
  float3 toPixel = normalize(p - cameraPosition);
  float3 n = normalize(cross(ddx(p), ddy(p)) + 1e-7);
  if (dot(n, toPixel) > 0) n = -n;
  // round the outlet (wider under it, where the water has run down), in streaks down the stone, in blotches where it lies flat
  float spread = i.shape.w * 1.4 + 0.15 + max(-l.y, 0) * 0.15;
  float stain = exp(-l.x * l.x / (spread * spread));
  float streaks = CloudNoise(float3(l.x * 9.0, l.y * 0.9, 3.0)) * 0.7 + CloudNoise(float3(l.x * 23.0, l.y * 2.0, 5.0)) * 0.3;
  float blotches = CloudNoise(float3(l.x * 6.0, l.z * 6.0, 7.0)) * 0.7 + CloudNoise(float3(l.x * 15.0, l.z * 15.0, 9.0)) * 0.3;
  float wet = stain * saturate(0.3 + lerp(streaks, blotches, saturate(abs(n.y) * 1.5 - 0.4)) * 1.1) * saturate(1 - l.y / kOutletAbove) *
              saturate((l.y + kOutletBelow) / 0.6) * saturate((l.z + back) / 0.4) * saturate((kOutletAhead - l.z) / 0.6) * saturate((wide - abs(l.x)) / 0.25);
  wet = saturate(wet * 1.3);
  float outside = OutsideMap(p);  // [streamfar]
  if (outside > 0) wet *= 1 - smoothstep(0, 1, saturate(outside * beyond.z));
  float3 R = reflect(toPixel, n);
  R.y = max(R.y, 0.02);
  R = normalize(R);
  float3 sky = skyZenith.w > 0.5 ? ComputedSky(R) : ToLinear(environmentSky.SampleLevel(samplerLinear, R, 0).rgb) * (lightMultiplier * modern.x * 0.5);
  float fresnel = 0.02 + 0.98 * pow(1 - saturate(dot(-toPixel, n)), 5);
  float trickle = pow(CloudNoise(float3(l.x * 14.0, l.y * 3.0 + time * 1.8, 1.7)), 6) * 4;  // (glints running down the stone)
  float3 c = behind.SampleLevel(samplerLinearClamp, i.position.xy * viewport.zw, 0).rgb * lerp(1, 0.5, wet);
  c += ThroughAirTo(sky, p) * ((fresnel * 0.6 + 0.04 + trickle * 0.06) * wet);
  if (streamLook.w > 0.5) c = float3(wet, wet * 0.5, 0);  // (a view for checking: how wet)
  return float4(c, 1);
}

// The white water: foam carried fast downstream, its streaks from the ribbon's own picture (alpha), broken into clots,
// thinning toward its ragged sides and both its ends, lit as the stream is; and [stream mouth] a mouth's plume of foam on
// the sea. Premultiplied.
float4 WhitePS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  float3 toPixel = normalize(i.world - cameraPosition);
  float distance = length(i.world - cameraPosition);
  float depthBehind;
  coverage = Covered(i.position, i.world, distance, depthBehind);
  if (coverage == 0) discard;
  float across = i.shape.x, downstream = i.shape.y, halfW = max(i.shape.z, 0.05), slope = max(i.shape.w, 0);
  float grain = max(length(ddx(i.world)), length(ddy(i.world)));
  const bool plume = i.more.w < -0.5 && i.more.w > -1.5;  // [stream mouth] (a fan of foam on the sea where the stream runs into it)
  float speed = streamLook.z * (plume ? 0.22 : min(0.3 + 2.2 * sqrt(slope), 3.2));
  float2 offsets;
  float w;
  FlowLayers(speed, offsets, w);
  float2 q = float2(across, downstream);
  float lace = StreamLace(q * 1.6 - float2(0, offsets.x * 1.6), grain) * w + StreamLace(q * 1.6 - float2(0, offsets.y * 1.6) + float2(5.3, 2.9), grain) * (1 - w);
  // [stream mouth] coarse patches carried along with it: the white water broken along and across into clots, not laid
  // as one band
  float clots = StreamLace(q * 0.45 - float2(0, offsets.x * 0.45) + 11.0, grain) * w + StreamLace(q * 0.45 - float2(0, offsets.y * 0.45) + 23.0, grain) * (1 - w);
  // its sides ragged, as the water's shore wavers, and both ends of each run thinning out over a third of it (a unit at most)
  float sideOf = across >= 0 ? 1 : -1;
  float ragged = (CloudNoise(float3(downstream * 1.7 - time * 0.4, sideOf * 3.0, 2.0)) - 0.5) * halfW * 0.6;
  float sides = saturate((halfW - abs(across) + ragged) / (halfW * 0.55));
  float run = i.more.x + i.more.y;
  // (a cascade's runs fade over a fifth of each, 0.6 at most: fading over a third, each run read as a separate spot)
  float reach = max(plume ? run * 0.33 : min(0.6, run * 0.2), 0.05);
  // ([shore] a wide run, the mouth's, white right to the lip it pours over: its downstream end thins out over the last hand's
  // breadth alone)
  float wideRun = plume ? 0 : saturate((halfW - 0.35) * 2.5);
  float ends = (plume ? 1 : saturate(i.more.x / reach)) * saturate(i.more.y / lerp(reach, 0.12, wideRun));  // (a plume is thick where it comes in)
  float a;
  if (plume) {
    // spreading over the sea from where the stream goes under it, thinning out as it goes (a lace, no streaks): thick
    // where it comes in, in clots further out
    // (a finer lace than the streams', cut sharp: foam on the sea, not a haze over it)
    float away = saturate(i.more.x / max(run, 0.05));
    float core = saturate(1 - i.more.x / 0.9);
    float fine = StreamLace(q * 3.4 - float2(0, offsets.x * 3.4) + 7.0, grain) * w + StreamLace(q * 3.4 - float2(0, offsets.y * 3.4) + 31.0, grain) * (1 - w);
    a = saturate(smoothstep(0.5, 0.6, fine * 0.5 + clots * 0.6 - away * 0.3) * (1 - away) * (1 - away) + core * core * smoothstep(0.42, 0.55, fine) * 0.85) * sides *
        saturate(i.more.x / 0.25 + 0.4);
  } else {
    // its streaks: the ribbon's own picture (alpha); across, as the mesh lays it on a narrow run (the cascade), but on a
    // wide one never broader than on a run 0.6 across (laid by u, the mouth's run 2 units wide had broad parallel bands)
    float2 at = float2(across / min(2 * halfW, 0.6) + 0.5, 0);
    // (and a wide run broken into clots, its streaks shorter: on a wide run long streaks read as stripes)
    float wide = saturate((halfW - 0.35) * 2.5);
    float along = lerp(2.5, 1.1, wide);
    float streak = foamMap.Sample(samplerAniso, float2(at.x, (downstream - offsets.x) / along)).a * w +
                   foamMap.Sample(samplerAniso, float2(at.x + 0.37, (downstream - offsets.y) / along + 0.61)).a * (1 - w);
    a = smoothstep(0.3, 0.72, streak * 0.7 + lace * 0.5 + (clots - 0.5) * 0.5) * sides * sides * (0.5 + 0.5 * saturate(slope * 3));
    a *= lerp(1, smoothstep(0.38, 0.62, clots), wide);
    // (from afar its streaks are at their mean: laid as the white they would cover, one fall of white water from above)
    float mottled = 0.55 + 0.9 * (CloudNoise(float3(i.world.xz * 2.3, time * 0.8)) - 0.5);
    a = lerp(a, 0.65 * sides * (0.55 + 0.45 * saturate(slope * 3)) * mottled, saturate((grain - 0.015) / 0.05));
    // [shore] a wide run (the mouth's, where the stream pours over the lip of the beach into the sea): froth churned up by
    // the drop (MouthFroth) in place of the streaks (on a run 2 units wide even short, broken streaks lay as hard parallel
    // bands from mid distance, kinked where its cross-sections fan out): clumps carried downstream with holes between
    // them, thicker toward the lip, where the water tumbles over it
    [branch] if (wide > 0) {
      float froth = MouthFroth(i.world, i.along, offsets, w, grain);
      float toLip = saturate(1 - i.more.y / 1.6);
      float cover = 0.22 + 0.5 * toLip * toLip;  // (the share of it that is white: the froth's spread is about 0.12)
      float cutF = 0.5 + 0.33 * (0.5 - cover);
      float white = smoothstep(cutF - 0.04, cutF + 0.06, froth) * (0.55 + 0.45 * smoothstep(cutF + 0.02, cutF + 0.16, froth));
      // (from farther than its lace shows: the white it would cover, mottled, brightest at the lip; a spill of white water
      // from the game's height, not a grey haze or a few round puffs)
      white = lerp(white, cover * (0.6 + 0.8 * (mottled - 0.55)), saturate((grain - 0.04) / 0.1));
      a = lerp(a, white * sides * (0.75 + 0.25 * saturate(slope * 3)), wide);
    }
  }
  a *= ends * ends * (3 - 2 * ends);
  if (a <= 0.002) {
    coverage = 0;
    discard;
  }
  float3 up = float3(0, 1, 0);
  float shadow = SunShadow(i.world, up) * CloudShadow(i.world);
  float3 sunLight = SunOnWater();
  float3 skyLight = skyZenith.w > 0.5 ? SkyAmbient(up) : sunLight * 0.3;
  float3 light = skyLight + sunLight * (saturate(sunDirection.y) * 0.6 * shadow);
#if RAYS
  rayLightsAtMost = 2;
#endif
  float3 lamps = SmallLights(i.world, up, -toPixel, float3(0.5, 0.5, 0.5), float3(0.04, 0.04, 0.04), 0.0016, 0.1, saturate(-toPixel.y) + 1e-4);
  float3 color = ThroughAirTo((light + lamps) * 0.85 * float3(0.9, 0.94, 0.95) + lamps * 0.35, i.world);
  color = BeyondScenery(color, i.world);  // [streamfar]
  if (streamLook.w > 0.5) a = 0;  // (the views for checking show the water alone)
  return float4(color * a, a);
}
)hlsl";

struct StreamConstants {
  float row0[4], row1[4], row2[4];
  float cameraRight[4], cameraUp[4], cameraBack[4];
  float mapInfo[4];
  float look[4];
  float seaInfo[4];  // [stream mouth]
  // [streamjoin]
  float joinOwn[4], joinInfo[2][4], joinBox[2][4];
  float joinAt[64][4], joinMore[64][4], joinBed[64][4];
};

Vec3 Level(Vec3 v) {
  const float l = std::sqrt(v.x * v.x + v.z * v.z);
  return l > 1e-9f ? Vec3{v.x / l, 0, v.z / l} : Vec3{0, 0, 0};
}

Vec3 Moved(const Mat4& m, Vec3 p) {
  const Vec4 w = m * Vec4{p.x, p.y, p.z, 1};
  return {w.x, w.y, w.z};
}

Vec3 Turned(const Mat4& m, Vec3 d) {
  return {m.m[0][0] * d.x + m.m[0][1] * d.y + m.m[0][2] * d.z, m.m[1][0] * d.x + m.m[1][1] * d.y + m.m[1][2] * d.z,
          m.m[2][0] * d.x + m.m[2][1] * d.y + m.m[2][2] * d.z};
}

// Both faces of the quad between two cross-sections (a0, a1: the banks of the one before; b0, b1: of this one), as the
// visuals track's ribbons list them (the pass draws the one facing up).
void Quad(std::vector<uint32_t>* out, uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1) {
  out->insert(out->end(), {a0, b0, a1, a1, b0, b1, a0, a1, b0, a1, b1, b0});
}


}  // namespace

void StreamWater::Forget() {
  for (Placed& p : placed_) {
    if (p.vertices) device_->Destroy(p.vertices);
    if (p.indices) device_->Destroy(p.indices);
  }
  placed_.clear();
  joined_ = false;
  ribbons_.clear();  // (made again for the next map's: a model of the last one may be gone)
}

int StreamWater::Count(bool whiteWater) const {
  int n = 0;
  for (const Placed& p : placed_) n += p.whiteWater == whiteWater && !p.plume && !p.outlet ? 1 : 0;
  return n;
}

void StreamWater::Add(const Model* model, const Mat4& world, uint32_t key) {
  const Ribbon* ribbon = RibbonOf(model);
  if (!ribbon) return;
  std::vector<Vertex> vertices = ribbon->vertices;
  std::vector<uint32_t> indices = ribbon->indices;
  std::vector<Vertex> plume;
  std::vector<uint32_t> plumeIndices;
  if (!ribbon->whiteWater && CarryOn(*ribbon, world, &vertices, &indices, &plume, &plumeIndices))
    printf("render: a stream runs on into the sea (%zu cross-sections carried on, a plume of %zu)\n", (vertices.size() - ribbon->vertices.size()) / 2,
           plume.size() / 2);
  if (astraMap && !ribbon->baked) SetonsReshape(ribbon, world, vertices);  // [setonsastra] ([setonsv123] not her baked meshes)
  std::vector<Across> sections;  // [streamjoin] (the water's, in the world)
  if (!ribbon->whiteWater)
    for (const auto& bank : ribbon->banks) {
      const Vertex &a = vertices[bank[0]], &b = vertices[bank[1]];
      const Vec3 middle = Moved(world, {(a.position[0] + b.position[0]) * 0.5f, (a.position[1] + b.position[1]) * 0.5f, (a.position[2] + b.position[2]) * 0.5f});
      const Vec3 side = Turned(world, {a.across[0], a.across[1], a.across[2]});
      const float scale = std::max(std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z), 1e-6f);
      sections.push_back({middle.x, middle.y, middle.z, a.shape[2] * scale, a.shape[1] * scale, a.more[0] * scale, a.more[1] * scale, side.x / scale, side.z / scale,
                          0.5f * (a.lip[1] + b.lip[1])});
    }
  const size_t ownAt = placed_.size();
  Place(std::move(vertices), indices, ribbon->texture, world, key, ribbon->whiteWater);
  if (placed_.size() > ownAt) placed_[ownAt].sections = std::move(sections);
  joined_ = false;
  if (!ribbon->whiteWater) {  // [stream] (its outlet's wet stone)
    std::vector<Vertex> box;
    std::vector<uint32_t> boxIndices;
    Outlet(*ribbon, world, &box, &boxIndices);
    const size_t before = placed_.size();
    if (!box.empty()) Place(std::move(box), boxIndices, ribbon->texture, Mat4::Identity(), key, false);
    if (placed_.size() > before) placed_.back().outlet = true;
  }
  if (!plume.empty()) {
    const size_t before = placed_.size();
    Place(std::move(plume), plumeIndices, ribbon->texture, Mat4::Identity(), key, true);
    if (placed_.size() > before) placed_.back().plume = true;
  }
}

void StreamWater::Place(std::vector<Vertex> vertices, const std::vector<uint32_t>& indices, gfx::Texture texture, const Mat4& world, uint32_t key,
                        bool whiteWater) {
  Placed p;
  p.whiteWater = whiteWater;
  p.texture = texture;
  p.world = world;
  p.key = key;
  // (its box in the world, for whether a view sees it; the wet bank's margin, up a little, round it)
  Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  for (const Vertex& v : vertices) {
    const Vec3 w = Moved(world, {v.position[0], v.position[1], v.position[2]});
    lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), std::min(lo.z, w.z)};
    hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), std::max(hi.z, w.z)};
  }
  p.lo = lo - Vec3{0.3f, 0.1f, 0.3f};
  p.hi = hi + Vec3{0.3f, 0.3f, 0.3f};
  gfx::BufferDesc vb;
  vb.kind = gfx::BufferKind::Vertex;
  vb.stride = sizeof(Vertex);
  vb.size = static_cast<uint32_t>(vertices.size() * sizeof(Vertex));
  vb.data = vertices.data();
  p.vertices = device_->CreateBuffer(vb);
  gfx::BufferDesc ib;
  ib.kind = gfx::BufferKind::Index;
  ib.stride = 4;
  ib.size = static_cast<uint32_t>(indices.size() * 4);
  ib.data = indices.data();
  p.indices = device_->CreateBuffer(ib);
  if (!p.vertices || !p.indices) {
    fprintf(stderr, "render: a stream's buffers cannot be made (not drawn as water)\n");
    return;
  }
  p.indexCount = static_cast<uint32_t>(indices.size());
  placed_.push_back(p);
}

// [streamjoin] Which of the water's ribbons lie over each other (one runs into the other, or falls into its pool), and the
// stretch of each that is near the other's water: what the other's pixels need to draw the two as one water.
void StreamWater::Join() {
  joined_ = true;
  for (Placed& p : placed_) {
    p.meets.clear();
    p.endCloses = 1;
  }
  for (size_t i = 0; i < placed_.size(); ++i) {
    for (size_t j = i + 1; j < placed_.size(); ++j) {
      Placed &a = placed_[i], &b = placed_[j];
      if (a.sections.empty() || b.sections.empty() || a.lo.x > b.hi.x || b.lo.x > a.hi.x || a.lo.z > b.hi.z || b.lo.z > a.hi.z) continue;
      // (near: their wet banks may touch, the sections' spacing allowed for)
      size_t lo[2] = {a.sections.size(), b.sections.size()}, hi[2] = {0, 0};
      bool over = false;
      for (size_t m = 0; m < a.sections.size(); ++m)
        for (size_t n = 0; n < b.sections.size(); ++n) {
          const Across &s = a.sections[m], &t = b.sections[n];
          const float d = std::hypot(s.x - t.x, s.z - t.z) - s.halfW - t.halfW;
          if (d > 1.0f || std::fabs(s.y - t.y) > 2.0f) continue;
          over = over || (d < 0 && std::fabs(s.y - t.y) < 0.5f);
          lo[0] = std::min(lo[0], m), hi[0] = std::max(hi[0], m);
          lo[1] = std::min(lo[1], n), hi[1] = std::max(hi[1], n);
        }
      if (!over) continue;
      Placed* both[2] = {&a, &b};
      bool fits = a.meets.size() < 2 && b.meets.size() < 2;
      for (int k = 0; k < 2; ++k) {
        lo[k] = lo[k] > 0 ? lo[k] - 1 : 0;
        hi[k] = std::min(hi[k] + 1, both[k]->sections.size() - 1);
        fits = fits && hi[k] > lo[k] && hi[k] - lo[k] + 1 <= kJoinSections;
      }
      const Across& where = b.sections[(lo[1] + hi[1]) / 2];
      printf("render: two streams meet about (%.1f, %.1f): %zu and %zu cross-sections near each other%s\n", where.x, where.z, hi[0] - lo[0] + 1,
             hi[1] - lo[1] + 1, fits ? "" : " (too many, or a third join of one: drawn one over the other)");
      if (!fits) continue;
      for (int k = 0; k < 2; ++k) {
        Placed &p = *both[k], &q = *both[1 - k];
        p.meets.push_back({k == 0 ? j : i, k == 1, lo[1 - k], hi[1 - k] - lo[1 - k] + 1});  // (the later one is laid over the earlier)
        // its downstream end inside the other's water closes in over as much of its length as lies in that water, not over
        // its last unit and a half (which left a pointed tip, earth on both its sides, short of the other's water)
        const Across& end = p.sections.front().toEnd < p.sections.back().toEnd ? p.sections.front() : p.sections.back();
        float in = -1;
        for (const Across& t : q.sections)
          if (std::fabs(t.y - end.y) < 0.5f) in = std::max(in, t.halfW - std::hypot(t.x - end.x, t.z - end.z));
        if (end.toEnd < 0.01f && in > 0) p.endCloses = std::max(p.endCloses, 1.5f / std::clamp(in, 0.3f, 1.5f));
      }
    }
  }
}

// [stream] The box round a water ribbon's head, placed by `world`, in which SeepPS wets what the scene shows (its outlet's
// stone, wherever the head lies: on the ground, at a rock face, in a crack): its corners in the world, each carrying the
// head (the middle of its first cross-section, at the ground there), across it, downstream, the box's half width and how
// far it reaches back (kOutletBelow, kOutletAbove, kOutletAhead in the shader: the same numbers as here).
void StreamWater::Outlet(const Ribbon& ribbon, const Mat4& world, std::vector<Vertex>* box, std::vector<uint32_t>* boxIndices) const {
  const Vertex& s0 = ribbon.vertices[ribbon.startBank[0]];
  const Vertex& s1 = ribbon.vertices[ribbon.startBank[1]];
  const Vec3 bank0 = Moved(world, {s0.position[0], s0.position[1], s0.position[2]});
  const Vec3 bank1 = Moved(world, {s1.position[0], s1.position[1], s1.position[2]});
  const Vec3 head = (bank0 + bank1) * 0.5f - Vec3{0, 0.04f, 0};
  const Vec3 across = Level(bank1 - bank0);
  const Vec3 along = Level(Turned(world, {s0.along[0], 0, s0.along[2]}));
  const float scale = std::max(Length(Turned(world, {1, 0, 0})), 1e-6f);
  if ((along.x == 0 && along.z == 0) || (across.x == 0 && across.z == 0)) return;
  const float halfHead = ribbon.startHalf * scale;
  const float wide = std::max(0.8f, halfHead * 3 + 0.3f), back = 1.5f;
  constexpr float kBelow = 2.0f, kAbove = 1.0f, kAhead = 2.5f;
  for (int k = 0; k < 8; ++k) {
    const Vec3 c = head + across * ((k & 1) ? wide : -wide) + Vec3{0, (k & 2) ? kAbove : -kBelow, 0} + along * ((k & 4) ? kAhead : -back);
    Vertex v{};
    v.position[0] = c.x;
    v.position[1] = c.y;
    v.position[2] = c.z;
    v.across[0] = across.x;
    v.across[2] = across.z;
    v.along[0] = along.x;
    v.along[2] = along.z;
    v.shape[0] = head.x;
    v.shape[1] = head.y;
    v.shape[2] = head.z;
    v.shape[3] = halfHead;
    v.more[0] = wide;
    v.more[1] = back;
    v.more[3] = -2;
    box->push_back(v);
  }
  // its six faces (corner k: bit 0 across, 1 up, 2 downstream), each pixel shaded from what the scene shows behind it
  static const uint32_t kFaces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}};
  for (const auto& f : kFaces) boxIndices->insert(boxIndices->end(), {f[0], f[1], f[2], f[0], f[2], f[3]});
}

// [setonsastra] A private study of SETONS_R reshaped two places of its streams as they are made (only in Astra's SETONS_R, astraMap,
// on SETONS_R: Add): the tributary eased into the stream it joins round (844.1, 446.4), along a table of knots, and the
// fall at (893.7, 473..477) regraded from 28.58 down to 22.10, both its ribbons together. Mirrored about the middle.
void StreamWater::SetonsReshape(const Ribbon* ribbon, const Mat4& world, std::vector<Vertex>& vertices) const {
    if(!ribbon->whiteWater){
    const Vec3 ex=Turned(world,{1,0,0}), ez=Turned(world,{0,0,1});
    const float det=ex.x*ez.z-ez.x*ex.z;
    const float scale=std::hypot(ex.x,ex.z);
    struct Knot {float x,z,w,angle;};
    const Knot path[]={{842.91f,446.25f,.70f,.23f},{843.48f,446.46f,.88f,.43f},
      {843.99f,446.75f,1.04f,.53f},{844.48f,447.09f,1.15f,.61f},
      {844.95f,447.45f,1.22f,.60f},{845.40f,447.76f,1.26f,.51f},{845.857f,447.984f,1.29f,.33f}};
    if(std::fabs(det)>.0001f) for(auto &v:vertices){
      Vec3 p=Moved(world,{v.position[0],v.position[1],v.position[2]});
      Vec3 ax=Turned(world,{v.across[0],0,v.across[2]});
      float side=v.shape[0]*2-1, hw=v.shape[2]*scale;
      float cx=p.x-ax.x*side*v.shape[2],cz=p.z-ax.z*side*v.shape[2];
      float mirror=cx>512?1.f:-1.f;
      float x=512+(cx-512)*mirror,z=512+(cz-512)*mirror;
      if(std::hypot(x-844.1f,z-446.4f)>3.2f)continue;
      float end=v.more[1]*scale;
      // [setonsastra] Her knots were laid on the tributary as it was before the join was remade (12-16): on today's they drag
      // its end out of place. Off until her baked ribbons (made on today's) take their place; the swell below stays.
      constexpr bool kKnots = false;
      if(kKnots && end<3.16f){
        int k=std::clamp((int)std::round(end*2),0,6);
        Knot q=path[k];
        float a=std::sin(q.angle)*mirror,b=-std::cos(q.angle)*mirror;
        float dx=512+mirror*(q.x-512)+a*q.w*side-p.x;
        float dz=512+mirror*(q.z-512)+b*q.w*side-p.z;
        v.position[0]+=(dx*ez.z-dz*ez.x)/det;
        v.position[2]+=(dz*ex.x-dx*ex.z)/det;
        v.across[0]=(a*ez.z-b*ez.x)*scale/det;
        v.across[2]=(b*ex.x-a*ex.z)*scale/det;
        v.along[0]=(b*ez.z+a*ez.x)*scale/det;
        v.along[2]=(-a*ex.x-b*ex.z)*scale/det;
        v.shape[2]=q.w/scale;
        v.more[1]=(end+.55f*end*std::max(0.f,1.f-end/2.25f))/scale;
        v.shape[3]=.018f+.018f*(1-end/3.2f);
        v.lip[2]=.08f*(1-end/3.2f);
      } else if(end>50 && end<59){
        float swell=.29f*std::exp(-((x-843.38f)*(x-843.38f)+(z-445.95f)*(z-445.95f))*.47f);
        v.position[0]+=v.across[0]*side*swell/scale;
        v.position[2]+=v.across[2]*side*swell/scale;
        v.shape[2]+=swell/scale;
        v.lip[2]*=1-swell*2.9f;
      }
    }
  }
  // Reprofile the two fall ribbons together in local display space.
  {
    const Mat4 invFall=Inverse(world);
    const float grade[]={28.58f,28.12f,27.64f,27.14f,26.63f,26.10f,25.56f,25.00f,24.43f,23.85f,23.27f,22.75f,22.45f,22.31f,22.21f,22.15f,22.10f};
    for(auto& v:vertices){
      Vec3 p=Moved(world,{v.position[0],v.position[1],v.position[2]});
      const float x=p.x>512?p.x:1024-p.x,z=p.x>512?p.z:1024-p.z;
      if(std::fabs(x-893.70f)>.57f || z<473.1f || z>477.02f || p.y<21.93f || p.y>29.0f)continue;
      int j=std::clamp(int(std::round((z-473)*4)),1,16);
      if(std::fabs(z-473-.25f*j)>.003f)continue;
      // Exclude the receiving river. The incoming stream is aligned along Z.
      const Vec3 d=Turned(world,{v.along[0],0,v.along[2]});
      if(std::fabs(d.x)>.06f)continue;
      const float edge=2*v.shape[0]-1;
      p.y=grade[j]+(ribbon->whiteWater?.028f:0.f)+.018f*edge*edge;
      Vec3 q=Moved(invFall,p);
      v.position[0]=q.x;v.position[1]=q.y;v.position[2]=q.z;
      v.shape[3]=j<16?2*(grade[j-1]-grade[j+1]):.20f;
      v.more[3]=v.shape[3];
    }
  }
}

// [stream mouth] A stream whose water ends just above the sea (its last cross-section's middle less than 2.5 over it, and
// the ground the way it ran going under the sea within 8 world units) is carried on that way, a cross-section every half
// unit at the ground's height (as the mesh's own are laid), spreading by a third of its width a unit (to twice it at
// most), until the ground is a third of a unit under the sea; from where the ground goes under, a fan of foam on the sea's
// surface, 3.5 units long, widening to twice.
bool StreamWater::CarryOn(const Ribbon& ribbon, const Mat4& world, std::vector<Vertex>* vertices, std::vector<uint32_t>* indices,
                          std::vector<Vertex>* plume, std::vector<uint32_t>* plumeIndices) const {
  if (!groundHeight || seaLevel < -1e8f) return false;
  const Vertex e0 = (*vertices)[ribbon.endBank[0]];
  const Vertex e1 = (*vertices)[ribbon.endBank[1]];
  const Vec3 bank0 = Moved(world, {e0.position[0], e0.position[1], e0.position[2]});
  const Vec3 bank1 = Moved(world, {e1.position[0], e1.position[1], e1.position[2]});
  const Vec3 middle = (bank0 + bank1) * 0.5f;
  const Vec3 across = Level(bank1 - bank0);
  const Vec3 along = Level(Turned(world, {e0.along[0], 0, e0.along[2]}));
  const float scale = std::max(Length(Turned(world, {1, 0, 0})), 1e-6f);
  if (along.x == 0 && along.z == 0) return false;
  // [setonsv123] her baked spring's mouth (a private study of SETONS_R: its pour as she wrote it, in place of the one below)
  if (astraSetons && ribbon.bakedMouth) {
  const AstraLook& astra = astraSetons->look;
  const bool astraBakedMouth = ribbon.bakedMouth;
if (astra.enabled && astraBakedMouth) {
  if(middle.y>=seaLevel)return false;
  const float astarLength=astra.pourLength, under=astra.pourUnder, kStep=astra.pourStep;
  float best=1e10f, astLipWidth=ribbon.endHalf*scale;
  for(Vertex& v:*vertices){
    const float back=(ribbon.endS-v.shape[1])*scale;
    if(back<-.001f)continue;
    const float toLip=back-astarLength;
    if(std::abs(toLip)<best){best=std::abs(toLip);astLipWidth=v.shape[2]*scale;}
    v.lip[0]=std::clamp(1.f-toLip/2.5f,0.f,1.f);
    v.more[2]=std::clamp(-toLip/astarLength,0.f,1.f);
  }
  // Plume only. The supplied vertices already reach beyond the lip.
  if (under >= 0) {
    constexpr float kPlume = 3.5f;
    const Vec3 start = middle + along * (under-astarLength);
    const float halfStart = astLipWidth * std::min(1 + 0.33f * under, 2.0f);
    for (float t = 0; t <= kPlume + 1e-3f; t += kStep) {
      const Vec3 p = start + along * t;
      const float halfNow = halfStart * (1 + 1.0f * t / kPlume);
      for (int side = 0; side < 2; ++side) {
        Vec3 bank = p + across * (side ? halfNow : -halfNow);
        bank.y = std::max(seaLevel + 0.03f, groundHeight(bank.x, bank.z) + 0.03f);
        Vertex v{};
        v.position[0] = bank.x;
        v.position[1] = bank.y;
        v.position[2] = bank.z;
        v.across[0] = across.x;
        v.across[2] = across.z;
        v.along[0] = along.x;
        v.along[2] = along.z;
        v.shape[0] = static_cast<float>(side);
        v.shape[1] = t;
        v.shape[2] = halfNow;
        v.shape[3] = 0;
        v.more[0] = t;
        v.more[1] = kPlume - t;
        v.more[2] = 1;
        v.more[3] = -1;
        plume->push_back(v);
      }
      if (t > 0) {
        const uint32_t b0 = static_cast<uint32_t>(plume->size() - 2);
        Quad(plumeIndices, b0 - 2, b0 - 1, b0, b0 + 1);
      }
    }
  }
  return true;
}
  }
  if (middle.y - seaLevel > 2.5f) return false;  // (it ends inland)
  // [mouthsea] (12-16) nor one that already ends in the sea, its end half a unit or more under it (a ribbon laid down into the
  // sea, as a fall laid down into it: carried on, a second mouth's froth lay on the sea past its end)
  if (middle.y < seaLevel - 0.5f) return false;
  // [setonsastra] (a private study of SETONS_R: its sea outlet's pour, at |x - 512| 311.191, |z - 512| 30.125, carried on in
  // finer steps over a set length and falling away; only in Astra's SETONS_R)
  const bool astra = astraMap && !ribbon.baked;  // ([setonsv123] not her baked meshes)
  const bool isLip=astra && std::hypot(std::fabs(middle.x-512.f)-311.191f,std::fabs(middle.z-512.f)-30.125f)<.18f; const float kStep = isLip?.125f:.5f, kMost = 8.0f, kUnder = 0.33f;
  // how far it is carried on: until the ground is kUnder under the sea; and where the ground goes under
  float carried = 0, under = -1;
  float before = groundHeight(middle.x, middle.z);
  for (float t = kStep; t <= kMost + 1e-3f; t += kStep) {
    const Vec3 p = middle + along * t;
    const float g = groundHeight(p.x, p.z);
    if (under < 0 && g < seaLevel) under = t - kStep + kStep * std::clamp((before - seaLevel) / std::max(before - g, 1e-4f), 0.0f, 1.0f);
    before = g;
    if (g < seaLevel - kUnder) {
      carried = t;
      break;
    }
  }
  if (carried <= 0) return false;
  const bool pour=astra && std::hypot(std::fabs(middle.x-512.f)-311.191f,std::fabs(middle.z-512.f)-30.125f)<.18f;  // [setonsastra]
  if(pour){carried=1.375f;under=.675f;}
  const Mat4 back = Inverse(world);
  const float halfEnd = ribbon.endHalf * scale;
  // the ribbon's own last run now ends further on (its places within a run's length of the end); [shore] and over its last
  // kLipReach the water nears the lip it pours over (the shader's froth, MouthFroth)
  constexpr float kLipReach = 2.5f;
  for (Vertex& v : *vertices)
    if (v.shape[1] >= ribbon.endS - (v.more[0] + v.more[1]) - 1e-3f) {
      v.lip[0] = std::clamp(1 - v.more[1] * scale / kLipReach, 0.0f, 1.0f);
      v.more[1] += carried / scale;
    }
  uint32_t a0 = ribbon.endBank[0], a1 = ribbon.endBank[1];
  float last = groundHeight(middle.x, middle.z);
  for (float t = kStep; t <= carried + 1e-3f; t += kStep) {
    const Vec3 p = middle + along * t;
    const float g = groundHeight(p.x, p.z);
    const float halfNow = halfEnd * (pour ? 1.f-.085f*t+.065f*t*t : std::min(1 + 0.33f * t, 2.0f));  // [setonsastra] (pour)
    for (int side = 0; side < 2; ++side) {
      Vec3 bank = p + across * (side ? halfNow : -halfNow);
      bank.y = std::max(groundHeight(bank.x, bank.z), g - 0.05f) + 0.04f;
      if(pour){  // [setonsastra]
        float lipY=side?bank1.y:bank0.y;
        bank.y=lipY-.24f*t-.46f*t*t;
        if(t<.5f)bank.y=std::max(bank.y,g+.025f);
      }
      Vertex v = side ? e1 : e0;
      const Vec3 m = Moved(back, bank);
      v.position[0] = m.x;
      v.position[1] = m.y;
      v.position[2] = m.z;
      v.shape[1] = ribbon.endS + t / scale;
      v.shape[2] = halfNow / scale;
      v.shape[3] = pour?.24f+.92f*t:std::max((last - g) / kStep, 0.0f);  // [setonsastra] (pour)
      v.more[0] = e0.more[0] + t / scale;
      v.more[1] = (carried - t) / scale;
      v.more[2] = t / carried;
      v.more[3] = e0.more[3];
      v.lip[0] = 1;  // [shore] (past the lip)
      vertices->push_back(v);
    }
    last = g;
    const uint32_t b0 = static_cast<uint32_t>(vertices->size() - 2), b1 = b0 + 1;
    Quad(indices, a0, a1, b0, b1);
    a0 = b0;
    a1 = b1;
  }
  // the plume: on the sea from where the ground goes under (world space: placed as it is)
  if (under >= 0) {
    constexpr float kPlume = 3.5f;
    const Vec3 start = middle + along * under;
    const float halfStart = halfEnd * (pour ? .94f : std::min(1 + 0.33f * under, 2.0f));  // [setonsastra] (pour)
    for (float t = 0; t <= kPlume + 1e-3f; t += kStep) {
      const Vec3 p = start + along * t;
      const float halfNow = halfStart * (1 + 1.0f * t / kPlume);
      for (int side = 0; side < 2; ++side) {
        Vec3 bank = p + across * (side ? halfNow : -halfNow);
        bank.y = std::max(seaLevel + 0.03f, groundHeight(bank.x, bank.z) + 0.03f);
        Vertex v{};
        v.position[0] = bank.x;
        v.position[1] = bank.y;
        v.position[2] = bank.z;
        v.across[0] = across.x;
        v.across[2] = across.z;
        v.along[0] = along.x;
        v.along[2] = along.z;
        v.shape[0] = static_cast<float>(side);
        v.shape[1] = t;
        v.shape[2] = halfNow;
        v.shape[3] = 0;
        v.more[0] = t;
        v.more[1] = kPlume - t;
        v.more[2] = 1;
        v.more[3] = -1;
        plume->push_back(v);
      }
      if (t > 0) {
        const uint32_t b0 = static_cast<uint32_t>(plume->size() - 2);
        Quad(plumeIndices, b0 - 2, b0 - 1, b0, b0 + 1);
      }
    }
  }
  return true;
}

// A stream's ribbon as its shaders take it, from its finest level's mesh file: the vertices of each cross-section (those
// that share a v) give the half width there and its middle; the middles' heights the way it falls (downstream: from the
// higher end) and how steeply, over a world unit either side (the banks follow the ground's bumps); its runs (the white
// water's lie apart, with gaps between them) how far each place is from its run's two ends.
const StreamWater::Ribbon* StreamWater::RibbonOf(const Model* model) {
  auto known = ribbons_.find(model);
  if (known != ribbons_.end()) return known->second.ok ? &known->second : nullptr;
  Ribbon& ribbon = ribbons_[model];
  if (!model || model->lods.empty() || !model->lods[0].stream) return nullptr;
  const ModelLod& lod = model->lods[0];
  auto fail = [&](const char* why) -> const Ribbon* {
    fprintf(stderr, "render: stream %s: %s (not drawn as water)\n", lod.streamMesh.c_str(), why);
    return nullptr;
  };
  auto file = lod.streamMesh.empty() ? std::nullopt : textures_->ReadFile(lod.streamMesh);
  if (!file) return fail("file not found");
  const std::string& f = *file;
  if (f.size() < 48 || f.compare(0, 4, "MODL") != 0) return fail("not an .scm file");
  int32_t h[11];
  std::memcpy(h, f.data() + 4, sizeof h);
  const int64_t vertexOffset = h[3], vertexCount = h[5], indexOffset = h[6], indexCount = h[7];
  if (h[0] != 5 && h[0] != 6) return fail("unsupported .scm version");
  const int64_t indexBytes = h[0] == 6 ? 4 : 2;
  if (vertexCount <= 0 || indexCount <= 0 || vertexOffset < 0 || indexOffset < 0 ||
      vertexOffset + vertexCount * static_cast<int64_t>(sizeof(ScmVertex)) > static_cast<int64_t>(f.size()) ||
      indexOffset + indexCount * indexBytes > static_cast<int64_t>(f.size()))
    return fail("the .scm file is cut short");
  std::vector<ScmVertex> in(static_cast<size_t>(vertexCount));
  std::memcpy(in.data(), f.data() + vertexOffset, in.size() * sizeof(ScmVertex));
  std::vector<uint32_t> indices(static_cast<size_t>(indexCount));
  for (size_t k = 0; k < indices.size(); ++k) {
    if (indexBytes == 4) {
      std::memcpy(&indices[k], f.data() + indexOffset + static_cast<int64_t>(k) * 4, 4);
    } else {
      uint16_t i16;
      std::memcpy(&i16, f.data() + indexOffset + static_cast<int64_t>(k) * 2, 2);
      indices[k] = i16;
    }
    if (indices[k] >= in.size()) return fail("an index past its vertices");
  }

  // the cross-sections, in order along it
  std::map<int64_t, std::vector<uint32_t>> byV;
  for (uint32_t k = 0; k < in.size(); ++k) byV[std::llround(static_cast<double>(in[k].uv0[1]) * 4096.0)].push_back(k);
  struct Section {
    double v;
    Vec3 middle, across;
    float halfW;
    uint32_t bank[2];  // its vertices at the lowest and the highest u
  };
  std::vector<Section> sections;
  std::vector<uint32_t> sectionOf(in.size(), 0);
  for (const auto& [key, list] : byV) {
    Section s{static_cast<double>(key) / 4096.0, {0, 0, 0}, {0, 0, 0}, 0, {list[0], list[0]}};
    uint32_t lo = list[0], hi = list[0];
    for (uint32_t k : list) {
      s.middle = s.middle + Vec3{in[k].position[0], in[k].position[1], in[k].position[2]} * (1.0f / static_cast<float>(list.size()));
      if (in[k].uv0[0] < in[lo].uv0[0]) lo = k;
      if (in[k].uv0[0] > in[hi].uv0[0]) hi = k;
      sectionOf[k] = static_cast<uint32_t>(sections.size());
    }
    const Vec3 gap{in[hi].position[0] - in[lo].position[0], 0, in[hi].position[2] - in[lo].position[2]};
    s.halfW = 0.5f * std::sqrt(gap.x * gap.x + gap.z * gap.z);
    s.across = Level(gap);
    s.bank[0] = lo;
    s.bank[1] = hi;
    sections.push_back(s);
  }
  if (sections.size() < 2) return fail("not a ribbon: fewer than two cross-sections (vertices sharing a v)");
  // world units of the model along it per unit of v: the sections' spacing (the middle of what they give: the white
  // water's runs have gaps between them); and the runs, split where the spacing in v is more than one and three quarter
  // times its usual
  std::vector<double> perV, spacing;
  for (size_t k = 1; k < sections.size(); ++k) {
    const Vec3 d = sections[k].middle - sections[k - 1].middle;
    const double dv = sections[k].v - sections[k - 1].v;
    if (dv > 1e-9) perV.push_back(std::sqrt(d.x * d.x + d.z * d.z) / dv);
    spacing.push_back(dv);
  }
  std::nth_element(perV.begin(), perV.begin() + static_cast<std::ptrdiff_t>(perV.size() / 2), perV.end());
  const double unitsPerV = std::max(perV[perV.size() / 2], 1e-6);
  std::vector<double> sorted = spacing;
  std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
  const double usual = sorted[sorted.size() / 2];
  std::vector<size_t> runOf(sections.size(), 0);
  for (size_t k = 1; k < sections.size(); ++k) runOf[k] = runOf[k - 1] + (spacing[k - 1] > usual * 1.75 ? 1 : 0);
  std::vector<double> runLo(runOf.back() + 1, 1e30), runHi(runOf.back() + 1, -1e30);
  for (size_t k = 0; k < sections.size(); ++k) {
    runLo[runOf[k]] = std::min(runLo[runOf[k]], sections[k].v);
    runHi[runOf[k]] = std::max(runHi[runOf[k]], sections[k].v);
  }
  // downstream: from the higher end
  const float sign = sections.front().middle.y >= sections.back().middle.y ? 1.0f : -1.0f;
  auto heightAt = [&](double v) {
    if (v <= sections.front().v) return static_cast<double>(sections.front().middle.y);
    if (v >= sections.back().v) return static_cast<double>(sections.back().middle.y);
    const auto next = std::lower_bound(sections.begin(), sections.end(), v, [](const Section& s, double at) { return s.v < at; });
    const auto before = next - 1;
    const double t = (v - before->v) / std::max(next->v - before->v, 1e-9);
    return before->middle.y + (next->middle.y - before->middle.y) * t;
  };
  // its drop per unit downstream over a world unit either side, and (how steep its stretch is) over three
  auto dropOver = [&](double v, double units) {
    const double a = std::max(v - units / unitsPerV, sections.front().v), b = std::min(v + units / unitsPerV, sections.back().v);
    return b > a ? std::max(static_cast<float>(sign * (heightAt(a) - heightAt(b)) / ((b - a) * unitsPerV)), 0.0f) : 0.0f;
  };
  std::vector<float> drop(sections.size()), steep(sections.size());
  for (size_t k = 0; k < sections.size(); ++k) {
    drop[k] = dropOver(sections[k].v, 1.0);
    steep[k] = dropOver(sections[k].v, 3.0);
  }

  std::vector<Vertex> out(in.size());
  bool painted = false;  // [streamuv1] (its uv1 is neither all nought nor a copy of its uv0)
  for (const ScmVertex& s : in)
    painted = painted || ((s.uv1[0] != 0 || s.uv1[1] != 0) && (s.uv1[0] != s.uv0[0] || s.uv1[1] != s.uv0[1]));
  for (size_t k = 0; k < in.size(); ++k) {
    const size_t s = sectionOf[k];
    const Section& at = sections[s];
    // downstream, from the middles round this one
    const Section& a = sections[s > 0 ? s - 1 : s];
    const Section& b = sections[s + 1 < sections.size() ? s + 1 : s];
    Vec3 along = Level((b.middle - a.middle) * sign);
    if (along.x == 0 && along.z == 0) along = Level(Vec3{in[k].binormal[0], 0, in[k].binormal[2]} * sign);
    Vertex& v = out[k];
    std::memcpy(v.position, in[k].position, sizeof v.position);
    v.across[0] = at.across.x;
    v.across[1] = 0;
    v.across[2] = at.across.z;
    v.along[0] = along.x;
    v.along[1] = 0;
    v.along[2] = along.z;
    v.shape[0] = in[k].uv0[0];
    // [streamuv1] (visuals section 90/91) the ribbon's second uv set, where its maker painted one: x the bed's depth share
    // (0..1), y white water added (0..1); a ribbon whose uv1 is all nought or a copy of its uv0 has none (depth 1, none added)
    v.lip[1] = painted ? std::clamp(in[k].uv1[0], 0.0f, 1.0f) : 1.0f;
    v.lip[2] = painted ? std::clamp(in[k].uv1[1], 0.0f, 1.0f) : 0.0f;
    v.shape[1] = static_cast<float>(sign * at.v * unitsPerV);
    v.shape[2] = at.halfW;
    v.shape[3] = drop[s];
    // (its run's ends: the upstream one first)
    const double fromLo = (at.v - runLo[runOf[s]]) * unitsPerV, toHi = (runHi[runOf[s]] - at.v) * unitsPerV;
    v.more[0] = static_cast<float>(sign > 0 ? fromLo : toHi);
    v.more[1] = static_cast<float>(sign > 0 ? toHi : fromLo);
    v.more[2] = 0;
    v.more[3] = steep[s];
  }
  for (const Section& s : sections) ribbon.banks.push_back({s.bank[0], s.bank[1]});  // [streamjoin]
  const Section& start = sign > 0 ? sections.front() : sections.back();
  ribbon.startBank[0] = start.bank[0];
  ribbon.startBank[1] = start.bank[1];
  ribbon.startS = static_cast<float>(sign * start.v * unitsPerV);
  ribbon.startHalf = start.halfW;
  const Section& end = sign > 0 ? sections.back() : sections.front();
  ribbon.endBank[0] = end.bank[0];
  ribbon.endBank[1] = end.bank[1];
  ribbon.endS = static_cast<float>(sign * end.v * unitsPerV);
  ribbon.endHalf = end.halfW;
  ribbon.vertices = std::move(out);
  ribbon.indices = std::move(indices);
  ribbon.whiteWater = lod.stream == 2;
  ribbon.texture = ribbon.whiteWater ? lod.albedo : lod.normals;
  {  // [setonsv123] one of her baked meshes, by its file (ModelCache::AstraMeshes); her spring's water its mouth
    std::string low = lod.streamMesh;
    for (char& c : low) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    static const std::string kBaked = "/remastered-maps/setons_r/astra/env/props/stream_";
    ribbon.baked = low.compare(0, kBaked.size(), kBaked) == 0;
    ribbon.bakedMouth = ribbon.baked && low.compare(kBaked.size(), std::string::npos, "spring_water_lod0.scm") == 0;
  }
  ribbon.ok = true;
  return &ribbon;
}

bool StreamWater::Prepare(bool start) {
  const bool all = water_ && over_ && outlet_ && white_;
  auto drop = [&] {
    for (gfx::Pipeline* p : {&beside_.water, &beside_.over, &beside_.outlet, &beside_.white})
      if (*p) device_->Destroy(*p);
    beside_ = {}, besideAsked_ = false;
  };
  if (!tried_) {
    tried_ = true;
    clearBuilt_ = clear;
    std::string why;
    const Pipes made = MakePipes(clear, &why);
    water_ = made.water, over_ = made.over, outlet_ = made.outlet, white_ = made.white, v123_ = made.v123;
    if (!water_ || !over_ || !outlet_ || !white_) fprintf(stderr, "render: streams cannot be drawn as water (%s)\n", why.c_str());
    return water_ && over_ && outlet_ && white_;
  }
  if (!start) return all;
  // [lookswap] (its look changed: made beside the one drawn, taken when all of it is ready)
  if (besideAsked_ && besideClear_ != clear) drop();
  if (clear == clearBuilt_ || clear == clearRefused_) return all;
  if (!besideAsked_) {
    std::string why;
    device_->BeginBackgroundPipelines();
    beside_ = MakePipes(clear, &why);
    device_->EndBackgroundPipelines();
    besideAsked_ = true, besideClear_ = clear;
    return all;
  }
  bool made = true;
  for (gfx::Pipeline p : {beside_.water, beside_.over, beside_.outlet, beside_.white}) {
    if (p && !device_->PipelineReady(p)) return all;
    made = made && p && device_->PipelineMade(p);
  }
  if (!made) {
    fprintf(stderr, "render: the streams cannot be drawn with their look changed (--clear-stream %d): left as they are\n", clear);
    clearRefused_ = clear;
    drop();
    return all;
  }
  for (gfx::Pipeline* p : {&water_, &over_, &outlet_, &white_})
    if (*p) device_->Destroy(*p);
  water_ = beside_.water, over_ = beside_.over, outlet_ = beside_.outlet, white_ = beside_.white, v123_ = beside_.v123;
  clearBuilt_ = clear;
  beside_ = {}, besideAsked_ = false;
  return true;
}

StreamWater::Pipes StreamWater::MakePipes(int withClear, std::string* why) {
  Pipes made;
  std::string source =
      "#define SAMPLES " + std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + RayShaders() + kLightingShaderBlock + kGlintShaderBlock + kShader;
  // [setonsastra] (SETONS_R: World::astraMap); [setonsv123] her second part's sites over it, where her look and masks are read
  made.v123 = ApplySetonsAstraStream(&source, astraMap) && astraMap && astraSetons && astraSetons->on() &&
               ApplySetonsV123Stream(&source, astraSetons->look.Prefix());
  ApplyClearStream(&source, withClear);  // [clearstream] (nothing when off)
  ApplyStreamIce(&source);                // [streamice] (over whichever of those are in it)
  gfx::PipelineDesc pd;
  pd.name = "stream water";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, offsetof(Vertex, position)},
              {"TEXCOORD", 0, gfx::AttrType::Float3, offsetof(Vertex, across)},
              {"TEXCOORD", 1, gfx::AttrType::Float3, offsetof(Vertex, along)},
              {"TEXCOORD", 2, gfx::AttrType::Float4, offsetof(Vertex, shape)},
              {"TEXCOORD", 3, gfx::AttrType::Float4, offsetof(Vertex, more)},
              {"TEXCOORD", 4, gfx::AttrType::Float4, offsetof(Vertex, lip)}};  // [shore]
  pd.stride = sizeof(Vertex);
  pd.cull = gfx::Cull::Back;  // (the ribbons hold both faces: the one facing up is drawn)
  pd.depthTest = false;
  pd.depthWrite = false;
  pd.depthTarget = false;
  pd.blend = gfx::Blend::Opaque;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.alphaWrite = false;
  made.water = device_->CreatePipeline(pd, why);
  if (made.water) {
    pd.name = "stream water, joined";  // [streamjoin] (a ribbon laid over the one it meets, by its share)
    pd.blend = gfx::Blend::Premultiplied;
    made.over = device_->CreatePipeline(pd, why);
    pd.blend = gfx::Blend::Opaque;
  }
  if (made.over) {
    pd.name = "stream water, outlet";  // [stream] (the wet stone round its head: the box's faces, both sides)
    pd.pixelEntry = "SeepPS";
    pd.cull = gfx::Cull::None;
    made.outlet = device_->CreatePipeline(pd, why);
  }
  if (made.outlet) {
    pd.name = "stream water, white water";
    pd.pixelEntry = "WhitePS";
    pd.cull = gfx::Cull::Back;
    pd.blend = gfx::Blend::Premultiplied;
    made.white = device_->CreatePipeline(pd, why);
  }
  return made;
}

bool StreamWater::InView(const View& view, const std::function<bool(uint32_t)>& standing) const {
  for (const Placed& p : placed_)
    if (!p.whiteWater && (!standing || standing(p.key)) && view.BoxVisible(p.lo, p.hi)) return true;
  return false;
}

void StreamWater::Draw(const View& view, const Camera& camera, gfx::Texture behind, gfx::Texture sceneDepth, gfx::Texture heights,
                       float heightUnit, float mapWidth, float mapHeight, const std::function<bool(uint32_t)>& standing, bool whiteWater) {
  if (!whiteWater) drawn = triangles = 0;
  if (placed_.empty() || (!whiteWater && !behind) || !sceneDepth || !heights || !Prepare(false)) return;
  if (!joined_) Join();
  StreamConstants c = {};
  Vec3 right, up, back;
  camera.Axes(&right, &up, &back);
  // [shoreline] (a picture shifted by the upscaler's jitter: the line of sight its pixels truly hold)
  back = view.BackForPixels(right, up, back, std::tan(camera.fovY * 0.5f), static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1)));
  const float axes[12] = {right.x, right.y, right.z, std::tan(camera.fovY * 0.5f),
                          up.x, up.y, up.z, static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1)),
                          back.x, back.y, back.z, camera.zNear};
  std::memcpy(c.cameraRight, axes, sizeof axes);
  c.mapInfo[0] = mapWidth;
  c.mapInfo[1] = mapHeight;
  c.mapInfo[2] = heightUnit;
  c.mapInfo[3] = whiteWater ? 1.0f : 0.0f;
  c.look[0] = depth;
  c.look[1] = murk;
  c.look[2] = flow;
  c.look[3] = static_cast<float>(this->view);
  c.seaInfo[0] = seaLevel;
  c.seaInfo[1] = ice ? 1.0f : 0.0f;  // [streamice]
  if (!whiteWater) device_->SetTexture(kStreamBehindSlot, behind);
  device_->SetTexture(kStreamDepthSlot, sceneDepth);
  device_->SetTexture(kStreamHeightsSlot, heights);
  if (v123_) {  // [setonsv123]
    device_->SetTexture(kStreamAstraASlot, astraSetons->streamA);
    device_->SetTexture(kStreamAstraBSlot, astraSetons->streamB);
  }
  // (the water's pass: the outlets' wet stone first, the water over it; else the white water)
  gfx::Pipeline set;
  for (int outlets = whiteWater ? 0 : 1; outlets >= 0; --outlets) {
    for (const Placed& p : placed_) {
      if (p.whiteWater != whiteWater || p.outlet != (outlets == 1) || (standing && !standing(p.key)) || !view.BoxVisible(p.lo, p.hi)) continue;
      // [streamjoin] (the ribbons it meets that still stand)
      bool laidOver = false;
      c.joinOwn[0] = joins ? p.endCloses : 1.0f;
      for (size_t j = 0; j < 2; ++j) {
        float *info = c.joinInfo[j], *box = c.joinBox[j];
        info[0] = info[1] = 0;
        if (!joins || j >= p.meets.size()) continue;
        const Meets& meets = p.meets[j];
        const Placed& other = placed_[meets.other];
        if (standing && !standing(other.key)) continue;
        info[0] = static_cast<float>(meets.count);
        info[1] = meets.over ? 1.0f : 0.0f;
        info[2] = other.endCloses;
        laidOver = laidOver || meets.over;
        box[0] = box[1] = 1e30f;
        box[2] = box[3] = -1e30f;
        for (size_t k = 0; k < meets.count; ++k) {
          const Across& s = other.sections[meets.first + k];
          const float at[4] = {s.x, s.z, s.halfW, s.downstream}, more[4] = {s.fromStart, s.toEnd, s.acrossX, s.acrossZ}, bed[4] = {s.depthShare, s.y, 0, 0};
          std::memcpy(c.joinAt[j * kJoinSections + k], at, sizeof at);
          std::memcpy(c.joinMore[j * kJoinSections + k], more, sizeof more);
          std::memcpy(c.joinBed[j * kJoinSections + k], bed, sizeof bed);
          const float reach = s.halfW + 0.5f;
          box[0] = std::min(box[0], s.x - reach);
          box[1] = std::min(box[1], s.z - reach);
          box[2] = std::max(box[2], s.x + reach);
          box[3] = std::max(box[3], s.z + reach);
        }
      }
      const gfx::Pipeline wanted = whiteWater ? white_ : outlets ? outlet_ : laidOver ? over_ : water_;
      if (set.id != wanted.id) {
        device_->SetPipeline(wanted);
        device_->SetConstants(0, &view.constants, sizeof view.constants);
        set = wanted;
      }
      for (int r = 0; r < 3; ++r) {
        float* row = r == 0 ? c.row0 : r == 1 ? c.row1 : c.row2;
        for (int k = 0; k < 4; ++k) row[k] = p.world.m[r][k];
      }
      device_->SetConstants(1, &c, sizeof c);
      device_->SetTexture(whiteWater ? kStreamFoamSlot : kStreamRipplesSlot, p.texture);
      device_->SetVertexBuffer(p.vertices);
      device_->SetIndexBuffer(p.indices);
      device_->DrawIndexed(p.indexCount);
      ++drawn;
      triangles += static_cast<int>(p.indexCount / 6);  // (both faces are listed; the one facing up is drawn)
    }
  }
  for (int slot : {kStreamBehindSlot, kStreamDepthSlot, kStreamHeightsSlot, kStreamRipplesSlot, kStreamFoamSlot}) device_->SetTexture(slot, {});
  if (v123_)  // [setonsv123]
    for (int slot : {kStreamAstraASlot, kStreamAstraBSlot}) device_->SetTexture(slot, {});
}

}  // namespace render
