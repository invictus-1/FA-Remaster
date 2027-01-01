#include "water.h"

#include "cinematic.h"  // [cinematic]
#include "setons_astra_misc.h"  // [setonsastra]

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "fx_mirror.h"
#include "json.h"
#include "lighting.h"
#include "clear_water.h"  // [clearwater]
#include "map_look.h"  // [m1foam]
#include "ocean.h"
#include "ray_scene.h"
#include "surf.h"
#include "water_glint.h"
#include "winter_water.h"
#include "held_off.h"  // [lean]
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kWaterGroundSlot = 20;  // [floatfoam] t20: the map's heights (the lifted water's OceanGround reads them there too)
constexpr int kWaterAfloatSlot = 3;   // [floatfoam] b3: what floats (the lifted water's grid has its own constants there)
constexpr size_t kAfloatMost = 64;    // [floatfoam] (the nearest to the eye; as the shader's WaterAfloat holds)

// What the original's water computes per pixel, written anew:
//   normal   = the four scrolling wave normal maps added up, flattened where the map says so
//   under    = what is below the surface, tinted toward the surface colour by depth
//   result   = under blended toward the reflected sky by the fresnel term, plus the sun's glint,
//              plus white wave crests
// The original takes "what is below" from a copy of the picture and bends it by the normal (refraction).
// Here the sheet is blended over the picture instead, which gives the same colours without the bending:
//   result = below * (1 - a) + rgb, with rgb and a worked out from the formula above.
// Still missing (for the stage that matches the original's look): the refraction, reflected units, and
// the fresnel lookup texture the original uses (the term below is the usual bias-and-power form, an
// assumption until that texture is understood).
const char kShader[] = R"hlsl(
cbuffer WaterConstants : register(b1) {
  float4 mapSize;         // width, height, 1 / width, 1 / height
  float4 surfaceColor;    // rgb, w: elevation
  float4 lerpAndFresnel;  // colour lerp min, max, fresnel bias, fresnel power
  float4 reflection;      // unit reflection, sky reflection, sun shininess, sun glow
  float4 waterSunDirection;  // the direction the sun's light travels, as the map's water settings give it
  float4 waterSunColor;
  float4 normalRepeat;
  float4 movement[4];
};
Texture2D waterMap : register(t0);
Texture2D waves[4] : register(t1);
TextureCube sky : register(t5);

struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
};

VOut VS(float2 corner : POSITION) {
  VOut o;
  // (with a world beyond the map's edge the sheet reaches as far out as the ground does)
  float reach = beyond.z > 0 ? 1 / beyond.z : 0;
  o.world = float3(lerp(-reach, mapSize.x + reach, corner.x), surfaceColor.w, lerp(-reach, mapSize.y + reach, corner.y));
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}

float4 PS(VOut i) : SV_Target {
  float2 xz = i.world.xz;
  float4 water = waterMap.Sample(samplerLinearClamp, MirrorUv(xz * mapSize.zw));  // r: waviness, g: depth, a: no crests
  float depth = water.g;
  float3 toPixel = normalize(i.world - cameraPosition);

  float4 sum = waves[0].Sample(samplerLinear, (xz + movement[0].xy * time) * normalRepeat.x)
             + waves[1].Sample(samplerLinear, (xz + movement[1].xy * time) * normalRepeat.y)
             + waves[2].Sample(samplerLinear, (xz + movement[2].xy * time) * normalRepeat.z)
             + waves[3].Sample(samplerLinear, (xz + movement[3].xy * time) * normalRepeat.w);
  float crest = saturate(sum.a - 1);
  float3 N = normalize((2 * sum.xyz - 4).xzy);
  N = lerp(float3(0, 1, 0), N, water.r);

  float3 R = reflect(toPixel, N);
  float3 skyColor = sky.Sample(samplerLinear, R).rgb;
  float facing = saturate(dot(-toPixel, N));
  float fresnel = saturate(lerpAndFresnel.z + (1 - lerpAndFresnel.z) * pow(1 - facing, lerpAndFresnel.w));
  float3 sun = pow(saturate(dot(-R, waterSunDirection.xyz)), reflection.z) * waterSunColor.rgb * fresnel;
  float daylight = 1;
  if (look > 0.5 && skyZenith.w > 0.5) {
    // the computed sky: it is what the water mirrors, and the glint is the falling light's. (The
    // water's own colours are the map's, made for daylight: all of it is dimmed by how bright the
    // day is in the last line, so the mirrored sky is first brought up by as much.)
    daylight = skyGlow.w * lerp(1, 0.45, skyHorizon.w);  // (and less by night: its day colours would glow)
    skyColor = pow(saturate(ComputedSky(R) / (daylight * lightMultiplier * modern.x * 0.55)), 1 / 2.2);
    sun = pow(saturate(dot(R, sunDirection)), reflection.z) * sunColor * fresnel;
  }

  float tint = clamp(depth, lerpAndFresnel.x, lerpAndFresnel.y);
  float k = saturate(reflection.y * saturate(depth * 10) * fresnel);
  float3 rgb = surfaceColor.rgb * tint * (1 - k) + skyColor * k + sun;
  float through = (1 - tint) * (1 - k);
  float c = (1 - water.a) * crest;
  rgb = rgb * (1 - c) + c;
  through *= 1 - c;
  // the modern look works in linear light: the same water for now, its colours converted
  if (look > 0.5) rgb = ThroughAirTo(pow(max(rgb, 0), 2.2) * (lightMultiplier * modern.x * 0.55 * daylight), i.world);
  return float4(BeyondMap(rgb, i.world), 1 - through);  // ([edgesea] with EDGE_SEA over the water's own band: BEYOND_BAND)
}
)hlsl";

// The modern look's water. Per pixel:
//   behind   = the picture as it was before the water (the bed, what stands in the water), read a
//              little to the side by the waves (refraction), and what the water takes from it on
//              the way: red first, then green, by how much water lies between
//   body     = the water's own colour where it is deep, by the light that falls on it
//   mirror   = the sky, and what the picture shows in the mirrored direction (land, units: found by
//              walking along that direction through the picture's depth), by the angle of view
//   foam     = where the water is shallow (the shore, and round whatever stands in it), and the
//              waves' crests
//   caustics = the bright net the waves throw on a shallow bed in sunlight
// It writes the finished colour (nothing is blended), and says per sample of the pixel whether the
// water is in front there, since the scene's depth can only be read here, not tested by the card.
const char kModernShader[] = R"hlsl(
cbuffer WaterConstants : register(b1) {
  float4 mapSize;         // width, height, 1 / width, 1 / height
  float4 surfaceColor;    // rgb, w: elevation
  float4 lerpAndFresnel;
  float4 reflection;
  float4 waterSunDirection;
  float4 waterSunColor;
  float4 normalRepeat;
  float4 movement[4];
  float4 cameraRight;     // w: tan(half the field of view)
  float4 cameraUp;        // w: aspect
  float4 cameraBack;      // w: near distance
  float4 groundInfo;      // [floatfoam] x the ground's height unit (0: the ground's heights not bound, Water::SetGround); y [bigtest] 1 the bed soaked (Water::shoreSoak); w [seamirror] 1 the stronger mirror without rays (Water::strongMirror)
  float4 fxMirror;        // [fxmirror] the effects' mirror image (fx_mirror.h): x 1 = its picture is bound; y how far off what it
                          // shows is taken to be (world units: the waves' tilt moves it by that); z its strength looked down on;
                          // w 1 = a view for checking: the picture itself in place of the water (Water::fxMirrorView)
#if RIPPLES || SURF
  float4 rippleArea;      // the ripples' field (ripples.h): x, y its first cell's corner (world x, z); z 1 / its side; w a cell's size
  float4 rippleLook;      // x how much its slopes tilt the surface; y the slope from which its crests foam; z how much of its height the waterline takes
#endif
#if SURF
  float4 surfArea;        // [surf] the shore field (surf.h): x, y its first texel's corner (world x, z); z, w 1 / its width and height
  float4 surfLook;        // x the waves' height near the shore; y their phase (cycles); z their length at sea; w the run-up's height
  float4 surfLook2;       // x how rough the sea is; y the depth a wave breaks at, by its height; z the run-up's share of a period; w the white water's strength
  float4 surfLook3;       // x a view for checking (Surf::view: 1 the field, 2 the waves; 0 off); y [shore] how much of the beach's
                          // wetness the surf lays (Surf::WetShare; read with World::waterDetail alone); z [surshore] how much of
                          // the water's own foam stays along the shores past the map's edge (Surf::outsideLap; 0: all, as before)
#endif
};
Texture2D waterMap : register(t0);
Texture2D waves[4] : register(t1);
TextureCube sky : register(t5);
Texture2D behind : register(t6);
#if BED_LIGHT
Texture2D<float> bedLight : register(t23);  // [bedlight] (kOceanBedSlot)
#endif
Texture2D fxMirrorPicture : register(t21);  // [fxmirror] the effects drawn mirrored about the water's level (kFxMirrorSlot)
#if RIPPLES
Texture2D rippleSurface : register(t8);  // the field's height, and its slope along x and along z
#endif
#if SAMPLES > 1
Texture2DMS<float> sceneDepth : register(t7);
#define SCENE_DEPTH(at, s) sceneDepth.Load(at, s)
#else
Texture2D<float> sceneDepth : register(t7);  // (one sample a pixel: an ordinary depth target)
#define SCENE_DEPTH(at, s) sceneDepth.Load(int3(at, 0))
#endif

static const float kRise = 0.07;  // how far the swell carries the water above and below its level
// [shore] (World::waterDetail) the sun's glint widened by the waves a pixel takes in (water_glint.h, SoftGlint): from a pixel
// of kGlintFrom world units (the game's usual height: as before) to one of kGlintTo (the strategic view), by slopes of
// that spread (the lobe then about a power of 40: a sheen)
static const float kGlintFrom = 0.08, kGlintTo = 2.0, kGlintSlopes = 0.006;
// [bigtest] (Ocean::glitter) the spread of slopes a pixel's footprint adds to the glint, as a share of the slopes' change to
// the next pixel squared (a half: a footprint some three pixels wide, steady as the waves move), and at most this much
static const float kGlitterFootprint = 0.5, kGlitterMost = 0.05;
// [bigtest] (Water::shoreSoak) how deep the water is where the bed under it is no longer drawn soaked (world units)
static const float kSoakDepth = 0.8;
#if SURF_WET
// [shore] (World::waterDetail with the surf: the surf's pipelines built with SURF_WET) how much higher again the sheet lies,
// for the wet beach above the water (WetBeach: as high as the damp band reaches in a storm on an exposed beach)
static const float kSurfWetRise = 1.5;
#endif
#if SURF
// [shorewall] How much of the sheet's extra height for the surf (kSurfRise, and kSurfWetRise) it takes: all of it but under a
// camera low over the water (a ship looked at from about its own deck's height), where the raised sheet would
// lie above the eye: seen from below it was drawn as a wall rising over the beach and the horizon toward the picture's
// sides (the lifted ocean, whose sheet rises to that height over the shallows alone), or not drawn at all (the flat sheet).
// The sheet then lies at most three quarters of the way up from the water to the eye (it still covers all the beach lower
// than that, the run-up's and the wet beach's, and a little room is left for its far side seen edge on); the place each
// pixel is worked out at is moved down by the same share (PS), so the water stays where it was.
float SheetRoom() {
  float extra = kSurfRise;
#if SURF_WET
  extra += kSurfWetRise;
#endif
  return saturate(((cameraPosition.y - surfaceColor.w) * 0.75 - kRise) / extra);
}
#endif

#if LIFT
// [lift] (ocean.h, World::oceanLift) The water as the camera's grid, lifted by the waves: each vertex of a patch (`corner`
// 0..1 across it) slid onto the coarser grid as far as its distance says (CDLOD: at a patch's own level, and, for a
// quarter drawn at its parent's resolution, at the next), then shifted and lifted by the ocean's field as much as the
// water there lets it (OceanLiftShare: none over the shallows, where the flat sheet's waterline, the surf and the beach
// stay as they were). `rest`: where on the still sheet the point rests (x, z), and how much it is lifted.
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float3 rest : TEXCOORD1;
};

VOut VS(float2 corner : POSITION, uint instance : SV_InstanceID) {
  VOut o;
  float4 node = gridNodes[instance];
  int level = int(node.w);
  float cells = gridInfo.x;
  float2 at = node.xy + corner * node.z;
  float away = length(float3(at.x, surfaceColor.w, at.y) - cameraPosition);
  float2 cell = corner * cells;
  float slide = saturate((away - gridLods[level].x) * gridLods[level].y);
  cell -= frac(cell * 0.5) * 2 * slide;
  // [seacrack] (the second slide by the distance of where the first has brought it: there the coarser neighbour has a vertex
  // of its own, which slides by its own distance)
  at = node.xy + cell * (node.z / cells);
  away = length(float3(at.x, surfaceColor.w, at.y) - cameraPosition);
  float slideOn = saturate((away - gridLods[min(level + 1, 15)].x) * gridLods[min(level + 1, 15)].y);
  cell -= frac(cell * 0.25) * 4 * slideOn;
  float2 x0 = node.xy + cell * (node.z / cells);
  float share = OceanLiftShare(x0, surfaceColor.w, mapSize.xy, waterMap.SampleLevel(samplerLinearClamp, MirrorUv(x0 * mapSize.zw), 0).r);
  float3 d = 0;
  // [seacrack] (the waves read as coarse as the grid is where the vertex stands, its slides counted: by the patch's own cells
  // alone two patches of different sizes read their common edge at two levels of detail, and lay at two heights there: a
  // hairline crack along the edge, the bare sea floor through it)
  [branch] if (share > 0) d = OceanDisplacement(x0, node.z / cells * (1 + slide) * (1 + slideOn)) * share;
  // (where it is not lifted the sheet lies as high as the flat one does: the swell's crests, the run-up, the wet beach)
  float rise = kRise;
#if SURF
  float room = SheetRoom();  // [shorewall] (never above the eye)
  rise += kSurfRise * room;
#if SURF_WET
  rise += kSurfWetRise * room;
#endif
#endif
  o.world = float3(x0.x + d.x, surfaceColor.w + d.y + rise * (1 - share), x0.y + d.z);
  o.rest = float3(x0, share);
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}
#else
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
};

VOut VS(float2 corner : POSITION) {
  VOut o;
  // (the sheet lies as high as the swell's crests reach; where the water stands lower just now is
  // worked out per pixel)
  float reach = beyond.z > 0 ? 1 / beyond.z : 0;
#if SURF
  // [surf] (and as high as the surf's run-up reaches)
  float room = SheetRoom();  // [shorewall] (never above the eye)
  o.world = float3(lerp(-reach, mapSize.x + reach, corner.x), surfaceColor.w + kRise + kSurfRise * room, lerp(-reach, mapSize.y + reach, corner.y));
#if SURF_WET
  o.world.y += kSurfWetRise * room;  // [shore] (with World::waterDetail as high as the beach it wets)
#endif
#else
  o.world = float3(lerp(-reach, mapSize.x + reach, corner.x), surfaceColor.w + kRise, lerp(-reach, mapSize.y + reach, corner.y));
#endif
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}
#endif

// The swell: four trains of waves crossing the water, longer ones faster. x: the height; y, z: how
// it slopes along x and z. grain: how much water one pixel covers (world units): a train whose
// waves are shorter than about three pixels is left out (far off and seen at a low angle they
// would no longer be waves but rings of false pattern round the eye).
float3 Swell(float2 xz, float grain) {
  static const float4 trains[4] = {  // the way it runs (x, z), its length, its height
    float4(0.86, 0.50, 23.0, 0.060), float4(0.60, 0.80, 13.0, 0.040), float4(0.97, -0.24, 7.5, 0.022), float4(0.31, 0.95, 4.3, 0.012)};
  float3 sum = 0;
  for (int k = 0; k < 4; ++k) {
    float shows = saturate(trains[k].z / max(grain, 1e-4) * 0.5 - 1);  // (all of it from waves four pixels long)
    if (shows <= 0) continue;
    float turns = 6.2832 / trains[k].z;
    float phase = dot(trains[k].xy, xz) * turns - time * 0.55 * sqrt(trains[k].z) * turns;
    sum.x += shows * trains[k].w * sin(phase);
    sum.yz += trains[k].xy * (shows * trains[k].w * turns * cos(phase));
  }
  return sum;
}

// Foam's lace: noise of four sizes, each turned against the last so that no grid shows, the fine
// ones drifting. 0..1, mostly about a half. grain: how much water one pixel covers (world units):
// a size of noise finer than two pixels is left at its mean, or from far up every pixel would draw
// its own value and the sea would be salted with white points (Chris, 2026-10-13).
float Lace(float2 q, float grain) {
  float2 a = float2(q.x * 0.80 - q.y * 0.60, q.x * 0.60 + q.y * 0.80);
  float2 b = float2(q.x * 0.28 + q.y * 0.96, -q.x * 0.96 + q.y * 0.28);
  float t = time * 0.12;
  float4 shown = saturate(1.5 - grain * float4(2.3, 5.9, 13.7, 31.0) * 2);
  float4 n = 0.5;
  if (shown.x > 0) n.x = CloudNoise(float3(q * 2.3, t));
  if (shown.y > 0) n.y = CloudNoise(float3(a * 5.9 + t, t * 1.7));
  if (shown.z > 0) n.z = CloudNoise(float3(b * 13.7 - t * 2, t * 2.3));
  if (shown.w > 0) n.w = CloudNoise(float3(q * 31.0 + t * 3, t * 3.1));
  return dot(lerp(0.5, n, shown), float4(0.40, 0.28, 0.20, 0.12));
}

float3 WorldAt(float2 pixel, float depth) {
  float away = cameraBack.w / max(depth, 1e-6);
  float2 ndc = float2(pixel.x * viewport.z * 2 - 1, 1 - pixel.y * viewport.w * 2);
  return cameraPosition + (cameraRight.xyz * (ndc.x * cameraRight.w * cameraUp.w) + cameraUp.xyz * (ndc.y * cameraRight.w) - cameraBack.xyz) * away;
}

#if RAYS && MIRROR_FINE
// [mirrorfine] The way a line of sight goes on mirrored off water that leans by `lean` (how far its upward face tips, along
// x and z, for each unit up), never below the horizon (as the mirror's rays always were kept).
float3 MirrorOff(float3 toPixel, float2 lean) {
  float3 d = reflect(toPixel, normalize(float3(lean.x, 1, lean.y)));
  d.y = max(d.y, 0.02);
  return normalize(d);
}
// [mirrorfine] Whether a ray meets anything at all (ray_scene.h's RayTrace without what it met: the search ends at the
// first thing in the way, leaves by their chance as there).
bool RayMeets(float3 from, float3 d, float tMin, float tMax, uint mask, uint seed) {
  RayDesc ray;
  ray.Origin = from;
  ray.Direction = d;
  ray.TMin = tMin;
  ray.TMax = tMax;
  RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
  q.TraceRayInline(scene, RAY_FLAG_NONE, mask, ray);
  while (q.Proceed())
    if (RayTakesLeaf(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), seed)) q.CommitNonOpaqueTriangleHit();
  return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}
#endif

