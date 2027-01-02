#include "terrain.h"

#include "cinematic.h"  // [cinematic]
#include "core/vfs.h"  // [owndecals]

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <locale>   // [m1ground]
#include <sstream>  // [m1ground]
#include <string>
#include <vector>

#include "dds.h"  // [ground mud]
#include "json.h"
#include "lighting.h"
#include "prop_looks.h"
#include "ray_scene.h"
#include "remasters.h"
#include "setons_astra_ground.h"  // [setonsastra]
#include "setons_astra_look.h"    // [setonsv123]
#include "held_off.h"  // [lean]
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kPatchQuads = 16;             // quads along one side of the grid mesh
constexpr int kLeafCells = 2 * kPatchQuads; // a level-0 node: 2 x 2 patches of one-cell quads
constexpr int kMaxLevels = 12;
constexpr int kMaxPatches = 1024;           // per draw call (the size of the shader's array)

// The blending and lighting below follow what the original game's terrain shaders compute (the looks it
// calls TTerrain and TTerrainXP), written anew:
//  - colour: the lower layer, then each stratum blended in by its mask channel (mask * 2 - 1, clamped),
//    then the upper (macro) layer by its own alpha;
//  - normal: the layers' normal maps blended by the raw mask values, then tilted from "straight up"
//    to the ground's own normal, which the map file stores as a texture;
//  - light: sun * max(0, N.L) + ambience (+ specular), scaled by the map's lighting multiplier, with the
//    "shadow fill" colour filling what the light leaves; then the water ramp tints by water depth.
//  - the look it calls TTerrainGlow (a campaign map's glowing ground) is TTerrain with one change:
//    the second stratum's picture drifts in a slow small circle, and its alpha says how much that
//    stratum glows instead of how dull it is.
const char kShader[] = R"hlsl(
cbuffer TerrainConstants : register(b1) {
  float4 mapSize;        // width, height, 1 / width, 1 / height
  float4 params;         // x: world height of the largest height value, y: 1 for the XP look, z: 1 for the glowing look,
                         // w: 1 = the ground goes on beyond the map's edge (the map mirrored)
  float4 specularColor;
  float4 albedoTile[10]; // x: repeats per world unit; y: 1 = the layer has its third map (materialMaps); [parallax] z: its depth
  float4 normalTile[9];  // x: repeats per world unit; y: 1 = +y up; [layerlooks] (albedoTile[9].y 1) z: roughness added; w: its relief times this
  float4 morph[12];      // per level: x: distance where sliding starts, y: 1 / (length of the slide)
  // deep tracks (deep_tracks.h, TrackFieldConstants): the field's levels, and per layer what kind of ground it is
  float4 tracksLevel[3];
  float4 tracksAtlas[3];
  float4 tracksInfo;     // x, y: 1 / the atlas's size; z: 1 = deep tracks are read (2: [churn] their holes dug one into another)
  float4 kindA[10];      // per layer, shares: snow, mud, sand, grass
  float4 kindB[10];      // dirt, hard ground (rock, concrete)
  float4 mudInfo;        // deep tracks' mud (MudInRuts): x 1 = the map's mud is drawn in the ruts; y its repeats per world unit
#ifdef GROUND_PARALLAX
  float4 parallax;       // [parallax] x 1 = on ([reliefsteep] 2 = on and kept on steep ground and at flat angles of view, as before); y the distance from the eye it is full within; z 1 / the length it fades out over;
                         // w how much the relief shades itself from the sun (albedoTile[n].z: each layer's depth)
#endif
#ifdef GROUND_MORE
  float4 wetInfo[10];    // [rain ground] per layer: x its wet twin's albedo's layer of materialMaps (-1: none), y its third map's,
                         // z its normal's layer of wetNormalMaps, w how readily it soaks
  float4 wetTile[10];    // [rain ground] x: the twin's repeats per world unit
  float4 more;           // x 1 = the mask's mud is drawn [ground mud]; y 1 = the wet twins are [rain ground]
#endif
#ifdef GROUND_SNOW
  float4 snowInfo;       // [snow ground] x 1 = the snow's materials are drawn; y the fresh one's repeats per world unit; z its relief
                         // (world units); w 1 = the shelter is read
  float4 snowSlice[4];   // [snow ground] fresh, drift, packed: x its albedo's layer of materialMaps, y its third map's, z its normal's
                         // of wetNormalMaps (-1: none), w its repeats per world unit; [snowthin] 4th: the thin snow's cover, x its
                         // layer of wetNormalMaps (-1: none), w its repeats per world unit
  float4 snowWind;       // [snow ground] xy the way the wind blows (unit length); z a view for checking it (MOHO64_DEBUG_SNOW); w [snowhold] how much more the steep and the exposed hold (Terrain::snowHold)
  float4 snowTune;       // [snow ground] x how much the shelter cuts the sky's light, y the trees' crowns, z the drifts' relief, w the drifts
  float4 snowBake;       // [snowbake] x 1 = the hollows' shade is read from the baked map (Terrain::snowBake, snowHollowMap)
#endif
};
cbuffer Patches : register(b2) {
  float4 patches[1024];  // x, z of the patch's corner, size of a quad, level
};

Texture2D<float> heightMap : register(t0);
Texture2D normalMap : register(t1);
Texture2D maskLow : register(t2);
Texture2D maskHigh : register(t3);
#ifndef GROUND_MORE
Texture2D waterMap : register(t4);
Texture2D waterRamp : register(t5);
#endif
Texture2D albedoMaps[10] : register(t6);
Texture2D normalMaps[9] : register(t16);
Texture2DArray materialMaps : register(t25);  // per layer: r creases' shading, g roughness, b height
// [softblend] (the visuals track, 2026-12-07, for the original maps' ground, whose masks are broad fades) A layer's share of
// the ground where its map's remap.json entry says "blend": "soft" (albedoTile's y is 2): its mask, more on the layer's high
// places and less in its hollows, most halfway through the fade. From afar, where its height goes to its mean, the mask itself
// (the other way, made for masks painted for it, squeezes the whole fade between 0.37 and 0.63 there: a hard edge).
float SoftShare(float height, float mean, float mask) { return saturate(mask + (height - mean) * 12 * mask * (1 - mask)); }
#ifdef GROUND_MORE
// [ground mud] [rain ground] (the pipelines "terrain, mud" and, with GROUND_WET, "terrain, mud and wet": the modern look only,
// whose ground does not read the water's map and ramp (the modern water colours what lies under it): their registers hold
// these)
#ifdef GROUND_SNOW
// [snow ground] the snow's shelter over the whole map (Terrain::SnowShelter): r the mask's mud (its copy), g how much of the sky
// a place sees, b the trees' crowns over it, a how it lies (0.5 level, more on a ridge, less in a hollow)
Texture2D snowShelter : register(t4);
Texture2D<float> snowHollowMap : register(t46);  // [snowbake] the hollows' shade over the map (Terrain::SnowHollow), where baked
#define MUD_MASK(uv) snowShelter.SampleLevel(samplerLinearClamp, uv, 0).r
#else
Texture2D<float> mudMaskMap : register(t4);  // the map's painted mud over the whole map: 0 none .. 1 all mud
#define MUD_MASK(uv) mudMaskMap.SampleGrad(samplerLinearClamp, uv, stepX * mapSize.zw, stepY * mapSize.zw)
#endif
#if defined(GROUND_WET) || defined(GROUND_SNOW)
Texture2DArray wetNormalMaps : register(t5);  // the wet twins' normals (two channels, +y up), by wetInfo[n].z ([snow ground] and the snow's)
#endif
// (what the layers' sums leave for the mud, the deep tracks and the light: the layers' height as they are laid, how much
// of each layer has gone over to its twin, the slow patches the ground soaks in, how much of the pixel is the mask's mud and
// its colour on the whole, how much of the relief the mud leaves standing)
static float groundHeight = 0.5;
static float wetT[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static float wetPatch = 0;
static float groundMud = 0;
static float3 groundMudAverage = 0;
static float reliefKept = 1;
#endif

float HeightAt(int2 c) {
  c = clamp(c, int2(0, 0), int2(mapSize.xy));
  return heightMap.Load(int3(c, 0)) * params.x;
}
float HeightBilinear(float2 p) {
  p = MirrorUv(p * mapSize.zw) * mapSize.xy;  // (beyond the map: the map mirrored; on it: as it is)
  float2 f = floor(p);
  float2 t = p - f;
  int2 c = int2(f);
  float a = HeightAt(c), b = HeightAt(c + int2(1, 0)), d = HeightAt(c + int2(0, 1)), e = HeightAt(c + int2(1, 1));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}

struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
};

VOut VS(float2 grid : POSITION, uint instance : SV_InstanceID) {
  float4 patch = patches[instance];
  float2 p0 = patch.xy + grid * patch.z;
  if (params.w < 0.5) p0 = min(p0, mapSize.xy);
  float h0 = HeightBilinear(p0);
  // slide the odd vertices onto their even neighbours as this level's range runs out
  float4 m = morph[int(patch.w)];
  float k = saturate((distance(float3(p0.x, h0, p0.y), cameraPosition) - m.x) * m.y);
  float2 odd = frac(grid * 0.5) * 2.0;
  float2 p = patch.xy + (grid - odd * k) * patch.z;
  if (params.w < 0.5) p = min(p, mapSize.xy);
  VOut o;
  o.world = float3(p.x, HeightBilinear(p), p.y);
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}

// A layer's normal map as read: x, y, z from red, green, blue (from 0..1 to -1..1). A two-channel one (BC5,
// whose blue reads 0, which no three-channel normal map has: its z would point down) gets z from x and y.
// `up`: a remastered material's normal (two channels, +y toward the top of its texture): its y turned to the stock
// layers' way
float4 LayerNormal(float4 raw, float up) {
  float4 n = raw * 2 - 1;
  if (raw.b < 0.002) n.z = sqrt(saturate(1 - dot(n.xy, n.xy)));
  if (up > 0.5) n.y = -n.y;
  return n;
}

#ifdef SURFACE_DEEP_TRACKS
// [mud ruts] The map's mud material (Terrain::mudRuts; the ground's pass binds them, kMudSlot): albedo, normal (two
// channels, +y up), and creases, roughness, height as the layers' third maps.
Texture2D mudAlbedo : register(t41);
Texture2D mudNormal : register(t42);
Texture2D mudMaterial : register(t43);
// Its three maps at a place, read twice and joined so that its repeats do not show: at its own size, and a third
// larger, turned and shifted; which of the two shows goes by patches of a slow noise, their edges by the mud's own
// height (its ridges come through first). `n`: its normal's x and z (the layers' way: along world x and z).
void MudRead(float2 xz, float2 stepX, float2 stepY, out float3 albedo, out float3 arh, out float2 n, out float lod) {
  float s = mudInfo.y;
  const float2x2 turn = float2x2(0.8253, -0.5646, 0.5646, 0.8253);  // (34 degrees)
  float2 uvA = xz * s, uvB = mul(turn, xz) * (s * 0.77) + float2(0.37, 0.71);
  float2 aX = stepX * s, aY = stepY * s, bX = mul(turn, stepX) * (s * 0.77), bY = mul(turn, stepY) * (s * 0.77);
  float3 albedoA = mudAlbedo.SampleGrad(samplerAniso, uvA, aX, aY).rgb, albedoB = mudAlbedo.SampleGrad(samplerAniso, uvB, bX, bY).rgb;
  float3 arhA = mudMaterial.SampleGrad(samplerAniso, uvA, aX, aY).rgb, arhB = mudMaterial.SampleGrad(samplerAniso, uvB, bX, bY).rgb;
  float2 nA = LayerNormal(mudNormal.SampleGrad(samplerAniso, uvA, aX, aY), 1).xy, nB = LayerNormal(mudNormal.SampleGrad(samplerAniso, uvB, bX, bY), 1).xy;
  nB = mul(nB, turn);  // (the turned reading's slopes turned back to the world's axes)
  float b = saturate((CloudNoise(float3(xz * (s * 0.35), 4.2)) - 0.5) * 3 + 0.5);
  float ha = arhA.b + (1 - b) * 1.5, hb = arhB.b + b * 1.5, top = max(ha, hb) - 0.3;
  float wa = max(ha - top, 0), wb = max(hb - top, 0), k = wb / max(wa + wb, 1e-4);
  albedo = lerp(albedoA, albedoB, k);
  arh = lerp(arhA, arhB, k);
  n = lerp(nA, nB, k);
  uint w, h, levels;
  mudNormal.GetDimensions(0, w, h, levels);
  lod = log2(max(max(length(aX), length(aY)) * float(w), 1));
}
// The mud in the ruts: where the ground is mud by its kind (`kind`, the layers' given share of it), in the troughs
// (`t`) and less on their berms (`q`), the map's mud in place of the pressed ground's smooth average, with its own
// small shapes, creases and roughness: when dry a quarter of it, in the hollows of its picture (dark dry mud, matt),
// when wet all of it (glossy; the ruts' standing water lies on it as before). Its albedo as the visuals session made
// it (wet mud: the soil's x 0.55 in linear light; the weather wets it further as all ground, lighting.h).
// Put in once DeepTracksOn has done all its own sums, so that where there is none they are done exactly as before:
// as if before its darkening by kind (`dark`, which `darkened` is the ground after), its wear (`worn`), the shade of
// its walls (`open`) and its relief (`tilt`), which it is given here as the pressed ground was there. Its roughness is
// kept through the weather's (lighting.h: deepGloss).
void MudInRuts(float2 xz, float2 stepX, float2 stepY, float3 base, float kind, float t, float q, float wet, float2 tilt, float3 dark,
               float3 darkened, float worn, float open, inout float3 albedo, inout float3 N, inout float roughness, inout float creases) {
  float want = kind * saturate(t * 1.6 + q * 0.5) * lerp(0.25, 1, wet);
  if (want < 0.01) return;
  float3 colour, arh;
  float2 n;
  float lod;
  MudRead(xz, stepX, stepY, colour, arh, n, lod);
  float share = saturate((want * 1.35 - arh.b) / 0.35);  // (its hollows first)
  if (share <= 0) return;
  float3 a = lerp(darkened, colour * dark, share);
  albedo = lerp(a, dot(a, float3(0.3, 0.6, 0.1)) * float3(1.25, 0.95, 0.68), worn * 0.8);  // (worn as DeepTracksOn wears)
  // (dry: matt; wet: its own, a little rougher than the scan says: at its full gloss its hollows glint in specks)
  float rough = lerp(0.7 + 0.5 * arh.g, lerp(arh.g, 0.6, 0.3), wet);
  rough = sqrt(rough * rough + 0.1 * saturate(lod / 4));  // (its small shapes a pixel takes in: rougher, no sparkle)
  roughness = lerp(roughness, rough, share);
  deepGloss = float2(rough, share);
  creases = lerp(creases, arh.r * open, share);
  // its normal as the layers' are put on the ground's (Ground below), with the trough's relief
  float3 detail = float3(n.x, sqrt(saturate(1 - dot(n, n))), n.y);
  float3 h = normalize(base + float3(0, 1, 0));
  float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
  float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
  float3 M = float3(dot(detail, axisX), dot(detail, SlopeUp(base)), dot(detail, axisZ));
  N = normalize(lerp(N, normalize(M - float3(tilt.x, 0, tilt.y)), share));
}
// Deep tracks (deep_tracks.h): a level of the field read at a place (r how much is pressed down, g pushed up; [dents] b
// the shell holes' height, world units), one bilinear reading; a wrapping level by the place's texel within its width
// (its copied edges make the reading across the wrap right), the map's level clamped.
float3 TrackTap(int level, float2 xz) {
  float4 L = tracksLevel[level], A = tracksAtlas[level];
  float2 s = xz * L.z;
  float2 c = A.z > 0.5 ? s - L.w * floor(s / L.w) : clamp(s, 0.5, L.w - 0.5);
  return tracksMap.SampleLevel(samplerLinearClamp, (A.xy + c) * tracksInfo.xy, 0).rgb;
}
// [dents] (what the holes leave for the light: how much of the sun their own walls hide here, Ground)
static float deepShade = 1;
// How far inside a level's window a place is, in its texels (negative: outside).
float TrackInside(int level, float2 xz) {
  float4 L = tracksLevel[level];
  float2 s = xz * L.z - L.xy;
  return L.w > 0 ? min(min(s.x, s.y), min(L.w - s.x, L.w - s.y)) : -1;
}
// What the amounts come to: how deep the trough is (0..1, more passes deeper but never past the ground's
// most), and the berm beside it (none where it is pressed down).
float2 TrackShape(float2 pressed) {
  float t = 1 - exp(-1.5 * pressed.x);
  return float2(t, (1 - exp(-1.5 * pressed.y)) * (1 - t));
}
// A level's trough and berm round a place, and how they slope (per world unit: x, z of the trough's; of the
// berm's), from the readings a texel to either side. [dents] `dent`: the holes' height there, and its slope along x, z.
void TrackLevel(int level, float2 xz, out float2 shape, out float4 slope, out float3 dent) {
  float e = tracksAtlas[level].w;
  float3 ra = TrackTap(level, xz + float2(e, 0)), rb = TrackTap(level, xz - float2(e, 0));
  float3 rc = TrackTap(level, xz + float2(0, e)), rd = TrackTap(level, xz - float2(0, e));
  float2 a = TrackShape(ra.xy), b = TrackShape(rb.xy), c = TrackShape(rc.xy), d = TrackShape(rd.xy);
  shape = (a + b + c + d) * 0.25;
  slope = float4(a.x - b.x, c.x - d.x, a.y - b.y, c.y - d.y) / (2 * e);
  dent = float3((ra.z + rb.z + rc.z + rd.z) * 0.25, float2(ra.z - rb.z, rc.z - rd.z) / (2 * e));
}
// [dents] How much of the shell holes' depth the ground holds, by its kinds (each a share, as DeepTracksOn blends them): a
// snow layer all of it, mud nearly, sand 0.7, dirt 0.6, grass 0.55, rock none (dirt counts as mud as the ground gets wet).
float DentSoftOf(float4 kA, float4 kB) {
  float wet = saturate(weather.x);
  float snow = kA.x, mud = kA.y + kB.x * wet * 0.8, sand = kA.z, grass = kA.w, dirt = kB.x * (1 - wet * 0.8), hard = kB.y;
  return (snow + mud * 0.95 + sand * 0.7 + dirt * 0.6 + grass * 0.55) / max(snow + mud + sand + grass + dirt + hard, 1e-3);
}
// [dents] The holes seen at a slant: the place the eye's ray meets them at (their relief by `soft`, DentSoftOf), for the
// layers' pictures and the field to be read there, so that a hole's near wall hides part of its bottom and its far wall
// shows whole, as a hole's do (without it, from the side the sun lights it from, a hole reads as a mound). Down the ray
// from a little over the lips to deeper than the deepest hole in twelve steps, then the crossing between the last two;
// as much as their relief shows (as DeepTracksOn). Nowhere near a hole: one reading of the field.
float2 DentParallax(float3 world, float2 stepX, float2 stepY, float soft) {
  float2 xz = world.xz;
  float pixel = max(length(stepX), length(stepY));
  float e0 = tracksAtlas[0].w, e1 = tracksAtlas[1].w;
  float w0 = saturate((TrackInside(0, xz) - 8) / 96) * saturate((2.5 * e0 - pixel) / (1.5 * e0));
  float in1 = TrackInside(1, xz);
  float seen = w0 + (1 - w0) * saturate((in1 - 8) / 96) * saturate((10 * e1 - pixel) / (5 * e1));
  [branch] if (seen <= 0 || soft <= 0.01) return xz;
  int lv = w0 > 0.5 ? 0 : 1;
  float k = soft * seen;
  [branch] if (abs(TrackTap(lv, xz).z) * k < 0.003) return xz;
  float3 V = normalize(world - cameraPosition);
  float2 along = V.xz / max(-V.y, 0.3);  // (its way over the ground per unit it goes down)
  float top = 0.3 * k, bottom = -1.0 * k;
  int steps = 12;
  // [churn] (DeepTracks::churnedHoles: the holes dug one into another go down to two world units, DeepTracks::kDeepestHole,
  // and a large shell's lip stands half a unit high: from over the highest lip to under the deepest hole, in steps as
  // fine as before. Added up, as before, a large hole's bottom below one unit was cut off flat here.)
  if (tracksInfo.z > 1.5) top = 0.55 * k, bottom = -2.1 * k, steps = 24;
  float lastY = top, lastGap = top - TrackTap(lv, xz - along * top).z * k, y = top, gap = lastGap;
  [loop] for (int s = 1; s <= steps && gap > 0; ++s) {
    lastY = y, lastGap = gap;
    y = lerp(top, bottom, s / float(steps));
    gap = y - TrackTap(lv, xz - along * y).z * k;
  }
  if (gap > 0) return xz - along * y;
  float hit = lerp(lastY, y, lastGap / max(lastGap - gap, 1e-6));
  return xz - along * hit;
}
// The layers' average colour here (each layer's smallest level, blended as the layers are; the upper layer as it is
// here): what the ground pressed smooth comes to, its small shapes pressed out of it.
float3 LayersAverage(float4 low, float4 high, float4 upper) {
  #define AVERAGE(n) albedoMaps[n].SampleLevel(samplerLinear, float2(0.5, 0.5), 16).rgb
  float3 a = AVERAGE(0);
  a = lerp(a, AVERAGE(1), low.x);
  a = lerp(a, AVERAGE(2), low.y);
  a = lerp(a, AVERAGE(3), low.z);
  a = lerp(a, AVERAGE(4), low.w);
  a = lerp(a, AVERAGE(5), high.x);
  a = lerp(a, AVERAGE(6), high.y);
  a = lerp(a, AVERAGE(7), high.z);
  a = lerp(a, AVERAGE(8), high.w);
  #undef AVERAGE
  return lerp(a, upper.rgb, upper.a);
}
// The ground where it is pressed, by what kind of ground it is (its layers' kinds blended as their colours are):
//   snow (a layer of it): deep troughs, a berm of pushed snow, the bottom packed, greyer, bluer and smoother;
//   mud: dark wet ruts, sheen, water standing in them when the ground is wet (dirt turns to mud in the wet);
//   sand: soft ruts, the berm beside them lighter (dry, loose sand pushed up);
//   grass: pressed flat and crushed, darker and browner (the ground cover lies down along them, grass.cpp), the earth
//   showing where many pass;
//   dirt: compacted, darker, smooth, the loose earth pushed up beside; hard ground (rock, concrete): only scuffed.
// Down in a trough the ground is pressed smooth: its colour goes toward the layers' average and its own small
// shapes (the layers' normals) toward the ground's (`base`), so that a track reads as a smooth band in a pebbly or
// grassy ground; the trough's walls keep part of the sky from its bottom (`creases`). Relief by the normal; it shows
// where the level's texels are not much smaller than a pixel and fades beyond (from far, only the map-wide level's
// darkening of the way trodden). The snow that lies by the weather is pressed in ModernLight (lighting.h), from what
// this leaves in deepTrack.
void DeepTracksOn(float2 xz, float2 stepX, float2 stepY, float4 low, float4 high, float4 upper, float3 base, inout float3 albedo, inout float3 N,
                  inout float roughness, inout float creases) {
  float pixel = max(length(stepX), length(stepY));  // (world units a pixel spans here)
  float in0 = TrackInside(0, xz), in1 = TrackInside(1, xz);
  float w0 = saturate((in0 - 8) / 96) * saturate((2.5 * tracksAtlas[0].w - pixel) / (1.5 * tracksAtlas[0].w));
  float w1 = saturate((in1 - 8) / 96) * saturate((2.5 * tracksAtlas[1].w - pixel) / (1.5 * tracksAtlas[1].w));
  // [dents] the holes' relief shows farther out than the ruts' (they are wider than a texel of level 1 by far): full until a
  // pixel spans five of its texels, gone at ten
  float wd1 = saturate((in1 - 8) / 96) * saturate((10 * tracksAtlas[1].w - pixel) / (5 * tracksAtlas[1].w));
  float3 c0 = 0, c1 = 0;
  [branch] if (w0 > 0) c0 = TrackTap(0, xz);
  [branch] if (w0 < 1 && max(w1, wd1) > 0) c1 = TrackTap(1, xz);
  float3 c2 = TrackTap(2, xz);
  [branch] if (tracksInfo.w > 0.5 && tracksInfo.w < 1.5) {  // (a view for checking them: MOHO64_DEBUG_TRACKS=2)
    albedo = float3(saturate(lerp(c1.x, c0.x, w0)), saturate(lerp(c1.y, c0.y, w0)), w0 > 0 ? 0.6 : w1 > 0 ? 0.3 : 0) + float3(c2.x, 0, 0);
    albedo += float3(1, 0, 1) * saturate(-lerp(c1.z, c0.z, w0) * 4);  // ([dents] the holes magenta)
    return;
  }
  float2 c1t = w1 > 0 ? c1.xy : 0;  // (the ruts' as before: level 1's read only where their relief shows)
  if (max(max(max(c0.x + c0.y, c1t.x + c1t.y), c2.x), max(max(abs(c0.z), abs(c1.z)), abs(c2.z))) < 0.004) return;  // (nothing pressed here: most of the ground)
  float2 shape = 0, s1 = 0;
  float4 slope = 0, g1 = 0;
  float3 d0 = 0, d1 = 0;
  [branch] if (w0 > 0) TrackLevel(0, xz, shape, slope, d0);
  [branch] if (w0 < 1 && max(w1, wd1) > 0) TrackLevel(1, xz, s1, g1, d1);
  if (w1 <= 0) {
    s1 = 0;
    g1 = 0;
  }
  shape = lerp(s1, shape, w0);
  slope = lerp(g1, slope, w0);
  float raw = lerp(c1.x, c0.x, w0);              // (how often it has been pressed: heavy traffic)
  float relief = w0 + (1 - w0) * w1;             // (how much of the relief shows)
  float far = TrackShape(c2.xy).x * 0.6;         // (the map's level: the way trodden, without relief)
  float t = lerp(far, shape.x, relief), q = shape.y * relief;
  // the kind of ground
  float4 kA = kindA[0], kB = kindB[0];
  #define KIND(n, w) { kA = lerp(kA, kindA[n], w); kB = lerp(kB, kindB[n], w); }
  KIND(1, low.x) KIND(2, low.y) KIND(3, low.z) KIND(4, low.w) KIND(5, high.x) KIND(6, high.y) KIND(7, high.z) KIND(8, high.w)
  #undef KIND
#ifdef GROUND_MORE
  // [ground mud] where the mask's mud lies, the ground is mud
  kA = lerp(kA, float4(0, 1, 0, 0), groundMud);
  kB = lerp(kB, 0, groundMud);
#endif
  float wet = saturate(weather.x);
  float snow = kA.x, mud = kA.y + kB.x * wet * 0.8, sand = kA.z, grass = kA.w, dirt = kB.x * (1 - wet * 0.8), hard = kB.y;
  float sum = max(snow + mud + sand + grass + dirt + hard, 1e-3);
  snow /= sum, mud /= sum, sand /= sum, grass /= sum, dirt /= sum, hard /= sum;
  // per kind: how deep a full trough is (world units: somewhat deeper than true to the units' size, so that it reads
  // from the game's height), how high its berm against that, how much of the ground's own small shapes and colour
  // the pressing smooths out, the colour down in it and on the berm, and how much its walls hide of the sky
  // ([dents] snow and mud deeper than they were, 0.07 and 0.05: the soft layer holds a track sunk well into it)
  float depth = snow * 0.09 + mud * 0.065 + sand * 0.04 + grass * 0.03 + dirt * 0.03 + hard * 0.003;
  float berm = snow * 0.7 + mud * 0.6 + sand * 0.9 + grass * 0.25 + dirt * 0.45;
  float smooth = snow * 0.6 + mud * 0.8 + sand * 0.7 + grass * 0.35 + dirt * 0.75 + hard * 0.1;
  float3 down = snow * float3(0.86, 0.89, 0.95) + mud * float3(0.5, 0.47, 0.44) + sand * float3(0.86, 0.84, 0.8) + grass * float3(0.68, 0.64, 0.46) +
                dirt * float3(0.7, 0.67, 0.64) + hard * 0.93;
  float3 up = snow * 1.05 + mud * float3(0.86, 0.84, 0.82) + sand * 1.1 + grass * float3(0.92, 0.9, 0.82) + dirt * 1.08 + hard * 1.0;
  float shade = snow * 0.5 + mud * 0.45 + sand * 0.4 + grass * 0.35 + dirt * 0.35;
  // [dents] the shell holes: their height here and its slope, by the finest level that holds the place (from afar the map's
  // level's height alone, without relief). Soft ground holds them as the field has them (a snow layer, mud), firmer
  // ground less (sand, dirt, grass), rock not at all. Down in a hole its walls hide part of the sky, and with the sun low
  // part of the sun (the wall toward the sun shades the bottom, the far wall is lit); the earth torn open in it is darker
  // (through a snow layer, the ground under it); wet mud's water gathers at its bottom; the earth thrown out over its lip
  // darkens the ground round it a little. (Where there is no hole, all below is as it was.)
  float seen = w0 + (1 - w0) * wd1;              // (how much of their relief shows)
  float3 dent = lerp(d1, d0, w0);
  float soft = snow + mud * 0.95 + sand * 0.7 + dirt * 0.6 + grass * 0.55;
  float holeRaw = lerp(c2.z, dent.x, seen);       // (world units, below the ground negative: as the field has it)
  float hole = holeRaw * soft;
  float2 gd = dent.yz * (seen * soft);
  float pit = smoothstep(0, 0.25, -hole), heap = saturate(hole / 0.05);
  [branch] if (holeRaw < -0.01 && seen > 0 && sunDirection.y > 0) {
    float rise = dot(sunDirection, base);
    [branch] if (rise > 0.02) {
      // (up the sun's ray from the bottom over the ground's own slope, five steps to a little over the hole's depth; a
      // snowy day's holes as deep as the snow's, lighting.h)
      float lit = max(soft, saturate(weather.y * 2)), here = holeRaw * lit, most = 0;
      float2 toSun = (sunDirection.xz - base.xz * rise) / max(rise, 0.15);
      int lv = w0 > 0.5 ? 0 : 1;
      [loop] for (int j = 1; j <= 5; ++j) {
        float climb = -here * 1.4 * j / 5;
        most = max(most, TrackTap(lv, xz + toSun * climb).z * lit - (here + climb));
      }
      // (on a snowy day a quarter of the sun kept: the light off the walls round it; the blue of the sky's a tint)
      deepShade = lerp(1, saturate(1 - most / (0.2 * -here + 0.01)), lerp(1, 0.75, saturate(weather.y * 2)) * seen);
    }
  }
  // pressed smooth: its colour and small shapes toward the average and the ground's own slope
  float flat = smooth * saturate(t * 1.4) * relief;
#ifdef GROUND_MORE
  albedo = lerp(albedo, lerp(LayersAverage(low, high, upper), groundMudAverage, groundMud), flat * 0.85);  // [ground mud] (in it, the mud's)
#else
  albedo = lerp(albedo, LayersAverage(low, high, upper), flat * 0.85);
#endif
  N = normalize(lerp(N, base, flat * 0.9));
  creases = lerp(creases, 1, flat * 0.8);
  // the trough and berm's relief, the colours down in it and up on the berm
  float2 g = depth * (-slope.xy + berm * slope.zw) * relief + gd;  // ([dents] and the holes')
  N = normalize(N - float3(g.x, 0, g.y));
  float3 dark = lerp(1, down, t) * lerp(1, up, q);
  albedo *= dark;
  // [dents] (the earth torn open, and thrown out)
  float3 churn = snow * float3(0.5, 0.47, 0.45) + mud * 0.7 + sand * 0.82 + grass * float3(0.58, 0.5, 0.4) + dirt * 0.68 + hard;
  albedo *= lerp(1, churn, pit) * lerp(1, churn * 0.35 + 0.65, heap);
  float3 darkened = albedo;  // [mud ruts] (for MudInRuts)
  // grass worn through to the earth where many have passed
  float worn = smoothstep(1.5, 5.0, raw) * relief * grass;
  float grey = dot(albedo, float3(0.3, 0.6, 0.1));
  albedo = lerp(albedo, grey * float3(1.25, 0.95, 0.68), worn * 0.8);
  // packed snow, flattened grass and wet mud smoother; water standing in the ruts of wet mud (taken as a puddle,
  // lighting.h)
  roughness = lerp(roughness, 0.45, t * snow);
  roughness = lerp(roughness, 0.6, t * grass * (1 - worn));
  roughness = lerp(roughness, lerp(0.5, 0.25, wet), t * mud);
  deepWater = smoothstep(0.4, 0.8, t) * saturate(mud * 1.5) * saturate(wet * 1.5 - 0.2);
  deepWater = max(deepWater, smoothstep(0.1, 0.22, -hole) * saturate(mud * 1.5) * saturate(wet * 1.5 - 0.2));  // [dents]
  float open = (1 - shade * t * relief) * (1 - 0.45 * pit);  // ([dents] a hole's walls)
  creases *= open;
  // [mud ruts] where the ground is mud by its kind, the map's own mud in place of the pressed ground's smooth average
  // (MudInRuts: last, so that without it the sums above are as they were) ([dents] in the holes too)
  [branch] if (mudInfo.x > 0.5 && kA.y > 0.01)
    MudInRuts(xz, stepX, stepY, base, saturate(kA.y), max(t, pit), q, wet, g, dark, darkened, worn, open, albedo, N, roughness, creases);
  deepTrack = float4(t, q, relief, 1);
  deepSlope = slope * relief;
  // [dents] for the lying snow (lighting.h): the holes' slope as the snow holds them, how much is a hole, how much soil was
  // thrown out over it
  float pitRaw = smoothstep(0, 0.1, -holeRaw), heapRaw = saturate(holeRaw / 0.05);
  deepDent = float4(dent.yz * seen, pitRaw, heapRaw);
  if (tracksInfo.w > 1.5) albedo = float3(t + pitRaw, q + heapRaw, relief * 0.5);  // (MOHO64_DEBUG_TRACKS=3; [dents] the holes red, their lips green)
}
#endif

#ifdef GROUND_WET
// [rain ground] How much of layer n has gone over to its wet twin here (0 dry .. 1 wet). As the weather's wetness times how
// readily the layer soaks (wetInfo[n].w) rises, the layer's hollows go first (`h`, its third map's height here) and its
// high places last, in patches (wetPatch, a slow noise, so that a stretch of ground does not turn all at once), with a
// thin edge between; as it dries, back the same way, the hollows last.
float WetShare(int n, float h) {
  [branch] if (more.y < 0.5 || wetInfo[n].x < 0) return 0;
  float level = saturate(weather.x * wetInfo[n].w);
  return saturate((level * 1.15 - (h * 0.8 + wetPatch * 0.2)) / 0.06);
}
// Layer n's creases and roughness from its third map `m` as read (whose height says how much of it has gone over: wetT[n]),
// with its twin's where it has; the twin's third map read only there. (A wet scan's roughness is low in places: where its
// small shapes are smaller than a pixel it is taken rougher, so that their glints do not sparkle, as the ruts' mud.)
float2 WetMatter(int n, float3 m, float2 xz, float2 stepX, float2 stepY) {
  float t = WetShare(n, m.b);
  wetT[n] = t;
  [branch] if (t <= 0) return m.rg;
  float s = wetTile[n].x;
  float2 w = materialMaps.SampleGrad(samplerAniso, float3(xz * s, wetInfo[n].y), stepX * s, stepY * s).rg;
  uint width, height, layers, levels;
  materialMaps.GetDimensions(0, width, height, layers, levels);
  float lod = log2(max(max(length(stepX), length(stepY)) * s * float(width), 1));
  w.y = sqrt(w.y * w.y + 0.1 * saturate(lod / 4));
  return lerp(m.rg, w, t);
}
// Layer n's albedo from its own texture (`dry`) or its twin's (in materialMaps), both read only on the edge between them.
float4 WetAlbedo(Texture2D dry, int n, float2 xz, float2 stepX, float2 stepY) {
  float t = wetT[n], s = albedoTile[n].x;
  float4 a = 0;
  [branch] if (t < 1) a = dry.SampleGrad(samplerAniso, xz * s, stepX * s, stepY * s);
  [branch] if (t > 0) {
    float w = wetTile[n].x;
    a = lerp(a, materialMaps.SampleGrad(samplerAniso, float3(xz * w, wetInfo[n].x), stepX * w, stepY * w), t);
  }
  return a;
}
// Its normal likewise (as Ground's NORMAL reads a layer's).
float4 WetNormal(Texture2D dry, int n, float2 xz, float2 stepX, float2 stepY) {
  float t = wetT[n], s = normalTile[n].x;
  float4 v = 0;
  [branch] if (t < 1) v = LayerNormal(dry.SampleGrad(samplerAniso, xz * s, stepX * s, stepY * s), normalTile[n].y);
  [branch] if (t > 0) {
    float w = wetTile[n].x;
    v = lerp(v, LayerNormal(wetNormalMaps.SampleGrad(samplerAniso, float3(xz * w, wetInfo[n].z), stepX * w, stepY * w), 1), t);
  }
  return v;
}
#endif

