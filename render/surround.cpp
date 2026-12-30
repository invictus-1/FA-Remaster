#include "surround.h"

#include "hitch_log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "beyond_land.h"
#include "dds.h"
#include "held_off.h"           // [lean]
#include "json.h"
#include "lighting.h"
#include "png.h"
#include "setons_astra_ground.h"  // [setonsastra]
#include "setons_astra_look.h"    // [setonsv123]
#include "terrain.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// The surround's ground: placed by its points, its slopes and shadows from its heights (a texture, the map's own
// inside the map's square), coloured from the map's ground, lit as the ground is, dimmed and lost with the distance as
// all that lies beyond the edge.
// [surmatt] The detail look's shaders take lighting.h's GROUND_MATT as the map's ground does (its two statics set in the
// pixel shader, below).
// [bedband] Past the map's edge the sea's floor dims over the water's own wide band (the view's beyondMore.x; lighting.h's BEYOND_BAND), the
// land over its short one: seen through shallow water the floor's dimming over 12 units was a straight line in the sea, a square round the
// whole map from far up (terrain's request 14, 2026-12-24: the 40 km map; Chris: faint dimming, never a line). Over the first two units under
// the water the one goes over into the other.
const char kBedBand[] = "static float bedBand = 0;\n#define BEYOND_BAND (bedBand > 0 ? bedBand : beyondLand.y)\n";
const char kSurMatt[] = "#define GROUND_MATT 1\nstatic float groundGraze = 0;\nstatic float groundDry = 1;\n";
const char kShader[] = R"hlsl(
cbuffer Surround : register(b1) {
  float4 surGrid;     // x, y the first sample's place (world x, z); z samples per world unit; w 1 / the samples across
  float4 surLevels;   // x the world units of a height's 1; y the water's level; z the highest ground; w from where the ground counts as high
  float4 surLook;     // x the shadows' softness; y 1 = the map's colours were gathered (palette); z over how far outside the
                      // edge the map's own colours go over into these (0: not at all)
#ifdef SURROUND_DETAIL
  float4 surPictures; // x the masks' samples per world unit, y 1 / its samples across; z, w the forest's (z 0: none)
  float4 surKinds;    // which of the map's layers the masks' red, green, blue and alpha are the shares of
  float4 surMore;     // x the layer of what the four leave of 1; y the layer laid under the forest (-1: none); z how far from
                      // the eye the layers' normals are read; w 1 = the look with eight strata (the map's second mask counts)
  float4 surMap;      // x, y 1 / the map's size; z, w the map's size
  float4 surCanopy;   // rgb the far forest's canopy (as stored); w how much of it is drawn
  float4 surTrees;    // x, y from how far past the edge to how far the scenery's single trees thin out to none (y 0: none
                      // stand); z the map's specular (as the ground's roughness counts it); w [surshadow] how much of the
                      // sun's own shadow maps the ground takes (0: none)
  float4 surSight;    // x, y from how far from the eye to how far the scenery's trees are left out (y 0: none are)
  float4 surPictures2; // x the second masks' samples per world unit, y 1 / its samples across (x 0: none); z [edgehand] 1 = the
                      // map's own pictures are read on past the edge mirrored (the earlier hand-over), 0: held at the edge's;
                      // w over how far outside the edge the map's upper layer goes over into the surround's
  float4 surKinds2;   // which of the map's layers the second masks' red, green, blue and alpha are the shares of (-1: none)
  float4 surGrain;    // [surgrain] x how much of the map's own small character the ground is given (0: none, as at first); y
                      // its small relief's strength; z the layer that lies round the hard layers' feet (-1: none); w how much of it
  float4 albedoTile[10];  // as the ground's (terrain.cpp): x a layer's repeats per world unit; y 1 = it has its third map
  float4 normalTile[9];   // x its normal's repeats per world unit; y 1 = +y is up in its texture
  float4 upperOf[9];      // the map's upper layer where each layer shows, on the whole (rgb as stored, a its share)
#ifdef SURROUND_SNOW
  // [snowsur] (the lying snow's, as the ground's shader has them: terrain.cpp)
  float4 snowInfo;       // x 1 = the snow's materials are drawn; y the fresh one's repeats per world unit; w 1 = the shelter is read
  float4 snowSlice[4];   // fresh, drift, packed: x its albedo's layer of materialMaps, y its third map's, z its normal's of
                         // wetNormalMaps (-1: none), w its repeats per world unit; 4th: the thin snow's cover (x its layer, w its repeats)
  float4 snowWind;       // xy the way the wind blows; w how much more the steep and the exposed hold
  float4 snowTune;       // x how much the shelter cuts the sky's light, y the trees' crowns, z the drifts' relief, w the drifts
#endif
#endif
};
Texture2D<float> surHeights : register(t0);  // its heights, the north row first, with smaller levels
#ifdef SURROUND_DETAIL
// (the detail look: the map's layers where the ground's own shader has them, Terrain::BindLayers; t26 and up are the
// lighting's)
Texture2D surMasks : register(t1);           // which layer lies where: four layers' shares (surKinds), the rest a fifth's
Texture2D maskLow : register(t2);            // the map's own masks (read on past its edge, mirrored)
Texture2D maskHigh : register(t3);
Texture2D<float> surForest : register(t4);   // 1 closed forest
Texture2D surMasks2 : register(t5);          // more layers' shares (surKinds2), where the surround brings them
#ifdef SURROUND_SNOW
// [snowsur] (t0 to t25 are taken and t26 to t40 the lighting's: the two slots of the ground's mud, free in this pass;
// Surround::Draw lets go of them again)
Texture2DArray wetNormalMaps : register(t41);  // the snow's normals and the thin snow's cover (Terrain::BindSnow)
Texture2D snowShelter : register(t42);         // the snow's shelter over the map: g the sky seen, b the crowns, a how it lies
#endif
Texture2D albedoMaps[10] : register(t6);
Texture2D normalMaps[9] : register(t16);
Texture2DArray materialMaps : register(t25);  // per layer: r creases' shading, g roughness, b height
// [softblend] (as the ground's, terrain.cpp)
float SoftShare(float height, float mean, float mask) { return saturate(mask + (height - mean) * 12 * mask * (1 - mask)); }
#else
Texture2D palette : register(t1);            // 4 x 1: the map's ground low by the water, level, high, steep (as stored)
Texture2D mapColours : register(t2);         // Terrain::GroundColours: over the map at half its size, as stored
#endif

struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float lit : TEXCOORD1;  // the sun's light (1) or a hill's shadow (0)
};

float SurHeight(float2 xz, float level) {
  return surHeights.SampleLevel(samplerLinearClamp, ((xz - surGrid.xy) * surGrid.z + 0.5) * surGrid.w, level) * surLevels.x;
}

// The sun's light at a point: steps toward the sun, each farther than the one before, the ground's height there
// against the line's; how near the line comes to the ground for its distance softens the shadow's edge.
float SurShadow(float3 p) {
  float3 L = sunDirection;
  if (L.y < 0.02) return 1;  // (the sun at the horizon or under it: its light is gone anyway)
  p.y += 0.8;
  float lit = 1, t = 3;
  [loop] for (int k = 0; k < 22; ++k) {
    float3 q = p + L * t;
    if (q.y > surLevels.z) break;  // (above the highest ground: nothing farther off is in the way)
    lit = min(lit, (q.y - SurHeight(q.xz, 0)) / (t * surLook.x));
    if (lit <= 0) break;
    t *= 1.3;
  }
  return smoothstep(0, 1, saturate(lit));
}

VOut VS(float3 position : POSITION) {
  VOut o;
  o.world = position;
  o.position = mul(viewProj, float4(position, 1));
  o.lit = SurShadow(position);
  return o;
}

#ifdef SURROUND_DETAIL
// A layer's normal map as read (terrain.cpp, LayerNormal): a two-channel one gets z from x and y; `up`: +y toward the top
// of its texture, turned to the stock layers' way.
float4 LayerNormal(float4 raw, float up) {
  float4 n = raw * 2 - 1;
  if (raw.b < 0.002) n.z = sqrt(saturate(1 - dot(n.xy, n.xy)));
  if (up > 0.5) n.y = -n.y;
  return n;
}

#ifdef SURROUND_SNOW
// [snowsur] The "fresh" snow material's three maps at a place, as the ground reads them (terrain.cpp, SnowRead with k 0):
// read twice and joined so that its repeats do not show (at its own size, and a third larger, turned), by patches of a
// slow noise whose edges go by the snow's own height; `joined` 0..1: how much of the second reading there is (1 near the
// eye and at the map's edge, where it is the ground's own reading; 0 far off: one reading), `shapes`: its normal read too.
void SurSnowRead(float2 xz, float2 stepX, float2 stepY, float joined, bool shapes, out float3 albedo, out float3 arh, out float2 n, out float lod) {
  float s = snowSlice[0].w;
  float3 slice = snowSlice[0].xyz;
  const float2x2 turn = float2x2(0.8253, -0.5646, 0.5646, 0.8253);  // (34 degrees)
  float b = joined > 0 ? saturate((CloudNoise(float3(xz * (s * 0.35), 4.2)) - 0.5) * 3 + 0.5) * joined : 0;
  float3 albedoA = 0, arhA = 0, albedoB = 0, arhB = 0;
  float2 nA = 0, nB = 0;
  [branch] if (b < 0.95) {
    float2 uv = xz * s, gx = stepX * s, gy = stepY * s;
    albedoA = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.x), gx, gy).rgb;
    arhA = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.y), gx, gy).rgb;
    [branch] if (shapes) nA = LayerNormal(wetNormalMaps.SampleGrad(samplerAniso, float3(uv, slice.z), gx, gy), 1).xy;
  }
  [branch] if (b > 0.05) {
    float2 uv = mul(turn, xz) * (s * 0.77) + float2(0.37, 0.71), gx = mul(turn, stepX) * (s * 0.77), gy = mul(turn, stepY) * (s * 0.77);
    albedoB = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.x), gx, gy).rgb;
    arhB = materialMaps.SampleGrad(samplerAniso, float3(uv, slice.y), gx, gy).rgb;
    [branch] if (shapes) nB = mul(LayerNormal(wetNormalMaps.SampleGrad(samplerAniso, float3(uv, slice.z), gx, gy), 1).xy, turn);
  }
  float ha = arhA.b + (1 - b) * 1.5, hb = arhB.b + b * 1.5, top = max(ha, hb) - 0.3;
  float wa = max(ha - top, 0), wb = max(hb - top, 0), t = wb / max(wa + wb, 1e-4);
  albedo = lerp(albedoA, albedoB, t);
  arh = lerp(arhA, arhB, t);
  n = lerp(nA, nB, t);
  uint w, h, layers, levels;
  materialMaps.GetDimensions(0, w, h, layers, levels);
  lod = log2(max(max(length(stepX), length(stepY)) * s * float(w), 1));
}
// A normal of the snow's (`n`, the layers' way) put on the surface it lies on (terrain.cpp, SnowOn).
float3 SurSnowOn(float2 n, float3 under) {
  float3 detail = float3(n.x, sqrt(saturate(1 - dot(n, n))), n.y);
  float3 h = normalize(under + float3(0, 1, 0));
  float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
  float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
  return normalize(float3(dot(detail, axisX), dot(detail, SlopeUp(under)), dot(detail, axisZ)));
}
#endif