#if !LIFT
// [floatfoam] The map's ground (Terrain::HeightTexture, one a grid point; Water::SetGround), for telling what stands off it
// in the water. (The lifted water reads it as OceanGround, ocean.h.)
Texture2D<float> waterGround : register(t20);
// The highest of the four grid points round a place (one fetch): never below the ground the terrain draws there, so that
// a steep shore or a rock of the map's own falling into deep water is not taken for something standing off the ground.
float GroundTop(float2 xz) {
  float2 p = clamp(xz, 0, mapSize.xy);
  float4 g = waterGround.GatherRed(samplerPointClamp, (floor(p) + 1) / (mapSize.xy + 1));
  return max(max(g.x, g.y), max(g.z, g.w)) * groundInfo.x;
}
static const float kThroughOver = 0.12, kThroughNear = 0.1;  // (ThroughSurface's test)
// What floats on the water (Water::AddAfloat): the units in the water, each a box round its model seen from above (rows of
// two: its middle x, z and its way forward x, z; its half length and half beam, a margin added). Never more than kAfloatMost.
cbuffer WaterAfloat : register(b3) {
  float4 afloatCount;      // x how many
  float4 afloat[2 * 64];
};
// Whether a place lies under something floating: 1 inside one of the boxes, 0 outside them all (soft over the last tenth).
float UnderAfloat(float2 xz) {
  float under = 0;
  int count = int(afloatCount.x);
  for (int k = 0; k < count; ++k) {
    float4 a = afloat[k * 2], b = afloat[k * 2 + 1];
    float2 d = xz - a.xy;
    float2 outside = abs(float2(dot(d, a.zw), dot(d, float2(-a.w, a.z)))) - b.xy;
    under = max(under, saturate(1 - max(outside.x, outside.y) / 0.1));
  }
  return under;
}
#if LOW_SHORE
// [lowshore] The light's net on a shallow bed: how near `at` is to the edge between two cells whose middles wander (0..1).
float BedCells(float2 at, float t) {
  float2 cell = floor(at), in1 = at - cell;
  float near1 = 9, near2 = 9;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      float2 o = float2(x, y);
      float2 h = frac(sin(float2(dot(cell + o, float2(127.1, 311.7)), dot(cell + o, float2(269.5, 183.3)))) * 4375.85);
      float2 to = o + 0.5 + 0.38 * sin(t + 6.2832 * h) - in1;
      float d = dot(to, to);
      if (d < near1) near2 = near1, near1 = d;
      else near2 = min(near2, d);
    }
  float edge = saturate(1 - (sqrt(near2) - sqrt(near1)) * 2.6);
  return edge * edge;
}
#endif

// Whether what lies behind the water at `bed` goes up through the surface right there, as a hull's side does at its
// waterline: the place straight above it, a hand's breadth over the water's level, is on what the eye sees there (the
// scene about as far from the eye as that place). Over a float under the water it is open (the scene there lies
// farther: the float under it), or hidden by what stands nearer (the hull over the float). 1 it does, 0 it does not.
// (Off the screen: taken as going up.)
float ThroughSurface(float3 bed, float level) {
  float3 place = float3(bed.x, level + kThroughOver, bed.z);
  float4 clip = mul(viewProj, float4(place, 1));
  if (clip.w <= 1e-4) return 1;
  float2 at = (clip.xy / clip.w * float2(0.5, -0.5) + 0.5) * viewport.xy;
  if (any(at < 0) || any(at >= viewport.xy)) return 1;
  float d = length(WorldAt(at, SCENE_DEPTH(int2(at), 0)) - cameraPosition) - length(place - cameraPosition);
  return saturate(1 - abs(d + 0.03) / kThroughNear);
}
#endif