#ifdef GROUND_MORE
// [ground mud] Dried mud's cracks at a place of the mud's picture (`uv`: in its repeats; some thirty plates across a repeat,
// a hand's breadth each, cut by a jittered grid's nearest points, their borders made wavy by a slow noise): x how much of
// the pixel is a crack (its gap, of a width that wanders along it, smoothed over the pixel's width in plates, `fw`; where
// the gaps are thinner than a pixel, their share of the ground), y how near the plate's rim the place is, z the plate's own
// shade (0..1). `tilt`: the rims curling up toward the cracks, as a slope along the picture's u and v (the world's x, z).
float3 MudCracks(float2 uv, float fw, out float2 tilt) {
  float2 p = uv * 30;
  p += (float2(CloudNoise(float3(p * 0.21, 1.7)), CloudNoise(float3(p * 0.21, 5.3))) - 0.5) * 0.7;
  float2 cell = floor(p), f = p - cell;
  float d1 = 9, d2 = 9;
  float2 g1 = 0, g2 = 0, c1 = 0;
  [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x) {
      float2 o = float2(x, y), c = cell + o;
      uint2 q = uint2(int2(c) + 65536);
      uint k = q.x * 0x8da6b343u ^ q.y * 0xd8163841u;
      k ^= k >> 13;
      k *= 0x2c1b3c6du;
      k ^= k >> 12;
      float2 r = o + 0.15 + 0.7 * float2(k & 0xffffu, k >> 16) / 65535.0 - f;
      float d = dot(r, r);
      if (d < d1) {
        d2 = d1, g2 = g1;
        d1 = d, g1 = r, c1 = c;
      } else if (d < d2) {
        d2 = d, g2 = r;
      }
    }
  float2 across = normalize(g2 - g1 + 1e-5);  // (from the place's plate toward its neighbour)
  float edge = dot(0.5 * (g1 + g2), across);  // (how far the place is from the border between them, in plates)
  float w = 0.03 * (0.2 + 1.6 * CloudNoise(float3(p * 0.45, 2.9)));  // (some cracks barely open, some gaping)
  float aa = max(fw, 1e-4);
  float gap = saturate((w - edge) / aa + 0.5);
  float crack = lerp(3.7 * w, gap, saturate(2.5 * w / aa));
  float rim = smoothstep(5 * w, w, edge) * saturate(1.5 - fw * 6);
  tilt = -across * (rim * 0.25 * (1 - gap));
  uint2 qc = uint2(int2(c1) + 65536);
  uint s = qc.x * 0x9e3779b1u ^ qc.y * 0x85ebca77u;
  s ^= s >> 15;
  s *= 0x2c1b3c6du;
  return float3(crack, rim, float(s >> 16) / 65535.0);
}
// [ground mud] The map's painted mud (Terrain::mudMask). `m`: the mask's weight here (read once a pixel, in Ground). The mud
// material (MudRead, as the ruts read it) is laid over the layers by it, the ground's hollows first (the layers' height as
// they are laid, groundHeight) and its own (its third map's height): a soft weight gives an uneven edge of mud lying
// between the stones and clods, not a fade. Rain raises it a little (the wet soil at its edge goes over to mud). Mud holds
// water: it stays wet until the ground is about half dry. Wet it is as the visuals session made it (dark, glossy: its own
// roughness, a little rougher, as the ruts' mud), and still water gathers in its low places (its picture's hollows, in slow
// patches; not on steep banks) as the wetness rises, drying back the same way. Dry it is paler (the
// visuals session's wet mud is the soil's x 0.55 in linear light: back by about that), a little greyer and matt, and where
// it lies thick it cracks into plates whose rims curl up a little. Its normal is put on the ground's as the layers' are.
// It leaves how much of the pixel it covers and its colour on the whole for the deep tracks (groundMud, groundMudAverage).
float3 MudPale(float3 c) {
  c *= 1.3;
  return lerp(c, dot(c, float3(0.3, 0.59, 0.11)) * float3(1.04, 1.0, 0.93), 0.3);
}
void MudLayer(float2 xz, float2 stepX, float2 stepY, float3 base, float m, inout float3 albedo, inout float3 N, inout float roughness,
              inout float creases) {
  float wet = saturate(weather.x);
  m = saturate(m * (1 + 0.35 * wet));
  float3 colour, arh;
  float2 n;
  float lod;
  MudRead(xz, stepX, stepY, colour, arh, n, lod);
  float share = saturate((0.5 * (1 - groundHeight) + 0.5 * (1 - arh.b) + m * 1.35 - 1) / 0.35);
  [branch] if (share <= 0) return;
  float moist = saturate(wet * 1.6);
  float3 c = lerp(MudPale(colour), colour, moist);
  float3 average = mudAlbedo.SampleLevel(samplerLinear, float2(0.5, 0.5), 16).rgb;
  groundMudAverage = lerp(MudPale(average), average, moist);
  // dry and thick: cracked into plates (each a shade of its own), the cracks dark and hiding the sky; in patches, on the
  // mud's higher crust (its hollows stay smooth)
  float crust = saturate((arh.b - 0.25) * 2.5 + (CloudNoise(float3(xz * 0.35, 7.7)) - 0.4) * 1.5);
  float dry = saturate(1 - moist / 0.4) * smoothstep(0.5, 0.95, share) * smoothstep(0.35, 0.75, m) * crust;
  float2 tilt = 0;
  float crack = 0;
  [branch] if (dry > 0) {
    float3 k = MudCracks(xz * mudInfo.y, max(length(stepX), length(stepY)) * mudInfo.y * 30, tilt);
    crack = k.x * dry;
    c *= (1 - 0.4 * crack) * (1 + (k.z - 0.5) * 0.1 * dry);
    tilt *= dry;
  }
  albedo = lerp(albedo, c, share);
  float rough = lerp(saturate(0.75 + 0.35 * arh.g), lerp(arh.g, 0.6, 0.3), moist);
  rough = sqrt(rough * rough + 0.1 * saturate(lod / 4));  // (its small shapes a pixel takes in: rougher, no sparkle)
  roughness = lerp(roughness, rough, share);
  creases = lerp(creases, arh.r * (1 - 0.7 * crack), share);
  n += tilt;
  float3 detail = float3(n.x, sqrt(saturate(1 - dot(n, n))), n.y);
  float3 h = normalize(base + float3(0, 1, 0));
  float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
  float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
  N = normalize(lerp(N, float3(dot(detail, axisX), dot(detail, SlopeUp(base)), dot(detail, axisZ)), share));
  groundMud = share;
  // still water in its low places: level, darker, a mirror that lets in all the sky (laid here and kept through the weather's
  // gloss with the mud's, deepGloss in Ground: lighting.h's own puddles are taken back toward the wet ground's roughness)
  float level = wet * share * smoothstep(0.3, 0.9, m);
  [branch] if (level > 0) {
    float pool = 0.6 * (1 - arh.b) + 0.4 * CloudNoise(float3(xz * 0.55, 9.2));
    float p = smoothstep(1.02 - 0.42 * level, 1.08 - 0.42 * level, pool) * smoothstep(0.75, 0.9, base.y);
    N = normalize(lerp(N, float3(0, 1, 0), p));
    albedo *= 1 - 0.45 * p;
    roughness = lerp(roughness, 0.05, p);
    creases = lerp(creases, 1, p);
    groundStill = p;  // [puddlesun] (lighting.h: the sun's highlight on it as on a puddle)
  }
}
#endif

#ifdef GROUND_SNOW
// [snow ground] The lying snow (Terrain::snowGround): what the ground's shader works out of it before the light (lighting.h's
// snow, under GROUND_SNOW, lays it with these: snowLie, snowLess, snowEdge, snowSurface, snowMatter, snowNormal, snowPacked,
// snowPackedNormal, snowSky, snowBareSky, snowWet; GroundSource declares them).
//
// What is round the place, before the layers are read (`base`: the ground's own slope, from its heights): its shelter (how much of the sky it
// sees, by the heights round it over some 80 world units and the props beside it; the trees' crowns over it; how much deeper
// or shallower the wind lays the snow there: hollows, the lee of rises, the props' tails and scoops, the trees' wells), and
// the slope against the wind. From them: how deep the snow lies here (and its relief: the slopes of the wind's drifts and
// scoops, so that the sun shades them), how much less readily (patchier under the trees, on steep, windward and scoured
// ground), how much of it is drifted, and the sky's light it gets: cut in valleys and hollows and beside what stands round
// it, more under the crowns; bare ground the less, and only as snow comes, so that nothing jumps as the pipeline takes over.
static float4 snowShelterHere = float4(0, 1, 0, 0.5);
static float2 snowTilt = 0;  // (the drifts' slope, per world unit along x and z)
static float snowSteep = 0;  // [snowfix] how steep the ground is here for the snow (0 up to some 37 degrees, 1 from some 57)
void SnowAround(float2 uv, float2 xz) {
  // [snowfix] (the ground's slope as the snow takes it: from its heights a unit and a half to either side, not from the map's
  // normal map, which can hold fine ripples (SETONS_R's shore banks: diagonal ones about a unit apart) that the wind's lee and
  // the thinning on steep ground made into stripes of bare ground, the layers' pictures showing through in streaks)
  const float d = 1.5;
  float3 base = normalize(float3(HeightBilinear(xz - float2(d, 0)) - HeightBilinear(xz + float2(d, 0)), 2 * d,
                                 HeightBilinear(xz - float2(0, d)) - HeightBilinear(xz + float2(0, d))));
  snowSteep = smoothstep(0.8, 0.55, base.y);
  [branch] if (snowInfo.w > 0.5) {
    snowShelterHere = snowShelter.SampleLevel(samplerLinearClamp, uv, 0);
    // (the drifts' slope from the shelter here and a texel on each way; their height up to 0.6 world units either way, as the
    // snow is deep enough to make them)
    uint w, h, levels;
    snowShelter.GetDimensions(0, w, h, levels);
    float2 e = 1 / float2(w, h);
    float dx = snowShelter.SampleLevel(samplerLinearClamp, uv + float2(e.x, 0), 0).a - snowShelterHere.a;
    float dz = snowShelter.SampleLevel(samplerLinearClamp, uv + float2(0, e.y), 0).a - snowShelterHere.a;
    float height = 2 * 0.6 * snowTune.z * saturate(weather.y * 2 - 0.3);  // (world units the shelter's alpha 0..1 stands for)
    snowTilt = float2(dx, dz) * height / (e * mapSize.xy);
  }
  float sky = snowShelterHere.g, crowns = snowShelterHere.b, lay = snowShelterHere.a * 2 - 1;
  float slope = length(base.xz);
  float lee = slope > 1e-3 ? dot(base.xz / slope, snowWind.xy) * saturate(slope * 5) : 0;  // (1: facing away from the wind, -1: into it)
  // ([snowrock] Chris, 2026-11-01: SETONS_R's rock hill went bare and dark in snow, its flat top too: the shelter takes a hill
  // that is convex all over for a crest (lay near -1), which both thinned the snow and made it less ready, and with the slope's
  // share nothing lay on it at all. A scoured crest keeps a thin cover: the scour now thins it by half as much and makes it
  // less ready by a third as much; the hollows and the lee lay it as deep as before)
  snowLie = (1 + 0.4 * lay * (lay > 0 ? 1 : 0.5) * snowTune.w + 0.15 * lee) * (1 - 0.3 * crowns * snowTune.y);
  snowLess = 0.08 * crowns * snowTune.y + 0.1 * saturate((0.85 - base.y) * 4) + 0.1 * saturate(-lee) + 0.1 * saturate(-lay) * snowTune.w;
  // [snowhold] (Chris, 2026-11-04, the west hill in snow: "have it hold a bit more snow not as much as left but maybe
  // halfway" - left the plain snow, right this ground's) the thinning on steep, windward and scoured ground cut by the hold's
  // share, and the snow's shallower lie there taken that share of the way back up (the hollows and the lee as deep as before)
  snowLess *= 1 - snowWind.w;
  snowLie = lerp(snowLie, max(snowLie, 1.0), snowWind.w);
  snowDrift = smoothstep(0.35, 0.9, weather.y * snowLie) * saturate((lay - 0.2) * 2.5) * snowTune.w;  // (only where the wind lays it deep)
  // (what is taken of the sky counted more than plainly, the snow's light being mostly the sky's, but never more than about
  // two thirds of it: a valley's few percent show, a wood's floor is not black; a scoop's walls hide a little more)
  float open = 1 - 0.65 * (1 - exp(-4 * snowTune.x * saturate(1 - sky)));
  snowSky = open * (1 - 0.2 * crowns * snowTune.y) * (1 - 0.1 * saturate(-lay) * snowTune.w);
  snowBareSky = lerp(1, snowSky, 0.6 * saturate(weather.y * 4));
  // [snowshade] (World::snowShade, under an overcast) the hollows and folds of the ground shade the snow in them: how far the
  // ground round the place (eight heights on a ring of snowShadeMore.z world units, and eight on one of two and a half times
  // that) lies above it, against the ring's size: nothing on an even slope or a crest, the sky cut by up to six tenths of
  // snowShadeMore.y in a fold whose sides stand a fifth of the ring's reach over it (the shelter's 80 units are too coarse for
  // the folds the game's camera sees, and the picture's own occlusion too fine). The snow's alone: bare ground as before.
  [branch] if (snowShade.x > 0 && snowShadeMore.y > 0) {
    float hollow;
    [branch] if (snowBake.x > 0.5) {  // [snowbake] (the same sums, made once over the map: Terrain::SnowHollow, kSnowHollow)
      // (at `uv`, the place mirrored into the map: beyond its edges the ground is the map mirrored, and the ring of heights
      // is symmetric under those mirrorings, so the hollow there is the bake's at the mirrored place; at the edge clamping
      // is mirroring)
      hollow = snowHollowMap.SampleLevel(samplerLinearClamp, uv, 0);
    } else {
      float here = HeightBilinear(xz), r = snowShadeMore.z, near = 0, far = 0;
      [unroll] for (int k = 0; k < 8; ++k) {
        float2 way = float2(cos(k * 0.785398), sin(k * 0.785398));
        near += HeightBilinear(xz + way * r);
        far += HeightBilinear(xz + way * (r * 2.5));
      }
      hollow = 0.6 * saturate((near / 8 - here) / r * 2.5) + 0.4 * saturate((far / 8 - here) / (r * 2.5) * 2.5);
    }
    snowSky *= 1 - snowShade.x * saturate(snowShadeMore.y) * 0.6 * hollow;
  }
}
// How much snow lies here at a guess, from the ground's own slope (as lighting.h lays it, without the layers' small shapes):
// where the relief close by is the snow's (GroundParallax).
float SnowGuess(float3 world, float3 base) {
  float patch = CloudNoise(world * 0.9) * 0.55 + CloudNoise(float3(world.xz * 0.21, 5.3)) * 0.45;
  float takes = patch * 0.75 + saturate((base.y - 0.35) * 1.6) * 0.25 - snowLess;
  float bar = 1.02 - weather.y * snowLie * 1.15;
  return smoothstep(bar, bar + 0.2, takes) * smoothstep(0.25, 0.5, base.y);
}
// Snow material k's three maps at a place (0 fresh, 1 drift, 2 packed: in materialMaps and wetNormalMaps, snowSlice[k]),
// each at its own turn and shift so that the three do not repeat together; `twice`: read twice and joined as the mud is
// (MudRead), at its own size and a third larger, turned, by patches of a slow noise whose edges go by the snow's own height,
// each reading made only where it shows; `even` 0..1: both read and taken half and half that much (from afar: no repeat of
// either shows, and their small shapes soften each other). The drift's second reading is larger (0.6 of its size, not
// 0.77): its ripples at two scales. `n`: its normal's x and z (the layers' way); `lod`: the level its normal is read at.
void SnowRead(int k, float2 xz, float2 stepX, float2 stepY, bool twice, float even, out float3 albedo, out float3 arh, out float2 n,
              out float lod) {
  float s = snowSlice[k].w, second = k == 1 ? 0.6 : 0.77;
  float3 slice = snowSlice[k].xyz;
  const float2x2 turn = float2x2(0.8253, -0.5646, 0.5646, 0.8253);  // (34 degrees)
  float2x2 own = float2x2(1, 0, 0, 1);
  if (k == 1) own = float2x2(0.2756, -0.9613, 0.9613, 0.2756);  // (74 degrees)
  if (k == 2) own = float2x2(-0.6157, -0.7880, 0.7880, -0.6157);  // (128 degrees)
  float2 at = mul(own, xz) + float2(0.29, 0.53) * k / max(s, 1e-4);
  float2 sx = mul(own, stepX), sy = mul(own, stepY);
  float b = twice ? saturate((CloudNoise(float3(at * (s * 0.35), 4.2 + 3.1 * k)) - 0.5) * 3 + 0.5) : 0;
  float3 albedoA = 0, arhA = 0, albedoB = 0, arhB = 0;
  float2 nA = 0, nB = 0;
  [branch] if (b < 0.95 || even > 0) {
    float2 uv = at * s, gx = sx * s, gy = sy * s;
    albedoA = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.x), gx, gy).rgb;
    arhA = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.y), gx, gy).rgb;
    nA = LayerNormal(wetNormalMaps.SampleGrad(samplerAniso, float3(uv, slice.z), gx, gy), 1).xy;
  }
  [branch] if (b > 0.05 || even > 0) {
    float2 uv = mul(turn, at) * (s * second) + float2(0.37, 0.71), gx = mul(turn, sx) * (s * second), gy = mul(turn, sy) * (s * second);
    albedoB = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.x), gx, gy).rgb;
    arhB = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.y), gx, gy).rgb;
    nB = mul(LayerNormal(wetNormalMaps.SampleGrad(samplerAniso, float3(uv, slice.z), gx, gy), 1).xy, turn);
  }
  float ha = arhA.b + (1 - b) * 1.5, hb = arhB.b + b * 1.5, top = max(ha, hb) - 0.3;
  float wa = max(ha - top, 0), wb = max(hb - top, 0), t = lerp(wb / max(wa + wb, 1e-4), 0.5, even);
  albedo = lerp(albedoA, albedoB, t);
  arh = lerp(arhA, arhB, t);
  n = mul(lerp(nA, nB, t), own);  // (back to the world's axes)
  uint w, h, layers, levels;
  materialMaps.GetDimensions(0, w, h, layers, levels);
  lod = log2(max(max(length(stepX), length(stepY)) * s * float(w), 1));
}
// The ground's creases on the whole here: each remastered layer's third map's smallest level (1 for a layer without), blended
// as the layers are (by their masks, without their heights; a layer read only where it is there at all).
float CreasesAverage(float4 low, float4 high) {
  #define CREASES(n) (albedoTile[n].y > 0.5 ? materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, n), 16).r : 1)
  float c = CREASES(0);
  float masks[8] = {low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
  [unroll] for (int n = 1; n < 9; ++n)
    [branch] if (masks[n - 1] > 0) c = lerp(c, CREASES(n), masks[n - 1]);
  #undef CREASES
  return c;
}
// A normal of the snow's (`n`, the layers' way) put on the surface it lies on, as the layers' are put on the ground's.
float3 SnowOn(float2 n, float3 under) {
  float3 detail = float3(n.x, sqrt(saturate(1 - dot(n, n))), n.y);
  float3 h = normalize(under + float3(0, 1, 0));
  float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
  float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
  return normalize(float3(dot(detail, axisX), dot(detail, SlopeUp(under)), dot(detail, axisZ)));
}
// The snow's own make-up here, once the layers, the mud and the deep tracks are laid (`N` the ground's normal with its small
// shapes, `base` without): the "fresh" material's colour, creases, roughness, small shapes and height in place of the one
// colour; "drift" blended in softly where it is drifted (by the two's heights over a wide edge: never in hard patches);
// "packed" where it is trodden (deep tracks' troughs, the snow tracks: read only there). Thin snow follows the ground's small
// shapes, deep snow hides them. Its edge: by the layers' height as they are laid and its own (the hollows first). Wet snow,
// at the thaw (it melts as it goes) and in rain, never while snow falls: slush, the hollows first, in patches.
void SnowMakeUp(float2 xz, float2 stepX, float2 stepY, float3 base, float3 N, float4 low, float4 high) {
  float fallen = weather.y * snowLie;
  float3 under = normalize(lerp(N, base, saturate(fallen * 2 - 0.4)) - float3(snowTilt.x, 0, snowTilt.y));  // (with the drifts' slopes)
  snowNormal = normalize(float3(-snowTilt.x, 1, -snowTilt.y));  // (without the materials: the one colour's snow on the drifts)
  float height = 0.5;
  // [plainsnow] (a map without snow materials, as the game's own: the same wide, mottled margin, nothing to break it up with)
  [branch] if (snowInfo.x < 0.5) {
    snowPlain = true;
    snowEdge = float2(0, 0);
    float3 at = mul(kOffGrid, float3(xz.x, 7.1, xz.y));
    snowMottle = CloudNoise(at * 0.8) * 0.5 + CloudNoise(at * 2.1) * 0.3 + CloudNoise(at * 5.3) * 0.2;
  }
  [branch] if (snowInfo.x > 0.5) {
    float3 colour, arh;
    float2 n;
    float lod;
    SnowRead(0, xz, stepX, stepY, true, 0, colour, arh, n, lod);
    float far = saturate((lod - 1.5) / 2.5), drifted = 0;  // (how far its small shapes are under a pixel: 0 close by, 1 from 45)
    [branch] if (snowDrift > 0.01 && snowSlice[1].x >= 0) {
      float3 dc, da;
      float2 dn;
      float dl;
      SnowRead(1, xz, stepX, stepY, true, far, dc, da, dn, dl);
      float k = saturate(snowDrift * 1.6 - 0.3 + (da.b - arh.b) * 0.6);
      colour = lerp(colour, dc, k), arh = lerp(arh, da, k), n = lerp(n, dn, k), lod = lerp(lod, dl, k);
      drifted = k;
    }
    // (its small shapes the weaker the less of them a pixel shows: from the game's height the snow reads smooth, its ripples
    // only close by; the drift's the more so)
    n *= lerp(1, 0.55 - 0.3 * drifted, far);
    float rough = sqrt(arh.g * arh.g + 0.1 * saturate(lod / 4));  // (its small shapes a pixel takes in: rougher, no sparkle)
    snowSurface = float4(ToLinear(colour), 1);
    // (its creases as its own, around what the ground's give on the whole: the sky's light on the snow as it was, so that
    // the materials change its make-up, not its brightness; the ground's own pattern of creases hidden under it)
    float own = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, snowSlice[0].y), 16).r;
    snowMatter = float3(saturate(arh.r / max(own, 0.05) * CreasesAverage(low, high)), rough, arh.b);
    snowNormal = SnowOn(n, under);
    height = arh.b;
    // (its edge: the heights' break-up close by, where they are seen; from afar a softer, wider margin, mottled)
    snowEdge = float2(0.5 * (1 - groundHeight) + 0.5 * arh.b, lerp(1, 0.2, far));
    snowMottle = CloudNoise(float3(xz * 0.45, 1.3)) * 0.6 + CloudNoise(float3(xz * 1.3, 4.7)) * 0.4;
    // [snowthin] the thin snow's cover here (its picture's red), at its own repeat: where the snow lies first as it builds up
    [branch] if (snowSlice[3].x >= 0) {
      float s = snowSlice[3].w;
      snowCover = wetNormalMaps.SampleGrad(samplerAniso, float3(xz * s, snowSlice[3].x), stepX * s, stepY * s).r;
    }
    // where it is trodden: packed (the deep tracks' troughs; else the snow tracks' picture, as lighting.h reads it)
    float trodden = deepTrack.w > 0.5 ? deepTrack.x : 0;
#ifdef SURFACE_TRACKS
    [branch] if (deepTrack.w < 0.5 && tracksArea.z > 0.5) trodden = tracksMap.SampleLevel(samplerLinearClamp, saturate(xz * tracksArea.xy), 0).r;
#endif
    [branch] if (trodden > 0.004 && snowSlice[2].x >= 0) {
      float3 pc, pa;
      float2 pn;
      float pl;
      SnowRead(2, xz, stepX, stepY, false, 0, pc, pa, pn, pl);
      float pr = sqrt(pow(pa.g * 0.8, 2) + 0.1 * saturate(pl / 4));  // (pressed: a little smoother than it lay)
      snowPacked = float4(ToLinear(pc), pr);
      snowPackedNormal = SnowOn(pn * 0.5, base);  // (pressed flat: half its small shapes, on the ground's own slope)
    }
  }
  float melt = weather.x * max(saturate(falling.x * 3), saturate((1 - weather.y) * 2 + 0.2)) * (1 - saturate(falling.y * 4));
  [branch] if (melt > 0) snowWet = saturate((melt * 1.25 - (height * 0.7 + CloudNoise(float3(xz * 0.35, 2.1)) * 0.3)) / 0.2);
}
#endif

#ifdef GROUND_PARALLAX
// [parallax] The ground's relief close by (World::groundParallax; the modern look). A remastered layer's third map holds
// how high each point of its picture stands (its blue: the scan's relief stretched to 0..1, 0.5 its middle), and the
// picture was taken from straight above. Seen at a slant, a stone should hide what lies just behind it and a hollow
// sink away from the eye: the place whose picture a pixel shows is found by following the eye's ray down through that
// relief, and every layer's picture is read there (parallax occlusion mapping: even steps down the ray, then the
// crossing between the last two). The ground's own surface, its geometry, which the decals, the tracks' marks and the
// plants lie on, is the relief's middle: on the whole they stay where they lie on it.
//
// The relief of the one or two layers that show most at a pixel, `a` under `b`: each about its middle by its depth
// (world units from its lowest to its highest), b's share by its height as the layers meet (RICH, in Ground); and as
// the second of them gives way to a third (`pair` toward 0), the strongest one's alone, so that where they change places
// nothing jumps.
struct Relief {
  float tileA, tileB;    // repeats per world unit
  float deepA, deepB;    // depths, as faded
  float sliceA, sliceB;  // their layers of materialMaps
  float maskB;           // b's mask
  float richB;           // 1: b's share goes by its height (2: [softblend] softly)
  float meanB;           // [softblend] b's height's mean
  float pair;            // how much the two show together (0: the strongest alone)
  float bestB;           // 1: b is the strongest
  float2 gx, gy;         // the place's steps (world units a pixel)
#ifdef GROUND_SNOW
  float snowShare;       // [snow ground] how much of the relief is the lying snow's (the fresh material's, at its own place and depth)
  float snowDeep;
#endif
};
#ifdef GROUND_SNOW
// [snow ground] The fresh snow's relief at a place (its first reading's place, SnowRead: at the patches' scale the two readings'
// relief is alike).
float SnowReliefAt(Relief r, float2 p) {
  float s = snowSlice[0].w;
  return (materialMaps.SampleGrad(samplerLinear, float3(p * s, snowSlice[0].y), r.gx * s, r.gy * s).b - 0.5) * r.snowDeep;
}
#endif
float ReliefAt(Relief r, float2 p) {
#ifdef GROUND_SNOW
  [branch] if (r.snowShare >= 1) return SnowReliefAt(r, p);  // [snow ground] (all snow: the layers' relief under it not read)
#endif
  float za = 0, zb = 0, hb = 0.5;
  [branch] if (r.pair > 0 || r.bestB < 0.5)
    za = (materialMaps.SampleGrad(samplerLinear, float3(p * r.tileA, r.sliceA), r.gx * r.tileA, r.gy * r.tileA).b - 0.5) * r.deepA;
  [branch] if (r.pair > 0 || r.bestB > 0.5) {
    hb = materialMaps.SampleGrad(samplerLinear, float3(p * r.tileB, r.sliceB), r.gx * r.tileB, r.gy * r.tileB).b;
    zb = (hb - 0.5) * r.deepB;
  }
  float share = r.richB > 1.5 ? SoftShare(hb, r.meanB, r.maskB) : r.richB > 0.5 ? saturate((hb + r.maskB * 1.35 - 1) / 0.35) : r.maskB;
#ifdef GROUND_SNOW
  float z = lerp(r.bestB > 0.5 ? zb : za, lerp(za, zb, share), r.pair);
  [branch] if (r.snowShare > 0) z = lerp(z, SnowReliefAt(r, p), r.snowShare);  // [snow ground]
  return z;
#else
  return lerp(r.bestB > 0.5 ? zb : za, lerp(za, zb, share), r.pair);
#endif
}
// Where the layers' pictures are read for the pixel at `world` (on the ground's surface, `base` its normal; `low`, `high`
// the layers' masks), and how much of the sun's light the relief's own high places leave it (`sunSeen`, parallax.w).
// Full within parallax.y of the eye, fading out over 1 / parallax.z beyond (past that Ground does not call it: from the
// game's usual height it costs nothing); nothing where the whole relief would cross under about a pixel.
static float reliefRim = 1;  // [reliefrim] how much of the relief the ground round the pixel leaves (Ground: none beside a steep face)
float2 GroundParallax(float3 world, float3 base, float4 low, float4 high, float2 stepX, float2 stepY, out float sunSeen) {
  sunSeen = 1;
  // each layer's share of the pixel as the layers are laid over each other (before their heights push them), the two
  // that show most, and how far the second stands above the third
  float masks[9] = {1, low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
  float left = 1, best = 0, second = 0, third = 0, bestMask = 1, secondMask = 0;
  int a = 0, b = 0;
  [unroll] for (int n = 8; n >= 0; --n) {
    float w = masks[n] * left;
    left *= 1 - masks[n];
    if (w > best) {
      third = second;
      second = best, secondMask = bestMask, b = a;
      best = w, bestMask = masks[n], a = n;
    } else if (w > second) {
      third = second;
      second = w, secondMask = masks[n], b = n;
    } else {
      third = max(third, w);
    }
  }
  int lo = min(a, b), up = max(a, b);
  float pair = lo == up ? 0 : saturate((second - third) * 8);
  bool bestUp = a == up && lo != up;
  float deepLo = pair > 0 || !bestUp ? albedoTile[lo].z : 0, deepUp = pair > 0 || bestUp ? albedoTile[up].z : 0;
#ifdef GROUND_MORE
  deepLo *= reliefKept, deepUp *= reliefKept;  // [ground mud] (the mask's mud fills the relief)
#endif
  float deep = max(deepLo, deepUp);
#ifdef GROUND_SNOW
  // [snow ground] where snow lies (at a guess: from the ground's own slope), the snow's relief over the layers', all of it where
  // it lies whole
  float snowShare = snowInfo.x > 0.5 && weather.y > 0 ? SnowGuess(world, base) : 0;
  deep = max(snowShare < 1 ? deep : 0, snowShare > 0 ? snowInfo.z : 0);
#endif
  if (deep <= 0) return world.xz;
  // the eye's ray: its way over the ground per unit of depth (in the ground's plane, the pictures' coordinates being
  // the world's x and z), and how many pixels it crosses the whole relief over
  float3 V = world - cameraPosition;
  float dist = length(V);
  V /= max(dist, 1e-4);
  float facing = max(-dot(V, base), 0.1);
  float2 along = (V.xz + base.xz * facing) / facing;
  float pixel = max(max(length(stepX), length(stepY)), 1e-6);
  float across = deep * length(along) / pixel;
  float fade = saturate((parallax.y - dist) * parallax.z + 1) * saturate(across - 0.5);
  // [reliefsteep] (a tester's play test: mountain edges "warp and turn weird when close", shifting and smearing as the
  // camera turns) The pictures lie in the world's x and z. On a steep face a small way in x and z is a long way down
  // the face, and at a flat angle of view the ray runs many times the relief's depth over the ground (`facing` is held
  // at a tenth: ten times): there the reading place sweeps far over the stretched pictures and moves with every turn
  // of the eye. So the relief fades out as the ground steepens (whole up to some 37 degrees, none from some 57) and as
  // the eye looks along the surface (whole from some 20 degrees over it, none under some 7). parallax.x 2: as before.
  // [reliefrim] (the same test's rims: level gravel beside a cliff's edge was still pulled over the edge, a dark seam and
  // smears under it, since a pixel knew its own slope alone) and where a steep face begins within about a unit of it.
  if (parallax.x < 1.5) fade *= smoothstep(0.62, 0.82, base.y) * smoothstep(0.15, 0.38, -dot(V, base)) * reliefRim;
  [branch] if (fade <= 0) return world.xz;
  Relief r;
  r.tileA = albedoTile[lo].x, r.tileB = albedoTile[up].x;
  r.deepA = deepLo * fade, r.deepB = deepUp * fade;
  r.sliceA = lo, r.sliceB = up;
  r.maskB = a == up ? bestMask : secondMask;
  r.richB = albedoTile[up].y;
  r.meanB = 0.5;
  [branch] if (r.richB > 1.5) r.meanB = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, up), 16).b;  // [softblend]
  r.pair = pair, r.bestB = bestUp ? 1 : 0;
  r.gx = stepX * 2, r.gy = stepY * 2;  // (the relief a level less sharp than the pictures: steadier, and no thin walls)
#ifdef GROUND_SNOW
  r.snowShare = snowShare, r.snowDeep = snowInfo.z * fade;  // [snow ground]
#endif
  // down the ray from where it enters the relief's top to where it leaves its bottom: the first step below the
  // relief (a step for about every two pixels the ray crosses, 4 to 24), then the crossing between it and the step
  // before, halved three times and taken between the last two by their heights over the relief (so that no slices
  // show where the ray runs along a steep side)
  float half = 0.5 * deep * fade;
  float2 from = world.xz - along * half, way = along * (2 * half);
  int steps = int(clamp(ceil(across * fade * 0.5), 4, 24));
  float t = 0, gap = half - ReliefAt(r, from), lastT = 0, lastGap = gap;
  [loop] for (int k = 1; k <= steps; ++k) {
    t = float(k) / steps;
    gap = half * (1 - 2 * t) - ReliefAt(r, from + way * t);
    if (gap <= 0) break;
    lastT = t, lastGap = gap;
  }
  [loop] for (int h = 0; h < 3 && gap < 0; ++h) {
    float middle = 0.5 * (lastT + t), g = half * (1 - 2 * middle) - ReliefAt(r, from + way * middle);
    if (g > 0) lastT = middle, lastGap = g;
    else t = middle, gap = g;
  }
  float hit = gap < 0 ? lerp(lastT, t, lastGap / max(lastGap - gap, 1e-6)) : t;
  float2 at = from + way * hit;
  // the sun's light there: up the sun's ray through the relief to its top, shaded by what stands over that ray (soft
  // by how far over, against the whole depth: so that it fades out with the relief)
  [branch] if (parallax.w > 0 && sunDirection.y > 0) {
    float rise = dot(sunDirection, base);
    [branch] if (rise > 0.02) {
      float2 toSun = (sunDirection.xz - base.xz * rise) / max(rise, 0.15);
      float z = half * (1 - 2 * hit), room = half - z, most = 0;
      int sunSteps = int(clamp(ceil(room * length(toSun) / pixel * 0.5), 2, 6));  // (a step for every two pixels)
      [loop] for (int j = 1; j <= sunSteps; ++j) {
        float climb = room * j / sunSteps;
        most = max(most, ReliefAt(r, at + toSun * climb) - (z + climb));
      }
      sunSeen = lerp(1, saturate(1 - most / (0.25 * deep)), parallax.w);
    }
  }
  return at;
}
#endif