// The detail look: the map's own layers, laid by the surround's masks as the ground's shader lays the map's (terrain.cpp,
// Ground: the same pictures at the same repeats, so that a layer's picture runs on over the edge), the map's own masks
// by the edge.
float4 PS(VOut i) : SV_Target {
  float2 xz = i.world.xz;
  // its slope: from the heights about the pixel, as far apart as the pixel is wide (not finer than the samples)
  float2 across = fwidth(xz);
  float pixel = max(across.x, across.y);
  float wide = clamp(pixel, 1 / surGrid.z, 64 / surGrid.z);
  float level = log2(wide * surGrid.z);
  float3 base = normalize(float3(SurHeight(xz - float2(wide, 0), level) - SurHeight(xz + float2(wide, 0), level), 2 * wide,
                                 SurHeight(xz - float2(0, wide), level) - SurHeight(xz + float2(0, wide), level)));
  float outside = OutsideMap(i.world);
  // (1 at the map's edge: the map's own ground; how far out it goes over into the surround's is uneven along the edge,
  // four tenths of the way to all of it, so that the hand-over is no band parallel to the edge)
  float own = surLook.z > 0 ? 1 - smoothstep(0, surLook.z * (0.4 + 0.6 * CloudNoise(float3(xz * 0.045, 9.1))), outside) : 0;
  // [edgehand] (the same for what changes slowly from place to place, over a longer way: the upper layer's colour and the
  // snow's shelter; and where the map's own pictures are read for a place past the edge: held at the edge's own values,
  // or, the earlier hand-over, laid out again mirrored, which showed from above as a pattern doubled about the edge)
  float ownWide = surLook.w > 0 ? 1 - smoothstep(0, surLook.w * (0.4 + 0.6 * CloudNoise(float3(xz * 0.045, 9.1))), outside) : 0;
  float ownUpper = surPictures2.w > 0 ? 1 - smoothstep(0, surPictures2.w * (0.4 + 0.6 * CloudNoise(float3(xz * 0.045, 9.1))), outside) : 0;
  float2 edgeUv = MirrorUv(xz * surMap.xy);
  [branch] if (surPictures2.z < 0.5) {
    // (held at the edge: the edge's nearest place, wandering along the edge with the way out, so that what the edge holds
    // is not drawn straight out as a comb's teeth)
    float2 held = clamp(xz, 0, surMap.zw);
    float2 off = xz - held;
    held += float2(-off.y, off.x) * ((CloudNoise(float3(xz * 0.13, 2.7)) - 0.5) * 1.8);
    edgeUv = saturate(held * surMap.xy);
  }
  // (the layers read with the place's own steps, as the ground's: a layer is skipped where it is not there at all)
  float2 stepX = ddx(xz) * exp2(temporal.x), stepY = ddy(xz) * exp2(temporal.x);
  [branch] if (temporal.y > 0) {  // [faraniso] (as the map's own ground, terrain.cpp: no line at the edge)
    float sx = dot(stepX, stepX), sy = dot(stepY, stepY), most = temporal.y * temporal.y;
    if (sx > sy * most) stepY *= sqrt(sx / (most * max(sy, 1e-20)));
    else if (sy > sx * most) stepX *= sqrt(sy / (most * max(sx, 1e-20)));
  }
  float away = distance(i.world, cameraPosition);
  float fine = max(1 - smoothstep(0.6, 1.0, away / surMore.z), own);  // (the layers' normals: near the eye, and at the edge)
  float2 place = xz - surGrid.xy;
  // [surgrain] The map's own ground has masks of four texels a world unit and a normal map as fine: from above its
  // layers meet in ragged, grainy borders, soil lies round the feet of its rock, and its small relief shades it. The
  // surround's masks are a sample every two units and its heights as coarse: read as they are its layers lay in large
  // smooth-rimmed patches on unshaded ground, and the two characters met on the edge's line. So, where a pixel is small
  // enough to show it (`grain`: the fine part while a pixel is under a world unit or so, `coarse`: the part some six
  // units across while it is under about three; let go of beyond: the far look and its cost as they were): the masks
  // are read a little off their place (by a noise some six units across and one of a unit and a half), the layers'
  // shares are pushed up and down where they meet by a fine noise (`dither`), and a small relief is laid on the
  // ground (`micro`, below). Not by the edge's own band (the map's masks there are the map's).
  float grain = surGrain.x * saturate(1.6 - pixel * 1.1), coarse = surGrain.x * saturate(2.2 - pixel * 0.5);
  float2 placeM = place;
  float dither = 0.5, micro = 0, tone = 0, na = 0.5, nb = 0.5;
  [branch] if (coarse > 0) {
    float2 slow = float2(CloudNoise(float3(xz * 0.17, 11.3)), CloudNoise(float3(xz * 0.17, 17.9))) - 0.5;
    placeM += slow * (3.0 * coarse);
    tone = slow.x * coarse;
    dither = 0.5 + 0.3 * slow.y * coarse;
    [branch] if (grain > 0) {
      float a = CloudNoise(float3(xz * 0.62, 23.1)), b = CloudNoise(float3(xz * 2.1, 29.7));
      placeM += float2(a - 0.5, CloudNoise(float3(xz * 0.62, 41.3)) - 0.5) * grain;
      dither += (0.55 * (a - 0.5) + 0.3 * (b - 0.5)) * grain;
      micro = ((a - 0.5) * 0.26 + (b - 0.5) * 0.08) * grain;
      na = a;
      nb = b;
    }
  }
  // (read with the place's own steps: the noise's would blur it; with the grain off as at first, to the pixel)
  float4 m;
  [branch] if (surGrain.x > 0)
    m = surMasks.SampleGrad(samplerLinearClamp, (placeM * surPictures.x + 0.5) * surPictures.y, ddx(xz) * surPictures.x * surPictures.y,
                            ddy(xz) * surPictures.x * surPictures.y);
  else
    m = surMasks.Sample(samplerLinearClamp, (place * surPictures.x + 0.5) * surPictures.y);
  // (the forest's picture read a little off its place, by a slow noise: a wood's side that is a straight line in the
  // picture wanders by some eight world units)
  float forest = 0;
  if (surPictures.z > 0) {
    float2 off = (float2(CloudNoise(float3(xz * 0.035, 1.3)), CloudNoise(float3(xz * 0.035, 5.7))) - 0.5) * 16;
    forest = surForest.Sample(samplerLinearClamp, ((place + off) * surPictures.z + 0.5) * surPictures.w);
  }

  // each layer's share here: the masks' four (and the second masks' up to four more) and what they leave; under the
  // forest its floor, over the layers below it
  float share[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
  float taken = m.r + m.g + m.b + m.a;
  [branch] if (surPictures2.x > 0) {
    float4 m2 = surMasks2.SampleGrad(samplerLinearClamp, (placeM * surPictures2.x + 0.5) * surPictures2.y, ddx(xz) * surPictures2.x * surPictures2.y,
                                     ddy(xz) * surPictures2.x * surPictures2.y);
    if (surKinds2.x >= 0) { share[(int)surKinds2.x] += m2.r; taken += m2.r; }
    if (surKinds2.y >= 0) { share[(int)surKinds2.y] += m2.g; taken += m2.g; }
    if (surKinds2.z >= 0) { share[(int)surKinds2.z] += m2.b; taken += m2.b; }
    if (surKinds2.w >= 0) { share[(int)surKinds2.w] += m2.a; taken += m2.a; }
  }
  share[(int)surMore.x] += saturate(1 - taken);
  share[(int)surKinds.x] += m.r;
  share[(int)surKinds.y] += m.g;
  share[(int)surKinds.z] += m.b;
  share[(int)surKinds.w] += m.a;
  int floorLayer = (int)surMore.y;
  if (floorLayer > 0) {
    float f = smoothstep(0.2, 0.7, forest) * 0.92, under = 0;
    for (int k = 0; k < 9; ++k)
      if (k < floorLayer) {
        under += share[k];
        share[k] *= 1 - f;
      }
    share[floorLayer] += f * under;
  }
  // by the map's edge: the map's own shares there (its masks read on past the edge, mirrored; each stratum laid over
  // what is under it), going over into the surround's
  float4 rawLow = 0, rawHigh = 0;
  [branch] if (own > 0) {
    float2 uv = edgeUv;
    rawLow = maskLow.SampleGrad(samplerLinearClamp, uv, stepX * surMap.xy, stepY * surMap.xy);
    rawHigh = maskHigh.SampleGrad(samplerLinearClamp, uv, stepX * surMap.xy, stepY * surMap.xy) * surMore.w;
    float4 low = saturate(rawLow * 2 - 1), high = saturate(rawHigh * 2 - 1);
    [branch] if (groundLook.z > 1.5) {  // [layercut] (as the map's ground beside it: terrain.cpp, LayersHere)
      const float none = 1.02 / 255;
      low = lerp(low, saturate((low - none) / (1 - none)), step(0.5, float4(albedoTile[1].y, albedoTile[2].y, albedoTile[3].y, albedoTile[4].y)));
      high = lerp(high, saturate((high - none) / (1 - none)), step(0.5, float4(albedoTile[5].y, albedoTile[6].y, albedoTile[7].y, albedoTile[8].y)));
    }
    float laid[9] = {1, low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
    float left = 1;
    for (int k = 8; k >= 0; --k) {
      float s = laid[k] * left;
      left -= s;
      share[k] = lerp(share[k], s, own);
    }
  }
  // the shares as the ground's shader has them: how much of what lies under it each stratum covers (`c`), and the value
  // its normal is laid by (`raw`: the mask as stored, half and more where the stratum shows at all)
  float c[9], raw[9];
  float above = 0, most = 0;
  for (int j = 8; j >= 1; --j) {
    c[j] = saturate(share[j] / max(1 - above, 1e-4));
    above += share[j];
    // ([surgrain] where two layers meet, the upper one's cover pushed up and down by the fine noise: a ragged border)
    c[j] = saturate(c[j] + (dither - 0.5) * 2.4 * c[j] * (1 - c[j]) * (1 - own));
    raw[j] = c[j] > 0.002 ? 0.5 + 0.5 * c[j] : 0;
    most = max(most, c[j]);
  }
  c[0] = raw[0] = 1;
  // ([surgrain] soil round the feet of the rock and scree, as the map's own ground has it: where a hard layer's cover
  // begins, under where it will show. Not one even ring: where it begins wanders along the rim by the noise of a unit
  // and a half (here wide, there none), and its cover is partial by the fine noise, so that the height blend below lays
  // it as grainy soil among the grass; at first an even band, its outer side one contour of the masks: beaded)
  int rimLayer = (int)surGrain.z;
  if (rimLayer > 0 && grain > 0) {
    float hard = 0;
    for (int q = 1; q < 9; ++q)
      if (q > rimLayer && albedoTile[q].w > 0.5) hard = max(hard, c[q]);
    float wide = saturate(0.5 + 1.8 * (na - 0.5));
    float from = 0.01 + 0.3 * wide;
    float rim = smoothstep(from, from + 0.22, hard) * saturate(0.6 + 1.8 * (nb - 0.5) + 0.3 * (1 - wide)) * surGrain.w * grain * (1 - own);
    c[rimLayer] = max(c[rimLayer], rim);
    raw[rimLayer] = c[rimLayer] > 0.002 ? 0.5 + 0.5 * c[rimLayer] : 0;
    most = max(most, c[rimLayer]);
  }
  // ([surgrain] how far the layers here stand over one another, for the small relief below: from the covers as they are
  // here, smooth ramps, not after the height blend, whose steps a pixel wide sloped the relief per 2x2 quad: a dark,
  // stair-stepped line round every patch)
  float lift = albedoTile[0].z;
  for (int v = 1; v < 9; ++v) lift = lerp(lift, albedoTile[v].z, c[v]);
  [branch] if (own > 0) {
    float stored[9] = {1, rawLow.x, rawLow.y, rawLow.z, rawLow.w, rawHigh.x, rawHigh.y, rawHigh.z, rawHigh.w};
    // ([edgecracks] a remastered layer's small shapes by the share its colour is laid with, as the map's ground beside it has
    // them (terrain.cpp, [layernormals]): by the stored value, a half where there is none of it, the shapes of layers that are
    // not there lay along the map's border, a line of cracks on smooth grass some ten units wide)
    for (int j = 1; j < 9; ++j) raw[j] = lerp(raw[j], groundLook.z > 0.5 && albedoTile[j].y > 0.5 ? c[j] : stored[j], own);
  }
  bool bare = most < 0.995;  // (the lower layer shows at all: not where a stratum covers everything)

  // a layer with its third map does not fade evenly into what lies under it: its high places come through first, and
  // it brings its own roughness and crease shading (`matter`: creases, roughness, how much of the pixel is such a layer's)
  #define MATERIAL(n) materialMaps.SampleGrad(samplerAniso, float3(xz * albedoTile[n].x, n), stepX * albedoTile[n].x, stepY * albedoTile[n].x).rgb
  float3 matter = 0;
#ifdef SURROUND_SNOW
  // [snowsur] (the layers' height as they are laid, for the snow's edge: the hollows first, as the ground's)
  float groundHeight = 0.5;
  #define SNOW_BASE(m) groundHeight = m.b;
  #define SNOW_RICH(n, m) groundHeight = lerp(groundHeight, m.b, c[n]);
  #define SNOW_PLAIN(n) groundHeight = lerp(groundHeight, 0.5, c[n]);
#else
  #define SNOW_BASE(m)
  #define SNOW_RICH(n, m)
  #define SNOW_PLAIN(n)
#endif
  [branch] if (bare && albedoTile[0].y > 0.5) {
    float3 mm = MATERIAL(0);
    matter = float3(mm.r, mm.g, 1);
    SNOW_BASE(mm)
  }
  #define RICH(n) \
    [branch] if (albedoTile[n].y > 0.5 && raw[n] > 0.002) { \
      float3 mm = MATERIAL(n); \
      [branch] if (albedoTile[n].y > 1.5) { /* [softblend] */ \
        float mean = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, n), 16).b; \
        c[n] = SoftShare(mm.b, mean, c[n]); \
        raw[n] = SoftShare(mm.b, mean, raw[n]); \
      } else { \
        c[n] = saturate((mm.b + c[n] * 1.35 - 1) / 0.35); \
        raw[n] = saturate((mm.b + raw[n] * 1.35 - 1) / 0.35); \
      } \
      matter = lerp(matter, float3(mm.r, mm.g, 1), c[n]); \
      SNOW_RICH(n, mm) \
    } else { \
      matter = lerp(matter, 0, c[n]); \
      SNOW_PLAIN(n) \
    }
  RICH(1) RICH(2) RICH(3) RICH(4) RICH(5) RICH(6) RICH(7) RICH(8)
  #define ALBEDO(n) albedoMaps[n].SampleGrad(samplerAniso, xz * albedoTile[n].x, stepX * albedoTile[n].x, stepY * albedoTile[n].x)
  #define OVER(value, read, part) [branch] if ((part) > 0) value = lerp(value, read, part)
  float4 albedo = 0;
  [branch] if (bare) albedo = ALBEDO(0);
  OVER(albedo, ALBEDO(1), c[1]);
  OVER(albedo, ALBEDO(2), c[2]);
  OVER(albedo, ALBEDO(3), c[3]);
  OVER(albedo, ALBEDO(4), c[4]);
  OVER(albedo, ALBEDO(5), c[5]);
  OVER(albedo, ALBEDO(6), c[6]);
  OVER(albedo, ALBEDO(7), c[7]);
  OVER(albedo, ALBEDO(8), c[8]);
  // the upper layer: the map's one picture does not reach here; its mean where each of these layers shows on the map,
  // and by the edge the picture itself (mirrored)
  float4 upper = upperOf[0];
  for (int u = 1; u < 9; ++u) upper = lerp(upper, upperOf[u], c[u]);
  // ([surgrain] the map's upper layer is a painted picture: on one kind of ground it varies by about a tenth from place
  // to place, in patches some six to thirty units across; its mean alone left the surround's ground one flat tone)
  [branch] if (surGrain.x > 0) upper.rgb *= 1 + surGrain.x * (0.55 * (CloudNoise(float3(xz * 0.043, 31.1)) - 0.5) + 0.9 * tone);
  [branch] if (ownUpper > 0) {
    float2 inMap = edgeUv * surMap.zw;
    // ([edgehand] held at the edge: read the softer the farther out, so that what it holds at the edge is not drawn out
    // in streaks)
    float soft = surPictures2.z > 0.5 ? 1 : 1 + 1.5 * outside;
    upper = lerp(upper, albedoMaps[9].SampleGrad(samplerAniso, inMap * albedoTile[9].x, stepX * (albedoTile[9].x * soft), stepY * (albedoTile[9].x * soft)), ownUpper);
  }
  albedo.rgb = lerp(albedo.rgb, upper.rgb, upper.a);

  // the layers' normals, near the eye: laid by the masks as stored, then tilted from "straight up" to the ground's slope
  float3 N = base;
  [branch] if (fine > 0) {
    #define NORMAL(n) LayerNormal(normalMaps[n].SampleGrad(samplerAniso, xz * normalTile[n].x, stepX * normalTile[n].x, stepY * normalTile[n].x), normalTile[n].y)
    float4 n = float4(0, 0, 1, 0);
    [branch] if (bare) n = NORMAL(0);
    OVER(n, NORMAL(1), raw[1]);
    OVER(n, NORMAL(2), raw[2]);
    OVER(n, NORMAL(3), raw[3]);
    OVER(n, NORMAL(4), raw[4]);
    OVER(n, NORMAL(5), raw[5]);
    OVER(n, NORMAL(6), raw[6]);
    OVER(n, NORMAL(7), raw[7]);
    OVER(n, NORMAL(8), raw[8]);
    n.xyz = normalize(n.xyz);
    float3 detail = float3(n.x, sqrt(saturate(1 - dot(n.xy, n.xy))), n.y);
    float3 h = normalize(base + float3(0, 1, 0));
    float3 axisX = float3(1 - 2 * h.x * h.x, 2 * h.x * h.y, -2 * h.x * h.z);
    float3 axisZ = float3(-2 * h.z * h.x, 2 * h.z * h.y, 1 - 2 * h.z * h.z);
    N = normalize(lerp(base, float3(dot(detail, axisX), dot(detail, SlopeUp(base)), dot(detail, axisZ)), fine));
  }
  // [surgrain] the small relief: the fine noise's ups and downs and the layers' own standing over one another where they
  // meet (rock and scree up, soil down: Terrain::LayerTiles), as one height whose slope tilts the normal (the slope from
  // the height's change from pixel to pixel), so that the ground is shaded in small as the map's own is by its normal
  // map, and a rock's rim reads as a ledge
  float relief = micro + lift * grain * (1 - own);
  float2 dh = float2(ddx(relief), ddy(relief)), px = ddx(xz), py = ddy(xz);
  float det = px.x * py.y - px.y * py.x;
  if (surGrain.x > 0 && abs(det) > 1e-10) {
    float2 slope = clamp(float2(dh.x * py.y - dh.y * px.y, dh.y * px.x - dh.x * py.x) / det, -0.7, 0.7) * surGrain.y;
    N = normalize(N - float3(slope.x, 0, slope.y));
  }
  // a rough, non-metal surface, as the map's ground; a slope a little darker in its creases (as the block-out's), not
  // at the edge (the map's ground has none of that)
  float gloss = lerp(1 - albedo.a, albedo.a, surMore.w);
  float roughness = 1 - 0.5 * gloss * saturate(surTrees.z * 2);
  roughness = lerp(roughness, matter.y, matter.z);
  float creases = lerp(1, matter.x, matter.z) * lerp(0.75 + 0.25 * saturate(base.y), 1, own);
  float lit = i.lit;
  // [surshadow] the shadows of the trees and rocks that stand on it, from the sun's own shadow maps (the scenery is
  // drawn into them: MeshRenderer::apartShadows); `cast`: how much of them the place has (none past the last map)
  float cast = 0;
  [branch] if (surTrees.w > 0) {
    float3 s;
    int held = CascadeOf(i.world, base, 0, s);
    [branch] if (held >= 0) {
      cast = surTrees.w;
      if (lit > 0.01) lit *= lerp(1, CascadeFaded(i.world, base, held, s, CascadeShadow(s, held)), cast);
    }
  }
#ifdef SURROUND_SNOW
  float woodCover = 0, woodCrowns = 0;  // [snowsur] (the forest over the place, and how much of the pixel is the painted canopy's crowns)
#endif
  // the beach the waves have just wetted, as the map's shores have it (terrain.cpp): darker and shinier in a band over
  // the water's level, its edge uneven, and on under the water as the bed's soak
  [branch] if (shore.x > 0.5) {
    float uneven = (CloudNoise(float3(xz * 0.7, 2.5)) - 0.5) * shore.z * 0.8;
    float over = i.world.y - shore.y;
    float wet = saturate(1 - (over + uneven) / shore.z) * saturate(over * 20 + 1);
    float wetGloss = wet;
    if (shore.x > 1.5) {
      wet = saturate(1 - (over + uneven) / shore.z) * (1 - smoothstep(0, 0.8, -over));
      wetGloss = wet * saturate(over * 20 + 1);
    }
    albedo.rgb *= lerp(1, 0.6, wet);
    roughness = lerp(roughness, 0.22, wetGloss * 0.85);
  }
  // the forest: where the scenery's single trees stand, their shade on the ground under them; where none stand, the
  // forest as one canopy, a dark green cover with the crowns' grain (some five world units a crown, each crown's sunny
  // side lighter, larger patches lighter and darker), the grain let go of as a crown gets smaller than a pixel
  [branch] if (forest > 0.004) {
    // (the single trees: thinning out with the way from the map's edge, and left out far from the eye)
    float single = surTrees.y > 0 ? 1 - smoothstep(surTrees.x, surTrees.y, outside) : 0;
    if (surSight.y > 0) single *= 1 - smoothstep(surSight.x, surSight.y, away);
    float keep = saturate(1.7 - pixel * 0.5);
    float2 p = xz * 0.21;
    float crown = CloudNoise(float3(p, 3.3));
    float sunny = saturate(0.5 + (crown - CloudNoise(float3(p + sunDirection.xz * 0.35, 3.3))) * 2.4);
    float patches = CloudNoise(float3(xz * 0.043, 7.9));
    crown = lerp(0.5, crown, keep);
    sunny = lerp(0.5, sunny, keep);
    float cover = smoothstep(0.15, 0.75, forest + (crown - 0.5) * 0.5 * keep) * surCanopy.w;
    float canopy = cover * (1 - single * single);
    // (the crowns: the noise's high places, with the forest's floor showing between them as it does between the map's own
    // trees from above; half and half once a crown is smaller than a pixel)
    float crowns = canopy * lerp(0.5, smoothstep(0.36, 0.62, crown), keep);
    float3 leaf = surCanopy.rgb * (1 + 0.5 * (patches - 0.5));
    albedo.rgb = lerp(albedo.rgb, leaf, crowns * 0.9);
    roughness = lerp(roughness, 0.9, crowns);
    creases = lerp(creases, 0.8, crowns);
    N = normalize(lerp(N, base, crowns));
    lit *= lerp(1, 0.5 + 0.8 * sunny, crowns);
    // (between the crowns, and under the scenery's single trees: their shade on the floor, in patches)
    // ([surshadow] where the single trees cast their own shadows, half of this painted shade is left out)
    lit *= 1 - 0.42 * cover * (1 - crowns) * (0.6 + 0.8 * crown) * (1 - 0.5 * single * cast);
    creases *= 1 - 0.15 * cover * (1 - crowns);
#ifdef SURROUND_SNOW
    woodCover = cover;
    woodCrowns = crowns;
#endif
  }
#ifdef SURROUND_SNOW
  // [snowsur] The lying snow as the map's ground holds it: what the ground's shader works out before the light
  // (terrain.cpp, SnowAround and SnowMakeUp), for lighting.h's snow (under GROUND_SNOW) to lay by the same rule.
  [branch] if (weather.y > 0) {
    // what is round the place: its shelter (g the sky it sees, b the crowns over it, a how the wind lays the snow there,
    // 0.5 level). Out here only the surround's own woods are known (their cover as the crowns); by the edge the map's
    // own shelter (read on past the edge, mirrored), with its drifts' slope, going over into that
    float4 around = float4(0, 1, 0.8 * woodCover, 0.5);
    float2 tilt = 0;
    [branch] if (ownWide > 0 && snowInfo.w > 0.5) {
      float2 uv = edgeUv;
      float2 mirrored = surPictures2.z > 0.5 ? 1 - 2 * abs(fmod(floor(xz * surMap.xy), 2)) : float2(1, 1);
      float4 here = snowShelter.SampleLevel(samplerLinearClamp, uv, 0);
      uint sw, sh, levels;
      snowShelter.GetDimensions(0, sw, sh, levels);
      float2 e = 1 / float2(sw, sh);
      float dx = snowShelter.SampleLevel(samplerLinearClamp, uv + float2(e.x, 0), 0).a - here.a;
      float dz = snowShelter.SampleLevel(samplerLinearClamp, uv + float2(0, e.y), 0).a - here.a;
      float height = 2 * 0.6 * snowTune.z * saturate(weather.y * 2 - 0.3);
      tilt = float2(dx, dz) * height / (e * surMap.zw) * mirrored * ownWide;
      around = lerp(around, here, ownWide);
    }
    float sky = around.g, over = around.b, lay = around.a * 2 - 1;
    float slope = length(base.xz);
    float lee = slope > 1e-3 ? dot(base.xz / slope, snowWind.xy) * saturate(slope * 5) : 0;  // (1: facing away from the wind, -1: into it)
    snowLie = (1 + 0.4 * lay * (lay > 0 ? 1 : 0.5) * snowTune.w + 0.15 * lee) * (1 - 0.3 * over * snowTune.y);
    snowLess = 0.08 * over * snowTune.y + 0.1 * saturate((0.85 - base.y) * 4) + 0.1 * saturate(-lee) + 0.1 * saturate(-lay) * snowTune.w;
    snowLess *= 1 - snowWind.w;                              // ([snowhold], as the ground's)
    snowLie = lerp(snowLie, max(snowLie, 1.0), snowWind.w);
    float open = 1 - 0.65 * (1 - exp(-4 * snowTune.x * saturate(1 - sky)));
    snowSky = open * (1 - 0.2 * over * snowTune.y) * (1 - 0.1 * saturate(-lay) * snowTune.w);
    snowBareSky = lerp(1, snowSky, 0.6 * saturate(weather.y * 4));
    // ([snowshade], as the ground's: under an overcast the hollows and folds shade the snow in them, by how far the
    // ground on two rings round the place lies above it; the heights read no finer than the pixel)
    [branch] if (snowShade.x > 0 && snowShadeMore.y > 0) {
      float r = snowShadeMore.z, near = 0, far = 0;
      float ringLevel = max(level, log2(max(r * surGrid.z, 1)) - 1);
      float here = SurHeight(xz, ringLevel);
      [unroll] for (int k = 0; k < 8; ++k) {
        float2 way = float2(cos(k * 0.785398), sin(k * 0.785398));
        near += SurHeight(xz + way * r, ringLevel);
        far += SurHeight(xz + way * (r * 2.5), ringLevel + 1.3);
      }
      float hollow = 0.6 * saturate((near / 8 - here) / r * 2.5) + 0.4 * saturate((far / 8 - here) / (r * 2.5) * 2.5);
      snowSky *= 1 - snowShade.x * saturate(snowShadeMore.y) * 0.6 * hollow;
    }
    // its own make-up: the fresh material's colour, creases, roughness, small shapes and height; thin snow follows the
    // ground's small shapes, deep snow hides them; its edge by the layers' height and its own, mottled from afar; the
    // thin snow's cover
    float fallen = weather.y * snowLie;
    float3 under = normalize(lerp(N, base, saturate(fallen * 2 - 0.4)) - float3(tilt.x, 0, tilt.y));
    snowNormal = normalize(float3(-tilt.x, 1, -tilt.y));
    float height = 0.5;
    [branch] if (snowInfo.x > 0.5) {
      float3 colour, arh;
      float2 n;
      float lod;
      SurSnowRead(xz, stepX, stepY, fine, fine > 0, colour, arh, n, lod);
      float far = saturate((lod - 1.5) / 2.5);
      n *= lerp(1, 0.55, far);
      float rough = sqrt(arh.g * arh.g + 0.1 * saturate(lod / 4));
      snowSurface = float4(ToLinear(colour), 1);
      // (its creases as its own, around what the ground's layers give on the whole here)
      float ownCreases = materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, snowSlice[0].y), 16).r;
      float layersCreases = albedoTile[0].y > 0.5 ? materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, 0), 16).r : 1;
      [unroll] for (int q = 1; q < 9; ++q)
        [branch] if (c[q] > 0) layersCreases = lerp(layersCreases, albedoTile[q].y > 0.5 ? materialMaps.SampleLevel(samplerLinear, float3(0.5, 0.5, q), 16).r : 1, c[q]);
      snowMatter = float3(saturate(arh.r / max(ownCreases, 0.05) * layersCreases), rough, arh.b);
      snowNormal = SurSnowOn(n, under);
      height = arh.b;
      snowEdge = float2(0.5 * (1 - groundHeight) + 0.5 * arh.b, lerp(1, 0.2, far));
      snowMottle = CloudNoise(float3(xz * 0.45, 1.3)) * 0.6 + CloudNoise(float3(xz * 1.3, 4.7)) * 0.4;
      [branch] if (snowSlice[3].x >= 0) {
        float s = snowSlice[3].w;
        snowCover = wetNormalMaps.SampleGrad(samplerAniso, float3(xz * s, snowSlice[3].x), stepX * s, stepY * s).r;
      }
    }
    // (wet snow at the thaw and in rain, the hollows first: as the ground's)
    float melt = weather.x * max(saturate(falling.x * 3), saturate((1 - weather.y) * 2 + 0.2)) * (1 - saturate(falling.y * 4));
    [branch] if (melt > 0) snowWet = saturate((melt * 1.25 - (height * 0.7 + CloudNoise(float3(xz * 0.35, 2.1)) * 0.3)) / 0.2);
    // (the painted canopy's crowns hold two thirds of the snow the ground does: a snowed wood from far up is not a white
    // field; measured against SETONS_R's own snowed woods from the farthest zoom)
    surfaceSnowShare = 1 - 0.35 * woodCrowns;
  }