// [soakfix] (Water::soakFixed: the view's shore.x 2) The map's own ground at a place, between its grid points (the ground's
// pass's HeightBilinear, its finest, the map mirrored beyond its edge), from the heights at t20 (the lifted water's
// oceanHeights, else waterGround): where the ground lies whatever level of detail it is drawn at. With them bound alone
// (groundInfo.x; else 0).
#if LIFT
#define SOAK_HEIGHTS oceanHeights
#else
#define SOAK_HEIGHTS waterGround
#endif
float GroundUnder(float2 xz) {
  float2 p = MirrorUv(xz * mapSize.zw) * mapSize.xy;
  float2 f = floor(p), t = p - f;
  int2 c = int2(f), most = int2(mapSize.xy);
  float a = SOAK_HEIGHTS.Load(int3(min(c, most), 0)), b = SOAK_HEIGHTS.Load(int3(min(c + int2(1, 0), most), 0));
  float d = SOAK_HEIGHTS.Load(int3(min(c + int2(0, 1), most), 0)), e = SOAK_HEIGHTS.Load(int3(min(c + int2(1, 1), most), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y) * groundInfo.x;
}

#if SURF_WET
// [shore] (World::waterDetail with the surf: SURF_WET) The beach just above the water as the surf wets it (surf.h, SurfWetAt), at the
// pixel's ground `bed`: the ground as the ground's pass drew it (`behind`, its own wet band by height narrowed meanwhile to
// what a calm bay keeps, World::Begin) darker as far up as the waves wet it, darkest where they run up an exposed beach;
// the film a wave leaves glistening as it drains, the sky in it and the sun's glint. Only where the picture shows the map's
// ground (a unit, a tree, a rock standing on the beach is left as it is: those samples are taken out of `coverage`); a
// pixel left alone is discarded. `grain`: how much ground one pixel covers.
float4 WetBeach(float2 pixel, float3 bed, float grain, inout uint coverage) {
  SurfWet s = SurfWetAt(bed.xz, bed.y, surfaceColor.w, mapSize.xy, surfArea, surfLook, surfLook2);
  // (how far over the field's ground the map's ground may lie: the ground's mesh is coarser far off, steeper ground more)
  float slack = 0.12 + 0.5 * length(s.up.xz) + grain * 0.5;
  [unroll] for (int k = 0; k < SAMPLES; ++k)
    if ((coverage >> k) & 1u) {
      if (WorldAt(pixel, SCENE_DEPTH(int2(pixel), k)).y - s.ground > slack) coverage &= ~(1u << k);
    }
  // (a little less where rain has wetted all the ground already, none under lying snow; fading in with the surf; and only up
  // to the sheet's height: the water's pass sees no ground above it)
  float share = surfLook3.y * (1 - 0.25 * weather.x) * (1 - weather.y) * saturate((surfaceColor.w + kRise + kSurfRise + kSurfWetRise - bed.y) / 0.15);
  float wet = s.wet * share, film = s.film * share;
  // (a view for checking, Surf::view 3: red the film, green how wet; the water itself as it is)
  if (surfLook3.x > 2.5) return float4(film, wet * 0.5, 0, 1);
  if (coverage == 0 || wet < 0.004) discard;
  // what the ground's pass laid there already (its band by height: terrain.cpp's formula, the view's shore)
  // ([soakfix] with shore.x 2 by the map's own heights, and on under the water: as the ground's pass has it now)
  const bool fixedBand = shore.x > 1.5 && groundInfo.x > 0;
  float over = (fixedBand ? GroundUnder(bed.xz) : bed.y) - shore.y;
  float groundWet = saturate(1 - (over + (CloudNoise(float3(bed.xz * 0.7, 2.5)) - 0.5) * shore.z * 0.8) / max(shore.z, 1e-3)) *
                    (fixedBand ? 1 - smoothstep(0, kSoakDepth, -over) : saturate(over * 20 + 1));
  // soaked sand: its albedo as the ground's band has it (0.6) in a calm bay, darker on an exposed beach, a little more under
  // the film; the darker of the two
  float had = lerp(1, 0.6, groundWet);
  float want = lerp(1, lerp(0.6, 0.48, s.open) * (1 - 0.1 * film), wet);
  float3 c = behind.SampleLevel(samplerLinearClamp, pixel * viewport.zw, 0).rgb * (min(want, had) / had);
  // the film's sheen, as of a thin sheet of water: the sky in it, and the sun's light off it (the sharper the fresher the
  // film, widened by what a pixel takes in as the water's glint is, water_glint.h). (The damp sand above it has drunk its
  // water: matt but for a trace of the sky. Where the ground's own band lies, that lights its sheen itself, roughness 0.22.)
  float3 toPixel = normalize(bed - cameraPosition);
  float3 n = s.up;
  float3 R = reflect(toPixel, n);
  R.y = max(R.y, 0.02);
  R = normalize(R);
  float fresnel = 0.02 + 0.98 * pow(1 - saturate(dot(-toPixel, n)), 5);
  float3 mirror = skyZenith.w > 0.5 ? ComputedSky(R) : ToLinear(sky.Sample(samplerLinear, R).rgb) * (lightMultiplier * modern.x * 0.5);
  float3 air = ThroughAirTo(0, bed);
  c = lerp(c, ThroughAirTo(mirror, bed), fresnel * (0.04 * wet + 0.6 * film));
  float shadow = SunShadow(bed, s.up) * CloudShadow(bed);
  float3 H = normalize(sunDirection - toPixel);
  float rough = lerp(0.3, 0.12, film);
  float a2 = rough * rough * rough * rough + 4 * kGlintSlopes * smoothstep(kGlintFrom, kGlintTo, grain);
  float dd = saturate(dot(n, H)) * saturate(dot(n, H)) * (a2 - 1) + 1;
  float D = a2 / (3.14159 * dd * dd);
  float F = 0.02 + 0.98 * pow(1 - saturate(dot(H, -toPixel)), 5);
  float spec = min(D * F * saturate(dot(n, sunDirection)) / (4 * max(dot(n, -toPixel), 0.05)), 20);
  c += ThroughAirTo(SunOnWater() * (spec * 0.7 * film * (1 - groundWet) * shadow), bed) - air;
  return float4(c, 1);
}
#endif

#if LIFT
// [livewash] (Ocean::liveWash, oceanMore.y; Chris's second test, 2026-11-04: the white round a ship "like a barrier around
// the ship vs water") The hulls' wash measured from the hull as the eye sees it. The hulls' list gives each a box's
// waterline, an ellipse toward its bow and a fuller one toward its stern; round a sharp bow, a rounded or narrow stern, or
// a hull narrower than its box (guns and sponsons over the side), that line lies well off the hull, and the wash laid
// all white inside it (its distance 0 there) showed as a solid pad of the box's shape hugging the ship.
// Whether a riding hull stands up out of the sea at `place` (a hand's breadth over the water there), as the eye sees it:
// what the scene shows at its pixel stands above the water there (the hull's side or deck over it; at open water the sea's
// own bed shows, below it) and not far above it (not a unit flying over the sea). Off the screen or the sky: no.
float HullStandsAt(float3 place) {
  float4 clip = mul(viewProj, float4(place, 1));
  if (clip.w <= 1e-4) return 0;
  float2 at = (clip.xy / clip.w * float2(0.5, -0.5) + 0.5) * viewport.xy;
  if (any(at < 0) || any(at >= viewport.xy)) return 0;
  float d = SCENE_DEPTH(int2(at), 0);
  if (d <= 0) return 0;
  float rise = WorldAt(at, d).y - place.y;
  return rise > -0.03 && rise < 4 ? 1 : 0;
}
// How far from `world` (a place on the lifted water) the hull stands, as seen: looked for along `inward` (x, z, length 1)
// in six steps out to `reach` world units, then halved twice between the last open step and the first on the hull. Very
// large where none stands within reach.
float HullDistance(float3 world, float2 inward, float reach) {
  float stride = reach / 6, open = 0;
  [loop] for (int k = 1; k <= 6; ++k) {
    float s = stride * k;
    [branch] if (HullStandsAt(world + float3(inward.x * s, 0.03, inward.y * s)) > 0.5) {
      float lo = open, hi = s;
      [unroll] for (int j = 0; j < 2; ++j) {
        float mid = (lo + hi) * 0.5;
        if (HullStandsAt(world + float3(inward.x * mid, 0.03, inward.y * mid)) > 0.5) hi = mid;
        else lo = mid;
      }
      return (lo + hi) * 0.5;
    }
    open = s;
  }
  return 1e3;
}
// The live wash at a place on the water near a hull (OceanHullAt's `hull`; `world` the lifted surface there; the pixel's
// `grain` and the water's `lace`; how rough the sea is, how fast the hull runs (0..1), its bow and stern shares and its side
// toward the wind's sea, as the old wash has them): how white (0..1).
// - a thin line where the sea meets the hull at rest (a few hundredths of a unit), next to none along the sides of a ship
//   lying still in a calm sea but where a wave runs up its side;
// - wider and whiter at the bow under way (its bow wave, to some 0.3 units at full speed) and along the sides at speed;
// - swelling and whitening as the water stands higher against the hull just now (the short waves running along it: the
//   lifted surface over the waterline the hull rides at, as a share of half the sea's height, at least 0.05 units: the
//   old wash took a fifth of it, at least 0.02, so that on a calm sea any ripple stood it at full), and pulsing with a
//   wave running aft along the hull;
// - torn by two sizes of noise laid along the hull (bow forward) and out from it, streaming aft with the hull's speed
//   (a little faster: the water it pushes aside) and outward from the hull as it spreads, never still.
float LiveWash(OceanHullNear hull, float3 world, float grain, float lace, float rough, float run, float bow, float stern, float windward) {
  float hs = oceanLook2.x;
  float slap = saturate((world.y - hull.waterline) / max(hs * 0.5, 0.05));
  float width = 0.02 + 0.05 * rough + 0.05 * run + 0.22 * bow * run + 0.10 * slap * (0.4 + rough);
  // (the hull as seen: looked for along the way into the box's line, out to past where that line lies plus a share of the
  // beam, for a sharp bow or a narrow stern well inside it)
  float reach = max(hull.away, 0) + 0.45 * hull.beam + width + 0.1;
  float gap = HullDistance(world, -hull.outward, reach);
  if (gap > 100) return 0;
  float d = gap / width;
  [branch] if (d >= 1) return 0;
  // (a wave running aft along the hull, faster under way, its crests where the water stands higher)
  float pulse = 0.5 + 0.5 * sin(hull.alongUnits * 2.6 + time * (2.0 + 2.5 * run) + lace * 2.5);
  float a = hull.alongUnits + time * (hull.speed * 1.2 + 0.25);  // (streaming aft along the hull)
  float o = gap - time * (0.12 + 0.2 * run);                      // (and out from it)
  float coarse = CloudNoise(float3(a * 3.1, o * 9.0, time * 0.8 + 1.7));
  float fine = CloudNoise(float3(a * 8.3 + 4.1, o * 21.0, time * 1.6 + 5.3));
  coarse = lerp(0.5, coarse, saturate(1.5 - grain * 6));
  fine = lerp(0.5, fine, saturate(1.5 - grain * 16));
  float tear = coarse * 0.55 + fine * 0.25 + lace * 0.2;
  float body = 1 - smoothstep(0.1, 1, d);
  float torn = smoothstep(0.5, 0.66, tear + 0.22 * (1 - d) * (0.5 + 0.5 * pulse) - 0.1 + 0.15 * slap);
  // [lowhull] (over a hull lying low the waves run up its shoulders: the wash is wide there and stood full all over, one sheet as
  // of paint. Streaks of foam instead, the water between them, ever moving; from afar, where the noise fades out and the wash is
  // a pixel wide, as every hull's)
  if (hull.low > 0) torn = lerp(torn, smoothstep(0.5, 0.75, tear) * 0.8, hull.low * saturate(1.5 - grain * 6));
  float amount = saturate(0.05 + 0.45 * rough * windward + 0.9 * bow * run + 0.35 * run + 0.6 * slap * (0.6 + 0.4 * pulse)) * (1 - 0.8 * stern);
  return body * torn * amount;
}
#endif

float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  // where in the pixel the water is in front (a nearer thing has the larger depth)
  int2 pixel = int2(i.position.xy);
  coverage = 0;
  float depthBehind = 1;
  for (int s = 0; s < SAMPLES; ++s) {
    float d = SCENE_DEPTH(pixel, s);
    if (d <= i.position.z) {
      coverage |= 1u << s;
      depthBehind = min(depthBehind, d);
    }
  }
  if (coverage == 0) discard;
#if SURF
  // [surf] the sheet lies higher by kSurfRise, for the run-up; all else is worked out where it lies without the surf (so
  // that the water away from the shores is as without it): the place moved down the line of sight to that height, and
  // its depth on the screen with it
#if LIFT
  float unlifted = 1 - i.rest.z;  // [lift] (the sheet lies higher only where it is not lifted)
#else
  float unlifted = 1;
#endif
  unlifted *= SheetRoom();  // [shorewall] (as high as the vertex shader raised it)
#if SURF_WET
  // ([shore] with World::waterDetail higher again by kSurfWetRise, for WetBeach)
  i.world += normalize(i.world - cameraPosition) * (kSurfWetRise * unlifted / max(normalize(cameraPosition - i.world).y, 1e-3));
#endif
  i.world += normalize(i.world - cameraPosition) * (kSurfRise * unlifted / max(normalize(cameraPosition - i.world).y, 1e-3));
  float4 sheet = mul(viewProj, float4(i.world, 1));
  i.position.z = sheet.z / sheet.w;
#if SURF_WET
  // [shore] ground higher than the water ever stands (the swell's crest and the run-up's top over its level): the beach the
  // surf wets, nothing of the water
  {
    float3 ground = WorldAt(i.position.xy, depthBehind);
    float wetGrain = max(length(ddx(i.world.xz)), length(ddy(i.world.xz)));
    [branch] if (ground.y > surfaceColor.w + kRise + kSurfRise) return WetBeach(i.position.xy, ground, wetGrain, coverage);
  }
#endif
#endif

#if LIFT
  float2 xz = i.rest.xy;  // [lift] (what lies on the water rides it: read where the point rests on the still sheet)
#else
  float2 xz = i.world.xz;
#endif
  float4 water = waterMap.Sample(samplerLinearClamp, MirrorUv(xz * mapSize.zw));  // r: waviness, a: no crests
  float3 toPixel = normalize(i.world - cameraPosition);
  float distance = length(i.world - cameraPosition);
#if OCEAN
  // [ocean] (ocean.h, World::oceanWaves) the waves of the wind sea and the swell worked out on the card, in place of the four
  // scrolling wave pictures and the swell's four trains: their mean slope over what the pixel takes in tilts the surface,
  // their spread widens the sun's glint (below); calmer on lakes (the map's waviness), in bays (with the surf: how exposed
  // the shore before it is) and over shallows
  float grain = max(length(ddx(xz)), length(ddy(xz)));  // (the water one pixel covers)
  float oceanCalm = (0.35 + 0.65 * water.r) * saturate((surfaceColor.w - WorldAt(i.position.xy, depthBehind).y) / 2.5 + 0.15);
#if SURF
  // ([seastrip] past the map's edge the field has nothing: its last row, held, drew a strip of calm sea with dead straight
  // sides behind an island that stands at the edge; mirrored there, as the map's waviness is, and with a sculpted surround
  // (surfLook3.z), whose coasts are not the map's mirrored, the open sea 64 units out)
  float2 past = max(-xz, xz - mapSize.xy);
  float outThere = max(past.x, past.y);
  float2 readAt = outThere > 0 ? MirrorUv(xz * mapSize.zw) * mapSize.xy : xz;  // (on the map: the very place, as before)
  float openSea = SurfOpen(surfField.SampleLevel(samplerLinearClamp, (readAt - surfArea.xy) * surfArea.zw, 0).a);
  if (surfLook3.z > 0) openSea = lerp(openSea, 1, smoothstep(0, 64, outThere));
  oceanCalm *= lerp(0.4, 1, openSea);
#endif
  OceanHere ocean = OceanAt(xz, ddx(xz), ddy(xz), oceanCalm, oceanLook2.z * lerp(1.0, 2.0, saturate(-toPixel.y * 2.5)));
  [branch] if (oceanLook.w > 0.5) {  // (a view for checking, Ocean::view)
    if (oceanLook.w < 1.5) return float4(saturate(ocean.slope * 4 + 0.5), 0, 1);
    if (oceanLook.w < 2.5) return float4(saturate(ocean.foam), saturate(ocean.foam), saturate(ocean.foam) * 0.5 + 0.2, 1);
    if (oceanLook.w < 3.5) return float4(saturate(sqrt(ocean.spread.xy) * 5), 0, 1);
#if FOAM_GRID
    // ([foamgrid] 7: the regions the foam reads the largest square shifted by in a far view, each its own colour: FoamShift)
    if (oceanLook.w > 6.5) return float4(FoamShift(xz, oceanCascade[0].y) / oceanCascade[0].y, 0.3, 1);
#endif
    if (oceanLook.w > 5.5) {  // ([whitecaps] 6: the whitecaps' parts, red the crest, green the fresh foam, blue the residue)
      OceanCaps c = OceanWhitecapsParts(ocean, xz, ddx(xz), ddy(xz), Lace(xz, grain));
      return float4(c.crest, c.laid, c.residue, 1);
    }
    if (oceanLook.w > 4.5) {  // (5: the Jacobian, red where it folds below the foam's threshold, green 1 .. black 0)
      float J = (1 + ocean.fold.x) * (1 + ocean.fold.y) - ocean.fold.z * ocean.fold.z;
      return float4(J < oceanLook3.x ? 1 : 0, saturate(J - 0.5), 0, 1);
    }
    return float4(saturate(ocean.height * 8), 0.1, saturate(-ocean.height * 8), 1);
  }
  float crest = 0;
  float3 N = normalize(float3(-ocean.slope.x, 1, -ocean.slope.y));
  float3 swell = float3(ocean.height, 0, 0);
#else
  float4 sum = waves[0].Sample(samplerLinear, (xz + movement[0].xy * time) * normalRepeat.x)
             + waves[1].Sample(samplerLinear, (xz + movement[1].xy * time) * normalRepeat.y)
             + waves[2].Sample(samplerLinear, (xz + movement[2].xy * time) * normalRepeat.z)
             + waves[3].Sample(samplerLinear, (xz + movement[3].xy * time) * normalRepeat.w);
  float crest = saturate(sum.a - 1) * (1 - water.a) * 0.25;
  float3 N = normalize((2 * sum.xyz - 4).xzy);
  N = normalize(lerp(float3(0, 1, 0), N, water.r));
  // the swell: it tilts the surface (more than its true slope: seen from above, the tilt is all
  // that shows of it), calmer where the map says the water is (lakes), higher when it rains
  float grain = max(length(ddx(xz)), length(ddy(xz)));  // (the water one pixel covers)
  float3 swell = Swell(xz, grain) * ((0.35 + 0.65 * water.r) * (1 + 1.2 * falling.x));
  // (the tilt is overdone for the view from above, where it is all that shows of the swell; toward
  // the horizon, where the water is seen at a low angle, the waves show by themselves, and overdone
  // they stood as ruled stripes across the far sea)
  N = normalize(N + float3(-swell.y, 0, -swell.z) * lerp(1.0, 2.5, saturate(-toPixel.y * 2.5)));
#endif
#if MIRROR_CALM_N
  // [mirrorgrain] (Water::mirrorGrain 2, 4 and 8) the surface the Fresnel term goes by: the waves and the swell, without the fine
  // ripples and the rain's rings and roughening below (the ripples' field and the surf's waves are added to it too)
  float3 calmN = N;
#if OCEAN && MIRROR_TRUE_SLOPES
  {
    // (4 and 8: the ocean's waves by their true slopes, not the steeper ones drawn for their shading: as the glint, below, takes
    // them; seen low, the steeper faces turned the Fresnel term from mirror to water and back from one pixel to the next)
    float trueTilt = max(oceanLook2.z * lerp(1.0, 2.0, saturate(-toPixel.y * 2.5)), 0.05);
    calmN = normalize(float3(-ocean.slope.x / trueTilt, 1, -ocean.slope.y / trueTilt));
  }
#endif
#endif
#if DEEP_SEA
  // [deepsea] (Water::deepSea) What the wind does to the sea besides its waves: gusts run over it, each roughening a patch
  // some tens of units wide into small steep waves (it darkens, and glitters), between them it lies smooth and mirrors more;
  // long slicks lie along the wind. The small waves themselves: six trains with sharp crests going roughly downwind, each
  // bent and broken up by a slow noise, left out one by one where a pixel no longer shows them (their slopes' spread is kept
  // for the sky's mirror image and the glint, below).
  float seaGust = 0, seaSpread = 0, seaGlint = 0;
  {
    float2 wind = oceanWind.xy, side = float2(-wind.y, wind.x);
    float2 w = float2(dot(xz, wind), dot(xz, side));
    float g = CloudNoise(float3(w.x * 0.011 - time * 0.055, w.y * 0.017, time * 0.02)) * 0.6 + CloudNoise(float3(w.x * 0.034 - time * 0.11, w.y * 0.05, time * 0.05 + 9)) * 0.4;
    float slick = CloudNoise(float3(w.x * 0.006, w.y * 0.05 + 2 * CloudNoise(float3(w * 0.01, 5)), 3.7 + time * 0.006));  // (they form and go within minutes)
    seaGust = saturate((g - 0.36) * 2.6) * (1 - 0.65 * smoothstep(0.62, 0.8, slick));
    float much = (0.02 + 0.16 * seaGust) * (0.5 + 0.5 * oceanWind.z) * oceanCalm;
    float2 slope = 0;
    float2 q = xz + (float2(CloudNoise(float3(xz * 0.7, time * 0.2)), CloudNoise(float3(xz * 0.7 + 31.7, time * 0.2))) - 0.5) * 1.1;
    static const float turned[6] = {0.25, -0.5, 0.8, -1.05, 0.05, 1.4};
    float k = 3.1;  // (the longest two units from crest to crest, each next one three fifths of it)
    [unroll] for (int i = 0; i < 6; ++i, k *= 1.63) {
      float sn, cs;
      sincos(turned[i], sn, cs);
      float2 way = wind * cs + side * sn;
      float shown = saturate(1.6 - grain * k * 0.55);
      float each = much * (i < 2 ? 0.8 : 1);
      [branch] if (shown > 0) {
        float s, c;
        sincos(dot(q, way) * k - sqrt(9.8 * k) * 0.45 * time + i * 2.1, s, c);
        slope += way * (c * (0.62 + 0.5 * s) * each * shown);  // (steeper before the crest than behind it)
      }
      seaSpread += each * each * 0.5 * (1 - shown);
    }
    N = normalize(N + float3(-slope.x, 0, -slope.y) * lerp(0.6, 1.0, saturate(-toPixel.y * 2.5)));
    // (the far sea is one blue, as before: the gusts' patches lie on the water near enough to show its waves; past it their mean)
    float farOff = smoothstep(300, 900, distance), mean = (0.02 + 0.16 * 0.35) / (0.02 + 0.16 * seaGust);
    seaSpread *= lerp(1, mean * mean, farOff);
    seaGust = lerp(seaGust, 0.35, farOff);
    // (the sun's path by a gust evened out to its mean but for a quarter: by the whole of it the path had grey holes in it at a
    // low sun, where a gust spread the light over more water)
    float even = lerp(0.35, seaGust, 0.25), share = (0.02 + 0.16 * even) / (0.02 + 0.16 * seaGust);
    seaGlint = seaSpread * share * share + 0.004 * even;
  }
#endif
  // near the eye: fine ripples, two sizes of them crossing, which the game's wave textures are too
  // coarse to show (Chris, 2026-10-13: "if you go up close it looks very pixelated"). Each size is
  // left out where it would be finer than about two pixels.
  float2 fine = saturate(1.5 - grain * float2(4.0, 9.0) * 2);
  [branch] if (fine.x > 0) {
    const float e = 0.06;
    float t = time * 0.5;
    float2 q = xz * 4.0 + float2(t, t * 0.7);
    float h = CloudNoise(float3(q, t));
    float2 tilt = float2(CloudNoise(float3(q + float2(e, 0), t)) - h, CloudNoise(float3(q + float2(0, e), t)) - h) * (fine.x * 0.13 / e);
    if (fine.y > 0) {
      // (turned against the first, so that no grid shows)
      float2 r = float2(xz.x * 0.8 - xz.y * 0.6, xz.x * 0.6 + xz.y * 0.8) * 9.0 - float2(t * 1.3, t);
      float g = CloudNoise(float3(r, t * 1.7));
      float2 turned = float2(CloudNoise(float3(r + float2(e, 0), t * 1.7)) - g, CloudNoise(float3(r + float2(0, e), t * 1.7)) - g) * (fine.y * 0.09 / e);
      tilt += float2(turned.x * 0.8 + turned.y * 0.6, -turned.x * 0.6 + turned.y * 0.8);
    }
    N = normalize(N + float3(-tilt.x, 0, -tilt.y) * (0.4 + 0.6 * water.r));
  }
  // rain: every small square of water has a drop falling into it again and again; its ring runs
  // outward, tilting the surface, and the whole surface is roughened
  float rings = 0;
  [branch] if (falling.x > 0 && distance < 220) {
    float2 g = xz * 2.2;
    float2 cell = floor(g);
    float h = CloudHash(float3(cell, 3.1));
    float age = frac(time * (0.8 + h) + h * 9.0);
    float2 from = g - (cell + 0.2 + 0.6 * float2(CloudHash(float3(cell, 6.7)), CloudHash(float3(cell, 11.3))));
    float away = length(from);
    float ring = saturate(1 - abs(away - age * 0.5) * 7) * (1 - age) * step(h, 0.08 + 0.3 * falling.x) * saturate(1 - distance / 220);
#if RAIN_FADE
    // [mirrorgrain] (Water::mirrorGrain 1) the rings (a band about a fifteenth of a unit wide) and the roughening (a noise of
    // nine to a unit) left out where they are finer than about two pixels, as the fine ripples above are: there each pixel
    // took a tilt of its own, a point of mirror or of water at random
    ring *= saturate(1.5 - grain * 2.2 * 7 * 2);
    float roughShown = saturate(1.5 - grain * 9 * 2);
#else
    float roughShown = 1;
#endif
    N = normalize(N + float3(from.x, 0, from.y) * (ring * 0.9 / max(away, 0.05)));
    rings = ring;
    N = normalize(N + float3(CloudNoise(float3(xz * 9, time * 3)) - 0.5, 0, CloudNoise(float3(xz * 9 + 5, time * 3)) - 0.5) * (0.25 * falling.x * roughShown));
  }
#if RIPPLES
  // ripples (ripples.h, World::waterRipples): the field's slopes tilt the surface where it lies (fading out
  // toward its edges) and where its cells are not much finer than a pixel (finer, they would flicker); its
  // height moves the waterline a little, and its steepest crests foam
  float rippleHeight = 0, rippleFoam = 0, shipFoam = 0, shipWaves = 0;
  float2 rippleTilt = 0;
  {
    float2 at = (xz - rippleArea.xy) * rippleArea.z;
    float2 inside = min(at, 1 - at);
    float shown = saturate(min(inside.x, inside.y) * 16) * saturate((rippleArea.w / max(grain, 1e-4) - 0.7) * 2);
    if (rippleLook.w > 0.5) {  // (a view for checking, Ripples::view: red up, blue down, green where it shows)
      float4 r = rippleSurface.SampleLevel(samplerLinearClamp, at, 0);
      return float4(saturate(r.x * rippleLook.w), saturate(shown) * 0.3, saturate(-r.x * rippleLook.w), 1);
    }
    [branch] if (shown > 0) {
      float4 r = rippleSurface.SampleLevel(samplerLinearClamp, at, 0);
      // (steep slopes tilt it less than they are, never more than about 0.4: tilted further, a fresh splash's
      // crater turned toward the horizon and mirrored the bright sky as a white ring)
      rippleTilt = -r.yz * (rippleLook.x * shown / (1 + length(r.yz) * rippleLook.x * 2.5));
      N = normalize(N + float3(rippleTilt.x, 0, rippleTilt.y));
#if MIRROR_CALM_N
      calmN = normalize(calmN + float3(rippleTilt.x, 0, rippleTilt.y));  // [mirrorgrain]
#endif
      rippleHeight = r.x * shown;
      shipWaves = saturate(r.w) * shown;  // [shipwaves] (the surface's fourth part: the ships' share of its slopes, over 1 their foam; 0 without them)
      shipFoam = saturate(r.w - 1) * shown;
      rippleFoam = smoothstep(rippleLook.y, rippleLook.y * 2.5, length(r.yz)) * shown;
    }
  }
#endif
#if SURF
  // [surf] (surf.h, World::surf): the waves running in to the shore, breaking, running up the beach; found where the line
  // of sight meets the water at its level (the sheet lies higher)
  float3 still = i.world + toPixel * ((surfaceColor.w - i.world.y) / min(toPixel.y, -1e-3));
  SurfHere surf = SurfAt(still.xz, grain, surfaceColor.w, mapSize.xy, surfArea, surfLook, surfLook2);
  // (its tilt is overdone for the view from above, as the swell's; seen at a low angle, toward the horizon, the waves
  // show by themselves, and overdone they lay as dark ruled bands along the shore)
  N = normalize(N + float3(surf.tilt.x, 0, surf.tilt.y) * lerp(0.4, 1.0, saturate(-toPixel.y * 2.5)));
#if MIRROR_CALM_N
  calmN = normalize(calmN + float3(surf.tilt.x, 0, surf.tilt.y) * lerp(0.4, 1.0, saturate(-toPixel.y * 2.5)));  // [mirrorgrain]
#endif
  [branch] if (surfLook3.x > 0.5 && surfLook3.x < 2.5) return float4(SurfView(still.xz, surf, surfArea, surfLook3.x), 1);  // (Surf::view; [shore] 3: WetBeach)
#endif
#if OCEAN
  // [bigtest] (Ocean::glitter) the slopes the sun's glint is worked out from: the waves' own, not the steeper ones drawn for
  // the eye (OceanAt was given `tilt`: their mean slope and their spread are taken back to the true ones; the finer ripples,
  // the rain's and the surf's tilt stay as they are), and how much they change across the pixel (their change to the next
  // pixel, ddx and ddy, as a spread of slopes over a footprint of about a pixel: Kaplanyan's and Tokuyoshi's way of keeping
  // a narrow highlight from flashing on single pixels), at most kGlitterMost. Taken here, before any pixel can be left out.
  float glintTilt = 1;
  float2 glintBack = 0;
  float3 glintWide = 0;
  if (oceanLook3.z > 0.5) {
    glintTilt = max(oceanLook2.z * lerp(1.0, 2.0, saturate(-toPixel.y * 2.5)), 0.05);
    glintBack = ocean.slope * (1 - 1 / glintTilt);
    float2 seen = -N.xz / max(N.y, 0.05) - glintBack;
    float2 sx = ddx(seen), sy = ddy(seen);
    glintWide = float3(sx.x * sx.x + sy.x * sy.x, sx.y * sx.y + sy.y * sy.y, sx.x * sx.y + sy.x * sy.y) * kGlitterFootprint;
    glintWide *= min(1, kGlitterMost / max(max(glintWide.x, glintWide.y), 1e-8));  // (scaled whole: it stays a spread)
  }
#endif
#if RAYS && MIRROR_FINE
  // [mirrorfine] (Water::mirrorFine, built in as MIRROR_FINE; the rays' mirror image, below) How much the mirrored ray's
  // height over the horizon changes from this pixel to the next, as a lean of the surface toward the eye: the calmed lean's own change (the waves
  // from row to row of the picture: mirrorStep.x) and half the line of sight's (a mirror raises the ray by twice its lean:
  // mirrorStep.y). Taken here, before any pixel can be left out.
  float2 mirrorToEye = normalize(-toPixel.xz + 1e-6);
  float2 mirrorStep = 0;
  {
    float2 lean = float2(0.3 * dot(N.xz, mirrorToEye) / max(N.y, 0.05), 0.5 * asin(saturate(-toPixel.y)));
    mirrorStep = abs(ddx(lean)) + abs(ddy(lean));
  }
#endif

  // the light on the water
  float shadow = SunShadow(i.world, float3(0, 1, 0)) * CloudShadow(i.world);
  float3 sunLight = SunOnWater();
  float3 skyLight = skyZenith.w > 0.5 ? SkyAmbient(float3(0, 1, 0)) : sunLight * 0.3;
  float3 light = skyLight + sunLight * (saturate(sunDirection.y) * 0.6 * shadow);
#if RIPPLES
  // (the ripples' relief in the sun: their sides toward it a little brighter, those away from it darker; from the
  // game's height, looking down into the water, this is most of what shows of them)
  // ([shipwaves] the ships' part of them stronger, and under a storm's clouds too, by the sky's brighter side; `overcast`:
  // the clouds' shadow alone, under a closed sky: not a hull's or a cliff's on a fair day)
  float shipRelief = shipWaves * (1 - 0.75 * shipFoam), overcast = 0;
  float sunny = shadow;
  [branch] if (shipWaves > 0 || shipFoam > 0) {  // (in a branch: without ships' waves the same numbers to the last bit)
    overcast = (1 - CloudShadow(i.world)) * smoothstep(0.6, 0.9, skyClouds.x);
    sunny = shadow * (1 + 1.5 * shipRelief) + overcast * 3.0 * shipRelief;
  }
  light *= 1 + clamp(dot(rippleTilt, normalize(sunDirection.xz + 1e-5)) * saturate(sunDirection.y * 4) * sunny, -0.45, 0.45);
#endif
  // [relief] (Ocean::relief: oceanLook5.x) the water's own colour lit by the waves' faces: those toward the sun (by night the
  // moon) take more of its light and those away from it less (the cosine on the face, `relief` of the way from the level
  // water's), the sky's light a little more on the side it comes from; on the whole as before. From above nothing else showed
  // the waves when the sun was low or behind a cloud: the sky's mirror image is a fiftieth of what is seen there, and a low
  // sun's glint cannot reach an eye looking down (Chris's second test, 2026-11-04: "Can't even tell its water").
  float3 bodyLight = light;
#if OCEAN
  [branch] if (oceanLook5.x > 0) {
    float3 face = normalize(float3(-ocean.slope.x, 1, -ocean.slope.y));
    float sunFace = lerp(saturate(sunDirection.y), saturate(dot(face, sunDirection)), oceanLook5.x);
    float skyFace = oceanLook5.x * 0.5 * clamp(dot(face.xz, normalize(sunDirection.xz + 1e-5)), -0.5, 0.5);
    bodyLight += skyLight * skyFace + sunLight * ((sunFace - saturate(sunDirection.y)) * 0.6 * shadow);
  }
#endif
  // lamps and flashes near the water: their light on its body and foam, and their glint on its waves
#if RAYS
  rayLightsAtMost = 2;  // (two rays for the small lights' shadows on the water; lighting.h, SmallLightsTraced)
#endif
  float3 lamps = SmallLights(i.world, N, -toPixel, float3(0.5, 0.5, 0.5), float3(0.04, 0.04, 0.04), 0.0016, 0.1, saturate(dot(N, -toPixel)) + 1e-4);

  // what is behind, straight on and bent by the waves; the bending is left out where it would
  // bring in something that stands in front of the water
  float3 bed = WorldAt(i.position.xy, depthBehind);
  // how high the water stands here just now, against the sheet: where the bed is higher, the
  // water has run back from it (the waterline moves up and down the shore with the swell)
  // (and unevenly, by the foam's own lace: a waterline is never a ruled line)
  float lace = Lace(xz + N.xz * 0.12, grain);
#if RIPPLES
  float level = clamp(swell.x * 1.2 + (lace - 0.5) * 0.05 + rippleHeight * rippleLook.z, -kRise, kRise) - kRise;
#else
  float level = clamp(swell.x * 1.2 + (lace - 0.5) * 0.05, -kRise, kRise) - kRise;
#endif
#if SURF
#if WINTER
  // [surf] (the waves near the shore and their run-up; [groundfix] none where winter's ice lies along the shore: it lies
  // still at the water's level, and the run-up slid the waterline in under its rim and out over the beach past it)
  level += surf.lift * (1 - WinterShare(xz));
#else
  level += surf.lift;  // [surf] (the waves near the shore and their run-up)
#endif
#endif
#if LIFT
  level *= 1 - i.rest.z;  // [lift] (where the surface is lifted it is where it lies)
#endif
  float deep = i.world.y + level - bed.y;
  // [m4shore] the depths a pixel takes in (taken here, while every lane of the quad is still here: the shore's band below)
#if BED_LIGHT
  float bedAcross = max(length(ddx(bed.xz)), length(ddy(bed.xz)));  // [bedlight] (taken here, while every lane of the quad is still here)
#endif
  float spanDeep = min(abs(ddx(deep)) + abs(ddy(deep)), 2.0);
#if SURF_WET
  // [shore] (ground the water has run back from just now: the beach the surf wets, with World::waterDetail)
  [branch] if (deep <= 0) return WetBeach(i.position.xy, bed, grain, coverage);
#endif
  if (deep <= 0) {
    coverage = 0;
    discard;
  }
#if SURF
  // [surf] (with the sheet higher, a sample of the land just above the water passed the test at the start: only the
  // samples whose ground the water covers now are kept, so that the waterline's edge stays where it was)
#if SURF_WET
  // ([flatbeach] on a map with wide flat beaches (Surf::GroundBand) also those whose ground stands a hand's breadth out of it:
  // left out they showed the dry sand, which nothing wets there, as a pale line between the water and the wet beach)
  const float dryOut = shore.z < 0.1 ? -(0.1 + grain * 0.5) : 0;
#else
  const float dryOut = 0;
#endif
  [unroll] for (int k = 0; k < SAMPLES; ++k)
    if ((coverage >> k) & 1u) {
      if (i.world.y + level - WorldAt(i.position.xy, SCENE_DEPTH(pixel, k)).y <= dryOut) coverage &= ~(1u << k);
    }
  if (coverage == 0) discard;
#endif
#if WINTER
  // winter water (winter_water.h): slush and thin ice along the shore, on which the waves are stilled
  WinterIce ice = WinterShore(xz, bed.y, water.r, grain, lace);
  N = normalize(lerp(N, float3(0, 1, 0), ice.calm));
#if MIRROR_CALM_N
  calmN = normalize(lerp(calmN, float3(0, 1, 0), ice.calm));  // [mirrorgrain]
#endif
#endif
  float2 uv = i.position.xy * viewport.zw;
  float2 bent = uv + N.xz * (0.035 * saturate(deep * 1.5) / (1 + distance * 0.02));
  // (above water) The bent place is given up where it is off the picture, where something stands in front of the water
  // there, and where what the picture shows there is above the water: the far shore's sand, a hull's side over its
  // waterline, a pier. That was taken for the bed and laid under the water, a fringe of the shore's or the hull's colour
  // in the water beside it, moving with the waves. (The picture's edge is tested before the depth is read.)
  float depthBent = depthBehind;
  float3 bedBent = bed;
  bool bends = all(bent >= 0) && all(bent < 1);
  if (bends) {
    depthBent = SCENE_DEPTH(int2(bent * viewport.xy), 0);
    bedBent = WorldAt(bent * viewport.xy, depthBent);
    bends = depthBent <= i.position.z && bedBent.y <= i.world.y + level;
  }
  if (!bends) {
    bent = uv;
    depthBent = depthBehind;
    bedBent = bed;
  }
  float through = min(length(bedBent - i.world), 80);
  float deepBent = max(i.world.y + level - bedBent.y, 0);
  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb;
#if SURF_WET
  float wetEdge = 1;  // [flatbeach] (how dark the sand is that the last of the water thins out to, below)
#endif
  // [bigtest] (Water::shoreSoak, with World::waterDetail) the bed under the shallows soaked as the beach the waves wet just
  // above it (Chris's big test, 2026-11-01: "zooming close to water seems like its floating"): the ground's pass darkens the
  // wet band over the water's level (terrain.cpp: albedo times 0.6) and, with the surf, WetBeach an exposed beach darker
  // again (0.48), but under the water the bed kept its dry sand's colour, so that past the dark band the shallows came up
  // bright again: a sheet lying over the beach, its shadow along its edge. Soaked as much at the waterline, going over to
  // the bed as before by kSoakDepth of water (the shallows' colours farther out as Chris chose them); only the map's own
  // ground (what stands in the water off it, a rock or a hull, as it was).
  [branch] if (shore.x > 0.5 && groundInfo.y > 0.5) {
#if LIFT
    float soakGround = OceanGround(bedBent.xz, mapSize.xy);
#else
    float soakGround = groundInfo.x > 0 ? GroundTop(bedBent.xz) : bedBent.y;
#endif
    float onBed = saturate(1 - (bedBent.y - soakGround - 0.15) / 0.3);
    float soakDeep = deepBent;
#if SURF_WET
    float soaked = lerp(0.6, 0.48, SurfOpen(surfField.SampleLevel(samplerLinearClamp, (bedBent.xz - surfArea.xy) * surfArea.zw, 0).a) * surfLook3.y);
#else
    float soaked = 0.6;
#endif
    // [soakfix] (Water::soakFixed: shore.x 2) its depth from the map's own ground under the place the eye sees there, not
    // from the ground as drawn (its level of detail by the camera's distance moved it by tenths of a unit, and with it where
    // the soak ended, along the whole shore at once as the camera moved); what stands off that ground by more than the drawn
    // ground can lie off it (half a unit) left as it is. The ground's pass has soaked the bed to its wet band's 0.6 already
    // (terrain.cpp): here only an exposed beach's darker soak over that.
    [branch] if (shore.x > 1.5) {
      soakGround = groundInfo.x > 0 ? GroundUnder(bedBent.xz) : bedBent.y;
      soakDeep = max(i.world.y + level - soakGround, 0);
      onBed = saturate(1 - (bedBent.y - soakGround - 0.5) / 0.4);
#if SURF_WET
      // [flatbeach] (Surf::GroundBand: the ground's pass has soaked nothing near the water's level there) the sand the waves run
      // over as wet as WetBeach has it beside them, over what the ground's band laid (its formula); else a pale line along the
      // waterline
      [branch] if (shore.z < 0.1) {
        float had = lerp(1, 0.6, saturate(1 - (soakGround - shore.y + (CloudNoise(float3(bedBent.xz * 0.7, 2.5)) - 0.5) * shore.z * 0.8) / shore.z) *
                                     (1 - smoothstep(0, kSoakDepth, shore.y - soakGround)));
        float want = lerp(1, soaked, SurfWetAt(bedBent.xz, soakGround, surfaceColor.w, mapSize.xy, surfArea, surfLook, surfLook2).wet * surfLook3.y);
        soaked = wetEdge = min(want, had) / had;
      } else
#endif
      soaked /= 0.6;
    }
    under *= lerp(1, soaked, onBed * (1 - smoothstep(0, kSoakDepth, soakDeep)));
  }

  // the bright net on a shallow bed in sunlight
#if BED_LIGHT
  // [bedlight] the light as the waves over it throw it there (bed_light.h: 1 on average), softened by the sun's own width the
  // deeper it falls, gone over to its average where a pixel takes in many of its lines and at its picture's edge
  [branch] if (oceanMore.w > 0) {
    float2 at = (bedBent.xz - oceanLook5.zw) * oceanMore.w;
    float2 inside = min(at, 1 - at);
    float2 out2 = max(-bedBent.xz, bedBent.xz - mapSize.xy);
    float texel = 1 / 1024.0, across = bedAcross;
    // (as much of it as the waves over it are: a lake's are low; none past the map, whose ground the rays do not know)
    float shown = saturate(min(inside.x, inside.y) * 10) * saturate(2 - across * 1.6) * (0.3 + 0.7 * water.r) * saturate(1 - max(out2.x, out2.y) / 4);
    [branch] if (shown > 0) {
      float wide = max(texel * 0.6, max(deepBent * 0.012, across * 0.35) * oceanMore.w);
      float net = 0;
      net += bedLight.SampleLevel(samplerLinearClamp, at + float2(0.92, 0.38) * wide, 0);
      net += bedLight.SampleLevel(samplerLinearClamp, at + float2(-0.38, 0.92) * wide, 0);
      net += bedLight.SampleLevel(samplerLinearClamp, at + float2(-0.92, -0.38) * wide, 0);
      net += bedLight.SampleLevel(samplerLinearClamp, at + float2(0.38, -0.92) * wide, 0);
      net = net * 0.25 - 1;
      // (the light from the whole sky falls evenly: the sun's share of what lights the bed)
      under *= 1 + net * 0.75 * exp(-deepBent * 0.12) * shown * shadow * saturate(sunDirection.y * 3);
    }
  }
#else
  float2 q = bedBent.xz;
  float n1 = CloudNoise(float3(q * 1.3 + time * 0.30, time * 0.25));
  float n2 = CloudNoise(float3(q * 1.3 - time * 0.25 + 7, time * 0.20 + 3));
  float net = pow(saturate(1 - abs(n1 - n2) * 5), 4);
  float netStrength = 0.6;
#if LOW_SHORE
  // [lowshore] (without World::waterDetail: a net of cells, as the light under waves makes, their edges bright and drifting, in
  // place of one noise's level lines, which lay on the bed as loose scribbles)
  [branch] if (shore.x <= 0.5) net = BedCells(q * 0.55 + (n1 - 0.5) * 0.9, time * 0.55), netStrength = 0.34;
#endif
  [branch] if (shore.x > 0.5) {  // (World::waterDetail: a sharper net, a finer one over it, stronger)
    float n3 = CloudNoise(float3(q * 3.1 + time * 0.45 + 13, time * 0.35 + 5));
    float n4 = CloudNoise(float3(q * 3.1 - time * 0.40 + 29, time * 0.30 + 9));
    net = pow(saturate(1 - abs(n1 - n2) * 7), 3) + 0.5 * pow(saturate(1 - abs(n3 - n4) * 7), 3);
    netStrength = shore.w;
  }
  under *= 1 + net * netStrength * saturate(deepBent * 3) * exp(-deepBent * 0.35) * shadow * saturate(sunDirection.y * 3);
#endif

  // what the water takes from it, and the water's own colour in its place. The numbers are the
  // depth colours Chris chose on the remastered Seton's (the visuals track's water ramp, put on
  // record in its reply, section 15): red is gone after about 3 of depth, green after 8, blue
  // after 10; the bed is hidden by 1 - exp(-depth / 7.5); the water itself goes from a turquoise
  // over the shallows to a deep navy
  float3 kept = exp(-through * float3(1 / 3.0, 1 / 8.0, 1 / 10.0));
  float hidden = 1 - exp(-through / 7.5);
  float3 own = lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), saturate(1 - exp(-through / 5.0)));
