// [ocean] A real ocean (World::oceanWaves; Chris, 2026-10-23: "real ocean vs heres ground but blue"). The modern look's
// water takes its waves from a field of wind waves worked out on the card each frame, in place of the four scrolling wave
// pictures of the game's: to be seen only, nothing of it goes back to the game.
//
// The field (Tessendorf's way): the sea as the sum of very many waves, each of its own length, way and phase, how high
// each is from a wind sea's spectrum (JONSWAP: a peak by how rough the sea is, the longer waves fewer, the shorter many and
// low) with the waves spread round the wind's way (Donelan and Banner's spreading: narrow at the peak, wider for the short
// ones), plus a little long swell from a way of its own. Each wave runs at its own speed (a deep sea's: longer ones faster,
// omega^2 = g k), so the sea changes shape as it moves and never repeats in a way the eye can follow. The sum is worked out
// by inverse Fourier transforms (radix 2, in the compute shaders' shared memory: a row of 256 at a time, then a column) on
// three squares of sea of different sizes (kCascadeLength: the long waves, the middle, the short), each holding the waves
// of a band of lengths of its own, laid over each other unaligned so that no square repeats visibly.
//
// What each square gives the water (OceanAt in kOceanShaderBlock): the height and the sideways shift of the surface (a
// choppy sea: the crests sharpened, the troughs widened), its slopes, and the slopes' first and second moments with mip
// levels made by averaging (LEAN mapping): read at the level of detail a pixel covers, they tell the water how its waves
// lean on average there AND how much they scatter, so that the sun's glitter, worked out from that spread (a Gaussian of
// slopes, a sun of finite size), stays clean at every distance: sparkles close up, a broad soft path of light far off and
// from high up, never the twinkling pixels of a mirror-like normal map read too coarse.
//
// Whitecaps: where the choppy surface folds over itself (its Jacobian falls below a threshold that comes down as the sea
// gets rougher), foam is laid into a field over the sea round the camera (kFoamCells a side, its cell by the camera's
// distance, kept in whole cells as the camera moves): each frame it fades, drifts downwind and draws out into streaks,
// and new foam is laid where crests fold now. Calmer where the water is shallow.
//
// The wind: its way from the weather's (the trees' and the dust's), how rough the sea is from the weather (as the surf
// has it: a still day ripples, rain roughens it, a storm makes a big sea), eased so that the sea grows and calms over some
// seconds.
//
// [lift] Waves that lift the surface (World::oceanLift, on top of the above): the water is drawn as a grid that follows the
// camera (CDLOD: a quadtree of square patches of 32 x 32 cells over the water, each patch's cells twice the size of the
// nearer one's, chosen each frame by the distance from the eye; near the edge of its range a patch's every other vertex
// slides onto its coarser neighbour's place, so that patches of two sizes meet without a crack and nothing pops; the
// patches keep their places on the water, so the waves never swim under the grid), its points lifted and shifted by the
// same field (OceanDisplacement). How much it is lifted fades out over shallow water (OceanLiftShare: the surf and the
// beach keep the flat sheet's waterline) and on lakes. Ships and hover units ride the long waves in the picture alone
// (BobAt: the same waves summed on the processor, those longer than a hull is long): the game's water stays flat.
//
// Off (or no water): nothing is made or done, and the water's shader is built without OCEAN (the same source as before).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

#include "camera.h"
#include "gfx.h"
#include "linalg.h"
#include "view.h"