#endif
  // [surmatt] dry ground matt at grazing light, as the map's (terrain.cpp's [leftover] and [matteye]; lighting.h's
  // GROUND_MATT): by how low the sun or the moon stands over the land's own slope, and how low the eye. Without it
  // the pale scree and sand out here gave the moon back as white patches beside the map's dark ground.
  [branch] if (groundLook.w > 0.5) {
    groundGraze = 1 - smoothstep(0.12, 0.9, dot(base, sunDirection));
    if (groundLook.y > 0.5) groundGraze = 1 - (1 - groundGraze) * smoothstep(0.12, 0.9, dot(base, normalize(cameraPosition - i.world)));
  }
  float3 color = ModernLight(ToLinear(albedo.rgb), 0, roughness, creases, 0, N, i.world, lit);
  beyondForm = 1;  // [farform] (lighting.h)
  if (beyondMore.x > 0) bedBand = lerp(beyondLand.y, beyondMore.x, smoothstep(0, 2, surLevels.y - i.world.y));  // [bedband]
  return float4(BeyondMap(color, i.world), 1);
}
#else
float4 PS(VOut i) : SV_Target {
  // its slope: from the heights about the pixel, as far apart as the pixel is wide (not finer than the samples)
  float2 across = fwidth(i.world.xz);
  float wide = clamp(max(across.x, across.y), 1 / surGrid.z, 64 / surGrid.z);
  float level = log2(wide * surGrid.z);
  float3 N = normalize(float3(SurHeight(i.world.xz - float2(wide, 0), level) - SurHeight(i.world.xz + float2(wide, 0), level), 2 * wide,
                              SurHeight(i.world.xz - float2(0, wide), level) - SurHeight(i.world.xz + float2(0, wide), level)));
  // its colours: the map's own ground where it is low by the water, level, high and steep, a little uneven
  float3 shore = float3(0.62, 0.58, 0.47), plain = float3(0.36, 0.38, 0.26), high = float3(0.42, 0.40, 0.34), steep = float3(0.45, 0.44, 0.42);
  if (surLook.y > 0.5) {
    shore = palette.Load(int3(0, 0, 0)).rgb;
    plain = palette.Load(int3(1, 0, 0)).rgb;
    high = palette.Load(int3(2, 0, 0)).rgb;
    steep = palette.Load(int3(3, 0, 0)).rgb;
  }
  float vary = CloudNoise(float3(i.world.xz * 0.006, 1.7)) * 0.45 + CloudNoise(float3(i.world.xz * 0.031, 4.1)) * 0.35 +
               CloudNoise(float3(i.world.xz * 0.13, 6.3)) * 0.2;
  float over = i.world.y - surLevels.y;  // (over the water)
  float3 c = lerp(plain, high, smoothstep(surLevels.w - 6, surLevels.w + 6, i.world.y + (vary - 0.5) * 14));
  c = lerp(shore, c, smoothstep(0.8, 3.2, over + (vary - 0.5) * 1.2));
  c = lerp(c, steep, smoothstep(0.90, 0.80, N.y + (vary - 0.5) * 0.06));
  c *= 0.9 + 0.2 * vary;
  // by the map's edge: the map's own colours there (read on past the edge, mirrored), going over into its own
  float own = surLook.z > 0 ? 1 - smoothstep(0, surLook.z, OutsideMap(i.world)) : 0;
  [branch] if (own > 0) c = lerp(c, mapColours.SampleLevel(samplerLinearClamp, MirrorUv(i.world.xz / beyond.xy), 0).rgb, own);
  float3 lit = ModernLight(ToLinear(c), 0, 0.92, 0.75 + 0.25 * saturate(N.y), 0, N, i.world, i.lit);
  beyondForm = 1;  // [farform] (lighting.h)
  if (beyondMore.x > 0) bedBand = lerp(beyondLand.y, beyondMore.x, smoothstep(0, 2, surLevels.y - i.world.y));  // [bedband]
  return float4(BeyondMap(lit, i.world), 1);
}
#endif
)hlsl";