#if WINTER
  WinterColours(through, under, kept, hidden, own);  // (winter water: the cold palette, by how far winter has come)
#endif
#if LIFT
  // [hulls] a riding ship's hull below its waterline is hidden by the water before it within a hand's breadth, going over to
  // the colour the sea round it shows (the bed's rule above hides a hull just under the surface hardly at all: a pale, clear
  // strip of water along its bottom edge read as a ship floating on the water). Only by a riding hull's waterline (the
  // hulls' list, OceanHullAt): a submarine under the surface, or a rock, keeps the bed's rule, seen through the water as
  // in the original
  OceanHullNear hull = OceanHullAt(xz);
  {
    float ground = OceanSeaGround(bedBent.xz, mapSize.xy);  // [seastrip]
    float standing = saturate((bedBent.y - ground - 0.5) / 0.4) * saturate((surfaceColor.w - ground - 0.6) / 1.5) *
                     saturate(1 - OceanHullAt(bedBent.xz).away / 0.3);  // (what lies behind the water is a riding hull's)
    float murk = standing * (1 - exp(-through / 0.12));
    hidden = lerp(hidden, 1, murk);
    own = lerp(own, lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), 0.97), standing);
  }
#endif
#if DEEP_SEA
  // [deepsea] The water's own colour by the wave it is seen in: a crest is thin, and light comes through it (greener and
  // brighter); a trough lies deep in the water round it. And under foam and round a breaking crest the water is full of air:
  // milky turquoise, longest where it was churned most.
  {
    float high = clamp(ocean.height / max(oceanLook2.x * 0.5, 1e-3), -1, 1.4), sea = saturate(deep / 3) * oceanCalm;
    float thin = saturate(high) * saturate(high) * saturate(0.35 + 4 * dot(N.xz, -toPixel.xz));
    own = lerp(own, float3(0.012, 0.30, 0.30), 0.30 * thin * sea);
    own *= (1 + 0.22 * high * sea) * lerp(1.05, 0.82, seaGust * sea);
    float air = saturate(ocean.foam * 1.3) * sea;
    own = lerp(own, float3(0.07, 0.42, 0.40), 0.34 * air * air * oceanLook.z / (1 + oceanLook.z));
    hidden = lerp(hidden, 1, 0.5 * air * air);
  }
#endif
  own *= 1 + planetWater.rgb;  // [planet]
  float3 color = lerp(under * kept, own * (bodyLight + lamps) * 0.6, hidden);  // ([relief] bodyLight)

  // foam: at the shore and round what stands in the water. Thick at the waterline and thinning to
  // lace over the first half unit of depth; fronts of it run in toward the land, broken by the
  // same lace; and the waves' crests
  float edge = saturate(1 - deep / 0.5);
  float edgeBase = edge, edgeKept = 1;  // [m4shore] (the band by depth alone, and what of it is kept: the shore, hulls, what floats)
  bool bandHere = deep - spanDeep * 0.5 < 0.5;  // [m4shore] (where the band averaged over the pixel reaches)
  // [m4flat] the band is the shore's: where no shore is near, none. Over a wide flat bed lying just under the water (Mission 4's
  // eastern flats, 0.2 under it for hundreds of units) the depth alone made all of it the shore's last half unit, and the
  // swell, moving the waterline, drew its own crests on it as ruled white stripes. How far the waterline is: the still
  // water's depth over the map's ground by how steeply that ground rises here (the steeper side, two units each way, so that
  // a sandbar's crest keeps its band); within 8 units of it the band as before (every beach steeper than 1 in 16 keeps it
  // whole), gone by 16. Only where what shows is the map's own ground, inside the map: round what stands in the water (a
  // rock, a wreck, a unit wading) and on the surround's shores the band stays as it was.
  float shoreNear = 1;
  [branch] if (bandHere && groundInfo.x > 0 && all(bed.xz >= 0) && all(bed.xz <= mapSize.xy)) {
    float2 at = bed.xz;
    float g = GroundUnder(at);
    float onGround = saturate(1 - (bed.y - g - 0.5) / 0.4);
    [branch] if (onGround > 0) {
      float2 ahead = float2(GroundUnder(at + float2(2, 0)), GroundUnder(at + float2(0, 2))) - g;
      float2 back = g - float2(GroundUnder(at - float2(2, 0)), GroundUnder(at - float2(0, 2)));
      float rise = length(max(abs(ahead), abs(back))) / 2;
      shoreNear = lerp(1, saturate(2 - (surfaceColor.w - g) / max(rise, 1e-4) / 8), onGround);
      edge *= shoreNear;
      edgeKept *= shoreNear;
    }
  }
#if LIFT
  // [hulls] (none of this even band, nor its fronts, along a hull in the open sea: its own wash, below, rides with the waves;
  // a still pad of white the hull's width read as the hull floating on it)
  float openHull;
  {
    // ([seastrip] past the edge the surround's ground; without a surround the edge's held, as before: the mirrored shores have no
    // band toned down for them, [surshore], and would get it whole)
    float ground = gridInfo.w > 0 ? OceanSeaGround(bed.xz, mapSize.xy) : OceanGround(bed.xz, mapSize.xy);
    openHull = saturate((bed.y - ground - 0.5) / 0.4) * saturate((surfaceColor.w - ground - 0.6) / 1.5);
    edge *= 1 - openHull;
    edgeKept *= 1 - openHull;
  }
#else
  // [floatfoam] (nor where what lies behind the water stands well off the map's ground in water deep enough to float in:
  // the floats under an amphibious unit afloat, a hand's breadth under the surface, read as a shore all over and showed as
  // flat white blocks. Only under what floats, the units in the water (Water::AddAfloat): a rock keeps its band, and so
  // does a shore of the map's own, the ground there being as high as what shows; a unit wading ashore keeps it too, the
  // water being shallow there)
  float openHull = 0;
  [branch] if (bandHere && afloatCount.x > 0 && groundInfo.x > 0) {
    openHull = UnderAfloat(bed.xz);
    [branch] if (openHull > 0) {
      float ground = GroundTop(bed.xz);
      openHull *= saturate((bed.y - ground - 0.5) / 0.4) * saturate((surfaceColor.w - ground - 0.6) / 1.5);
      // (a hull going up through the surface keeps the thin line of foam along its waterline: its last hand's breadth)
      [branch] if (openHull > 0) openHull *= 1 - ThroughSurface(bed, surfaceColor.w) * saturate(1.5 - deep / 0.1);
    }
    edge *= 1 - openHull;
    edgeKept *= 1 - openHull;
  }
#endif
  // (how much of the lace is foam: nearly all of it only in the last hand's breadth of water)
  // [m4shore] the band and its last hand's breadth as much as a pixel holds of them: each averaged over the depths the pixel
  // takes in (none past the waterline, where the ground shows). From far up the band's half unit of depth lay within one
  // pixel, drawn whole there: a thin white line along where the water met the ground's triangles, a staircase along every
  // shore (Chris, 2026-12-18, Mission 4 from the whole-map view). Close by a pixel holds a sliver of depth, as before; where
  // the depth jumps within a pixel (a rock, a cliff or a hull standing in the water, seen from a distance) the ring round it
  // is as faint as the little of the pixel it covers.
  float bandCube = edgeBase * edgeBase * edgeBase, bandLine = saturate(1 - deep / 0.05);
  {
    float lo = deep - spanDeep * 0.5, hi = deep + spanDeep * 0.5;
#if SURF && SAMPLES > 1
    lo = max(lo, 0);  // (the samples over the land are dropped already, above: the coverage says how much of it is water)
#endif
    [branch] if (hi - lo > 1e-3) {
      bandCube = (pow(saturate(1 - 2 * lo), 4) - pow(saturate(1 - 2 * hi), 4)) / (8 * (hi - lo));
      float2 y = clamp(float2(lo, hi), 0, 0.05);
      y -= y * y / 0.1;
      bandLine = (y.y - y.x) / (hi - lo);
    }
  }
  float much = edgeKept * edgeKept * edgeKept * bandCube * 0.6 + bandLine * 0.3 * shoreNear;  // ([m4flat] its last hand's breadth too)
  much *= 1 - openHull;  // [hulls] ([floatfoam] and what floats on the still water)
#if SURF
  // [coast] at the map's own shores the surf's waves draw the white water (surf.h, SurfAt): of this even band along the
  // waterline only what the last wave left stays (surf.lap: little where the water is calm or sheltered); round what
  // stands in the water (higher than the map's ground) it stays as it was
  float shoreLap = lerp(surf.lap, 1, smoothstep(0.3, 0.8, bed.y - surf.ground));
  // [surshore] past the map's edge the surf's field does not reach: its lap goes back to 1 over sixteen units and the
  // field's ground there is not the ground's, so the water's own even band of foam stood whole along a sculpted
  // surround's shores, a hard white ribbon along the stepped waterline beside the map's soft surf (the scan of
  // 2026-11-11: the west lake's rim white in its outside half). With a sculpted surround (surfLook3.z, Surf::outsideLap)
  // the shores out there keep a sheltered shore's lap.
  [branch] if (surfLook3.z > 0) {
    float2 within = min(still.xz, mapSize.xy - still.xz);
    shoreLap = lerp(shoreLap, surfLook3.z, saturate(-min(within.x, within.y) / 16));
  }
  much *= shoreLap;
