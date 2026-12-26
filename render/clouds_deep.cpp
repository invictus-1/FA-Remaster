#include "clouds_deep.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kFineSize = 128;                    // the outer parts' noise, cells across
constexpr int kLightAcross = 256, kLightUp = 24;  // the light volume's cells
constexpr float kLightCell = 36;                  // a cell's width, world units (9,216 across)
constexpr int kLightTurns = 16;                   // a cell's light is made anew every so many frames

// The outer parts' noise, once: r, g the creases between billows (low on a puff, high between puffs) in cells an eighth to a
// 32nd of the cube and finer, b, a the same two sizes of drawn-out wisps (a ridge noise, its places pushed about by another).
// Put after the clouds' own noise shader (clouds.cpp: Worley, Perlin, tiling).
const char kFineShader[] = R"hlsl(
float Ridge(float3 p, int period) { return 1 - abs(Perlin(p, period) * 2 - 1); }
[numthreads(4, 4, 4)] void Fine(uint3 id : SV_DispatchThreadID) {
  float3 p = (id + 0.5) / noiseSize.x;
  float w4 = Worley(p * 4, 4), w8 = Worley(p * 8, 8), w16 = Worley(p * 16, 16), w32 = Worley(p * 32, 32);
  float3 push = float3(Perlin(p * 4 + 0.31, 4), Perlin(p * 4 + 1.73, 4), Perlin(p * 4 + 2.57, 4)) - 0.5;
  float3 q = p + push * 0.22;
  float r4 = Ridge(q * 4, 4), r8 = Ridge(q * 8, 8), r16 = Ridge(q * 16, 16), r32 = Ridge(q * 32, 32);
  float2 crease = 1 - float2(w4 * 0.6 + w8 * 0.4, w16 * 0.6 + w32 * 0.4);
  float2 wisp = 1 - float2(r4 * 0.55 + r8 * 0.45, r16 * 0.55 + r32 * 0.45);
  noiseOut[id] = float4(saturate((crease - 0.22) / 0.56), saturate(wisp / 0.62));
}
)hlsl";

// Put after the clouds' own shader (clouds.cpp, with RING): the coverage, Cloud and what they read are theirs.
const char kDeepShader[] = R"hlsl(
cbuffer DeepClouds : register(b2) {
  float4 deepNoise;   // x, y 1 / the two sizes the outer parts are eaten at; z how deep; w how fast a cloud gets dense inward
  float4 deepLook;    // x light taken per unit of full cloud; y the most steps; z the falling light's share; w the sky's
  float4 deepMore;    // x the high thin cloud; y 1 / how far off a third of a cloud is left; z the frame's number; w how much of the frame before is kept
  float4 deepSize;    // xy the picture's size; z how many of its pixels the march takes one of (across); w width / height
  float4 deepPixel;   // xy which of them this frame; z the camera's near distance; w 1: the eye near, in or above the layer
  float4 deepLast;    // xyz the eye the frame before; w how far the outlines are bent, world units
  float4 deepThin;    // x eaten everywhere, y the density kept; z, w the same round the view's middle
  float4 deepPart;    // x, y where that is whole and gone (half heights off the middle); z clouds nearer than this fade; w how much a cloud narrows upward
  int4 lightFrom;     // xy the light volume's first cell (whole cells of the world); zw the frame's before
  float4 lightNow;    // x a cell's width; y which cells are made this frame (of kLightTurns); z 1: all of them; w kLightTurns
  float4 deepLeft;    // the eye coming up to the layer: x how much of the whole picture is left (a storm's), y how far up, 0..1; [cloudsmear] z 1: its history in a zoom as below
};
static const float3 kLightCells = float3(256, 24, 256);
Texture3D fineNoise : register(t5);
Texture3D<float2> lightIn : register(t6);
RWTexture3D<float2> lightOut : register(u4);
RWTexture2D<float4> rawOut : register(u5);
RWTexture2D<float> rawAtOut : register(u6);
RWTexture2D<float4> deepOut : register(u7);
RWTexture2D<float> deepAtOut : register(u8);
Texture2D rawIn : register(t7);
Texture2D<float> rawAtIn : register(t8);
Texture2D lastIn : register(t9);
Texture2D<float> lastAtIn : register(t10);

float LayerUnder() { return deepPixel.w > 0.5 ? cloudRight.w : max(cloudRight.w, cameraPosition.y + 40); }