struct SurroundConstants {
  float grid[4], levels[4], look[4];
  // (the detail look's, after the block-out's)
  float pictures[4], kinds[4], more[4], map[4], canopy[4], trees[4], sight[4], pictures2[4], kinds2[4], grain[4];
  float albedoTile[10][4], normalTile[9][4], upperOf[9][4];
  float snowInfo[4], snowSlice[4][4], snowWind[4], snowTune[4];  // [snowsur] (the snow variant's, after the rest)
};

// A square picture's smaller levels after it (`all`: the picture itself, `channels` bytes a pixel), each the mean of
// four of the one before; how many levels it has then.
int WithLevels(std::vector<uint8_t>* all, int size, int channels) {
  std::vector<uint8_t> last(*all);
  int levels = 1;
  while (size > 24 && levels < 8) {
    const int half = size / 2;
    std::vector<uint8_t> next(static_cast<size_t>(half) * static_cast<size_t>(half) * static_cast<size_t>(channels));
    for (int j = 0; j < half; ++j)
      for (int i = 0; i < half; ++i) {
        const uint8_t* r0 = last.data() + (static_cast<size_t>(2 * j) * static_cast<size_t>(size) + static_cast<size_t>(2 * i)) * static_cast<size_t>(channels);
        const uint8_t* r1 = r0 + static_cast<size_t>(size) * static_cast<size_t>(channels);
        uint8_t* to = next.data() + (static_cast<size_t>(j) * static_cast<size_t>(half) + static_cast<size_t>(i)) * static_cast<size_t>(channels);
        for (int k = 0; k < channels; ++k) to[k] = static_cast<uint8_t>((static_cast<uint32_t>(r0[k]) + r0[channels + k] + r1[k] + r1[channels + k] + 2) / 4);
      }
    all->insert(all->end(), next.begin(), next.end());
    last.swap(next);
    size = half;
    ++levels;
  }
  return levels;
}

// The points along one axis of a part: from `a` to `b` (samples), `stride` apart, the last at `b`.
std::vector<int> Stops(int a, int b, int stride) {
  std::vector<int> out;
  for (int i = a; i < b; i += stride) out.push_back(i);
  out.push_back(b);
  return out;
}

// Where the parts begin and end along one axis: the map's two edges (samples `m0`, `m1`) and from each every `cell`
// samples, out to the surround's ends (0 and `last`).
std::vector<int> Cuts(int m0, int m1, int last, int cell) {
  std::vector<int> out;
  for (int i = m0; i > 0; i -= cell) out.push_back(i);
  out.push_back(0);
  for (int i = m0 + cell; i < m1; i += cell) out.push_back(i);
  for (int i = m1; i < last; i += cell) out.push_back(i);
  out.push_back(last);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// The detail look's shader ([snowsur] `snow`: the variant that holds the ground's snow), with [setonsastra] Astra's SETONS_R's
// ground (`astra`: World::astraMap) and [setonsv123] her second part's where it was read (`v123`).
std::string DetailSource(bool snow, bool astra, const AstraLook* v123) {
  std::string source = snow ? std::string("#define SURROUND_DETAIL 1\n#define SURROUND_SNOW 1\n") + kSurMatt + kBedBand + Terrain::SnowStatics() + kViewShaderBlock +
                                  kLightingShaderBlock + kShader
                            : std::string("#define SURROUND_DETAIL 1\n") + kSurMatt + kBedBand + kViewShaderBlock + kLightingShaderBlock + kShader;
  ApplySetonsAstraSurround(&source, astra, v123);  // [setonsastra] (nothing when off)
  return source;
}

// [setonsv123] Her look where her SETONS_R's second part was read (World::astraSetons), else null.
const AstraLook* V123Look(const Surround& s) { return s.astraMap && s.astraSetons && s.astraSetons->on() ? &s.astraSetons->look : nullptr; }

}  // namespace

void Surround::Forget() {
  if (making_.valid()) making_.get();  // [edgelive] (what it prepared let go of)
  taken_.reset();
  if (device_) {
    for (gfx::Buffer* b : {&vertices_, &indices_})
      if (*b) device_->Destroy(*b);
    if (texture_) device_->Destroy(texture_);
  }
  vertices_ = indices_ = {};
  if (device_) {  // (the detail look's)
    if (masksTexture_) device_->Destroy(masksTexture_);
    if (forestTexture_) device_->Destroy(forestTexture_);
    if (masks2Texture_) device_->Destroy(masks2Texture_);
  }
  masksTexture_ = forestTexture_ = masks2Texture_ = {};
  masks2_.clear();
  masks2Samples_ = 0;
  std::fill(kinds2_, kinds2_ + 4, -1);
  treesGiven_[0] = treesGiven_[1] = 0;
  masks_.clear();
  forest_.clear();
  masksSamples_ = forestSamples_ = 0;
  floorGiven_ = -1;
  decor_.clear();
  LetGoAsCame();
  upperAsked_ = detailNow_ = false;
  texture_ = palette_ = ground_ = {};
  heights_.clear();
  for (std::vector<float>& e : edges_) e.clear();
  parts_.clear();
  samples_ = drawn_ = 0;
  reach_ = 0;
  made_ = now_ = false;
  if (madeTries_ >= 3) failed_ = false;  // [edgelive] (no room for the map's before)
  madeTries_ = 0;
}