#elif LOW_SHORE
  // [lowshore] without the surf nothing brings white water to the shore: the even band along the waterline, and round what stands
  // in the water, as a sheltered bay keeps it, in patches that come and go. (At its full strength it was a hard white line drawn
  // round every river, rock and building's pad: what Low and Medium showed, the surf being off there)
  float shoreLap = 0.16 + 0.42 * smoothstep(0.45, 0.8, CloudNoise(float3(xz * 0.22, time * 0.12)));
  much *= shoreLap;
#endif
  // (open water, away from every shore: only wisps of it are left, soft at their edges, on the
  // swell's crests and near the eye; from far up the sea is one blue - Chris, 2026-10-13: "too
  // sparkly ... the white should blend in more")
  float open = saturate(1 - much * 8);
  float shipWhite = 1;  // [shipwaves] (fresh from the screws it stands out of a storm's old grey foam)
#if OCEAN
  float wisps = 0;  // [ocean] (its own whitecaps and their streaks instead: below)
#else
  float wisps = 0.3 * saturate(swell.x * 9 + 0.3) * saturate(1.2 - distance / 150);
#endif
  float foam = smoothstep(1.05 - much * 1.1 - 0.04 * open, 1.30 - much * 1.1 + 0.14 * open, lace + 0.42) * (0.55 + 0.45 * edge) * lerp(1, wisps, open);
  float fronts = pow(saturate(sin(deep * 20 - time * 1.5 + lace * 3.0) * 0.5 + 0.5), 5) * edge;
#if SURF || LOW_SHORE
  fronts *= shoreLap;  // [coast] (its fronts as well: the surf's waves run in there)
#endif
  foam = saturate(foam + fronts * smoothstep(0.42, 0.66, lace) * 0.55 + crest * saturate(swell.x * 14 + 0.25));
#if LOW_SHORE
  // (between the patches none at all: what was left of it there stood as a row of dashes, a pixel each, along the waterline)
  foam *= lerp(1, smoothstep(0.16, 0.32, shoreLap), edge);
#endif
#if RIPPLES
  foam = saturate(foam + rippleFoam * smoothstep(0.35, 0.7, lace) * 0.35);
  // [shipwaves] what ships leave white: a web of fine threads where the foam was made, closed while it is fresh, wider and
  // thinner meshed as it ages, over a faint milkiness of the air still in the water
  [branch] if (shipFoam > 0.01) {
    float2 q = xz + N.xz * 0.12;
    float t = time * 0.15;
    float3 fine = saturate(1.5 - grain * float3(8, 18, 40));
    q += (float2(CloudNoise(float3(q * 1.3, t)), CloudNoise(float3(q * 1.3 + 8.7, t))) - 0.5) * 0.7;  // (no even mesh)
    float3 web = 1 - saturate(abs(float3(CloudNoise(float3(q * 3.7, t)) - CloudNoise(float3(q * 3.7 + 17.3, t)),
                                         CloudNoise(float3(q * 9.1, t * 2)) - CloudNoise(float3(q * 9.1 + 5.1, t * 2)),
                                         CloudNoise(float3(q * 21.0, t * 3)) - CloudNoise(float3(q * 21.0 + 9.4, t * 3)))) * float3(2.6, 3.0, 3.0));
    float threads = dot(lerp(0.5, web, fine), float3(0.36, 0.36, 0.28));
    // (thick in one place, thin in the next: it was churned up in gouts, not laid by a brush)
    float much = saturate(shipFoam * 1.05 * lerp(0.45, 1.40, CloudNoise(float3(xz * 0.9, t * 0.5))));
    float open = 1 - 0.80 * much;
    foam = saturate(foam + smoothstep(open - 0.12, open + 0.42, threads) * (0.18 + 0.56 * much) + much * much * 0.08);
    shipWhite = 1 + 0.9 * much * overcast * saturate(sunDirection.y * 4);
  }
#endif
#if OCEAN
  // [ocean] the whitecaps where the waves fold, and the foam they leave drifting downwind ([whitecaps] ocean.h,
  // OceanWhitecaps: the crest's hard edge, the fresh foam, the residue torn into streaks and lace; laid over below)
  float2 caps = OceanWhitecaps(ocean, xz, ddx(xz), ddy(xz), lace);
#endif
#if SURF
  // [surf] its white water, broken by the lace; thinned where something stands in it higher than the map's ground (a
  // unit wading ashore keeps its outline)
  foam = saturate(foam + SurfFoam(surf, lace) * (1 - smoothstep(0.6, 1.2, bed.y - surf.ground)));
#endif
#if WINTER
  // (winter water: the foam greyer, none on the ice and slush, which lie over the water)
  foam *= 1 - ice.cover;
  float3 foamLight = (light + lamps) * (0.85 * (1 - 0.3 * winterWater.x));
  [branch] if (shipWhite > 1) foamLight *= shipWhite;
  color = lerp(color, foamLight, foam * 0.94);
  color = lerp(color, ice.albedo * (light + lamps), ice.cover);
#else
  float3 foamLight = (light + lamps) * 0.85;
  [branch] if (shipWhite > 1) foamLight *= shipWhite;
  color = lerp(color, foamLight, foam * 0.94);
#endif
#if OCEAN
  // [whitecaps] (white where fresh, greyer as it ages; nothing mirrored and no glint where it lies). Lit as the matt white it
  // is, by the whole of the sun on the wave's face under it (the water's own light takes the sun at 0.6: its body
  // scatters less of it back), so that a crest's side toward the sun stands out bright and its lee side greyer.
  {
    float3 face = normalize(float3(-ocean.slope.x, 1, -ocean.slope.y));
    float3 capsLight = skyLight + sunLight * (saturate(dot(face, sunDirection)) * shadow) + lamps;
    color = lerp(color, capsLight * caps.y, caps.x);
  }
  foam = 1 - (1 - foam) * (1 - caps.x);
#endif
#if LIFT
  // [hulls] where the waves meet a hull (Ocean::AddHull): a broken white wash along its waterline, wider and whiter where the
  // water stands higher against the hull just now (a short wave running along it, the bob's long waves being the hull's own
  // rise), the rougher the sea, and at its bow the faster it goes; torn by the lace, lit as the whitecaps
  [branch] if (hull.away < 1.5) {
    float rough = oceanWind.z;
    float excess = saturate((i.world.y - hull.waterline) / max(oceanLook2.x * 0.2, 0.02));
    float run = saturate(hull.speed / 4);
    float bow = saturate(hull.along * 2.5 - 1.5);
    float width = (0.025 + 0.06 * rough + 0.04 * run + 0.10 * bow * run) * (1 + 1.2 * excess);
    float d = max(hull.away, 0) / width;
    float body = 1 - smoothstep(0.2, 1, d);
    // (torn finer than the lace: a noise drifting along with the water, its grain about a tenth of a unit, left at its mean
    // where a pixel takes in more)
    float fine = CloudNoise(float3(xz * 9 + oceanWind.xy * time * 0.6, time * 0.8));
    fine = lerp(0.5, fine, saturate(1.5 - grain * 18));
    float torn = smoothstep(0.5, 0.72, lace * 0.5 + fine * 0.5 + 0.18 * (1 - d) - 0.08 + 0.15 * excess);
    // (most where the waves run against it, its side toward the wind's sea, and at its bow under way; least in its lee and
    // at its stern, where its wake takes over)
    float windward = saturate(-dot(hull.outward, oceanWind.xy) * 1.5 + 0.2);
    float stern = saturate(-hull.along * 2.5 - 1.5);
    float wash = body * torn * saturate(0.2 + 0.6 * rough * windward + 0.8 * bow * run + 0.5 * excess) * (1 - 0.7 * stern);
    // [livewash] (Ocean::liveWash) measured from the hull as seen, thin, torn and moving (LiveWash, above)
    [branch] if (oceanMore.y > 0.5) wash = LiveWash(hull, i.world, grain, lace, rough, run, bow, stern, windward);
    float3 face = normalize(float3(-ocean.slope.x, 1, -ocean.slope.y));
    float3 washLight = skyLight + sunLight * (saturate(dot(face, sunDirection)) * shadow) + lamps;
    color = lerp(color, washLight * 0.9, wash * 0.95);
    foam = max(foam, wash);
  }
  // [foamwake] the hulls' own wakes near them, from the visuals track's sheet (with the foam patches), torn a little by the lace
  [branch] if (oceanLook4.w > 0 && oceanLook4.z > 0) {
    float wake = OceanHullWake(xz, grain) * oceanLook4.w * lerp(0.75, 1, lace);
    [branch] if (wake > 0.002) {
      float3 face = normalize(float3(-ocean.slope.x, 1, -ocean.slope.y));
      float3 wakeLight = skyLight + sunLight * (saturate(dot(face, sunDirection)) * shadow) + lamps;
      color = lerp(color, wakeLight * 0.9, saturate(wake) * 0.95);
      foam = max(foam, saturate(wake));
    }
  }
#endif
  color += lamps * 0.35;
  color += light * (rings * 0.04);

#if OCEAN
  // [ocean] the glow through the crests: looking toward a low sun, the light that comes through the thin tops of the waves
  // (the higher above the sea's mean a crest stands, the more), tinted by the water it passes through
  {
    float2 sunWay = normalize(sunDirection.xz + 1e-5), lookWay = normalize(toPixel.xz + 1e-5);
    float toward = saturate(dot(lookWay, sunWay));
    float up = saturate(ocean.height / max(oceanLook2.x * 0.6, 1e-3));
    // (seen from the side, through the crest's face turned toward the eye; from above none shows)
    float face = saturate(dot(N.xz, -lookWay) * 6);
    float glow = oceanLook.y * toward * toward * toward * up * up * face * saturate(1 - -toPixel.y * 2) * saturate(1.2 - sunDirection.y * 1.5) *
                 saturate(sunDirection.y * 6) * shadow;
    color += float3(0.027, 0.672, 0.604) * (1 + planetWater.rgb) * sunLight * (glow * 0.35 * (1 - foam));
  }
#endif
  // the mirror: the sky, and what the picture shows that way
  float3 R = reflect(toPixel, N);
  R.y = max(R.y, 0.02);
  R = normalize(R);
#if DEEP_SEA
  // [deepsea] the sky as the pixel's whole water mirrors it: off four leans spread about its own by the slopes too small for
  // the pixel (one lean mirrored one spot of sky: flat patches with outlines)
  float3 skyMean = 0;
  {
    float lean = sqrt(max(0.5 * (ocean.spread.x + ocean.spread.y) + seaSpread, 0)) * 0.6;  // (less than the slopes say: the whole of it greyed the sea seen low)
    [unroll] for (int m = 0; m < 4; ++m) {
      float2 way = float2(m == 0 ? 1 : m == 1 ? -1 : 0, m == 2 ? 1 : m == 3 ? -1 : 0);
      float3 r = reflect(toPixel, normalize(N + float3(way.x, 0, way.y) * lean));
      r.y = max(r.y, 0.02);
      skyMean += skyZenith.w > 0.5 ? ComputedSky(normalize(r)) : 0;
    }
    skyMean *= 0.25;
  }
  float3 mirror = skyZenith.w > 0.5 ? skyMean * PlanetMirror() : ToLinear(sky.Sample(samplerLinear, R).rgb) * (lightMultiplier * modern.x * 0.5);
#else
  float3 mirror = skyZenith.w > 0.5 ? ComputedSky(R) * PlanetMirror() : ToLinear(sky.Sample(samplerLinear, R).rgb) * (lightMultiplier * modern.x * 0.5);
#endif
#if RAYS
  [branch] if (rayEffects.x > 0.5) {
    // by ray tracing (ray_scene.h): what the mirrored ray meets (not the water itself: mask 1), lit as the rays light
    // it (the sun by a ray toward it; round about by the probes, bounce.h, or the sky's fitted light) and seen through
    // the air; the picture's march below still has the last word where the picture shows it
    // (from calmer surfaces than the waves': one ray a pixel off every small wave would break what it mirrors into
    // flickering streaks; a still lake's mirror image, rippled, is what the eye takes it for. Two rays, the waves'
    // tilt kept at 45% and at 15%, averaged: where one meets the shore and the other the sky, a half step, as the
    // many facets of real ripples give, not a hard dash.)
    uint seed = RayHash(asuint(i.world.x * 37.0) ^ RayHash(asuint(i.world.z * 53.0)));
    float3 mirrored = 0;
#if MIRROR_FINE
    {
      // [mirrorfine] (the scan of 2026-11-11, finding 13: "mirror images of islands in the sea break into flat horizontal
      // bars". They were these two rays': each met the island or the sky, all or nothing, by the lean of the one pixel's
      // water; seen low across the sea a row of the picture takes in the water of several world units, each row other
      // waves, so that a row mirrored the island, the next the sky: runs of one tone a pixel high and dozens long, with a
      // third tone where one ray met and the other did not. The picture's march, below, draws next to nothing that far
      // off: without the rays the sea shows no island at all.)
      // One mirror image now, off the lean kept at 30% (between the two), with a soft edge: a pixel's water is taken to
      // lean toward the eye by a spread about that (a bell curve: the two rays' leans apart, 15% of the lean either way;
      // the lean's change to the next pixel, mirrorStep, above, as a footprint a pixel wide; the ocean's waves too small
      // for the pixel, calmed as much), and it mirrors the island with the share of those leans whose rays meet it. A ray
      // off a surface leaning more toward the eye rises higher, and passes over what a lower one meets: the lean from which
      // the rays pass over (the island's skyline as the water sees it) is found by halving between a ray that meets and one
      // that does not, two spreads to either side of the kept lean; the share is the bell curve's below that lean. Where
      // both rays agree it is all or nothing as before. Rays: two a pixel that say what they met, as before (what both
      // met is averaged, as it was), and in the edge's pixels three more that only say whether they met anything.
      // (And where the lean changes from one row of the picture to the next by as much as it is, the rows no longer show
      // the waves but pick one each at random: by that share the lean is not kept but counted into the spread. Far off
      // the image then stands as off calm water, drawn out toward the eye and soft, where it was torn row by row.)
      float2 kept = 0.3 * N.xz / max(N.y, 0.05);
      float along = dot(kept, mirrorToEye);
      float leanStep = mirrorStep.x;
#if WINTER
      leanStep *= 1 - ice.calm;  // (taken before the ice stilled the waves)
#endif
      float shown = along * along / max(along * along + 4 * leanStep * leanStep, 1e-12);
      float pixelStep = leanStep + mirrorStep.y;
      float spread2 = (0.25 + (1 - shown) * (1 - shown)) * along * along + 0.36 * pixelStep * pixelStep;
      kept *= shown;
#if OCEAN
      {
        float3 s = ocean.spread / (glintTilt * glintTilt);  // (the waves' own slopes, not the steeper ones drawn)
        spread2 += 0.09 * max(mirrorToEye.x * mirrorToEye.x * s.x + mirrorToEye.y * mirrorToEye.y * s.y + 2 * mirrorToEye.x * mirrorToEye.y * s.z, 0);
      }
#endif
      float spread = min(sqrt(spread2), 0.25);
      float3 from = i.world + float3(0, 0.05, 0);
      float3 way[2];
      RayHit met[2];
      bool meets[2];
      way[0] = MirrorOff(toPixel, kept);
      meets[0] = RayTrace(from, way[0], 0.05, rayEffects.y, 0x01, seed, met[0]);
      meets[1] = meets[0];
      way[1] = way[0];
      met[1] = met[0];
      float share = meets[0] ? 1 : 0;
      [branch] if (spread > 1e-5) {
        // (the other side: two spreads higher where the kept lean's ray meets something, two lower where it does not)
        float reach = meets[0] ? 2 * spread : -2 * spread;
        way[1] = MirrorOff(toPixel, kept + mirrorToEye * reach);
        meets[1] = RayTrace(from, way[1], 0.05, rayEffects.y, 0x01, seed + 1, met[1]);
        [branch] if (meets[1] != meets[0]) {
          float inside = meets[0] ? 0 : reach, outside = meets[0] ? reach : 0;  // (leans whose rays meet something / pass over)
          for (int half = 0; half < 3; ++half) {
            float middle = (inside + outside) * 0.5;
            if (RayMeets(from, MirrorOff(toPixel, kept + mirrorToEye * middle), 0.05, rayEffects.y, 0x01, seed + 2 + half)) inside = middle; else outside = middle;
          }
          // (the bell curve's share below the lean found; a logistic curve stands in for it, within a hundredth)
          share = 1 / (1 + exp(-1.702 * (inside + outside) * 0.5 / spread));
        }
      }
      float3 lit = 0;
      float count = 0;
      for (int ray = 0; ray < 2; ++ray) {
        [branch] if (meets[ray] && (ray == 0 || spread > 1e-5)) {
          float3 hit = from + way[ray] * met[ray].t, hitAlbedo, n;
          RaySurfaceAt(met[ray], hit, way[ray], rayEffects.zw, hitAlbedo, n);
          lit += ThroughAirTo(RayLitAt(hit, n, hitAlbedo, seed + ray, 8), hit);  // (8 of the small lights at most: all would be dear)
          count += 1;
        }
      }
      mirrored = count > 0 ? lerp(mirror, lit / count, share) : mirror;
    }
#else
    for (int ray = 0; ray < 2; ++ray) {
      float3 calm = reflect(toPixel, normalize(lerp(N, float3(0, 1, 0), ray == 0 ? 0.55 : 0.85)));
      calm.y = max(calm.y, 0.02);
      calm = normalize(calm);
      RayHit met;
      float3 c = mirror;
      if (RayTrace(i.world + float3(0, 0.05, 0), calm, 0.05, rayEffects.y, 0x01, seed + ray, met)) {
        float3 hit = i.world + calm * met.t, hitAlbedo, n;
        RaySurfaceAt(met, hit, calm, rayEffects.zw, hitAlbedo, n);
        c = ThroughAirTo(RayLitAt(hit, n, hitAlbedo, seed + ray, 8), hit);  // (8 of the small lights at most: all would be dear)
      }
      mirrored += c * 0.5;
    }
#endif
    mirror = mirrored;
  }