// The coverage is made of a noise on a square grid: its outlines have corners. Every place is looked up a little aside,
// by a field of rounder shapes that drifts with the clouds: heaps in place of boxes.
float2 Bent(float3 p) {
  float3 q = float3(p.x + skyClouds.y, p.y * 0.6 + skyClouds.w * 40, p.z + skyClouds.z);
  float4 a = fineNoise.SampleLevel(samplerLinear, q / 620, 0), b = fineNoise.SampleLevel(samplerLinear, q.zyx / 1430 + 0.37, 0);
  return (float2(a.r + b.b, a.b + b.r) - 1) * deepLast.w * (1 - 0.7 * cloudLight.w);
}
// The cloud's body at a place (`aside`: Bent there): what lies thick heaps up high, its edges stay low.
float DeepBody(float3 p, float h, float2 aside) {
  float c = Cloud(p + float3(aside.x, 0, aside.y), h, false);
  // (a storm's underside hangs in lobes, some lower than others)
  [branch] if (cloudLight.w > 0.01 && h < 0.5) {
    float4 lobes = fineNoise.SampleLevel(samplerLinear, float3(p.x + skyClouds.y + aside.x * 2.5, 170, (p.z + skyClouds.z) * 0.7 + aside.y * 2.5) / 1300, 0);
    float2 wide = shapeNoise.SampleLevel(samplerLinear, float3((p.xz + skyClouds.yz) / 5200, 0.4).xzy, 0).gb;  // (deep in some reaches, all but flat in others)
    float base = cloudLight.w * (0.02 + (0.34 * lobes.r + 0.1 * lobes.g) * lobes.r * smoothstep(0.25, 0.75, wide.x));
    c *= smoothstep(base * 0.75, base + 0.03, h);
  }
  return max(c - h * sqrt(h) * deepPart.w * (1 - cloudLight.w), 0);
}
// The cloud without its outer parts' detail, 0..1, dense inward: for the way to the light.
float DeepSoft(float3 p, float h, float2 aside) { return saturate(DeepBody(p, h, aside) * 1.9 * 1.5 - 0.35); }

// [deepclouds] The cloud at a place as it is seen: `body` what Cloud says there; `wide` how much of the world a pixel sees.
float DeepCloud(float3 p, float h, float body, float wide) {
  float edge = saturate(body * 1.9);
  float3 wind = float3(skyClouds.y, skyClouds.w * 40, skyClouds.z) * 1.3;
  float4 a = fineNoise.SampleLevel(samplerLinear, (p + wind) * deepNoise.x, 0);
  float under = saturate(h * 3.5);  // (wisps underneath, billows above)
  float big = lerp(a.b, a.r, under), n;
  float close = saturate(1.5 - wide * 1.5);  // (too fine for the pixel farther off: its mean)
  [branch] if (close > 0) {
    float4 b = fineNoise.SampleLevel(samplerLinear, (p + wind * 1.2 + a.rgb * 6) * deepNoise.y, 0);
    float fine = lerp(b.b * 0.5 + b.a * 0.5, b.r * 0.6 + b.g * 0.4, under);
    n = big * 0.66 + lerp(0.5, fine, close) * 0.34;
  } else {
    n = big * 0.66 + 0.17;
  }
  float bite = n * deepNoise.z * (1 - 0.45 * cloudLight.w);
  float d = saturate((edge - bite) / max(1 - bite, 0.05));
  return saturate(d * deepNoise.w) * lerp(0.7, 1.15, h);
}

// --- the light volume: x how much cloud lies toward the falling light, y how much straight up (world units of full cloud).
// Its cells lie still on the world and wrap round: a cell that comes in on one side takes the place of one gone on the other.
[numthreads(8, 4, 8)] void LightVolume(uint3 id : SV_DispatchThreadID) {
  if (any(id >= uint3(kLightCells))) return;
  int2 slot = int2(id.xz), n = int2(kLightCells.xz);
  int2 cell = lightFrom.xy + (((slot - lightFrom.xy) % n) + n) % n;
  bool fresh = any(cell < lightFrom.zw) || any(cell >= lightFrom.zw + n);
  // (whose turn it is: spread over the cells, so that no edge of a turn shows)
  uint turn = (id.x * 5 + id.z * 3 + id.y) % uint(lightNow.w);
  if (lightNow.z < 0.5 && !fresh && turn != uint(lightNow.y)) return;
  float bottom = LayerUnder(), thick = cloudUp.w;
  float h = (id.y + 0.5) / kLightCells.y;
  float3 p = float3((cell.x + 0.5) * lightNow.x, bottom + h * thick, (cell.y + 0.5) * lightNow.x);
  float3 body = skyMoon.w > 0.5 ? skyMoon.xyz : skyBody.xyz;
  float way = min((1 - h) * thick / max(body.y, 0.06), thick * 6);
  float toward = 0, up = 0, at = 0;
  const int kWay = 8;
  for (int k = 0; k < kWay; ++k) {  // (each step longer than the last)
    float span = way * (2.0 * k + 1) / (kWay * kWay);
    float3 q = p + body * (at + span * 0.5);
    toward += DeepSoft(q, saturate((q.y - bottom) / thick), Bent(q)) * span;
    at += span;
  }
  float rise = (1 - h) * thick / 4;
  for (int j = 0; j < 4; ++j) {
    float3 q = p + float3(0, rise * (j + 0.5), 0);
    up += DeepSoft(q, saturate((q.y - bottom) / thick), Bent(q)) * rise;
  }
  lightOut[id] = float2(toward, up);
}
// (`aside`: read a little beside the place, another way each frame, so that the volume's cells do not show)
float2 LightAt(float3 p, float bottom, float thick, float3 aside) {
  p += aside;
  float h = saturate((p.y - bottom) / thick);
  float2 off = abs(p.xz / lightNow.x - (lightFrom.xy + kLightCells.xz * 0.5)) / (kLightCells.xz * 0.5);
  float2 kept = lightIn.SampleLevel(samplerLinear, float3(p.x / (lightNow.x * kLightCells.x), clamp(h, 0.5 / kLightCells.y, 1 - 0.5 / kLightCells.y), p.z / (lightNow.x * kLightCells.z)), 0);
  float inside = saturate((0.97 - max(off.x, off.y)) * 12);
  return lerp((1 - h) * thick * float2(0.13, 0.2), kept, inside);  // (past its edge: some cloud over it)
}