float4 LayersHere(float4 shares, int first) {  // [layercut] (Ground, below; `first`: the layer of the first of the four)
  [branch] if (groundLook.z > 1.5 && look > 0.5) {
    const float none = 1.02 / 255;
    float4 rich = float4(albedoTile[first].y, albedoTile[first + 1].y, albedoTile[first + 2].y, albedoTile[first + 3].y);
    shares = lerp(shares, saturate((shares - none) / (1 - none)), step(0.5, rich));
  }
  return shares;
}
float4 Ground(VOut i) {
  float2 xz = i.world.xz;
  float2 uv = MirrorUv(xz * mapSize.zw);
  // (in a mirrored copy of the map the stored slopes point the other way)
  float2 mirrored = 1 - 2 * abs(fmod(floor(xz * mapSize.zw), 2));
  float xp = params.y;
  float4 rawLow = maskLow.Sample(samplerLinearClamp, uv);
  float4 rawHigh = maskHigh.Sample(samplerLinearClamp, uv) * xp;
  float4 low = saturate(rawLow * 2 - 1), high = saturate(rawHigh * 2 - 1);
  // [layercut] A mask's "none of this layer" is 128 of 255 (SETONS_R, every map made so): times two less one that is not 0
  // but a 255th, so every layer was read everywhere (its three maps, each with the anisotropic sampler) to be laid at a
  // share of 0.4 %, where one or two of the eight lie. The remastered layers' shares with that 255th taken off, the rest
  // stretched so that a full mask stays full (groundLook.z 2; else as before).
  low = LayersHere(low, 1);
  high = LayersHere(high, 5);

  // (read with the place's own steps, so that a layer can be skipped where it is not there at all:
  // inside such a branch the sampler cannot work the steps out itself; the temporal upscaler's bias, view.h,
  // as steps that much smaller)
  float2 stepX = ddx(xz) * exp2(temporal.x), stepY = ddy(xz) * exp2(temporal.x);
  // [faraniso] (World::groundAniso) about temporal.y anisotropic taps at most: the shorter step lengthened until the longer is no more
  // than that many times it (the ground seen at a low angle read about as a sampler of that anisotropy would read it)
  [branch] if (temporal.y > 0) {
    float sx = dot(stepX, stepX), sy = dot(stepY, stepY), most = temporal.y * temporal.y;
    if (sx > sy * most) stepY *= sqrt(sx / (most * max(sy, 1e-20)));
    else if (sy > sx * most) stepX *= sqrt(sy / (most * max(sx, 1e-20)));
  }
#ifdef GROUND_MORE
  // [ground mud] the mask's weight here, read once a pixel where the layers' masks are (not moved by the relief); the relief
  // close by mostly filled where it is mud. [rain ground] the slow patches the ground soaks in.
  float mudWeight = 0;
  [branch] if (more.x > 0.5) {
    mudWeight = MUD_MASK(uv);
    reliefKept = 1 - 0.85 * smoothstep(0.3, 0.9, mudWeight);
  }
#endif
#ifdef GROUND_WET
  [branch] if (more.y > 0.5) wetPatch = CloudNoise(float3(xz * 0.21, 6.3));
#endif
#ifdef GROUND_SNOW
  // [snow ground] what is round the place, by the ground's own slope ([snowfix] from its heights), before the relief
  [branch] if (weather.y > 0) SnowAround(uv, xz);
#endif
  // [dents] where the eye's ray meets the shell holes (DentParallax): the layers' pictures and the deep tracks' field read
  // there (by the kinds of ground as the masks lay them, the mask's mud as mud; as deep as the snow's on a snowy day)
  float2 dentXZ = xz;
#ifdef SURFACE_DEEP_TRACKS
  [branch] if (look > 0.5 && tracksInfo.z > 0.5) {
    float4 kA = kindA[0], kB = kindB[0];
    #define KIND(n, w) { kA = lerp(kA, kindA[n], w); kB = lerp(kB, kindB[n], w); }
    KIND(1, low.x) KIND(2, low.y) KIND(3, low.z) KIND(4, low.w) KIND(5, high.x) KIND(6, high.y) KIND(7, high.z) KIND(8, high.w)
    #undef KIND
#ifdef GROUND_MORE
    kA = lerp(kA, float4(0, 1, 0, 0), saturate(mudWeight));
    kB = lerp(kB, 0, saturate(mudWeight));
#endif
    dentXZ = DentParallax(i.world, stepX, stepY, max(DentSoftOf(kA, kB), saturate(weather.y * 2)));
  }
#endif
#ifdef GROUND_PARALLAX
  // [parallax] where the layers' pictures (and the deep tracks' field) are read: along the eye's ray into their relief,
  // close by (GroundParallax); with the same steps, so that their sharpness is the surface's ([dents] and the holes')
  float2 lxz = dentXZ;
  float sunSeen = 1;
  [branch] if (look > 0.5 && parallax.x > 0.5 && distance(i.world, cameraPosition) < parallax.y + 1 / parallax.z) {
    float4 under = normalMap.SampleLevel(samplerLinearClamp, uv, 0);
    float3 surface;
    surface.xz = (under.ag * 2 - 1) * mirrored;
    surface.y = sqrt(saturate(1 - dot(surface.xz, surface.xz)));
    [branch] if (parallax.x < 1.5) {  // [reliefrim] the steepest of eight places round it, 0.7 and 1.4 units off
      float steepest = 0;
      [unroll] for (int k = 0; k < 8; ++k) {
        float2 way = float2(k & 1 ? 1 : -1, k & 2 ? 1 : -1) * (k & 4 ? 1.0 : 0.5);
        float2 lean = normalMap.SampleLevel(samplerLinearClamp, uv + way / mapSize.xy, 0).ag * 2 - 1;
        steepest = max(steepest, dot(lean, lean));
      }
      reliefRim = smoothstep(0.5, 0.75, sqrt(saturate(1 - steepest)));
    }
    lxz = GroundParallax(i.world, surface, low, high, stepX, stepY, sunSeen) + (dentXZ - xz);
  }
  #define LXZ lxz
  #define TRACKS_XZ lxz
#else
  #define LXZ dentXZ
  #define TRACKS_XZ dentXZ
#endif
#ifdef GROUND_WET
  // [rain ground] a layer's own pictures or its wet twin's, by how much of it has gone over here (wetT, RICH: MORE_RICH);
  // [ground mud] the layers' height as they are laid (for the mud's hollows first)
  #define ALBEDO(n) WetAlbedo(albedoMaps[n], n, LXZ, stepX, stepY)
  #define NORMAL(n) WetNormal(normalMaps[n], n, LXZ, stepX, stepY)
  #define MORE_BASE(m) groundHeight = m.b; m.rg = WetMatter(0, m, LXZ, stepX, stepY);
  #define MORE_RICH(n, m, mask) groundHeight = lerp(groundHeight, m.b, mask); m.rg = WetMatter(n, m, LXZ, stepX, stepY);
  #define MORE_PLAIN(mask) groundHeight = lerp(groundHeight, 0.5, mask);
#elif defined(GROUND_MORE)
  // [ground mud] the layers' height as they are laid (for the mud's hollows first)
  #define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)
  #define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)
  #define MORE_BASE(m) groundHeight = m.b;
  #define MORE_RICH(n, m, mask) groundHeight = lerp(groundHeight, m.b, mask);
  #define MORE_PLAIN(mask) groundHeight = lerp(groundHeight, 0.5, mask);
#else
  #define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)
  #define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)
  #define MORE_BASE(m)
  #define MORE_RICH(n, m, mask)
  #define MORE_PLAIN(mask)
#endif
  // a layer laid over what is there only where it is there: a share of nothing changes nothing, and a
  // map's layers each cover a part of it only (most pixels need two or three of the ten)
  #define OVER(value, read, share) [branch] if ((share) > 0) value = lerp(value, read, share)
  // A remastered map's layers (modern look): where a layer has its third map, it does not fade
  // evenly into what lies under it: its high places come through first (how much of it shows is
  // its mask pushed by its height), and it brings its own roughness and crease shading.
  // `matter`: x creases' shading, y roughness, z how much of the pixel is such a layer's at all.
  float3 matter = 0;
  [branch] if (look > 0.5 && albedoTile[0].y > 0.5) {
    float3 m = materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[0].x, 0), stepX * albedoTile[0].x, stepY * albedoTile[0].x).rgb;
    MORE_BASE(m)
    matter = float3(m.r, m.g, 1);
  }
  #define RICH(n, mask, raw) \
    if (groundLook.z > 1.5 && look > 0.5 && albedoTile[n].y > 0.5) raw = mask;  /* [layercut] (a layer that is not here is not read) */ \
    [branch] if (look > 0.5 && albedoTile[n].y > 0.5 && (groundLook.z > 1.5 ? raw > 0 : raw > 0.002)) { \
      float3 m = materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[n].x, n), stepX * albedoTile[n].x, stepY * albedoTile[n].x).rgb; \
      [branch] if (albedoTile[n].y > 1.5) { /* [softblend] */ \
        float mean = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, n), 16).b; \
        mask = SoftShare(m.b, mean, mask); \
        raw = SoftShare(m.b, mean, raw); \
      } else { \
        mask = saturate((m.b + mask * 1.35 - 1) / 0.35); \
        raw = saturate((m.b + raw * 1.35 - 1) / 0.35); \
      } \
      if (groundLook.z > 0.5) raw = mask;  /* [layernormals] (below) */ \
      MORE_RICH(n, m, mask) \
      matter = lerp(matter, float3(m.r, m.g, 1), mask); \
    } else { \
      matter = lerp(matter, 0, mask); \
      MORE_PLAIN(mask) \
    }
  RICH(1, low.x, rawLow.x)
  RICH(2, low.y, rawLow.y)
  RICH(3, low.z, rawLow.z)
  RICH(4, low.w, rawLow.w)
  RICH(5, high.x, rawHigh.x)
  RICH(6, high.y, rawHigh.y)
  RICH(7, high.z, rawHigh.z)
  RICH(8, high.w, rawHigh.w)
  float4 albedo = ALBEDO(0);
  OVER(albedo, ALBEDO(1), low.x);
  float4 second = 0;
  [branch] if (low.y > 0 || params.z > 0.5) second = ALBEDO(2);
  float3 glowing = 0;
  if (params.z > 0.5) {
    // the glowing look: the second stratum's picture goes round a circle of a hundredth of itself,
    // once in fifty seconds; how much it glows is its alpha, read with the circle's two parts
    // swapped (so the glow wanders against the picture), and it counts as fully shiny
    float2 drift;
    sincos(time * 0.125, drift.x, drift.y);
    drift *= 0.01;
    second = albedoMaps[2].Sample(samplerAniso, xz * albedoTile[2].x + drift);
    glowing = second.rgb * (albedoMaps[2].Sample(samplerAniso, xz * albedoTile[2].x + drift.yx).a * low.y);
    second.a = 0;
  }
  albedo = lerp(albedo, second, low.y);
  OVER(albedo, ALBEDO(3), low.z);
  OVER(albedo, ALBEDO(4), low.w);
  OVER(albedo, ALBEDO(5), high.x);
  OVER(albedo, ALBEDO(6), high.y);
  OVER(albedo, ALBEDO(7), high.z);
  OVER(albedo, ALBEDO(8), high.w);
  float4 upper = ALBEDO(9);
  albedo.rgb = lerp(albedo.rgb, upper.rgb, upper.a);

  // [layernormals] The layers' small shapes. The original lays a layer's colour by its mask pushed (mask * 2 - 1: a half
  // and less is none of it) and its normal by the mask's raw value, and so did RICH above for a remastered layer, pushing
  // each by the layer's height. A map whose masks say "none of this layer" with a half (SETONS_R's: no value in them is
  // under 128 of 255; the colour's formula wants no less) then has every layer that is NOT there at a raw half: pushed by
  // its height, that laid the absent layer's normal map at full strength wherever its own height stands over two thirds,
  // not at all under a third, over whatever does lie there. Grass and sand carried the stones of the rock, scree and
  // gravel layers above them, and where those layers' heights dip between two stones, a thin line of the real ground's
  // shapes was left between two patches leaning other ways: black hairline cracks and gashes on smooth grass and sand,
  // sharp at any distance (the map scan of 2026-11-11: "pen strokes"). A remastered layer's shapes belong to its
  // material, as its roughness and creases, which were laid by the colour's share all along: so are its normals now
  // (groundLook.z; RICH sets raw to it). A layer without a third map keeps the original's raw value. 0: as before.
  float4 n = NORMAL(0);
  OVER(n, NORMAL(1), rawLow.x);
  OVER(n, NORMAL(2), rawLow.y);
  OVER(n, NORMAL(3), rawLow.z);
  OVER(n, NORMAL(4), rawLow.w);
  OVER(n, NORMAL(5), rawHigh.x);
  OVER(n, NORMAL(6), rawHigh.y);
  OVER(n, NORMAL(7), rawHigh.z);
  OVER(n, NORMAL(8), rawHigh.w);
  n.xyz = normalize(n.xyz);
  float roughAdded = 0;
  [branch] if (albedoTile[9].y > 0.5) {  // [layerlooks]
    float2 own = normalTile[0].zw;
    own = lerp(own, normalTile[1].zw, low.x);
    own = lerp(own, normalTile[2].zw, low.y);
    own = lerp(own, normalTile[3].zw, low.z);
    own = lerp(own, normalTile[4].zw, low.w);
    own = lerp(own, normalTile[5].zw, high.x);
    own = lerp(own, normalTile[6].zw, high.y);
    own = lerp(own, normalTile[7].zw, high.z);
    own = lerp(own, normalTile[8].zw, high.w);
    roughAdded = own.x;
    n.xyz = normalize(float3(n.xy * own.y, sqrt(saturate(1 - dot(n.xy, n.xy)))));
  }
  // the layers' normal, y up
  float3 detail = float3(n.x, sqrt(saturate(1 - dot(n.xy, n.xy))), n.y);
  // the ground's normal: x in the texture's alpha, z in its green
  float4 stored = normalMap.Sample(samplerLinearClamp, uv);
  float3 base;
  base.xz = (stored.ag * 2 - 1) * mirrored;
  base.y = sqrt(saturate(1 - dot(base.xz, base.xz)));
  // the rotation that takes "up" to the ground's normal, applied to the layers' normal
  float3 h = normalize(base + float3(0, 1, 0));
  float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
  float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
  float3 N = float3(dot(detail, axisX), dot(detail, SlopeUp(base)), dot(detail, axisZ));

  // under water: tinted toward the ramp's colour by depth
#ifndef GROUND_MORE
  float depth = waterMap.Sample(samplerLinearClamp, uv).g;
  float4 ramp = waterRamp.Sample(samplerLinearClamp, float2(depth, 0.5));
#endif
  float shadow = SunShadowSeen(i.world, base, i.position);  // [shadowmask] (lighting.h: the mask's where it serves, else SunShadow)
  // how shiny the ground is: the plain look keeps it in the albedo's alpha inverted, the XP look as it is
  float gloss = lerp(1 - albedo.a, albedo.a, xp);

  if (look > 0.5) {
    // the modern look: the ground is a rough, non-metal surface
    float roughness = 1 - 0.5 * gloss * saturate(specularColor.x * 2);
    // (a remastered map's layers say their own; the upper, map-wide layer has none)
    roughness = lerp(roughness, matter.y, matter.z);
    [branch] if (albedoTile[9].y > 0.5) roughness = clamp(roughness + roughAdded, 0.04, 1);  // [layerlooks]
    float creases = lerp(1, matter.x, matter.z);
#ifdef GROUND_MORE
    [branch] if (mudWeight > 0) {  // [ground mud] the mask's mud over the layers
      float3 mudded = albedo.rgb;
      MudLayer(LXZ, stepX, stepY, base, mudWeight, mudded, N, roughness, creases);
      albedo.rgb = mudded;
    }
#endif
#ifdef MODERN_WATER
    [branch] if (shore.x > 0.5) {
      // the beach the waves have just wetted: darker and shinier in a band over the water's level, its edge
      // uneven
      float uneven = (CloudNoise(float3(i.world.xz * 0.7, 2.5)) - 0.5) * shore.z * 0.8;
      float over = i.world.y - shore.y;
      float wet = saturate(1 - (over + uneven) / shore.z) * saturate(over * 20 + 1);  // (not under the water: its own colours)
      float wetGloss = wet;
      // [soakfix] (Water::soakFixed: shore.x 2) by the map's own heights at their finest, not by the ground as drawn at its
      // level of detail (its points slide onto a coarser grid as the camera moves off, by tenths of a unit: on a flat beach
      // the band's edge slid along the whole shore at every move of the camera); and on under the water as the bed's soak,
      // going over to the dry bed by 0.8 of depth (water.cpp, kSoakDepth: the water's pass soaked it before, by the ground as
      // drawn). Its gloss above the water alone (under it the water's surface mirrors).
      [branch] if (shore.x > 1.5) {
        over = HeightBilinear(i.world.xz) - shore.y;
        wet = saturate(1 - (over + uneven) / shore.z) * (1 - smoothstep(0, 0.8, -over));
        wetGloss = wet * saturate(over * 20 + 1);
      }
      albedo.rgb *= lerp(1, 0.6, wet);
      roughness = lerp(roughness, 0.22, wetGloss * 0.85);
#ifdef GROUND_MATT
      groundDry = 1 - wetGloss;  // [leftover] (mattGrazing: the wet band keeps its gloss)
#endif
    }
#endif
#ifdef SURFACE_DEEP_TRACKS
    [branch] if (tracksInfo.z > 0.5) {  // deep tracks: the ground pressed where units have gone
      float3 pressed = albedo.rgb;
      DeepTracksOn(TRACKS_XZ, stepX, stepY, low, high, upper, base, pressed, N, roughness, creases);
      albedo.rgb = pressed;
      shadow *= deepShade;  // [dents] (a hole's own wall hiding the sun from its bottom)
    }
#endif
#ifdef GROUND_MORE
    // [ground mud] the mud (its puddles too) keeps its own gloss through the weather's (lighting.h: deepGloss), where it is
    // more of the pixel than the ruts' mud. ([rain ground] The wet twins take the weather's darkening and gloss as all
    // ground: the visuals session made each one the colour of its dry layer as it is drawn, section 61.)
    if (groundMud > deepGloss.y) deepGloss = float2(roughness, groundMud);
#endif
#ifdef GROUND_SNOW
    [branch] if (weather.y > 0) {  // [snow ground] the snow's make-up here (laid by lighting.h's snow)
      // [snowfix] a steep face as it goes bare in the snow: the layers' pictures, laid from straight above, are drawn stretched
      // down a steep face (streaks of grass and bushes on a shore's bank); there the ground shows its colours on the whole
      // instead, colder and darker as frozen earth and rock, in slow patches, and its own slope without the stretched small
      // shapes. Only as snow comes (the summer's ground is as it was). ([snowface] Chris, 2026-11-01: SETONS_R's rock hill's
      // steep face went dark with long vertical smears in the snow: this recolour, at full, put a smoothed average over a rock
      // face whose own picture was not stretched, and flattened its cracks so that no snow caught in them. Now a third of it,
      // the face's own shapes kept: the rock shows, a little colder, and its ledges hold snow as with the snow ground off.)
      [branch] if (snowSteep > 0) {
        float k = snowSteep * saturate(weather.y * 3) * 0.35;
        float3 average = LayersAverage(low, high, upper);
        float3 frozen = lerp(average, dot(average, float3(0.3, 0.59, 0.11)) * float3(0.94, 0.97, 1.02), 0.45);
        frozen *= 0.7 + 0.3 * CloudNoise(float3(LXZ * 0.6, 3.9)) + 0.15 * (CloudNoise(float3(LXZ * 2.3, 6.1)) - 0.5);
        albedo.rgb = lerp(albedo.rgb, frozen, k);
        creases = lerp(creases, 0.85, k);
      }
      SnowMakeUp(LXZ, stepX, stepY, base, N, low, high);
      [branch] if (snowWind.z > 0.5) {  // (a view for checking it: MOHO64_DEBUG_SNOW = 1 sky, 2 crowns, 3 the wind's laying, 4 drift, 5 depth, 6 edge)
        float v = snowWind.z < 1.5 ? snowSky : snowWind.z < 2.5 ? snowShelterHere.b : snowWind.z < 3.5 ? snowShelterHere.a
                : snowWind.z < 4.5 ? snowDrift : snowWind.z < 5.5 ? snowLie * 0.5 : snowEdge.x;
        return float4(pow(saturate(v), 2.2).xxx * (lightMultiplier * modern.x), 1);  // (as lighting.h's views for checking: 0.5 middle grey)
      }
    }
#endif
    // (ground that glows gives its own light, by day and by night)
#ifdef GROUND_PARALLAX
    // [parallax] the relief's own high places' shadow; none where deep tracks have pressed the ground smooth
    shadow *= lerp(sunSeen, 1, saturate(deepTrack.x * 1.4) * deepTrack.z);
#endif
#ifdef GROUND_MATT
    // [leftover] dry ground matt at grazing light (Terrain::mattGrazing; lighting.h): how low the sun stands over the
    // ground's own slope (its small shapes left out: a grain facing the sun still has it low over the ground round it)
    groundGraze = 1 - smoothstep(0.12, 0.9, dot(base, sunDirection));
    // [matteye] and how low the eye stands over it. The highlight's formula is the same whichever of the two skims the
    // ground, and so is what hides it: an eye low over a slope sees only the grains' and clods' tops, as a low light lights
    // only those. With the light well up over a slope that falls away from the eye (its far side seen from a low camera,
    // the light ahead) the fade above did nothing, and bare rock of roughness 0.45 gave back up to eight times its colour's
    // light as a highlight: by day a pale sheen, under the moon, with little else lit, strips of silver on the hills
    // (the map scan of 2026-11-11: "like snow or metal"). The same fade by the eye's height over the slope, the two
    // together: what one leaves of the highlight the other takes its share of. From the game's own camera, 45 degrees
    // and more over level ground, at most a seventh of the highlight goes. groundLook.y 0: by the light alone, as before.
    [branch] if (groundLook.y > 0.5)
      groundGraze = 1 - (1 - groundGraze) * smoothstep(0.12, 0.9, dot(base, normalize(cameraPosition - i.world)));
#endif
    float3 lit = ModernLight(ToLinear(albedo.rgb), 0, roughness, creases, ToLinear(glowing) * 2.5, N, i.world, shadow);
    // the under-water tint is mixed the way the original mixes it (in screen colours, relative to
    // full sunlight), so that shallows keep the map's water colours
#ifdef MODERN_WATER
    return float4(lit, 1);  // (the modern water colours what is under it itself, by how deep it is)
#endif
#ifndef GROUND_MORE
    float full = max(lightMultiplier * modern.x * (skyZenith.w > 0.5 ? skyGlow.w * lerp(1, 0.45, skyHorizon.w) : 1), 0.001);  // (a computed sky: as bright as the day is)
    float3 screen = lerp(pow(max(lit / full, 0), 1 / 2.2), ramp.rgb, ramp.a);
    return float4(ToLinear(screen) * full, 1);
#endif
  }
#ifdef GROUND_MORE
  return 0;  // (this pipeline draws the modern look only)
#else

  float3 sun = sunDirection;
  float3 toPixel = normalize(i.world - cameraPosition);
  float sunDotN = dot(sun, N);
  float3 diffuse = sunColor * saturate(sunDotN) * shadow + sunAmbience;
  // the plain look: one specular value
  float specularPlain = pow(saturate(dot(sun - 2 * sunDotN * N, toPixel)), 80) * specularColor.x * gloss;
  float3 lightPlain = diffuse + specularPlain;
  lightPlain = lightMultiplier * lightPlain + shadowFill * (1 - lightPlain);
  float3 colorPlain = lightPlain * albedo.rgb;
  // the XP look: coloured specular added to the albedo
  float3 specularXp = pow(saturate(dot(reflect(toPixel, N), sun)), 80) * gloss * specularColor.a * specularColor.rgb;
  float3 lightXp = lightMultiplier * diffuse + shadowFill * (1 - diffuse);
  float3 colorXp = lightXp * (albedo.rgb + specularXp);
  // (the glowing look: the original marks the pixel to be spread as glow; here it is added)
  float3 color = lerp(colorPlain, colorXp, xp) + glowing * 0.6;
  // its glow, in the picture's alpha, for the original's bloom (render 28): TTerrain 0.01 plus its
  // specular times SpecularColor.w, the XP look 0.01, the glowing look its glow; under the water none
  // (the original's water lays alpha 0 under its plane)
  float glowAlpha = 0.01 + lerp(pow(saturate(dot(sun - 2 * sunDotN * N, toPixel)), 80) * gloss * specularColor.w, 0, xp) +
                    max(glowing.r, max(glowing.g, glowing.b));
  return float4(lerp(color, ramp.rgb, ramp.a), ramp.a > 0.001 ? 0 : saturate(glowAlpha));
#endif
}

float4 PS(VOut i) : SV_Target {
  float4 c = Ground(i);
#ifdef BEYOND_BAND
  // [stockedge] past the map's edge the sea's floor dims over the water's own wide band, as the surround's does ([bedband])
  if (beyondMore.x > 0 && beyondSea.y > 0) bedBand = lerp(beyondLand.y, beyondMore.x, smoothstep(0, 2, beyondSea.y - i.world.y));
#endif
  return float4(BeyondMap(c.rgb, i.world), c.a);
}
)hlsl";

// The ground's colour for the ray tracing scene (Terrain::GroundColours): the shader's blend of the layers, each
// by its texture's average (its smallest level), the upper one read at a level whose texels are about the
// picture's.
const char kGroundColours[] = R"hlsl(
cbuffer TerrainConstants : register(b1) {
  float4 mapSize;
  float4 params;
  float4 specularColor;
  float4 albedoTile[10];
};
Texture2D maskLow : register(t2);
Texture2D maskHigh : register(t3);
Texture2D albedoMaps[10] : register(t6);
RWTexture2D<float4> colours : register(u0);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  colours.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float2 xz = (id.xy + 0.5) / float2(w, h) * mapSize.xy;
  float2 uv = xz * mapSize.zw;
  float4 rawLow = maskLow.SampleLevel(samplerLinearClamp, uv, 0);
  float4 rawHigh = maskHigh.SampleLevel(samplerLinearClamp, uv, 0) * params.y;
  float4 low = saturate(rawLow * 2 - 1), high = saturate(rawHigh * 2 - 1);
  #define AVERAGE(n) albedoMaps[n].SampleLevel(samplerLinear, float2(0.5, 0.5), 16)
  // (and how grassy each layer is, by how green its average is against its red and blue: a meadow's grass, not
  // dirt, rock or sand; the ground cover reads it in the alpha)
  #define GRASSY(c) saturate((c.g - max(c.r, c.b)) / max(c.g, 0.05) * 14)
  float4 albedo = AVERAGE(0);
  float grassy = GRASSY(albedo);
  #define LAYER(n, w) { float4 a = AVERAGE(n); albedo = lerp(albedo, a, w); grassy = lerp(grassy, GRASSY(a), w); }
  LAYER(1, low.x);
  LAYER(2, low.y);
  LAYER(3, low.z);
  LAYER(4, low.w);
  LAYER(5, high.x);
  LAYER(6, high.y);
  LAYER(7, high.z);
  LAYER(8, high.w);
  uint tw, th, levels;
  albedoMaps[9].GetDimensions(0, tw, th, levels);
  float across = tw * albedoTile[9].x * mapSize.x / w;  // (the upper layer's texels over one of the picture's)
  float4 upper = albedoMaps[9].SampleLevel(samplerLinear, xz * albedoTile[9].x, max(log2(max(across, 1)), 0));
  albedo.rgb = lerp(albedo.rgb, upper.rgb, upper.a);
  colours[id.xy] = float4(albedo.rgb, grassy);
}
)hlsl";

// [layerlooks] One level of a layer's texture in its look's colours (Terrain::ApplyLooks), as the texture stores them.
const char kLayerLook[] = R"hlsl(
cbuffer LookConstants : register(b1) {
  float4 tint;  // rgb: tint times brightness; w: the level
  float4 more;  // x: contrast, y: saturation
};
Texture2D source : register(t6);
RWTexture2D<float4> copy : register(u0);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  copy.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float4 c = source.Load(int3(id.xy, (int)tint.w));
  float3 mean = source.SampleLevel(samplerLinear, float2(0.5, 0.5), 16).rgb;
  c.rgb = mean + (c.rgb - mean) * more.x;
  c.rgb = lerp(dot(c.rgb, float3(0.299, 0.587, 0.114)), c.rgb, more.y) * tint.rgb;
  copy[id.xy] = saturate(c);
}
)hlsl";

// [texedit] One level of a layer's texture edited (Terrain::EditLayer): one of its colours given another, a second material mixed in, the
// colour wheel turned, then as kLayerLook. The first two levels are worked out from the texture's finest one; each further one is the mean
// of the level above it as edited, so that from afar the ground has the mean of what it is near by.
const char kLayerEdit[] = R"hlsl(
cbuffer EditConstants : register(b1) {
  float4 tint;    // rgb: tint times brightness; w: the level
  float4 more;    // x: contrast, y: saturation, z: the colour wheel's turn (radians), w: 1 = the normals
  float4 pick;    // rgb: the colour that changes, w: how far from it (in shares of the three)
  float4 become;  // rgb: what it becomes, about as bright to the eye as 1 (the first below 0: its own, times the other way round); w: strength
  float4 mixing;  // x: the second material's share, y: 0 patches, 1 hollows, 2 tops; z: its repeats in one, w: patches across
  float4 there;   // x: 1 = the third map is read
};
Texture2D source : register(t6);
Texture2D second : register(t7);
Texture2D third : register(t8);  // the first material's: b its height
Texture2D above : register(t9);  // the levels from the second on, as edited
RWTexture2D<float4> copy : register(u0);
float Cell(int2 c, int n) {
  c = (c % n + n) % n;
  uint h = (uint)c.x * 374761393u + (uint)c.y * 668265263u + (uint)n * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 0xffff) / 65535.0;
}
float Waves(float2 uv, int n) {
  float2 p = uv * n, f = frac(p);
  int2 c = (int2)floor(p);
  f = f * f * (3 - 2 * f);
  return lerp(lerp(Cell(c, n), Cell(c + int2(1, 0), n), f.x), lerp(Cell(c + int2(0, 1), n), Cell(c + int2(1, 1), n), f.x), f.y);
}
float Eye(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
// How much of the second lies at a place: where `v` (about 0.5, some 0.14 to either side) is over what its share leaves.
float Second(float2 uv, float3 c) {
  if (mixing.x <= 0) return 0;
  if (mixing.x >= 0.999) return 1;
  int n = (int)mixing.w;
  float v = Waves(uv, n) * 0.5 + Waves(uv + 0.37, n * 2) * 0.3 + Waves(uv + 0.71, n * 5) * 0.2;
  if (mixing.y > 0.5) {
    // (against the ground round it, not the whole texture's mean: its large shapes would show as a pattern)
    uint tw, th, levels;
    source.GetDimensions(0, tw, th, levels);
    float round = max(log2(tw / mixing.w) - 1, 0);
    float h = there.x > 0.5 ? third.SampleLevel(samplerLinear, uv, 0).b - third.SampleLevel(samplerLinear, uv, round).b
                            : Eye(c) - Eye(source.SampleLevel(samplerLinear, uv, round).rgb);
    v = 0.5 + (mixing.y > 1.5 ? h : -h) + (v - 0.5) * 0.35;
  }
  float over = 0.5 - 0.085 * log(mixing.x / (1 - mixing.x));
  return smoothstep(over - 0.05, over + 0.05, v);
}
float3 Picked(float3 c) {
  if (become.w <= 0) return c;
  float3 a = c / (dot(c, 1) + 0.02), b = pick.rgb / (dot(pick.rgb, 1) + 0.02);
  float part = 1 - smoothstep(pick.w * 0.5, pick.w, length(a - b));
  float eye = Eye(c);
  float3 to = become.x < 0 ? c * -become.x : eye * become.rgb + (c - eye) * 0.15;
  return lerp(c, to, part * become.w);
}
float4 Texel(int2 at, float2 size) {
  float4 c = source.Load(int3(at, 0));
  float2 uv = (at + 0.5) / size;
  uint w, h, levels;
  second.GetDimensions(0, w, h, levels);
  float share = Second(uv, c.rgb);
  float4 other = mixing.x > 0 ? second.SampleLevel(samplerLinear, uv * mixing.z, max(log2(w * mixing.z / size.x), 0)) : 0;
  if (more.w > 0.5) return lerp(c, other, share);
  c.rgb = lerp(Picked(c.rgb), other.rgb, share);
  float3 mean = Picked(source.SampleLevel(samplerLinear, float2(0.5, 0.5), 16).rgb);
  if (mixing.x > 0) mean = lerp(mean, second.SampleLevel(samplerLinear, float2(0.5, 0.5), 16).rgb, mixing.x);
  c.rgb = mean + (c.rgb - mean) * more.x;
  float s, k;  // (turned about the greys; as bright to the eye as it was)
  sincos(more.z, s, k);
  float eye = Eye(c.rgb);
  float3 turned = c.rgb * k + cross(float3(0.57735, 0.57735, 0.57735), c.rgb) * s + 0.57735 * dot(float3(0.57735, 0.57735, 0.57735), c.rgb) * (1 - k);
  c.rgb = turned + (eye - Eye(turned));
  c.rgb = lerp(Eye(c.rgb), c.rgb, more.y) * tint.rgb;
  return saturate(c);
}
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h, sw, sh, levels;
  copy.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  source.GetDimensions(0, sw, sh, levels);
  int level = (int)(tint.w + 0.5);
  if (level == 0) {
    copy[id.xy] = Texel(id.xy, float2(sw, sh));
    return;
  }
  float4 sum = 0;
  for (int k = 0; k < 4; ++k) {
    int2 at = id.xy * 2 + int2(k & 1, k >> 1);
    if (level == 1) sum += Texel(min(at, int2(sw, sh) - 1), float2(sw, sh));
    else sum += above.Load(int3(min(at, max(int2(sw, sh) >> (level - 1), 1) - 1), level - 2));
  }
  copy[id.xy] = sum / 4;
}
)hlsl";

// [texedit] A level as it is (EditLayer's: what it has written, to where the next level reads it).
const char kLevelCopy[] = R"hlsl(
cbuffer CopyConstants : register(b1) { float4 which; };
Texture2D source : register(t6);
RWTexture2D<float4> copy : register(u0);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  copy.GetDimensions(w, h);
  if (id.x < w && id.y < h) copy[id.xy] = source.Load(int3(id.xy, (int)which.x));
}
)hlsl";

// Where the plants grow (Terrain::CoverDensity): the cover table's rows blended by the layers' masks as the
// shader blends the layers, then more or fewer near trees.
const char kCoverDensity[] = R"hlsl(
cbuffer CoverConstants : register(b1) {
  float4 mapSize;
  float4 params;
  float4 coverA[10];  // per layer: blades, clumps, flowers, dry stalks
  float4 coverB[10];  // per layer: ferns, dry cells' share, weeds' share, 1 where near trees counts
  float4 nearTrees;   // near a tree: blades, clumps, flowers, stalks times these
  float4 nearFern;    // x: and this many more ferns; y: 1 = the mud mask is read [ground mud]; z: 1 = the cover mask is read [cover]
};
Texture2D maskLow : register(t2);
Texture2D maskHigh : register(t3);
Texture2D<float> trees : register(t4);
Texture2D<float> mudMask : register(t5);  // [ground mud] the map's painted mud (Terrain::mudMask)
Texture2D<float> coverMask : register(t6);  // [cover] where the map's cover does not grow (Terrain::CoverMask)
RWTexture2D<float4> outA : register(u0);
RWTexture2D<float4> outB : register(u1);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  outA.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float2 uv = (id.xy + 0.5) / float2(w, h);
  float4 rawLow = maskLow.SampleLevel(samplerLinearClamp, uv, 0);
  float4 rawHigh = maskHigh.SampleLevel(samplerLinearClamp, uv, 0) * params.y;
  float4 low = saturate(rawLow * 2 - 1), high = saturate(rawHigh * 2 - 1);
  float4 a = coverA[0], b = coverB[0];
  #define LAYER(n, w) { a = lerp(a, coverA[n], w); b = lerp(b, coverB[n], w); }
  LAYER(1, low.x);
  LAYER(2, low.y);
  LAYER(3, low.z);
  LAYER(4, low.w);
  LAYER(5, high.x);
  LAYER(6, high.y);
  LAYER(7, high.z);
  LAYER(8, high.w);
  float near = trees.SampleLevel(samplerLinearClamp, uv, 0) * b.w;
  float meadow = a.x;  // [cover] (the blades as the layers give them, before the trees change them: CoverBare's trails)
  a *= lerp(1, nearTrees, near);
  b.x += nearFern.x * near;
  [branch] if (nearFern.y > 0.5) {  // [ground mud] nothing grows on the mask's mud
    uint mw, mh, ml;
    mudMask.GetDimensions(0, mw, mh, ml);
    float bare = 1 - smoothstep(0.1, 0.6, mudMask.SampleLevel(samplerLinearClamp, uv, max(log2(float(mw) / float(w)), 0)));
    a *= bare;
    b.x *= bare;
    meadow *= bare;  // [cover]
  }
  [branch] if (nearFern.z > 0.5) {  // [cover] none where the map's cover mask says, by how much
    uint cw, ch, cl;
    coverMask.GetDimensions(0, cw, ch, cl);
    float keep = 1 - saturate(coverMask.SampleLevel(samplerLinearClamp, uv, max(log2(float(cw) / float(w)), 0)));
    a *= keep;
    b.x *= keep;
    meadow *= keep;
  }
  outA[id.xy] = saturate(a);
  outB[id.xy] = float4(saturate(b.xyz), saturate(meadow));  // ([cover] alpha: the meadow's blades)
}
)hlsl";

struct CoverConstants {
  float mapSize[4], params[4];
  float coverA[10][4], coverB[10][4];
  float nearTrees[4], nearFern[4];  // ([ground mud] nearFern[1]: 1 = the mud mask is read)
};

struct TerrainConstants {
  float mapSize[4];
  float params[4];
  float specularColor[4];
  float albedoTile[10][4];
  float normalTile[9][4];
  float morph[12][4];
  TrackFieldConstants tracks;  // (deep tracks)
  float kindA[10][4], kindB[10][4];
  float mudInfo[4];  // [mud ruts]
  float parallax[4];  // [parallax] (read only by the ground's parallax pipeline)
  float wetInfo[10][4], wetTile[10][4], more[4];  // [rain ground] [ground mud] (read only by the GROUND_MORE pipeline)
  float snowInfo[4], snowSlice[4][4], snowWind[4], snowTune[4];  // [snow ground] (read only by the GROUND_SNOW pipeline; [snowthin] a 4th)
  float snowBake[4];  // [snowbake] (GROUND_SNOW's: x 1 = the hollows' shade read from hollow_)
};

// [snow ground] What the ground's snow pipeline tells lighting.h's snow (terrain.cpp's SnowAround and SnowMakeUp work them out):
// declared before the lighting block, each at what lighting.h's snow is without them.
const char kSnowStatics[] = R"hlsl(#define GROUND_SNOW 1
static float snowLie = 1, snowLess = 0, snowTrodden = 0, snowSky = 1, snowBareSky = 1, snowWet = 0, snowDrift = 0, snowMottle = 0.5;
static bool snowPlain = false;  // [plainsnow] (the patches' noise turned off the map's grid, which shows in it)
static const float3x3 kOffGrid = {0.00, 0.80, 0.60, -0.80, 0.36, -0.48, -0.60, -0.48, 0.64};
static float2 snowEdge = float2(-1, 0);  // (x: the heights' term, -1 none; y: how much it sharpens the edge)
static float snowCover = -1;  // [snowthin] the thin snow's cover here (0..1; -1 none: the heights break the edge up)
static float4 snowSurface = float4(0.50, 0.53, 0.58, 0);  // (linear; w 1 = from the materials)
static float3 snowMatter = float3(1, 0.7, 0.5);           // (creases, roughness, height)
static float3 snowNormal = float3(0, 1, 0);
static float4 snowPacked = float4(0.36, 0.40, 0.48, 0.45);
static float3 snowPackedNormal = float3(0, 1, 0);
#define SNOW_COLOUR snowSurface.rgb
#define SNOW_ROUGH snowMatter.y
#define SNOW_UP snowNormal
#define SNOW_FLAT(lying, fallen) lerp(0.5 * lying * saturate(fallen * 2 - 0.8), lying, snowSurface.w)
#define SNOW_PACKED snowPacked.rgb
)hlsl";