bool Surround::Open(const MapData& map, const std::string& json, const ReadFn& read, std::string* why) {
  const auto started = std::chrono::steady_clock::now();
  Forget();
  JsonValue root;
  if (!ReadJson(json, &root, why)) return false;
  const JsonValue& part = root["near"];
  const std::string name = part["heights"].StringOr("");
  const int samples = static_cast<int>(part["samples"].NumberOr(0));
  const float step = static_cast<float>(part["units_per_sample"].NumberOr(0));
  const float unit = static_cast<float>(part["height_scale"].NumberOr(1.0 / 128));
  const JsonValue& origin = part["origin"];
  if (name.empty() || samples < 3 || step <= 0 || unit <= 0 || origin.items.size() != 2) {
    *why = "it names no heights, or not their samples, units_per_sample and origin";
    return false;
  }
  if (map.width <= 0 || map.height <= 0 || map.heights.empty()) {
    *why = "no map";
    return false;
  }
  const float ox = static_cast<float>(origin.items[0].NumberOr(0)), oz = static_cast<float>(origin.items[1].NumberOr(0));
  const float W = static_cast<float>(map.width), H = static_cast<float>(map.height);
  // the map's edges among its samples: they must lie on samples, with ground of it on every side
  const float fx0 = -ox / step, fz0 = -oz / step, fx1 = (W - ox) / step, fz1 = (H - oz) / step;
  const int mx0 = static_cast<int>(std::lround(fx0)), mz0 = static_cast<int>(std::lround(fz0));
  const int mx1 = static_cast<int>(std::lround(fx1)), mz1 = static_cast<int>(std::lround(fz1));
  auto whole = [](float f, int i) { return std::fabs(f - static_cast<float>(i)) < 1e-3f; };
  if (!whole(fx0, mx0) || !whole(fz0, mz0) || !whole(fx1, mx1) || !whole(fz1, mz1) || mx0 < 1 || mz0 < 1 || mx1 > samples - 2 || mz1 > samples - 2) {
    *why = "the map's edges do not lie on its samples with ground on every side";
    return false;
  }
  const std::optional<std::string> file = read(name);
  if (!file) {
    *why = "no " + name;
    return false;
  }
  int width = 0, height = 0;
  std::vector<uint16_t> raw;
  if (!ReadPngGrey16(*file, &width, &height, &raw, why)) {
    *why = name + ": " + *why;
    return false;
  }
  if (width != samples || height != samples) {
    *why = name + " is not " + std::to_string(samples) + " x " + std::to_string(samples);
    return false;
  }

  // how far its heights are from the map's own along the map's edge, as it came
  float apart = 0;
  int off = 0, along = 0;
  auto its = [&](int i, int j) { return static_cast<float>(raw[static_cast<size_t>(j) * static_cast<size_t>(samples) + static_cast<size_t>(i)]) * unit; };
  auto compare = [&](int i, int j) {
    const float d = std::fabs(its(i, j) - map.Height(ox + static_cast<float>(i) * step, oz + static_cast<float>(j) * step));
    apart = std::max(apart, d);
    off += d > 1.0f;
    ++along;
  };
  for (int i = mx0; i <= mx1; ++i) compare(i, mz0), compare(i, mz1);
  for (int j = mz0 + 1; j < mz1; ++j) compare(mx0, j), compare(mx1, j);

  if (!root["decor"].StringOr("").empty()) asCame_ = raw;  // (the detail look: the scenery's footing, JoinMoved)
  // joined to the map: the map's own heights inside its square, and over the first `seam` world units outside the edge
  // (or the json's join, [m1join] below)
  // from the map's edge height over into its own
  float highest = 0, mapHighest = 0;
  for (uint16_t h : map.heights) mapHighest = std::max(mapHighest, static_cast<float>(h) * map.heightScale);
  // [m1join] Astra's join (Mission 1): the json may widen it ("join_width"), vary it along the edge by a fixed wave
  // ("join_variation", a share of the width either way) and take the map's edge height as an average along the edge
  // over a share of the distance out ("join_spread"), so the step at the edge is eased over a wavy band, not a ruler
  // line. Without the keys: `seam`, no wave, the edge height under the place, as before. The wave is read at the
  // nearest point of the edge, so it changes along the edge only (outward the blend only rises); in the corners the
  // two edges' averages are blended by direction, so they meet the strips either side without a step.
  auto key = [&](const char* name, double fallback, double lo, double hi) {  // (clamped as a double, then made a float)
    const double v = part[name].NumberOr(fallback);
    return static_cast<float>(std::clamp(std::isfinite(v) ? v : fallback, lo, hi));
  };
  const float join = key("join_width", std::max(seam, 0.0f), 0.0, std::max(192.0, static_cast<double>(seam)));
  const float joinWave = key("join_variation", 0, 0.0, 0.55);
  const float joinSpread = key("join_spread", 0, 0.0, 1.0);
  auto rim = [&](float a, float b) { return map.Height(std::clamp(a, 0.0f, W), std::clamp(b, 0.0f, H)); };
  for (int j = 0; j < samples; ++j) {
    const float z = oz + static_cast<float>(j) * step;
    uint16_t* row = raw.data() + static_cast<size_t>(j) * static_cast<size_t>(samples);
    for (int i = 0; i < samples; ++i) {
      const float x = ox + static_cast<float>(i) * step;
      const float dx = std::max({-x, x - W, 0.0f}), dz = std::max({-z, z - H, 0.0f});
      const float out = std::sqrt(dx * dx + dz * dz);
      float h = static_cast<float>(row[i]) * unit;
      if (out < join * (1 + joinWave) || out <= 0) {
        float local = join;
        const float ex = std::clamp(x, 0.0f, W), ez = std::clamp(z, 0.0f, H);  // the nearest point of the edge
        if (out > 0 && joinWave > 0) {
          const float wave = 0.51f * std::sin(ex * 0.034f + ez * 0.029f) + 0.31f * std::sin(ex * 0.093f - ez * 0.081f) +
                             0.18f * std::cos(ex * 0.143f + ez * 0.16f);
          local = join * (1 + joinWave * wave);
        }
        float edge = rim(x, z);
        if (joinSpread > 0 && out > 0 && out < local) {  // a 9-tap tent along the edge, +-`joinSpread * out`
          const float width = joinSpread * out;
          auto tent = [&](float ax, float az) {
            float sum = 0;
            for (int q = -4; q <= 4; ++q) sum += rim(ex + ax * 0.25f * static_cast<float>(q), ez + az * 0.25f * static_cast<float>(q)) * static_cast<float>(5 - std::abs(q));
            return sum / 25.0f;
          };
          if (dz <= 0) edge = tent(0, width);       // west or east of the map: along z
          else if (dx <= 0) edge = tent(width, 0);  // north or south: along x
          else edge = (dx * tent(0, width) + dz * tent(width, 0)) / (dx + dz);  // a corner: each side's, by direction
        }
        float t = local > 0 ? std::clamp(out / local, 0.0f, 1.0f) : 0;
        t = t * t * (3 - 2 * t);
        h = edge + (h - edge) * t;
        row[i] = static_cast<uint16_t>(std::clamp(std::lround(h / unit), 0L, 65535L));
      }
      highest = std::max(highest, h);
    }
  }

  for (int i = 0; i <= map.width; ++i) {
    edges_[0].push_back(map.HeightAt(i, 0));
    edges_[1].push_back(map.HeightAt(i, map.height));
  }
  for (int j = 0; j <= map.height; ++j) {
    edges_[2].push_back(map.HeightAt(0, j));
    edges_[3].push_back(map.HeightAt(map.width, j));
  }
  heights_ = std::move(raw);
  samples_ = samples;
  step_ = step;
  unit_ = unit;
  origin_[0] = ox;
  origin_[1] = oz;
  mapSize_[0] = W;
  mapSize_[1] = H;
  reach_ = static_cast<float>(std::min({mx0, mz0, samples - 1 - mx1, samples - 1 - mz1})) * step;
  highest_ = highest;
  mapHighest_ = mapHighest;
  const JsonValue& level = root["water"]["level"];
  abyss_ = map.water.present ? map.water.elevationAbyss : -1e9f;  // [edgelive]
  sea_ = level.kind == JsonValue::Number ? static_cast<float>(level.number) : map.water.present ? map.water.elevation : -1e9f;
  mapSea_ = map.water.present ? map.water.elevation : sea_;
  {  // the detail look's files, where the json names them: a file that cannot be used is said and left out (its ground
     // then the block-out, its forest none), the surround itself stays
    const JsonValue& masks = root["masks"];
    if (const std::string file = masks["file"].StringOr(""); !file.empty()) {
      static const char* const kNames[5] = {"r", "g", "b", "a", "rest"};
      int kinds[5];
      bool ok = true;
      for (int k = 0; k < 5; ++k) {
        kinds[k] = static_cast<int>(masks[kNames[k]].NumberOr(-1));
        ok = ok && kinds[k] >= 0 && kinds[k] <= 8;
      }
      std::string bad;
      int w = 0, h = 0;
      std::vector<uint8_t> pixels;
      const std::optional<std::string> bytes = ok ? read(file) : std::nullopt;
      if (!ok) bad = "its r, g, b, a and rest must each name one of the map's layers 0 to 8";
      else if (!bytes) bad = "no such file";
      else if (ReadPng8(*bytes, 4, &w, &h, &pixels, &bad) && (w != h || w < 2)) bad = "not square";
      if (bad.empty()) {
        masks_ = std::move(pixels);
        masksSamples_ = w;
        std::copy(kinds, kinds + 5, kinds_);
      } else {
        fprintf(stderr, "render: the surround's masks %s: %s (its ground is drawn as the block-out)\n", file.c_str(), bad.c_str());
      }
    }
    if (const std::string file = root["forest"].StringOr(""); !file.empty()) {
      std::string bad;
      int w = 0, h = 0;
      std::vector<uint8_t> pixels;
      const std::optional<std::string> bytes = read(file);
      if (!bytes) bad = "no such file";
      else if (ReadPng8(*bytes, 1, &w, &h, &pixels, &bad) && (w != h || w < 2)) bad = "not square";
      if (bad.empty()) {
        forest_ = std::move(pixels);
        forestSamples_ = w;
      } else {
        fprintf(stderr, "render: the surround's forest %s: %s (no forest is drawn)\n", file.c_str(), bad.c_str());
      }
    }
    // (the layer under the forest: beside the forest's name, or among the masks' numbers)
    const int floor = static_cast<int>(root["forest_floor"].NumberOr(masks["forest_floor"].NumberOr(-1)));
    floorGiven_ = floor >= 1 && floor <= 8 ? floor : -1;
    canopyColour_[0] = 0.165f, canopyColour_[1] = 0.155f, canopyColour_[2] = 0.095f;
    if (const JsonValue& colour = root["forest_colour"]; colour.items.size() == 3)
      for (int k = 0; k < 3; ++k) canopyColour_[k] = std::clamp(static_cast<float>(colour.items[static_cast<size_t>(k)].NumberOr(0.08)), 0.0f, 1.0f);
    decor_ = root["decor"].StringOr("");
    // the second masks, with the first: up to four more layers' shares (a picture of three channels or of four)
    const JsonValue& masks2 = root["masks2"];
    if (const std::string file = masks2["file"].StringOr(""); !file.empty() && !masks_.empty()) {
      static const char* const kNames[4] = {"r", "g", "b", "a"};
      int kinds[4];
      bool ok = true, any = false;
      for (int k = 0; k < 4; ++k) {
        kinds[k] = masks2[kNames[k]].kind == JsonValue::Number ? static_cast<int>(masks2[kNames[k]].number) : -1;
        ok = ok && kinds[k] >= -1 && kinds[k] <= 8;
        any = any || kinds[k] >= 0;
      }
      std::string bad;
      int w = 0, h = 0, channels = 3;
      std::vector<uint8_t> pixels;
      const std::optional<std::string> bytes = ok && any ? read(file) : std::nullopt;
      if (!ok || !any) bad = "its r, g, b and a must each name one of the map's layers 0 to 8 (or be left out), one of them at least";
      else if (!bytes) bad = "no such file";
      else if (!ReadPng8(*bytes, 3, &w, &h, &pixels, &bad)) {
        channels = 4;
        if (ReadPng8(*bytes, 4, &w, &h, &pixels, &bad)) bad.clear();
        else bad = "neither an 8-bit RGB nor an 8-bit RGBA PNG without interlace";
      }
      if (bad.empty() && (w != h || w < 2)) bad = "not square";
      if (bad.empty() && channels == 3 && kinds[3] >= 0) bad = "its a names a layer, but the picture has no alpha";
      if (bad.empty()) {
        masks2_.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        for (size_t i = 0, n = static_cast<size_t>(w) * static_cast<size_t>(h); i < n; ++i) {
          for (int k = 0; k < 3; ++k) masks2_[i * 4 + static_cast<size_t>(k)] = pixels[i * static_cast<size_t>(channels) + static_cast<size_t>(k)];
          masks2_[i * 4 + 3] = channels == 4 ? pixels[i * 4 + 3] : 0;
        }
        masks2Samples_ = w;
        std::copy(kinds, kinds + 4, kinds2_);
      } else {
        fprintf(stderr, "render: the surround's second masks %s: %s (its ground is drawn by the first alone)\n", file.c_str(), bad.c_str());
      }
    }
    // [groundcarry] the map's own ground carried out over the border, where the json asks for it
    if (const JsonValue& carry = root["ground_from_map"]; carry.kind == JsonValue::Number && carry.number > 0 && !masks_.empty())
      CarryGround(map, static_cast<float>(std::clamp(carry.number, 25.0, 110.0)));
    // from where to where the scenery's trees thin out, where the json says
    if (const JsonValue& thin = root["decor_trees"]; thin.items.size() == 2) {
      treesGiven_[0] = static_cast<float>(thin.items[0].NumberOr(0));
      treesGiven_[1] = static_cast<float>(thin.items[1].NumberOr(0));
    }
    if (!masks_.empty())
      printf("render: the map's surround: its ground's masks %d x %d (the map's layers %d, %d, %d, %d, the rest %d)%s%s%s\n", masksSamples_, masksSamples_,
             kinds_[0], kinds_[1], kinds_[2], kinds_[3], kinds_[4],
             masks2_.empty() ? "" : (", its second masks (the layers " + std::to_string(kinds2_[0]) + ", " + std::to_string(kinds2_[1]) + ", " +
                                     std::to_string(kinds2_[2]) + ", " + std::to_string(kinds2_[3]) + "; -1: none)").c_str(),
             forest_.empty() ? "" : ", its forest", decor_.empty() ? "" : ", its scenery");
  }
  printf("render: the map's surround: %d x %d heights %.4g world units apart, %.0f past the map's edges; along the edge %d of %d are more "
         "than 1 from the map's own (the most %.2f), joined over %.0f world units (read in %.0f ms)\n",
         samples, samples, step, reach_, off, along, apart, join,
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
  return true;
}

// [groundcarry] The land outside takes the map's own ground near the border (Surround::Open; the json's "ground_from_map", how
// far out in world units): what the map's masks lay at each place just inside, mirrored outward, handed over to the surround's
// own masks along a wavy, broken line. Worked out here from the map the player has, so that the surround's files hold none of
// the game's painted ground (visuals' map_carry.py made the same into the files, for this PC alone).
void Surround::CarryGround(const MapData& map, float reach) {
  const auto started = std::chrono::steady_clock::now();
  DdsImage pictures[2];
  std::vector<uint8_t> laid[2];
  for (int k = 0; k < 2; ++k) {
    std::string bad;
    // (the second masks count where the ground's shader reads them: TerrainXP's)
    if (k == 1 && map.shader != "TTerrainXP") break;
    if (!ParseDds(k ? map.maskHigh : map.maskLow, &pictures[k], &bad) || !DecodeRgba(pictures[k], 0, &laid[k])) {
      if (k == 0) {
        fprintf(stderr, "render: the surround keeps its own ground up to the edge: the map's masks cannot be read (%s)\n", bad.c_str());
        return;
      }
      laid[k].clear();
    }
  }
  const float W = mapSize_[0], H = mapSize_[1];
  constexpr float kMost = 130;  // nothing changes farther out than this
  // the shares of the map's layers 0 to 8 at a place, as its ground's shader lays them
  auto shares = [&](float x, float z, float* out) {
    float raw[8] = {};
    for (int k = 0; k < 2; ++k) {
      if (laid[k].empty()) continue;
      const int w = pictures[k].width, h = pictures[k].height;
      const float fx = std::clamp(x / W * static_cast<float>(w) - 0.5f, 0.0f, static_cast<float>(w - 1));
      const float fz = std::clamp(z / H * static_cast<float>(h) - 0.5f, 0.0f, static_cast<float>(h - 1));
      const int i = static_cast<int>(fx), j = static_cast<int>(fz), i1 = std::min(i + 1, w - 1), j1 = std::min(j + 1, h - 1);
      const float tx = fx - static_cast<float>(i), tz = fz - static_cast<float>(j);
      auto at = [&](int a, int b) { return laid[k].data() + (static_cast<size_t>(b) * static_cast<size_t>(w) + static_cast<size_t>(a)) * 4; };
      const uint8_t *p = at(i, j), *q = at(i1, j), *r = at(i, j1), *s = at(i1, j1);
      for (int c = 0; c < 4; ++c)
        raw[k * 4 + c] = ((p[c] * (1 - tx) + q[c] * tx) * (1 - tz) + (r[c] * (1 - tx) + s[c] * tx) * tz) / 255.0f;
    }
    float left = 1;
    for (int k = 7; k >= 0; --k) {
      const float v = std::clamp(raw[k] * 2 - 1, 0.0f, 1.0f);
      out[k + 1] = v * left;
      left -= out[k + 1];
    }
    out[0] = left;
  };
  // a slow noise over the ground, three sizes of it, about 0 in the mean and 1 in its spread
  auto hash = [](int x, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
  };
  auto noise = [&](float x, float z, float size, uint32_t seed) {
    const float fx = x / size, fz = z / size;
    const int i = static_cast<int>(std::floor(fx)), j = static_cast<int>(std::floor(fz));
    float tx = fx - static_cast<float>(i), tz = fz - static_cast<float>(j);
    tx = tx * tx * (3 - 2 * tx), tz = tz * tz * (3 - 2 * tz);
    const float a = hash(i, j, seed) * (1 - tx) + hash(i + 1, j, seed) * tx, b = hash(i, j + 1, seed) * (1 - tx) + hash(i + 1, j + 1, seed) * tx;
    return a * (1 - tz) + b * tz - 0.5f;
  };
  auto wander = [&](float x, float z) { return (0.5f * noise(x, z, 90, 1) + 0.32f * noise(x, z, 30, 2) + 0.18f * noise(x, z, 9, 3)) / 0.13f; };
  auto mirrored = [](float v, float size) { return std::clamp(v < 0 ? -v : v > size ? 2 * size - v : v, 0.0f, size); };

  // land takes from land and sea floor from sea floor: whether a place and the one it is mirrored from lie on the same side of
  // the map's water, eased over some four units (an island off the coast took the sea floor's grey)
  const std::vector<uint16_t>& own = asCame_.empty() ? heights_ : asCame_;
  const int n = samples_;
  const float step = step_;
  const int from[2] = {std::clamp(static_cast<int>((-kMost - 8 - origin_[0]) / step), 0, n - 1), std::clamp(static_cast<int>((-kMost - 8 - origin_[1]) / step), 0, n - 1)};
  const int to[2] = {std::clamp(static_cast<int>((W + kMost + 8 - origin_[0]) / step) + 1, 0, n - 1), std::clamp(static_cast<int>((H + kMost + 8 - origin_[1]) / step) + 1, 0, n - 1)};
  const int bw = to[0] - from[0] + 1, bh = to[1] - from[1] + 1;
  std::vector<float> same;
  if (map.water.present) {
    same.resize(static_cast<size_t>(bw) * static_cast<size_t>(bh));
    for (int j = 0; j < bh; ++j)
      for (int i = 0; i < bw; ++i) {
        const int a = from[0] + i, b = from[1] + j;
        const float x = origin_[0] + static_cast<float>(a) * step, z = origin_[1] + static_cast<float>(b) * step;
        const bool here = static_cast<float>(own[static_cast<size_t>(b) * static_cast<size_t>(n) + static_cast<size_t>(a)]) * unit_ > map.water.elevation;
        same[static_cast<size_t>(j) * static_cast<size_t>(bw) + static_cast<size_t>(i)] = here == (map.Height(mirrored(x, W), mirrored(z, H)) > map.water.elevation) ? 1.0f : 0.0f;
      }
    const float sigma = 4 / step;
    const int wide = std::max(1, static_cast<int>(std::ceil(sigma * 3)));
    std::vector<float> weights(static_cast<size_t>(wide) * 2 + 1), line;
    float sum = 0;
    for (int k = -wide; k <= wide; ++k) sum += weights[static_cast<size_t>(k + wide)] = std::exp(-0.5f * static_cast<float>(k * k) / (sigma * sigma));
    for (float& w : weights) w /= sum;
    for (int way = 0; way < 2; ++way) {  // along x, then along z
      const int count = way ? bw : bh, length = way ? bh : bw;
      const size_t stride = way ? static_cast<size_t>(bw) : 1, next = way ? 1 : static_cast<size_t>(bw);
      line.resize(static_cast<size_t>(length));
      for (int l = 0; l < count; ++l) {
        float* row = same.data() + static_cast<size_t>(l) * next;
        for (int i = 0; i < length; ++i) line[static_cast<size_t>(i)] = row[static_cast<size_t>(i) * stride];
        for (int i = 0; i < length; ++i) {
          float s = 0;
          for (int k = -wide; k <= wide; ++k) s += line[static_cast<size_t>(std::clamp(i + k, 0, length - 1))] * weights[static_cast<size_t>(k + wide)];
          row[static_cast<size_t>(i) * stride] = s;
        }
      }
    }
  }

  // the masks' points lie over the surround's square as its heights' do, their own number a side
  const float side = static_cast<float>(n - 1) * step;
  // a layer the map shows near its border and the surround's masks have no place for: a free place of the second ones, made
  // empty where there are none (the first operation's has the layers 1 to 4 alone, and its map a little of the seventh); the
  // most shown first. What is left over goes to the surround's ground for the rest, as everywhere.
  float most[9] = {};
  double sum[9] = {};
  for (float z = 1; z < H; z += 2) {
    const bool row = z < kMost || z > H - kMost || W < 2 * kMost;
    for (float x = 1; x < W; x += 2) {
      if (!row && x > kMost && x < W - kMost) x = W - kMost;
      float layer[9];
      shares(x, z, layer);
      for (int k = 0; k < 9; ++k) most[k] = std::max(most[k], layer[k]), sum[k] += layer[k];
    }
  }
  for (;;) {
    int next = -1;
    for (int k = 0; k < 9; ++k)
      if (most[k] > 0.1f && std::find(kinds_, kinds_ + 5, k) == kinds_ + 5 && std::find(kinds2_, kinds2_ + 4, k) == kinds2_ + 4 && (next < 0 || sum[k] > sum[next])) next = k;
    if (next < 0) break;
    int* const place = std::find(kinds2_, kinds2_ + 4, -1);
    if (place == kinds2_ + 4) {
      fprintf(stderr, "render: the surround's masks have no place left for the map's layer %d: over the border it goes over into the layer %d\n", next, kinds_[4]);
      break;
    }
    if (masks2_.empty()) masks2Samples_ = masksSamples_, masks2_.assign(masks_.size(), 0);
    for (size_t i = static_cast<size_t>(place - kinds2_); i < masks2_.size(); i += 4) masks2_[i] = 0;
    *place = next;
  }
  long long changed = 0;
  // (both pictures in one go where they are as fine)
  const bool together = !masks2_.empty() && masks2Samples_ == masksSamples_;
  for (int second = 0; second < (together || masks2_.empty() ? 1 : 2); ++second) {
    const int m = second ? masks2Samples_ : masksSamples_;
    if (m < 2) continue;
    uint8_t* const pictures8[2] = {second ? masks2_.data() : masks_.data(), together ? masks2_.data() : nullptr};
    const int* const kinds[2] = {second ? kinds2_ : kinds_, kinds2_};
    const float apart = side / static_cast<float>(m - 1);
    for (int j = 0; j < m; ++j) {
      const float z = origin_[1] + static_cast<float>(j) * apart, dz = std::max({-z, z - H, 0.0f});
      if (dz > kMost) continue;
      for (int i = 0; i < m; ++i) {
        const float x = origin_[0] + static_cast<float>(i) * apart, dx = std::max({-x, x - W, 0.0f});
        // (deep inside the map nothing of the surround is drawn)
        if (x > kMost && x < W - kMost && z > kMost && z < H - kMost) continue;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d > kMost) continue;
        float w = 1;
        if (d > 0) {
          const float goes = std::clamp(reach * (1 + 0.45f * wander(x, z)), 25.0f, 110.0f);
          w = std::clamp((goes - d) / 14 + 0.5f, 0.0f, 1.0f);
          w = w * w * (3 - 2 * w);
        }
        if (w <= 0) continue;
        if (!same.empty() && d > 6) {
          const float fx = std::clamp((x - origin_[0]) / step - static_cast<float>(from[0]), 0.0f, static_cast<float>(bw - 1));
          const float fz = std::clamp((z - origin_[1]) / step - static_cast<float>(from[1]), 0.0f, static_cast<float>(bh - 1));
          const float s = same[static_cast<size_t>(std::lround(fz)) * static_cast<size_t>(bw) + static_cast<size_t>(std::lround(fx))];
          w *= std::clamp(s * 2 - 1, 0.0f, 1.0f);
          if (w <= 0) continue;
        }
        float layer[9];
        shares(mirrored(x, W), mirrored(z, H), layer);
        for (int k = 0; k < 2; ++k) {
          if (!pictures8[k]) continue;
          uint8_t* p = pictures8[k] + (static_cast<size_t>(j) * static_cast<size_t>(m) + static_cast<size_t>(i)) * 4;
          for (int c = 0; c < 4; ++c)
            if (kinds[k][c] >= 0) p[c] = static_cast<uint8_t>(std::clamp(static_cast<float>(p[c]) * (1 - w) + layer[kinds[k][c]] * 255 * w + 0.5f, 0.0f, 255.0f));
        }
        ++changed;
      }
    }
  }
  printf("render: the map's surround: the map's own ground carried about %.0f world units out (%lld of its masks' points, in %.0f ms)\n", reach, changed,
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
}

float Surround::HeightAt(float x, float z) const {
  if (heights_.empty() || std::isnan(x) || std::isnan(z)) return 0;
  const float fx = std::clamp((x - origin_[0]) / step_, 0.0f, static_cast<float>(samples_ - 1));
  const float fz = std::clamp((z - origin_[1]) / step_, 0.0f, static_cast<float>(samples_ - 1));
  const int i = std::min(static_cast<int>(fx), samples_ - 2), j = std::min(static_cast<int>(fz), samples_ - 2);
  const float tx = fx - static_cast<float>(i), tz = fz - static_cast<float>(j);
  const uint16_t* r0 = heights_.data() + static_cast<size_t>(j) * static_cast<size_t>(samples_) + static_cast<size_t>(i);
  const uint16_t* r1 = r0 + samples_;
  const float a = static_cast<float>(r0[0]) + (static_cast<float>(r0[1]) - static_cast<float>(r0[0])) * tx;
  const float b = static_cast<float>(r1[0]) + (static_cast<float>(r1[1]) - static_cast<float>(r1[0])) * tx;
  return (a + (b - a) * tz) * unit_;
}

float Surround::JoinMoved(float x, float z) const {
  if (asCame_.size() != heights_.size() || heights_.empty() || std::isnan(x) || std::isnan(z)) return 0;
  const float fx = std::clamp((x - origin_[0]) / step_, 0.0f, static_cast<float>(samples_ - 1));
  const float fz = std::clamp((z - origin_[1]) / step_, 0.0f, static_cast<float>(samples_ - 1));
  const int i = std::min(static_cast<int>(fx), samples_ - 2), j = std::min(static_cast<int>(fz), samples_ - 2);
  const float tx = fx - static_cast<float>(i), tz = fz - static_cast<float>(j);
  auto moved = [&](int a, int b) {
    const size_t at = static_cast<size_t>(b) * static_cast<size_t>(samples_) + static_cast<size_t>(a);
    return (static_cast<float>(heights_[at]) - static_cast<float>(asCame_[at])) * unit_;
  };
  const float a = moved(i, j) + (moved(i + 1, j) - moved(i, j)) * tx, b = moved(i, j + 1) + (moved(i + 1, j + 1) - moved(i, j + 1)) * tx;
  return a + (b - a) * tz;
}

void Surround::Prepare(gfx::Device* device, bool on, Terrain& terrain, BeyondLand& colours) {
  now_ = false;
  if (!on || failed_ || heights_.empty()) return;
  device_ = device;
  if (!BlockOutPipeline()) return;
  if (making_.valid() || taken_) TakeMade(true);  // [edgelive] (wanted at once after all: waited for)
  if (failed_) return;
  if (!made_) {
    // [setonsastra] (passed in: Make may run on the loading thread for a map warming behind)
    Make(astraMap);
    if (!Made()) return;
  }
  // (the detail look) with the map's ground's masks, unless the block-out is asked for: its pipeline made the first time
  // (where it cannot be, the block-out is drawn), the map's upper layer by its layers asked once
  terrain_ = &terrain;
  detailNow_ = false;
  if (!masks_.empty() && !blockOut && masksTexture_) {
    const bool have = static_cast<bool>(DetailPipeline(false, lean));  // [lean] (the one that will draw)
    if (have && !upperAsked_) {
      upperAsked_ = true;
      const auto started = std::chrono::steady_clock::now();
      const bool read = terrain.UpperByLayer(upperOf_);
      printf("render: the map's surround: the map's upper layer by its layers %s (%.0f ms)\n", read ? "read" : "not there",
             std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    }
    detailNow_ = have;
  }
  if (!detailNow_) {
    palette_ = colours.Palette(device, terrain);
    ground_ = terrain.GroundColours();
  }
  now_ = !parts_.empty() && vertices_ && indices_ && texture_;
  // [edgelive] the original look's shader beside it, so that the player's "Look" changed in a match waits for nothing
  if (now_ && !classicAhead_) {
    classicAhead_ = true;
    if (!classic) device_->BeginLaterPipelines();  // (no loading screen waits for it)
    ClassicPipeline(detailNow_);
    if (!classic) device_->EndLaterPipelines();
  }
  if (now_ && classic)  // (asked for later, and wanted now: a map warmed in the other look first)
    if (const gfx::Pipeline p = ClassicPipeline(detailNow_); p && !device_->PipelineReady(p)) device_->HurryPipeline(p);
}

bool Surround::BlockOutPipeline() {
  if (tried_) return static_cast<bool>(pipeline_);
  tried_ = true;
  const std::string source = std::string(kBedBand) + kViewShaderBlock + kLightingShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.name = "the map's surround";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, 0}};
  pd.stride = sizeof(float) * 3;
  pd.cull = gfx::Cull::None;  // (its skirts and the curtain along the map's edge are seen from either side)
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  std::string error;
  pipeline_ = device_->CreatePipeline(pd, &error);
  if (!pipeline_) {
    fprintf(stderr, "render: the map's surround cannot be drawn: %s\n", error.c_str());
    failed_ = true;
  }
  return static_cast<bool>(pipeline_);
}