// The high thin cloud: streaks along the wind some thousands of units long, 0..1 at a place of its height.
float Cirrus(float2 xz) {
  float2 x = xz + skyClouds.yz * 2;
  float2 w = float2(dot(x, float2(0.86, 0.51)), dot(x, float2(-0.51, 0.86)));
  float2 push = shapeNoise.SampleLevel(samplerLinear, float3(w * 0.00007, 0.3), 0).gb - 0.5;
  w += push * 900;
  float mass = shapeNoise.SampleLevel(samplerLinear, float3(w.x * 0.00005, 0.61, w.y * 0.00011), 0).r;
  float streak = fineNoise.SampleLevel(samplerLinear, float3(w.x * 0.00016, 0.2, w.y * 0.00075), 0).b;
  float thread = fineNoise.SampleLevel(samplerLinear, float3(w.x * 0.0006, 0.7, w.y * 0.0034), 0).a;
  float d = saturate(mass * 1.5 - 0.35) * saturate(1.05 - streak * 0.9 - thread * 0.4);
  return d * d;
}

float3 RayOf(float2 pixel) {
  float2 uv = (pixel + 0.5) / deepSize.xy;
  return normalize(cloudAhead.xyz + cloudRight.xyz * (uv.x * 2 - 1) + cloudUp.xyz * (1 - uv.y * 2));
}

// How far what was drawn lies along a ray (the sky: no end)
float SceneAlong(int2 pixel, float3 d) {
  uint w, h;
#ifdef MSAA
  uint samples;
  sceneDepth.GetDimensions(w, h, samples);
#else
  sceneDepth.GetDimensions(w, h);
#endif
  float z = DepthAt(clamp(pixel, 0, int2(w, h) - 1));
  return z > 0 ? deepPixel.z / z / max(dot(d, cloudAhead.xyz), 1e-4) : 1e9;
}