// [m1ground] The ground's look of a map's look file (map_look.h, MapLook::Ground; Terrain::groundLook): a private study of
// Mission 1's, its HLSL kept as it wrote it (its numbers), put into kShader's text at anchors only when the file asks for it
// (ApplyGroundLook), so that elsewhere every ground source is the same text as before. Its level reaches the shader in
// albedoTile[9].w (`basaltMode`; Terrain::Draw: nothing wrote or read that channel before), the file's numbers as
// literals: @@LEVEL@@ its `water`, @@LOWER@@ / @@UPPER@@ 0.03 under it / 0.6 over it, @@CENTER@@ its `wall`, @@AZ@@ its
// `strike`, @@TX@@ / @@TZ@@ the strike's z / minus its x (the wall's face across), @@TILE@@ its `tile`, @@GAIN@@ its `gain`.
// Her ladder: 1 each layer read a second time, turned and moved, laid over itself in broad patches (BColor / BNormal);
// 2 and up those layers' repeats 1.12 times as many, their normals a little flatter, their pale parts a little darker;
// 3 on steep faces that second reading stood up the face (its uphill measured in height); 4 and a third across the face's
// other way, the two blended where the face turns; 5 a damp band along the water's level (darker, a lighter lip over it,
// smoother); 6 the faces near the water rougher and flatter; 7 the basin's wall round `wall`: layer 4's picture laid up the
// face toward `strike`, its relief as light and normal; 8 that relief times `gain` (7: 0.84). At every level layers 4 and 5
// as a pair (her crest / face): each read from both slots' pictures, the second's share (capMix) on broad and high rock and
// on the ridges' crowns.
const char kGroundLayerFns[] = R"hlsl(
// [m1ground] (the map's look file's ground: a layer's normal and colour with its second reading `b` laid over by `k`)
float4 BNormal(float4 a,float4 b,float k,float mode){
 b.xy=mul(b.xy,float2x2(.8,-.6,.6,.8));
 float4 r=lerp(a,b,k);
 r.xy*=mode>1.5?.94:1;
 return r;
}
float4 BColor(float4 a,float4 b,float k,float mode){
 float4 v=lerp(a,b,k);
 if(mode>1.5){
 float pale=smoothstep(.34,.72,dot(v.rgb,float3(.23,.68,.09)));
 v.rgb*=1-.14*pale;
 }
 return v;
}
)hlsl";
const char kGroundMixedDepth[] = R"hlsl(
// [m1ground] (the map's look file's ground: layers 4 and 5's relief as one, by the crest's share)
float mixedDepth(float2 p, float t, float layer, Relief r){
  [branch] if(layer==4 || layer==5)return lerp(materialMaps.SampleGrad(samplerLinear,float3(p*t,4),r.gx*t,r.gy*t).b,materialMaps.SampleGrad(samplerLinear,float3(p*t,5),r.gx*t,r.gy*t).b,r.crown);
  return materialMaps.SampleGrad(samplerLinear,float3(p*t,layer),r.gx*t,r.gy*t).b;
}
)hlsl";
// (after dentXZ: the pair's share of layer 5, capMix)
const char kGroundCrest[] = R"hlsl(
  // [m1ground] (the map's look file's ground) layers 4 and 5 as a pair: the second's share on broad and high rock, all of it
  // on the ridges' crowns
  float gradeRock = length(normalMap.SampleLevel(samplerLinearClamp, uv,0).ag*2-1);
  float wornRock = .68*CloudNoise(i.world*.185)+.32*CloudNoise(i.world*.62)-.5;
  float broadRock = 1-smoothstep(0.7,0.945,gradeRock+wornRock*0.16);
  float highRock = smoothstep(3,8,i.world.y-@@LEVEL@@+wornRock*2.1);
  float faceMix = lerp(0.11,0.93,saturate(broadRock*(.56+.44*highRock)+.1*highRock*(1-broadRock)));
  float ridgeHigh = i.world.y;
  [unroll] for(int axis=0;axis<8;axis++){
    float theta = axis * .7853981634;
    ridgeHigh=max(ridgeHigh,HeightBilinear(i.world.xz+float2(cos(theta),sin(theta))*3.8));
  }
  float crownRock=(1-smoothstep(1.5,3.6,ridgeHigh-i.world.y+wornRock*.52))*smoothstep(1.45,2.85,i.world.y-@@LEVEL@@);
  float capMix=lerp(faceMix,1.0,crownRock);
)hlsl";
// (Ground's three sets of ALBEDO / NORMAL: the wet twins', the mask's mud's, the plain)
const char kGroundWetReads[] = R"hlsl(
  #define ALBEDO2(n,k) BColor(WetAlbedo(albedoMaps[k], n, LXZ, stepX, stepY), lerp(WetAlbedo(albedoMaps[k], n, bp, bx, by), WetAlbedo(albedoMaps[k], n, qp, qx, qy),crossMix), basaltMix, basaltMode)
  #define ALBEDO(n) ((n==4 || n==5) ? lerp(ALBEDO2(n,4),ALBEDO2(n,5),capMix) : ALBEDO2(n,n))
  #define NORMAL2(n,k) BNormal(WetNormal(normalMaps[k], n, LXZ, stepX, stepY), lerp(WetNormal(normalMaps[k], n, bp, bx, by), WetNormal(normalMaps[k], n, qp, qx, qy),crossMix), basaltMix, basaltMode)
  #define NORMAL(n) ((n==4 || n==5) ? lerp(NORMAL2(n,4),NORMAL2(n,5),capMix) : NORMAL2(n,n))
)hlsl";
const char kGroundReads[] = R"hlsl(
  #define ALBEDO2(n,k) BColor(albedoMaps[k].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x), BREAD2(n,k), basaltMix, basaltMode)
  #define ALBEDO(n) ((n==4 || n==5) ? lerp(ALBEDO2(n,4),ALBEDO2(n,5),capMix) : ALBEDO2(n,n))
  #define NORMAL2(n,k) BNormal(LayerNormal(normalMaps[k].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y), BNREAD2(n,k), basaltMix, basaltMode)
  #define NORMAL(n) ((n==4 || n==5) ? lerp(NORMAL2(n,4),NORMAL2(n,5),capMix) : NORMAL2(n,n))
)hlsl";
// (before the layers are laid: her second and third readings' places, how much of them, and the macros that read them)
const char kGroundBasalt[] = R"hlsl(
  // [m1ground] (the map's look file's ground: its level in albedoTile[9].w)
  float basaltMode = albedoTile[9].w;
  float basaltMix = 0;
  float2x2 bTurn = float2x2(.8,-.6,.6,.8);
  float2 bp = mul(bTurn, LXZ) * .836 + float2(26.3,17.7);
  float2 bx = mul(bTurn, stepX)*.836, by = mul(bTurn, stepY)*.836;
  [branch] if(basaltMode > .5) {
    float f = .63*CloudNoise(float3(xz*.093,2.71))+.27*CloudNoise(float3(xz*.224,6.37))+.1*CloudNoise(float3(xz*.79,5.31));
    basaltMix = smoothstep(.36,.64,f) * smoothstep(.008,.034,max(length(stepX),length(stepY)));
  }

  // Keep horizontal detail. Reuse the rotated set on steep rock, with the uphill coordinate measured in height.
  float2 leanFace = (normalMap.SampleLevel(samplerLinearClamp, uv,0).ag*2-1)*mirrored;
  float steepFace=length(leanFace);
  float sideFace=abs(leanFace.x)-abs(leanFace.y);
  float2 upFace=sideFace>0 ? float2(-sign(leanFace.x),0) : float2(0,-sign(leanFace.y));
  float2 climbFace=float2(ddx(i.world.y),ddy(i.world.y))*exp2(temporal.x);
  float fadeFace=1-smoothstep(.19,.52,max(length(stepX),length(stepY)));
  float strengthFace=saturate(basaltMode-2)*fadeFace;
  float reachFace=smoothstep(.58,.74,steepFace);
  float weightFace=smoothstep(.74,.94,steepFace)*smoothstep(0,.22,abs(sideFace));
  if(strengthFace>0 && steepFace>.74){
    float2 flatFace=1-abs(upFace);
    bp=mul(bTurn,xz*flatFace+upFace*i.world.y)*.98+float2(26.3,17.7);
    bx=mul(bTurn,stepX*flatFace+upFace*climbFace.x)*.98;
    by=mul(bTurn,stepY*flatFace+upFace*climbFace.y)*.98;
  }
  if(basaltMode>2) basaltMix=basaltMix*(1-reachFace)+strengthFace*.86*weightFace;
  float2 qp=bp,qx=bx,qy=by;
  float crossMix=0;
  if(basaltMode>3.5 && steepFace>.74){
    float2 otherUp=-sign(leanFace)*(1-abs(upFace));
    float2 acrossFace=1-abs(otherUp);
    qp=mul(bTurn,xz*acrossFace+otherUp*i.world.y)*.98+float2(26.3,17.7);
    qx=mul(bTurn,stepX*acrossFace+otherUp*climbFace.x)*.98;
    qy=mul(bTurn,stepY*acrossFace+otherUp*climbFace.y)*.98;
    crossMix=.5*(1-smoothstep(0,.33,abs(sideFace)));
    basaltMix=.88*fadeFace*smoothstep(.74,.93,steepFace);
  }
  #define BMAT2(n,k) lerp(materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[n].x, k), stepX * albedoTile[n].x, stepY * albedoTile[n].x).rgb, lerp(materialMaps.SampleGrad(samplerAniso, float3(bp * albedoTile[n].x, k), bx * albedoTile[n].x, by * albedoTile[n].x).rgb, materialMaps.SampleGrad(samplerAniso, float3(qp * albedoTile[n].x, k), qx * albedoTile[n].x, qy * albedoTile[n].x).rgb,crossMix), basaltMix)
  #define BMAT(n) ((n==4 || n==5) ? lerp(BMAT2(n,4),BMAT2(n,5),capMix) : BMAT2(n,n))
  #define BREAD2(n,k) lerp(albedoMaps[k].SampleGrad(samplerAniso, bp * albedoTile[n].x, bx * albedoTile[n].x, by * albedoTile[n].x), albedoMaps[k].SampleGrad(samplerAniso, qp * albedoTile[n].x, qx * albedoTile[n].x, qy * albedoTile[n].x),crossMix)
  #define BNREAD2(n,k) lerp(LayerNormal(normalMaps[k].SampleGrad(samplerAniso, bp * normalTile[n].x, bx * normalTile[n].x, by * normalTile[n].x), normalTile[n].y), LayerNormal(normalMaps[k].SampleGrad(samplerAniso, qp * normalTile[n].x, qx * normalTile[n].x, qy * normalTile[n].x), normalTile[n].y),crossMix)
)hlsl";
// (before the light: 5 and up the water-level band, 6 and up the faces near the water; 7 and up the basin's wall)
const char kGroundBand[] = R"hlsl(
    // [m1ground] (the map's look file's ground: 5 and up) a damp band along the water's level, a lighter lip over it
    if(albedoTile[9].w>4.5 && abs(i.world.y-@@LEVEL@@)<1.7){
      float3 stonePoint=i.world;
      float soft=CloudNoise(stonePoint*.95);
      float chip=CloudNoise(stonePoint*7.1);
      float grain=CloudNoise(stonePoint*32);
      float above=stonePoint.y-@@LEVEL@@;
      float band=(1-smoothstep(.12,.87,above+.65*(soft-.5)+.22*(chip-.5)))*smoothstep(-.66,-.09,above);
      float lip=smoothstep(.16,.44,above)*(1-smoothstep(.55,1.39,above))*smoothstep(.28,.85,base.y);
      float scatter=smoothstep(.45,.77,.55*chip+.3*soft+.15*grain);
      albedo.rgb*=1-.17*band;
      albedo.rgb+=float3(.072,.063,.051)*lip*scatter;
      roughness=lerp(roughness,.58,band*.54);
    }
)hlsl";
const char kGroundSkin[] = R"hlsl(
    // [m1ground] (6 and up) the faces near the water rougher and a little flatter
    if(albedoTile[9].w>5.5){
      float skin=(1-smoothstep(.48,2.8,abs(i.world.y-@@LEVEL@@)))*(1-smoothstep(.68,.96,base.y));
      roughness=lerp(roughness,max(roughness,.72),skin);
      N=normalize(lerp(N,base,skin*.18));
    }
)hlsl";
const char kGroundWall[] = R"hlsl(
    // [m1ground] (7 and up) Mission 1 eastern wall of the basin. Follow the local strike, with vertical scale measured in world height.
    float3 wallDx=ddx(i.world),wallDy=ddy(i.world);
    float wallPixel=max(length(wallDx),length(wallDy));
    float wallMask=(1-smoothstep(12,24,length(i.world.xz-float2(@@CENTER@@)))) *
      (1-smoothstep(.53,.86,base.y))*smoothstep(@@LOWER@@,@@UPPER@@,i.world.y)*
      (1-smoothstep(.045,.14,wallPixel))*smoothstep(.18,.68,dot(base.xz,float2(@@AZ@@)));
    [branch] if(albedoTile[9].w>6.5 && wallMask>.001){
      float3 U=float3(@@TX@@,0,@@TZ@@),V=float3(0,1,0);
      float2 uvWall=float2(dot(i.world,U),i.world.y)/@@TILE@@;
      float2 dxWall=float2(dot(wallDx,U),wallDx.y)/@@TILE@@;
      float2 dyWall=float2(dot(wallDy,U),wallDy.y)/@@TILE@@;
      float3 swatch=albedoMaps[4].SampleGrad(samplerAniso,uvWall,dxWall,dyWall).rgb;
      float3 meanWall=albedoMaps[4].SampleGrad(samplerAniso,uvWall,dxWall*14,dyWall*14).rgb;
      float2 chips=LayerNormal(normalMaps[4].SampleGrad(samplerAniso,uvWall,dxWall,dyWall),normalTile[4].y).xy;
      float reliefWall=clamp(dot((swatch-meanWall)/max(meanWall,.08),float3(.24,.66,.10)),-.48,.48);
      float gainWall=wallMask*(albedoTile[9].w>7.5?@@GAIN@@:.84);
      albedo.rgb*=1+gainWall*(.045+reliefWall*.86);
      float3 facet=U*chips.x+V*chips.y;
      N=normalize(N+gainWall*.61*(facet-base*dot(facet,base)));
      roughness=lerp(roughness,max(roughness,.67),wallMask);
    }
)hlsl";

// A number as an HLSL literal in brackets ("(17.5)", "(-0.866)": no "--" where it follows a minus), whatever the locale.
std::string GroundNumber(double v) {
  std::ostringstream o;
  o.imbue(std::locale::classic());
  o.precision(9);
  o << '(' << v << ')';
  return o.str();
}
// Two as an HLSL float2's insides ("412, 265").
std::string GroundPair(const double v[2]) {
  std::ostringstream o;
  o.imbue(std::locale::classic());
  o.precision(9);
  o << v[0] << ", " << v[1];
  return o.str();
}

// [siderock] The layers a map's look file names under "rock_from_the_side" (map_look.h, MapLook::Ground::side), read from the side on steep
// ground: their three pictures laid against the face, seen along x or along z (the two blended where the face turns), instead of from
// straight above, where a wall draws them out into streaks. In the shader's text only on such a map; @@SIDE@@ the layers as bits.
const char kSideFns[] = R"hlsl(
// [siderock] sideShare: how much of a named layer is read from the side here; sideTurn: the reading along x's share of that
static float sideShare = 0, sideTurn = 0;
static float2 sideA = 0, sideAx = 0, sideAy = 0, sideB = 0, sideBx = 0, sideBy = 0;  // the places and their steps, world units
static float4 sideLeanA = 0, sideLeanB = 0;  // a normal's x and y on each, as leans of the flat ground's (xy: of its x; zw: of its y)
#define SIDE(n) (((@@SIDE@@u >> (n)) & 1u) != 0u)
float4 SideColor(Texture2D t, float s) {
  float4 a = 0;
  [branch] if (sideTurn < 1) a = t.SampleGrad(samplerAniso, sideA * s, sideAx * s, sideAy * s);
  [branch] if (sideTurn > 0) a = lerp(a, t.SampleGrad(samplerAniso, sideB * s, sideBx * s, sideBy * s), sideTurn);
  return a;
}
float3 SideMatter(int n, float s) {
  float3 a = 0;
  [branch] if (sideTurn < 1) a = materialMaps.SampleGrad(samplerAniso, float3(sideA * s, n), sideAx * s, sideAy * s).rgb;
  [branch] if (sideTurn > 0) a = lerp(a, materialMaps.SampleGrad(samplerAniso, float3(sideB * s, n), sideBx * s, sideBy * s).rgb, sideTurn);
  return a;
}
float4 SideLean(float4 v, float4 lean) { return float4(v.x * lean.xy + v.y * lean.zw, v.zw); }
float4 SideNormal(Texture2D t, float2 tile) {
  float4 a = 0;
  float s = tile.x;
  [branch] if (sideTurn < 1) a = SideLean(LayerNormal(t.SampleGrad(samplerAniso, sideA * s, sideAx * s, sideAy * s), tile.y), sideLeanA);
  [branch] if (sideTurn > 0) a = lerp(a, SideLean(LayerNormal(t.SampleGrad(samplerAniso, sideB * s, sideBx * s, sideBy * s), tile.y), sideLeanB), sideTurn);
  return a;
}
float2 SideStep(float3 world, bool alongX) { return alongX ? float2(world.z, -world.y) : float2(world.x, -world.y); }
)hlsl";
// (after the ALBEDO / NORMAL macros, before the layers are laid)
const char kSideHere[] = R"hlsl(
  // [siderock] from about 38 degrees on, all of it from 52
  [branch] if (look > 0.5) {
    float2 lie = (normalMap.SampleLevel(samplerLinearClamp, uv, 0).ag * 2 - 1) * mirrored;
    float up = sqrt(saturate(1 - dot(lie, lie)));
    sideShare = 1 - smoothstep(0.62, 0.79, up);
    [branch] if (sideShare > 0) {
      float2 turn = pow(abs(lie), 4);
      sideTurn = smoothstep(0.2, 0.8, turn.x / max(turn.x + turn.y, 1e-6));
      float3 across = ddx(i.world) * exp2(temporal.x), down = ddy(i.world) * exp2(temporal.x);
      sideA = SideStep(i.world, false), sideAx = SideStep(across, false), sideAy = SideStep(down, false);
      sideB = SideStep(i.world, true), sideBx = SideStep(across, true), sideBy = SideStep(down, true);
      // the pictures' right and down in the world (along x or z, and straight down), as leans in the flat ground's terms: what the turn
      // below (axisX, SlopeUp, axisZ) lays there
      float3 face = float3(lie.x, up, lie.y), half_ = normalize(face + float3(0, 1, 0));
      float3 east = float3(1 - 2 * half_.x * half_.x, -face.x, -2 * half_.z * half_.x);
      float3 south = float3(-2 * half_.x * half_.z, -face.z, 1 - 2 * half_.z * half_.z);
      sideLeanA = float4(east.x, south.x, -east.y, -south.y);
      sideLeanB = float4(east.z, south.z, -east.y, -south.y);
#ifdef GROUND_PARALLAX
      sunSeen = lerp(sunSeen, 1, sideShare);  // (the relief's own shade is read from above: streaks here)
#endif
    }
  }
)hlsl";
// (the plain pipelines' readings: from above, from the side, or both where one goes over into the other)
const char kSideOver[] = R"hlsl(
float4 SideOver(Texture2D t, float s, float2 xz, float2 stepX, float2 stepY) {
  float4 v = 0;
  [branch] if (sideShare < 1) v = t.SampleGrad(samplerAniso, xz * s, stepX * s, stepY * s);
  [branch] if (sideShare > 0) v = lerp(v, SideColor(t, s), sideShare);
  return v;
}
float4 SideNormalOver(Texture2D t, float2 tile, float2 xz, float2 stepX, float2 stepY) {
  float4 v = 0;
  [branch] if (sideShare < 1) v = LayerNormal(t.SampleGrad(samplerAniso, xz * tile.x, stepX * tile.x, stepY * tile.x), tile.y);
  [branch] if (sideShare > 0) v = lerp(v, SideNormal(t, tile), sideShare);
  return v;
}
)hlsl";
std::string ApplySideRock(unsigned layers) {
  std::string s = kShader;
  auto put = [&](const char* text) {
    std::string b = text + 1;
    for (size_t at; (at = b.find("@@SIDE@@")) != std::string::npos;) b.replace(at, 8, std::to_string(layers));
    return b;
  };
  struct Edit {
    std::string anchor, text;
    int times;
  };
  const std::string flatA = "#define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)\n";
  const std::string flatN = "#define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)\n";
  const std::string wetA = "#define ALBEDO(n) WetAlbedo(albedoMaps[n], n, LXZ, stepX, stepY)\n", wetN = "#define NORMAL(n) WetNormal(normalMaps[n], n, LXZ, stepX, stepY)\n";
  // (a named layer: the side's reading over the plain one; each read only where it counts. LayerNormal here, not in kSideFns' place: it stands above)
  auto both = [](const std::string& flat, const char* flatName, const char* name, const char* side) {
    std::string f = flat;
    f.replace(0, std::string("#define ").size() + std::strlen(name), std::string("#define ") + flatName);
    return f + "  #define " + name + "(n) (SIDE(n) ? " + side + " : " + flatName + "(n))\n";
  };
  const std::string material = "materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[n].x, n), stepX * albedoTile[n].x, stepY * albedoTile[n].x).rgb";
  std::string base = material;
  for (size_t at; (at = base.find("[n]")) != std::string::npos;) base.replace(at, 3, "[0]");
  base.replace(base.find(", n)"), 4, ", 0)");
  const Edit edits[] = {
      {flatA, both(flatA, "FLAT_ALBEDO", "ALBEDO", "SideOver(albedoMaps[n], albedoTile[n].x, LXZ, stepX, stepY)"), 2},
      {flatN, both(flatN, "FLAT_NORMAL", "NORMAL", "SideNormalOver(normalMaps[n], normalTile[n].xy, LXZ, stepX, stepY)"), 2},
      {wetA, both(wetA, "FLAT_ALBEDO", "ALBEDO", "lerp(FLAT_ALBEDO(n), SideColor(albedoMaps[n], albedoTile[n].x), sideShare)"), 1},
      {wetN, both(wetN, "FLAT_NORMAL", "NORMAL", "lerp(FLAT_NORMAL(n), SideNormal(normalMaps[n], normalTile[n].xy), sideShare)"), 1},
      {"  // a layer laid over what is there only where it is there: a share of nothing changes nothing, and a\n",
       put(kSideHere) + "  // a layer laid over what is there only where it is there: a share of nothing changes nothing, and a\n", 1},
      {"    float3 m = " + base + ";\n", "    float3 m = " + base + ";\n    [branch] if (SIDE(0) && sideShare > 0) m = lerp(m, SideMatter(0, albedoTile[0].x), sideShare);\n", 1},
      {"      float3 m = " + material + "; \\\n", "      float3 m = " + material + "; \\\n      [branch] if (SIDE(n) && sideShare > 0) m = lerp(m, SideMatter(n, albedoTile[n].x), sideShare); \\\n", 1},
      {"#ifdef SURFACE_DEEP_TRACKS\n// [mud ruts] The map's mud material", put(kSideFns) + put(kSideOver) + "#ifdef SURFACE_DEEP_TRACKS\n// [mud ruts] The map's mud material", 1},
  };
  std::string copy = s;
  for (const Edit& e : edits) {
    int found = 0;
    for (size_t at = 0; (at = copy.find(e.anchor, at)) != std::string::npos; at += e.text.size(), ++found) copy.replace(at, e.anchor.size(), e.text);
    if (found != e.times) {
      fprintf(stderr, "render: the map's look file: the ground's shader source is not as expected (rock from the side: \"%.60s\" %d times): left as it is\n", e.anchor.c_str(), found);
      return s;
    }
  }
  return copy;
}

// kShader with the ground's look put in (`ground` null or its level 0: kShader as it is). Each anchor must be in the text
// once; the edits are made to a copy, which is taken only if every one is: else one line in the log and kShader as it is.
std::string ApplyGroundLook(const MapLook::Ground* ground) {
  std::string s = kShader;
  if (ground && ground->level < 1 && ground->side) return ApplySideRock(ground->side);  // [siderock]
  if (!ground || ground->level < 1 || ground->level > 8) return s;
  const int level = ground->level;
  auto put = [&](const char* text) {  // (the block with the file's numbers; its raw string's first line break left out)
    std::string b = text + 1;
    const std::pair<const char*, std::string> tokens[] = {
        {"@@LEVEL@@", GroundNumber(ground->water)},
        {"@@LOWER@@", GroundNumber(ground->water - 0.03)},
        {"@@UPPER@@", GroundNumber(ground->water + 0.6)},
        {"@@CENTER@@", GroundPair(ground->wall)},
        {"@@AZ@@", GroundPair(ground->strike)},
        {"@@TX@@", GroundNumber(ground->strike[1])},
        {"@@TZ@@", GroundNumber(-ground->strike[0])},
        {"@@TILE@@", GroundNumber(ground->tile)},
        {"@@GAIN@@", GroundNumber(level >= 8 ? ground->gain : 0.84)},
    };
    for (const auto& [token, value] : tokens)
      for (size_t at = b.find(token); at != std::string::npos; at = b.find(token, at + value.size())) b.replace(at, std::strlen(token), value);
    return b;
  };
  struct Edit {
    const char* anchor;
    std::string text;
    bool replace;  // the anchor replaced by `text`; else `text` put before it
  };
  std::vector<Edit> edits = {
      {"float4 LayerNormal(float4 raw, float up) {\n", put(kGroundLayerFns), false},
      {"  float tileA, tileB;    // repeats per world unit\n", "  float crown;          // [m1ground] layer 5's share of the pair 4 and 5 (capMix)\n", false},
      {"float ReliefAt(Relief r, float2 p) {\n", put(kGroundMixedDepth), false},
      {"    za = (materialMaps.SampleGrad(samplerLinear, float3(p * r.tileA, r.sliceA), r.gx * r.tileA, r.gy * r.tileA).b - 0.5) * r.deepA;\n",
       "    za = (mixedDepth(p,r.tileA,r.sliceA,r) - 0.5) * r.deepA;\n", true},
      {"    hb = materialMaps.SampleGrad(samplerLinear, float3(p * r.tileB, r.sliceB), r.gx * r.tileB, r.gy * r.tileB).b;\n",
       "    hb = mixedDepth(p,r.tileB,r.sliceB,r);\n", true},
      {"float2 GroundParallax(float3 world, ", "float2 GroundParallax(float crown, float3 world, ", true},
      {"  Relief r;\n", "  Relief r; r.crown=crown;\n", true},
      {"  [branch] if (r.richB > 1.5) r.meanB = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, up), 16).b;  // [softblend]\n",
       "  [branch] if (r.richB > 1.5) r.meanB = ((up==4 || up==5) ? lerp(materialMaps.SampleLevel(samplerLinear,float3(.5,.5,4),16).b,materialMaps.SampleLevel(samplerLinear,float3(.5,.5,5),16).b,crown) : materialMaps.SampleLevel(samplerLinear,float3(.5,.5,up),16).b);  // [softblend]\n",
       true},
      {"  float2 dentXZ = xz;\n", "  float2 dentXZ = xz;\n" + put(kGroundCrest), true},
      {"    lxz = GroundParallax(i.world, ", "    lxz = GroundParallax(capMix, i.world, ", true},
      {"  #define ALBEDO(n) WetAlbedo(albedoMaps[n], n, LXZ, stepX, stepY)\n  #define NORMAL(n) WetNormal(normalMaps[n], n, LXZ, stepX, stepY)\n",
       put(kGroundWetReads), true},
      {"  #define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)\n"
       "  #define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)\n"
       "  #define MORE_BASE(m) groundHeight = m.b;\n",
       put(kGroundReads) + "  #define MORE_BASE(m) groundHeight = m.b;\n", true},
      {"  #define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, LXZ * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)\n"
       "  #define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, LXZ * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)\n"
       "  #define MORE_BASE(m)\n",
       put(kGroundReads) + "  #define MORE_BASE(m)\n", true},
      {"  // a layer laid over what is there only where it is there: a share of nothing changes nothing, and a\n", put(kGroundBasalt), false},
      {"    float3 m = materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[0].x, 0), stepX * albedoTile[0].x, stepY * albedoTile[0].x).rgb;\n",
       "    float3 m = BMAT(0);\n", true},
      {"      float3 m = materialMaps.SampleGrad(samplerAniso, float3(LXZ * albedoTile[n].x, n), stepX * albedoTile[n].x, stepY * albedoTile[n].x).rgb; \\\n",
       "      float3 m = BMAT(n); \\\n", true},
      {"        float mean = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, n), 16).b; \\\n",
       "        float mean = ((n==4 || n==5) ? lerp(materialMaps.SampleLevel(samplerLinear,float3(.5,.5,4),16).b,materialMaps.SampleLevel(samplerLinear,float3(.5,.5,5),16).b,capMix) : materialMaps.SampleLevel(samplerLinear,float3(.5,.5,n),16).b); \\\n",
       true},
      // (the wide tint over all, as it was: not a pair, no second reading)
      {"  float4 upper = ALBEDO(9);\n", "  float4 upper = albedoMaps[9].SampleGrad(samplerAniso, LXZ * albedoTile[9].x, stepX * albedoTile[9].x, stepY * albedoTile[9].x);\n", true},
  };
  // (the light's blocks, each from its level on: below it her shader's own test of albedoTile[9].w left them doing nothing)
  std::string light;
  if (level >= 5) light += put(kGroundBand);
  if (level >= 6) light += put(kGroundSkin);
  if (level >= 7) light += put(kGroundWall);
  if (!light.empty())
    edits.push_back({"    float3 lit = ModernLight(ToLinear(albedo.rgb), 0, roughness, creases, ToLinear(glowing) * 2.5, N, i.world, shadow);\n", light, false});
  std::string copy = s;
  for (size_t k = 0; k < edits.size(); ++k) {
    const std::string anchor = edits[k].anchor;
    const size_t at = copy.find(anchor);
    if (at == std::string::npos || copy.find(anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the map's look file: the ground's shader source is not as expected (edit %zu of %zu): left as it is\n", k + 1, edits.size());
      return s;
    }
    if (edits[k].replace) copy.replace(at, anchor.size(), edits[k].text);
    else copy.insert(at, edits[k].text);
  }
  return copy;
}

// The ground's shader as the scene draws it. [parallax] `parallax`: with the relief close by (GROUND_PARALLAX), the
// ground's parallax pipeline's; without it the source is as it always was. [ground mud] [rain ground] `more`: with the
// mask's mud (GROUND_MORE; the modern look only), `wet`: and the wet twins (GROUND_WET). [snow ground] `snow`: and the lying
// snow's own (GROUND_SNOW, with the other two). [leftover] `matt`: dry ground matt at grazing light (GROUND_MATT,
// Terrain::mattGrazing: a variant of each, MattVariant); without it the source is as it was. [setonsv123] `v123`: her
// SETONS_R's second part where it was read (V123Look), her masks at `landSlot` (setons_astra_ground.h). [m1ground]
// `ground`: the map's look file's ground (Terrain::groundLook; its level 0: none), put into kShader (ApplyGroundLook).
std::string GroundSource(bool astra, const AstraLook* v123, const MapLook::Ground& ground, bool parallax, bool more = false,
                         bool wet = false, bool snow = false, bool matt = false, int landSlot = kAstraLandSlot) {
  // (the modern look has its own water: water.cpp)
  // (deep tracks: what the ground's shader read of them, for the lying snow and the puddles in ModernLight)
  std::string source = std::string(matt ? "#define GROUND_MATT 1\nstatic float groundGraze = 0;\nstatic float groundDry = 1;\n" : "") +  // [leftover] (lighting.h)
         std::string(snow ? kSnowStatics : "") + (wet ? "#define GROUND_WET 1\n" : "") + (more ? "#define GROUND_MORE 1\n" : "") +
         (parallax ? "#define GROUND_PARALLAX 1\n" : "") +
         "#define MODERN_WATER 1\n#define SUN_MASK_BUFFER 1\n" +  // [shadowmask] (lighting.h: the sun's shadow mask, from a buffer)
         "#define AIR_SMOOTH 1\n" +  // [weather] (view.h, AirAt: the light in the air read smoothly across the picture)
         "#define SURFACE_PUDDLES 1.0\n#define SURFACE_TRACKS 1\n" +
         "#define SURFACE_DEEP_TRACKS 1\nstatic float4 deepTrack = 0;\nstatic float4 deepSlope = 0;\nstatic float deepWater = 0;\n" +
         "static float2 deepGloss = 0;\n" +  // [mud ruts] (the mud's roughness and share, MudInRuts)
         "#define GROUND_STILL 1\nstatic float groundStill = 0;\n" +  // [puddlesun] (the mud's still water, MudLayer; lighting.h)
         "static float4 deepDent = 0;\n" +   // [dents] (the shell holes', DeepTracksOn)
         "static float bedBand = 0;\n#define BEYOND_BAND (bedBand > 0 ? bedBand : beyondLand.y)\n" +  // [stockedge] (PS, below)
         kViewShaderBlock + RayShaders() + kLightingShaderBlock + ApplyGroundLook(&ground);  // [m1ground]
  ApplyCinematic(&source, CinematicPart::kGround);  // [cinematic] (nothing when off)
  ApplySetons77(&source, CinematicPart::kGround, astra);  // [setons77] (nothing when off; astra: Terrain::astraMap)
  ApplySetonsAstraGround(&source, astra, v123, landSlot);  // [setonsastra] (nothing when off) [setonsv123]
  return source;
}

// [setonsv123] Her look where her SETONS_R's second part was read (World::astraSetons), else null.
static const AstraLook* V123Look(const Terrain& t) { return t.astraMap && t.astraSetons && t.astraSetons->on() ? &t.astraSetons->look : nullptr; }

// Where the kinds of ground lie (Terrain::GroundKinds): the layers' kinds blended by their masks as the shader
// blends the layers.
const char kGroundKinds[] = R"hlsl(
cbuffer KindConstants : register(b1) {
  float4 mapSize;
  float4 params;
  float4 kindA[10];  // per layer: snow, mud, sand, grass
  float4 kindB[10];  // dirt, hard
};
Texture2D maskLow : register(t2);
Texture2D maskHigh : register(t3);
Texture2D<float> mudMask : register(t4);  // [ground mud] the map's painted mud (Terrain::mudMask; params.w 1: read)
RWTexture2D<float4> kinds : register(u0);
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  kinds.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float2 uv = (id.xy + 0.5) / float2(w, h);
  float4 low = saturate(maskLow.SampleLevel(samplerLinearClamp, uv, 0) * 2 - 1);
  float4 high = saturate(maskHigh.SampleLevel(samplerLinearClamp, uv, 0) * params.y * 2 - 1);
  float4 a = kindA[0], b = kindB[0];
  #define LAYER(n, w) { a = lerp(a, kindA[n], w); b = lerp(b, kindB[n], w); }
  LAYER(1, low.x);
  LAYER(2, low.y);
  LAYER(3, low.z);
  LAYER(4, low.w);
  LAYER(5, high.x);
  LAYER(6, high.y);
  LAYER(7, high.z);
  LAYER(8, high.w);
  float4 k = saturate(float4(a.z, a.w, a.x, b.y));  // sand, grass, snow, hard
  [branch] if (params.w > 0.5) {  // [ground mud] the mask's mud is mud (none of the four: the rest is dirt and mud)
    uint mw, mh, ml;
    mudMask.GetDimensions(0, mw, mh, ml);
    k *= 1 - mudMask.SampleLevel(samplerLinearClamp, uv, max(log2(float(mw) / float(w)), 0));
  }
  kinds[id.xy] = k;
}
)hlsl";

struct KindConstants {
  float mapSize[4], params[4];
  float kindA[10][4], kindB[10][4];
};