bool Surround::Ready(gfx::Device* device, bool snowing) {  // [edgelive]
  if (failed_ || heights_.empty()) return true;
  device_ = device;
  if (!made_) {
    if (taken_) TakeMade(false);
    else if (!making_.valid())
      making_ = std::async(std::launch::async, [this, seams = astraMap] {
        Prepared p;
        Make(seams, &p);
        return p;
      });
    else if (making_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) TakeMade(false);
    return false;
  }
  const bool detail = !masks_.empty() && !blockOut && masksTexture_;
  gfx::Pipeline wanted[4];
  auto behind = [&] { device_->BeginBackgroundPipelines(); };  // (said each time: DetailPipeline may end it)
  behind();
  if (BlockOutPipeline()) wanted[0] = pipeline_;
  behind();
  if (detail) wanted[1] = DetailPipeline(false, lean);
  behind();
  if (detail && snowing && !classic) wanted[3] = DetailPipeline(true, lean);
  behind();
  if (classic) wanted[2] = ClassicPipeline(detail && wanted[1]);
  device_->EndBackgroundPipelines();
  bool ready = true;
  for (gfx::Pipeline p : wanted)
    if (p && !device_->PipelineReady(p)) device_->HurryPipeline(p), ready = false;
  return ready;
}

// [edgelive] The original look's shader, from the text of the others: the layers as the map's ground has them in that look
// (Draw gives them without their third maps), the original's light and shine, and the water's ramp by the depth: 0 at its
// level, 1 at the map's abyss, which is what the game's own water maps hold (measured on five maps, 2026-12-30: within 0.01).
gfx::Pipeline Surround::ClassicPipeline(bool detail) {
  gfx::Pipeline& p = classic_[detail];
  if (classicTried_[detail]) return p;
  classicTried_[detail] = true;
  // (without Astra's ground on SETONS_R, which the map's own ground has in the modern look alone)
  std::string source = detail ? DetailSource(false, false, nullptr) : std::string(kBedBand) + kViewShaderBlock + kLightingShaderBlock + kShader;
  int put = 0;
  auto replace = [&](const std::string& from, const std::string& to) {
    const size_t at = source.find(from);
    if (at == std::string::npos || source.find(from, at + 1) != std::string::npos) return;
    source.replace(at, from.size(), to);
    ++put;
  };
  replace("float SurHeight(float2 xz, float level) {", std::string(R"hlsl(cbuffer SurroundClassic : register(b2) {
  float4 surSpecular;  // the map's specular colour
  float4 surWater;     // x 1 / how deep the water is at the ramp's end (0: no water)
};
Texture2D surRamp : register(t)hlsl") + std::to_string(kMudSlot) + R"hlsl();
// The original's light on a ground of that colour, its shine by `gloss` (terrain.cpp, Ground), under water its ramp; `shut`
// how much of the light its hollows and the woods keep.
float4 SurClassic(float3 albedo, float3 N, float3 world, float lit, float gloss, float xp, float shut) {
  float3 toPixel = normalize(world - cameraPosition);
  float sunDotN = dot(sunDirection, N);
  float3 diffuse = sunColor * saturate(sunDotN) * lit + sunAmbience;
  float3 lightPlain = diffuse + pow(saturate(dot(sunDirection - 2 * sunDotN * N, toPixel)), 80) * surSpecular.x * gloss;
  lightPlain = lightMultiplier * lightPlain + shadowFill * (1 - lightPlain);
  float3 lightXp = lightMultiplier * diffuse + shadowFill * (1 - diffuse);
  float3 shineXp = pow(saturate(dot(reflect(toPixel, N), sunDirection)), 80) * gloss * surSpecular.a * surSpecular.rgb;
  float3 color = lerp(lightPlain * albedo, lightXp * (albedo + shineXp), xp) * shut;
  float4 ramp = surWater.x > 0 ? surRamp.Sample(samplerLinearClamp, float2(saturate((surLevels.y - world.y) * surWater.x), 0.5)) : 0;
  float glow = 0.01 + lerp(pow(saturate(dot(sunDirection - 2 * sunDotN * N, toPixel)), 80) * gloss * surSpecular.w, 0, xp);
  return float4(lerp(color, ramp.rgb, ramp.a), ramp.a > 0.001 ? 0 : saturate(glow));
}

float SurHeight(float2 xz, float level) {)hlsl");
  // (both shaders are in either's text, one of them left out by its #ifdef)
  replace("  float3 color = ModernLight(ToLinear(albedo.rgb), 0, roughness, creases, 0, N, i.world, lit);",
          "  float4 own4 = SurClassic(albedo.rgb, N, i.world, lit, gloss, surMore.w, lerp(1, creases, 0.6));\n  float3 color = own4.rgb;");
  replace("  return float4(BeyondMap(color, i.world), 1);", "  return float4(BeyondMap(color, i.world), own4.a);");
  replace("  float3 lit = ModernLight(ToLinear(c), 0, 0.92, 0.75 + 0.25 * saturate(N.y), 0, N, i.world, i.lit);",
          "  float4 own4 = SurClassic(c, N, i.world, i.lit, 0, 0, 0.85 + 0.15 * saturate(N.y));\n  float3 lit = own4.rgb;");
  replace("  return float4(BeyondMap(lit, i.world), 1);", "  return float4(BeyondMap(lit, i.world), own4.a);");
  // (a layer's normal by its share alone: by the stored mask, half and more wherever a layer shows at all, the wide soft shares
  // out there laid all the layers' small shapes over one another)
  replace("    raw[j] = c[j] > 0.002 ? 0.5 + 0.5 * c[j] : 0;", "    raw[j] = c[j];");
  replace("    raw[rimLayer] = c[rimLayer] > 0.002 ? 0.5 + 0.5 * c[rimLayer] : 0;", "    raw[rimLayer] = c[rimLayer];");
  const char* name = detail ? "the map's surround, in the map's layers, the original look" : "the map's surround, the original look";
  std::string error = "its text is not as it was";
  if (put == 7) {
    gfx::PipelineDesc pd;
    pd.name = name;
    pd.vertexSource = pd.pixelSource = source;
    pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, 0}};
    pd.stride = sizeof(float) * 3;
    pd.cull = gfx::Cull::None;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    p = device_->CreatePipeline(pd, &error);
  }
  if (!p) fprintf(stderr, "render: %s cannot be drawn: %s\n", name, error.c_str());
  return p;
}