#endif
  {
    float3 p = i.world;
    float stride = 1.2;
    int first = 0;
#if OCEAN
    // [reflblot] (the ocean, its lifted waves above all: close to the eye a ship's hull is narrower and lower than the first
    // step of 1.2, and a ray off the water just before it stepped over it, so that under the hull's waterline the sea
    // mirrored the sky, and the hull showed only where a step happened to end inside it: in patches lying detached in
    // the sea near the eye, well below the ship. Close to the eye the march starts with steps as short as the water's
    // distance asks, a sixtieth of it (never under 0.03), and lengthens them by the same 1.35 until they reach 1.2, from
    // where it goes on as it always did: from the game's height, where the water lies 60 and more away, its steps are as
    // they were)
    float startStride = clamp(distance / 60, 0.03, 1.2);
    first = -int(ceil(log(1.2 / startStride) / log(1.35) - 1e-3));
    stride = startStride;
    // (and it goes off the calmer surface the rays' mirror goes off, above, the waves' tilt kept at 45%: off the full tilt,
    // drawn steeper than the waves are for their shading, the faces of the waves near the eye turned away from it mirrored
    // the ship's hull in sharp-edged patches far below it, lying amid the sky's mirror image of the faces round them)
    float3 marchR = reflect(toPixel, normalize(lerp(N, float3(0, 1, 0), 0.55)));
    marchR.y = max(marchR.y, 0.02);
    marchR = normalize(marchR);
#else
    float3 marchR = R;
#endif
    // [seamirror] (Water::strongMirror, groundInfo.w; on by default since Chris's word of 2026-11-17) Without rays this march is the whole mirror, and
    // it is a weak one: a hit's weight falls with the step it was found at (a cliff 50 units off is met at step 8 or 9
    // and mirrored at 40 %, the sky showing through), the march ends at the first thing the picture has in front of the
    // ray even where the ray only passes behind it (the sky stays there, with a hard edge), and a ray that leaves the
    // picture over its top is the sky. With the switch, and only where no rays make the mirror: a hit weighs by the
    // ray's length (whole to 120 units, nought at 200); the march goes on where the ray passes behind something; the
    // plain water's march goes off the calmer surface, as the ocean's; a ray over the picture's top mirrors the land
    // standing at that edge; and what is met is read softly (nine taps, six pixels of a 1080-line picture apart): read
    // at one place its fine detail jumped with the waves (a film's flicker 11 % of pixels against the rays' 2.6 %;
    // softly 4.6 %; and with the march made twice, below, 2.5 %). Seen low over the sea the mirror then has the rays'
    // level (102.8 against 99.2; stock 116.9); from the game's height the picture looks the same. Softer patches of
    // sky remain in it, and it costs half a millisecond of a fast card (_scratch/render/t1117/seamirror/NOTES.md,
    // 2026-11-17). Switched off: every branch as it was before.
    bool marchAlone = groundInfo.w > 0.5;
#if RAYS
    marchAlone = marchAlone && rayEffects.x <= 0.5;
#endif
#if !OCEAN
    if (marchAlone) {
      marchR = reflect(toPixel, normalize(lerp(N, float3(0, 1, 0), 0.55)));
      marchR.y = max(marchR.y, 0.02);
      marchR = normalize(marchR);
    }
#endif
    // [seamirror] (with the switch: the march twice, the second off a surface calmed further, and the two mirrors'
    // mean: an edge between what one ray met and the sky the other saw is half as hard. The march below is not indented
    // for it, to leave its lines as they were.)
    const float3 mirrorWas = mirror, pWas = p;
    const float strideWas = stride;
    const int marches = marchAlone ? 2 : 1;
    float3 mirrorSum = 0;
    for (int march = 0; march < marches; ++march) {
    if (march > 0) {
      mirror = mirrorWas, p = pWas, stride = strideWas;
      marchR = reflect(toPixel, normalize(lerp(N, float3(0, 1, 0), 0.85)));
      marchR.y = max(marchR.y, 0.02);
      marchR = normalize(marchR);
    }
    float2 atBefore = i.position.xy * viewport.zw;
    for (int k = first; k < 14; ++k) {
#if OCEAN
      if (k == 0) stride = 1.2;
      float stepped = stride;
#endif
      p += marchR * stride;
      stride *= 1.35;
      float4 c = mul(viewProj, float4(p, 1));
      if (c.w <= 0) break;
      float2 at = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
      if (any(at < 0) || any(at > 1)) {
        if (marchAlone && at.y < 0 && atBefore.y > 0) {  // (over the picture's top: where it crossed the edge)
          float2 edgeAt = float2(lerp(atBefore.x, at.x, atBefore.y / (atBefore.y - at.y)), 0.5 * viewport.w);
          float thereEdge = SCENE_DEPTH(int2(edgeAt * viewport.xy), 0);
          // (only land that stands CLOSE ahead of the ray where it leaves, against how far the ray has come: a cliff
          // rising out of the picture before a low eye. Land far beyond the edge, a low island at the picture's top
          // behind a far sea, is not what the ray meets: taken for it, the sea got pale blocks with upright edges)
          float gone = length(p - i.world), ahead = cameraBack.w / max(thereEdge, 1e-6) - cameraBack.w / max(c.z / c.w, 1e-6);
          if (edgeAt.x > 0 && edgeAt.x < 1 && thereEdge > 0 && ahead > -1)
            mirror = lerp(mirror, behind.SampleLevel(samplerLinearClamp, edgeAt, 0).rgb,
                          saturate(min(edgeAt.x, 1 - edgeAt.x) * 10) * saturate((200 - gone) / 80) * saturate(1 - ahead / (0.5 * gone + 1)));
        }
        break;
      }
      atBefore = at;
      float there = SCENE_DEPTH(int2(at * viewport.xy), 0);
      float here = c.z / c.w;
      if (there > here) {  // the picture has something nearer than this place on the way: it is what is mirrored
        float gap = cameraBack.w / here - cameraBack.w / there;
        float slack = stride * 2 + 1;
#if OCEAN
        // [reflblot] (and where along the last step the ray went behind what the picture shows, found by halving the step
        // six times; mirrored only where the ray truly meets it there, not where it passes behind it: its steps grow long
        // fast, and a step's end well past a hull, where the hull's side high up showed through, was taken for where the
        // ray met it)
        {
          float3 inFront = p - marchR * stepped, atBack = p;
          for (int j = 0; j < 6; ++j) {
            float3 m = (inFront + atBack) * 0.5;
            float4 cm = mul(viewProj, float4(m, 1));
            float2 atm = float2(cm.x / cm.w * 0.5 + 0.5, 0.5 - cm.y / cm.w * 0.5);
            if (SCENE_DEPTH(int2(min(saturate(atm) * viewport.xy, viewport.xy - 1)), 0) > cm.z / cm.w) atBack = m; else inFront = m;
          }
          c = mul(viewProj, float4(atBack, 1));
          at = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
          there = SCENE_DEPTH(int2(min(saturate(at) * viewport.xy, viewport.xy - 1)), 0);
          here = c.z / c.w;
          gap = cameraBack.w / here - cameraBack.w / there;
          slack = length(atBack - inFront) * 2 + clamp(distance / 200, 0.02, 0.3);  // (what the ray passes behind is not met)
        }
#endif
        if (gap < slack) {
          float2 edge = min(at, 1 - at);
          float seen = saturate(min(edge.x, edge.y) * 10) * (marchAlone ? saturate((200 - length(p - i.world)) / 80) : 1 - max(k, 0) / 14.0);  // ([reflblot] its short steps first)
          float3 met = behind.SampleLevel(samplerLinearClamp, at, 0).rgb;
          [branch] if (marchAlone) {  // [seamirror] (read softly: eight more taps round the place)
            float2 r = (6.0 / 1080.0) * float2(viewport.y * viewport.z, 1);
            met += behind.SampleLevel(samplerLinearClamp, at + r * float2(1, 0), 0).rgb + behind.SampleLevel(samplerLinearClamp, at + r * float2(-1, 0), 0).rgb +
                   behind.SampleLevel(samplerLinearClamp, at + r * float2(0, 1), 0).rgb + behind.SampleLevel(samplerLinearClamp, at + r * float2(0, -1), 0).rgb +
                   behind.SampleLevel(samplerLinearClamp, at + r * float2(0.7, 0.7), 0).rgb + behind.SampleLevel(samplerLinearClamp, at + r * float2(-0.7, 0.7), 0).rgb +
                   behind.SampleLevel(samplerLinearClamp, at + r * float2(0.7, -0.7), 0).rgb + behind.SampleLevel(samplerLinearClamp, at + r * float2(-0.7, -0.7), 0).rgb;
            met /= 9;
          }
          mirror = lerp(mirror, met, seen);
          break;
        }
        if (!marchAlone) break;  // ([seamirror] with the switch: on, where the ray only passed behind it)
      }
    }
    mirrorSum += mirror;
    }
    mirror = mirrorSum / marches;
  }
  // [fxmirror] the effects' mirror image (World::waterFxMirror; fx_mirror.h): what is drawn after the water (fire, flashes,
  // smoke, beams, tracers, blasts, shields), drawn mirrored about the water's level into a picture of its own before it.
  // Flat water shows that picture at the pixel's own place. A wave shows it from where the ray mirrored off its tilt has
  // got to, a set way out, against the ray off flat water: read at four tilts along the wave's own (two fifths of it to
  // eight fifths), which draws a light out into a streak along the tilt as a wavy surface does (from a low eye mostly up
  // and down the picture: a tilt toward the eye moves the image far more than one across). Laid over what the march and
  // the rays found (fire adds, smoke covers by its alpha), and so under the Fresnel term and the foam with them.
  [branch] if (fxMirror.x > 0.5) {
#if OCEAN
    float3 fxN = normalize(lerp(N, float3(0, 1, 0), 0.25));  // (calmer than drawn, as the march above goes off; less so: a soft image may break up)
#else
    float3 fxN = N;
#endif
    float4 fx = 0;
    for (int tap = 0; tap < 4; ++tap) {
      float3 r = reflect(toPixel, normalize(lerp(float3(0, 1, 0), fxN, 0.4 + 0.4 * tap)));
      r.y = max(r.y, 0.02);
      float3 q = i.world + normalize(r) * fxMirror.y;
      float4 c = mul(viewProj, float4(q.x, 2 * i.world.y - q.y, q.z, 1));  // (its mirror image: where the picture has it)
      float2 at = c.w > 1e-4 ? float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5) : i.position.xy * viewport.zw;
      fx += fxMirrorPicture.SampleLevel(samplerLinearClamp, at, 0);
    }
    fx *= 0.25;
    // (Water::fxMirrorStrength, 1: as light mirrors. More: looked down on, where water mirrors only a fiftieth of what is
    // over it and a tracer's image is lost in the water's own light, the image of what glows is that many times as
    // strong, as if the water never mirrored less than that many fiftieths. Toward a low eye, where it mirrors more
    // than that anyway, nothing changes; nor for what covers, smoke, by its alpha.)
    {
      float flatFresnel = 0.02 + 0.98 * pow(1 - saturate(-toPixel.y), 5);
      fx.rgb *= lerp(max(1, 0.02 * fxMirror.z / flatFresnel), 1, saturate(fx.a));
    }
    if (fxMirror.w > 0.5) return float4(fxMirrorPicture.SampleLevel(samplerLinearClamp, i.position.xy * viewport.zw, 0).rgb, 1);
    mirror = mirror * (1 - saturate(fx.a)) + fx.rgb;
  }
#if MIRROR_FRESNEL
  // [mirrorgrain] (Water::mirrorGrain 2 and 4) how much the water mirrors, by the calmer surface: seen low, the share goes as the
  // fifth power of how near the line of sight lies to the surface, and the rain's roughening and the fine ripples, which far
  // off change from one pixel to the next, turned it from mirror to water and back pixel by pixel
  float facing = saturate(dot(-toPixel, calmN));
#else
  float facing = saturate(dot(-toPixel, N));
#endif
  float fresnel = 0.02 + 0.98 * pow(1 - facing, 5);
#if MIRROR_FOOTPRINT
  // [mirrorgrain] (Water::mirrorGrain 8) by the drawn surface where a pixel is small against the waves, by the calm one of
  // their true slopes (calmN) where it takes in a wave's face or more: blended by the water one pixel covers along the line of
  // sight (`grain`, from xz's change to the next pixel: a pixel's own width in the world over the sine of the angle it meets
  // the water at), against a length of the waves that turn the term (MIRROR_FOOT: from a to b of that length, the length,
  // and 1 to show the share in red and the footprint over the length in green instead of the water). Low over the sea the
  // far water's pixels are drawn out toward the eye many times their width: there the term went from mirror to water and
  // back pixel by pixel, while near the eye a wave's face covers many pixels and its contrast is the sea's look. Only for a
  // low line of sight (MIRROR_GRAZE: from that sine of the angle it meets the water at the share lets go, by the second it is
  // gone): looked down on, the term hardly turns with the tilt, and from the game's height a pixel takes in so much water
  // that the far sea would lose the sky's light on the steeper faces drawn for it, which is what shows of the waves there.
  {
    float wide = smoothstep(MIRROR_FOOT.x, MIRROR_FOOT.y, grain / MIRROR_FOOT.z) * (1 - smoothstep(MIRROR_GRAZE.x, MIRROR_GRAZE.y, -toPixel.y));
    if (MIRROR_FOOT.w > 0.5) return float4(wide, saturate(grain / MIRROR_FOOT.z), 0, 1);
    fresnel = lerp(fresnel, 0.02 + 0.98 * pow(1 - saturate(dot(-toPixel, calmN)), 5), wide);
  }
#endif
#if DEEP_SEA
  // [deepsea] (rough water mirrors less at a low angle: part of its faces turn away; after the calm surface's
  // own term above, which the far water takes, so that it holds there too)
  fresnel = 0.02 + (fresnel - 0.02) / (1 + 4 * (seaSpread + 0.5 * (ocean.spread.x + ocean.spread.y)));
  // (a gust's patch: its small steep faces turn from the low sky to the high, darker one, and to the water; the smooth water
  // between the gusts mirrors a little more)
  fresnel = min(0.02 + (fresnel - 0.02) * lerp(1.06, 0.72, seaGust * oceanCalm), 1);
#endif
#if OCEAN
  [branch] if (oceanMore.z > 0) {  // [sparkle] the steepest faces looked down on catch the sky (Ocean::nearSparkle)
    float steep = saturate((1 - N.y) * 8);
    float down = saturate(-toPixel.y * 1.6 - 0.4);
    fresnel = max(fresnel, oceanMore.z * down * pow(steep, 6));  // ([sparkle] only the very steepest: a rough sea stays a sea)
  }
#endif
#if WINTER
  // (winter water: snow on the ice and slush mirror nothing; bare ice as the water)
  foam = 1 - (1 - foam) * (1 - ice.cover * ice.matte);
#endif
  color = lerp(color, mirror, fresnel * (1 - foam));
  // [sunlight] (drifting cloud shadows, sunlight.h) the sea darker in a cloud's shadow, its mirror of the sky too: from
  // above, a cloud's shadow on the water reads as one darker patch, as on the land
  [branch] if (cloudDrift.x > 0.5) color *= 1 - cloudDrift.w * saturate((1 - CloudShadow(i.world)) / max(cloudDrift.y, 1e-3));
  // [lakeglint] how far the falling light is the day's: 1 by day and with a map's own light, less with the last of the sun,
  // about a fifth by the moon. The limits below hold back what glares; the moon's weak light keeps its path on the sea.
  float glares = skyZenith.w > 0.5 ? saturate(dot(pow(max(sunColor, 0), 2.2), float3(0.2126, 0.7152, 0.0722)) / 0.2) : 1;
  // the sun's (or the moon's) glint ([shore] with World::waterDetail: widened and dimmed by the waves a pixel takes in,
  // water_glint.h: from far up a calm sheen where the sun's mirror image lies, not single pixels twinkling)
#if OCEAN
  // [ocean] the sun's glitter off the waves' facets, by how their slopes spread over what the pixel takes in (ocean.h,
  // OceanGlint: sparkles close up, a soft broad path of light far off), about the surface's own lean
  // ([bigtest] Ocean::glitter: from the waves' true slopes, widened by their change across the pixel, above)
  float2 glintSlope = -N.xz / max(N.y, 0.05);
  float3 glintSpread = ocean.spread;
  if (oceanLook3.z > 0.5) {
#if WINTER
    glintBack *= 1 - ice.calm;  // (on the ice and slush the waves are stilled: nothing to take back)
#endif
    glintSlope -= glintBack;
    glintSpread = ocean.spread / (glintTilt * glintTilt) + glintWide;
  }
#if DEEP_SEA
  glintSpread.xy += seaGlint;  // [deepsea] (the small waves a pixel does not show, the gusts evened out)
#endif
  float glint = OceanGlint(-toPixel, sunDirection, glintSlope, glintSpread) * oceanLook3.y;
  [flatten] if (planetWater.w > 0) glint *= planetWater.w / (planetWater.w + glint);  // [planet] (PlanetLight::glare)
  // [lakeglint] (SETONS_R's lakes lay flat white from one side: calm water keeps the sun's image narrow and very bright, and
  // a whole small lake fits into it) held to a sheen, about a tenth of a white surface in the sun, that lets the water's own
  // colour through: on small lakes, and everywhere seen from far off, where no single glint shows. The sea's glitter from
  // nearer stays as it was, in its bays too (by how open they are to the wind, their light broke off along an edge).
#if SURF
  // (one answer for a whole body of water, by its area: Surf::WorkOutField. Past the map's edge as at the edge itself for some
  // way out: a lake may lie across it)
  float lake = surfField.SampleLevel(samplerLinearClamp, (clamp(xz, 0, mapSize.xy) - surfArea.xy) * surfArea.zw, 0).a < 0 ? 1 - smoothstep(96, 192, outThere) : 0;
#else
  float lake = smoothstep(0.7, 0.8, 1 - water.r);
#endif
  // (by the moon a lake keeps more of the limit than the sea: its light, too, laid a lake flat white)
  float sheen = max(smoothstep(400, 800, distance) * glares, lake * lerp(0.6, 1, glares));
  glint /= 1 + 10 * sheen * glint;
  color += sunLight * (glint * shadow * (1 - foam));
#else
  [branch] if (grain > kGlintFrom) {  // (closer in exactly as before; [lakeglint] without waterDetail too: hard white clumps lay on lakes and sea)
    // (the swell's long trains, which a pixel far off still shows, counted among the slopes it takes in there: their even
    // tilt, mirrored by a widened lobe, lay as ruled stripes of light across the far sea)
    float far = smoothstep(kGlintFrom, kGlintTo, grain);
    float3 swellTilt = float3(-swell.y, 0, -swell.z) * lerp(1.0, 2.5, saturate(-toPixel.y * 2.5));
    float3 calm = reflect(toPixel, normalize(N - swellTilt * far));
    calm.y = max(calm.y, 0.02);
    float soft = SoftGlint(dot(normalize(calm), sunDirection), 500, grain, kGlintFrom, kGlintTo, kGlintSlopes);
    if (shore.x <= 0.5 && skyBody.w > 0.5) soft = pow(saturate(dot(R, sunDirection)), 500);  // (without waterDetail the moon's points of light stay as they were)
    color += sunLight * (soft * 0.9 * shadow * (1 - foam));
  } else {
    color += sunLight * (pow(saturate(dot(R, sunDirection)), 500) * 0.9 * shadow * (1 - foam));
  }
#endif
  // at its very edge the water thins out to nothing over what is behind it
#if SURF_WET
  color = lerp(behind.SampleLevel(samplerLinearClamp, uv, 0).rgb * wetEdge, ThroughAirTo(color, i.world), saturate(deep / 0.035));
#else
  color = lerp(behind.SampleLevel(samplerLinearClamp, uv, 0).rgb, ThroughAirTo(color, i.world), saturate(deep / 0.035));
#endif
  return float4(BeyondMap(color, i.world), 1);  // ([edgesea] with EDGE_SEA over the water's own band: BEYOND_BAND)
}
)hlsl";

struct WaterConstants {
  float mapSize[4];
  float surfaceColor[4];
  float lerpAndFresnel[4];
  float reflection[4];
  float sunDirection[4];
  float sunColor[4];
  float normalRepeat[4];
  float movement[4][4];
  float cameraRight[4], cameraUp[4], cameraBack[4];  // (the modern water's)
  float groundInfo[4];                                // [floatfoam] (the modern water's: x the ground's height unit, 0 none; [m1foam] z the shore foam's mode)
  float fxMirror[4];                                  // [fxmirror] (the modern water's: x 1 = the mirrored effects' picture is bound)
  float rippleArea[4], rippleLook[4];                // (the modern water's with ripples: given only to it)
  float surfArea[4], surfLook[4], surfLook2[4], surfLook3[4];  // [surf] (the modern water's with the surf: given only to it)
};