// [snow ground] The snow's shelter over the map (Terrain::SnowShelter), once. Per texel:
//   r the mask's mud (copied: the snow pipeline reads it here, its own register being this one);
//   g how much of the sky the place sees: by the map's heights, in sixteen ways out to some 85 world units, the highest the
//     ground rises against the place each way and the sky over that as a level surface sees it (cos^2 of the rise; beyond
//     the map's edge the map mirrored, as the ground beyond it is drawn), then less by what the props beside it take (World's
//     raster, snow_ground.h);
//   b the trees' crowns over it (the raster);
//   a how much deeper or shallower than elsewhere the wind lays the snow there (0.5 as elsewhere): deeper in hollows (the
//     ground rising round it, out to 16 units) and in the lee of rises (the ground rising toward the wind, out to 32 units),
//     shallower on crests and windward slopes (falling away toward the wind), and the props' tails, scoops and wells; [snow
//     mask] and where the map has a painted drift mask (remap.json's "snow_drift_mask"), its laying added (0.5 as elsewhere,
//     above deeper, below scoured: (m * 2 - 1) times its strength), at its level nearest the shelter's size.
const char kSnowShelter[] = R"hlsl(
cbuffer ShelterConstants : register(b1) {
  float4 mapSize;  // width, height, 1 / width, 1 / height
  float4 params;   // x world height of the largest height value, y 1 = the mud mask is read, w 1 = the props are read
  float4 wind;     // xy the way the wind blows (unit length); [snow mask] z the drift mask's strength (0: none)
};
Texture2D<float> heightMap : register(t0);
Texture2D<float> mudMask : register(t4);
Texture2D<float> driftMask : register(t6);  // [snow mask] the map's painted drift mask
Texture2D props : register(t5);  // r the share of the sky solid props take, g the trees' crowns over the place, b their drifts
RWTexture2D<float4> shelter : register(u0);
float HeightOf(float2 p) {
  p = MirrorUv(p * mapSize.zw) * mapSize.xy;
  return heightMap.SampleLevel(samplerLinearClamp, (p + 0.5) / (mapSize.xy + 1), 0) * params.x;
}
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  shelter.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float2 uv = (id.xy + 0.5) / float2(w, h);
  float2 p = uv * mapSize.xy;
  float here = HeightOf(p);
  float sky = 0, rise = 0, risen = 0;
  [loop] for (int d = 0; d < 16; ++d) {
    float a = (d + 0.5) * (6.2831853 / 16);
    float2 way = float2(cos(a), sin(a));
    float most = 0, r = 0.5;
    [loop] for (int k = 0; k < 24; ++k) {
      float t = (HeightOf(p + way * r) - here) / r;  // (the rise toward that place: the tangent of its angle)
      most = max(most, t);
      if (r <= 16) rise += t, risen += 1;
      r *= 1.25;
    }
    sky += 1 / (1 + most * most);  // (cos^2 of the highest rise)
  }
  sky /= 16;
  // toward the wind: how the ground rises that way (the lee of what stands up there), or falls away (a crest, a windward
  // slope): the mean rise out to 32 units along three lines four units apart (a mean, not the highest: no streaks down the wind)
  float upwind = 0, counted = 0;
  [loop] for (int side = -1; side <= 1; ++side)
    [loop] for (float far = 1; far <= 32; far *= 1.35) {
      float2 at = p - wind.xy * far + float2(-wind.y, wind.x) * (4.0 * side);
      upwind += clamp((HeightOf(at) - here) / max(far, 4.0 * abs(side)), -0.3, 0.6);
      counted += 1;
    }
  float lay = clamp(2.5 * rise / max(risen, 1) + 2.5 * upwind / counted, -1, 1);
  float4 near = params.w > 0.5 ? props.SampleLevel(samplerLinearClamp, uv, 0) : float4(0, 0, 0.5, 0);
  sky *= 1 - near.r;
  float mud = 0;
  [branch] if (params.y > 0.5) {  // (at the mask's level nearest the shelter's size)
    uint mw, mh, ml;
    mudMask.GetDimensions(0, mw, mh, ml);
    mud = mudMask.SampleLevel(samplerLinearClamp, uv, max(log2(float(mw) / float(w)), 0));
  }
  float painted = 0;
  [branch] if (wind.z > 0) {  // [snow mask]
    uint dw, dh, dl;
    driftMask.GetDimensions(0, dw, dh, dl);
    painted = (driftMask.SampleLevel(samplerLinearClamp, uv, max(log2(float(dw) / float(w)), 0)) * 2 - 1) * wind.z;
  }
  shelter[id.xy] = float4(mud, sky, near.g, saturate(0.5 + 0.5 * clamp(lay + near.b * 2 - 1 + painted, -1, 1)));
}
)hlsl";

struct ShelterConstants {
  float mapSize[4], params[4], wind[4];
};

// What kind of ground a layer is by its name ("/env/evergreen2/layers/evgrass005_albedo.dds", "sand_wet"): shares
// of snow, mud, sand, grass, dirt, hard ground. `kind`, where given (remap.json's "ground", the viewer's
// --ground-kind): one of those words, or two with a plus ("sand+mud": half each).
void GroundKindOf(const std::string& texture, const std::string& kind, float out[6]) {
  std::fill(out, out + 6, 0.0f);
  static const char* const kNames[6] = {"snow", "mud", "sand", "grass", "dirt", "hard"};
  if (!kind.empty()) {
    int n = 0;
    float given[6] = {};
    size_t at = 0;
    while (at <= kind.size()) {
      const size_t plus = kind.find('+', at);
      const std::string word = kind.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
      for (int k = 0; k < 6; ++k)
        if (word == kNames[k]) given[k] += 1, ++n;
      if (plus == std::string::npos) break;
      at = plus + 1;
    }
    if (n > 0) {
      for (int k = 0; k < 6; ++k) out[k] = given[k] / static_cast<float>(n);
      return;
    }
  }
  std::string name = texture;
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  name = name.substr(name.rfind('/') + 1);
  auto has = [&](std::initializer_list<const char*> words) {
    for (const char* w : words)
      if (name.find(w) != std::string::npos) return true;
    return false;
  };
  enum { Snow, Mud, Sand, Grass, Dirt, Hard };
  if (has({"snow"})) out[Snow] = 1;
  else if (has({"ice"})) out[Snow] = 0.4f, out[Hard] = 0.6f;
  else if (has({"mud", "swamp", "bog", "marsh"})) out[Mud] = 1;
  else if (has({"sand", "beach", "dune", "desert"})) {
    if (has({"wet"})) out[Sand] = 0.5f, out[Mud] = 0.5f;  // (wet sand: firm, darker ruts that hold water)
    else out[Sand] = 1;
  } else if (has({"grass", "veg", "meadow", "moss", "lawn", "field"})) {
    if (has({"dry"})) out[Grass] = 0.8f, out[Dirt] = 0.2f;
    else out[Grass] = 1;
  } else if (has({"gravel", "pebble", "scree", "shingle"})) out[Dirt] = 0.3f, out[Hard] = 0.7f;
  else if (has({"rock", "cliff", "stone", "concrete", "tarmac", "crystal", "lava", "cracked", "ribbon", "metal", "plate", "macro"}))
    out[Hard] = 1;
  else out[Dirt] = 1;  // (dirt, soil, earth, a forest's floor, a path; and what the name does not tell)
}

// [mud ruts] A two-channel (BC5) normal map's mean x and y (0..1), from its 4 x 4 level (one block): a normal map's mean
// is near 0.5, 0.5 (its small shapes lean every way alike). False: not a BC5 file with that level.
bool NormalMapMean(const std::string& file, float* x, float* y) {
  if (file.size() < 128 || file.compare(0, 4, "DDS ") != 0) return false;
  auto word = [&](size_t at) {
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + static_cast<size_t>(k)])) << (8 * k);
    return v;
  };
  const uint32_t height = word(12), width = word(16), mips = std::max(word(28), 1u), fourCC = word(84);
  size_t at = 128;
  if (fourCC == 0x30315844u) {  // "DX10"
    if (file.size() < 148 || word(128) != 83) return false;
    at = 148;
  } else if (fourCC != 0x32495441u && fourCC != 0x55354342u) {  // "ATI2", "BC5U"
    return false;
  }
  uint32_t w = width, h = height, level = 0;
  while ((w > 4 || h > 4) && level + 1 < mips) {
    at += static_cast<size_t>(std::max(1u, (w + 3) / 4)) * std::max(1u, (h + 3) / 4) * 16;
    w = std::max(w / 2, 1u), h = std::max(h / 2, 1u), ++level;
  }
  if (w > 4 || h > 4 || at + 16 > file.size()) return false;
  float mean[2];
  for (int c = 0; c < 2; ++c) {  // (the block's two halves: red, then green, each as a BC4 block)
    const uint8_t* b = reinterpret_cast<const uint8_t*>(file.data() + at + 8 * static_cast<size_t>(c));
    float v[8];
    v[0] = b[0] / 255.0f, v[1] = b[1] / 255.0f;
    if (b[0] > b[1]) {
      for (int k = 1; k < 7; ++k) v[k + 1] = ((7 - k) * v[0] + k * v[1]) / 7;
    } else {
      for (int k = 1; k < 5; ++k) v[k + 1] = ((5 - k) * v[0] + k * v[1]) / 5;
      v[6] = 0, v[7] = 1;
    }
    uint64_t bits = 0;
    for (int k = 0; k < 6; ++k) bits |= static_cast<uint64_t>(b[2 + k]) << (8 * k);
    float sum = 0;
    int n = 0;
    for (uint32_t p = 0; p < 16; ++p)
      if (p % 4 < w && p / 4 < h) sum += v[(bits >> (3 * p)) & 7], ++n;
    mean[c] = sum / static_cast<float>(std::max(n, 1));
  }
  *x = mean[0], *y = mean[1];
  return true;
}

// [ground mud] The largest value a BC4 block (8 bytes) holds, 0..255, by the values its texels take (eight between its two
// ends where the first is the larger; else six between them, 0 and 255).
int Bc4BlockMost(const uint8_t* b) {
  const int a0 = b[0], a1 = b[1];
  int value[8] = {a0, a1};
  if (a0 > a1) {
    for (int k = 1; k < 7; ++k) value[k + 1] = ((7 - k) * a0 + k * a1) / 7;
  } else {
    for (int k = 1; k < 5; ++k) value[k + 1] = ((5 - k) * a0 + k * a1) / 5;
    value[6] = 0, value[7] = 255;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; ++k) bits |= static_cast<uint64_t>(b[2 + k]) << (8 * k);
  int most = 0;
  for (int p = 0; p < 16; ++p) most = std::max(most, value[(bits >> (3 * p)) & 7]);
  return most;
}

// Is any point of the box within `radius` of `center`?
bool SphereTouchesBox(Vec3 center, float radius, Vec3 lo, Vec3 hi) {
  float dx = std::max({lo.x - center.x, 0.0f, center.x - hi.x});
  float dy = std::max({lo.y - center.y, 0.0f, center.y - hi.y});
  float dz = std::max({lo.z - center.z, 0.0f, center.z - hi.z});
  return dx * dx + dy * dy + dz * dz <= radius * radius;
}

}  // namespace

int Terrain::MaterialLayers() const {
  int n = 0;
  for (bool has : material_) n += has ? 1 : 0;
  return n;
}

// [texedit] Layer i's texture (its normals') edited as `l` says, into *copy (made where there is none). False: not done.
bool Terrain::EditLayer(int i, const LayerLook& l, bool normals, gfx::Texture* copy) {
  const gfx::Texture own = normals ? normalOwn_[i] : albedoOwn_[i];
  gfx::TargetDesc td;
  td.storage = true;
  if (!textures_->Size(own, &td.width, &td.height, &td.mips)) return false;
  std::string error;
  auto pass = [&](gfx::Pipeline* p, const char* name, const char* text) {
    if (*p) return true;
    const std::string source = std::string(kViewShaderBlock) + text;
    gfx::ComputeDesc cd;
    cd.name = name;
    cd.source = source;
    *p = device_->CreateCompute(cd, &error);
    if (!*p) fprintf(stderr, "render: %s\n", error.c_str());
    return static_cast<bool>(*p);
  };
  if (!pass(&editPass_, "terrain: a layer edited", kLayerEdit) || !pass(&levelPass_, "terrain: a level copied", kLevelCopy)) return false;
  gfx::Texture second, third;
  if (l.Mixed()) {
    JsonValue remap;
    const auto file = textures_->ReadFile(std::string(kRemasteredTerrain) + "/remap.json");
    if (file && ReadJson(*file, &remap, &error))
      if (const std::string dir = remap["materials"][l.mix]["dir"].StringOr(std::string()); !dir.empty())
        second = textures_->Get(std::string(kRemasteredTerrain) + dir + "/" + l.mix + (normals ? "_normal_4k.dds" : "_albedo_4k.dds"));
    if (!second && normals) return false;
    if (!second) fprintf(stderr, "render: the material %s to mix into layer %d is not there: left out\n", l.mix.c_str(), i);
    if (second && !l.where.empty() && i < 9 && material_[i] && !arhPaths_[static_cast<size_t>(i)].empty()) third = textures_->Get(arhPaths_[static_cast<size_t>(i)]);
  }
  if (!*copy) *copy = device_->CreateTarget(td);
  if (!*copy) return false;
  // (a dispatch does not read what it writes: the levels from the second on lie here too while the next ones are made)
  gfx::TargetDesc half = td;
  half.width = std::max(td.width / 2, 1), half.height = std::max(td.height / 2, 1), half.mips = std::max(td.mips - 1, 1);
  const gfx::Texture above = td.mips > 2 ? device_->CreateTarget(half) : gfx::Texture{};
  const int levels = above ? td.mips : std::min(td.mips, 2);
  auto run = [&](gfx::Texture to, int level, int width, int height) {
    device_->SetStorage(0, to, level);
    device_->Dispatch(static_cast<uint32_t>((width + 7) / 8), static_cast<uint32_t>((height + 7) / 8), 1);
    device_->SetStorage(0, {});
  };
  PropLook become;  // (its way of saying a colour: prop_looks.h)
  std::copy(l.to, l.to + 3, become.color);
  become.brightness = l.toBrightness;
  float b[4];
  become.Shader(b);
  for (int level = 0; level < levels; ++level) {
    const int width = std::max(td.width >> level, 1), height = std::max(td.height >> level, 1);
    const float c[24] = {l.tint[0] * l.brightness, l.tint[1] * l.brightness, l.tint[2] * l.brightness, static_cast<float>(level),
                         l.contrast, l.saturation, l.hue * 0.0174533f, normals ? 1.0f : 0.0f,
                         l.pick[0], l.pick[1], l.pick[2], 0.01f + 0.29f * l.reach,
                         b[0], b[1], b[2], l.Picked() ? l.toStrength : 0.0f,
                         second ? l.share : 0.0f, l.where == "hollows" ? 1.0f : l.where == "tops" ? 2.0f : 0.0f, std::round(l.mixRepeat), std::round(l.patches),
                         third ? 1.0f : 0.0f, 0, 0, 0};
    device_->SetPipeline(editPass_);
    device_->SetConstants(1, c, sizeof c);
    device_->SetTexture(6, own);
    device_->SetTexture(7, second ? second : own);
    device_->SetTexture(8, third ? third : own);
    device_->SetTexture(9, above && level > 1 ? above : own);
    run(*copy, level, width, height);
    for (int t = 6; t < 10; ++t) device_->SetTexture(t, {});
    if (level < 1 || level + 1 >= levels) continue;
    const float which[4] = {static_cast<float>(level), 0, 0, 0};
    device_->SetPipeline(levelPass_);
    device_->SetConstants(1, which, sizeof which);
    device_->SetTexture(6, *copy);
    run(above, level - 1, width, height);
    device_->SetTexture(6, {});
  }
  if (above) device_->Destroy(above);
  return true;
}

bool Terrain::ApplyLooks() {  // [layerlooks]
  LayerLooks wanted = looks;
  for (LayerLook& l : wanted.layers)
    for (int k = 0; k < 3; ++k) l.tint[k] *= groundTimes[k];  // [ownlight]
  if (!map_ || (wanted == looksNow_ && !markChanged_)) return false;
  for (int i = 0; i < 10; ++i) {
    const LayerLook &l = wanted.layers[static_cast<size_t>(i)], &was = looksNow_.layers[static_cast<size_t>(i)];
    const float times = l.repeat > 0 && albedoScaleOwn_[i] > 0 ? l.repeat / albedoScaleOwn_[i] : 1.0f;
    albedoScale_[i] = albedoScaleOwn_[i] * times;
    if (i < 9) normalScale_[i] = normalScaleOwn_[i] * times;
    if (l == was) continue;
    albedo_[i] = albedoOwn_[i];
    if (i < 9) {  // [texedit] (a material of ours in one of ours: the bumps too; the game's normals lie another way)
      normal_[i] = normalOwn_[i];
      if (l.Mixed() && normalUp_[i] && EditLayer(i, l, true, &normalCopy_[i])) {
        normal_[i] = normalCopy_[i];
      } else {
        if (normalCopy_[i]) device_->Destroy(normalCopy_[i]);
        normalCopy_[i] = {};
      }
    }
    if (l.Edited()) {
      if (EditLayer(i, l, false, &albedoCopy_[i])) albedo_[i] = albedoCopy_[i];
      continue;
    }
    if (!l.Coloured()) {
      if (albedoCopy_[i]) device_->Destroy(albedoCopy_[i]);
      albedoCopy_[i] = {};
      continue;
    }
    gfx::TargetDesc td;
    td.storage = true;
    if (!textures_->Size(albedoOwn_[i], &td.width, &td.height, &td.mips)) continue;  // (no texture in this layer)
    if (!looksPass_) {
      const std::string source = std::string(kViewShaderBlock) + kLayerLook;
      gfx::ComputeDesc cd;
      cd.name = "terrain: a layer's look";
      cd.source = source;
      std::string error;
      looksPass_ = device_->CreateCompute(cd, &error);
      if (!looksPass_) {
        fprintf(stderr, "render: %s\n", error.c_str());
        break;
      }
    }
    if (!albedoCopy_[i]) albedoCopy_[i] = device_->CreateTarget(td);
    if (!albedoCopy_[i]) continue;
    device_->SetPipeline(looksPass_);
    device_->SetTexture(6, albedoOwn_[i]);
    for (int level = 0; level < td.mips; ++level) {
      const float c[8] = {l.tint[0] * l.brightness, l.tint[1] * l.brightness, l.tint[2] * l.brightness, static_cast<float>(level), l.contrast, l.saturation, 0, 0};
      device_->SetConstants(1, c, sizeof c);
      device_->SetStorage(0, albedoCopy_[i], level);
      device_->Dispatch(static_cast<uint32_t>((std::max(td.width >> level, 1) + 7) / 8), static_cast<uint32_t>((std::max(td.height >> level, 1) + 7) / 8), 1);
    }
    device_->SetStorage(0, {});
    device_->SetTexture(6, {});
    albedo_[i] = albedoCopy_[i];
  }
  if (!wanted.blend.empty()) softBlend_ = wanted.blend == "soft";
  else softBlend_ = softBlendOwn_;
  looksNow_ = wanted;
  {  // [sculpt]
    const int side = std::max(map_->width, map_->height);
    if (markChanged_) {
      markChanged_ = false;
      if (mark_) device_->Destroy(mark_);
      mark_ = {};
      const size_t across = static_cast<size_t>(map_->width) + 1;
      if (marked_.size() == across * (static_cast<size_t>(map_->height) + 1)) {
        gfx::TextureDesc td;
        td.width = td.height = side;
        std::vector<uint32_t> texels(static_cast<size_t>(side) * static_cast<size_t>(side), 0x000000e0u);
        for (int z = 0; z < map_->height; ++z)
          for (int x = 0; x < map_->width; ++x)
            if (marked_[static_cast<size_t>(z) * across + static_cast<size_t>(x)]) texels[static_cast<size_t>(z) * static_cast<size_t>(side) + static_cast<size_t>(x)] |= 0x78000000u;
        // (the smaller levels: each texel's alpha the mean of the four under it)
        size_t from = 0;
        for (int n = side / 2; n >= 1; n /= 2, ++td.mips) {
          const size_t at = texels.size(), row = static_cast<size_t>(n) * 2;
          for (size_t i = 0; i < static_cast<size_t>(n) * static_cast<size_t>(n); ++i) {
            const size_t corner = from + i / static_cast<size_t>(n) * 2 * row + i % static_cast<size_t>(n) * 2;
            const uint32_t sum = (texels[corner] >> 24) + (texels[corner + 1] >> 24) + (texels[corner + row] >> 24) + (texels[corner + row + 1] >> 24);
            texels.push_back(0x000000e0u | (sum / 4) << 24);
          }
          from = at;
        }
        td.data = texels.data();
        td.dataSize = texels.size() * 4;
        mark_ = device_->CreateTexture(td);
      }
    }
    albedo_[9] = mark_ ? mark_ : albedoCopy_[9] ? albedoCopy_[9] : albedoOwn_[9];
    if (mark_) albedoScale_[9] = static_cast<float>(side);
  }
  if (groundColours_) device_->Destroy(groundColours_);  // (made again by the layers as they are now)
  groundColours_ = {};
  // [ownlight] (the map tool's own changes of `looks` leave the ground's colours as they were made, as before)
  const bool other = !std::equal(groundTimes, groundTimes + 3, groundTimesNow_);
  std::copy(groundTimes, groundTimes + 3, groundTimesNow_);
  if (!other || !groundColours_) return false;
  FillGroundColours();
  return true;
}

std::vector<std::string> Terrain::MaterialNames() const {
  std::vector<std::string> names;
  JsonValue remap;
  std::string why;
  const auto file = textures_->ReadFile(std::string(kRemasteredTerrain) + "/remap.json");
  if (file && ReadJson(*file, &remap, &why))
    for (const auto& m : remap["materials"].members)
      if (textures_->Exists(kRemasteredTerrain + m.second["dir"].StringOr("") + "/" + m.first + "_albedo_4k.dds")) names.push_back(m.first);
  return names;
}

gfx::Texture Terrain::GroundColours() {
  if (groundColours_ || !map_ || map_->width <= 0 || map_->height <= 0 || !maskLow_) return groundColours_;
  if (!groundColoursPass_) {
    const std::string source = std::string(kViewShaderBlock) + kGroundColours;
    gfx::ComputeDesc cd;
    cd.name = "terrain: the ground's colour for the rays";
    cd.source = source;
    std::string error;
    groundColoursPass_ = device_->CreateCompute(cd, &error);
    if (!groundColoursPass_) {
      fprintf(stderr, "render: %s\n", error.c_str());
      return {};
    }
  }
  gfx::TargetDesc td;
  td.storage = true;
  td.width = std::max(map_->width / 2, 1);
  td.height = std::max(map_->height / 2, 1);
  td.format = gfx::Format::RGBA8;
  groundColours_ = device_->CreateTarget(td);
  if (groundColours_) FillGroundColours();
  return groundColours_;
}

void Terrain::FillGroundColours() {
  const MapData& m = *map_;
  TerrainConstants c = {};
  c.mapSize[0] = static_cast<float>(m.width);
  c.mapSize[1] = static_cast<float>(m.height);
  c.mapSize[2] = 1.0f / static_cast<float>(m.width);
  c.mapSize[3] = 1.0f / static_cast<float>(m.height);
  c.params[1] = shaderKind_ == 1 ? 1.0f : 0.0f;
  for (int i = 0; i < 10; ++i) c.albedoTile[i][0] = albedoScale_[i] > 0 ? 1.0f / albedoScale_[i] : 0;
  device_->SetPipeline(groundColoursPass_);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(2, maskLow_);
  device_->SetTexture(3, maskHigh_);
  for (int i = 0; i < 10; ++i) device_->SetTexture(6 + i, albedo_[i]);
  device_->SetStorage(0, groundColours_);
  device_->Dispatch(static_cast<uint32_t>((std::max(m.width / 2, 1) + 7) / 8), static_cast<uint32_t>((std::max(m.height / 2, 1) + 7) / 8), 1);
  device_->SetStorage(0, {});
  for (int i = 0; i < 16; ++i) device_->SetTexture(i, {});
}

gfx::Texture Terrain::GroundKinds() {
  // [ground mud] (made again when the mask's mud comes or goes: it is mud)
  const bool withMud = mudMask && MudMaskReady();
  if (kinds_ && withMud != kindsMud_) {
    device_->Destroy(kinds_);
    kinds_ = {};
  }
  if (kinds_ || !map_ || map_->width <= 0 || map_->height <= 0 || !maskLow_) return kinds_;
  if (!kindsPass_) {
    const std::string source = std::string(kViewShaderBlock) + kGroundKinds;
    gfx::ComputeDesc cd;
    cd.name = "terrain: the kinds of ground";
    cd.source = source;
    std::string error;
    kindsPass_ = device_->CreateCompute(cd, &error);
    if (!kindsPass_) {
      fprintf(stderr, "render: %s\n", error.c_str());
      return {};
    }
  }
  gfx::TargetDesc td;
  td.storage = true;
  td.width = std::max(map_->width / 2, 1);
  td.height = std::max(map_->height / 2, 1);
  td.format = gfx::Format::RGBA8;
  kinds_ = device_->CreateTarget(td);
  if (!kinds_) return {};
  KindConstants c = {};
  c.mapSize[0] = static_cast<float>(map_->width);
  c.mapSize[1] = static_cast<float>(map_->height);
  c.params[1] = shaderKind_ == 1 ? 1.0f : 0.0f;
  for (int i = 0; i < 10; ++i) {
    std::copy(groundKind_[i], groundKind_[i] + 4, c.kindA[i]);
    std::copy(groundKind_[i] + 4, groundKind_[i] + 6, c.kindB[i]);
  }
  c.params[3] = withMud ? 1.0f : 0.0f;  // [ground mud]
  kindsMud_ = withMud;
  device_->SetPipeline(kindsPass_);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(2, maskLow_);
  device_->SetTexture(3, maskHigh_);
  if (withMud) device_->SetTexture(4, mudMask_);  // [ground mud]
  device_->SetStorage(0, kinds_);
  device_->Dispatch(static_cast<uint32_t>((td.width + 7) / 8), static_cast<uint32_t>((td.height + 7) / 8), 1);
  device_->SetStorage(0, {});
  device_->SetTexture(2, {});
  device_->SetTexture(3, {});
  if (withMud) device_->SetTexture(4, {});  // [ground mud]
  return kinds_;
}

// The visuals track's remastered ground (remasters.h, kRemasteredTerrain): where its remap.json lists this map and a
// layer's albedo, the layer takes the material's albedo, normal (+y up: normalUp_) and ARH (creases, roughness,
// height: its path into `arh`), at the map's own scale for the layer times scale_mul, or at "scale".
bool Terrain::UltraGroundPresent() {  // [groundtier]
  const std::string folder = kRemasteredTerrain;
  auto file = textures_->ReadFile(folder + "/remap.json");
  JsonValue remap;
  std::string why;
  if (!file || !ReadJson(*file, &remap, &why) || remap["materials"].kind != JsonValue::Object) return false;
  int listed = 0;
  for (const auto& [name, material] : remap["materials"].members) {
    bool has8k = false;
    for (const JsonValue& t : material["tiers"].items) has8k = has8k || t.StringOr(std::string()) == "8k";
    const std::string dir = material["dir"].StringOr(std::string());
    if (!has8k || dir.empty()) continue;
    ++listed;
    if (!textures_->Exists(folder + dir + "/" + name + "_albedo_8k.dds")) return false;
  }
  return listed > 0;
}