// [lean] The detail look's pipeline for what is drawn now (`snow`: the variant that holds the ground's snow), made the first time:
// by the settings the full shader or the one without what they have off (held_off.h), each the other's stand-in where it cannot be
// made. After a switch in a game the one drawn so far goes on until the new one is ready; at the start the picture waits for it.
gfx::Pipeline Surround::DetailPipeline(bool snow, bool leanNow) {
  auto made = [&](gfx::Pipeline p) { return p && device_->PipelineReady(p) && device_->PipelineMade(p); };
  auto make = [&](bool thin) {
    gfx::Pipeline& p = detail_[snow][thin];
    if (detailTried_[snow][thin]) return p;
    detailTried_[snow][thin] = true;
    static const char* const kNames[2][2] = {{"the map's surround, in the map's layers", "the map's surround, in the map's layers, lean"},
                                             {"the map's surround, in the map's layers, under snow", "the map's surround, in the map's layers, under snow, lean"}};
    std::string source = DetailSource(snow, astraMap, V123Look(*this));  // [setonsastra] [setonsv123]
    if (thin) source = WithHeldOff(std::move(source));
    gfx::PipelineDesc pd;
    pd.name = kNames[snow][thin];
    pd.vertexSource = pd.pixelSource = source;
    pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, 0}};
    pd.stride = sizeof(float) * 3;
    pd.cull = gfx::Cull::None;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    std::string error;
    p = device_->CreatePipeline(pd, &error);
    if (!p) fprintf(stderr, "render: %s cannot be drawn (%s): %s\n", kNames[snow][thin],
                    thin ? "its full shader draws" : snow ? "the plain snow lies on it" : "the block-out is drawn", error.c_str());
    return p;
  };
  const gfx::Pipeline other = detail_[snow][!leanNow];
  const bool beside = made(other) && (leanNow || leanShown_);  // (the lean one stands in only where it was what was drawn)
  if (beside) device_->BeginBackgroundPipelines();
  const gfx::Pipeline want = make(leanNow);
  if (beside) device_->EndBackgroundPipelines();
  if (want && beside && !device_->PipelineReady(want)) return other;
  if (want && (!device_->PipelineReady(want) || device_->PipelineMade(want))) return want;
  return leanNow ? make(false) : want;
}

// What is drawn, made for the surround read (Open) the first time it is wanted: its heights as a texture with smaller
// levels, and its ground in parts of 64 samples, each at one fineness by how far from the map it lies, with a skirt
// round it; then the curtain along the map's four edges.
bool Surround::TakeMade(bool all) {  // [edgelive]
  if (making_.valid()) taken_ = std::make_unique<Prepared>(making_.get());
  if (!taken_) return true;
  HitchLog::Scope note("the map's surround: handed to the card", "");
  Prepared& p = *taken_;
  const std::pair<std::unique_ptr<gfx::Device::Prepared>*, gfx::Texture*> textures[] = {
      {&p.height, &texture_}, {&p.masks, &masksTexture_}, {&p.masks2, &masks2Texture_}, {&p.forest, &forestTexture_}};
  const std::pair<std::unique_ptr<gfx::Device::Prepared>*, gfx::Buffer*> buffers[] = {{&p.vertices, &vertices_}, {&p.indices, &indices_}};
  for (const auto& [from, to] : textures)
    if (*from) {
      *to = device_->FinishTexture(std::move(*from));
      from->reset();
      if (!all) return false;
    }
  for (const auto& [from, to] : buffers)
    if (*from) {
      *to = device_->FinishBuffer(std::move(*from));
      from->reset();
      if (!all) return false;
    }
  taken_.reset();
  Made();
  return true;
}

bool Surround::Made() {
  made_ = texture_ && vertices_ && indices_;
  if (made_ || heights_.empty()) return made_;
  for (gfx::Texture* t : {&texture_, &masksTexture_, &masks2Texture_, &forestTexture_})
    if (*t) device_->Destroy(*t), *t = {};
  for (gfx::Buffer* b : {&vertices_, &indices_})
    if (*b) device_->Destroy(*b), *b = {};
  if (++madeTries_ < 3) return false;  // (made again, the next time it is asked for)
  fprintf(stderr, "render: the map's surround: the card has no room for it (the map laid out again stands past the edge)\n");
  failed_ = true;
  return false;
}