// How the ripples' field shows on the water (rippleLook): its slopes' tilt of the surface (as they are), the slope
// at which its crests begin to foam, and how much of its height the waterline takes.
constexpr float kRippleTilt = 2.0f, kRippleFoamSlope = 0.8f, kRippleWaterline = 1.0f;

}  // namespace

// The classic look's water ([edgesea] with the water's own band past the edge built in: EDGE_SEA, KeepVariants).
gfx::Pipeline Water::PlainPipeline(std::string* error, bool outside) {
  std::string source = std::string(ownEdgeBandBuilt_ ? "#define EDGE_SEA 1\n#define BEYOND_BAND (beyondMore.x > 0 ? beyondMore.x : beyondLand.y)\n" : "") + kViewShaderBlock + kLightingShaderBlock + kShader;
  if (outside) {
    // [edgelive] how deep the water is past the edge of a map with its own sculpted land: by that land's heights, not by the
    // map's water map laid out again mirrored; as the game's own water maps have it, 0 at the water's level, 1 at the abyss
    auto replace = [&](const std::string& from, const std::string& to) {
      const size_t at = source.find(from);
      if (at != std::string::npos && source.find(from, at + 1) == std::string::npos) source.replace(at, from.size(), to);
      else *error = "its text is not as it was";
    };
    error->clear();
    replace("Texture2D waterMap : register(t0);\n",
            "cbuffer WaterOutside : register(b2) {\n"
            "  float4 outGrid;    // the sculpted land's heights: xy the first sample's place; z samples a world unit; w 1 / the samples across\n"
            "  float4 outLevels;  // x a height's 1 in world units; y 1 / how deep the water is at its deepest colour\n"
            "};\nTexture2D<float> outHeights : register(t6);\nTexture2D waterMap : register(t0);\n");
    replace("  float depth = water.g;\n",
            "  float past = OutsideMap(i.world);\n"
            "  [branch] if (past > 0) {\n"
            "    float land = outHeights.SampleLevel(samplerLinearClamp, ((xz - outGrid.xy) * outGrid.z + 0.5) * outGrid.w, 0) * outLevels.x;\n"
            "    float deep = saturate((surfaceColor.w - land) * outLevels.y), own = smoothstep(0, 60, past);\n"
            "    water.g = lerp(water.g, deep, own);\n"
            "    water.ra = lerp(water.ra, float2(1, 1 - saturate(deep * 12)), own);\n"
            "  }\n"
            "  float depth = water.g;\n");
    if (!error->empty()) return {};
  }
  gfx::PipelineDesc pd;
  pd.name = outside ? "water, the land outside" : "water";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.cull = gfx::Cull::None;
  pd.depthWrite = false;
  pd.blend = gfx::Blend::Premultiplied;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.alphaWrite = false;
  return device_->CreatePipeline(pd, error);
}

gfx::Pipeline Water::ModernPipeline(bool ripples, std::string* error, bool winter, bool surf, bool wet, bool ocean, bool lift) {
  // (the modern look's water reads the scene's depth: several samples a pixel, or one. Without ripples, winter and the
  // surf its source is the same as it ever was, but for [shore] the glint's block, water_glint.h, read only with
  // World::waterDetail.)
  std::string modern = std::string(ripples ? "#define RIPPLES 1\n" : "") + (winter ? "#define WINTER 1\n" : "") + (surf ? "#define SURF 1\n" : "") +
                       (surf && wet ? "#define SURF_WET 1\n" : "") +  // [shore]
                       (!surf && !ocean && lowShore ? "#define LOW_SHORE 1\n" : "") +  // [lowshore]
                       (ocean ? "#define OCEAN 1\n" : "") +           // [ocean]
                       (ocean && lift ? "#define LIFT 1\n" : "") +    // [lift]
                       (ocean && foamGridBuilt_ ? "#define FOAM_GRID 1\n" : "") +  // [foamgrid] (PrepareOcean)
                       (ocean && bedLightBuilt_ ? "#define BED_LIGHT 1\n" : "") +  // [bedlight] (KeepVariants)
                       (ocean && deepSeaBuilt_ ? "#define DEEP_SEA 1\n" : "") +  // [deepsea] (KeepVariants)
                       "#define AIR_SMOOTH 1\n" +  // [weather] (view.h, AirAt)
                       (mirrorFineBuilt_ ? "#define MIRROR_FINE 1\n" : "") +  // [mirrorfine] (KeepVariants)
                       ((mirrorGrainBuilt_ & 1) ? "#define RAIN_FADE 1\n" : "") +       // [mirrorgrain] (trials, KeepVariants)
                       ((mirrorGrainBuilt_ & 6) ? "#define MIRROR_FRESNEL 1\n" : "") +
                       ((mirrorGrainBuilt_ & 14) ? "#define MIRROR_CALM_N 1\n" : "") +
                       ((mirrorGrainBuilt_ & 12) ? "#define MIRROR_TRUE_SLOPES 1\n" : "") +
                       ((mirrorGrainBuilt_ & 8) ? "#define MIRROR_FOOTPRINT 1\n#define MIRROR_FOOT float4(" + std::to_string(mirrorFootBuilt_[0]) + ", " +
                                                      std::to_string(mirrorFootBuilt_[1]) + ", " + std::to_string(mirrorFootBuilt_[2]) + ", " +
                                                      std::to_string(mirrorFootBuilt_[3]) + ")\n#define MIRROR_GRAZE float2(" +
                                                      std::to_string(mirrorFootBuilt_[4]) + ", " + std::to_string(mirrorFootBuilt_[5]) + ")\n"
                                                : "") +
                       (ownEdgeBandBuilt_ ? "#define EDGE_SEA 1\n#define BEYOND_BAND (beyondMore.x > 0 ? beyondMore.x : beyondLand.y)\n" : "") +  // [edgesea] (lighting.h; KeepVariants)
                       "#define SAMPLES " + std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + RayShaders() + kLightingShaderBlock +
                       kGlintShaderBlock + (winter ? kWinterWaterShaderBlock : "") + (surf ? kSurfShaderBlock : "") + (ocean ? kOceanShaderBlock : "") +
                       kModernShader;
  std::string plain = modern;  // [splicefall] (without what the lines below lay into it)
  ApplyCinematic(&modern, CinematicPart::kWater);  // [cinematic] (nothing when off)
  ApplySetons77(&modern, CinematicPart::kWater, astraMap);   // [setons77] (nothing when off)
  ApplySetonsAstraMisc(&modern, AstraMiscPart::kWater, astraMap);  // [setonsastra] (nothing when off)
  ApplyShoreFoam(&modern, shoreFoam);  // [m1foam] (nothing when off)
  ApplyClearWater(&modern, clearWaterBuilt_, ocean);  // [clearwater] (nothing when off)
  if (colours.given) ApplyWaterColours(&modern, clearWaterBuilt_);  // [mapwater]
  // [lean] (after what is laid in, which looks for its places in the full text; never leaner than is wanted now: a variant first
  // asked for while a switch back to the full ones is under way, KeepClear)
  if (const int thin = std::min(leanBuilt_, lean)) modern = WithHeldOff(modern, thin > 1), plain = WithHeldOff(plain, thin > 1);
  gfx::PipelineDesc pd;
  pd.name = winter ? (ripples ? "water, modern, ripples, winter" : "water, modern, winter") : ripples ? "water, modern, ripples" : "water, modern";
  if (surf) pd.name = winter ? (ripples ? "water, modern, ripples, winter, surf" : "water, modern, winter, surf") : ripples ? "water, modern, ripples, surf" : "water, modern, surf";
  if (surf && wet) pd.name = winter ? (ripples ? "water, modern, ripples, winter, surf, wet beach" : "water, modern, winter, surf, wet beach")
                             : ripples ? "water, modern, ripples, surf, wet beach" : "water, modern, surf, wet beach";  // [shore]
  if (ocean) pd.name = lift ? "water, modern, ocean, lifted" : "water, modern, ocean";  // [ocean] (OceanPipeline says which variant)
  pd.vertexSource = pd.pixelSource = modern;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.cull = gfx::Cull::None;
  pd.depthWrite = false;
  pd.blend = gfx::Blend::Opaque;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.alphaWrite = false;
  pd.depthTest = false;
  pd.depthTarget = false;
  gfx::Pipeline made = device_->CreatePipeline(pd, error);
  if (made || modern == plain) return made;
  // [splicefall] (what was laid into the source does not compile: the water as it is without it, not no water at all)
  fprintf(stderr, "render: the water's added looks do not compile (%s): drawn without them (%s)\n", pd.name, error ? error->c_str() : "");
  pd.vertexSource = pd.pixelSource = plain;
  return device_->CreatePipeline(pd, error);
}

// [mirrorfine] [edgesea] The modern pipelines are made with the mirror's way and the edge's band built in (MIRROR_FINE,
// EDGE_SEA: so that, off, they are the very shaders they were before; a run-time branch changed Direct3D 12's pictures
// by a level here and there): when mirrorFine or ownEdgeBand has changed since, all of them are dropped and made again
// (the ones of the variants made the first time they are wanted: when next wanted). Called first by every Prepare and
// by DrawWith.
template <class F> void Water::EachBeside(F f) {
  f(beside_.modern), f(beside_.ripples);
  for (gfx::Pipeline& p : beside_.winter) f(p);
  for (gfx::Pipeline& p : beside_.surf) f(p);
  for (gfx::Pipeline& p : beside_.ocean) f(p);
}

void Water::DropBeside() {
  if (!beside_.asked) return;
  EachBeside([&](gfx::Pipeline& p) {
    if (p) device_->Destroy(p);
    p = {};
  });
  beside_.asked = false;
}

// [lookswap] clearWater switched while the water is drawn: the variants there are, asked for with the new one; drawn as before
// until every one is made, then all at once in their place.
void Water::KeepClear() {
  if (beside_.asked && (beside_.clear != clearWater || beside_.lean != lean)) DropBeside();
  if ((clearWater == clearWaterBuilt_ && lean == leanBuilt_) || ClearKey() == clearRefused_) return;
  if (!beside_.asked) beside_.asked = true, beside_.clear = clearWater, beside_.lean = lean;
  // (one a frame, of those drawn with now that have none beside: also one wanted for the first time since)
  std::string why;
  bool one = false, refused = false;
  // ([firstwater] `now`: drawn with now; the others are made after everything else, and the change does not wait for them)
  auto want = [&](const gfx::Pipeline& there, gfx::Pipeline& beside, bool now, auto make) {
    if (one || !there || beside) return;
    one = true;
    const int was = clearWaterBuilt_;
    const int wasLean = leanBuilt_;
    clearWaterBuilt_ = clearWater;  // (what ModernPipeline reads)
    leanBuilt_ = lean;              // [lean]
    device_->BeginBackgroundPipelines();
    if (!now && aheadLater) device_->BeginLaterPipelines();
    beside = make();
    if (!now && aheadLater) device_->EndLaterPipelines();
    device_->EndBackgroundPipelines();
    clearWaterBuilt_ = was;
    leanBuilt_ = wasLean;
    refused = !beside;
  };
  want(modern_, beside_.modern, true, [&] { return ModernPipeline(false, &why); });
  want(modernRipples_, beside_.ripples, PlainNow(false), [&] { return ModernPipeline(true, &why); });
  for (int k = 0; k < 2; ++k) want(modernWinter_[k], beside_.winter[k], PlainNow(true), [&] { return ModernPipeline(k != 0, &why, true); });
  for (int k = 0; k < 8; ++k) want(modernSurf_[k], beside_.surf[k], SurfNow(k), [&] { return ModernPipeline((k & 1) != 0, &why, (k & 2) != 0, true, (k & 4) != 0); });
  for (int k = 0; k < 32; ++k)
    want(oceanPipes_[k], beside_.ocean[k], OceanNow(k), [&] { return ModernPipeline((k & 1) != 0, &why, (k & 2) != 0, (k & 4) != 0, (k & 8) != 0, true, (k & 16) != 0); });
  if (one && !refused) return;
  bool ready = true, made = !refused;
  auto eachNow = [&](auto f) {  // [firstwater]
    f(beside_.modern);
    if (PlainNow(false)) f(beside_.ripples);
    if (PlainNow(true))
      for (gfx::Pipeline& p : beside_.winter) f(p);
    for (int k = 0; k < 8; ++k)
      if (SurfNow(k)) f(beside_.surf[k]);
    for (int k = 0; k < 32; ++k)
      if (OceanNow(k)) f(beside_.ocean[k]);
  };
  auto eachWaited = [&](auto f) {
    if (aheadLater) eachNow(f);
    else EachBeside(f);
  };
  eachWaited([&](gfx::Pipeline& p) {  // (one asked for later and drawn with since: next)
    ready = ready && (!p || device_->PipelineReady(p));
    if (p) device_->HurryPipeline(p);
  });
  if (!ready && !refused) return;
  eachWaited([&](gfx::Pipeline& p) { made = made && (!p || device_->PipelineMade(p)); });
  if (!made) {
    fprintf(stderr, "render: the water cannot be drawn with its looks changed (--clear-water %d): left as it is\n", clearWater);
    clearRefused_ = ClearKey();
    DropBeside();
    return;
  }
  auto take = [&](gfx::Pipeline& to, gfx::Pipeline& from, bool* tried) {
    if (to) device_->Destroy(to);
    to = from, from = {};
    if (tried) *tried = static_cast<bool>(to);
  };
  take(modern_, beside_.modern, nullptr);
  take(modernRipples_, beside_.ripples, &ripplesTried_);
  for (int k = 0; k < 2; ++k) take(modernWinter_[k], beside_.winter[k], &winterTried_[k]);
  for (int k = 0; k < 8; ++k) take(modernSurf_[k], beside_.surf[k], &surfTried_[k]);
  for (int k = 0; k < 32; ++k) take(oceanPipes_[k], beside_.ocean[k], &oceanTried_[k]);
  clearWaterBuilt_ = beside_.clear;
  leanBuilt_ = beside_.lean;
  beside_.asked = false;
}

// `start`: called at a frame's start, where what is drawn may change; in the middle of one it stays as it is.
void Water::KeepVariants(bool start) {  // (KeepLooks: once a frame)
  if (!modern_) return;
  const bool same = deepSea == deepSeaBuilt_ && bedLight == bedLightBuilt_ && mirrorFine == mirrorFineBuilt_ && ownEdgeBand == ownEdgeBandBuilt_ && mirrorGrain == mirrorGrainBuilt_ && std::equal(mirrorFoot, mirrorFoot + 6, mirrorFootBuilt_);
  if (same && clearWater == clearWaterBuilt_ && lean == leanBuilt_ && !beside_.asked) return;
  if (same && shown_) {  // [lookswap]
    if (start) KeepClear();
    return;
  }
  DropBeside();
  const bool wasFine = mirrorFineBuilt_, wasBand = ownEdgeBandBuilt_, wasDeep = deepSeaBuilt_, wasBed = bedLightBuilt_;
  const int wasGrain = mirrorGrainBuilt_;  // [mirrorgrain]
  const int wasClear = clearWaterBuilt_;   // [clearwater]
  const int wasLean = leanBuilt_;         // [lean]
  float wasFoot[6];
  std::copy(mirrorFootBuilt_, mirrorFootBuilt_ + 6, wasFoot);
  std::copy(mirrorFoot, mirrorFoot + 6, mirrorFootBuilt_);
  mirrorFineBuilt_ = mirrorFine;
  ownEdgeBandBuilt_ = ownEdgeBand;
  deepSeaBuilt_ = deepSea;  // [deepsea]
  bedLightBuilt_ = bedLight;
  mirrorGrainBuilt_ = mirrorGrain;
  clearWaterBuilt_ = clearWater;
  leanBuilt_ = lean;
  std::string why;
  gfx::Pipeline again = ModernPipeline(false, &why);
  if (!again) {
    fprintf(stderr, "render: the water's mirror / edge band cannot be changed (%s)\n", why.c_str());
    mirrorFine = mirrorFineBuilt_ = wasFine;  // (kept as they were made)
    ownEdgeBand = ownEdgeBandBuilt_ = wasBand;
    deepSea = deepSeaBuilt_ = wasDeep;
    bedLight = bedLightBuilt_ = wasBed;
    mirrorGrain = mirrorGrainBuilt_ = wasGrain;
    clearWater = clearWaterBuilt_ = wasClear;
    lean = leanBuilt_ = wasLean;
    std::copy(wasFoot, wasFoot + 6, mirrorFoot);
    std::copy(wasFoot, wasFoot + 6, mirrorFootBuilt_);
    return;
  }
  auto drop = [&](gfx::Pipeline& p) {
    if (p) device_->Destroy(p);
    p = {};
  };
  drop(modern_);
  modern_ = again;
  if (ownEdgeBand != wasBand) {  // (the classic look's too)
    gfx::Pipeline plain = PlainPipeline(&why);
    if (plain) {
      drop(pipeline_);
      pipeline_ = plain;
    } else {
      fprintf(stderr, "render: the classic water's edge band cannot be changed (%s)\n", why.c_str());
    }
    drop(classicOutside_);  // [edgelive]
    classicOutsideTried_ = false;
  }
  drop(modernRipples_);
  ripplesTried_ = false;
  for (int k = 0; k < 2; ++k) drop(modernWinter_[k]), winterTried_[k] = false;
  for (int k = 0; k < 8; ++k) drop(modernSurf_[k]), surfTried_[k] = false;
  for (int k = 0; k < 32; ++k) drop(oceanPipes_[k]), oceanTried_[k] = false;
}

// [firstwater] A variant made ahead of its first use: with the picture's own at once (as ever), or, where another may stand in,
// next on the device's own threads; the others after everything else.
template <class F> gfx::Pipeline Water::Ahead(bool now, F make) {
  if (!aheadLater || (now && !(standIns && shown_))) return make();
  device_->BeginLaterPipelines();
  const gfx::Pipeline p = make();
  device_->EndLaterPipelines();
  if (now && p) device_->HurryPipeline(p);
  return p;
}

gfx::Pipeline Water::PipelineOf(const Kind& k) const {
  if (k.oceanic) return oceanPipes_[KeyOf(k)];
  if (k.surfing) return modernSurf_[(KeyOf(k) & 3) | (k.wet ? 4 : 0)];
  return k.wintry ? modernWinter_[k.rippling ? 1 : 0] : k.rippling ? modernRipples_ : modern_;
}

// The nearest to `wanted` that is made: without the ripples of the units first, then without winter, the wet beach, the lift,
// the surf, the ocean. None is made: `wanted`, which the frame then waits for (as it always did).
Water::Kind Water::StandIn(const Kind& wanted) {
  if (standAt_ == standStamp_ && standWanted_ == wanted) return standTaken_;
  standAt_ = standStamp_, standWanted_ = standTaken_ = wanted;
  const gfx::Pipeline p = PipelineOf(wanted);
  // (one that could not be made is ready too, and would draw nothing: then the nearest that could stays. Set once, so that the
  // device says why and tries it a second time, as Decals::Usable does; after that setting it does nothing)
  if (p && device_->PipelineReady(p) && !device_->PipelineMade(p)) device_->SetPipeline(p);
  if (!p || device_->PipelineMade(p)) return wanted;
  for (int without = 1; without < 64; ++without) {
    Kind k = wanted;
    if (without & 1) k.rippling = false;
    if (without & 2) k.wintry = false;
    if (without & 4) k.wet = false;
    if (without & 8) k.lifted = false;
    if (without & 16) k.surfing = k.wet = false;
    if (without & 32) k.oceanic = k.lifted = false;
    const gfx::Pipeline other = PipelineOf(k);
    if (other && device_->PipelineReady(other) && device_->PipelineMade(other)) return standTaken_ = k;
  }
  return wanted;
}