void Terrain::Remaster(const MapData& m, std::vector<std::string>* arh) {
  remasteredLayers_ = 0;
  ultraMissing = 0;  // [groundtier]
  seasonLook_ = SeasonLook{};  // [seasons] (read again below, where the map's entry has a block for its season)
  seasonLook_.season = season;
  if (stockGround || legacyLook) return;  // [layerlooks] [legacycampaign]
  auto lower = [](std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  const std::string folder = kRemasteredTerrain;
  // [groundmissing] the materials of ours the map names that are not there (not among remap.json's, or without their textures), and how
  // many layers stay the original's for it: one line a map (the ui's tools look for its words)
  std::string missing;
  int missed = 0;
  auto miss = [&](const std::string& name) {
    ++missed;
    if ((", " + missing + ",").find(", " + name + ",") == std::string::npos) missing += (missing.empty() ? "" : ", ") + name;
  };
  auto sayMissing = [&] {
    if (missed) fprintf(stderr, "render: the ground %s of %s is not installed: the original's ground stays (%d layers)\n", missing.c_str(), mapPath.c_str(), missed);
  };
  auto file = textures_->ReadFile(folder + "/remap.json");
  JsonValue remap;
  std::string why;
  const bool pack = file && ReadJson(*file, &remap, &why);  // ([groundmissing] without it: what the map names is still read, and said)
  if (file && !pack) {
    fprintf(stderr, "render: the remastered ground's remap.json cannot be read: %s\n", why.c_str());
    remap = JsonValue();
  }
  const JsonValue layers = GroundEntry(remap, mapPath, [this](const std::string& file) {  // [landmaker]
    return textures_->Exists(file) ? textures_->ReadFile(file) : std::nullopt;
  });
  if (layers.kind != JsonValue::Object && !looks.Materials()) return;
  groundByMap_ = layers.kind == JsonValue::Object && remap["maps"][lower(mapPath)].kind != JsonValue::Object;  // [ownupper]
  mapDecalsGiven_ = layers["decals"].StringOr(std::string());  // (which of the map's own decals are drawn, where it says)
  const bool ownDecals = mapDecalsGiven_ == "own" || mapDecalsGiven_ == "mixed";  // [mixeddecals]
  if (!pack && !ownDecals) mapDecalsGiven_.clear();  // (only those two do not hang on our ground being there)
  for (const auto& [theirs, given] : layers["decal_pictures"].members) {  // [owndecals]
    constexpr const char* kOwnPictures = "/maps/vx_core/";
    std::string ours = moho::Vfs::Normalize(given.StringOr(std::string()));
    if (!ours.starts_with(kOwnPictures) || !ours.ends_with(".dds") || !textures_->Exists(ours)) {
      if (ownDecals) fprintf(stderr, "render: the decal picture %s of %s is not installed: its decals are not laid\n", given.StringOr("(no name)").c_str(), mapPath.c_str());
      ours.clear();
    }
    mapDecalPictures_[moho::Vfs::Normalize(theirs)] = ours;
  }
  if (!pack) {
    for (size_t i = 0; i < 10; ++i) {
      const std::string& given = looks.layers[i].material;
      if (const std::string name = given.empty() ? layers[lower(m.albedo[i].texture)]["material"].StringOr(std::string()) : given; !name.empty()) miss(name);
    }
    sayMissing();
    return;
  }
  softBlend_ = layers["blend"].StringOr(std::string()) == "soft";  // [softblend]
  seasonLook_.Read(layers, season);  // [seasons] (nothing for summer, or where the entry has no block for the season)
  // the plants' card atlas and table, where the map's entry names one ([seasons] the season's, where it names its own)
  const std::string coverPath = seasonLook_.cover.empty() ? layers["cover"].StringOr(std::string()) : seasonLook_.cover;
  if (!coverPath.empty()) ReadCover(m, folder + coverPath);
  const char* tier = ultraGround ? "8k" : "4k";
  if (ultraGround && !UltraGroundPresent()) printf("render: the ground's 8k tier is asked for and not installed (8k sets are missing)\n");  // [groundtier]
  // [seasons] the tier a season's material is read at: the one asked for, or its 4k where its "tiers" lack that one
  auto seasonTier = [&](const std::string& name) -> const char* {
    const JsonValue& tiers = remap["materials"][name]["tiers"];
    if (tiers.kind != JsonValue::Array) return tier;
    bool wanted = false, four = false;
    for (const JsonValue& t : tiers.items) {
      wanted = wanted || t.StringOr(std::string()) == tier;
      four = four || t.StringOr(std::string()) == "4k";
    }
    return wanted || !four ? tier : "4k";
  };
  for (int i = 0; i < 10; ++i) {
    const JsonValue& entry = layers[lower(m.albedo[i].texture)];
    std::string name = entry["material"].StringOr(std::string());
    const char* tierOf = tier;
    const std::string& given = looks.layers[static_cast<size_t>(i)].material;  // [layerlooks]
    if (!given.empty()) {
      name = given;
      tierOf = seasonTier(given);
    } else if (const std::string own = seasonLook_.Material(name); !own.empty()) {  // [seasons] the season's material for this one
      if (remap["materials"][own]["dir"].StringOr(std::string()).empty()) {
        fprintf(stderr, "render: the %s material %s is not among remap.json's materials: %s kept\n", SeasonName(season), own.c_str(), name.c_str());
      } else {
        name = own;
        tierOf = seasonTier(own);
      }
    }
    const std::string dir = remap["materials"][name]["dir"].StringOr(std::string());
    if (name.empty() || dir.empty()) {
      if (!name.empty()) miss(name);
      continue;
    }
    groundGiven_[i] = entry["ground"].StringOr(groundGiven_[i]);  // (deep tracks: the layer's kind of ground, where it says)
    std::string base = folder + dir + "/" + name + "_";
    // [groundtier] (2026-11-28, the ui's request 60: the 8k tier may be shipped apart, as an "Ultra ground" pack) A
    // material whose set of the tier asked for is not there is drawn from its 4k set, quietly, and counted
    // (ultraMissing); until now only a season's material fell back so, and a summer one without its 8k set was not
    // remastered at all (the map's own stock layer showed).
    auto fourOf = [&](const std::string& b, const char* t) {
      return std::strcmp(t, "4k") != 0 && textures_->Exists(b + "albedo_4k.dds");
    };
    if (!textures_->ReadFile(base + "albedo_" + tierOf + ".dds")) {
      if (fourOf(base, tierOf)) {
        tierOf = "4k";
        ++ultraMissing;
      } else {
        // [seasons] a season's material without any set: summer's material as it is
        const std::string summer = entry["material"].StringOr(std::string());
        const std::string summerDir = remap["materials"][summer]["dir"].StringOr(std::string());
        if (name == summer || summerDir.empty()) {
          miss(name);
          continue;
        }
        fprintf(stderr, "render: the remastered ground's %s has no %s set\n", name.c_str(), tierOf);
        const std::string asked = name;  // [groundmissing]
        name = summer;
        tierOf = tier;
        base = folder + summerDir + "/" + name + "_";
        if (!textures_->ReadFile(base + "albedo_" + tier + ".dds")) {
          if (!fourOf(base, tierOf)) {
            miss(asked);
            continue;
          }
          tierOf = "4k";
          ++ultraMissing;
        }
      }
    }
    if (given.empty() && name != entry["material"].StringOr(std::string()))  // [seasons]
      printf("render: the ground's layer %d in its %s material %s (%s)\n", i, SeasonName(season), name.c_str(), tierOf);
    albedo_[i] = textures_->Get(base + "albedo_" + tierOf + ".dds", albedo_[i]);
    layerMaterial_[i] = name, layerFile_[i] = base + "albedo_4k.dds";  // [texedit]
    const double scale = entry["scale"].NumberOr(0), mul = entry["scale_mul"].NumberOr(1);
    albedoScale_[i] = scale > 0 ? static_cast<float>(scale) : m.albedo[i].scale * static_cast<float>(mul);
    const double metres = remap["materials"][name]["real_size_m"].NumberOr(0);  // [mud ruts]
    if (metres > 0) layerUnitsPerMetre_[i] = albedoScale_[i] / static_cast<float>(metres);
    if (i < 9) {
      normal_[i] = textures_->Get(base + "normal_" + tierOf + ".dds", normal_[i]);
      normalScale_[i] = albedoScale_[i];  // (the material's normal lies on its own albedo)
      normalUp_[i] = true;
      (*arh)[static_cast<size_t>(i)] = base + "arh_" + tierOf + ".dds";
    }
    ++remasteredLayers_;
  }
  sayMissing();  // [groundmissing]
  if (remasteredLayers_) printf("render: %d of the map's ground layers remastered (%s)\n", remasteredLayers_, tier);
  if (ultraMissing)  // [groundtier]
    printf("render: the ground's %s tier is absent for %d of those layers: their 4k sets are drawn\n", tier, ultraMissing);
  {  // [mud ruts] deep tracks' mud: the material the map's entry names as "mud", else "<first word>_mud" by the first
     // word of its layers' materials ("setonsr_soil": setonsr_mud), where remap.json has one of that name
    std::string mud = layers["mud"].StringOr(std::string());
    const char* mudTier = tier;
    if (!seasonLook_.mud.empty() && !remap["materials"][seasonLook_.mud]["dir"].StringOr(std::string()).empty()) {  // [seasons] the season's own
      mud = seasonLook_.mud;
      mudTier = seasonTier(mud);
    }
    for (int i = 0; i < 10 && mud.empty(); ++i) {
      const std::string name = layers[lower(m.albedo[i].texture)]["material"].StringOr(std::string());
      const size_t cut = name.find('_');
      if (cut != std::string::npos && remap["materials"][name.substr(0, cut) + "_mud"].kind == JsonValue::Object) mud = name.substr(0, cut) + "_mud";
    }
    const JsonValue& material = remap["materials"][mud];
    const std::string dir = material["dir"].StringOr(std::string());
    if (!mud.empty() && !dir.empty()) {
      const std::string base = folder + dir + "/" + mud + "_";
      // [groundtier] (the mud's 8k set absent: its 4k)
      if (std::strcmp(mudTier, "4k") != 0 && !textures_->Exists(base + "albedo_" + mudTier + ".dds") && textures_->Exists(base + "albedo_4k.dds")) mudTier = "4k";
      mudFiles_[0] = base + "albedo_" + mudTier + ".dds";
      mudFiles_[1] = base + "normal_" + mudTier + ".dds";
      mudFiles_[2] = base + "arh_" + mudTier + ".dds";
      mudMetres_ = static_cast<float>(material["real_size_m"].NumberOr(0));
    }
  }
  // [ground mud] the map's painted mud: its mask's path (read the first time the mask's mud is drawn)
  if (const std::string mask = layers["mud_mask"].StringOr(std::string()); !mask.empty()) mudMaskFile_ = folder + mask;
  // [cover] where the map's ground cover does not grow: its mask's path (read the first time the cover is drawn)
  if (const std::string mask = layers["cover_mask"].StringOr(std::string()); !mask.empty()) coverMaskFile_ = folder + mask;
  // [rain ground] the layers' wet twins: "weather": {"rain": {"materials": {dry: wet}, "soak": {dry: n}}}, by the material
  // each layer is drawn in (a season's own, where it has one); a twin at the layers' tier only (the layers' third maps and
  // the twins' albedo and third maps are read as one set: a twin of another size would bring the whole set down to it)
  // [groundtier] the tier the layers' sets are read at as one: 4k as soon as one layer fell back to its 4k set (the sets
  // are read at their smallest size), and the twins and the snow with them
  const char* const setTier = ultraMissing ? "4k" : tier;
  const JsonValue& rain = layers["weather"]["rain"];
  if (rain["materials"].kind == JsonValue::Object) {
    int twins = 0;
    for (int i = 0; i < 9; ++i) {
      const JsonValue& entry = layers[lower(m.albedo[i].texture)];
      std::string name = entry["material"].StringOr(std::string());
      if (const std::string own = seasonLook_.Material(name); !own.empty() && !remap["materials"][own]["dir"].StringOr(std::string()).empty()) name = own;
      const std::string wet = rain["materials"][name].StringOr(std::string());
      if (name.empty() || wet.empty() || albedoScale_[i] <= 0 || !looks.layers[static_cast<size_t>(i)].material.empty()) continue;
      const JsonValue& material = remap["materials"][wet];
      const std::string dir = material["dir"].StringOr(std::string());
      const std::string base = folder + dir + "/" + wet + "_";
      bool hasTier = material["tiers"].kind != JsonValue::Array;  // (no list: taken as having it; a file missing is found when read)
      for (const JsonValue& t : material["tiers"].items) hasTier = hasTier || t.StringOr(std::string()) == setTier;
      if (dir.empty() || !hasTier) {
        fprintf(stderr, "render: the rain-wet ground: %s's wet twin %s has no %s set: left dry\n", name.c_str(), wet.c_str(), setTier);
        continue;
      }
      wetFiles_[i][0] = base + "albedo_" + setTier + ".dds";
      wetFiles_[i][1] = base + "normal_" + setTier + ".dds";
      wetFiles_[i][2] = base + "arh_" + setTier + ".dds";
      wetSoak_[i] = static_cast<float>(rain["soak"][name].NumberOr(1));
      // (at its own real size beside the dry one's, where both are given; else at the dry one's repeat)
      const double dryMetres = remap["materials"][name]["real_size_m"].NumberOr(0), wetMetres = material["real_size_m"].NumberOr(0);
      wetScale_[i] = albedoScale_[i] * (dryMetres > 0 && wetMetres > 0 ? static_cast<float>(wetMetres / dryMetres) : 1.0f);
      ++twins;
    }
    if (twins) printf("render: the rain-wet ground: %d of the map's layers have wet twins (%s)\n", twins, setTier);
  }
  // [snow ground] the map's snow materials: "snow": {"fresh": m, "drift": m, "packed": m}, each at the layers' tier only (read
  // with the layers' third maps as one set, as the twins are)
  const JsonValue& snow = layers["snow"];
  if (snow.kind == JsonValue::Object) {
    static const char* const kSnowKinds[3] = {"fresh", "drift", "packed"};
    int found = 0;
    for (int k = 0; k < 3; ++k) {
      const std::string name = snow[kSnowKinds[k]].StringOr(std::string());
      if (name.empty()) continue;
      const JsonValue& material = remap["materials"][name];
      const std::string dir = material["dir"].StringOr(std::string());
      bool hasTier = material["tiers"].kind != JsonValue::Array;
      for (const JsonValue& t : material["tiers"].items) hasTier = hasTier || t.StringOr(std::string()) == setTier;
      if (dir.empty() || !hasTier) {
        fprintf(stderr, "render: the snow ground: its %s material %s has no %s set: left out\n", kSnowKinds[k], name.c_str(), setTier);
        continue;
      }
      const std::string base = folder + dir + "/" + name + "_";
      snowFiles_[k][0] = base + "albedo_" + setTier + ".dds";
      snowFiles_[k][1] = base + "normal_" + setTier + ".dds";
      snowFiles_[k][2] = base + "arh_" + setTier + ".dds";
      snowMetres_[k] = static_cast<float>(material["real_size_m"].NumberOr(0));
      ++found;
    }
    if (found) printf("render: the snow ground: %d snow materials for the map (%s)\n", found, setTier);
    // [snowthin] "thin": a material, "thin_cover": its cover (one channel, tiling with it): where the snow lies first as it builds
    // up, over the map's own ground (the material's real size gives the cover's repeat; without it the fresh one's)
    if (const std::string cover = snow["thin_cover"].StringOr(std::string()); found && !cover.empty()) {
      thinCoverFile_ = folder + cover;
      thinMetres_ = static_cast<float>(remap["materials"][snow["thin"].StringOr(std::string())]["real_size_m"].NumberOr(0));
      printf("render: the snow ground: the thin snow's cover %s\n", cover.c_str());
    }
  }
  // [snow mask] the map's painted drift mask (read when the snow's shelter is made)
  if (const std::string mask = layers["snow_drift_mask"].StringOr(std::string()); !mask.empty()) snowMaskFile_ = folder + mask;
}

// [mud ruts] Deep tracks' mud for this map, once the layers' kinds are known: none unless a layer is mud by its kind; tiled
// at the material's real size by the world units a metre of the layers that are mud (their scale over their material's
// real size; else the middle of all the remastered layers').
void Terrain::FindMud() {
  mudSize_ = 0;
  mudSizeAny_ = 0;  // [ground mud]
  mudTried_ = false;
  for (gfx::Texture& t : mud_) t = {};
  if (mudFiles_[0].empty() || mudMetres_ <= 0) return;
  bool any = false;
  float sum = 0;
  int count = 0;
  std::vector<float> all;
  for (int i = 0; i < 10; ++i) {
    any = any || groundKind_[i][1] > 0;
    if (layerUnitsPerMetre_[i] <= 0) continue;
    all.push_back(layerUnitsPerMetre_[i]);
    if (groundKind_[i][1] > 0) sum += layerUnitsPerMetre_[i], ++count;
  }
  if (all.empty()) return;
  std::sort(all.begin(), all.end());
  const float perMetre = count ? sum / static_cast<float>(count) : all[all.size() / 2];
  mudSizeAny_ = mudMetres_ * perMetre;  // [ground mud] (the mask's mud: also where no layer is mud by its kind)
  if (!any) return;
  mudSize_ = mudMetres_ * perMetre;
  printf("render: deep tracks' mud in the ruts: %s, a repeat every %.2f world units (%.2f m)\n", mudFiles_[0].c_str(), mudSize_, mudMetres_);
}

void Terrain::ReadCover(const MapData& m, const std::string& path) {
  auto file = textures_->ReadFile(path);
  std::string why;
  if (!file || !ReadJson(*file, &cover_, &why)) {
    fprintf(stderr, "render: the ground cover's %s cannot be read%s%s\n", path.c_str(), why.empty() ? "" : ": ", why.c_str());
    return;
  }
  const JsonValue& density = cover_["density"];
  const JsonValue& table = density["layers"];
  if (table.kind != JsonValue::Object) {
    fprintf(stderr, "render: the ground cover's %s has no density table\n", path.c_str());
    return;
  }
  const double weedShare = density["clumps_from"]["weed"].NumberOr(0.3);
  const JsonValue& near = density["near_trees"];
  coverTreeRadius_ = static_cast<float>(near["radius_units"].NumberOr(6));
  coverNear_[0] = static_cast<float>(near["blades"].NumberOr(1));
  coverNear_[1] = static_cast<float>(near["clumps"].NumberOr(1));
  coverNear_[2] = static_cast<float>(near["flowers"].NumberOr(1));
  coverNear_[3] = static_cast<float>(near["stalks"].NumberOr(1));
  coverFern_ = static_cast<float>(near["fern_add"].NumberOr(0));
  int known = 0;
  for (int i = 0; i < 9; ++i) {  // (each layer by its name: "/maps/x/env/layers/<name>_albedo.dds")
    std::string name = m.albedo[i].texture;
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    name = name.substr(name.rfind('/') + 1);
    const size_t tail = name.rfind("_albedo.dds");
    if (tail != std::string::npos) name = name.substr(0, tail);
    const JsonValue& row = table[name];
    if (row.kind != JsonValue::Object) continue;
    ++known;
    bool treesApply = true;
    for (const JsonValue& not_on : near["not_on"].items) treesApply = treesApply && not_on.StringOr(std::string()) != name;
    const double dry = row["dry_only"].kind == JsonValue::Bool && row["dry_only"].boolean ? 1.0 : row["dry_share"].NumberOr(0);
    const float a[4] = {static_cast<float>(row["blades"].NumberOr(0)), static_cast<float>(row["clumps"].NumberOr(0)),
                        static_cast<float>(row["flowers"].NumberOr(0)), static_cast<float>(row["stalks"].NumberOr(0))};
    const float b[4] = {static_cast<float>(row["fern"].NumberOr(0)), static_cast<float>(dry),
                        static_cast<float>(row["clumps_from"]["weed"].NumberOr(weedShare)), treesApply ? 1.0f : 0.0f};
    std::copy(a, a + 4, coverA_[i]);
    std::copy(b, b + 4, coverB_[i]);
  }
  hasCover_ = true;
  printf("render: the ground cover's plants for %d of the map's layers (%s)\n", known, path.c_str());
}

bool Terrain::CoverDensity(gfx::Texture trees, gfx::Texture* a, gfx::Texture* b) {
  if (!hasCover_ || !map_ || !maskLow_) return false;
  // [ground mud] (made again when the mask's mud comes or goes: nothing grows on it)
  const bool withMud = mudMask && MudMaskReady();
  if (coverA_tex_ && withMud != coverMud_) {
    device_->Destroy(coverA_tex_);
    device_->Destroy(coverB_tex_);
    coverA_tex_ = coverB_tex_ = {};
  }
  if (!coverA_tex_) {
    if (!coverPass_) {
      gfx::ComputeDesc cd;
      cd.name = "terrain: where the plants grow";
      const std::string source = std::string(kViewShaderBlock) + kCoverDensity;
      cd.source = source;
      std::string error;
      coverPass_ = device_->CreateCompute(cd, &error);
      if (!coverPass_) {
        fprintf(stderr, "render: %s\n", error.c_str());
        hasCover_ = false;
        return false;
      }
    }
    // ([cover] a texel a world unit, at most 2048 a side: a trail a few units wide through the meadow keeps its shape)
    const float perUnit = std::min(1.0f, 2048.0f / static_cast<float>(std::max(map_->width, map_->height)));
    gfx::TargetDesc td;
    td.storage = true;
    td.width = std::max(static_cast<int>(static_cast<float>(map_->width) * perUnit), 1);
    td.height = std::max(static_cast<int>(static_cast<float>(map_->height) * perUnit), 1);
    td.format = gfx::Format::RGBA8;
    coverA_tex_ = device_->CreateTarget(td);
    coverB_tex_ = device_->CreateTarget(td);
    if (!coverA_tex_ || !coverB_tex_) return false;
    CoverConstants c = {};
    c.mapSize[0] = static_cast<float>(map_->width);
    c.mapSize[1] = static_cast<float>(map_->height);
    c.params[1] = shaderKind_ == 1 ? 1.0f : 0.0f;
    std::copy(&coverA_[0][0], &coverA_[0][0] + 40, &c.coverA[0][0]);
    std::copy(&coverB_[0][0], &coverB_[0][0] + 40, &c.coverB[0][0]);
    std::copy(coverNear_, coverNear_ + 4, c.nearTrees);
    c.nearFern[0] = coverFern_;
    c.nearFern[1] = withMud ? 1.0f : 0.0f;  // [ground mud]
    const gfx::Texture coverMask = CoverMask();  // [cover]
    c.nearFern[2] = coverMask ? 1.0f : 0.0f;
    coverMud_ = withMud;
    device_->SetPipeline(coverPass_);
    device_->SetConstants(1, &c, sizeof c);
    device_->SetTexture(2, maskLow_);
    device_->SetTexture(3, maskHigh_);
    device_->SetTexture(4, trees ? trees : textures_->Black());
    if (withMud) device_->SetTexture(5, mudMask_);  // [ground mud]
    if (coverMask) device_->SetTexture(6, coverMask);  // [cover]
    device_->SetStorage(0, coverA_tex_);
    device_->SetStorage(1, coverB_tex_);
    device_->Dispatch(static_cast<uint32_t>((td.width + 7) / 8), static_cast<uint32_t>((td.height + 7) / 8), 1);
    device_->SetStorage(0, {});
    device_->SetStorage(1, {});
    for (int i = 2; i < 5; ++i) device_->SetTexture(i, {});
    if (withMud) device_->SetTexture(5, {});  // [ground mud]
    if (coverMask) device_->SetTexture(6, {});  // [cover]
  }
  *a = coverA_tex_;
  *b = coverB_tex_;
  return true;
}

namespace {
// [ridges] How far below the true ground the grids of every 2nd, 4th and 8th point lie where one in a thousand points is cut off
// more, on the screen: grid s takes over where a unit is 2 * quadPixels / s pixels, so its cut is counted as cut * 12 / s pixels
// (quadPixels 6). Up to kCalm pixels a map is drawn as ever (SETONS_R: 3.9; a map of the sharpest rock: 11.5).
float RidgeShare(const std::vector<uint16_t>& heights, int w, int h, float scale) {
  constexpr float kCalm = 4.22f, kBin = 0.05f;
  constexpr int kBins = 1024;
  const size_t row = static_cast<size_t>(w) + 1;
  if (w < 16 || h < 16 || heights.size() < row * (static_cast<size_t>(h) + 1)) return 1;
  const auto at = [&](int x, int z) { return static_cast<float>(heights[static_cast<size_t>(z) * row + static_cast<size_t>(x)]) * scale; };
  float worst = 0;
  for (int s = 2; s <= 8; s *= 2) {
    std::vector<uint32_t> bins(kBins, 0);
    uint64_t points = 0;
    const float inv = 1.0f / static_cast<float>(s);
    for (int z0 = 0; z0 + s <= h; z0 += s)
      for (int x0 = 0; x0 + s <= w; x0 += s) {
        const float a = at(x0, z0), b = at(x0 + s, z0), c = at(x0, z0 + s), d = at(x0 + s, z0 + s);
        for (int z = 0; z < s; ++z)
          for (int x = 0; x < s; ++x) {
            const float fx = static_cast<float>(x) * inv, fz = static_cast<float>(z) * inv;
            // (as the grid draws it: two triangles, their common side from (x0 + s, z0) to (x0, z0 + s))
            const float drawn = x + z <= s ? a + (b - a) * fx + (c - a) * fz : d + (c - d) * (1 - fx) + (b - d) * (1 - fz);
            const float cut = at(x0 + x, z0 + z) - drawn;
            ++bins[static_cast<size_t>(std::clamp(cut / kBin, 0.0f, static_cast<float>(kBins - 1)))];
            ++points;
          }
      }
    uint64_t over = 0;
    int bin = kBins - 1;
    for (; bin > 0 && (over += bins[static_cast<size_t>(bin)]) * 1000 < points; --bin) {
    }
    worst = std::max(worst, static_cast<float>(bin) * kBin * 12 * inv);
  }
  return worst <= kCalm ? 1.0f : std::max(kCalm / worst, 1.0f / 3);
}
}  // namespace

void Terrain::CountRidges() {
  if (!map_) return;
  const float was = ridgeShare_;
  ridgeShare_ = RidgeShare(map_->heights, map_->width, map_->height, map_->heightScale);
  if (ridgeShare_ != was && RidgeShareNow() < 1) printf("render: the ground's sharp ridges: its grid is drawn %.2f times as fine\n", 1 / ridgeShare_);
}

bool Terrain::Load(const MapData* map, std::string* error) {
  map_ = map;
  hasCover_ = false;  // (the map's cover read again by Remaster, its pictures made again when asked for)
  cover_ = JsonValue{};
  for (gfx::Texture* t : {&coverA_tex_, &coverB_tex_})
    if (*t) {
      device_->Destroy(*t);
      *t = {};
    }
  std::fill(&coverA_[0][0], &coverA_[0][0] + 40, 0.0f);
  std::fill(&coverB_[0][0], &coverB_[0][0] + 40, 0.0f);
  if (groundColours_) device_->Destroy(groundColours_);  // (GroundColours: made again for this map when asked for)
  groundColours_ = {};
  const int w = map->width, h = map->height;

  if (!pipeline_) {
    std::string source = GroundSource(astraMap, V123Look(*this), groundLook, false);
    groundSpliced = groundLook.level > 0 && source.find("[m1ground]") != std::string::npos;  // [m1ground]
    gfx::PipelineDesc pd;
    pd.name = "terrain";
    pd.vertexSource = pd.pixelSource = source;
    pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
    pd.stride = 8;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    pipeline_ = device_->CreatePipeline(pd, error);
    if (!pipeline_) return false;
    // into a shadow map: the same vertices, depth only
    pd.name = "terrain, shadow";
    pd.pixelSource = {};
    pd.depthOnly = true;
    pd.samples = 1;
    pd.cull = gfx::Cull::None;
    shadowPipeline_ = device_->CreatePipeline(pd, error);
    if (!shadowPipeline_) return false;

    std::vector<float> vertices;
    for (int z = 0; z <= kPatchQuads; ++z)
      for (int x = 0; x <= kPatchQuads; ++x) {
        vertices.push_back(static_cast<float>(x));
        vertices.push_back(static_cast<float>(z));
      }
    std::vector<uint16_t> indices;
    const int row = kPatchQuads + 1;
    for (int z = 0; z < kPatchQuads; ++z)
      for (int x = 0; x < kPatchQuads; ++x) {
        uint16_t a = static_cast<uint16_t>(z * row + x), b = static_cast<uint16_t>(a + row);
        // counter-clockwise seen from above (x east, z south)
        for (uint16_t i : {a, b, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(a + 1), b, static_cast<uint16_t>(b + 1)}) indices.push_back(i);
      }
    gfx::BufferDesc vb;
    vb.stride = 8;
    vb.size = static_cast<uint32_t>(vertices.size() * sizeof(float));
    vb.data = vertices.data();
    gridVertices_ = device_->CreateBuffer(vb);
    gfx::BufferDesc ib;
    ib.kind = gfx::BufferKind::Index;
    ib.stride = 2;
    ib.size = static_cast<uint32_t>(indices.size() * sizeof(uint16_t));
    ib.data = indices.data();
    gridIndices_ = device_->CreateBuffer(ib);
    gridIndexCount_ = static_cast<uint32_t>(indices.size());
  }

  gfx::TextureDesc hd;
  hd.width = w + 1;
  hd.height = h + 1;
  hd.format = gfx::Format::R16;
  hd.data = map->heights.data();
  hd.dataSize = map->heights.size() * sizeof(uint16_t);
  heightTexture_ = device_->CreateTexture(hd);
  if (!heightTexture_) {
    if (error) *error = "cannot create the height texture";
    return false;
  }
  auto embedded = [&](const std::string& dds, const char* what, gfx::Texture fallback) {
    gfx::Texture t = dds.empty() ? gfx::Texture{} : textures_->FromDds(dds, what);
    return t ? t : fallback;
  };
  normalMap_ = embedded(map->normalMap, "the map's normal map", textures_->FlatNormal());
  {  // [terraform] (where the stored normals can follow the game's changes of the ground: terrain.h, normalsFollow)
    normalBlocks_ = nullptr;
    normalWidth_ = normalHeight_ = 0;
    normalDirty_.clear();
    normalBlocksChanged = 0;
    normalsSaid_ = false;
    DdsImage image;
    if (normalMap_ && normalMap_.id != textures_->FlatNormal().id && ParseDds(map->normalMap, &image, nullptr) && image.format == gfx::Format::BC3 &&
        image.mips == 1 && image.layers == 1 && image.converted.empty() && image.width % 4 == 0 && image.height % 4 == 0 &&
        image.dataSize >= static_cast<size_t>(image.width / 4) * static_cast<size_t>(image.height / 4) * 16) {
      normalBlocks_ = image.data;
      normalWidth_ = image.width;
      normalHeight_ = image.height;
    }
  }
  for (gfx::Texture& t : painted_) {  // [paint] (the map before's)
    if (t) device_->Destroy(t);
    t = {};
  }
  maskLow_ = embedded(map->maskLow, "the map's first layer mask", textures_->Black());
  maskHigh_ = embedded(map->maskHigh, "the map's second layer mask", textures_->Black());
  waterMap_ = embedded(map->waterMap, "the map's water map", textures_->Black());
  waterRamp_ = map->water.present ? textures_->Get(map->water.ramp, textures_->Black()) : textures_->Black();
  for (int i = 0; i < 10; ++i) albedo_[i] = textures_->Get(map->albedo[i].texture, textures_->Black());
  for (int i = 0; i < 9; ++i) normal_[i] = textures_->Get(map->normal[i].texture, textures_->FlatNormal());
  for (int i = 0; i < 10; ++i) albedoScale_[i] = map->albedo[i].scale;
  for (int i = 0; i < 9; ++i) normalScale_[i] = map->normal[i].scale, normalUp_[i] = false;
  {  // a remastered map's third maps: beside each layer's `<name>_albedo.dds` a `<name>_arh.dds`
    std::vector<std::string> paths(9);
    for (size_t i = 0; i < 9; ++i) {
      std::string lower = map->albedo[i].texture;
      for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      const size_t at = lower.rfind("_albedo.dds");
      if (at != std::string::npos) paths[i] = map->albedo[i].texture.substr(0, at) + "_arh.dds";
    }
    for (std::string& g : groundGiven_) g.clear();
    for (std::string& f : mudFiles_) f.clear();  // [mud ruts] (Remaster finds them again)
    mudMetres_ = 0;
    std::fill(layerUnitsPerMetre_, layerUnitsPerMetre_ + 10, 0.0f);
    mapDecalsGiven_.clear();
    mapDecalPictures_.clear();  // [owndecals]
    groundByMap_ = false;  // [ownupper]
    softBlend_ = false;
    // [ground mud] [rain ground] (Remaster finds them again; their textures read again when first wanted)
    mudMaskFile_.clear();
    mudMask_ = {};
    mudMaskTried_ = false;
    coverMaskFile_.clear();  // [cover]
    coverMask_ = {};
    coverMaskTried_ = false;
    for (auto& files : wetFiles_)
      for (std::string& f : files) f.clear();
    if (wetNormals_) device_->Destroy(wetNormals_);
    wetNormals_ = {};
    wetTried_ = wetAny_ = false;
    // [snow ground] (likewise; the shelter made again for this map when it is wanted)
    for (auto& files : snowFiles_)
      for (std::string& f : files) f.clear();
    std::fill(snowMetres_, snowMetres_ + 3, 0.0f);
    thinCoverFile_.clear();  // [snowthin]
    thinMetres_ = 0;
    thinSlice_ = -1;
    snowTried_ = snowAny_ = extrasWet_ = extrasSnow_ = false;
    if (shelter_) device_->Destroy(shelter_);
    shelter_ = {};
    if (hollow_) device_->Destroy(hollow_);  // [snowbake] (baked again for this map when wanted)
    hollow_ = {};
    hollowSaid_ = hollowFailed_ = false;
    snowMaskFile_.clear();  // [snow mask] (Remaster finds it again; read again when the shelter is next made)
    snowMask_ = {};
    snowMaskTried_ = false;
    for (int i = 0; i < 10; ++i) layerMaterial_[i].clear(), layerFile_[i] = map->albedo[i].texture;  // [texedit]
    Remaster(*map, &paths);  // (the visuals track's remastered ground, where it lists this map)
    {  // [layerlooks] (ApplyLooks starts from these)
      for (gfx::Texture& t : albedoCopy_) {
        if (t) device_->Destroy(t);
        t = {};
      }
      for (gfx::Texture& t : normalCopy_) {  // [texedit]
        if (t) device_->Destroy(t);
        t = {};
      }
      std::copy(normal_, normal_ + 9, normalOwn_);
      std::copy(albedo_, albedo_ + 10, albedoOwn_);
      std::copy(albedoScale_, albedoScale_ + 10, albedoScaleOwn_);
      std::copy(normalScale_, normalScale_ + 9, normalScaleOwn_);
      softBlendOwn_ = softBlend_;
      looksNow_ = LayerLooks{};
      std::fill(groundTimesNow_, groundTimesNow_ + 3, 1.0f);  // [ownlight]
      if (mark_) device_->Destroy(mark_);  // [sculpt]
      mark_ = {};
    }
    if (!coverMaskGiven.empty()) coverMaskFile_ = coverMaskGiven;  // [cover] (the viewer's --cover-mask: tests)
    arhPaths_ = paths;  // [rain ground]
    std::vector<bool> present;
    materials_ = textures_->Layers(paths, &present);
    for (size_t i = 0; i < 9; ++i) material_[i] = materials_ && present[i];
    if (MaterialLayers()) printf("render: %d of the map's ground layers have a third map (creases, roughness, height)\n", MaterialLayers());
  }
  {  // deep tracks: what kind of ground each layer is (by remap.json's "ground", the viewer's --ground-kind, its name)
    for (int i = 0; i < 10; ++i) {
      std::string given = groundGiven_[i];
      std::string lower = map->albedo[i].texture;
      for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      for (const auto& [part, kind] : groundKinds)
        if (!part.empty() && lower.find(part) != std::string::npos) given = kind;
      const std::string& ours = looks.layers[static_cast<size_t>(i)].material;  // [layerlooks] (its kind by its own name)
      GroundKindOf(ours.empty() ? map->albedo[i].texture : ours, ours.empty() ? given : std::string(), groundKind_[i]);
    }
    if (kinds_) device_->Destroy(kinds_);  // (GroundKinds: made again for this map when asked for)
    kinds_ = {};
    FindMud();  // [mud ruts]
  }
  shaderKind_ = map->shader == "TTerrainXP" ? 1 : map->shader == "TTerrainGlow" ? 2 : 0;
  if (map->shader != "TTerrain" && map->shader != "TTerrainXP" && map->shader != "TTerrainGlow")
    fprintf(stderr, "render: the map asks for the terrain look \"%s\", which is not written yet; using TTerrain\n", map->shader.c_str());

  // the tree of nodes: per level, each node's lowest and highest ground (for culling and for distances)
  // (a node of the finest level holds the points [n * kLeafCells, (n + 1) * kLeafCells] each way;
  // each coarser node the four below it)
  levels_.clear();
  for (int k = 0; k < kMaxLevels; ++k) {
    Level level;
    level.nodeCells = kLeafCells << k;
    level.nx = (w + level.nodeCells - 1) / level.nodeCells;
    level.nz = (h + level.nodeCells - 1) / level.nodeCells;
    level.lo.assign(static_cast<size_t>(level.nx) * static_cast<size_t>(level.nz), std::numeric_limits<float>::max());
    level.hi.assign(level.lo.size(), std::numeric_limits<float>::lowest());
    if (k == 0) {
      for (int nz = 0; nz < level.nz; ++nz)
        for (int nx = 0; nx < level.nx; ++nx) {
          uint16_t lo = 65535, hi = 0;
          const int x1 = std::min(w, (nx + 1) * kLeafCells), z1 = std::min(h, (nz + 1) * kLeafCells);
          for (int z = nz * kLeafCells; z <= z1; ++z) {
            const uint16_t* p = map->heights.data() + static_cast<size_t>(z) * static_cast<size_t>(w + 1);
            for (int x = nx * kLeafCells; x <= x1; ++x) {
              lo = std::min(lo, p[x]);
              hi = std::max(hi, p[x]);
            }
          }
          size_t at = static_cast<size_t>(nz) * static_cast<size_t>(level.nx) + static_cast<size_t>(nx);
          level.lo[at] = static_cast<float>(lo) * map->heightScale;
          level.hi[at] = static_cast<float>(hi) * map->heightScale;
        }
    } else {
      const Level& below = levels_.back();
      for (int nz = 0; nz < below.nz; ++nz)
        for (int nx = 0; nx < below.nx; ++nx) {
          size_t from = static_cast<size_t>(nz) * static_cast<size_t>(below.nx) + static_cast<size_t>(nx);
          size_t to = static_cast<size_t>(nz / 2) * static_cast<size_t>(level.nx) + static_cast<size_t>(nx / 2);
          level.lo[to] = std::min(level.lo[to], below.lo[from]);
          level.hi[to] = std::max(level.hi[to], below.hi[from]);
        }
    }
    levels_.push_back(std::move(level));
    if (levels_.back().nx == 1 && levels_.back().nz == 1) break;
  }
  builtIn_ = device_->CardKind() == 2;
  CountRidges();  // [ridges]
  return true;
}

// Where a box of the map (x0..x1, z0..z1) lies in the world for the copy of the map being gone
// through (tileX_, tileZ_: 0, 0 the map itself; an odd one is mirrored).
void Terrain::InWorld(float x0, float z0, float x1, float z1, float lo, float hi, Vec3* a, Vec3* b) const {
  const float w = static_cast<float>(map_->width), h = static_cast<float>(map_->height);
  const float ox = static_cast<float>(tileX_) * w, oz = static_cast<float>(tileZ_) * h;
  const bool mx = (tileX_ & 1) != 0, mz = (tileZ_ & 1) != 0;
  *a = {ox + (mx ? w - x1 : x0), lo, oz + (mz ? h - z1 : z0)};
  *b = {ox + (mx ? w - x0 : x1), hi, oz + (mz ? h - z0 : z1)};
}

void Terrain::AddPatch(const View& view, int level, float x, float z, float size, float lo, float hi) {
  const float w = static_cast<float>(map_->width), h = static_cast<float>(map_->height);
  if (x >= w || z >= h) return;
  Vec3 a, b;
  InWorld(x, z, std::min(x + size, w), std::min(z + size, h), lo, hi, &a, &b);
  if (!view.BoxVisible(a, b)) return;
  if (tileX_ || tileZ_) {
    // (a copy of the map: only as far out as the ground is drawn at all)
    const float dx = std::max({-b.x, a.x - w, 0.0f}), dz = std::max({-b.z, a.z - h, 0.0f});
    const float shown = copiesShown > 0 ? std::min(copiesShown, beyondReach) : beyondReach;
    if (dx * dx + dz * dz > shown * shown) return;
    if (copiesShown > 0 && level > 0 && size > CopyCut(beyondReach)) {  // [dryring] (across the line where they end: in smaller pieces)
      const float fx = std::max({-a.x, b.x - w, 0.0f}), fz = std::max({-a.z, b.z - h, 0.0f});
      if (fx * fx + fz * fz > shown * shown) {
        for (int q = 0; q < 4; ++q) AddPatch(view, level - 1, x + size * 0.5f * static_cast<float>(q & 1), z + size * 0.5f * static_cast<float>(q >> 1), size * 0.5f, lo, hi);
        return;
      }
    }
    // (the patch whole, not cut at the copy's edge: what laps over is the same ground again)
    InWorld(x, z, x + size, z + size, lo, hi, &a, &b);
  }
  patches_.push_back({a.x, a.z, size / kPatchQuads, static_cast<float>(level)});
  if (markMud_) patchMud_.push_back(MudNear(x, z, size) ? 1 : 0);  // [ground mud]
}

void Terrain::AddNode(const View& view, int level, int ix, int iz) {
  const Level& L = levels_[static_cast<size_t>(level)];
  const float half = static_cast<float>(L.nodeCells) * 0.5f;
  const float x = static_cast<float>(ix * L.nodeCells), z = static_cast<float>(iz * L.nodeCells);
  const size_t at = static_cast<size_t>(iz) * static_cast<size_t>(L.nx) + static_cast<size_t>(ix);
  for (int q = 0; q < 4; ++q) AddPatch(view, level, x + half * static_cast<float>(q & 1), z + half * static_cast<float>(q >> 1), half, L.lo[at], L.hi[at]);
}

// Chooses what to draw for one node. False: the node is beyond this level's range, the caller draws
// its area at its own, coarser level.
bool Terrain::Select(const View& view, int level, int ix, int iz) {
  const Level& L = levels_[static_cast<size_t>(level)];
  const size_t at = static_cast<size_t>(iz) * static_cast<size_t>(L.nx) + static_cast<size_t>(ix);
  const float x = static_cast<float>(ix * L.nodeCells), z = static_cast<float>(iz * L.nodeCells);
  Vec3 lo, hi;
  InWorld(x, z, std::min(x + static_cast<float>(L.nodeCells), static_cast<float>(map_->width)),
          std::min(z + static_cast<float>(L.nodeCells), static_cast<float>(map_->height)), L.lo[at], L.hi[at], &lo, &hi);
  if (!SphereTouchesBox(view.eye, ranges_[static_cast<size_t>(level)], lo, hi)) return false;
  if (!view.BoxVisible(lo, hi)) return true;
  if (level == 0 || !SphereTouchesBox(view.eye, ranges_[static_cast<size_t>(level) - 1], lo, hi)) {
    AddNode(view, level, ix, iz);
    return true;
  }
  const Level& C = levels_[static_cast<size_t>(level) - 1];
  for (int q = 0; q < 4; ++q) {
    int cx = ix * 2 + (q & 1), cz = iz * 2 + (q >> 1);
    if (cx >= C.nx || cz >= C.nz) continue;
    if (!Select(view, level - 1, cx, cz)) {
      size_t cat = static_cast<size_t>(cz) * static_cast<size_t>(C.nx) + static_cast<size_t>(cx);
      AddPatch(view, level, static_cast<float>(cx * C.nodeCells), static_cast<float>(cz * C.nodeCells), static_cast<float>(C.nodeCells),
               C.lo[cat], C.hi[cat]);
    }
  }
  return true;
}

// [terraform] One 4x4 block of a DXT5 normal map as the ground's shaders read it: `a` its alpha (the normal's x), `g` its
// green (the normal's z), 0..255, sixteen each, rows first.
namespace {
void DecodeNormalBlock(const uint8_t* block, float* a, float* g) {
  // alpha: two stored values and six between them (or four, and 0 and 255), three bits a texel
  const int a0 = block[0], a1 = block[1];
  float alphas[8] = {static_cast<float>(a0), static_cast<float>(a1)};
  if (a0 > a1) {
    for (int k = 1; k < 7; ++k) alphas[k + 1] = static_cast<float>((7 - k) * a0 + k * a1) / 7.0f;
  } else {
    for (int k = 1; k < 5; ++k) alphas[k + 1] = static_cast<float>((5 - k) * a0 + k * a1) / 5.0f;
    alphas[6] = 0, alphas[7] = 255;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; ++k) bits |= static_cast<uint64_t>(block[2 + k]) << (8 * k);
  for (int p = 0; p < 16; ++p) a[p] = alphas[(bits >> (3 * p)) & 7];
  // green: six bits in each of the two stored colours, two between them, two bits a texel
  const int c0 = block[8] | (block[9] << 8), c1 = block[10] | (block[11] << 8);
  const float g0 = static_cast<float>((c0 >> 5) & 63) * (255.0f / 63.0f), g1 = static_cast<float>((c1 >> 5) & 63) * (255.0f / 63.0f);
  const float greens[4] = {g0, g1, (2 * g0 + g1) / 3, (g0 + 2 * g1) / 3};
  const uint32_t picks = static_cast<uint32_t>(block[12]) | (static_cast<uint32_t>(block[13]) << 8) | (static_cast<uint32_t>(block[14]) << 16) |
                         (static_cast<uint32_t>(block[15]) << 24);
  for (int p = 0; p < 16; ++p) g[p] = greens[(picks >> (2 * p)) & 3];
}
}  // namespace
// The other way: the block that holds those sixteen alphas and greens as nearly as DXT5 can (its red and blue 0: nothing
// reads them). Alpha's two ends are the block's lowest and highest; green's the six-bit steps just outside its lowest and
// highest (so that a level block, 127.5, comes out a third of a step off, 0.3 degrees, not half a step).
void EncodeNormalBlock(const float* a, const float* g, uint8_t* block) {
  float lowA = 255, highA = 0, lowG = 255, highG = 0;
  for (int p = 0; p < 16; ++p) {
    lowA = std::min(lowA, a[p]), highA = std::max(highA, a[p]);
    lowG = std::min(lowG, g[p]), highG = std::max(highG, g[p]);
  }
  const int a0 = std::clamp(static_cast<int>(std::lround(highA)), 0, 255), a1 = std::clamp(static_cast<int>(std::lround(lowA)), 0, 255);
  block[0] = static_cast<uint8_t>(a0);
  block[1] = static_cast<uint8_t>(a1);
  uint64_t bits = 0;
  if (a0 > a1)
    for (int p = 0; p < 16; ++p) {
      // (the eight values run from a0 down to a1 in sevenths: step 0 is index 0, step 7 index 1, the others one more)
      const int step = std::clamp(static_cast<int>(std::lround((static_cast<float>(a0) - a[p]) * 7.0f / static_cast<float>(a0 - a1))), 0, 7);
      bits |= static_cast<uint64_t>(step == 0 ? 0 : step == 7 ? 1 : step + 1) << (3 * p);
    }
  for (int k = 0; k < 6; ++k) block[2 + k] = static_cast<uint8_t>(bits >> (8 * k));
  const int q0 = std::clamp(static_cast<int>(std::ceil(highG * (63.0f / 255.0f) - 1e-4f)), 0, 63);
  const int q1 = std::clamp(static_cast<int>(std::floor(lowG * (63.0f / 255.0f) + 1e-4f)), 0, 63);
  const float g0 = static_cast<float>(q0) * (255.0f / 63.0f), g1 = static_cast<float>(q1) * (255.0f / 63.0f);
  const float greens[4] = {g0, g1, (2 * g0 + g1) / 3, (g0 + 2 * g1) / 3};
  uint32_t picks = 0;
  for (int p = 0; p < 16; ++p) {
    int best = 0;
    for (int k = 1; k < 4; ++k)
      if (std::abs(greens[k] - g[p]) < std::abs(greens[best] - g[p])) best = k;
    picks |= static_cast<uint32_t>(best) << (2 * p);
  }
  const int c0 = q0 << 5, c1 = q1 << 5;
  block[8] = static_cast<uint8_t>(c0), block[9] = static_cast<uint8_t>(c0 >> 8);
  block[10] = static_cast<uint8_t>(c1), block[11] = static_cast<uint8_t>(c1 >> 8);
  for (int k = 0; k < 4; ++k) block[12 + k] = static_cast<uint8_t>(picks >> (8 * k));
}

// [terraform] (terrain.h, normalsFollow) The stored normals over the grid points [x0, x1] x [z0, z1] brought to what the
// heights are now. What a texel holds depends only on the file's block, the file's heights and the heights now, never on
// what was written before: the same call after a game was begun again (the heights the file's once more) writes the
// file's blocks back, and after a lost device (a new texture, the file's; World::Give) writes the changed ones anew.
void Terrain::NormalsChanged(int x0, int z0, int x1, int z1, const std::vector<uint16_t>& atOpen) {
  const int w = map_->width, h = map_->height;
  const size_t row = static_cast<size_t>(w) + 1;
  if (atOpen.size() != map_->heights.size() || map_->heights.size() < row * (static_cast<size_t>(h) + 1) || w < 2 || h < 2) return;
  const int blocksX = normalWidth_ / 4, blocksZ = normalHeight_ / 4;
  const float texelsX = static_cast<float>(normalWidth_) / static_cast<float>(w), texelsZ = static_cast<float>(normalHeight_) / static_cast<float>(h);
  // the blocks to look at: a point's normal is of its four neighbours' heights, and it fades into the file's over one more
  // cell, so the texels up to two cells from the points asked about
  int bx0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(x0 - 2) * texelsX)) / 4, 0, blocksX - 1);
  int bz0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(z0 - 2) * texelsZ)) / 4, 0, blocksZ - 1);
  int bx1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(x1 + 2) * texelsX)) / 4, 0, blocksX - 1);
  int bz1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(z1 + 2) * texelsZ)) / 4, 0, blocksZ - 1);
  // the grid points those blocks' texels are read between (every one of them: a block is written whole)
  const int px0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(bx0 * 4) / texelsX)), 0, w);
  const int pz0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(bz0 * 4) / texelsZ)), 0, h);
  const int px1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(bx1 * 4 + 4) / texelsX)), 0, w);
  const int pz1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(bz1 * 4 + 4) / texelsZ)), 0, h);
  const int pw = px1 - px0 + 1, ph = pz1 - pz0 + 1;
  const uint16_t* now = map_->heights.data();
  const uint16_t* file = atOpen.data();
  // per point: 1 where its height or one of its four neighbours' is not the file's (its normal is then not the file's)
  std::vector<uint8_t> moved(static_cast<size_t>(pw) * static_cast<size_t>(ph), 0);
  bool any = false;
  int mx0 = px1, mz0 = pz1, mx1 = px0, mz1 = pz0;  // (the box of such points)
  for (int z = std::max(pz0 - 1, 0); z <= std::min(pz1 + 1, h); ++z) {
    const uint16_t* a = now + static_cast<size_t>(z) * row;
    const uint16_t* b = file + static_cast<size_t>(z) * row;
    const int from = std::max(px0 - 1, 0), to = std::min(px1 + 1, w);
    if (!std::memcmp(a + from, b + from, static_cast<size_t>(to - from + 1) * sizeof(uint16_t))) continue;
    for (int x = from; x <= to; ++x) {
      if (a[x] == b[x]) continue;
      for (int k = 0; k < 5; ++k) {
        const int nx = x + (k == 1) - (k == 2), nz = z + (k == 3) - (k == 4);
        if (nx < px0 || nx > px1 || nz < pz0 || nz > pz1) continue;
        moved[static_cast<size_t>(nz - pz0) * static_cast<size_t>(pw) + static_cast<size_t>(nx - px0)] = 1;
        mx0 = std::min(mx0, nx), mx1 = std::max(mx1, nx), mz0 = std::min(mz0, nz), mz1 = std::max(mz1, nz);
        any = true;
      }
    }
  }
  if (normalDirty_.empty()) {
    if (!any) return;  // (nothing was ever changed, and nothing is now)
    normalDirty_.assign(static_cast<size_t>(blocksX) * static_cast<size_t>(blocksZ), 0);
  }
  // (a large rectangle, as a game begun again or a lost device give it, the whole map: only as far as the blocks that are
  // not the file's and the points that moved reach)
  {
    int dx0 = blocksX, dz0 = blocksZ, dx1 = -1, dz1 = -1;
    for (int bz = bz0; bz <= bz1; ++bz) {
      const uint8_t* d = normalDirty_.data() + static_cast<size_t>(bz) * static_cast<size_t>(blocksX);
      const void* first = std::memchr(d + bx0, 1, static_cast<size_t>(bx1 - bx0 + 1));
      if (!first) continue;
      int last = bx1;
      while (!d[last]) --last;
      dx0 = std::min(dx0, static_cast<int>(static_cast<const uint8_t*>(first) - d)), dx1 = std::max(dx1, last);
      dz0 = std::min(dz0, bz), dz1 = std::max(dz1, bz);
    }
    if (any) {  // (the texels within a cell of the moved points)
      dx0 = std::min(dx0, static_cast<int>(std::floor(static_cast<float>(std::max(mx0 - 1, 0)) * texelsX)) / 4);
      dz0 = std::min(dz0, static_cast<int>(std::floor(static_cast<float>(std::max(mz0 - 1, 0)) * texelsZ)) / 4);
      dx1 = std::max(dx1, static_cast<int>(std::ceil(static_cast<float>(std::min(mx1 + 1, w)) * texelsX)) / 4);
      dz1 = std::max(dz1, static_cast<int>(std::ceil(static_cast<float>(std::min(mz1 + 1, h)) * texelsZ)) / 4);
    }
    bx0 = std::max(bx0, dx0), bz0 = std::max(bz0, dz0), bx1 = std::min(bx1, dx1), bz1 = std::min(bz1, dz1);
    if (bx0 > bx1 || bz0 > bz1) return;
  }
  // a point's normal from the heights as they are now, packed as the texture's alpha and green (the file's own way, measured
  // against the stock maps' and SETONS_R's normal maps: half the difference of the two neighbours each way, one-sided at the
  // map's edge)
  const float scale = map_->heightScale;
  auto normalAt = [&](int x, int z, float* alpha, float* green) {
    const int xa = std::max(x - 1, 0), xb = std::min(x + 1, w), za = std::max(z - 1, 0), zb = std::min(z + 1, h);
    const float gx = (static_cast<float>(now[static_cast<size_t>(z) * row + static_cast<size_t>(xb)]) -
                      static_cast<float>(now[static_cast<size_t>(z) * row + static_cast<size_t>(xa)])) * scale / static_cast<float>(xb - xa);
    const float gz = (static_cast<float>(now[static_cast<size_t>(zb) * row + static_cast<size_t>(x)]) -
                      static_cast<float>(now[static_cast<size_t>(za) * row + static_cast<size_t>(x)])) * scale / static_cast<float>(zb - za);
    const float length = std::sqrt(gx * gx + gz * gz + 1);
    *alpha = (-gx / length * 0.5f + 0.5f) * 255.0f;
    *green = (-gz / length * 0.5f + 0.5f) * 255.0f;
  };
  // the blocks, at most 64 x 64 of them at a time (256 texels a side): such a piece goes to the card when one of its
  // blocks is no longer what the card has
  constexpr int kPiece = 64;
  std::vector<uint8_t> out(static_cast<size_t>(kPiece) * kPiece * 16);
  for (int sz = bz0; sz <= bz1; sz += kPiece)
    for (int sx = bx0; sx <= bx1; sx += kPiece) {
      const int ex = std::min(sx + kPiece, bx1 + 1), ez = std::min(sz + kPiece, bz1 + 1);
      bool send = false;
      for (int bz = sz; bz < ez; ++bz)
        for (int bx = sx; bx < ex; ++bx) {
          const size_t block = static_cast<size_t>(bz) * static_cast<size_t>(blocksX) + static_cast<size_t>(bx);
          const uint8_t* stored = normalBlocks_ + block * 16;
          uint8_t* to = out.data() + (static_cast<size_t>(bz - sz) * kPiece + static_cast<size_t>(bx - sx)) * 16;
          float share[16], da[16], dg[16];
          bool some = false;
          if (any)
            for (int p = 0; p < 16; ++p) {
              // (a texel's middle among the grid points: the texture spans the map's cells, read between the four round it)
              const float tx = (static_cast<float>(bx * 4 + (p & 3)) + 0.5f) / texelsX, tz = (static_cast<float>(bz * 4 + (p >> 2)) + 0.5f) / texelsZ;
              const int ix = std::clamp(static_cast<int>(tx), 0, w - 1), iz = std::clamp(static_cast<int>(tz), 0, h - 1);
              const float fx = std::clamp(tx - static_cast<float>(ix), 0.0f, 1.0f), fz = std::clamp(tz - static_cast<float>(iz), 0.0f, 1.0f);
              share[p] = da[p] = dg[p] = 0;
              for (int k = 0; k < 4; ++k) {
                const int qx = ix + (k & 1), qz = iz + (k >> 1);
                if (qx < px0 || qx > px1 || qz < pz0 || qz > pz1) continue;  // (outside what was asked about: not moved)
                const size_t at = static_cast<size_t>(qz - pz0) * static_cast<size_t>(pw) + static_cast<size_t>(qx - px0);
                if (!moved[at]) continue;
                const float weight = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fz : 1 - fz);
                float alpha, green;
                normalAt(qx, qz, &alpha, &green);
                share[p] += weight;
                da[p] += weight * alpha;
                dg[p] += weight * green;
              }
              some = some || share[p] > 0;
            }
          if (some) {
            float a[16], g[16];
            DecodeNormalBlock(stored, a, g);
            for (int p = 0; p < 16; ++p) {
              // (the moved points' normals with their shares, the rest of the texel the file's own)
              a[p] = a[p] * (1 - share[p]) + da[p];
              g[p] = g[p] * (1 - share[p]) + dg[p];
            }
            EncodeNormalBlock(a, g, to);
            if (!normalDirty_[block]) ++normalBlocksChanged;
            normalDirty_[block] = 1;
            send = true;
          } else {  // (the file's own; again, where an earlier change had written it)
            std::memcpy(to, stored, 16);
            if (normalDirty_[block]) {
              normalDirty_[block] = 0;
              --normalBlocksChanged;
              send = true;
            }
          }
        }
      if (send) device_->UpdateTexture(normalMap_, sx * 4, sz * 4, (ex - sx) * 4, (ez - sz) * 4, out.data(), kPiece * 16);
    }
}