[numthreads(8, 8, 1)] void DeepMarch(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  rawOut.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  float2 pixel = min(float2(id.xy) * deepSize.z + deepPixel.xy, deepSize.xy - 1);
  float3 d = RayOf(pixel);
  float sceneAt = SceneAlong(int2(pixel), d);
  float bottom = LayerUnder(), thick = cloudUp.w, top = bottom + thick;
  float t0 = 0, t1 = -1;
  [flatten] if (abs(d.y) > 1e-5) {
    float a = (bottom - cameraPosition.y) / d.y, b = (top - cameraPosition.y) / d.y;
    t0 = max(min(a, b), 0);
    t1 = max(a, b);
  } else if (cameraPosition.y > bottom && cameraPosition.y < top) {
    t1 = 8000;
  }
  const float wide = 1 / (16000 * cloudSize.z);  // [cloudwide] (a layer lifted higher over a large map reaches as much further)
  const float kFar = (deepPixel.w > 0.5 ? 20000 : 8000) * wide;  // (zoomed out over a large map the layer lies further off than that)
  t1 = min(min(t1, kFar), sceneAt);
  if (sceneAt < 1e8 && t1 <= t0) {  // (what was drawn covers them)
    rawOut[id.xy] = float4(0, 0, 0, 1);
    rawAtOut[id.xy] = -1;
    return;
  }
  float3 body = skyMoon.w > 0.5 ? skyMoon.xyz : skyBody.xyz;
  float c = dot(d, body);
  float3 light = 0;
  float through = 1, tSum = 0, tWeight = 0;
  [branch] if (t1 > t0 && deepLeft.x > 0) {
    float2 view = float2((pixel.x + 0.5) / deepSize.x * 2 - 1, 1 - (pixel.y + 0.5) / deepSize.y * 2);
    float middle = 1 - smoothstep(deepPart.x, deepPart.y, length(view * float2(deepSize.w, 1)));
    float erode = 1 - (1 - deepThin.x) * (1 - deepThin.z * middle), kept = deepThin.y * lerp(1, deepThin.w, middle);
    // (the falling light by how often it was scattered: each time weaker, deeper, and less straight on)
    float phases[4];
    float g = 0.78;
    for (int m = 0; m < 4; ++m, g *= 0.52) phases[m] = lerp(Phase(c, -0.25 * g), Phase(c, g), 0.72);
    float3 around = skyZenith.rgb * 0.8 + skyHorizon.rgb * 0.4;
    float3 below = cloudLight.rgb * (max(body.y, 0) * 0.11) * float3(1.0, 1.0, 0.86) + skyHorizon.rgb * 0.05;  // (what the ground throws up)
    const bool flashing = boltLight.r + boltLight.g + boltLight.b > 0;
    const float perPixel = 2 * length(cloudUp.xyz) / deepSize.y;
    const int most = int(deepLook.y);
    // (toward the horizon the way is long: no step so short that the steps would not reach its end)
    float least = (t1 - t0) / most * 1.15;
    float noise = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))) + deepMore.z * 0.61803399);
    float longStep = max(max(11 * (thick / 140), t0 * 0.011), least);
    float t = t0 + longStep * noise;
    float3 beside = (frac(noise * float3(1, 7.13, 13.7) + float3(0, 0.37, 0.71)) - 0.5) * float3(lightNow.x, thick / kLightCells.y, lightNow.x);
    bool in_ = false;
    float gone = 0;  // (how far through nothing since the last of it)
    for (int k = 0; k < most && t < t1 && through > 0.015; ++k) {
      float3 p = cameraPosition + d * t;
      float h = saturate((p.y - bottom) / thick);
      float2 aside = Bent(p);
      float bodyHere = DeepBody(p, h, aside);
      longStep = max(max(11 * (thick / 140), t * 0.011), least);
      float shortStep = max(max(3.2 * sqrt(thick / 140), t * 0.0038), least * 0.6);
      if (!in_) {
        if (bodyHere <= 0.01) {
          t += longStep;
          continue;
        }
        in_ = true;  // (back to where the long step may have gone in)
        gone = 0;
        t = max(t - longStep + shortStep * noise, t0 + shortStep * noise);
        continue;
      }
      float cloud = bodyHere > 0.01 ? DeepCloud(p, h, bodyHere, perPixel * t) : 0;
      if (deepPixel.w > 0.5) cloud = saturate((cloud - erode * 0.6) / max(1 - erode * 0.6, 0.05)) * kept * smoothstep(0, deepPart.z, t);
      if (bodyHere <= 0.01) {
        gone += shortStep;
        if (gone > longStep * 1.15) in_ = false;
      } else {
        gone = 0;
      }
      if (cloud > 0.004 * min(kept, 1)) {
        // toward the light: the first 45 units walked, the rest from the light volume
        float toward = 0, at = 0;
        for (int j = 0; j < 4; ++j) {
          float span = 3 * exp2(j);
          float3 q = p + body * (at + span * 0.5);
          toward += DeepSoft(q, saturate((q.y - bottom) / thick), aside) * span;
          at += span;
        }
        float3 far = p + body * at;
        float2 rest = far.y < top && far.y > bottom ? LightAt(far, bottom, thick, beside) : 0;
        float upward = LightAt(p, bottom, thick, beside).y;
        float tau = (toward * (0.6 + 0.4 * cloud) + rest.x) * deepLook.x * kept;
        float lit = 0, strong = 1, deep = 1;
        for (int m = 0; m < 4; ++m, strong *= 0.56, deep *= 0.32) lit += strong * phases[m] * exp(-tau * deep);
        float overhead = exp(-upward * deepLook.x * kept * lerp(0.22, 0.08, cloudLight.w));
        float3 scattered = cloudLight.rgb * (lit * 0.62 * deepLook.z) + around * ((0.1 + 0.62 * overhead) * deepLook.w) +
                           below * ((1 - h) * (1 - h));
        if (flashing) {
          float off = length(p - cloudBolt.xyz) / cloudBolt.w;
          scattered += boltLight.rgb * (exp(-off * 1.5) / (1 + off * off));
        }
        float here = exp(-cloud * deepLook.x * shortStep);
        float took = through * (1 - here);
        light += scattered * took;
        tSum += t * took;
        tWeight += took;
        through *= here;
      }
      t += shortStep;
    }
    if (through <= 0.015) through = 0;
  }
  float at = tWeight > 1e-4 ? tSum / tWeight : 0;
  // far off they go over into the sky behind them (its light is the air's on the way), and out where the coverage ends
  if (at > 0) {
    float left = exp(-at * deepMore.y / wide) * (1 - smoothstep(6000, 7800, at / wide));
    if (deepPixel.w > 0.5) left = lerp(left, 1, saturate(-d.y * 12));  // (looking down on them they do not end)
    left *= lerp(smoothstep(0.012, 0.06, d.y), 1, deepLeft.y) * deepLeft.x;
    if (deepPixel.w > 0.5 && weather.z > 0 && d.y < 0) light = lerp(light, AirColor() * (1 - through), min(1 - exp(-at * weather.z), weather.w));
    light *= left;
    through = lerp(1, through, left);
  }
  // the high thin cloud behind them, over the eye
  [branch] if (deepMore.x > 0 && d.y > 0.03 && sceneAt > 1e8 && through > 0.02) {
    float far = max(1500 + top - cameraPosition.y, 600) / d.y;
    if (far < 40000) {
      float thin = Cirrus(cameraPosition.xz + d.xz * far) * deepMore.x * smoothstep(0.03, 0.2, d.y);
      thin = 1 - exp(-thin * 1.1 / max(d.y, 0.25));
      float forward = lerp(Phase(c, 0), Phase(c, 0.7), 0.6);
      float3 its = cloudLight.rgb * (0.55 * min(forward, 6)) + (skyZenith.rgb + skyHorizon.rgb) * 0.25;
      light += its * (thin * through);
      through *= 1 - thin;
    }
  }
  rawOut[id.xy] = float4(light, through);
  rawAtOut[id.xy] = at;  // (0: nothing there, the sky; -1: covered)
}