void Water::PrepareRipples() {
  if (!map_ || !map_->water.present || !modern_) return;
  KeepVariants();
  ripples.Ready();
  if (ripples.shipWaves) ripples.waves.Ready(Ripples::kCells);  // [shipwaves] (with them, not at the game's first ship)
  if (ripplesTried_) return;
  ripplesTried_ = true;
  std::string why;
  modernRipples_ = Ahead(PlainNow(false), [&] { return ModernPipeline(true, &why); });
  if (!modernRipples_) fprintf(stderr, "render: the water cannot show ripples (%s)\n", why.c_str());
}

void Water::PrepareSurf(bool ripples, bool winter, bool wet) {
  if (!map_ || !map_->water.present || !modern_) return;
  KeepVariants();
  for (int k = 0; k < 8; ++k) {
    // (the variants the options on now may want: with the ripples' field or without it, in winter or not)
    // ([shore] and, 4, the wet beach's: World::waterDetail on)
    if (((k & 1) != 0 && !ripples) || ((k & 2) != 0 && !winter) || ((k & 4) != 0 && !wet) || surfTried_[k]) continue;
    surfTried_[k] = true;
    std::string why;
    modernSurf_[k] = Ahead(SurfNow(k),
                           [&] { return ModernPipeline((k & 1) != 0, &why, (k & 2) != 0, true, (k & 4) != 0); });
    if (!modernSurf_[k]) fprintf(stderr, "render: the water cannot show the surf (%s)\n", why.c_str());
  }
}

// [ocean] The ocean's variant of the modern water (key: 1 the ripples' field, 2 winter, 4 the surf, 8 the wet beach, [lift]
// 16 lifted by the waves), made the first time it is wanted.
gfx::Pipeline Water::OceanPipeline(int key, bool now) {
  if (!oceanTried_[key]) {
    oceanTried_[key] = true;
    std::string why;
    oceanPipes_[key] = Ahead(now, [&] { return ModernPipeline((key & 1) != 0, &why, (key & 2) != 0, (key & 4) != 0, (key & 8) != 0, true, (key & 16) != 0); });
    if (!oceanPipes_[key]) fprintf(stderr, "render: the water cannot show the ocean (variant %d: %s)\n", key, why.c_str());
  }
  return oceanPipes_[key];
}

void Water::PrepareOcean(bool ripples, bool winter, bool surf, bool wet, bool lift) {
  if (!map_ || !map_->water.present || !modern_) return;
  KeepVariants();
  // ([foamgrid] the ocean's variants made with the foam grid's code while Ocean::foamGrid is on, and made again when it
  // is switched: off, the very shaders they were)
  if (ocean.foamGrid != foamGridBuilt_) {
    DropBeside();  // [lookswap] (asked for with the other: again)
    foamGridBuilt_ = ocean.foamGrid;
    for (int k = 0; k < 32; ++k) {
      if (oceanPipes_[k]) device_->Destroy(oceanPipes_[k]);
      oceanPipes_[k] = {};
      oceanTried_[k] = false;
    }
  }
  // (the variants the options on now may want: with the ripples' field or without it, in winter or not, with the surf;
  // [lift] lifted, or flat while the lift is off; [prebuild] with the lift on, the flat ones too: Draw takes them the frames
  // the lifted grid has no patch (Ocean::Lifted false: none of its patches placed), and Chris's second test froze 3.1 s an hour in, the
  // first such frame, for one of them (the driver 1.8 s of it))
  // ([firstwater] never the wet beach without the surf: Draw asks for none, and its shader is the one without)
  for (int k = 0; k < 32; ++k) {
    if (((k & 1) != 0 && !ripples) || ((k & 2) != 0 && !winter) || ((k & 4) != 0 && !surf) || ((k & 8) != 0 && !((k & 4) != 0 && wet)) || ((k & 16) != 0 && !lift)) continue;
    OceanPipeline(k, OceanNow(k));
  }
}

void Water::PrepareWinter(bool ripples) {
  if (!map_ || !map_->water.present || !modern_) return;
  KeepVariants();
  const int k = ripples ? 1 : 0;
  if (winterTried_[k]) return;
  winterTried_[k] = true;
  std::string why;
  modernWinter_[k] = Ahead(PlainNow(true), [&] { return ModernPipeline(ripples, &why, true); });
  if (!modernWinter_[k]) fprintf(stderr, "render: the water cannot show winter (%s)\n", why.c_str());
}

bool Water::Load(const MapData* map, std::string* error) {
  map_ = map;
  ripples.SetMap(map);
  surf.SetMap(map);
  ocean.SetMap(map);  // [ocean]
  if (!map->water.present) return true;
  if (!pipeline_) {
    mirrorFineBuilt_ = mirrorFine;  // [mirrorfine]
    ownEdgeBandBuilt_ = ownEdgeBand;  // [edgesea]
    deepSeaBuilt_ = deepSea;          // [deepsea]
    bedLightBuilt_ = bedLight;
    mirrorGrainBuilt_ = mirrorGrain;  // [mirrorgrain]
    clearWaterBuilt_ = clearWater;    // [clearwater]
    leanBuilt_ = lean;                // [lean]
    std::copy(mirrorFoot, mirrorFoot + 6, mirrorFootBuilt_);
    pipeline_ = PlainPipeline(error);
    if (!pipeline_) return false;
    const float corners[12] = {0, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 1};
    gfx::BufferDesc bd;
    bd.stride = 8;
    bd.size = sizeof corners;
    bd.data = corners;
    vertices_ = device_->CreateBuffer(bd);
    // the modern look's water
    modern_ = ModernPipeline(false, error);
    if (!modern_) return false;
  }
  waterMap_ = map->waterMap.empty() ? gfx::Texture{} : textures_->FromDds(map->waterMap, "the map's water map");
  if (!waterMap_) waterMap_ = textures_->White();
  for (int i = 0; i < 4; ++i) waves_[i] = textures_->Get(map->water.waves[i].texture, textures_->FlatNormal());
  sky_ = textures_->Get(map->water.cubemap, textures_->GreyCube());
  return true;
}

void Water::Draw(const View& view) { DrawWith(view, nullptr, {}, {}); }

void Water::PrepareClassic(bool land) {  // [edgelive]
  if (classicOutsideTried_ || !pipeline_ || !land) return;
  classicOutsideTried_ = true;
  std::string why;
  classicOutside_ = PlainPipeline(&why, true);
  if (!classicOutside_) fprintf(stderr, "render: the classic water past the map's edge cannot be drawn by the land there (%s)\n", why.c_str());
}

void Water::AddAfloat(Vec3 position, const Quat& orientation, Vec3 lo, Vec3 hi) {
  if (!map_ || !map_->water.present) return;
  const float level = map_->water.elevation;
  // (in the water: reaching down to it, and not deep under it; and over water deep enough to float in)
  if (position.y + lo.y > level + 0.3f || position.y + hi.y < level - 1.0f) return;
  const Vec3 middle = position + Rotate(orientation, (lo + hi) * 0.5f);
  if (map_->Height(middle.x, middle.z) > level - 0.6f) return;
  Vec3 forward = Rotate(orientation, {0, 0, 1});
  forward.y = 0;
  forward = Length(forward) > 1e-3f ? Normalize(forward) : Vec3{0, 0, 1};
  // (its box seen from above, a little wider: what hangs under it, its floats, lies within its model's bounds)
  constexpr float kMargin = 0.2f;
  afloat_.push_back({middle.x, middle.z, forward.x, forward.z, (hi.z - lo.z) * 0.5f + kMargin, (hi.x - lo.x) * 0.5f + kMargin, 0});
}

void Water::DrawModern(const View& view, const Camera& camera, gfx::Texture behind, gfx::Texture sceneDepth) { DrawWith(view, &camera, behind, sceneDepth); }

void Water::DrawWith(const View& view, const Camera* camera, gfx::Texture behind, gfx::Texture sceneDepth) {
  if (!map_ || !map_->water.present || !pipeline_) return;
  KeepVariants();  // [mirrorfine]
  shown_ = shown_ || camera;  // [lookswap]
  const MapWater& w = map_->water;
  WaterConstants c = {};
  c.mapSize[0] = static_cast<float>(map_->width);
  c.mapSize[1] = static_cast<float>(map_->height);
  c.mapSize[2] = 1.0f / static_cast<float>(map_->width);
  c.mapSize[3] = 1.0f / static_cast<float>(map_->height);
  c.surfaceColor[0] = w.surfaceColor.x;
  c.surfaceColor[1] = w.surfaceColor.y;
  c.surfaceColor[2] = w.surfaceColor.z;
  c.surfaceColor[3] = w.elevation;
  c.lerpAndFresnel[0] = w.colorLerp.x;
  c.lerpAndFresnel[1] = w.colorLerp.y;
  c.lerpAndFresnel[2] = w.fresnelBias;
  c.lerpAndFresnel[3] = w.fresnelPower;
  c.reflection[0] = w.unitReflection;
  c.reflection[1] = w.skyReflection;
  c.reflection[2] = w.sunShininess;
  c.reflection[3] = w.sunGlow;
  Vec3 sun = Normalize(w.sunDirection);
  c.sunDirection[0] = sun.x;
  c.sunDirection[1] = sun.y;
  c.sunDirection[2] = sun.z;
  c.sunColor[0] = w.sunColor.x;
  c.sunColor[1] = w.sunColor.y;
  c.sunColor[2] = w.sunColor.z;
  for (int i = 0; i < 4; ++i) {
    c.normalRepeat[i] = w.normalRepeat[i];
    c.movement[i][0] = w.waves[i].movement.x;
    c.movement[i][1] = w.waves[i].movement.y;
  }
  const bool modern = camera && modern_ && behind && sceneDepth;
  if (modern) {
    Vec3 right, up, back;
    camera->Axes(&right, &up, &back);
    // [shoreline] (a picture shifted by the upscaler's jitter: the line of sight its pixels truly hold)
    back = view.BackForPixels(right, up, back, std::tan(camera->fovY * 0.5f), static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1)));
    const float axes[12] = {right.x, right.y, right.z, std::tan(camera->fovY * 0.5f),
                            up.x, up.y, up.z, static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1)),
                            back.x, back.y, back.z, camera->zNear};
    std::memcpy(c.cameraRight, axes, sizeof axes);
    if (ground_) c.groundInfo[0] = groundUnit_;  // [floatfoam]
    c.groundInfo[1] = shoreSoak ? 1.0f : 0.0f;    // [bigtest]
    c.groundInfo[2] = static_cast<float>(shoreFoam);  // [m1foam] (0: none, as before)
    c.groundInfo[3] = strongMirror ? 1.0f : 0.0f;  // [seamirror]
    if (colours.given) {  // [mapwater] (in the places of numbers the modern water does not read)
      for (int k = 0; k < 3; ++k) c.lerpAndFresnel[k] = colours.shallow[k], c.reflection[k] = colours.deep[k], c.sunColor[k] = colours.kept[k];
      c.lerpAndFresnel[3] = colours.fall, c.reflection[3] = colours.hidden;
    }
    if (fxMirror) {  // [fxmirror]
      c.fxMirror[0] = 1;
      c.fxMirror[1] = fxMirrorReach;
      c.fxMirror[2] = fxMirrorStrength;
      c.fxMirror[3] = fxMirrorView ? 1.0f : 0.0f;
    }
  }
  // with ripples on the water this frame (ripples.h): the modern water that reads their field
  if (modern && ripples.Active()) PrepareRipples();
  bool rippling = modern && ripples.Active() && modernRipples_;
  // with snow lying (winter_water.h): the water's winter pipeline, with the ripples' field or without
  bool wintry = modern && view.constants.winterWater[0] > 0;
  if (wintry) PrepareWinter(rippling);
  // [surf] with the surf on (surf.h): the water's surf pipeline of the same kind, its constants and its field
  // ([shore] the wet beach's with World::waterDetail on: the view's shore.x)
  bool wet = view.constants.shore[0] > 0.5f;
  if (modern && surf.Active()) PrepareSurf(rippling, wintry, wet);
  bool surfed = modern && surf.Active() && modernSurf_[(rippling ? 1 : 0) | (wintry ? 2 : 0) | (wet ? 4 : 0)];
  // [ocean] with the ocean on (ocean.h): its variant of the same kind, its constants and its field
  bool lifted = modern && ocean.Lifted();  // [lift]
  bool oceaned = modern && ocean.Active() && OceanPipeline((rippling ? 1 : 0) | (wintry ? 2 : 0) | (surfed ? 4 : 0) | (surfed && wet ? 8 : 0) | (lifted ? 16 : 0), true);
  if (modern) {  // [firstwater]
    const Kind wanted{rippling, wintry, surfed, wet, oceaned, lifted};
    if (oceaned || surfed || !(drawn.ocean || drawn.surf)) last_ = wanted;  // (not a side picture's, which has neither)
    if (const gfx::Pipeline p = aheadLater ? PipelineOf(wanted) : gfx::Pipeline{}; p && !device_->PipelineReady(p)) device_->HurryPipeline(p);
    const Kind k = standIns ? StandIn(wanted) : wanted;
    rippling = k.rippling, wintry = k.wintry, surfed = k.surfing, wet = k.wet, oceaned = k.oceanic, lifted = k.lifted;
  }
  const gfx::Pipeline winter = wintry ? modernWinter_[rippling ? 1 : 0] : gfx::Pipeline{};
  if (rippling) {
    std::memcpy(c.rippleArea, ripples.Area(), sizeof c.rippleArea);
    const float look[4] = {kRippleTilt, kRippleFoamSlope, kRippleWaterline, ripples.view};
    std::memcpy(c.rippleLook, look, sizeof look);
  }
  const gfx::Pipeline surfing = surfed ? modernSurf_[(rippling ? 1 : 0) | (wintry ? 2 : 0) | (wet ? 4 : 0)] : gfx::Pipeline{};
  if (surfing) surf.Constants(c.surfArea, c.surfLook, c.surfLook2, c.surfLook3);
  const gfx::Pipeline oceanic = oceaned ? oceanPipes_[(rippling ? 1 : 0) | (wintry ? 2 : 0) | (surfing ? 4 : 0) | (surfing && wet ? 8 : 0) | (lifted ? 16 : 0)]
                                        : gfx::Pipeline{};
  // [edgelive] the classic look's water by the sculpted land's heights past the map's edge, where such land is drawn
  if (!modern) PrepareClassic(static_cast<bool>(ocean.outside.heights));
  const bool outside = !modern && classicOutside_ && ocean.outside.heights;
  if (outside) HurryClassic();
  device_->SetPipeline(oceanic ? oceanic : surfing ? surfing : winter ? winter : rippling ? modernRipples_ : modern ? modern_ : outside ? classicOutside_ : pipeline_);
  if (outside) {
    float more[8] = {};
    std::copy(ocean.outside.grid, ocean.outside.grid + 4, more);
    more[4] = ocean.outside.scale;
    more[5] = w.elevation - w.elevationAbyss > 0.01f ? 1 / (w.elevation - w.elevationAbyss) : 0.0f;
    device_->SetConstants(2, more, sizeof more);
    device_->SetTexture(6, ocean.outside.heights);
  }
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &c, static_cast<uint32_t>(surfing ? sizeof c : rippling ? offsetof(WaterConstants, surfArea) : offsetof(WaterConstants, rippleArea)));
  if (oceanic) {
    if (ocean.foamPatches > 0 && !patchesTried_) {  // [foampatch] the visuals track's foam patches, the first time they are wanted
      patchesTried_ = true;
      std::vector<std::string> paths;
      for (int k = 0; k < 8; ++k) paths.push_back("/remastered/env/remaster/sea_foam/foam_patch_" + std::to_string(k) + ".dds");
      std::vector<bool> present;
      ocean.patches = textures_->Layers(paths, &present);
      // (each patch's main way: foam_patches.json, main_direction_deg, in its picture's own frame)
      JsonValue root;
      std::string why;
      if (auto json = textures_->ReadFile("/remastered/env/remaster/sea_foam/foam_patches.json"); json && ReadJson(*json, &root, &why)) {
        const std::vector<JsonValue>& list = root["patches"].items;
        for (size_t k = 0; k < 8 && k < list.size(); ++k)
          ocean.patchTurn[k] = static_cast<float>(list[k]["main_direction_deg"].NumberOr(0)) * 3.14159265f / 180;
      }
      ocean.wake = textures_->GetOptional("/remastered/env/remaster/sea_foam/foam_wake.dds", textures_->Black());  // [foamwake]
      ocean.crest = textures_->GetOptional("/remastered/env/remaster/sea_foam/foam_crest.dds", gfx::Texture{});  // [foamloop]
      ocean.churn = textures_->GetOptional("/remastered/env/remaster/sea_foam/foam_wake_churn.dds", gfx::Texture{});
      int found = 0;
      for (bool b : present) found += b;
      printf("render: the sea's foam patches: %d of 8%s\n", found, ocean.patches ? "" : " (none: the whitecaps' own pattern)");
    }
    device_->SetConstants(2, ocean.ShaderConstants(), ocean.ShaderConstantsSize());
    ocean.Bind();
  }
  if (modern) {
    // [floatfoam] what floats, the nearest to the eye first (the lifted water's grid sets its own constants there)
    float afloat[4 + 8 * kAfloatMost] = {};
    const Vec3 eye = camera->Eye();
    for (Afloat& a : afloat_) a.away = (a.x - eye.x) * (a.x - eye.x) + (a.z - eye.z) * (a.z - eye.z);
    const size_t count = std::min(afloat_.size(), kAfloatMost);
    std::partial_sort(afloat_.begin(), afloat_.begin() + static_cast<std::ptrdiff_t>(count), afloat_.end(),
                      [](const Afloat& a, const Afloat& b) { return a.away < b.away; });
    afloat[0] = static_cast<float>(count);
    for (size_t k = 0; k < count; ++k) {
      const Afloat& a = afloat_[k];
      const float row[8] = {a.x, a.z, a.forwardX, a.forwardZ, a.halfLength, a.halfBeam, 0, 0};
      std::memcpy(afloat + 4 + 8 * k, row, sizeof row);
    }
    device_->SetConstants(kWaterAfloatSlot, afloat, static_cast<uint32_t>(sizeof(float) * (4 + 8 * count)));
  }
  if (modern) {
    device_->SetTexture(6, behind);
    device_->SetTexture(7, sceneDepth);
    device_->SetTexture(kFxMirrorSlot, fxMirror ? fxMirror : textures_->Black());  // [fxmirror]
    if (ground_) device_->SetTexture(kWaterGroundSlot, ground_);  // [floatfoam]
  }
  if (surfing) device_->SetTexture(kSurfFieldSlot, surf.Field());
  if (rippling) device_->SetTexture(8, ripples.Surface());
  device_->SetTexture(0, waterMap_);
  for (int i = 0; i < 4; ++i) device_->SetTexture(1 + i, waves_[i]);
  device_->SetTexture(5, sky_);
  if (oceanic && lifted) {
    ocean.DrawGrid();  // [lift] (the camera's grid, lifted by the waves)
  } else {
    device_->SetVertexBuffer(vertices_);
    device_->Draw(6);
  }
  if (rippling) device_->SetTexture(8, {});  // (the field is written again next frame: not left bound)
  if (surfing) device_->SetTexture(kSurfFieldSlot, {});
  if (oceanic) ocean.Unbind();  // [ocean] (its field too)
  if (outside) device_->SetTexture(6, {});  // [edgelive]
  if (modern && ground_) device_->SetTexture(kWaterGroundSlot, {});  // [floatfoam]
  if (modern) device_->SetTexture(kFxMirrorSlot, {});                // [fxmirror] (drawn into again next frame: not left bound)
}

}  // namespace render