void Terrain::MasksChanged(const PaintedMasks& masks, const PaintRect& changed) {  // [paint]
  if (!map_ || !masks.Open() || changed.Empty()) return;
  gfx::Texture* const shown[2] = {&maskLow_, &maskHigh_};
  const size_t pitch = static_cast<size_t>(masks.width) * 4;
  if (!painted_[0] || paintedWidth_ != masks.width || paintedHeight_ != masks.height || changed.Area() * 2 > masks.pixels[0].size() / 4) {
    for (size_t k = 0; k < 2; ++k) {
      gfx::TextureDesc td;
      td.width = masks.width;
      td.height = masks.height;
      td.format = gfx::Format::RGBA8;
      td.data = masks.pixels[k].data();
      td.dataSize = masks.pixels[k].size();
      const gfx::Texture fresh = device_->CreateTexture(td);
      if (!fresh) return;
      if (painted_[k]) device_->Destroy(painted_[k]);
      *shown[k] = painted_[k] = fresh;
    }
    paintedWidth_ = masks.width;
    paintedHeight_ = masks.height;
  } else {
    for (size_t k = 0; k < 2; ++k)
      device_->UpdateTexture(painted_[k], changed.x0, changed.z0, changed.Across(), changed.z1 - changed.z0 + 1,
                             masks.pixels[k].data() + static_cast<size_t>(changed.z0) * pitch + static_cast<size_t>(changed.x0) * 4, static_cast<uint32_t>(pitch));
  }
  for (gfx::Texture* made : {&groundColours_, &kinds_, &coverA_tex_, &coverB_tex_})
    if (*made) {
      device_->Destroy(*made);
      *made = {};
    }
}

void Terrain::HeightsChanged(int x0, int z0, int x1, int z1, const std::vector<uint16_t>* atOpen) {
  if (!map_ || levels_.empty() || !heightTexture_) return;
  const int w = map_->width, h = map_->height;
  x0 = std::max(x0, 0), z0 = std::max(z0, 0), x1 = std::min(x1, w), z1 = std::min(z1, h);
  if (x0 > x1 || z0 > z1) return;
  // [terraform] the stored normals there (terrain.h, normalsFollow)
  if (atOpen && normalsFollow) {
    if (normalBlocks_) {
      NormalsChanged(x0, z0, x1, z1, *atOpen);
    } else if (!normalsSaid_ && normalMap_.id != textures_->FlatNormal().id) {
      normalsSaid_ = true;
      printf("render: this map's normal map is not one level of DXT5: the ground the game changes keeps its stored shading\n");
    }
  }
  // [snowbake] (the hollows baked again, over this rectangle, before the next drawing that reads them: World, SnowHollow)
  hollowStale_ = true;
  hollowDirty_[0] = std::min(hollowDirty_[0], static_cast<float>(x0)), hollowDirty_[1] = std::min(hollowDirty_[1], static_cast<float>(z0));
  hollowDirty_[2] = std::max(hollowDirty_[2], static_cast<float>(x1)), hollowDirty_[3] = std::max(hollowDirty_[3], static_cast<float>(z1));
  // the height texture's rectangle, from the map's heights as they are now
  device_->UpdateTexture(heightTexture_, x0, z0, x1 - x0 + 1, z1 - z0 + 1,
                         map_->heights.data() + static_cast<size_t>(z0) * static_cast<size_t>(w + 1) + static_cast<size_t>(x0),
                         static_cast<uint32_t>((w + 1) * sizeof(uint16_t)));
  // the finest nodes those points are in (a point on a node's edge is in the nodes on both sides), anew
  Level& leaf = levels_[0];
  const int nx0 = std::max(0, (x0 - 1) / kLeafCells), nx1 = std::min(leaf.nx - 1, x1 / kLeafCells);
  const int nz0 = std::max(0, (z0 - 1) / kLeafCells), nz1 = std::min(leaf.nz - 1, z1 / kLeafCells);
  for (int nz = nz0; nz <= nz1; ++nz)
    for (int nx = nx0; nx <= nx1; ++nx) {
      uint16_t lo = 65535, hi = 0;
      const int px1 = std::min(w, (nx + 1) * kLeafCells), pz1 = std::min(h, (nz + 1) * kLeafCells);
      for (int z = nz * kLeafCells; z <= pz1; ++z) {
        const uint16_t* p = map_->heights.data() + static_cast<size_t>(z) * static_cast<size_t>(w + 1);
        for (int x = nx * kLeafCells; x <= px1; ++x) {
          lo = std::min(lo, p[x]);
          hi = std::max(hi, p[x]);
        }
      }
      const size_t at = static_cast<size_t>(nz) * static_cast<size_t>(leaf.nx) + static_cast<size_t>(nx);
      leaf.lo[at] = static_cast<float>(lo) * map_->heightScale;
      leaf.hi[at] = static_cast<float>(hi) * map_->heightScale;
    }
  // and the coarser nodes above them, each from the four below it
  int ax0 = nx0, ax1 = nx1, az0 = nz0, az1 = nz1;
  for (size_t k = 1; k < levels_.size(); ++k) {
    const Level& below = levels_[k - 1];
    Level& level = levels_[k];
    ax0 /= 2, ax1 /= 2, az0 /= 2, az1 /= 2;
    for (int nz = az0; nz <= std::min(az1, level.nz - 1); ++nz)
      for (int nx = ax0; nx <= std::min(ax1, level.nx - 1); ++nx) {
        float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
        for (int cz = nz * 2; cz <= std::min(nz * 2 + 1, below.nz - 1); ++cz)
          for (int cx = nx * 2; cx <= std::min(nx * 2 + 1, below.nx - 1); ++cx) {
            const size_t from = static_cast<size_t>(cz) * static_cast<size_t>(below.nx) + static_cast<size_t>(cx);
            lo = std::min(lo, below.lo[from]);
            hi = std::max(hi, below.hi[from]);
          }
        const size_t to = static_cast<size_t>(nz) * static_cast<size_t>(level.nx) + static_cast<size_t>(nx);
        level.lo[to] = lo;
        level.hi[to] = hi;
      }
  }
}

// [parallax] Layer i's relief: world units from its lowest to its highest point. A remastered layer's scan holds about 3 cm
// of relief, its height map stretched to 0..1 (the visuals session, 2026-10-19: 2 to 4 cm over scans of 1 to 3 m), which
// its world units a metre (remap.json's real_size_m over its repeat) turn into the world's; a layer whose real size is
// not given is taken as a 2 m scan over its repeat. At most a fiftieth of its repeat (a small scan stretched far, such
// as a third of a metre of sand over 8 world units, would otherwise stand a tenth of its width high: its relief is
// smaller than 3 cm) and a quarter of a world unit (the decals lie on the relief's middle). Half of it for grass (a grass
// scan's relief is mostly the blades lying over the turf, which this draws as solid ridges, nothing seen under them).
// Times parallaxDepth.
// (surround) The layers' pictures bound for another's shader, where the ground's own has them, and their constants (as Draw
// sets them).
bool Terrain::BindLayers(LayerTiles* tiles) const {
  if (!map_ || levels_.empty()) return false;
  *tiles = LayerTiles{};
  for (int i = 0; i < 10; ++i) tiles->albedoTile[i][0] = albedoScale_[i] > 0 ? 1.0f / albedoScale_[i] : 0;
  for (int i = 0; i < 9; ++i) tiles->albedoTile[i][1] = richGround && materials_ && material_[i] ? (softBlend_ ? 2.0f : 1.0f) : 0.0f;
  for (int i = 0; i < 9; ++i) tiles->normalTile[i][0] = normalScale_[i] > 0 ? 1.0f / normalScale_[i] : 0;
  for (int i = 0; i < 9; ++i) tiles->normalTile[i][1] = normalUp_[i] ? 1.0f : 0.0f;
  if (groundSpliced) {  // [m1ground] (as Draw gives them: the surround's ground meets the map's at the same repeats and blend)
    const float scale = groundLook.level >= 2 ? 1.12f : 1.0f;
    for (int k = 0; k < 9; ++k) {
      tiles->albedoTile[k][0] *= scale;
      tiles->normalTile[k][0] *= scale;
      if (tiles->albedoTile[k][1] > 0.5f) tiles->albedoTile[k][1] = 2;
    }
  }
  tiles->xp = shaderKind_ == 1 ? 1.0f : 0.0f;
  tiles->specular = map_->lighting.specular.x;
  {  // [surgrain] (kinds: snow, mud, sand, grass, dirt, hard)
    int firstHard = 9;
    for (int i = 8; i >= 1; --i)
      if (groundKind_[i][5] >= 0.6f) firstHard = i;
    for (int i = 0; i < 9; ++i) {
      const float* k = groundKind_[i];
      tiles->albedoTile[i][2] = 0.5f * k[5] - 0.12f * (k[1] + k[4]) - 0.04f * k[2];
      tiles->albedoTile[i][3] = k[5] >= 0.6f ? 1.0f : 0.0f;
      if (tiles->rimLayer < 0 && i >= 1 && i < firstHard && k[1] + k[4] >= 0.75f) tiles->rimLayer = i;
    }
    if (firstHard == 9) tiles->rimLayer = -1;
  }
  device_->SetTexture(2, maskLow_);
  device_->SetTexture(3, maskHigh_);
  for (int i = 0; i < 10; ++i) device_->SetTexture(6 + i, albedo_[i]);
  for (int i = 0; i < 9; ++i) device_->SetTexture(16 + i, normal_[i]);
  if (materials_) device_->SetTexture(25, materials_);
  return true;
}

// (surround) The upper layer's mean colour and alpha where each layer shows: from its file and the map's two masks, read
// on the processor at 256 places across and down (the upper layer is a soft picture over the whole map; the masks'
// fine shapes even out over a layer's whole area).
// (surround) [snowsur] The last scene drawing's snow for another's shader: its constants, its normals and its shelter.
bool Terrain::BindSnow(SnowLook* look, int normalsSlot, int shelterSlot) const {
  if (!snowLaidNow_ || !shelter_) return false;
  *look = snowLast_;
  device_->SetTexture(normalsSlot, wetNormals_ ? wetNormals_ : materials_ ? materials_ : textures_->Black());
  device_->SetTexture(shelterSlot, shelter_);
  return true;
}

std::string Terrain::SnowStatics() {
  return std::string(kSnowStatics) +
         "#define SURFACE_DEEP_TRACKS 1\nstatic float4 deepTrack = 0;\nstatic float4 deepSlope = 0;\nstatic float deepWater = 0;\n"
         "static float2 deepGloss = 0;\nstatic float4 deepDent = 0;\n";
}

bool Terrain::UpperByLayer(float out[9][4], const std::string* upperFile) const {
  for (int n = 0; n < 9; ++n) std::fill(out[n], out[n] + 4, 0.0f);
  if (!map_ || map_->albedo[9].texture.empty()) return false;
  std::optional<std::string> own;
  bool ours = UpperFile() != map_->albedo[9].texture;  // [ownupper]
  if (!upperFile) own = textures_->ReadFile(UpperFile());  // ([surahead] else the caller's)
  if (ours && !upperFile) {  // (ours missing, or packed as the processor does not read it: the map's own, as it was)
    DdsImage seen;
    std::string no;
    using F = gfx::Format;
    const bool reads = own && ParseDds(*own, &seen, &no) &&
                       (seen.format == F::RGBA8 || seen.format == F::BGRA8 || seen.format == F::BC1 || seen.format == F::BC2 || seen.format == F::BC3);
    if (!reads) ours = false, own = textures_->ReadFile(map_->albedo[9].texture);
  }
  const std::string* file = upperFile ? upperFile : own ? &*own : nullptr;
  if (!file) return false;
  std::string why;
  DdsImage upper, low, high;
  std::vector<uint8_t> u, l, h;
  if (!ParseDds(*file, &upper, &why)) return false;
  for (; ours && upper.layers == 1 && upper.mips > 1 && upper.width > 512; --upper.mips) {  // [ownupper] (a mean: a small level of ours will do)
    const size_t unit = static_cast<size_t>(gfx::BytesPerPixelOrBlock(upper.format)), across = static_cast<size_t>(upper.width), down = static_cast<size_t>(upper.height);
    upper.data += gfx::IsBlockCompressed(upper.format) ? (across + 3) / 4 * ((down + 3) / 4) * unit : across * down * unit;
    upper.width = std::max(1, upper.width / 2);
    upper.height = std::max(1, upper.height / 2);
  }
  if (!DecodeRgba(upper, 0, &u)) return false;
  if (!ParseDds(map_->maskLow, &low, &why) || !DecodeRgba(low, 0, &l)) return false;
  const bool eight = shaderKind_ == 1 && ParseDds(map_->maskHigh, &high, &why) && DecodeRgba(high, 0, &h);
  const int across = 256;
  double sum[9][4] = {}, weight[9] = {}, all[4] = {};
  auto at = [](const std::vector<uint8_t>& pixels, const DdsImage& image, int i, int j, int across) {
    const int x = std::min(image.width - 1, (2 * i + 1) * image.width / (2 * across)), y = std::min(image.height - 1, (2 * j + 1) * image.height / (2 * across));
    return pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4;
  };
  for (int j = 0; j < across; ++j)
    for (int i = 0; i < across; ++i) {
      const uint8_t* c = at(u, upper, i, j, across);
      if (ours && albedoScale_[9] > 0) {  // [ownupper] (ours repeats over the map: its texel at this place)
        const double tx = (i + 0.5) / across * map_->width / albedoScale_[9], tz = (j + 0.5) / across * map_->height / albedoScale_[9];
        const int px = std::min(upper.width - 1, static_cast<int>((tx - std::floor(tx)) * upper.width)), pz = std::min(upper.height - 1, static_cast<int>((tz - std::floor(tz)) * upper.height));
        c = u.data() + (static_cast<size_t>(pz) * static_cast<size_t>(upper.width) + static_cast<size_t>(px)) * 4;
      }
      const uint8_t* a = at(l, low, i, j, across);
      const uint8_t* b = eight ? at(h, high, i, j, across) : nullptr;
      // each layer's share: the lower layer, then each stratum laid over what is there by its mask (mask * 2 - 1)
      double share[9] = {1, 0, 0, 0, 0, 0, 0, 0, 0};
      for (int n = 1; n < 9; ++n) {
        const uint8_t raw = n <= 4 ? a[n - 1] : b ? b[n - 5] : 0;
        const double m = std::clamp(raw / 255.0 * 2 - 1, 0.0, 1.0);
        for (int k = 0; k < n; ++k) share[k] *= 1 - m;
        share[n] = m;
      }
      for (int k = 0; k < 4; ++k) all[k] += c[k] / 255.0;
      // (by the share's square: where a layer shows most counts most, not the many places it shows a little among others)
      for (int n = 0; n < 9; ++n) {
        const double much = share[n] * share[n];
        weight[n] += much;
        for (int k = 0; k < 4; ++k) sum[n][k] += much * (c[k] / 255.0);
      }
    }
  const double places = static_cast<double>(across) * across;
  for (int n = 0; n < 9; ++n)
    for (int k = 0; k < 4; ++k) out[n][k] = static_cast<float>(weight[n] > 1e-3 * places ? sum[n][k] / weight[n] : all[k] / places);
  return true;
}

float Terrain::LayerDepth(int i) const {
  const float perMetre = layerUnitsPerMetre_[i] > 0 ? layerUnitsPerMetre_[i] : albedoScale_[i] / 2.0f;
  return std::min({0.03f * perMetre, 0.02f * albedoScale_[i], 0.25f}) * (1 - 0.5f * groundKind_[i][3]) * parallaxDepth *
         looksNow_.layers[static_cast<size_t>(i)].relief;  // [layerlooks]
}

// [parallax] The ground's pipeline with its relief close by (GROUND_PARALLAX), made the first time it is asked for. False:
// it cannot be made (the ground is drawn as without it).
bool Terrain::ParallaxPipeline() {
  if (parallaxPipeline_ || parallaxTried_) return static_cast<bool>(parallaxPipeline_);
  parallaxTried_ = true;
  const std::string source = GroundSource(astraMap, V123Look(*this), groundLook, true);
  gfx::PipelineDesc pd;
  pd.name = "terrain, parallax";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  std::string error;
  parallaxPipeline_ = device_->CreatePipeline(pd, &error);
  if (!parallaxPipeline_) {
    fprintf(stderr, "render: the ground's parallax cannot be drawn: %s\n", error.c_str());
    return false;
  }
  printf("render: the ground's parallax: the layers' relief (world units, lowest to highest):");
  for (int i = 0; i < 9; ++i)
    if (material_[i]) printf(" %d: %.3f", i, LayerDepth(i));
  printf("\n");
  return true;
}

// [mud ruts] [ground mud] The map's mud material's textures (albedo, normal, third map), read the first time either the
// ruts or the mask's mud draw them. False: there is none, or it cannot be read.
bool Terrain::MudReady() {
  if (mudSizeAny_ <= 0) return false;
  if (!mudTried_) {
    mudTried_ = true;
    for (int k = 0; k < 3; ++k) mud_[k] = textures_->Get(mudFiles_[k]);
    // (a normal map whose mean leans far one way has its channels wrong: drawn flat, the mud's small shapes left out)
    float mx = 0.5f, my = 0.5f;
    if (auto file = textures_->ReadFile(mudFiles_[1]))
      if (NormalMapMean(*file, &mx, &my) && (std::fabs(mx - 0.5f) > 0.2f || std::fabs(my - 0.5f) > 0.2f)) {
        fprintf(stderr, "render: deep tracks' mud: %s leans %.2f, %.2f on the whole (a normal map's channels wrong?): drawn without it\n",
                mudFiles_[1].c_str(), mx * 2 - 1, my * 2 - 1);
        mud_[1] = textures_->FlatNormal();
      }
    if (!mud_[0] || !mud_[1] || !mud_[2]) fprintf(stderr, "render: deep tracks' mud cannot be read: the ruts are drawn without it\n");
  }
  return mud_[0] && mud_[1] && mud_[2];
}

// [ground mud] The mask's texture, read the first time it is wanted, and where on the map there is mud at all (mudBlocks_:
// from the level of the mask's file whose blocks of 4 x 4 texels are at most 256 across, each block's largest value; a block
// counts where it or one within two of it holds any). False: the map has none, or it cannot be read.
bool Terrain::MudMaskReady() {
  if (mudMaskFile_.empty()) return false;
  if (!mudMaskTried_) {
    mudMaskTried_ = true;
    mudBlocks_.clear();
    mudBlocksW_ = mudBlocksH_ = 0;
    mudMask_ = textures_->Get(mudMaskFile_);
    if (!mudMask_) {
      fprintf(stderr, "render: the map's painted mud cannot be read (%s): drawn without it\n", mudMaskFile_.c_str());
      return false;
    }
    DdsImage image;
    std::string why;
    auto file = textures_->ReadFile(mudMaskFile_);
    if (map_ && file && ParseDds(*file, &image, &why) && image.format == gfx::Format::BC4) {
      int w = image.width, h = image.height, level = 0;
      size_t at = 0;
      while (level + 1 < image.mips && (w + 3) / 4 > 256) {
        at += static_cast<size_t>(std::max(1, (w + 3) / 4)) * static_cast<size_t>(std::max(1, (h + 3) / 4)) * 8;
        w = std::max(w / 2, 1), h = std::max(h / 2, 1), ++level;
      }
      const int bw = std::max(1, (w + 3) / 4), bh = std::max(1, (h + 3) / 4);
      if (at + static_cast<size_t>(bw) * static_cast<size_t>(bh) * 8 <= image.dataSize) {
        std::vector<uint8_t> any(static_cast<size_t>(bw) * static_cast<size_t>(bh), 0);
        for (int z = 0; z < bh; ++z)
          for (int x = 0; x < bw; ++x)
            if (Bc4BlockMost(image.data + at + (static_cast<size_t>(z) * static_cast<size_t>(bw) + static_cast<size_t>(x)) * 8) > 0)
              for (int dz = -2; dz <= 2; ++dz)
                for (int dx = -2; dx <= 2; ++dx) {
                  const int cx = x + dx, cz = z + dz;
                  if (cx >= 0 && cz >= 0 && cx < bw && cz < bh) any[static_cast<size_t>(cz) * static_cast<size_t>(bw) + static_cast<size_t>(cx)] = 1;
                }
        mudBlocksW_ = bw, mudBlocksH_ = bh;
        mudBlock_ = static_cast<float>(map_->width) / static_cast<float>(bw);
        mudBlockZ_ = static_cast<float>(map_->height) / static_cast<float>(bh);
        mudBlocks_.assign(static_cast<size_t>(bw + 1) * static_cast<size_t>(bh + 1), 0);
        int share = 0;
        for (int z = 0; z < bh; ++z)
          for (int x = 0; x < bw; ++x) {
            const size_t row = static_cast<size_t>(bw + 1);
            const int v = any[static_cast<size_t>(z) * static_cast<size_t>(bw) + static_cast<size_t>(x)];
            share += v;
            mudBlocks_[(static_cast<size_t>(z) + 1) * row + static_cast<size_t>(x) + 1] =
                v + mudBlocks_[static_cast<size_t>(z) * row + static_cast<size_t>(x) + 1] + mudBlocks_[(static_cast<size_t>(z) + 1) * row + static_cast<size_t>(x)] -
                mudBlocks_[static_cast<size_t>(z) * row + static_cast<size_t>(x)];
          }
        printf("render: the map's painted mud: %s (near %.1f %% of the map)\n", mudMaskFile_.c_str(), 100.0 * share / (static_cast<double>(bw) * bh));
      }
    }
    if (mudBlocks_.empty()) printf("render: the map's painted mud: %s (where it lies not known: all the ground drawn with it)\n", mudMaskFile_.c_str());
  }
  return static_cast<bool>(mudMask_);
}

// [cover] The map's cover mask, read the first time it is asked for (none: the map has none, or it cannot be read).
gfx::Texture Terrain::CoverMask() {
  if (coverMaskFile_.empty()) return {};
  if (!coverMaskTried_) {
    coverMaskTried_ = true;
    coverMask_ = textures_->Get(coverMaskFile_);
    if (coverMask_) printf("render: the ground cover's mask: %s\n", coverMaskFile_.c_str());
    else fprintf(stderr, "render: the ground cover's mask cannot be read (%s): the cover as its table says\n", coverMaskFile_.c_str());
  }
  return coverMask_;
}

// [ground mud] May a patch of the map (x, z its corner, `size` its side, map units) hold the mask's mud? (true where it is
// not known)
bool Terrain::MudNear(float x, float z, float size) const {
  if (mudBlocks_.empty()) return true;
  auto block = [](float v, float wide, int n) { return std::clamp(static_cast<int>(std::floor(v / wide)), 0, n - 1); };
  const int x0 = block(x, mudBlock_, mudBlocksW_), x1 = block(x + size, mudBlock_, mudBlocksW_), z0 = block(z, mudBlockZ_, mudBlocksH_), z1 = block(z + size, mudBlockZ_, mudBlocksH_);
  const size_t row = static_cast<size_t>(mudBlocksW_ + 1);
  auto at = [&](int bx, int bz) { return mudBlocks_[static_cast<size_t>(bz) * row + static_cast<size_t>(bx)]; };
  return at(x1 + 1, z1 + 1) - at(x0, z1 + 1) - at(x1 + 1, z0) + at(x0, z0) > 0;
}

// [rain ground] [snow ground] materials_ made again: the layers' own third maps, then the wet twins' albedos and third maps
// (`wet`), then the snow materials' (`snow`), one register holding them all; wetNormals_ with their normals, the twins' first.
// A twin or a snow material whose files are missing, or not of the layers' size and kind, is left out (its layer stays dry;
// the snow without it). Where the set cannot be read with the layers' own as before, everything is left as it was. False: so.
bool Terrain::ReadExtras(bool wet, bool snow) {
  std::vector<std::string> paths = arhPaths_, normals;
  int listed[9] = {}, snowListed[3] = {-1, -1, -1};
  bool anyWet = false;
  for (int i = 0; i < 9; ++i) {
    if (!wet || wetFiles_[i][0].empty() || !material_[i]) continue;
    listed[i] = static_cast<int>(paths.size());
    paths.push_back(wetFiles_[i][0]);
    paths.push_back(wetFiles_[i][2]);
    normals.push_back(wetFiles_[i][1]);
    anyWet = true;
  }
  const int wetNormalsCount = static_cast<int>(normals.size());
  for (int k = 0; k < 3; ++k) {
    if (!snow || snowFiles_[k][0].empty()) continue;
    snowListed[k] = static_cast<int>(paths.size());
    paths.push_back(snowFiles_[k][0]);
    paths.push_back(snowFiles_[k][2]);
    normals.push_back(snowFiles_[k][1]);
  }
  // [snowthin] the thin snow's cover with the normals (one channel: TextureCache::Layers puts it in both of theirs)
  int thinListed = -1;
  if (snow && snowListed[0] >= 0 && !thinCoverFile_.empty()) {
    thinListed = static_cast<int>(normals.size());
    normals.push_back(thinCoverFile_);
  }
  // (the twins only with the layers' own third maps; the snow also on a map whose layers have none)
  if (normals.empty() || (anyWet && !materials_)) return false;
  std::vector<bool> present, normalPresent;
  gfx::Texture set = textures_->Layers(paths, &present);
  gfx::Texture moreNormals = textures_->Layers(normals, &normalPresent);
  bool ownKept = static_cast<bool>(set);
  for (size_t i = 0; i < 9 && ownKept; ++i) ownKept = present[i] == material_[i];
  if (!ownKept || !moreNormals) {  // (the layers' own set not read as before: leave it as it is, no twins, no snow of its own)
    if (wet && !extrasWet_) fprintf(stderr, "render: the rain-wet ground's twins cannot be read with the layers' own: the ground stays dry\n");
    if (snow && !extrasSnow_) fprintf(stderr, "render: the snow ground's materials cannot be read with the layers' own: the snow stays one colour\n");
    if (set) device_->Destroy(set);
    if (moreNormals) device_->Destroy(moreNormals);
    return false;
  }
  int n = 0, drawn = 0;
  for (int i = 0; i < 9; ++i) {
    for (int k = 0; k < 3; ++k) wetSlice_[i][k] = -1;
    if (!listed[i]) continue;
    const size_t a = static_cast<size_t>(listed[i]);
    if (present[a] && present[a + 1] && normalPresent[static_cast<size_t>(n)]) {
      wetSlice_[i][0] = listed[i];
      wetSlice_[i][1] = listed[i] + 1;
      wetSlice_[i][2] = n;
      ++drawn;
    } else {
      fprintf(stderr, "render: the rain-wet ground: layer %d's wet twin (%s) cannot be read, or is not of the layers' size and kind: left dry\n", i,
              wetFiles_[i][0].c_str());
    }
    ++n;
  }
  int snowDrawn = 0;
  n = wetNormalsCount;
  for (int k = 0; k < 3; ++k) {
    for (int j = 0; j < 3; ++j) snowSlice_[k][j] = -1;
    if (snowListed[k] < 0) continue;
    const size_t a = static_cast<size_t>(snowListed[k]);
    if (present[a] && present[a + 1] && normalPresent[static_cast<size_t>(n)]) {
      snowSlice_[k][0] = snowListed[k];
      snowSlice_[k][1] = snowListed[k] + 1;
      snowSlice_[k][2] = n;
      ++snowDrawn;
    } else {
      fprintf(stderr, "render: the snow ground: %s cannot be read, or is not of the layers' size and kind: left out\n", snowFiles_[k][0].c_str());
    }
    ++n;
  }
  thinSlice_ = thinListed >= 0 && normalPresent[static_cast<size_t>(thinListed)] ? thinListed : -1;  // [snowthin]
  if (thinListed >= 0 && thinSlice_ < 0)
    fprintf(stderr, "render: the snow ground: the thin snow's cover %s cannot be read, or is not of the normals' size: left out\n", thinCoverFile_.c_str());
  if (materials_) device_->Destroy(materials_);
  if (wetNormals_) device_->Destroy(wetNormals_);
  materials_ = set;
  wetNormals_ = moreNormals;
  extrasWet_ = wet;
  extrasSnow_ = snow;
  wetAny_ = drawn > 0;
  snowAny_ = snowSlice_[0][0] >= 0;  // (the fresh one: without it, none)
  if (wet) printf("render: the rain-wet ground: %d wet twins read\n", drawn);
  if (snow) printf("render: the snow ground: %d snow materials read, a repeat every %.2f world units\n", snowDrawn, SnowSize(0));
  return true;
}