// The picture at its own size: this frame's marched pixels round each place, laid into what the same clouds showed before.
[numthreads(8, 8, 1)] void DeepGather(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= uint2(deepSize.xy))) return;
  float3 d = RayOf(id.xy);
  float2 rawSize;
  rawIn.GetDimensions(rawSize.x, rawSize.y);
  float2 place = (float2(id.xy) - deepPixel.xy) / deepSize.z;  // (in marched pixels)
  int2 middle = int2(round(place));
  float own = SceneAlong(int2(id.xy), d);  // (how far what stands at this pixel is: clouds behind it are not laid over it)
  float4 sum = 0, low = 1e9, high = -1e9;
  float weight = 0, atSum = 0, atWeight = 0, nearest = 1e9;
  const float close = min(2 / deepSize.z, 1);  // (1 at half the size; with fewer marched pixels each one reaches further)
  // (a hole in a tree's crown may have only covered pixels marched round it: then once more, further out)
  [loop] for (int wide = 1; wide <= 3 && weight <= 1e-5 && (wide == 1 || own > 1e8); ++wide)
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      int2 r = clamp(middle + int2(x, y) * wide, 0, int2(rawSize) - 1);
      float at = rawAtIn.Load(int3(r, 0));
      if (at < 0 || at > own) continue;
      float4 v = rawIn.Load(int3(r, 0));
      float2 off = (float2(r) - place) * deepSize.z / wide;
      float far2 = dot(off, off), w = exp(-far2 * (0.55 * close));
      sum += v * w;
      weight += w;
      low = min(low, v);
      high = max(high, v);
      nearest = min(nearest, far2 * close);
      if (at > 0) atSum += at * w, atWeight += w;
    }
  float bottom = LayerUnder();
  if (weight <= 1e-5) {  // (covered; or the sky with nothing marched near: what it showed last)
    bool sky = own > 1e8 && deepMore.w > 0 && lastAtIn.Load(int3(id.xy, 0)) >= 0;
    deepOut[id.xy] = sky ? lastIn.Load(int3(id.xy, 0)) : float4(0, 0, 0, 1);
    deepAtOut[id.xy] = sky ? lastAtIn.Load(int3(id.xy, 0)) : -1;
    return;
  }
  float4 now = sum / weight;
  float at = atWeight > 1e-5 ? atSum / atWeight : 0;
  float4 result = now;
  [branch] if (deepMore.w > 0) {
    // [cloudsmear] While the eye moves near, in or above the layer (nothing of this where it stands: the same picture then):
    // a place with no cloud now is looked up where the layer's middle lay, not by its direction alone. By the direction the
    // clouds that had just left it in a zoom stood still on the screen there, and were kept: long smears behind each cloud.
    // And what is kept outside what the pixels round about show now is measured by the eye's exposure: 0.004 of light is
    // nothing by day, but as bright as a faint cloud by night.
    float from = at, slackLight = 0.004;
    float eyeWent = length(cameraPosition - deepLast.xyz);
    [branch] if (deepLeft.z > 0.5 && deepPixel.w > 0.5 && eyeWent > 0) {
      if (from <= 0 && abs(d.y) > 1e-4) from = max((bottom + cloudUp.w * 0.5 - cameraPosition.y) / d.y, 0);
      if (from > 0) slackLight = lerp(0.004, 0.001 / max(modern.z, 0.25), saturate(eyeWent / from * 200));
    }
    float4 clip = from > 0 ? mul(lastViewProj, float4(cameraPosition + d * from, 1)) : mul(lastViewProj, float4(d, 0));
    if (clip.w > 1e-4) {
      float2 uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
      int2 lastPixel = int2(uv * deepSize.xy);
      if (all(uv >= 0) && all(uv < 1) && lastAtIn.Load(int3(lastPixel, 0)) >= 0) {
        float4 last = lastIn.SampleLevel(samplerLinearClamp, uv, 0);
        float4 slack = (high - low) * 0.3 + float4(slackLight.xxx, 0.004);
        last = clamp(last, low - slack, high + slack);  // (what no pixel round about shows now is not kept)
        float moved = from > 0 ? eyeWent / from : 0;
        float take = saturate((1 - deepMore.w) * 2.4 * exp(-nearest * 0.9) + (1 - deepMore.w) * 0.2 + moved * 6);
        result = lerp(last, now, take);
      }
    }
  }
  if (!all(isfinite(result))) result = float4(0, 0, 0, 1);
  deepOut[id.xy] = result;
  deepAtOut[id.xy] = at;
}
)hlsl";