void Surround::Make(bool astraSeams, Prepared* ahead) {
  const auto started = std::chrono::steady_clock::now();
  auto texture = [&](const gfx::TextureDesc& desc, gfx::Texture* to, std::unique_ptr<gfx::Device::Prepared> Prepared::*later) {
    if (ahead) ahead->*later = device_->PrepareTexture(desc);
    else *to = device_->CreateTexture(desc);
  };
  const int n = samples_;
  {  // the texture: each smaller level the mean of four of the one before
    std::vector<uint16_t> all(heights_);
    std::vector<uint16_t> last(heights_);
    int size = n, levels = 1;
    while (size > 24 && levels < 8) {
      const int half = size / 2;
      std::vector<uint16_t> next(static_cast<size_t>(half) * static_cast<size_t>(half));
      for (int j = 0; j < half; ++j)
        for (int i = 0; i < half; ++i) {
          const uint16_t* r0 = last.data() + static_cast<size_t>(2 * j) * static_cast<size_t>(size) + static_cast<size_t>(2 * i);
          const uint16_t* r1 = r0 + size;
          next[static_cast<size_t>(j) * static_cast<size_t>(half) + static_cast<size_t>(i)] =
              static_cast<uint16_t>((static_cast<uint32_t>(r0[0]) + r0[1] + r1[0] + r1[1] + 2) / 4);
        }
      all.insert(all.end(), next.begin(), next.end());
      last.swap(next);
      size = half;
      ++levels;
    }
    gfx::TextureDesc td;
    td.width = td.height = n;
    td.mips = levels;
    td.format = gfx::Format::R16;
    td.data = all.data();
    td.dataSize = all.size() * sizeof(uint16_t);
    texture(td, &texture_, &Prepared::height);
    mips_ = levels;
  }
  // (the detail look) the masks and the forest as textures, with smaller levels
  if (!masks_.empty()) {
    std::vector<uint8_t> all(masks_);
    gfx::TextureDesc td;
    td.width = td.height = masksSamples_;
    td.mips = WithLevels(&all, masksSamples_, 4);
    td.format = gfx::Format::RGBA8;
    td.data = all.data();
    td.dataSize = all.size();
    texture(td, &masksTexture_, &Prepared::masks);
  }
  if (!masks2_.empty()) {
    std::vector<uint8_t> all(masks2_);
    gfx::TextureDesc td;
    td.width = td.height = masks2Samples_;
    td.mips = WithLevels(&all, masks2Samples_, 4);
    td.format = gfx::Format::RGBA8;
    td.data = all.data();
    td.dataSize = all.size();
    texture(td, &masks2Texture_, &Prepared::masks2);
  }
  if (!forest_.empty()) {
    std::vector<uint8_t> all(forest_);
    gfx::TextureDesc td;
    td.width = td.height = forestSamples_;
    td.mips = WithLevels(&all, forestSamples_, 1);
    td.format = gfx::Format::R8;
    td.data = all.data();
    td.dataSize = all.size();
    texture(td, &forestTexture_, &Prepared::forest);
  }

  const float W = mapSize_[0], H = mapSize_[1];
  const int mx0 = static_cast<int>(std::lround(-origin_[0] / step_)), mz0 = static_cast<int>(std::lround(-origin_[1] / step_));
  const int mx1 = static_cast<int>(std::lround((W - origin_[0]) / step_)), mz1 = static_cast<int>(std::lround((H - origin_[1]) / step_));
  auto height = [&](int i, int j) { return static_cast<float>(heights_[static_cast<size_t>(j) * static_cast<size_t>(n) + static_cast<size_t>(i)]) * unit_; };
  std::vector<float> points;     // x, y, z
  std::vector<uint32_t> list;
  parts_.clear();
  auto point = [&](float x, float y, float z) {
    points.push_back(x);
    points.push_back(y);
    points.push_back(z);
    return static_cast<uint32_t>(points.size() / 3 - 1);
  };
  auto quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    for (uint32_t k : {a, c, b, b, c, d}) list.push_back(k);
  };

  const std::vector<int> cutsX = Cuts(mx0, mx1, n - 1, 64), cutsZ = Cuts(mz0, mz1, n - 1, 64);
  for (size_t cz = 0; cz + 1 < cutsZ.size(); ++cz)
    for (size_t cx = 0; cx + 1 < cutsX.size(); ++cx) {
      const int i0 = cutsX[cx], i1 = cutsX[cx + 1], j0 = cutsZ[cz], j1 = cutsZ[cz + 1];
      if (i0 >= mx0 && i1 <= mx1 && j0 >= mz0 && j1 <= mz1) continue;  // (the map itself)
      const float dx = static_cast<float>(std::max({mx0 - i1, i0 - mx1, 0})) * step_, dz = static_cast<float>(std::max({mz0 - j1, j0 - mz1, 0})) * step_;
      const float away = std::sqrt(dx * dx + dz * dz);
      if (away >= reach_) continue;  // (lost in the distance there, wholly)
      const int stride = away < 128 ? 1 : away < 384 ? 2 : away < 768 ? 4 : 8;
      const std::vector<int> xs = Stops(i0, i1, stride), zs = Stops(j0, j1, stride);
      // [setonsastra] (Astra's SETONS_R: astraMap) Match fine perimeter vertices to the actual straight edge of the adjacent
      // coarse triangle. The original heights and the vertices along the playable map stay unchanged.
      int west = stride, east = stride, north = stride, south = stride;
      if (astraSeams) {
        auto spacing = [&](int a, int b, int c, int d) {
          const float u = static_cast<float>(std::max({mx0-b,a-mx1,0}))*step_;
          const float v = static_cast<float>(std::max({mz0-d,c-mz1,0}))*step_;
          const float r = std::sqrt(u*u + v*v);
          return r < 128 ? 1 : r < 384 ? 2 : r < 768 ? 4 : 8;
        };
        west = cx ? spacing(cutsX[cx-1], i0, j0, j1) : stride;
        east = cx+2 < cutsX.size() ? spacing(i1, cutsX[cx+2], j0, j1) : stride;
        north = cz ? spacing(i0, i1, cutsZ[cz-1], j0) : stride;
        south = cz+2 < cutsZ.size() ? spacing(i0, i1, j1, cutsZ[cz+2]) : stride;
      }
      const float drop = std::max(3.0f, 1.5f * static_cast<float>(stride) * step_);
      Part part;
      part.first = static_cast<uint32_t>(list.size());
      float low = 1e30f, high = -1e30f;
      const uint32_t base = static_cast<uint32_t>(points.size() / 3);
      const uint32_t nx = static_cast<uint32_t>(xs.size()), nz = static_cast<uint32_t>(zs.size());
      for (int j : zs)
        for (int i : xs) {
          float y = height(i, j);
          if (astraSeams) {  // [setonsastra]
            const int across = i==i0 ? west : i==i1 ? east : stride;
            const int along = j==j0 ? north : j==j1 ? south : stride;
            if (across > stride && j>j0 && j<j1) {
              const int a=j0+(j-j0)/across*across, b=std::min(a+across,j1);
              y=height(i,a)+(height(i,b)-height(i,a))*(static_cast<float>(j-a)/(b-a));
            }
            if (along > stride && i>i0 && i<i1) {
              const int a=i0+(i-i0)/along*along, b=std::min(a+along,i1);
              y=height(a,j)+(height(b,j)-height(a,j))*(static_cast<float>(i-a)/(b-a));
            }
          }
          low = std::min(low, y);
          high = std::max(high, y);
          point(origin_[0] + static_cast<float>(i) * step_, y, origin_[1] + static_cast<float>(j) * step_);
        }
      for (uint32_t b = 0; b + 1 < nz; ++b)
        for (uint32_t a = 0; a + 1 < nx; ++a)
          quad(base + b * nx + a, base + b * nx + a + 1, base + (b + 1) * nx + a, base + (b + 1) * nx + a + 1);
      // its skirt: along each of its four sides, the side's points again `drop` lower
      auto skirt = [&](uint32_t from, uint32_t by, uint32_t count) {
        uint32_t before = 0;
        for (uint32_t k = 0; k < count; ++k) {
          const uint32_t top = base + from + k * by;
          const uint32_t under = point(points[top * 3], points[top * 3 + 1] - drop, points[top * 3 + 2]);
          if (k) quad(top - by, top, before, under);
          before = under;
        }
      };
      skirt(0, 1, nx);
      skirt((nz - 1) * nx, 1, nx);
      skirt(0, nx, nz);
      skirt(nx - 1, nx, nz);
      part.count = static_cast<uint32_t>(list.size()) - part.first;
      part.lo = {origin_[0] + static_cast<float>(i0) * step_, low - drop, origin_[1] + static_cast<float>(j0) * step_};
      part.hi = {origin_[0] + static_cast<float>(i1) * step_, high, origin_[1] + static_cast<float>(j1) * step_};
      parts_.push_back(part);
    }

  // the curtain: along each of the map's edges, at every grid point of the map, from the higher of the map's own edge
  // and the surround's there down to under the lower (the map's ground is drawn finer along its edge than the
  // surround's, and coarser from afar: what would show between the two is closed;
  // it stands over them by a hair only: at 0.05 a low camera saw its top as a row of dark dashes, visuals' 213)
  auto curtain = [&](float x0, float z0, float x1, float z1, const std::vector<float>& edge) {
    const int count = static_cast<int>(edge.size()) - 1;
    if (count < 1) return;
    Part part;
    part.first = static_cast<uint32_t>(list.size());
    float low = 1e30f, high = -1e30f;
    uint32_t topBefore = 0, underBefore = 0;
    for (int k = 0; k <= count; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(count);
      const float x = x0 + (x1 - x0) * t, z = z0 + (z1 - z0) * t;
      const float own = HeightAt(x, z), maps = edge[static_cast<size_t>(k)];
      const float up = std::max(own, maps) + 0.005f, down = std::min(own, maps) - 6.0f;
      const uint32_t top = point(x, up, z), under = point(x, down, z);
      if (k) quad(topBefore, top, underBefore, under);
      topBefore = top;
      underBefore = under;
      low = std::min(low, down);
      high = std::max(high, up);
    }
    part.count = static_cast<uint32_t>(list.size()) - part.first;
    part.lo = {std::min(x0, x1), low, std::min(z0, z1)};
    part.hi = {std::max(x0, x1), high, std::max(z0, z1)};
    parts_.push_back(part);
  };
  curtain(0, 0, W, 0, edges_[0]);
  curtain(0, H, W, H, edges_[1]);
  curtain(0, 0, 0, H, edges_[2]);
  curtain(W, 0, W, H, edges_[3]);

  if (!list.empty()) {
    gfx::BufferDesc vb;
    vb.stride = sizeof(float) * 3;
    vb.size = static_cast<uint32_t>(points.size() * sizeof(float));
    vb.data = points.data();
    if (ahead) ahead->vertices = device_->PrepareBuffer(vb);
    else vertices_ = device_->CreateBuffer(vb);
    gfx::BufferDesc ib;
    ib.kind = gfx::BufferKind::Index;
    ib.stride = 4;
    ib.size = static_cast<uint32_t>(list.size() * sizeof(uint32_t));
    ib.data = list.data();
    if (ahead) ahead->indices = device_->PrepareBuffer(ib);
    else indices_ = device_->CreateBuffer(ib);
  }
  printf("render: the map's surround: %zu triangles in %zu parts, %zu points (made in %.0f ms)\n", list.size() / 3, parts_.size(), points.size() / 3,
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
}

void Surround::Draw(const View& view) {
  drawn_ = 0;
  if (!now_) return;
  SurroundConstants c = {};
  c.grid[0] = origin_[0];
  c.grid[1] = origin_[1];
  c.grid[2] = 1 / step_;
  c.grid[3] = 1 / static_cast<float>(samples_);
  c.levels[0] = unit_ * 65535.0f;
  c.levels[1] = sea_;
  c.levels[2] = highest_ + 1;
  c.levels[3] = mapSea_ + (mapHighest_ - mapSea_) * 0.45f;  // (as the map's colours were gathered: BeyondLand's palette)
  c.look[0] = std::max(softness, 1e-3f);
  c.look[1] = palette_ ? 1.0f : 0.0f;
  c.look[2] = ground_ ? std::max(ownColours, 0.0f) : 0.0f;
  // (the detail look) the map's layers bound where the ground's shader has them, and what it says of each; else the
  // block-out, as before
  Terrain::LayerTiles tiles;
  bool detailed = detailNow_ && terrain_;
  // [snowsur] while the ground lays its snow by its own pipeline: the variant that holds it as the ground does (made the
  // first time; the snow's normals and shelter at the two slots of the ground's mud, let go of after the drawing)
  Terrain::SnowLook snow;
  bool snowed = false;
  const bool leanNow = lean && HeldOff(view.constants);  // [lean]
  gfx::Pipeline drawWith;
  if (detailed && !classic && view.constants.weather[1] > 0 && terrain_->BindSnow(&snow, kMudSlot, kMudSlot + 1)) {
    drawWith = DetailPipeline(true, leanNow);
    snowed = static_cast<bool>(drawWith);
    if (!snowed) {
      device_->SetTexture(kMudSlot, {});
      device_->SetTexture(kMudSlot + 1, {});
    }
  }
  bool rock = false;  // [setonsv123]
  if (detailed && !snowed) drawWith = classic ? ClassicPipeline(true) : DetailPipeline(false, leanNow), detailed = static_cast<bool>(drawWith);
  const bool thin = detailed && !classic && drawWith.id == detail_[snowed][1].id;
  if (thin && !leanShown_) printf("render: the land beyond the map's edge is drawn by its lean shader\n");
  leanShown_ = thin;
  if (detailed) {
    device_->SetPipeline(drawWith);
    detailed = terrain_->BindLayers(&tiles);
  }
  if (detailed) {
    const float side = static_cast<float>(samples_ - 1) * step_;  // (the square all its pictures lie over)
    // [edgehand] (the masks' hand-over and the slow things': both the earlier one's length when mirrored)
    c.look[2] = std::max(edgeMirror ? ownColours : handOver, 0.0f);
    c.look[3] = std::max(ownColours, 0.0f);
    c.pictures2[2] = edgeMirror ? 1.0f : 0.0f;
    c.pictures2[3] = std::max(edgeMirror ? ownColours : upperHold, 0.0f);
    c.grain[0] = std::clamp(grain, 0.0f, 1.0f);  // [surgrain]
    c.grain[1] = std::max(grainRelief, 0.0f);
    c.grain[2] = static_cast<float>(tiles.rimLayer);
    c.grain[3] = std::clamp(grainRims, 0.0f, 1.0f);
    c.pictures[0] = static_cast<float>(masksSamples_ - 1) / side;
    c.pictures[1] = 1 / static_cast<float>(masksSamples_);
    c.pictures[2] = forestTexture_ ? static_cast<float>(forestSamples_ - 1) / side : 0.0f;
    c.pictures[3] = forestTexture_ ? 1 / static_cast<float>(forestSamples_) : 0.0f;
    for (int k = 0; k < 4; ++k) c.kinds[k] = static_cast<float>(kinds_[k]);
    c.more[0] = static_cast<float>(kinds_[4]);
    c.more[1] = static_cast<float>(forestTexture_ ? (floorGiven_ >= 0 ? floorGiven_ : forestFloor >= 1 && forestFloor <= 8 ? forestFloor : -1) : -1);
    c.more[2] = std::max(fineReach, 1.0f);
    c.more[3] = tiles.xp;
    c.map[0] = 1 / mapSize_[0];
    c.map[1] = 1 / mapSize_[1];
    c.map[2] = mapSize_[0];
    c.map[3] = mapSize_[1];
    std::copy(canopyColour_, canopyColour_ + 3, c.canopy);
    c.canopy[3] = std::clamp(canopy, 0.0f, 1.0f);
    c.trees[0] = treesFrom;
    c.trees[1] = treesTo > treesFrom ? treesTo : 0.0f;
    c.trees[2] = tiles.specular;
    c.trees[3] = castShadows;  // [surshadow]
    c.sight[0] = sightFrom;
    c.sight[1] = c.trees[1] > 0 && sightTo > sightFrom ? sightTo : 0.0f;
    c.pictures2[0] = masks2Texture_ ? static_cast<float>(masks2Samples_ - 1) / side : 0.0f;
    c.pictures2[1] = masks2Texture_ ? 1 / static_cast<float>(masks2Samples_) : 0.0f;
    for (int k = 0; k < 4; ++k) c.kinds2[k] = static_cast<float>(kinds2_[k]);
    std::memcpy(c.albedoTile, tiles.albedoTile, sizeof c.albedoTile);
    if (classic)
      for (int k = 0; k < 9; ++k) c.albedoTile[k][1] = 0;  // [edgelive] (as the ground's: no third maps in the original look)
    std::memcpy(c.normalTile, tiles.normalTile, sizeof c.normalTile);
    std::memcpy(c.upperOf, upperOf_, sizeof c.upperOf);
    if (snowed) {  // [snowsur]
      std::copy(snow.info, snow.info + 4, c.snowInfo);
      std::memcpy(c.snowSlice, snow.slice, sizeof c.snowSlice);
      std::copy(snow.wind, snow.wind + 4, c.snowWind);
      std::copy(snow.tune, snow.tune + 4, c.snowTune);
    }
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    device_->SetConstants(1, &c, snowed ? sizeof c : offsetof(SurroundConstants, snowInfo));
    device_->SetTexture(0, texture_);
    device_->SetTexture(1, masksTexture_);
    device_->SetTexture(4, forestTexture_ ? forestTexture_ : texture_);
    device_->SetTexture(5, masks2Texture_ ? masks2Texture_ : masksTexture_);
    rock = V123Look(*this) != nullptr;  // [setonsv123] her rock paint (let go of after the drawing)
    if (rock) device_->SetTexture(kAstraRockSlot, astraSetons->rock);
  } else {
    const gfx::Pipeline plain = classic ? ClassicPipeline(false) : pipeline_;  // [edgelive]
    if (!plain) return;
    device_->SetPipeline(plain);
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    device_->SetConstants(1, &c, 12 * sizeof(float));
    device_->SetTexture(0, texture_);
    device_->SetTexture(1, palette_ ? palette_ : texture_);
    device_->SetTexture(2, ground_ ? ground_ : texture_);
  }
  if (classic && terrain_) {  // [edgelive]
    const Vec4 s = terrain_->Specular();
    const float more[8] = {s.x, s.y, s.z, s.w, abyss_ > -1e8f && sea_ - abyss_ > 0.01f ? 1 / (sea_ - abyss_) : 0.0f, 0, 0, 0};
    device_->SetConstants(2, more, sizeof more);
    device_->SetTexture(kMudSlot, terrain_->WaterRamp());
  }
  device_->SetVertexBuffer(vertices_);
  device_->SetIndexBuffer(indices_);
  // the parts in view, those that follow one another in the list in one draw
  uint32_t first = 0, count = 0;
  for (const Part& p : parts_) {
    if (!view.BoxVisible(p.lo, p.hi)) continue;
    drawn_ += static_cast<int>(p.count / 3);
    if (count && first + count == p.first) {
      count += p.count;
      continue;
    }
    if (count) device_->DrawIndexed(count, first);
    first = p.first;
    count = p.count;
  }
  if (count) device_->DrawIndexed(count, first);
  if (classic && terrain_) device_->SetTexture(kMudSlot, {});  // [edgelive]
  if (snowed) {  // [snowsur] (the mud's slots let go of: the water's pass has its own there)
    device_->SetTexture(kMudSlot, {});
    device_->SetTexture(kMudSlot + 1, {});
  }
  if (rock) device_->SetTexture(kAstraRockSlot, {});  // [setonsv123] (as the mud's)
}

}  // namespace render