// [rain ground] The wet twins' textures, read the first time they are wanted (ReadExtras, with the snow's where it is read).
// False: no twin is drawn.
bool Terrain::WetReady() {
  if (wetTried_) return wetAny_;
  wetTried_ = true;
  ReadExtras(true, extrasSnow_);
  return wetAny_;
}

// [snow ground] The snow materials' textures, read the first time they are wanted (ReadExtras, with the twins where they are
// read). False: the snow is drawn in its one colour.
bool Terrain::SnowReady() {
  if (snowTried_) return snowAny_;
  snowTried_ = true;
  if (snowFiles_[0][0].empty()) return false;
  ReadExtras(extrasWet_, true);
  return snowAny_;
}

// [snow ground] Snow material k's repeat (world units): its real size by the layers' world units a metre (the middle of the
// remastered layers'; a map without them: its layers' repeats taken as 2 m scans, as LayerDepth does).
float Terrain::SnowSize(int k) const {
  std::vector<float> perMetre;
  for (int i = 0; i < 10; ++i)
    if (layerUnitsPerMetre_[i] > 0) perMetre.push_back(layerUnitsPerMetre_[i]);
  if (perMetre.empty())
    for (int i = 0; i < 9; ++i)
      if (albedoScale_[i] > 0) perMetre.push_back(albedoScale_[i] / 2.0f);
  if (perMetre.empty()) perMetre.push_back(4.0f);
  std::sort(perMetre.begin(), perMetre.end());
  const float metres = snowMetres_[k] > 0 ? snowMetres_[k] : 2.5f;
  return metres * perMetre[perMetre.size() / 2];
}

// [snow ground] The ground's pipeline with the lying snow's own (GROUND_SNOW, with the mask's mud; `wet` 1: and the wet twins,
// GROUND_WET, while the ground is wet: the twins' code, unused, costs some 0.09 ms at 1440p, so it has a pipeline of its
// own), for all the ground while snow lies; each made the first time it is asked for. False: it cannot be made.
bool Terrain::SnowPipeline(int wet) {
  if (snowPipeline_[wet] || snowPipelineTried_[wet]) return static_cast<bool>(snowPipeline_[wet]);
  snowPipelineTried_[wet] = true;
  const std::string source = GroundSource(astraMap, V123Look(*this), groundLook, true, true, wet == 1, true);
  gfx::PipelineDesc pd;
  pd.name = wet ? "terrain, snow and wet" : "terrain, snow";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  std::string error;
  snowPipeline_[wet] = device_->CreatePipeline(pd, &error);
  if (!snowPipeline_[wet]) {
    fprintf(stderr, "render: the ground's snow cannot be drawn: %s\n", error.c_str());
    return false;
  }
  return true;
}

// [snowbake] The hollows' shade on lying snow under an overcast (terrain.cpp's SnowAround, [snowshade]) over the whole map,
// worked out once per texel with the very sums the ground's pixels make (the ring of eight heights at the reach and eight at two
// and a half times it, against the height here, the heights bilinear between the map's points as HeightBilinear reads them),
// so that the snow's pixels read one texel in place of seventeen bilinear heights. Between texels it is bilinear: the same to
// the eye at two or more texels a world unit (measured 2026-12-18: _scratch/render/t1218/snow, bake3 / bake4 / bake4vk).
const char kSnowHollow[] = R"hlsl(
cbuffer HollowConstants : register(b1) {
  float4 mapSize;  // width, height, 1 / width, 1 / height
  float4 params;   // x world height of the largest height value, y the reach (World's snowShadeMore.z), zw the first texel made
};
Texture2D<float> heightMap : register(t0);
RWTexture2D<float> hollowOut : register(u0);
float HeightAt(int2 c) {
  c = clamp(c, int2(0, 0), int2(mapSize.xy));
  return heightMap.Load(int3(c, 0)) * params.x;
}
float HeightBilinear(float2 p) {
  p = MirrorUv(p * mapSize.zw) * mapSize.xy;
  float2 f = floor(p);
  float2 t = p - f;
  int2 c = int2(f);
  float a = HeightAt(c), b = HeightAt(c + int2(1, 0)), d = HeightAt(c + int2(0, 1)), e = HeightAt(c + int2(1, 1));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  hollowOut.GetDimensions(w, h);
  id.xy += uint2(params.zw);  // (a changed rectangle's: SnowHollow)
  if (id.x >= w || id.y >= h) return;
  float2 xz = (id.xy + 0.5) / float2(w, h) * mapSize.xy;
  float here = HeightBilinear(xz), r = params.y, near = 0, far = 0;
  [unroll] for (int k = 0; k < 8; ++k) {
    float2 way = float2(cos(k * 0.785398), sin(k * 0.785398));
    near += HeightBilinear(xz + way * r);
    far += HeightBilinear(xz + way * (r * 2.5));
  }
  hollowOut[id.xy] = 0.6 * saturate((near / 8 - here) / r * 2.5) + 0.4 * saturate((far / 8 - here) / (r * 2.5) * 2.5);
}
)hlsl";

bool Terrain::SnowHollow(float reach) {
  if (!map_ || !heightTexture_ || snowBake <= 0 || hollowFailed_) return false;
  const int scale = std::clamp(snowBake, 1, 8);
  const int w = std::clamp(map_->width * scale, 64, 8192), h = std::clamp(map_->height * scale, 64, 8192);
  if (hollow_ && !hollowStale_ && reach == hollowReach_ && w == hollowWidth_ && h == hollowHeight_) return true;
  if (!HollowPass()) return false;
  // (only the heights' changed rectangle again, widened by the rings' reach, where all else stands: sculpting bakes little)
  const bool part = hollow_ && hollowStale_ && reach == hollowReach_ && w == hollowWidth_ && h == hollowHeight_ && hollowDirty_[2] >= hollowDirty_[0];
  int x0 = 0, z0 = 0, x1 = w, z1 = h;
  if (part) {
    const float margin = 2.5f * reach + 2;
    x0 = std::max(0, static_cast<int>((hollowDirty_[0] - margin) * w / map_->width));
    z0 = std::max(0, static_cast<int>((hollowDirty_[1] - margin) * h / map_->height));
    x1 = std::min(w, static_cast<int>((hollowDirty_[2] + margin) * w / map_->width) + 2);
    z1 = std::min(h, static_cast<int>((hollowDirty_[3] + margin) * h / map_->height) + 2);
  }
  if (hollow_ && (w != hollowWidth_ || h != hollowHeight_)) device_->Destroy(hollow_), hollow_ = {};
  if (!hollow_) {
    gfx::TargetDesc td;
    td.storage = true;
    td.width = w, td.height = h;
    td.format = gfx::Format::R16F;
    hollow_ = device_->CreateTarget(td);
    if (!hollow_) {  // (once: per pixel from then on, for this map)
      hollowFailed_ = true;
      fprintf(stderr, "render: [snowbake] the snow's hollows' map (%dx%d) cannot be made: worked out per pixel\n", w, h);
      return false;
    }
  }
  struct {
    float mapSize[4], params[4];
  } c = {};
  c.mapSize[0] = static_cast<float>(map_->width);
  c.mapSize[1] = static_cast<float>(map_->height);
  c.mapSize[2] = 1.0f / static_cast<float>(map_->width);
  c.mapSize[3] = 1.0f / static_cast<float>(map_->height);
  c.params[0] = 65535.0f * map_->heightScale;
  // (MOHO64_DEBUG_SNOWBAKE_PART=1, the check of the part's rebake: the first bake made wrong on purpose, with half again the
  // reach, then at once the rectangle 300..700 of the map baked again rightly: a view inside it must match a whole right bake)
  static const bool checkPart = [] { const char* e = std::getenv("MOHO64_DEBUG_SNOWBAKE_PART"); return e && *e == '1'; }();
  const bool wrongOnPurpose = checkPart && !part;
  c.params[1] = wrongOnPurpose ? reach * 1.5f : reach;
  c.params[2] = static_cast<float>(x0);
  c.params[3] = static_cast<float>(z0);
  device_->SetPipeline(hollowPass_);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(0, heightTexture_);
  device_->SetStorage(0, hollow_);
  device_->Dispatch(static_cast<uint32_t>((x1 - x0 + 7) / 8), static_cast<uint32_t>((z1 - z0 + 7) / 8), 1);
  device_->SetStorage(0, {});
  device_->SetTexture(0, {});
  if (!hollowSaid_) printf("render: [snowbake] the snow's hollows baked (%dx%d, reach %.1f)\n", w, h, reach);
  hollowSaid_ = true;
  hollowReach_ = reach, hollowWidth_ = w, hollowHeight_ = h, hollowStale_ = false;
  hollowDirty_[0] = hollowDirty_[1] = 1e9f, hollowDirty_[2] = hollowDirty_[3] = -1e9f;
  if (wrongOnPurpose) {
    printf("render: [snowbake] MOHO64_DEBUG_SNOWBAKE_PART: baked wrong on purpose; the rectangle 300..700 baked again\n");
    hollowStale_ = true;
    hollowDirty_[0] = hollowDirty_[1] = 300, hollowDirty_[2] = hollowDirty_[3] = 700;
    return SnowHollow(reach);
  }
  return true;
}

// [snowbake] The bake's pass, made the first time it is wanted (SnowHollow, or ahead: PrepareSnow). False: it cannot be.
bool Terrain::HollowPass() {
  if (hollowPass_) return true;
  if (hollowTried_) return false;
  hollowTried_ = true;
  gfx::ComputeDesc cd;
  cd.name = "terrain: the snow's hollows";
  const std::string source = std::string(kViewShaderBlock) + kSnowHollow;  // (kept while it is made: the desc holds its pointer)
  cd.source = source;
  std::string error;
  hollowPass_ = device_->CreateCompute(cd, &error);
  if (!hollowPass_) fprintf(stderr, "render: the snow's hollows cannot be baked: %s (worked out per pixel)\n", error.c_str());
  return static_cast<bool>(hollowPass_);
}

void Terrain::SnowShelterSize(int* width, int* height) const {
  *width = map_ ? std::clamp(map_->width * 2, 64, 2048) : 0;
  *height = map_ ? std::clamp(map_->height * 2, 64, 2048) : 0;
}

bool Terrain::SnowShelterWanted() {
  if (!map_ || !heightTexture_ || (shelterTried_ && !shelterPass_)) return false;
  return !shelter_ || (mudMask && MudMaskReady()) != shelterMud_;
}

// [snowhitch] The shelter's pass, made the first time it is wanted (SnowShelter, or ahead: PrepareSnow). False: it cannot be.
bool Terrain::ShelterPass() {
  if (shelterPass_) return true;
  if (shelterTried_) return false;
  shelterTried_ = true;
  const std::string source = std::string(kViewShaderBlock) + kSnowShelter;
  gfx::ComputeDesc cd;
  cd.name = "terrain: the snow's shelter";
  cd.source = source;
  std::string error;
  shelterPass_ = device_->CreateCompute(cd, &error);
  if (!shelterPass_) fprintf(stderr, "render: the snow's shelter cannot be made: %s\n", error.c_str());
  return static_cast<bool>(shelterPass_);
}

// [snow mask] The map's drift mask, read the first time the shelter is made with it ([snowhitch] or ahead: PrepareSnow).
void Terrain::ReadSnowMask() {
  if (snowMaskTried_ || snowMaskFile_.empty()) return;
  snowMaskTried_ = true;
  snowMask_ = textures_->Get(snowMaskFile_);
  if (!snowMask_) fprintf(stderr, "render: the snow's drift mask cannot be read (%s): the shelter is made without it\n", snowMaskFile_.c_str());
}

void Terrain::PrepareSnow() {
  if (!map_ || !snowGround) return;
  // the snow's materials: with the wet twins where the wet ground wants them and has not read them yet (Draw's first snow)
  const bool twinsWanted = rainGround && richGround;
  if (!snowTried_ && !snowFiles_[0][0].empty()) {
    if (twinsWanted && !wetTried_) {
      snowTried_ = wetTried_ = true;
      ReadExtras(true, true);
    } else {
      SnowReady();
    }
  }
  // the pipelines the snow is drawn with: dry, and wet where the map has twins (Draw's `kind`), each with its matt variant
  const bool twins = twinsWanted && WetReady();
  for (int wet = 0; wet <= (twins ? 1 : 0); ++wet)
    if (SnowPipeline(wet) && (mattGrazing || lean)) Ahead(snowPipeline_[wet], mattGrazing);
  if (heightTexture_ && ShelterPass()) ReadSnowMask();
  if (heightTexture_ && snowBake > 0) HollowPass();  // [snowbake] (made ahead too: no hitch at the first snow)
}

bool Terrain::SnowShelter(gfx::Texture props) {
  if (!map_ || !heightTexture_) return false;
  const bool withMud = mudMask && MudMaskReady();
  if (shelter_ && withMud == shelterMud_) return true;
  if (!ShelterPass()) return false;  // [snowhitch] (made ahead where the weather can snow: PrepareSnow)
  if (shelter_) device_->Destroy(shelter_);
  gfx::TargetDesc td;
  td.storage = true;
  SnowShelterSize(&td.width, &td.height);
  td.format = gfx::Format::RGBA16F;  // (half floats: the drifts' slopes are read from it, which eight bits would show as steps)
  shelter_ = device_->CreateTarget(td);
  if (!shelter_) return false;
  ShelterConstants c = {};
  c.mapSize[0] = static_cast<float>(map_->width);
  c.mapSize[1] = static_cast<float>(map_->height);
  c.mapSize[2] = 1.0f / static_cast<float>(map_->width);
  c.mapSize[3] = 1.0f / static_cast<float>(map_->height);
  c.params[0] = 65535.0f * map_->heightScale;
  c.params[1] = withMud ? 1.0f : 0.0f;
  c.params[3] = props ? 1.0f : 0.0f;
  const float wind = std::sqrt(snowWind[0] * snowWind[0] + snowWind[1] * snowWind[1]);
  c.wind[0] = wind > 0 ? snowWind[0] / wind : 1.0f;
  c.wind[1] = wind > 0 ? snowWind[1] / wind : 0.0f;
  ReadSnowMask();  // [snow mask] the map's drift mask, read the first time the shelter is made with it ([snowhitch] or ahead)
  const bool withMask = snowMask_ && snowMaskStrength > 0;
  c.wind[2] = withMask ? snowMaskStrength : 0.0f;
  device_->SetPipeline(shelterPass_);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(0, heightTexture_);
  device_->SetTexture(4, withMud ? mudMask_ : textures_->Black());
  device_->SetTexture(5, props ? props : textures_->Black());
  if (withMask) device_->SetTexture(6, snowMask_);  // [snow mask]
  device_->SetStorage(0, shelter_);
  device_->Dispatch(static_cast<uint32_t>((td.width + 7) / 8), static_cast<uint32_t>((td.height + 7) / 8), 1);
  device_->SetStorage(0, {});
  device_->SetTexture(0, {});
  device_->SetTexture(4, {});
  device_->SetTexture(5, {});
  if (withMask) device_->SetTexture(6, {});  // [snow mask]
  shelterMud_ = withMud;
  printf("render: the snow's shelter made (%dx%d%s%s%s)\n", td.width, td.height, props ? ", with the props" : "", withMud ? ", the mud mask's copy" : "",
         withMask ? ", the painted drift mask" : "");
  return true;
}

// [ground mud] [rain ground] The ground's pipeline with the mask's mud (GROUND_MORE) and, `wet` 1, the wet twins too
// (GROUND_WET); the relief close by in both, as in the parallax pipeline. Each made the first time it is asked for. False:
// it cannot be made (the ground is drawn as without them).
bool Terrain::MorePipeline(int wet) {
  if (morePipeline_[wet] || moreTried_[wet]) return static_cast<bool>(morePipeline_[wet]);
  moreTried_[wet] = true;
  const std::string source = GroundSource(astraMap, V123Look(*this), groundLook, true, true, wet == 1);
  gfx::PipelineDesc pd;
  pd.name = wet ? "terrain, mud and wet" : "terrain, mud";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  std::string error;
  morePipeline_[wet] = device_->CreatePipeline(pd, &error);
  if (!morePipeline_[wet]) {
    fprintf(stderr, "render: the ground's %s cannot be drawn: %s\n", wet ? "mud and wet twins" : "mud", error.c_str());
    return false;
  }
  return true;
}

gfx::Pipeline Terrain::LeanVariant(gfx::Pipeline of, bool matt) {  // [lean] (as MattVariant, of the full pipeline `of`)
  const int k = !of ? -1 : of.id == pipeline_.id ? 0 : of.id == parallaxPipeline_.id ? 1 : of.id == morePipeline_[0].id ? 2 : of.id == morePipeline_[1].id ? 3
              : of.id == snowPipeline_[0].id ? 4 : of.id == snowPipeline_[1].id ? 5 : -1;
  const int m = matt ? 1 : 0;
  if (k >= 0 && !leanTried_[m][k]) {
    leanTried_[m][k] = true;
    gfx::PipelineDesc pd;
    static const char* const kNames[6] = {"terrain, lean", "terrain, relief, lean", "terrain, more, lean", "terrain, more, relief, lean",
                                          "terrain, snow, lean", "terrain, snow, relief, lean"};
    pd.name = kNames[k];
    const std::string source = WithHeldOff(GroundSource(astraMap, V123Look(*this), groundLook, k != 0, k >= 2, k == 3 || k == 5, k >= 4, matt));
    pd.vertexSource = pd.pixelSource = source;
    pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
    pd.stride = 8;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    std::string error;
    leanPipeline_[m][k] = device_->CreatePipeline(pd, &error);
    if (!leanPipeline_[m][k]) fprintf(stderr, "render: the ground's lean shader cannot be made: %s\n", error.c_str());
  }
  return k >= 0 ? leanPipeline_[m][k] : gfx::Pipeline{};
}

gfx::Pipeline Terrain::GroundPipeline(gfx::Pipeline of, bool matt, bool leanNow) {
  auto good = [&](gfx::Pipeline p) { return p && device_->PipelineReady(p) && device_->PipelineMade(p); };
  const int m = matt ? 1 : 0;
  // (the full ones without matt are always there; of the others, which are, by what has been asked for)
  int k = 0;
  const gfx::Pipeline all[6] = {pipeline_, parallaxPipeline_, morePipeline_[0], morePipeline_[1], snowPipeline_[0], snowPipeline_[1]};
  while (k < 6 && all[k].id != of.id) ++k;
  if (k == 6) return of;
  const gfx::Pipeline full = matt ? mattPipeline_[k] : of, thin = leanPipeline_[m][k];
  const gfx::Pipeline other = leanNow ? full : thin;
  const bool beside = leanShown_ == (leanNow ? 0 : 1) && good(other);  // (a switch in a game, with something to draw with meanwhile)
  if (beside) device_->BeginBackgroundPipelines();
  gfx::Pipeline want = leanNow ? LeanVariant(of, matt) : matt ? MattVariant(of) : of;
  if (beside) device_->EndBackgroundPipelines();
  // (the full shader never stands in for a lean one but where it was what was drawn before, by this pipeline or another of the ground's: on the chips the lean ones are for, one full
  // picture can take longer than the system lets the card be busy. The picture waits for the lean one instead.)
  const bool first = leanNow && leanShown_ != 0;
  if (want && !first && !device_->PipelineReady(want) && good(other)) return other;
  if (!want || (device_->PipelineReady(want) && !device_->PipelineMade(want))) return matt ? MattVariant(of) : of;
  if (leanNow && leanShown_ != 1) printf("render: the ground is drawn by its lean shaders (what the settings have off is left out of them)\n");
  leanShown_ = leanNow ? 1 : 0;
  return want;
}

// [leftover] The ground's pipeline `of`'s variant with dry ground matt at grazing light (GROUND_MATT; mattGrazing), made the
// first time it is wanted; `of` itself where it is none of the ground's or its variant cannot be made.
gfx::Pipeline Terrain::MattVariant(gfx::Pipeline of) {
  const int k = !of ? -1 : of.id == pipeline_.id ? 0 : of.id == parallaxPipeline_.id ? 1 : of.id == morePipeline_[0].id ? 2 : of.id == morePipeline_[1].id ? 3
              : of.id == snowPipeline_[0].id ? 4 : of.id == snowPipeline_[1].id ? 5 : -1;
  if (k < 0) return of;
  if (!mattTried_[k]) {
    mattTried_[k] = true;
    const std::string source = GroundSource(astraMap, V123Look(*this), groundLook, k != 0, k >= 2, k == 3 || k == 5, k >= 4, true);
    gfx::PipelineDesc pd;
    pd.name = "terrain, matt at grazing light";
    pd.vertexSource = pd.pixelSource = source;
    pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
    pd.stride = 8;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    std::string error;
    mattPipeline_[k] = device_->CreatePipeline(pd, &error);
    if (!mattPipeline_[k]) fprintf(stderr, "render: the ground cannot be drawn matt at grazing light: %s\n", error.c_str());
  }
  return mattPipeline_[k] ? mattPipeline_[k] : of;
}

void Terrain::Draw(const View& view, bool shadowPass, bool beyondToo) {
  if (!shadowPass) drawnPatches = drawnTriangles = 0;
  if (!map_ || levels_.empty()) return;

  // level k is used up to the distance where its quads (2^k cells) shrink to quadPixels on screen
  const float base = static_cast<float>(view.height) / (2 * std::tan(view.fovY * 0.5f) * std::max(1.0f, quadPixels * RidgeShareNow()));
  const int top = static_cast<int>(levels_.size()) - 1;
  ranges_.resize(levels_.size());
  for (int k = 0; k <= top; ++k) ranges_[static_cast<size_t>(k)] = k == top ? std::numeric_limits<float>::max() : base * static_cast<float>(1 << k);
  patches_.clear();
  patchMud_.clear();  // [ground mud]
  // [ground mud] the mask's mud (the modern look; its textures read the first time): each patch marked as it is chosen,
  // whether it may hold mud
  const bool modern = view.constants.look > 0.5f;
  const bool mudLaid = !shadowPass && modern && mudMask && MudMaskReady() && MudReady();
  markMud_ = mudLaid;
  const Level& T = levels_[static_cast<size_t>(top)];
  // the map, and (not into shadow maps) the eight copies of it round it that the ground beyond
  // its edge is made of
  const int round = beyondReach > 0 && beyondCopies && (!shadowPass || beyondToo) ? 1 : 0;
  for (tileZ_ = -round; tileZ_ <= round; ++tileZ_)
    for (tileX_ = -round; tileX_ <= round; ++tileX_)
      for (int iz = 0; iz < T.nz; ++iz)
        for (int ix = 0; ix < T.nx; ++ix) Select(view, top, ix, iz);
  tileX_ = tileZ_ = 0;
  markMud_ = false;
  if (patches_.empty()) return;

  const MapData& m = *map_;
  TerrainConstants c = {};
  c.mapSize[0] = static_cast<float>(m.width);
  c.mapSize[1] = static_cast<float>(m.height);
  c.mapSize[2] = 1.0f / static_cast<float>(m.width);
  c.mapSize[3] = 1.0f / static_cast<float>(m.height);
  c.params[0] = 65535.0f * m.heightScale;
  c.params[1] = shaderKind_ == 1 ? 1.0f : 0.0f;
  c.params[2] = shaderKind_ == 2 ? 1.0f : 0.0f;
  c.params[3] = beyondReach > 0 && beyondCopies ? 1.0f : 0.0f;
  c.specularColor[0] = m.lighting.specular.x;
  c.specularColor[1] = m.lighting.specular.y;
  c.specularColor[2] = m.lighting.specular.z;
  c.specularColor[3] = m.lighting.specular.w;
  for (int i = 0; i < 10; ++i) c.albedoTile[i][0] = albedoScale_[i] > 0 ? 1.0f / albedoScale_[i] : 0;
  for (int i = 0; i < 9; ++i) c.albedoTile[i][1] = richGround && material_[i] ? (softBlend_ ? 2.0f : 1.0f) : 0.0f;
  for (int i = 0; i < 9; ++i) c.normalTile[i][0] = normalScale_[i] > 0 ? 1.0f / normalScale_[i] : 0;
  for (int i = 0; i < 9; ++i) c.normalTile[i][1] = normalUp_[i] ? 1.0f : 0.0f;
  if (looksNow_ != LayerLooks{}) {  // [layerlooks]
    c.albedoTile[9][1] = 1;
    for (int i = 0; i < 9; ++i) c.normalTile[i][2] = looksNow_.layers[static_cast<size_t>(i)].roughness, c.normalTile[i][3] = looksNow_.layers[static_cast<size_t>(i)].relief;
  }
  c.tracks = tracksField;  // (deep tracks)
  // [m1ground] the map's look file's ground (ApplyGroundLook): its level in albedoTile[9].w (0 before, read by nothing);
  // from 2 the layers' repeats 1.12 times as many; every layer with its third map blended softly ([softblend])
  if (groundSpliced) {
    c.albedoTile[9][3] = static_cast<float>(groundLook.level);
    const float scale = groundLook.level >= 2 ? 1.12f : 1.0f;
    for (int k = 0; k < 9; ++k) {
      c.albedoTile[k][0] *= scale;
      c.normalTile[k][0] *= scale;
      if (c.albedoTile[k][1] > 0.5f) c.albedoTile[k][1] = 2;
    }
  }
  for (int i = 0; i < 10; ++i) {
    std::copy(groundKind_[i], groundKind_[i] + 4, c.kindA[i]);
    std::copy(groundKind_[i] + 4, groundKind_[i] + 6, c.kindB[i]);
  }
  // [mud ruts] deep tracks' mud, while deep tracks are drawn: its textures read the first time
  bool mud = false;
  if (!shadowPass && mudRuts && mudSize_ > 0 && tracksField.info[2] > 0.5f) mud = MudReady();
  // [rain ground] the wet twins, in the modern look while the ground is wet (read the first time they are wanted, wet or
  // not): all the ground by "terrain, mud and wet" (with the mask's mud, where there is any). [ground mud] The mask's mud
  // alone: the patches that may hold it by "terrain, mud", the rest of the ground as without it (`split`).
  // [snow ground] while snow lies, all the ground by "terrain, snow" (with the mask's mud; "terrain, snow and wet" while the
  // twins are drawn):
  // its shelter made beforehand (World::Render), the snow's materials read the first time (the twins with them, where both
  // are wanted then: the set made once)
  const bool snowing = !shadowPass && modern && snowGround && view.constants.weather[1] > 0;
  if (snowing && !snowTried_ && !snowFiles_[0][0].empty() && rainGround && richGround && !wetTried_) {
    snowTried_ = wetTried_ = true;
    ReadExtras(true, true);
  }
  const bool snowMade = snowing && !snowFiles_[0][0].empty() && SnowReady();
  const bool wetLaid = !shadowPass && modern && rainGround && richGround && WetReady() && view.constants.weather[0] > 0;
  const int kind = wetLaid ? 1 : 0;
  const bool snowLaid = snowing && shelter_ && SnowPipeline(kind);
  if (!shadowPass) snowLaidNow_ = snowLaid, snowMaterialsNow_ = false;  // [decalsnow]
  const bool more = snowLaid || ((mudLaid || wetLaid) && MorePipeline(kind));
  const bool split = more && !wetLaid && !snowLaid && patchMud_.size() == patches_.size();
  c.mudInfo[0] = mud ? 1.0f : 0.0f;
  c.mudInfo[1] = mud ? 1 / mudSize_ : more && mudLaid ? 1 / mudSizeAny_ : 0.0f;
  if (more) {
    c.more[0] = mudLaid ? 1.0f : 0.0f;
    c.more[1] = wetLaid ? 1.0f : 0.0f;
    for (int i = 0; i < 10; ++i) {
      const bool twin = wetLaid && i < 9 && wetSlice_[i][0] >= 0 && !looksNow_.layers[static_cast<size_t>(i)].Coloured();  // ([texedit] a recoloured layer: its twin has the old colours)
      for (int k = 0; k < 3; ++k) c.wetInfo[i][k] = twin ? static_cast<float>(wetSlice_[i][k]) : -1.0f;
      c.wetInfo[i][3] = twin ? wetSoak_[i] : 0.0f;
      c.wetTile[i][0] = twin && wetScale_[i] > 0 ? (groundSpliced && groundLook.level >= 2 ? 1.12f : 1.0f) / wetScale_[i] : 0.0f;  // [m1ground]
    }
  }
  if (snowLaid) {  // [snow ground]
    const bool materials = snowMade && materials_ && wetNormals_;
    snowMaterialsNow_ = materials;  // [decalsnow]
    const float size = SnowSize(0);
    c.snowInfo[0] = materials ? 1.0f : 0.0f;
    c.snowInfo[1] = 1 / size;
    // (its relief as a layer's: LayerDepth's rule for a scan of its real size)
    const float perMetre = size / (snowMetres_[0] > 0 ? snowMetres_[0] : 2.5f);
    c.snowInfo[2] = materials && parallax ? std::min({0.03f * perMetre, 0.02f * size, 0.25f}) * parallaxDepth : 0.0f;
    c.snowInfo[3] = 1;
    // [snowbake] (read from the bake only while it holds this reach and these heights: else per pixel, as without it)
    c.snowBake[0] = snowBake > 0 && hollow_ && !hollowStale_ && hollowReach_ == view.constants.snowShadeMore[2] ? 1.0f : 0.0f;
    for (int k = 0; k < 3; ++k)
      for (int j = 0; j < 4; ++j) c.snowSlice[k][j] = j == 3 ? 1 / SnowSize(k) : materials ? static_cast<float>(snowSlice_[k][j]) : -1.0f;
    // [snowthin] (the cover's repeat: the thin material's real size by the layers' world units a metre, as SnowSize)
    c.snowSlice[3][0] = materials && thinSlice_ >= 0 ? static_cast<float>(thinSlice_) : -1.0f;
    c.snowSlice[3][1] = c.snowSlice[3][2] = -1;
    c.snowSlice[3][3] = 1 / (SnowSize(0) * (thinMetres_ > 0 && snowMetres_[0] > 0 ? thinMetres_ / snowMetres_[0] : 1.0f));
    const float wind = std::sqrt(snowWind[0] * snowWind[0] + snowWind[1] * snowWind[1]);
    c.snowWind[0] = wind > 0 ? snowWind[0] / wind : 0.0f;
    c.snowWind[1] = wind > 0 ? snowWind[1] / wind : 0.0f;
    static const int debug = [] {
      const char* v = std::getenv("MOHO64_DEBUG_SNOW");
      return v ? std::atoi(v) : 0;
    }();
    c.snowWind[2] = static_cast<float>(debug);
    c.snowWind[3] = std::clamp(snowHold, 0.0f, 1.0f);  // [snowhold]
    std::copy(snowTune, snowTune + 4, c.snowTune);
    // [snowsur] (kept for what lays snow as the ground does beside it: BindSnow)
    std::copy(c.snowInfo, c.snowInfo + 4, snowLast_.info);
    std::memcpy(snowLast_.slice, c.snowSlice, sizeof snowLast_.slice);
    std::copy(c.snowWind, c.snowWind + 4, snowLast_.wind);
    std::copy(c.snowTune, c.snowTune + 4, snowLast_.tune);
  }

  for (int k = 0; k <= top && k < 12; ++k) {
    if (k == top) {
      c.morph[k][0] = 1e30f;
      c.morph[k][1] = 0;
    } else {
      const float end = ranges_[static_cast<size_t>(k)] * 0.98f, start = ranges_[static_cast<size_t>(k)] * 0.7f;
      c.morph[k][0] = start;
      c.morph[k][1] = 1.0f / (end - start);
    }
  }

  // [parallax] the ground's relief close by: by its own pipeline (made the first time), each remastered layer's depth
  // ([ground mud] [rain ground] or in the GROUND_MORE pipelines, which have it too)
  const bool relief = parallax && !shadowPass && materials_ && richGround && ((more && !split) || ParallaxPipeline());
  if (relief) {
    for (int i = 0; i < 9; ++i) c.albedoTile[i][2] = material_[i] ? LayerDepth(i) : 0.0f;
    c.parallax[0] = parallaxSteep ? 2.0f : 1.0f;  // [reliefsteep]
    c.parallax[1] = parallaxReach;
    c.parallax[2] = 1 / std::max(0.5f * parallaxReach, 1.0f);
    c.parallax[3] = parallaxShadows;
  }

  const bool moreAll = more && !split;  // [ground mud] [rain ground] (all the ground by a GROUND_MORE pipeline)
  // [leftover] (dry ground matt at grazing light: the variant of whichever is drawn with; without it as before)
  const bool matt = !shadowPass && modern && mattGrazing;
  const gfx::Pipeline drawWith = shadowPass ? shadowPipeline_ : moreAll ? (snowLaid ? snowPipeline_[kind] : morePipeline_[kind]) : relief ? parallaxPipeline_ : pipeline_;
  const bool leanNow = lean && !shadowPass && HeldOff(view.constants);  // [lean]
  device_->SetPipeline(shadowPass ? drawWith : GroundPipeline(drawWith, matt, leanNow));
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(0, heightTexture_);
  if (!shadowPass) {
    device_->SetTexture(1, normalMap_);
    device_->SetTexture(2, maskLow_);
    device_->SetTexture(3, maskHigh_);
    if (moreAll) {  // [ground mud] [rain ground] (GROUND_MORE: the mask and the twins' normals where the water's map and ramp are)
      device_->SetTexture(4, snowLaid ? shelter_ : mudLaid ? mudMask_ : textures_->Black());  // ([snow ground] the shelter: the mask's copy in it)
      if (snowLaid) device_->SetTexture(46, c.snowBake[0] > 0 ? hollow_ : textures_->Black());  // [snowbake] (t46: gfx.h kTextureSlots)
      device_->SetTexture(5, wetNormals_ ? wetNormals_ : materials_ ? materials_ : textures_->Black());
    } else {
      device_->SetTexture(4, waterMap_);
      device_->SetTexture(5, waterRamp_);
    }
    for (int i = 0; i < 10; ++i) device_->SetTexture(6 + i, albedo_[i]);
    for (int i = 0; i < 9; ++i) device_->SetTexture(16 + i, normal_[i]);
    if (materials_) device_->SetTexture(25, materials_);
    device_->SetTexture(26, tracksMap ? tracksMap : textures_->Black());
    if (mud || (more && mudLaid))
      for (int k = 0; k < 3; ++k) device_->SetTexture(kMudSlot + k, mud_[k]);  // [mud ruts] ([ground mud] the mask's mud too)
    if constexpr (kAstraLandSlot >= 0) {  // [setonsv123] her land masks (every pipeline of this world has her blocks)
      if (V123Look(*this)) {
        device_->SetTexture(kAstraLandSlot, astraSetons->landA);
        device_->SetTexture(kAstraLandSlot + 1, astraSetons->landB);
      }
    }
    if (sunMaskRows) device_->SetShaderBuffer(sunMaskRows, 0);  // [shadowmask] (lighting.h, SUN_MASK_BUFFER)
  }
  device_->SetVertexBuffer(gridVertices_);
  device_->SetIndexBuffer(gridIndices_);
  const size_t count = patches_.size();
  if (!split) {
    // the shader's array is always handed over whole, so the list is padded to full batches
    patches_.resize((count + kMaxPatches - 1) / kMaxPatches * kMaxPatches, Patch{});
    for (size_t at = 0; at < count; at += kMaxPatches) {
      const uint32_t n = static_cast<uint32_t>(std::min<size_t>(kMaxPatches, count - at));
      device_->SetConstants(2, patches_.data() + at, kMaxPatches * static_cast<uint32_t>(sizeof(Patch)));
      device_->DrawIndexed(gridIndexCount_, 0, 0, n);
    }
  } else {
    // [ground mud] the patches far from the mud first, as without it; then those that may hold it, by the mud's pipeline
    // (the list padded so that a batch handed over whole from any place in it stays within it)
    std::vector<Patch> order;
    order.reserve(count + kMaxPatches);
    for (size_t i = 0; i < count; ++i)
      if (!patchMud_[i]) order.push_back(patches_[i]);
    const size_t far = order.size();
    for (size_t i = 0; i < count; ++i)
      if (patchMud_[i]) order.push_back(patches_[i]);
    order.resize(count + kMaxPatches, Patch{});
    patches_.swap(order);
    auto draw = [&](size_t from, size_t to) {
      for (size_t at = from; at < to; at += kMaxPatches) {
        const uint32_t n = static_cast<uint32_t>(std::min<size_t>(kMaxPatches, to - at));
        device_->SetConstants(2, patches_.data() + at, kMaxPatches * static_cast<uint32_t>(sizeof(Patch)));
        device_->DrawIndexed(gridIndexCount_, 0, 0, n);
      }
    };
    draw(0, far);
    if (far < count) {
      device_->SetPipeline(GroundPipeline(morePipeline_[0], matt, leanNow));  // [leftover] (matt)
      device_->SetTexture(4, mudMask_);
      device_->SetTexture(5, textures_->Black());
      draw(far, count);
    }
  }
  if (shadowPass) return;
  drawnPatches = static_cast<int>(count);
  drawnTriangles = drawnPatches * kPatchQuads * kPatchQuads * 2;
}

}  // namespace render