struct Numbers {
  float noise[4], look[4], more[4], size[4], pixel[4], last[4], thin[4], part[4];
  int32_t lightFrom[4];
  float lightNow[4];
  float left[4];
};

}  // namespace

DeepClouds::~DeepClouds() {
  for (gfx::Texture t : {fine_, light_, raw_, rawAt_, out_[0], out_[1], outAt_[0], outAt_[1]})
    if (t) device_->Destroy(t);
  for (gfx::Pipeline p : {noiseMake_, lightMake_, march_, gather_})
    if (p) device_->Destroy(p);
}

bool DeepClouds::Make(const std::string& noiseSource, const std::string& cloudsSource) {
  if (tried_) return static_cast<bool>(gather_);
  tried_ = true;
  std::string error;
  auto make = [&](const char* name, const std::string& source, const char* entry) {
    gfx::ComputeDesc cd;
    cd.name = name;
    cd.source = source;
    cd.entry = entry;
    return device_->CreateCompute(cd, &error);
  };
  const std::string deep = cloudsSource + kDeepShader;
  noiseMake_ = make("deep clouds: the outer parts' noise", noiseSource + kFineShader, "Fine");
  if (noiseMake_) lightMake_ = make("deep clouds: the light in them", deep, "LightVolume");
  if (lightMake_) march_ = make("deep clouds: marched", deep, "DeepMarch");
  if (march_) gather_ = make("deep clouds: gathered over the frames", deep, "DeepGather");
  if (!gather_) fprintf(stderr, "render: deep clouds cannot be drawn (%s)\n", error.c_str());
  return static_cast<bool>(gather_);
}

bool DeepClouds::Size(int width, int height) {
  const int by = std::clamp(shrink, 1, 4);
  if (width == width_ && height == height_ && by == by_ && raw_ && rawAt_ && out_[0] && out_[1] && outAt_[0] && outAt_[1]) return true;
  for (gfx::Texture* t : {&raw_, &rawAt_, &out_[0], &out_[1], &outAt_[0], &outAt_[1]}) {
    if (*t) device_->Destroy(*t);
    *t = {};
  }
  gfx::TargetDesc td;
  td.storage = true;
  td.width = std::max(1, (width + by - 1) / by);
  td.height = std::max(1, (height + by - 1) / by);
  td.format = gfx::Format::RGBA16F;
  raw_ = device_->CreateTarget(td);
  td.format = gfx::Format::R16F;
  rawAt_ = device_->CreateTarget(td);
  td.width = width;
  td.height = height;
  for (int i = 0; i < 2; ++i) {
    td.format = gfx::Format::RGBA16F;
    out_[i] = device_->CreateTarget(td);
    td.format = gfx::Format::R16F;
    outAt_[i] = device_->CreateTarget(td);
  }
  width_ = width;
  height_ = height;
  by_ = by;
  haveLast_ = false;
  return raw_ && rawAt_ && out_[0] && out_[1] && outAt_[0] && outAt_[1];
}