namespace render {

struct MapData;

// The water's pass binds its own textures t0..t9 (water.cpp, surf.h); the ocean's take t10..t19 (not a shared slot).
inline constexpr int kOceanFirstSlot = 10;
inline constexpr int kOceanOutsideSlot = 22;  // [seastrip] the surround's heights (Ocean::outside), where the map's are bound at t20
inline constexpr int kOceanPatchSlot = 41;  // [foampatch] the foam patches (41-43: the ground's mud in its own pass, free in the water's; 37-39 are the ray scene's)
inline constexpr int kOceanWakeSlot = 42;   // [foamwake] the wake sheet (likewise)
inline constexpr int kOceanCrestSlot = 43;  // [foamloop] the crest loop (likewise)

// HLSL: the water's modern shader takes it when built with OCEAN (after the view's and the lighting's blocks).
inline const char kOceanShaderBlock[] = R"hlsl(
cbuffer Ocean : register(b2) {
  float4 oceanCascade[3];  // each square: x 1 / its length, y its length (world units), z how much of it shows, w half a texel (of 1)
  float4 oceanWind;        // xy the wind's way (x, z, length 1); z how rough the sea is (0..1); w how choppy (the sideways shift's share)
  float4 oceanFoamArea;    // the foam's field: xy its first cell's corner (world x, z); z 1 / its side; w a cell's size
  float4 oceanLook;        // x the glint's least spread of slopes (squared); y the glow through the crests; z the foam's strength; w a view for checking
  float4 oceanLook2;       // x the sea's significant height (world units); y the foam far off (a share); z the slopes' tilt times (from above: twice); w [lift] 1 = the surface lifted
  float4 oceanLook3;       // x the Jacobian below which the surface foams; y the glint's strength (1); z [bigtest] 1 the glitter softened (Ocean::glitter)
  float4 oceanMore;        // x [stormfoam] how much more a storm foams (0 .. 1 and more: Ocean::stormFoam, by how rough the sea is; 0 as before);
                           // y [livewash] 1 = the hulls' wash torn and moving, measured from the hull as seen (Ocean::liveWash);
                           // z [sparkle] how much the steep wave faces looked down on catch the sky (Ocean::nearSparkle)
  float4 oceanLook4;       // [whitecaps] xy how far the foam has drifted (world units, within 4096: its pattern drifts with it); z [hulls] how many hulls
  float4 oceanHulls[72];   // [hulls] what floats in the sea (Ocean::AddHull), three rows each: x, z its middle, its way (x, z); its waterline's
                           // half length and half beam, its speed, -; its waterline's height there, the slopes it rides (dh/dx, dh/dz), -
  float4 oceanPatchTurn[2];  // [foampatch] each foam patch's main way in its picture (radians; patches 0-3, 4-7)
  float4 oceanLook5;         // [relief] x how much the waves' faces lit by the sun show in the water's own colour (Ocean::relief);
                             // y [foamgrid] how much the crests are read from the squares shifted by region (0 at the place itself)
};
Texture2D oceanSlope[3] : register(t10);  // the slopes along x and z, and their squares (mip levels: their means)
Texture2D oceanDisp[3] : register(t13);   // the sideways shift along x, the height, the shift along z; w the slopes' product
Texture2D oceanFold[3] : register(t16);   // the shift's derivatives: d shift x / dx, d shift z / dz, d shift x / dz
Texture2D<float2> oceanFoam : register(t19);  // the foam's field ([whitecaps] x how much, y how fresh)
Texture2DArray<float2> oceanPatches : register(t41);  // [foampatch] the visuals track's foam patches (r how much, g how thick)
Texture2D<float2> oceanWake : register(t42);  // [foamwake] the visuals track's wake sheet (r how much, g how thick)
Texture2D<float2> oceanCrest : register(t43);  // [foamloop] the visuals track's crest loop (8 x 8 frames: a crest breaking)
static const float kOceanSamples = 256;  // [watersq] each square's samples a side (Ocean::kN)
#if FOAM_GRID
// [foamgrid] Where the foam reads the squares from, for a far view: the sea in regions of about three quarters of a square's
// length (137 world units for the largest: no share of any square's length), each reading its square shifted by a
// length of its own (0 .. the square's length in x and in z, a hash of the region), so that the foam no longer repeats
// with the square. The regions are a jittered point's nearest (a cellular pattern: no rows of them), their borders
// wandering (the place moved by smooth noise about a region across before it is cut into regions: up to a quarter of a
// region either way), so that no seam lines up with another across the sea. (A grid of squares with wandering edges,
// tried first, still lay in rows of 137.) (The same in kOceanShaderBlock and kFoam: keep the two alike.)
float2 FoamGridHash(float2 p) {
  float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
  p3 += dot(p3, p3.yzx + 33.33);
  return frac((p3.xx + p3.yz) * p3.zy);
}
float FoamGridNoise(float2 p) {
  float2 i = floor(p), f = frac(p);
  f = f * f * (3 - 2 * f);
  return lerp(lerp(FoamGridHash(i).x, FoamGridHash(i + float2(1, 0)).x, f.x), lerp(FoamGridHash(i + float2(0, 1)).x, FoamGridHash(i + float2(1, 1)).x, f.x), f.y);
}
float2 FoamShift(float2 world, float squareLength) {
  float2 q = world / (0.76 * squareLength);
  q += (float2(FoamGridNoise(q * 0.9), FoamGridNoise(q * 0.9 + 41.3)) - 0.5) * 0.5;
  float2 base = floor(q), region = base;
  float nearest = 9;
  [unroll] for (int k = 0; k < 9; ++k) {
    float2 c = base + float2(k % 3 - 1, k / 3 - 1);
    float2 d = c + 0.15 + 0.7 * FoamGridHash(c - squareLength) - q;
    float dd = dot(d, d);
    if (dd < nearest) {
      nearest = dd;
      region = c;
    }
  }
  return FoamGridHash(region + squareLength) * squareLength;
}
#endif
// [watersq] A square's picture read between its samples by a cubic B-spline in place of a straight line (its slopes then
// turn smoothly from sample to sample: no edge at a sample), as four bilinear readings at shifted places, each standing
// for two by two of the sixteen samples the spline weighs (the third-order filtering of Sigg and Hadwiger, GPU Gems 2,
// chapter 20). Its finest level of detail alone: for a pixel smaller than a sample. `uv` as the bilinear reading takes it.
float4 OceanSmoothly(Texture2D t, float2 uv) {
  float2 p = uv * kOceanSamples - 0.5;
  float2 i = floor(p), f = p - i;
  float2 f2 = f * f, f3 = f2 * f;
  float2 w0 = (1 - 3 * f + 3 * f2 - f3) / 6, w1 = (4 - 6 * f2 + 3 * f3) / 6, w2 = (1 + 3 * f + 3 * f2 - 3 * f3) / 6, w3 = f3 / 6;
  float2 g0 = w0 + w1, g1 = w2 + w3;
  float2 at0 = (i - 0.5 + w1 / g0) / kOceanSamples, at1 = (i + 1.5 + w3 / g1) / kOceanSamples;
  return g0.y * (g0.x * t.SampleLevel(samplerLinear, float2(at0.x, at0.y), 0) + g1.x * t.SampleLevel(samplerLinear, float2(at1.x, at0.y), 0)) +
         g1.y * (g0.x * t.SampleLevel(samplerLinear, float2(at0.x, at1.y), 0) + g1.x * t.SampleLevel(samplerLinear, float2(at1.x, at1.y), 0));
}
#if LIFT
// [lift] The grid (Ocean::DrawGrid): its patches and the levels of detail.
cbuffer OceanGrid : register(b3) {
  float4 gridInfo;         // x cells a patch side; y 1 / the ground's height unit (unused); z the ground's height unit; w [seastrip] the world
                           // units of a 1 in the surround's heights (0: no surround)
  float4 gridOutside;      // [seastrip] the surround's heights: x, y the first sample's place; z samples a world unit; w 1 / the samples across
  float4 gridLods[16];     // each level: x the distance its vertices begin to slide at; y 1 / the distance over which they slide
  float4 gridNodes[1024];  // each patch: x, z its corner; its side; its level
};
Texture2D<float> oceanHeights : register(t20);  // the ground's (Terrain::HeightTexture), one a grid point
Texture2D<float> oceanOutside : register(t22);  // [seastrip] (kOceanOutsideSlot) the sculpted surround's (surround.h)

// The ground's height at a place (the map's heights, clamped at its edge).
float OceanGround(float2 xz, float2 mapSize) {
  float2 p = clamp(xz, 0, mapSize);
  float2 f = floor(p);
  float2 t = p - f;
  int2 c = int2(f);
  int2 most = int2(mapSize);
  float a = oceanHeights.Load(int3(min(c, most), 0)), b = oceanHeights.Load(int3(min(c + int2(1, 0), most), 0));
  float d = oceanHeights.Load(int3(min(c + int2(0, 1), most), 0)), e = oceanHeights.Load(int3(min(c + int2(1, 1), most), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y) * gridInfo.z;
}
// [seastrip] The same for the sea's own sake (its waves' lift; the foam's field does it alike, kFoam), also past the map's
// edge: there the sculpted surround's ground, which meets the map's at the edge, or without one the map's mirrored, as the land
// beyond it is drawn. Held at the edge's height, as OceanGround is, the sea behind an island that stands at the edge took
// itself for land: a strip without waves or foam, its sides dead straight, out to the horizon.
float OceanSeaGround(float2 xz, float2 mapSize) {
  float2 past = max(-xz, xz - mapSize);
  float outThere = max(past.x, past.y);
  if (outThere <= 0) return OceanGround(xz, mapSize);
  if (gridInfo.w > 0)
    return oceanOutside.SampleLevel(samplerLinearClamp, ((xz - gridOutside.xy) * gridOutside.z + 0.5) * gridOutside.w, 0) * gridInfo.w;
  return OceanGround(MirrorUv(xz / mapSize) * mapSize, mapSize);
}
// How much of the waves lift the surface at a place: none over shallow water (the surf and the beach keep the flat
// sheet's waterline: from a depth of 0.6 up to all of them by 3.6), less on lakes (`waviness`, the map's water map's).
// (The processor's Ocean::LiftShare is the same but for the lakes: keep the two alike.)
float OceanLiftShare(float2 xz, float level, float2 mapSize, float waviness) {
  return oceanLook2.w * (0.35 + 0.65 * waviness) * saturate((level - OceanSeaGround(xz, mapSize) - 0.6) / 3.0);
}
// The surface's shift (x, z) and height (y) at a place on the still sheet, for a grid of cells `cell` world units across:
// each square read at the level of detail of about a cell (finer waves than the grid can hold are left out).
float3 OceanDisplacement(float2 xz, float cell) {
  float3 d = 0;
  [unroll] for (int c = 0; c < 3; ++c) {
    float lod = max(log2(cell * 256 * oceanCascade[c].x) + 0.5, 0);
    d += oceanDisp[c].SampleLevel(samplerLinear, xz * oceanCascade[c].x + oceanCascade[c].w, lod).xyz * oceanCascade[c].z;
  }
  return d;
}
#endif

struct OceanHere {
  float2 slope;     // the mean slope (dh/dx, dh/dz) over what the pixel takes in
  float3 spread;    // the slopes' variance about it: along x, along z, and the two together
  float height;     // the surface's height over the water's level
  float2 shift;     // the surface's sideways shift
  float3 fold;      // the shift's derivatives (xx, zz, xz)
#if FOAM_GRID
  float3 foldFar;   // [foamgrid] the same, each square read where its region reads it (FoamShift; only with oceanLook5.y)
#endif
  float foam;       // the foam's field here (0 none .. 1 and more)
  float fresh;      // [whitecaps] how fresh that foam is (0 old .. 1 its crest breaking now)
};

// The sea at a place (world x, z) for a pixel whose footprint is dxdx, dxdy (the place's change across the pixel, ddx and
// ddy of it): each square read at the level of detail the pixel covers (anisotropic, so that the far sea seen at a low
// angle averages along the line of sight as much as the pixel does), its moments added up (the squares' waves are apart).
// `calm` 0..1 scales the waves (bays, shallows); `tilt` their slopes again (seen from above the slopes are all that shows
// of the waves, and they are drawn steeper there than they are, as the swell's were).
bool OceanAnyQuad(bool b) {
  uint v = b ? 1u : 0u;
  return (v | QuadReadAcrossX(v) | QuadReadAcrossY(v) | QuadReadAcrossDiagonal(v)) != 0u;
}
OceanHere OceanAt(float2 xz, float2 dxdx, float2 dxdy, float calm, float tilt) {
  OceanHere o = (OceanHere)0;
  // the foam: read first so we can skip oceanFold + FoamShift across 2x2 quads with no breaking crest
  float2 at = (xz - oceanFoamArea.xy) * oceanFoamArea.z;
  float2 inside = min(at, 1 - at);
  float there = saturate(min(inside.x, inside.y) * 12);
  float2 field = there > 0 ? oceanFoam.SampleLevel(samplerLinearClamp, at, 0) : 0;
  o.foam = lerp(oceanLook2.y, field.x, there) * calm;
  o.fresh = field.y * there;
  const float foamStrength = oceanLook.z * (1 + 0.6 * oceanMore.x);
  const bool anyFresh = OceanAnyQuad(oceanLook.w > 0.5 || o.fresh * foamStrength > 0.1);
  float k = calm;
  // (gusts: patches of the wind some 80 units across, drifting downwind, in which the short waves are rougher and between
  // which they are calmer, as cat's paws darken a sea; the long waves do not feel them)
  float gust = 0.55 + 0.9 * CloudNoise(float3((xz - oceanWind.xy * (time * 1.5)) * 0.012, time * 0.02));
  [unroll] for (int c = 0; c < 3; ++c) {
    float shown = oceanCascade[c].z * k * lerp(1, gust, c == 2 ? 1.0 : c == 1 ? 0.5 : 0.0);
    float2 uv = xz * oceanCascade[c].x + oceanCascade[c].w;
    float2 gx = dxdx * oceanCascade[c].x, gy = dxdy * oceanCascade[c].x;
    // [watersq] (how many of the square's samples the pixel takes in, along its longer side)
    float sampleShare = max(length(gx), length(gy)) * kOceanSamples;
    // [watersq] closer in than a sample a pixel, the slopes read smoothly (OceanSmoothly): read straight between four
    // samples they bend at every sample's edge, and the sun's glint, narrow there, picked out those flat pieces of slope
    // as hard-edged bright squares a sample wide, fixed to the water (the finest square's samples are 0.04 world units:
    // 8-16 pixels in a close view). From half a sample a pixel over to the reading as before, all of it from one.
    float4 s;
    [branch] if (sampleShare <= 0.5) s = OceanSmoothly(oceanSlope[c], uv);
    else {
      s = oceanSlope[c].SampleGrad(samplerAniso, uv, gx, gy);
      [branch] if (sampleShare < 1) s = lerp(OceanSmoothly(oceanSlope[c], uv), s, sampleShare * 2 - 1);
    }
    float4 d = oceanDisp[c].SampleGrad(samplerAniso, uv, gx, gy);
    o.slope += s.xy * (shown * tilt);
    // [watersq] (the moments' spread only as far as the pixel takes in a sample or more: closer in, reading between samples
    // blends their moments, and the blend's spread - a quarter of the square of their slopes' difference half way between
    // two, none at a sample - is not the waves' but the reading's own; it widened the glint in the same squares. Over a
    // pixel smaller than a sample the slopes vary by about the pixel's share of a sample's difference: their spread by its
    // square.)
    float lean = saturate(sampleShare * sampleShare);
    o.spread += float3(max(s.z - s.x * s.x, 0), max(s.w - s.y * s.y, 0), d.w - s.x * s.y) * (shown * shown * tilt * tilt * lean);
    o.height += d.y * shown;
    o.shift += d.xz * shown;
    // ([whitecaps] the shift's derivatives: the crests breaking now, where the surface folds at this pixel)
    [branch] if (anyFresh) {
      float3 foldRaw = oceanFold[c].SampleGrad(samplerAniso, uv, gx, gy).xyz * shown;
      o.fold += foldRaw;
#if FOAM_GRID
      [branch] if (oceanLook5.y > 0) o.foldFar += sampleShare < 128 ? oceanFold[c].SampleGrad(samplerAniso, uv + FoamShift(xz, oceanCascade[c].y) * oceanCascade[c].x, gx, gy).xyz * shown : foldRaw;
#endif
    }
  }
  return o;
}

// [hulls] The nearest hull floating in the sea to a place on it (Ocean::AddHull: the ships riding the lifted waves): `away` how
// far the place lies outside its waterline (world units; below 0 inside it), `along` where along it (-1 its stern .. 1 its
// bow), `speed` its speed (world units a second), `waterline` the height its waterline stands at, carried on to the place
// (the hull pitches and rolls with the long waves: the slopes it rides), `beam` its half beam, `outward` the way out of the hull
// there (x, z, length 1: its side's outward way, the bow's forward). The waterline's shape: an
// ellipse toward the bow, fuller toward the stern (a transom), its distance measured to first order (the shape's value over
// how fast it changes), close enough near the hull, where alone it is wanted. None (away very large) without hulls.
struct OceanHullNear {
  float away, along, speed, waterline, beam;
  float2 outward;
  float alongUnits;  // [livewash] where along it in world units from its middle (its bow's way +; not clamped)
};
OceanHullNear OceanHullAt(float2 xz) {
  OceanHullNear o;
  o.away = 1e6;
  o.along = 0;
  o.alongUnits = 0;
  o.speed = 0;
  o.waterline = 0;
  o.beam = 1;
  o.outward = float2(1, 0);
  int count = int(oceanLook4.z);
  for (int h = 0; h < count; ++h) {
    float4 a = oceanHulls[h * 3], b = oceanHulls[h * 3 + 1];
    float2 d = xz - a.xy;
    float u = dot(d, a.zw), v = dot(d, float2(-a.w, a.z));
    if (abs(u) > b.x + 3 || abs(v) > b.y + 3) continue;  // (well away from it)
    float p = u > 0 ? 2 : 4;
    float2 q = abs(float2(u / b.x, v / b.y)) + 1e-5;
    float2 qp = pow(q, p);
    float f = pow(qp.x + qp.y, 1 / p);
    float2 grad = pow(q, p - 1) / float2(b.x, b.y) * pow(f, 1 - p);
    float away = (f - 1) / max(length(grad), 1e-4);
    if (away < o.away) {
      float4 c = oceanHulls[h * 3 + 2];
      o.away = away;
      o.along = clamp(u / b.x, -1, 1);
      o.alongUnits = u;  // [livewash]
      o.speed = b.z;
      o.waterline = c.x + dot(c.yz, d);
      o.beam = b.y;
      float2 g = normalize(grad * sign(float2(u, v)) + 1e-6);
      o.outward = a.zw * g.x + float2(-a.w, a.z) * g.y;
    }
  }
  return o;
}

// [foamwake] (Chris, 2026-11-04, request 53 part 3) A hull's own wake near it, from the visuals track's wake sheet: the bow
// wave, the foam along the hull and the first beams of churn behind the stern, laid in the hull's own frame (it turns with
// the ship, as a bow wave does; farther behind, the remade wake laid along the ship's path takes over, wakes.cpp). The
// sheet: 1024 x 2048, the bow at the top, the axis down its middle, 128 pixels a beam; the bow at row 70 and the stern at
// row 710 (five beams), its hull part stretched to the hull's own length (the wedge's angle kept: its width is by the
// beam). Stronger the faster the hull goes, none at rest; gone by two beams behind the stern. The most of the hulls'.
float OceanHullWake(float2 xz, float grain) {
  float most = 0;
  int count = int(oceanLook4.z);
  for (int h = 0; h < count; ++h) {
    float4 a = oceanHulls[h * 3], b = oceanHulls[h * 3 + 1];
    float run = saturate(b.z / 4);
    if (run <= 0.02) continue;
    float2 d = xz - a.xy;
    float u = dot(d, a.zw), v = dot(d, float2(-a.w, a.z));
    float px = 64 / max(b.y, 0.05);  // (the sheet's pixels a world unit: 128 a beam)
    float row = u > b.x ? 70 - (u - b.x) * px : u > -b.x ? lerp(710, 70, (u + b.x) / (2 * b.x)) : 710 + (-b.x - u) * px;
    float col = 512 + v * px;
    if (row < 0 || row > 966 || col < 0 || col > 1024) continue;
    float f = oceanWake.SampleLevel(samplerLinearClamp, float2(col / 1024, row / 2048), log2(max(grain * px, 1))).r;
    most = max(most, f * run * (1 - smoothstep(838, 966, row)));
  }
  return most;
}

// The sun's glitter off the sea: the share of the sun's light (times its colour) mirrored toward the eye by the facets of a
// sea whose slopes are spread as a Gaussian about `slope` with variance `spread` (OceanAt's, plus the least spread, which
// stands for the waves finer than the field and the sun's own disc). V: toward the eye; L: toward the sun. (A microfacet
// glint: the facets' share that face the half way between eye and sun, by their Fresnel term and as many of them as the
// others do not hide; in the modern look's light units, where a white matt surface shows its light as it is.)
float OceanGlint(float3 V, float3 L, float2 slope, float3 spread) {
  float3 H = normalize(V + L);
  if (H.y <= 0.02 || L.y <= 0 || V.y <= 0) return 0;
  float2 s = -H.xz / H.y - slope;  // the slope that mirrors the sun into the eye, from the mean
  float a = spread.x + oceanLook.x, b = spread.y + oceanLook.x, c = spread.z;
  float det = max(a * b - c * c, 1e-8);
  float e = (b * s.x * s.x - 2 * c * s.x * s.y + a * s.y * s.y) / det;
  float p = exp(-0.5 * e) / (6.2831853 * sqrt(det));  // the share of facets with that slope (per slope squared)
  float h2 = H.y * H.y;
  float F = 0.02 + 0.98 * pow(1 - saturate(dot(V, H)), 5);
  // (the facets the others hide, from the eye and from the sun: Smith's term for a Gaussian of slopes, by the spread along
  // the way each looks)
  float2 v2 = normalize(V.xz + 1e-6), l2 = normalize(L.xz + 1e-6);
  float sv = sqrt(max(v2.x * v2.x * a + v2.y * v2.y * b + 2 * v2.x * v2.y * c, 1e-6));
  float sl = sqrt(max(l2.x * l2.x * a + l2.y * l2.y * b + 2 * l2.x * l2.y * c, 1e-6));
  float av = V.y / (sv * sqrt(max(1 - V.y * V.y, 1e-6))), al = L.y / (sl * sqrt(max(1 - L.y * L.y, 1e-6)));
  float lv = av < 1.6 ? (1 - 1.259 * av + 0.396 * av * av) / (3.535 * av + 2.181 * av * av) : 0;
  float ll = al < 1.6 ? (1 - 1.259 * al + 0.396 * al * al) / (3.535 * al + 2.181 * al * al) : 0;
  float G = 1 / (1 + lv + ll);
  return min(3.14159 * p * F * G / (4 * h2 * h2 * V.y), 60);
}

// [whitecaps] The whitecaps on the sea at a place (world x, z, its footprint dxdx, dxdy as OceanAt's) from what OceanAt read
// there and the foam's lace (water.cpp, Lace): x how much of the pixel is white, y how bright that foam is (times the light
// on the water). Three parts, as a breaking sea has them:
// - the crest breaking now: where the surface folds at the pixel itself (its Jacobian, from the field's derivatives at the
//   pixel's footprint), a hard edge along the crest's line, torn by the pattern below; solid white;
// - the fresh foam it has just laid (the field's y, fading within a second): solid but for the pattern's deepest gaps;
// - the residue (the field's x, fading over seconds): the pattern cut at a level that rises as the foam thins, so that the
//   patch tears into streaks along the wind and thins into lace, greyer and more see-through the older it is.
// The pattern: ridged noise of three sizes drawn out five times along the wind (filaments 0.13 .. 0.9 world units across),
// drifting with the foam, over the lace. Each size finer than about a pixel and a half is left at its mean, and the cut is
// softened by as much as the sizes left out would vary: there a pixel shows the share of white its footprint holds, as a
// photograph's would, never a white smear nor salted points (far off and from high up the foam lies dim and grey).
// (the parts, also for the view for checking, 6: OceanWhitecapsParts)
struct OceanCaps {
  float crest;    // the crest breaking now (0..1 of the pixel)
  float laid;     // the fresh foam
  float residue;  // the residue
  float young;    // how fresh the foam is (0 old .. 1 breaking now)
  float thick;    // how far inside its patch the pixel lies (0 at its torn edge .. 1 its thick middle)
};
// [foampatch] (Chris, 2026-11-04: "make the wakes on top of the ocean more realistic and random with the use of manta like a
// overlay"; the visuals track's request 53: eight tileable patches from Blender's ocean foam and around it, by freshness:
// 0 a fresh crest's, 1 a crest spreading, 2 a fresh patch, 3 one breaking up, 4 and 5 streaks, 6 and 7 lace) How much foam
// the patches give at a place (0..1), for foam of this freshness: laid in cells of kPatchTile world units, each cell's patch
// turned and moved at random (the streaks laid along the wind, the rest turned anyhow), the four cells about the place
// blended so that no cell's edge shows; between the two patches whose freshness brackets the foam's.
static const float kPatchTile = 32;
static const float kPatchFresh[5] = {0.12, 0.28, 0.45, 0.65, 0.9};  // lace, streaks, breaking, a patch, a crest
float OceanPatchHash(float2 c, float k) {
  float3 p3 = frac(float3(c.xy, k) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return frac((p3.x + p3.y) * p3.z);
}
int OceanPatchLayer(int band, float h) {
  return band == 0 ? (h < 0.5 ? 6 : 7) : band == 1 ? (h < 0.5 ? 4 : 5) : band == 2 ? 3 : band == 3 ? 2 : (h < 0.5 ? 0 : 1);
}
float OceanPatchAt(float2 q, float2 gx, float2 gy, float2 cell, int band, float wind) {
  float h = OceanPatchHash(cell, band), h2 = OceanPatchHash(cell, band + 7.0);
  int layer = OceanPatchLayer(band, h);
  float4 turns = layer < 4 ? oceanPatchTurn[0] : oceanPatchTurn[1];
  float own = turns[layer & 3];
  float a = band == 1 ? wind - own + (h2 - 0.5) * 0.5 : h2 * 6.2831853;  // (streaks downwind, give or take 15 degrees)
  // [foamloop] the freshest band from the crest loop where it is (oceanLook3.w): its crest running up its frame laid
  // downwind (give or take 20 degrees), each cell at its own moment of the loop, 24 frames a second
  [branch] if (band == 4 && oceanLook3.w > 0.5) {
    float s, c;
    sincos(wind + 1.5707963 + (h2 - 0.5) * 0.7, s, c);
    float2x2 turn = float2x2(c, s, -s, c);
    float2 uv = frac(mul(turn, q) + float2(h, h2) * 7.31);
    float t = time * 24 + h * 64;
    float n0 = fmod(floor(t), 64), n1 = fmod(n0 + 1, 64);
    float2 g0 = mul(turn, gx) / 8, g1 = mul(turn, gy) / 8;
    float f0 = oceanCrest.SampleGrad(samplerAniso, (uv + float2(fmod(n0, 8), floor(n0 / 8))) / 8, g0, g1).r;
    float f1 = oceanCrest.SampleGrad(samplerAniso, (uv + float2(fmod(n1, 8), floor(n1 / 8))) / 8, g0, g1).r;
    return lerp(f0, f1, frac(t));
  }
  float s, c;
  sincos(a, s, c);
  float2x2 turn = float2x2(c, s, -s, c);
  float2 uv = mul(turn, q) + float2(h, h2) * 7.31;
  return oceanPatches.SampleGrad(samplerAniso, float3(uv, layer), mul(turn, gx), mul(turn, gy)).r;
}
float OceanPatches(float2 p, float2 dxdx, float2 dxdy, float fresh) {
  float2 q = p / kPatchTile, gx = dxdx / kPatchTile, gy = dxdy / kPatchTile;
  float s = 0;
  [unroll] for (int k = 0; k < 4; ++k) s += saturate((fresh - kPatchFresh[k]) / (kPatchFresh[k + 1] - kPatchFresh[k]));
  int b0 = min(int(s), 3);
  float wb = s - b0;
  float wind = atan2(oceanWind.y, oceanWind.x);
  float2 at = q - 0.5, base = floor(at), f = at - base;
  f = f * f * (3 - 2 * f);
  float sum = 0;
  [unroll] for (int k = 0; k < 4; ++k) {
    float2 o = float2(k & 1, k >> 1), cell = base + o;
    float w = (o.x > 0 ? f.x : 1 - f.x) * (o.y > 0 ? f.y : 1 - f.y);
    [branch] if (w > 0.001) {
      float v0 = wb < 0.999 ? OceanPatchAt(q, gx, gy, cell, b0, wind) : 0;
      float v1 = wb > 0.001 ? OceanPatchAt(q, gx, gy, cell, b0 + 1, wind) : 0;
      sum += w * lerp(v0, v1, wb);
    }
  }
  return sum;
}
OceanCaps OceanWhitecapsParts(OceanHere o, float2 xz, float2 dxdx, float2 dxdy, float lace) {
  OceanCaps caps = (OceanCaps)0;
  // ([stormfoam] a storm's foam the thicker: its patches wider and more of them whole, oceanMore.x)
  float strength = oceanLook.z * (1 + 0.6 * oceanMore.x);
  float cover = o.foam * strength, fresh = saturate(o.fresh * strength);
  if (!OceanAnyQuad(cover > 0.0005 || fresh > 0.0005)) return caps;
  float2 way = oceanWind.xy;
  float2 p = xz - oceanLook4.xy;  // (drifting with the foam's field)
  float2 q = float2(dot(p, float2(-way.y, way.x)), dot(p, way));  // across the wind, along it
  float grain = max(length(dxdx), length(dxdy));
  const float3 size = float3(1.1, 2.9, 7.7);  // (cycles a world unit across the wind; a fifth of that along it)
  const float3 weight = float3(0.45, 0.33, 0.22);
  float3 shown = saturate(1.5 - grain * size * 2);
  float3 ridge = 0.73;  // (the ridges' mean)
  [unroll] for (int k = 0; k < 3; ++k) {
    // ([stormfoam] a storm's streaks drawn out longer along the wind: to 2.5 times at oceanMore.x 1)
    // CloudNoise has no texture derivatives; skipping when shown[k] == 0 preserves ridge[k] == 0.73 and fwidth(pattern) after reconvergence.
    [branch] if (shown[k] > 0) {
      float n = CloudNoise(float3(q.x * size[k], q.y * size[k] * 0.2 / (1 + 1.5 * oceanMore.x), 2.3 + 3.1 * k));
      ridge[k] = lerp(0.73, 1 - abs(2 * n - 1), shown[k]);
    }
  }
  // (spread to a mean of a half and a deviation of 0.2: the sum's own are about 0.66 and 0.083, from a model of the noise)
  float pattern = (dot(ridge, weight) * 0.7 + lace * 0.3 - 0.66) * 2.4 + 0.5;
  // (how much the pattern would vary that does not show at this pixel: the cut softened by it)
  float hidden = 0.2 * sqrt(dot(weight * weight, 1 - shown * shown) / 0.357);
  // [foampatch] the patches' foam in the pattern's place where they show (oceanLook4.w their share, Ocean::foamPatches): a
  // patch's white is over every cut, its clear water under the cut but of the thickest foam; gone where a patch's picture
  // would be under some 16 pixels across (its detail averaged away, the pattern's own fading as before)
  [branch] if (oceanLook4.w > 0 && cover > 0.001) {
    float detail = saturate(7 - log2(max(grain / kPatchTile * 1024, 1e-6)));
    float share = oceanLook4.w * detail;
    [branch] if (share > 0) {
      float A = OceanPatches(p, dxdx, dxdy, max(fresh, 0.12 * saturate(cover * 4)));
      pattern = lerp(pattern, 0.35 + 0.9 * A, share);
      hidden *= 1 - share;
    }
  }
  float soft = max(max(fwidth(pattern) * 0.8, hidden * 2), 0.012);
  // (the share of white about the foam's own share there: the cut at that share of the pattern's spread; none where there
  // is no foam)
  // (the residue never all white: holes in it even where it lies thick, lace as it thins; the fresh foam nearly whole)
  float overResidue = pattern - (0.9 - 0.65 * saturate(cover * 2.2)), overLaid = pattern - (0.9 - 0.72 * saturate(fresh * 1.6));
  caps.residue = smoothstep(-soft, soft, overResidue) * saturate(cover * 6);
  caps.laid = smoothstep(-soft, soft, overLaid) * saturate(fresh * 6);
  caps.thick = saturate(max(overResidue, overLaid) / max(0.45, soft * 2));
  // (the crest: the fold's edge torn by the pattern, cut as sharply as the pixel allows; only where the field lays foam
  // now, so that the short waves' folds finer than its cells do not salt the sea with white points)
  // (a hard edge: no grey half-white where the fold is shallow)
  [branch] if (OceanAnyQuad(fresh > 0.1)) {
    float J = (1 + o.fold.x) * (1 + o.fold.y) - o.fold.z * o.fold.z + (pattern - 0.5) * 0.2;
    caps.crest = saturate((oceanLook3.x + 0.03 - J) / max(fwidth(J), 0.004) + 0.5) * smoothstep(0.1, 0.35, fresh);
    // ([foamgrid] in a far view the crests where the field breaks them, each square read where its region reads it: the
    // two crests, not the places, faded over as the field goes over, so that none slides)
#if FOAM_GRID
    [branch] if (oceanLook5.y > 0) {
      float Jfar = (1 + o.foldFar.x) * (1 + o.foldFar.y) - o.foldFar.z * o.foldFar.z + (pattern - 0.5) * 0.2;
      float crestFar = saturate((oceanLook3.x + 0.03 - Jfar) / max(fwidth(Jfar), 0.004) + 0.5) * smoothstep(0.1, 0.35, fresh);
      caps.crest = lerp(caps.crest, crestFar, oceanLook5.y);
    }
#endif
  }
  caps.young = max(caps.crest, fresh);
  return caps;
}
float2 OceanWhitecaps(OceanHere o, float2 xz, float2 dxdx, float2 dxdy, float lace) {
  OceanCaps c = OceanWhitecapsParts(o, xz, dxdx, dxdy, lace);
  // (thin at a patch's torn edge, the water showing through, thick and brighter in its middle; the residue thinner,
  // see-through and grey; far off and from high up all of it dimmer and less, so that the units on the sea read over it:
  // from a pixel of some 0.06 world units on, to half by 0.26)
  float far = saturate((max(length(dxdx), length(dxdy)) - 0.06) / 0.2);
  float body = lerp(0.6, 1, c.thick);
  // ([stormfoam] a storm's dimmed less far off: from high up its sea reads white-streaked, not plain)
  float white = max(max(c.crest, c.laid * body), c.residue * body * lerp(0.8, 1, c.young)) * lerp(1, lerp(0.5, 0.7, saturate(oceanMore.x)), far);
  float bright = lerp(0.5, 0.95, c.young) * lerp(0.8, 1.05, max(c.thick, c.crest));
  return float2(white, bright * lerp(1, 0.75, far));
}
)hlsl";

// [lift] HLSL for what lies on the water and is drawn after it (the wakes, wakes.cpp built with RIDE): a place on the still
// water carried to where the lifted surface has it, as the water's grid carries its own points (OceanDisplacement, its
// cell guessed from the distance; lakes not told apart). Its constants (b3) and textures (t13..t15, t20, t22) are bound by
// Ocean::BindRide.
inline const char kOceanRideShaderBlock[] = R"hlsl(
cbuffer OceanRide : register(b3) {
  float4 rideCascade[3];  // as the water's oceanCascade
  float4 rideMap;         // x, y the map's width and height; z the ground's height unit; w the water's level
  float4 rideOutside;     // [seastrip] as the grid's gridOutside
  float4 rideMore;        // [seastrip] x as gridInfo.w; yzw -
};
Texture2D rideDisp[3] : register(t13);
Texture2D<float> rideHeights : register(t20);
Texture2D<float> rideOut : register(t22);
// (as OceanSeaGround, ocean.h: keep them alike)
float RideGround(float2 xz) {
  float2 past = max(-xz, xz - rideMap.xy);
  if (max(past.x, past.y) > 0) {
    if (rideMore.x > 0)
      return rideOut.SampleLevel(samplerLinearClamp, ((xz - rideOutside.xy) * rideOutside.z + 0.5) * rideOutside.w, 0) * rideMore.x;
    xz = (1 - abs(1 - frac(xz / rideMap.xy * 0.5) * 2)) * rideMap.xy;
  }
  float2 p = clamp(xz, 0, rideMap.xy);
  int2 c = int2(floor(p));
  float2 t = p - floor(p);
  int2 most = int2(rideMap.xy);
  float a = rideHeights.Load(int3(min(c, most), 0)), b = rideHeights.Load(int3(min(c + int2(1, 0), most), 0));
  float d = rideHeights.Load(int3(min(c + int2(0, 1), most), 0)), e = rideHeights.Load(int3(min(c + int2(1, 1), most), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y) * rideMap.z;
}
float3 OceanRide(float3 world) {
  float share = saturate((rideMap.w - RideGround(world.xz) - 0.6) / 3.0);
  if (share <= 0) return world;
  float cell = max(length(world - cameraPosition) / 64, 0.125);
  float3 shift = 0;
  [unroll] for (int k = 0; k < 3; ++k) {
    float lod = max(log2(cell * 256 * rideCascade[k].x) + 0.5, 0);
    shift += rideDisp[k].SampleLevel(samplerLinear, world.xz * rideCascade[k].x + rideCascade[k].w, lod).xyz * rideCascade[k].z;
  }
  return world + shift * share;
}
// [whitecaps] Where a line of sight from `eye` along `dir` (looking down) meets the lifted surface, as the place on the still
// water whose lifted point it is: what lies on the water (Decals::AddWater's pictures) is read there and so rides the waves
// as the water's own foam does. (The place found again from the lift there three times: the lift changes slowly over a
// place, and its shift is small against the waves' lengths.)
float3 OceanRideRest(float3 eye, float3 dir) {
  float level = rideMap.w;
  float down = min(dir.y, -1e-4);
  float2 rest = eye.xz + dir.xz * ((level - eye.y) / down);
  [unroll] for (int k = 0; k < 3; ++k) {
    float3 at = float3(rest.x, level, rest.y);
    float3 moved = OceanRide(at) - at;
    rest = eye.xz + dir.xz * ((level + moved.y - eye.y) / down) - moved.xz;
  }
  return float3(rest.x, level, rest.y);
}
)hlsl";

class Ocean {
 public:
  explicit Ocean(gfx::Device* device) : device_(device) {}
  ~Ocean();
  Ocean(const Ocean&) = delete;
  Ocean& operator=(const Ocean&) = delete;

  // The map whose water it is (Water::Load).
  void SetMap(const MapData* map);

  // --- each frame ---
  // At the frame's start (World::Begin): `time` the water's clock (seconds: the waves move on while a game is paused, as
  // the water's do); `on` the option and what it needs (the modern look, a map with water); `side` a frame drawn for
  // something else (the minimap): nothing moves on, the field of the last frame is shown; `rough` how rough the sea is
  // (0 still .. 1 a storm; eased); `wind` the wind's way (x, z; any length).
  void Begin(double time, bool on, bool side, float rough, const float wind[2]);
  // Works the field out for this frame and moves the foam on (it dispatches: between passes, before the scene's pass).
  // `heights` the ground's (Terrain::HeightTexture) for the foam's shallows.
  void Update(const Camera& camera, const View& view, gfx::Texture heights, float heightUnit);
  // Whether the water shows the ocean this frame; its constants (the shader's Ocean block, b2) and its textures (t10..t19).
  bool Active() const { return active_; }
  bool On() const { return on_ && !side_; }  // (this frame moves the field on: Update is to be called)
  const void* ShaderConstants() const { return &constants_; }
  uint32_t ShaderConstantsSize() const { return sizeof constants_; }
  void Bind();
  void Unbind();
  // Makes the compute pipelines and the targets, the first time; whether they are there.
  bool Ready();
  // [whitecaps] Makes (asks for) the compute pipelines alone, the first time (World::PrepareAhead: on the device's own thread
  // while the ocean is off, so that switching it on never waits for the driver); whether they are there.
  bool PreparePipelines();

  // [lift] Waves that lift the surface (World::oceanLift: set each frame before Update). Lifted(): the water draws the grid
  // this frame (its pipeline built with LIFT): DrawGrid binds the grid's buffers, constants (b3) and the ground's heights
  // (t20) and draws its patches, the water's pipeline and its other constants and textures set.
  bool lift = false;
  bool Lifted() const { return active_ && lift && !nodes_.empty(); }
  // [whitecaps] Whether what floats rides the waves this frame (BobAt answers): from the frame's Begin on (Lifted() is only
  // known from Update on, and the units are drawn, the effects moved and the debris moved before it: they asked Lifted() and
  // were always told no, so nothing bobbed), the long waves those of the frame before.
  bool Riding() const { return on_ && !side_ && lift && haveWater_ && !bobNow_.empty(); }
  void DrawGrid();
  // [views] For a view of the frame besides the first (World::extraView), after the first's Update: the field and the foam
  // as that left them, only the lifted grid's patches placed anew for this view (Update places them for the first).
  void PlaceGridFor(const Camera& camera, const View& view);
  int Patches() const { return static_cast<int>(nodes_.size()); }
  // [lift] For what is drawn on the water after it (kOceanRideShaderBlock): its constants (b3) and its textures bound.
  const void* RideConstants() const { return ride_; }
  uint32_t RideConstantsSize() const { return sizeof ride_; }
  void BindRide() const;
  void UnbindRide() const;
  // [lift] How the waves carry something floating at (x, z), `size` world units long (the waves shorter than about it
  // average out under it): `rise` how far above the water's level the surface stands there (world units), `slopeX`, `slopeZ`
  // the surface's slopes (dh/dx, dh/dz) under it. The long waves (those of the largest square and the longer of the middle
  // one's, kept on the processor: the strongest of them, KeepBobWaves) summed there now, as the card's field has them;
  // fading out over shallow water as the lift does. False (all 0) while nothing is lifted.
  struct Bob {
    float rise = 0, slopeX = 0, slopeZ = 0;
  };
  bool BobAt(float x, float z, float size, Bob* out) const;
  auto UnitState() { return std::tie(hulls_); }  // [unitwork] (all that AddHull changes)
  // [bobahead] The same for many at once, ahead of the asking: each place's sum worked out on the pool and kept, so that BobAt
  // asked for it in this frame finds it there (the same numbers bit for bit). `bobThreads` 1 (the default until its gain
  // is measured): not done, each sum when it is asked for, as before; 0: done (viewer --bob-threads 0). Frames' thread alone.
  struct BobAsk {
    float x, z, size;
  };
  void BobsAhead(const std::vector<BobAsk>& asks);
  int bobThreads = 0;  // [thrdefault] on by default since 12-15: replay 42 late, far, 1080p, the three together 3.00 / 3.30 ms less of the processor's frame (both orders), the card the same; the same picture (regress2, UNITWORK, LIGHTSAHEAD 0 differ)
  // [hulls] A hull floating in the sea this frame (World: each ship riding the waves, World::RideWaves), for where the waves
  // meet it (the water's shader: the white water round it, the hull below the surface hidden by the sea): `x`, `z` the
  // middle of its waterline, `forwardX`, `forwardZ` its way (any length), its waterline's half length and half beam, its
  // speed (world units a second), the bob it rides (its waterline's height is the water's level plus its rise). Listed
  // anew each frame from Begin on; the kHulls nearest the eye go to the shader (Update).
  void AddHull(float x, float z, float forwardX, float forwardZ, float halfLength, float halfBeam, float speed, const Bob& bob);
  static constexpr int kHulls = 24;
  int Hulls() const { return hullCount_; }  // (those the shader was told of this frame)

  // Tuning (viewer --ocean-*): the waves' height times (1), how rough the sea is whatever the weather (-1: by it), the
  // glint's (0.8: the glitter a little under a sea's own, nearer today's water), the foam's and the glow's strength (1).
  float heightScale = 1, roughness = -1, glint = 0.8f, foamStrength = 1, glow = 1;
  // [sparkle] (Chris's third test, 2026-11-05: the white flecks on the sea showed far off, never where the camera looked;
  // they are the sky mirrored on the wave faces, strong at a low angle and weak looking down. Of three trials, 2026-11-06,
  // he chose this one at 1.0) The steepest wave faces looked down on catch the sky as at a lower angle: a scattering of
  // small glints where the camera looks. 0: as before (viewer --ocean-sparkle 0).
  float nearSparkle = 0;  // ([sparkle] off by default, Chris 2026-11-06: "the ocean without sparkle seems to be better"; 0.3 when a player turns it on)
  // How much steeper the slopes are drawn than they are (seen from above twice that again: there the slopes are all that
  // shows of the waves).
  float tilt = 1.5f;
  // [bigtest] The sun's glitter (Chris's big test, 2026-11-01: "the glitter in water far too much", "like a light show", most of
  // all from above at some zooms): 1 (the default) the glint worked out from the waves' true slopes, not from the steeper ones
  // drawn for the eye (`tilt`: from above three times as steep, so that facets turned far off mirrored the sun and the whole
  // sea glittered as a field of single bright pixels wherever one looked), and widened by how much the surface's slopes
  // change across a pixel (the fine ripples, the rain's roughening, a wave sample magnified: a narrow lobe on a normal that
  // turns within a pixel lit it fully or not at all), the light it throws on the whole kept: a soft path of light round the
  // sun's mirror image, the water elsewhere calm. 0: the glitter as before (viewer --ocean-glitter 0).
  int glitter = 1;
  // [relief] (Chris's second test, 2026-11-04: "Can't even tell its water gotta fix it its extremely dull now", "water lost its
  // luster") The water's own colour lit by the waves' faces: those turned toward the sun (by night the moon) take more of its
  // light and those turned away less, as the ground's slopes do, and of the sky's light a little more on the side the light
  // comes from; `relief` of it (0..1; on the whole as bright as before). From above the waves showed by nothing but their
  // foam when the sun was low or behind a cloud: the sky's mirror image is a fiftieth of what is seen there, and a low sun's
  // glint cannot reach an eye looking down. 0: as before (viewer --ocean-relief 0).
  float relief = 0.5f;
  // [foampatch] The visuals track's foam patches in the whitecaps' pattern (0: none, the procedural pattern alone, as before; 1:
  // theirs wherever their detail shows): viewer --foam-patches [share]. Laid by Water (patches, patchTurn: each patch's main
  // way in its picture, radians, from foam_patches.json) when it finds them (/remastered/env/remaster/sea_foam).
  float foamPatches = 0;
  gfx::Texture patches;
  gfx::Texture wake;  // [foamwake] the wake sheet (with the patches: OceanHullWake)
  gfx::Texture crest, churn;  // [foamloop] the crest loop (the patches' freshest band) and the wake's churn loop (Wakes::churn)
  float patchTurn[8] = {};
  // A view for checking (viewer --ocean-view n): the water shows 1 the slopes (red x, green z), 2 the foam field, 3 the
  // slopes' spread, 4 the height (red up, blue down), 5 the Jacobian, 6 [whitecaps] the whitecaps' parts, 7 [foamgrid] the
  // regions of FoamShift; 0 off.
  int view = 0;
  // [stormfoam] (Chris's second test, 2026-11-04: "storm foam looks normal but it is a bit too tame"; his picture's sea
  // about 0.05% white, a real storm's some 5-10%) How much more a storm's sea foams: by how rough it is (none up to 0.6, a
  // rain's 0.58 and every calmer sea as before; all of it at 1, a storm's), more crests break (the fold's threshold
  // 0.45 deviations lower: some one place in eight against one in eighteen), they lay their foam faster and it stays
  // fresh longer (0.72 s against 0.45), the residue lasts longer (9.5 s against 5.5) and is drawn out downwind into
  // streaks (StormStreak), the far sea's mean share of white two and a half times, and in the water's shader the foam
  // thicker (its strength 1.6 times), its streaks 2.5 times as long along the wind and dimmed less far off. 0: as
  // before (viewer --storm-foam 0); more than 1 more of all of it (up to 3).
  // [rainfoam] (Chris's test of 2026-11-13: "the foam from the rain is a bit much tone it down by like 20%" and "the foam
  // during rain starts up all uniform like a grid") `rainFoam`: what a sea that is no storm keeps of its whitecaps (a
  // rain's, showers', snow's: roughness up to 0.6; a storm's own stay as they are; 1: all, as before; viewer --rain-foam):
  // measured 19-20 % less white near and far.
  // `foamGusts`: the wind in gusts, a soft pattern of patches going with it in which the crests break a little sooner,
  // later between them, by this many of the fold's deviations from the calmest to the strongest (viewer --foam-gusts).
  // Off (0): they did not mend the grid seen from the farthest zoom (kFoam's note), and at their patches' real size one
  // place showed 42 % less white where the sea's mean was 20 % less - calm and rough patches, not the fifth less Chris
  // asked for. 0.6 was the strength tried (kGustsMore is tuned for it).
  float rainFoam = 0.8f;
  float foamGusts = 0;
  // [foamgrid] (Chris's test of 2026-11-13: "the foam during rain starts up all uniform like a grid": seen from far off the
  // crests of one square broke at the same place in every repeat of it, 180 units and 41) `foamGrid`: in a far view (the
  // foam's field's cells half a world unit and more) the foam reads the squares shifted by region (FoamShift), the waves
  // themselves as they are; close in the foam lies on its own waves as before. false: as before (viewer --foam-grid-old).
  // Its shader code is built in only while it is on (FOAM_GRID: the field's shader and the water's ocean variants, made
  // again when it is switched), so that off they are the very shaders they were (as [mirrorfine]'s and [edgesea]'s).
  bool foamGrid = true;
  // [seastrip] The ground past the map's edge where a sculpted surround is drawn there (the world says, each frame): its
  // heights as a picture, where they lie (x, z of the first sample, samples a world unit, 1 / the samples across) and the
  // world units of a 1 in it, and the same for the processor. Without one (scale 0) the map's own ground mirrored, as the land
  // is drawn there. (OceanSeaGround and RideGround in the shaders, the foam's field and BobAt alike.)
  struct Outside {
    gfx::Texture heights;
    float grid[4] = {};
    float scale = 0;
    std::function<float(float, float)> at;
  };
  Outside outside;
  float stormFoam = 0.15f;  // (2026-11-04: 0.25, about 6 % white and 30 % lace; Chris's third test, 2026-11-05: "the white a bit much: tone down by about 20-30%" -> 0.15, about 24 % lace)
  // [livewash] (Chris's second test, 2026-11-04: the white round a ship "needs to be a lot more I guess realistic right now
  // its like a barrier around the ship vs water") The hulls' wash (water.cpp, LiveWash) measured from the hull as the eye
  // sees it (what stands up out of the sea near the place, looked for along the way into the hull), not from the hulls'
  // boxes' waterline (an ellipse at the bow, a fuller one at the stern, all white inside: round a sharp bow or a rounded
  // stern a pad of white the box's shape); a thin line at rest, wider at the bow under way, torn by noise streaming aft
  // along the hull and outward from it, swelling as the waves run up the hull. False: as before (viewer --hull-wash old).
  bool liveWash = true;

  // The sea as it is now, for the log: how rough (eased), its significant wave height, the peak's length, the foam field's
  // cell.
  float Rough() const { return rough_; }
  float SignificantHeight() const { return hs_; }
  float PeakLength() const { return peak_; }
  float FoamCell() const { return foamCell_; }

  static constexpr int kN = 256;  // a square's samples a side
  static constexpr int kCascades = 3;
  static constexpr int kFoamCells = 2048;  // ([bigtest] 1024 before: on a 4K screen its square ended inside the picture)
  static constexpr int kPatchCells = 32;   // [lift] a patch's cells a side
  static constexpr int kMostPatches = 1024;
  static constexpr int kBobWaves = 640;     // [lift] the long waves kept on the processor for BobAt

 private:
  struct Constants {
    float cascade[kCascades][4];
    float wind[4];
    float foamArea[4];
    float look[4];
    float look2[4];
    float look3[4];
    float more[4];   // [stormfoam] [livewash] (oceanMore)
    float look4[4];  // [whitecaps]
    float hulls[kHulls * 3][4];  // [hulls] (AddHull's, the nearest)
    float patchTurn[2][4];       // [foampatch]
    float look5[4];              // [relief]
  };
  // [hulls] the hulls listed this frame (AddHull), and how many the shader was told of
  struct Hull {
    float x, z, fx, fz, halfLength, halfBeam, speed, waterline, slopeX, slopeZ, away;
    bool operator==(const Hull&) const = default;  // [unitwork] (its check)
  };
  std::vector<Hull> hulls_;
  int hullCount_ = 0;
  void Spectrum();  // the spectrum's numbers for this frame, from rough_ and the wind (sim_)
  // [lift] The grid's patches for this view (the quadtree walked from its root, farthest first), and the ordering of a
  // patch's triangles back to front.
  void PlaceGrid(const View& view, float reach);
  void Select(float x, float z, int level, const View& view, Vec3 eye, float reach);
  bool MakeGrid();
  void KeepBobWaves();  // the strongest long waves, when the sea has changed (BobAt)

  gfx::Device* device_;
  const MapData* map_ = nullptr;
  bool haveWater_ = false;
  float level_ = 0;
  bool tried_ = false, made_ = false;
  bool pipesTried_ = false;  // [whitecaps] (PreparePipelines)
  bool foamGridBuilt_ = false;  // [foamgrid] (the foam's field's shader made with FOAM_GRID)
  std::string pipesError_;
  gfx::Pipeline rows_, columns_, mipsNear_, mipsFar_, foam_;
  gfx::Texture rowOut_[kCascades][2];   // the row pass's four complex sums (two a texel), RGBA32F
  gfx::Texture base_[kCascades][3];     // the column pass's slope, shift and fold (no levels)
  gfx::Texture field_[kCascades][3];    // the same with their levels (what the water reads)
  gfx::Texture top_[kCascades][3];      // their level 4 (16 x 16), from which the far levels are made
  gfx::Texture foamMap_[2];
  int foamCur_ = 0;
  bool on_ = false, side_ = false, active_ = false, foamFresh_ = true, foamOutside_ = false;  // (foamOutside_: [seastrip] the field was laid with the surround's heights)
  double time_ = 0, lastTime_ = -1;
  float rough_ = -1, hs_ = 0, peak_ = 0;
  float wind_[2] = {0.915f, 0.403f};
  float foamCell_ = 0;
  int foamX_ = 0, foamZ_ = 0;
  double driftX_ = 0, driftZ_ = 0;  // [whitecaps] how far the foam has drifted since the field began (world units)
  double gustX_ = 0, gustZ_ = 0;    // [rainfoam] how far the gusts' pattern has gone with the wind
  float gridCrest_ = 0;             // [foamgrid] how far the water's crests have gone over to the shifted squares
  float foamArea_[4] = {0, 0, 0, 0};
  float sim_[16] = {};  // (the compute passes' spectrum numbers: Spectrum)
  double seaAlpha_ = 0, swellAlpha_ = 0, wp_ = 1;
  // (the spectrum's three sums, 800 steps each, kept with the numbers they were worked out from: those stand still but
  // while the sea grows or calms and when the foam's cells change size; -1: not worked out yet)
  double seaSum_ = 0, seaSumFor_ = -1, swellSum_ = -1;
  double slopes_ = 0, slopesFor_[4] = {-1, -1, -1, -1};
  float foamThreshold_ = 0.5f;
  Constants constants_ = {};
  // [lift] the grid
  struct GridConstants {
    float info[4];
    float outside[4];  // [seastrip]
    float lods[16][4];
    float nodes[kMostPatches][4];
  };
  gfx::Buffer gridVertices_, gridIndices_;
  bool gridTried_ = false;
  int gridOrder_ = 0;      // which of the eight orderings of a patch's triangles
  float rootX_ = 0, rootZ_ = 0, mapW_ = 0, mapH_ = 0;
  int rootLevel_ = 0;
  float ranges_[16] = {};
  struct Node {
    float x, z, size, level, away;
  };
  std::vector<Node> nodes_;
  GridConstants grid_ = {};
  float ride_[6][4] = {};  // (kOceanRideShaderBlock's constants)
  gfx::Texture heights_;
  float heightUnit_ = 1;
  // [lift] the long waves BobAt sums: each its wave vector, its frequency and its two halves' amplitudes (complex), kept
  // when the sea changed (keptRough_, keptWind_)
  struct BobWave {
    float kx, kz, w;
    float a0r, a0i, a1r, a1i;  // h0(k) and conj(h0(-k)), without their amplitudes
    float amp = 0, ampOpp = 0;  // [whitecaps] their amplitudes (as the sea's numbers were in ampSim_)
    int square = 0;
  };
  std::vector<BobWave> bobWaves_;
  // [whitecaps] the set chosen again a few rows of candidates a frame (KeepBobWaves), from the sea's numbers as they were
  struct BobPick {
    struct Candidate {
      float energy;
      int c, n, m;
    };
    bool running = false;
    float sim[16] = {};
    std::vector<Candidate> found;
    int square = 0, row = 0;
  };
  BobPick pick_;
  float ampSim_[16] = {};
  struct BobNow {
    float kx, kz, hr, hi;  // the wave now: h(k, t)
  };
  std::vector<BobNow> bobNow_;
  // [zoomhitch] BobAt's sums kept for the waves as they are now (bobSerial_, raised each time bobNow_ is written): a ship's
  // hull and every effect on its bones ask at the same place and size in a frame (World::RideWaves), and each sum is
  // kBobWaves waves' sines and cosines (some 13 us; a late game's navy carries thousands of effects). Asked again with the same three
  // numbers bit for bit, the sum kept is the answer, the same as working it out again. One slot per place (a newcomer takes
  // it over); BobAt is asked on the frames' thread alone.
  struct BobKept {
    uint32_t x = 0, z = 0, size = 0, serial = 0;
    float rise = 0, slopeX = 0, slopeZ = 0;
    float share = 0;  // [bobahead] (BobShare it was made with: the ground may change within the frame, World::LevelUnder)
  };
  static constexpr size_t kBobKept = 4096;
  mutable std::vector<BobKept> bobKept_;
  static size_t BobSlot(const uint32_t key[3]) {
    return (key[0] * 0x9E3779B1u ^ key[1] * 0x85EBCA77u ^ key[2] * 0xC2B2AE3Du) >> 20 & (kBobKept - 1);
  }
  float BobShare(float x, float z) const;                                     // how much of the waves lift the surface there (0..1)
  void BobSum(float x, float z, float size, float share, Bob* out) const;     // the waves summed there
  uint32_t bobSerial_ = 0;
  float keptRough_ = -1, keptWind_[2] = {0, 0}, keptHeight_ = -1;
};

}  // namespace render