bool DeepClouds::Build(const View& view, const Camera& camera, const Frame& f) {
  if (!gather_ || !Size(view.width, view.height)) return false;
  gfx::TargetDesc td;
  td.storage = true;
  if (!fine_) {
    td.width = td.height = td.depth = kFineSize;
    td.format = gfx::Format::RGBA8;
    fine_ = device_->CreateTarget(td);
    noiseMade_ = false;
  }
  if (!light_) {
    td.width = td.depth = kLightAcross;
    td.height = kLightUp;
    td.format = gfx::Format::RG16F;
    light_ = device_->CreateTarget(td);
    haveLight_ = false;
  }
  if (!fine_ || !light_) return false;
  if (!noiseMade_) {
    const float size[4] = {static_cast<float>(kFineSize), 0, 0, 0};
    device_->SetPipeline(noiseMake_);
    device_->SetConstants(1, size, sizeof size);
    device_->SetStorage(0, fine_);
    device_->Dispatch(kFineSize / 4, kFineSize / 4, kFineSize / 4);
    device_->SetStorage(0, {});
    noiseMade_ = true;
  }
  const Vec3 eye = camera.Eye();
  Numbers n = {};
  const float noise[4] = {1 / std::max(big, 1.0f), 1 / std::max(small, 1.0f), std::clamp(eat, 0.0f, 0.95f), std::max(crisp, 0.1f)};
  // (a storm's layer is many times as thick: as much light through it as the clouds' own density gives a storm)
  const float look[4] = {sigma * (1 - 0.6f * std::clamp(f.storm, 0.0f, 1.0f)), static_cast<float>(std::clamp(steps, 16, 512)), sun, sky};
  const float more[4] = {cirrus * std::clamp(1 - f.storm, 0.0f, 1.0f) * std::clamp(0.35f + f.cover01, 0.0f, 1.0f), 1 / std::max(haze, 1.0f),
                         static_cast<float>(f.frame % 1024), haveLast_ ? f.keep : 0.0f};
  const float size[4] = {static_cast<float>(width_), static_cast<float>(height_), static_cast<float>(by_), static_cast<float>(width_) / static_cast<float>(std::max(height_, 1))};
  // which of a square's pixels this frame marches: far from the last few each time
  static constexpr int kPixel[4][2] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
  static constexpr int kPixel3[9][2] = {{1, 1}, {2, 0}, {0, 2}, {0, 0}, {2, 2}, {1, 0}, {1, 2}, {2, 1}, {0, 1}};
  static constexpr int kPixel4[16][2] = {{0, 0}, {2, 2}, {2, 0}, {0, 2}, {1, 1}, {3, 3}, {3, 1}, {1, 3}, {1, 0}, {3, 2}, {3, 0}, {1, 2}, {0, 1}, {2, 3}, {2, 1}, {0, 3}};
  const int* at = by_ == 4 ? kPixel4[f.frame % 16] : by_ == 3 ? kPixel3[f.frame % 9] : kPixel[by_ > 1 ? f.frame % 4 : 0];
  const float pixel[4] = {static_cast<float>(at[0]), static_cast<float>(at[1]), camera.zNear, f.zoomed ? 1.0f : 0.0f};
  const float last[4] = {f.lastEye.x, f.lastEye.y, f.lastEye.z, bend};
  const float thin[4] = {f.erode, f.keepDensity, f.partErode, f.partKeep};
  const float part[4] = {f.partFrom, std::max(f.partTo, f.partFrom + 0.01f), std::max(f.near, 0.01f), dome};
  std::memcpy(n.noise, noise, sizeof noise);
  std::memcpy(n.look, look, sizeof look);
  std::memcpy(n.more, more, sizeof more);
  std::memcpy(n.size, size, sizeof size);
  std::memcpy(n.pixel, pixel, sizeof pixel);
  std::memcpy(n.last, last, sizeof last);
  std::memcpy(n.thin, thin, sizeof thin);
  std::memcpy(n.part, part, sizeof part);
  n.left[0] = f.left, n.left[1] = f.up, n.left[2] = f.steadyZoom ? 1.0f : 0.0f;  // [cloudsmear]
  const int from[2] = {static_cast<int>(std::floor(f.at[0] / kLightCell)) - kLightAcross / 2, static_cast<int>(std::floor(f.at[1] / kLightCell)) - kLightAcross / 2};
  // (all of it anew when there is none yet, at a cut, and when the layer itself moved: a rising eye lifts it without the zoom)
  const float under = f.zoomed ? f.base : std::max(f.base, eye.y + 40);
  // ([review] and when its light comes from elsewhere at once: a photo of another hour, and the window after it)
  const float* body = view.constants.skyMoon[3] > 0.5f ? view.constants.skyMoon : view.constants.skyBody;
  const bool turned = body[0] * lightFor_[0] + body[1] * lightFor_[1] + body[2] * lightFor_[2] < 0.9995f;
  std::copy(body, body + 3, lightFor_);
  const bool whole = !haveLight_ || f.frame - lightAt_ > 240 || f.restart || turned || std::fabs(under - lightLayer_[0]) > f.thick * 0.04f || std::fabs(f.thick - lightLayer_[1]) > f.thick * 0.04f;
  if (whole) lightFrom_[0] = from[0], lightFrom_[1] = from[1], lightLayer_[0] = under, lightLayer_[1] = f.thick;
  n.lightFrom[0] = from[0], n.lightFrom[1] = from[1], n.lightFrom[2] = lightFrom_[0], n.lightFrom[3] = lightFrom_[1];
  n.lightNow[0] = kLightCell;
  n.lightNow[1] = static_cast<float>(f.frame % kLightTurns);
  n.lightNow[2] = whole ? 1.0f : 0.0f;
  n.lightNow[3] = static_cast<float>(kLightTurns);
  lightFrom_[0] = from[0], lightFrom_[1] = from[1];
  haveLight_ = true;
  lightAt_ = f.frame;

  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, f.clouds, f.cloudsSize);
  device_->SetConstants(2, &n, sizeof n);
  device_->SetTexture(0, f.shape);
  device_->SetTexture(1, f.detail);
  device_->SetTexture(3, f.depth);
  device_->SetTexture(4, f.cover);
  device_->SetTexture(5, fine_);
  device_->SetPipeline(lightMake_);
  device_->SetStorage(4, light_);
  device_->Dispatch(kLightAcross / 8, kLightUp / 4, kLightAcross / 8);
  device_->SetStorage(4, {});
  device_->SetPipeline(march_);
  device_->SetTexture(6, light_);
  device_->SetStorage(5, raw_);
  device_->SetStorage(6, rawAt_);
  const int w = (width_ + by_ - 1) / by_, h = (height_ + by_ - 1) / by_;
  device_->Dispatch(static_cast<uint32_t>((w + 7) / 8), static_cast<uint32_t>((h + 7) / 8));
  device_->SetStorage(5, {});
  device_->SetStorage(6, {});
  const int before = now_;
  now_ = 1 - now_;
  device_->SetPipeline(gather_);
  device_->SetTexture(7, raw_);
  device_->SetTexture(8, rawAt_);
  device_->SetTexture(9, out_[before]);
  device_->SetTexture(10, outAt_[before]);
  device_->SetStorage(7, out_[now_]);
  device_->SetStorage(8, outAt_[now_]);
  device_->Dispatch(static_cast<uint32_t>((width_ + 7) / 8), static_cast<uint32_t>((height_ + 7) / 8));
  device_->SetStorage(7, {});
  device_->SetStorage(8, {});
  for (int slot : {0, 1, 3, 4, 5, 6, 7, 8, 9, 10}) device_->SetTexture(slot, {});
  hadLast_ = haveLast_;  // [cloudsmear]
  haveLast_ = true;
  return true;
}

bool DeepClouds::Set(const std::string& list, std::string* why) {
  size_t at = 0;
  while (at < list.size()) {
    size_t end = list.find(',', at);
    if (end == std::string::npos) end = list.size();
    const std::string item = list.substr(at, end - at);
    at = end + 1;
    const size_t eq = item.find('=');
    const std::string name = item.substr(0, eq);
    const float v = eq == std::string::npos ? 0 : static_cast<float>(atof(item.c_str() + eq + 1));
    float* to = name == "sigma" ? &sigma : name == "big" ? &big : name == "small" ? &small : name == "eat" ? &eat : name == "crisp" ? &crisp
              : name == "sun" ? &sun : name == "sky" ? &sky : name == "cirrus" ? &cirrus : name == "haze" ? &haze : name == "bend" ? &bend : name == "dome" ? &dome : nullptr;
    if (eq != std::string::npos && to) *to = v;
    else if (eq != std::string::npos && name == "steps") steps = static_cast<int>(v);
    else if (eq != std::string::npos && name == "shrink") shrink = static_cast<int>(v);
    else {
      if (why) *why = "not a number of the deep clouds: " + item;
      return false;
    }
  }
  return true;
}

}  // namespace render
