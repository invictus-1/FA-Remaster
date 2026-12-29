#include "energy_shields.h"

#include "cinematic.h"  // [densebranch]

#include "fx_mirror.h"

#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

#include "lighting.h"
#include "dome_cover.h"  // [domecover]
#include "original_shield.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kMostLit = 32;  // bubbles whose light on what is inside them each pixel adds up (the nearest)
constexpr int kMostHits = 8;  // a bubble's hits at once (the newest)
constexpr int kFrameFloats = 16 + 4 + kMostLit * 8 + 8 * 4;  // the frame's constants ([shellglint] its row after the ground's; [softshell] the last)

// Two passes over each bubble's dome (its own mesh, at the place the frame has it):
//  InsidePS, over the shell nearest the eye, before anything see-through: the picture behind it (Post::CopyBehind),
//    taken from a little to the side (the bending), with the bubbles' light on what is inside them.
//  ShellPS, over both sides of the shell, blended over that: the plain bubble's look (mesh_renderer.cpp, kind 3: its
//    faction's tint, brighter toward the rim, its pattern of the albedo's red times green at two sizes drifting
//    against each other), and the rings of its hits, its pattern flaring, its weakening.
// The way out from the bubble's centre is taken from the sphere itself (the domes are spheres), not from the mesh.
const char kShader[] = R"hlsl(
cbuffer Shields : register(b1) {
  row_major float4x4 fromScreen;  // the picture's place (-1..1, y up) and depth -> the world (viewProj's inverse)
  float4 frameInfo;                // x: bubbles in `lit`; y: how much they bend what is behind; z: how much light they
                                   // throw on what is inside; w: how strong their rings are
  float4 lit[64];                  // the bubbles whose light falls inside them: (centre, radius), (tint, strength)
  float4 shellLook;                // [litshell] x: [clearshell] how much of the hex shell's haze at rest (its mirror, its
                                   // tint toward the rim); y: its hex lines' strength; z: its glow where it meets the ground and
                                   // what stands in it (the bubbles with the lit shell); w: [clearshell] how much of its hex
                                   // lines at rest
  float4 shellRest;                // [clearshell] x: how much of the far side's look at rest, seen through the near side from
                                   // outside; y: the slow shimmer of what is behind, at rest; z, w: how deep and how fast a
                                   // weak hex shield's cells flicker
  float4 shellMore;                // [clearshell] x: rain's sparks filling the hex's cells (as of 2026-10-28); y: rain's faint
                                   // shimmer along the lines; z: 1 = what stands up out of the ground (units) is not bent; w: 1 =
                                   // the horizon in the hex shell's mirror soft
  float4 shellGround;              // [clearshell] the map's ground (groundHeights): x, y its width and height; z: world units of
                                   // its heights' largest value (0: not bound); w: how far above it a thing stands up
  // (shellGlint.w: [aeondomes] 0 the Aeon's as before; else 1 + how strong the light flowing over it at rest)
  float4 shellGlint;               // [shellglint] x: how strong the sun's mirror image on the lit shell; y: 1 = also while the
                                   // sun is low (as before)
  float4 shellCover;               // [domecover] x: EnergyShields::cover (0 all of every dome; 1, 2, 3); [softshell] y: how soft
                                   // the shell meets what is behind it (0: cut, as before); z: how much of
                                   // the light of the Seraphim's veins stays where its shell is made thinner (0: thinner with it); w: [serahit] a
                                   // hit on a Seraphim shell: 0 rings and ticks, 1 a wave through its own veins, 2 soft fields
  float4 shellThin;                // [softshell] how much of each faction's shell at rest (1: as before)
  float4 shellSea;                 // [deepshell] x: the water's level (-1e9: none)
};
cbuffer Bubble : register(b2) {
  float4 row0, row1, row2;  // the dome's model -> world
  float4 sphere;            // its centre and radius, world units
  float4 tintHealth;        // its faction's tint (as the plain bubble has it); w: how much of the shield is left (0..1)
  float4 info;              // x: its hits; y: 1 = the eye is inside it; z: a number of its own (its stutter); w: [litshell]
                            // the lit shell: its hex's steps to an icosahedron's edge, or -(1 + whose) from the base game's
                            // look of whose shield it is (0 UEF, 1 Aeon, 2 Cybran, 3 Seraphim); 0: the plain shell
  float4 hits[8];           // xyz: the way from its centre to where it was struck; w: how many seconds ago
  float4 hitSizes[2];       // [serahit] how large each hit was (1: one in twenty-five of the shield)
};
Texture2D albedoMap : register(t0);  // the dome's texture (its faction's pattern)
Texture2D normalsMap : register(t3);    // [basepattern] (ShellPS) its other textures, for the base game's look of it
Texture2D specularMap : register(t4);
Texture2D secondaryMap : register(t5);
Texture2D behind : register(t1);     // the picture as it was before the bubbles (InsidePS only)
Texture2D<float> groundHeights : register(t6);  // [clearshell] the map's ground (Terrain::HeightTexture, one a grid point)
#if SAMPLES > 1
Texture2DMS<float> sceneDepth : register(t2);
#define SCENE_DEPTH(at, s) sceneDepth.Load(at, s)
#else
Texture2D<float> sceneDepth : register(t2);
#define SCENE_DEPTH(at, s) sceneDepth.Load(int3(at, 0))
#endif

struct VIn {
  float3 position : POSITION;
  float3 normal : NORMAL;  // [clearshell]
  float4 uv : TEXCOORD0;
};
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float2 uv : TEXCOORD1;
  float3 normal : TEXCOORD2;  // [clearshell] the dome's own, in the world (its way out or in, as the mesh has it)
};

// [domecover] Whether another dome's near side lies nearer the eye than this place of this one (EnergyShields::cover;
// dome_cover.h). Among the bubbles in `lit`: the nearest kMostLit, which are those that can hide another.
bool OtherDomeNearer(float3 world) {
  float3 way = world - cameraPosition;
  float far = length(way);
  way /= max(far, 1e-4);
  float own = DomeEntry(cameraPosition, way, sphere, 1);
  if (own > 1e29) own = far;
  int count = (int)(frameInfo.x + 0.5);
  [loop] for (int b = 0; b < count; ++b)
    if (DomeEntry(cameraPosition, way, lit[b * 2], 0.99) < own) return true;
  return false;
}

VOut VS(VIn i) {
  VOut o;
  float4 p = float4(i.position, 1);
  o.world = float3(dot(row0, p), dot(row1, p), dot(row2, p));
  o.position = mul(viewProj, float4(o.world, 1));
  o.uv = i.uv.xy;
  o.normal = float3(dot(row0.xyz, i.normal), dot(row1.xyz, i.normal), dot(row2.xyz, i.normal));
  return o;
}

// A hit's rings: three crests running out over the shell from where it struck, the first the strongest, at kSpeed
// radians a second (the same time across a small bubble as a large one), fading over kLife seconds (the game's
// flash lasts two) and as they spread.
static const float kSpeed = 1.5;
static const float kLife = 1.9;
static const float kSpacing = 0.17;  // radians between a hit's crests
static const float kWidth = 0.035;   // a crest's width, radians

// At a point of the shell (n: its way out from the centre): how high the rings stand there (h), which way the shell
// leans along itself there (lean: away from a hit where a crest rises toward the point, unit-less), and how much
// the place where a hit just struck glows (flare).
void Ripples(float3 n, out float h, out float3 lean, out float flare) {
  h = 0;
  lean = 0;
  flare = 0;
  int count = (int)(info.x + 0.5);
  for (int k = 0; k < count; ++k) {
    float3 d = hits[k].xyz;
    float age = hits[k].w;
    float c = clamp(dot(n, d), -1, 1);
    float a = acos(c);  // radians over the shell from where it struck
    float life = saturate(1 - age / kLife);
    float s = life * life / (1 + 2.0 * a);
    float x = age * kSpeed - a;  // how far the front has run past this point
    float wave = 0, slope = 0;
    [unroll] for (int j = 0; j < 3; ++j) {
      float y = (x - j * kSpacing) / kWidth;
      float g = exp(-y * y) * (j == 0 ? 1.0 : j == 1 ? 0.55 : 0.3);
      wave += g;
      slope += g * y;  // (the crest's rise toward the hit side and fall beyond it)
    }
    h += wave * s;
    float3 away = n * c - d;  // along the shell, away from where it struck
    float along = length(away);
    if (along > 1e-4) lean += away * (slope * s / along);
    float since = saturate(1 - age / 0.9);
    flare += exp(-a * a * 12) * since * since;
  }
}

// [litshell] (Chris, 2026-10-28: the hex shield should take the world's light, not be the original's look made fancier; a
// finer hex.) A hex of cells over the whole sphere, as a geodesic dome is made: an icosahedron's twenty faces (kIcoA..C,
// made with the shader: IcosahedronBlock), each with a triangular lattice of `f` steps to an edge, laid out onto the sphere;
// the cells round its points are hexagons (twelve pentagons where its corners are), and the points along an edge are
// both faces' alike, so the hex runs on across it.
// For a place p on the sphere: its cell (a number of its own), the cell's middle on the sphere, and how far it is from the
// cell's border (0 on it, 1 at its middle).
void HexCell(float3 p, float f, out float cell, out float3 middle, out float border) {
  // (its face: the one whose middle is nearest)
  int face = 0;
  float best = -2;
  [loop] for (int k = 0; k < 20; ++k) {
    float d = dot(p, normalize(kIcoA[k] + kIcoB[k] + kIcoC[k]));
    if (d > best) best = d, face = k;
  }
  float3 A = kIcoA[face], B = kIcoB[face], C = kIcoC[face];
  // onto the face's plane, from the centre; there in the face's own steps (u along AB, v along AC), f to an edge
  float3 nF = normalize(cross(B - A, C - A));
  float3 q = p * (dot(nF, A) / max(dot(nF, p), 1e-4)) - A;
  float3 e1 = B - A, e2 = C - A;
  float a11 = dot(e1, e1), a12 = dot(e1, e2), a22 = dot(e2, e2), b1 = dot(q, e1), b2 = dot(q, e2);
  float det = a11 * a22 - a12 * a12;
  float2 uv = float2(a22 * b1 - a12 * b2, a11 * b2 - a12 * b1) / det * f;
  // the triangular lattice in a plane of its own (a step 1 long): its points' cells are regular hexagons
  static const float kHalfRoot3 = 0.8660254;
  float2 at = float2(uv.x + uv.y * 0.5, uv.y * kHalfRoot3);
  float2 base = floor(uv);
  float2 nearest = base;
  float d1 = 1e9;
  [unroll] for (int s = 0; s < 4; ++s) {
    float2 g = base + float2(s % 2, s / 2);
    float2 c = float2(g.x + g.y * 0.5, g.y * kHalfRoot3);
    float d = dot(at - c, at - c);
    if (d < d1) d1 = d, nearest = g;
  }
  float2 off = at - float2(nearest.x + nearest.y * 0.5, nearest.y * kHalfRoot3);
  float most = max(abs(off.x), max(abs(dot(off, float2(0.5, kHalfRoot3))), abs(dot(off, float2(-0.5, kHalfRoot3)))));
  border = saturate((0.5 - most) * 2);
  middle = normalize(A + (nearest.x * e1 + nearest.y * e2) / f);
  cell = dot(floor(middle * 977 + 0.5), float3(1, 57, 3361));  // (the same for a point both faces share)
}

// [hitpatterns] (Chris, 2026-10-28: as the UEF's hexagons, each faction's shield its own pattern when shot at.) Where a
// hit's rings pass, light runs along a faction's own lines (faint at rest):
//  - the Aeon's: flowing curved seams, as light caught in water (the edges of a slowly drifting cellular noise over the
//    sphere, at two sizes);
//  - the Cybran's: a circuit board's traces, straight and turning at right angles, with their pads (laid on the six faces
//    of a cube round the sphere), the current crackling along them;
//  - the Seraphim's: round each hit, rings broken into arcs and ticks pointing out from it, as an alien glyph that flares.
// Each 0..1 (how much of a line is there), faded where its lines are finer than a few pixels.
float3 PatternHash3(float3 p) {
  p = frac(p * float3(0.1031, 0.1030, 0.0973));
  p += dot(p, p.yxz + 33.33);
  return frac((p.xxy + p.yxx) * p.zyx);
}
float AeonSeams(float3 q) {  // (the cellular noise's edges at q: 0 on them, more away)
  float3 c = floor(q), f = q - c;
  float d1 = 9, d2 = 9;
  [unroll] for (int k = 0; k < 27; ++k) {
    float3 o = float3(k % 3, (k / 3) % 3, k / 9) - 1;
    float3 r = o + PatternHash3(c + o) - f;
    float d = dot(r, r);
    if (d < d1) d2 = d1, d1 = d;
    else if (d < d2) d2 = d;
  }
  return sqrt(d2) - sqrt(d1);
}
float AeonPattern(float3 n, float radius) {
  float3 q = n * max(radius / 2.6, 1) + float3(0.07, 0.11, -0.05) * time;
  float e1 = AeonSeams(q), e2 = AeonSeams(q * 2.13 + 7.1);
  float a1 = max(fwidth(e1), 1e-4), a2 = max(fwidth(e2), 1e-4);
  return max((1 - smoothstep(0.04, 0.04 + a1 * 2, e1)) * saturate(1.5 - a1 * 6),
             0.55 * (1 - smoothstep(0.03, 0.03 + a2 * 2, e2)) * saturate(1.5 - a2 * 6));
}
// [aeondomes] (Chris, 2026-12-22: "Yes, build it"; the visuals track: the seams, straight bars, "read as Cybran") light on
// moving water in their place: thin bright lines where two slow, bent noises cross their middles, drifting over the dome.
// A hit's rings there: four round ones running out over a part of the dome (two fifths of its radius), fast, then slower, and
// gone within 1.2 s (`h`); what the front has passed (`wet`); the spot where it struck (`spot`).
void AeonRings(float3 n, float radius, out float h, out float wet, out float spot) {
  h = wet = spot = 0;
  for (int k = 0; k < (int)(info.x + 0.5); ++k) {
    float age = hits[k].w, left = saturate(1 - age / 1.2);
    float away = acos(clamp(dot(n, hits[k].xyz), -1, 1));  // (radians over the dome)
    float front = 0.42 * (1 - exp(-3.2 * age)), width = max(0.016, fwidth(away) * 0.8);  // (a share of the dome, small or large)
    [unroll] for (int j = 0; j < 4; ++j) {
      float ring = front - j * 0.075, x = (away - ring) / width;
      if (ring > 0) h += exp(-x * x) * (1 - 0.2 * j) * left * sqrt(left);
    }
    wet += (1 - smoothstep(front - 0.12, front + 0.03, away)) * left * left * smoothstep(0.03, 0.25, age);
    spot += exp(-away * away * 700) * saturate(1 - age / 0.15);
  }
}
float AeonWater(float3 n, float radius) {
  float3 q = n * max(radius / 1.9, 2);
  float3 bend = float3(CloudNoise(q * 0.7 + float3(0, time * 0.11, 3.1)), CloudNoise(q * 0.7 + float3(7.7, 1.9, time * 0.09)), CloudNoise(q.zxy * 0.7 + float3(time * 0.1, 5.3, 2.7))) - 0.5;
  q += bend * 2.6;
  float a = abs(CloudNoise(q + float3(0, time * 0.13, 0)) - 0.5) * 2, b = abs(CloudNoise(q.yzx * 1.7 + float3(4.4, 0, -time * 0.17)) - 0.5) * 2;
  float da = max(fwidth(a), 1e-4), db = max(fwidth(b), 1e-4);
  float lineA = exp(-a / max(0.07, da)) * saturate(1.6 - da * 5), lineB = exp(-b / max(0.05, db)) * saturate(1.6 - db * 5);
  return saturate(lineA + 0.5 * lineB + 1.2 * lineA * lineB) * (0.55 + 0.45 * CloudNoise(q * 0.5 + 9.1));
}
float CybranPattern(float3 n, float radius, out float crackle) {
  // (the cube's face the place is on, and the place on it)
  float3 m = abs(n);
  float2 p = m.x > m.y && m.x > m.z ? n.yz / m.x : m.y > m.z ? n.xz / m.y : n.xy / m.z;
  float face = m.x > m.y && m.x > m.z ? 1 : m.y > m.z ? 2 : 3;
  p *= max(radius / 2.2, 1);
  float2 cell = floor(p), f = p - cell - 0.5;
  float3 r = PatternHash3(float3(cell, face * 17.3));
  float w = 0.07, aa = max(fwidth(p.x), 1e-4) * 1.5;
  float across = abs(f.y), along = abs(f.x);
  // (a trace straight across the cell, either way, or turning in it; a pad where some end)
  float trace;
  if (r.x < 0.34) trace = 1 - smoothstep(w, w + aa, abs(f.y));
  else if (r.x < 0.68) trace = 1 - smoothstep(w, w + aa, abs(f.x));
  else trace = max((1 - smoothstep(w, w + aa, abs(f.y))) * step(0, r.y < 0.5 ? f.x : -f.x),
                   (1 - smoothstep(w, w + aa, abs(f.x))) * step(0, r.z < 0.5 ? f.y : -f.y));
  float pad = r.y > 0.7 ? 1 - smoothstep(0.16, 0.16 + aa, max(abs(f.x), abs(f.y))) : 0;
  pad *= smoothstep(0.08 - aa, 0.08, max(abs(f.x), abs(f.y)));  // (a square ring)
  // (current: a spark running along each trace now and then)
  crackle = 0.45 + 0.55 * step(0.55, frac(sin(dot(cell, float2(12.9898, 78.233)) + floor(time * 18) * 1.37) * 43758.5453));
  return max(trace, pad) * saturate(1.5 - aa * 4);
}
float SeraphimPattern(float3 n) {
  float glyph = 0;
  int count = (int)(info.x + 0.5);
  float px = max(length(fwidth(n)), 1e-5);  // (radians a pixel; derivatives taken before the loop, whose flow varies)
  for (int k = 0; k < count; ++k) {
    float3 d = hits[k].xyz;
    float age = hits[k].w;
    float a = acos(clamp(dot(n, d), -1, 1));
    float life = saturate(1 - age / kLife);
    float front = age * kSpeed;  // (as far as its rings have run)
    if (life <= 0 || a > front + 0.1) continue;
    // (its own frame: the way round the hit)
    float3 x = normalize(cross(abs(d.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0), d)), y = cross(d, x);
    float3 aside = n - d * dot(n, d);
    float turn = atan2(dot(aside, y), dot(aside, x)) / 6.2831853 + 0.5;
    float ring = a / 0.07;  // (rings 0.07 radians apart)
    float which = floor(ring), within = abs(frac(ring) - 0.5);
    float aa = px / 0.07;
    float lineRing = 1 - smoothstep(0.03, 0.03 + aa * 1.5, within);
    // (each ring broken into arcs of its own count and offset)
    float arcs = 3 + fmod(which * 2, 5);
    float arc = frac(turn * arcs + which * 0.37);
    lineRing *= step(0.18, arc) * step(arc, 0.82);
    // (ticks pointing out from the hit between the rings)
    float tick = frac(turn * 24 + which * 0.5);
    float lineTick = (1 - smoothstep(0.04, 0.04 + px * 24 / (6.2831853 * max(sin(a), 0.05)) * 1.5, abs(tick - 0.5) * 2 - 0.92)) * step(0.5, frac(ring));
    lineTick *= step(0.62, frac(sin(which * 7.7 + floor(turn * 24)) * 43758.5453));
    float g = max(lineRing, lineTick * 0.8) * saturate(1.5 - aa * 4);
    // (lit where the rings have run, brightest just behind the front, the inner ones fading first)
    float lit = smoothstep(front + 0.08, front - 0.02, a) * (0.35 + 0.65 * exp(-(front - a) * 4));
    glyph = max(glyph, g * lit * life * life);
  }
  return glyph;
}

// [serahit] (Chris's big test, 2026-12-29: the Seraphim's base look is "kinda glowing wavy lava lap like", a hit's should match
// it.) No rings and ticks: from where it struck a slow thick wave laps outward through the shell's own veins, its front
// wavering as a liquid's, a weaker one behind it, and what they have passed glows on and sinks back, all within 1.6 seconds.
// `lap`: how high the wave stands there, `wet`: what it has passed, `spot`: where it has just struck. Of several hits the
// strongest counts at each place (a shell under fire stays a shell).
void SeraphimLap(float3 n, out float lap, out float wet, out float spot) {
  lap = wet = spot = 0;
  float waver = CloudNoise(n * 5 + float3(0, time * 0.25, 3.7)) - 0.5 + 0.5 * (CloudNoise(n.zxy * 11 + float3(time * 0.3, 1.3, 0)) - 0.5);
  for (int k = 0; k < (int)(info.x + 0.5); ++k) {
    float age = hits[k].w, big = hitSizes[k >> 2][k & 3], left = saturate(1 - age / 1.6) * min(big, 1);
    float away = acos(clamp(dot(n, hits[k].xyz), -1, 1));  // (radians over the shell)
    float front = 0.5 * big * (1 - exp(-1.9 * age)), at = away + waver * 0.16 * saturate(away * 8);
    float width = (0.045 + 0.05 * age) * (0.4 + 0.6 * big), x = (at - front) / width, y = (at - front * 0.55) / width;
    x *= x > 0 ? 1.6 : 0.7;  // (steep before it, long behind)
    lap = max(lap, (exp(-x * x) + 0.45 * exp(-y * y) * smoothstep(0.2, 0.6, age)) * left * sqrt(left));
    wet = max(wet, (1 - smoothstep(front - 0.1, front + 0.02, at)) * left * left);
    spot = max(spot, exp(-away * away * 260 / (big * big)) * saturate(1 - age / 0.35) * min(big, 1));
  }
}

// The other way to match it (the visuals track's): soft round fields swell where it struck, four a hit, run together and
// apart as thick drops do, drift outward and up over about a quarter of the shell and sink back within 1.8 seconds.
// `core`: inside them, `rim`: along their joined edge.
void SeraphimFields(float3 n, out float core, out float rim) {
  float3 bend = float3(CloudNoise(n * 4 + float3(0, time * 0.22, 3.1)), CloudNoise(n * 4 + float3(7.7, 1.9, time * 0.18)), CloudNoise(n.zxy * 4 + float3(time * 0.2, 5.3, 2.7))) - 0.5;
  float3 q = normalize(n + bend * 0.16);
  float field = 0;
  for (int k = 0; k < (int)(info.x + 0.5); ++k) {
    float age = hits[k].w, big = hitSizes[k >> 2][k & 3], left = saturate(1 - age / 1.8);
    float3 d = hits[k].xyz;
    if (left <= 0 || dot(q, d) < 0.6) continue;
    float3 x = normalize(cross(abs(d.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0), d)), y = cross(d, x);
    float out_ = 0.26 * big * (1 - exp(-1.7 * age)), size = (0.05 + 0.1 * (1 - exp(-4 * age))) * (0.3 + 0.7 * big);
    float turned = dot(d, float3(37.1, 17.7, 23.3));
    [unroll] for (int j = 0; j < 4; ++j) {
      float a = turned + j * 1.75, far = out_ * (0.55 + 0.45 * frac(turned * 0.37 + j * 0.41));
      float3 c = normalize(d + (x * cos(a) + y * sin(a)) * far + float3(0, 0.09 * age, 0));
      float3 o = q - c;
      field += exp(-dot(o, o) / (size * size)) * left * (0.75 + 0.25 * left);
    }
  }
  field = min(field, 1.6);
  core = smoothstep(0.35, 1.2, field);
  float e = (field - 0.4) / 0.16;
  rim = exp(-e * e);
}

// [rainhits] (EnergyShields::rainFromHits, shellGlint.z; Chris's second test, 2026-11-04: the rain's shimmer on a shield
// "very good, exactly what I want", but he wished it came from where the rain hits, not all over) Where drops meet the
// shell's upper side, a faint ring running out from each: the ground under it in cells about a twelfth of the dome's radius
// across (0.6 to 2.5 world units: rain falls straight down, so they are laid over x and z), each cell with a drop of its
// own every 0.9 to 1.6 seconds, more of them the harder it rains, falling at a place of its own each time; its ring runs out
// to some 0.7 of a cell over 0.75 seconds, a small bright spot where it met the shell for the first quarter second.
// Smooth in time (rises and fades over tenths of a second: the same at any frame rate). `shimmer` (the old shimmer's slow
// noise, 0..1) varies how bright each is. 0..1 and a little more.
float RainHits(float3 p, float radius, float rain, float shimmer) {
  float g = clamp(radius * 0.08, 0.6, 2.5);
  float2 base = floor(p.xz / g);
  float most = 0;
  [unroll] for (int k = 0; k < 9; ++k) {
    float2 cell = base + float2(k % 3 - 1, k / 3 - 1);
    float h = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
    float every = 0.9 + 0.7 * h;  // (seconds between its drops)
    float t = time / every + h * 7.1;
    float slot = floor(t), age = frac(t) * every;  // (which drop, and seconds since it met the shell)
    float h2 = frac(sin(dot(cell, float2(39.346, 11.135)) + slot * 1.731) * 43758.5453);
    float h3 = frac(sin(dot(cell, float2(73.156, 52.235)) + slot * 2.417) * 43758.5453);
    float h4 = frac(sin(dot(cell, float2(26.651, 91.913)) + slot * 0.913) * 43758.5453);
    if (h4 > 0.3 + 0.6 * rain) continue;  // (not every cell every time: fewer in light rain)
    float2 from = (cell + 0.2 + 0.6 * float2(h2, h3)) * g;
    float d = length(p.xz - from);
    float front = (d - age * g * 0.9) / (0.1 * g);
    float ring = exp(-front * front) * smoothstep(0.0, 0.08, age) * (1 - smoothstep(0.2, 0.75, age));
    float spot = exp(-(d * d) / (0.0144 * g * g)) * (1 - smoothstep(0.0, 0.3, age));
    most = max(most, max(ring, spot));
  }
  return most * lerp(0.6, 1.3, shimmer);
}

// The shell, taking the world's light: a clear shield of energy, like glass in that it mirrors the sky and the sun and
// catches the light of what burns and shines near it (shaded where the ground or the clouds shade it, and seen through the
// air as all else); its hex of thin lines in its faction's tint, which glow on their own (more toward its rim, by night
// more than by day, each cell's a little in its own time), and its cells filled with light as a hit's rings pass over them.
//
// [deepshell] (Chris's big test, 2026-12-29, of the Bulwark's: "should be an arc like a big arc") A ball that stands with its middle
// deep under the water shows above it as a wide low cap only: its arc against the sea is what tells it is there. Its outline
// and its cover stay as strong as they were before [softshell].
bool DeepShell() { return shellSea.x > -1e8 && sphere.y < shellSea.x - 0.5 * sphere.w; }
float Softness() { return DeepShell() ? 0 : shellCover.y; }
float4 LitShell(VOut i, float3 n, float3 v) {
  float3 N = dot(n, v) >= 0 ? n : -n;  // (the side the eye sees)
  float nDotV = saturate(dot(N, v));
  float fresnel = 0.04 + 0.96 * pow(1 - nDotV, 5);
  // [softshell] (Chris's big test, 2026-12-29: shields "a tad more transparent", "should blend a bit better", "a bit too hard
  // edged") At its outline a shell was at its densest in the last pixel before nothing: it comes up over the first bit in from
  // there. And what of it is there at rest, less by its faction; what a hit does stays as strong as it was, but for that first bit at the outline.
  float softness = Softness();
  float outline = softness > 0 && info.y < 0.5 ? smoothstep(0, 0.35 * softness, nDotV) : 1;
  float rest = (DeepShell() ? 1 : shellThin[info.w > 0.5 ? 0 : clamp(int(-info.w - 0.5), 0, 3)]) * outline;
  // (the Seraphim's flanks hid what is behind them; its veins are what Chris likes in it: the cover goes, their light may stay)
  float veins = info.w < -3.5 ? lerp(rest, outline, shellCover.z) : rest;
  float dark = falling.w > 0 ? falling.w : 1;
  float3 tint = tintHealth.rgb;
  float health = saturate(tintHealth.w), weak = 1 - health;
  // its hex: the cell a place is in, and how near its border
  float lines, own = 0, calm = 1;  // calm: [calmthreads] how much of its lines is left at rest
  float3 cellN = n;
  float3 base = 0;  // [basepattern] the base game's look of it (its light), and its see-through
  float baseAlpha = 0;
  [branch] if (info.w > 0.5) {
    float cell, border;
    float3 middle;
    HexCell(n, info.w, cell, middle, border);
    float aa = max(fwidth(border), 1e-4);
    lines = (1 - smoothstep(0.06, 0.06 + aa * 1.5, border)) * saturate(1.6 - aa * 3);  // (where the cells are a few pixels across, faded)
    cellN = middle;
    own = frac(sin(cell * 12.9898 + info.z) * 43758.5453);
  } else {
    // [basepattern] (Chris, 2026-10-28: the modern shields an evolution of the base game's, in its colours) the base game's
    // look of its faction's shield (original_shield.h): its colour, see-through and patterns, as the light it gives; the
    // computed sky in the Aeon's mirror; its blotches (rain's sparks fall on them). Its surface's ways from the screen's.
    int whose = int(-info.w - 0.5);
    float3 dx = ddx(i.world), dy = ddy(i.world);
    float2 du = ddx(i.uv), dv = ddy(i.uv);
    float3 px = cross(dy, n), py = cross(n, dx);
    float3 T = px * du.x + py * dv.x, B = px * du.y + py * dv.y;
    float3 aside = normalize(cross(abs(n.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0), n));
    T = dot(T, T) > 1e-12 ? normalize(T) : aside;
    B = dot(B, B) > 1e-12 ? normalize(B) : cross(n, aside);
    float4 baseLook = OriginalShieldLook(whose, i.uv, n, T, B, -v, time, health, true, albedoMap, normalsMap, specularMap, secondaryMap,
                                     environmentSky);
    base = ToLinear(baseLook.rgb);
    baseAlpha = baseLook.a;
    // [calmthreads] (shellGlint.y: 1 + or, below nought, - the brightest a thread may be; 0 or 1: as they are)
    float most = shellGlint.y > 0.5 ? shellGlint.y - 1 : -shellGlint.y;
    float bright = dot(base, float3(0.2126, 0.7152, 0.0722));
    lines = saturate(bright * 2);  // (of the threads as they are: a hit and the rain light them as before, only at rest they are calmer)
    if (most > 0 && whose != 1) {
      base *= min(1, most / max(bright, 1e-4));
      calm = saturate(min(bright, most) * 2) / max(lines, 1e-4);
    }
    float3 blotch = floor(n * 14);
    own = frac(sin(dot(blotch, float3(12.9898, 78.233, 37.719)) + info.z) * 43758.5453);
    cellN = normalize(blotch + 0.5);
  }
  lines *= shellLook.y;
  // a hit's rings and flare: over whole cells (a cell lights up as a crest crosses it)
  float h, flare;
  float3 lean;
  Ripples(info.w > 0.5 ? cellN : n, h, lean, flare);  // (over whole cells where it has a hex; else smooth)
  // [hitpatterns] its faction's own lines, lit where the rings pass (the UEF's: its hex, above)
  float hitLines = 0, crackle = 1, glyph = 0;
  int faction = info.w > 0.5 ? 0 : int(-info.w - 0.5);
  const bool aeonNew = faction == 1 && shellGlint.w > 0.5;  // [aeondomes]
  const bool seraLap = faction == 3 && shellCover.w > 0.5;  // [serahit]
  if (aeonNew) lean *= 0.35;  // (its rings are light on water; what is behind bent only a little)
  [branch] if (aeonNew) hitLines = AeonWater(n, sphere.w);
  else if (faction == 1) hitLines = AeonPattern(n, sphere.w);
  else if (faction == 2) hitLines = CybranPattern(n, sphere.w, crackle);
  else if (faction == 3 && !seraLap) glyph = SeraphimPattern(n);
  float rim = pow(1 - nDotV, 3);
  float pulse = 0.65 + 0.35 * sin(time * (0.9 + own * 1.7) + own * 6.2831853);
  // (weakening, its hex's: its cells go out one by one, the weaker it is the more (a third left dark at a quarter of its
  // shield, half at none), and below half its shield those still lit flicker, each in its own time)
  float on = 1;
  [branch] if (info.w > 0.5) {
    on = 1 - smoothstep(-0.05, 0.05, weak * 0.7 - 0.2 - own);
    // ([clearshell] how deep and how fast: as of 2026-10-28 0.85 deep, 9 a second, which strobed where the frames come
    // unevenly; now shallower and slower, shellRest.zw)
    on *= 1 - shellRest.z * saturate((CloudNoise(float3(time * shellRest.w, own * 31, info.z)) - 0.62) * 4) * smoothstep(0.5, 0.8, weak);
    lines *= lerp(0.25, 1, on);
  }
  // (rain and snow on it: a drop that meets it sparks a cell for a moment, on its upper side; flakes faintly)
  // [clearshell] (Chris, 2026-11-03: rain on a shield "very subtle", not a light show; no hexagons lit by it.) The cells'
  // sparks (as of 2026-10-28) only with shellMore.x; in their place a faint shimmer that runs slowly along the hex's lines
  // on the upper side, smooth in time (a slow noise, not a flash a few frames long: it reads the same at any frame rate).
  float spark = 0, drizzle = 0;
  [branch] if (falling.x + falling.y > 0.01) {
    float wet = (falling.x + 0.3 * falling.y) * saturate(cellN.y * 2 + 0.3);
    float when = frac(time * (1.4 + own * 0.8) + own * 17.3);
    spark = wet * saturate(1 - when / 0.1) * shellMore.x;
    float3 q = n * max(sphere.w * 0.35, 1) + float3(0.0, -1.3, 0.0) * time;  // (running down over it, as water would)
    drizzle = wet * smoothstep(0.55, 0.8, CloudNoise(q)) * shellMore.y;
    // [rainhits] (shellGlint.z: EnergyShields::rainFromHits) the rain's from where its drops meet the shell, rings running out
    // from each (RainHits); snow's (no rain) as before
    [branch] if (shellGlint.z > 0.5 && falling.x > 0.01)
      drizzle = lerp(drizzle, wet * RainHits(i.world, sphere.w, falling.x, CloudNoise(q)) * shellMore.y, saturate(falling.x * 3));
  }
  float night = dark * lerp(0.35, 1, dark);
  float hex = info.w > 0.5 ? 1 : 0;  // (its hex's lines glow on their own; the base game's look carries its own light)
  // [clearshell] (Chris, 2026-11-03: the UEF's dome "hard to see" through; a second layer inside it.) The hex shell's look at
  // rest, less of it: its haze (the sky and the small lights it mirrors, its tint toward the rim) by shellLook.x, its lines
  // by shellLook.w; and of its far side, seen through the near side from outside, only shellRest.x of that (both sides at
  // full made a second, inner shell of haze and lines where the far side stands above the ground, and its mirror of the
  // low sky a warm arc at dusk). What a hit does, and a weakening's, stays as it was. (The other factions' looks: as before.)
  // (which side: by the dome's own normal turned outward, not by the way from its sphere's centre, which is taken from the
  // dome's bounds and need not be its true one: that drew a seam across the near side; softly over the last bit before
  // the rim, where both sides meet)
  float3 m = normalize(i.normal);
  m = dot(m, n) >= 0 ? m : -m;
  float far = info.y < 0.5 ? lerp(shellRest.x, 1, smoothstep(-0.12, 0.0, dot(m, v))) : 1;
  // (the haze less where it is seen face on, where the units inside are looked at, than toward the rim, where it gives the
  // dome its shape: up to twice as much there)
  float veil = hex > 0 ? lerp(shellLook.x, min(1, shellLook.x * 2), pow(1 - nDotV, 2.5)) * far : 1, restLines = hex > 0 ? shellLook.w * far : 1;
  float3 glow = tint * (lines * ((0.12 + 0.9 * rim) * pulse * night * hex * restLines * rest + h * 2.2 * frameInfo.w + flare * 2.5) * on + lines * weak * weak * weak * 0.7 * on * tint * hex +
                        (1 - lines) * ((h * 0.55 * frameInfo.w + flare * 0.9) * on ) * tint + spark * 4 * (tint * 0.6 + 0.4) +
                        lines * drizzle * 0.35 * (tint * 0.6 + 0.4));
  // [hitpatterns] (light along its own lines where a hit's rings pass and where it struck; faint at rest, toward the rim)
  glow += tint * (hitLines * ((h * 3.2 * frameInfo.w + flare * 3.5) * crackle * on + 0.05 * rim * night) + glyph * 1.6 * tint) * (tint * 0.5 + 0.5);
  [branch] if (aeonNew) {  // [aeondomes] in its own pale green, whiter where the front is; a short bright spot where it struck
    float ring, wet, spot;
    AeonRings(n, sphere.w, ring, wet, spot);
    float up = saturate(ring);
    float3 ringed = lerp(float3(0.35, 1.0, 0.75), float3(0.85, 1.0, 0.95), up * up);
    glow = tint * spark * 4 + lines * drizzle * 0.35 * (tint * 0.6 + 0.4) + ringed * (ring * 1.15 * frameInfo.w + hitLines * (ring * 1.9 + wet * 2.1) * frameInfo.w + wet * 0.12 + spot * 5) * on * lerp(0.45, 1, dark) +
           float3(0.35, 1.0, 0.75) * (hitLines * (shellGlint.w - 1) * 0.16 * (0.35 + 0.65 * rim) * night);
  }
  [branch] if (seraLap) {  // [serahit] its own veins (original_shield.h), stirred and lit where the wave goes through them
    float lap, wet, spot, core = 0, edged = 0;
    [branch] if (shellCover.w > 1.5) {
      SeraphimFields(n, core, edged);
      lap = core, wet = spot = 0;
    } else {
      SeraphimLap(n, lap, wet, spot);
    }
    float4 address = normalsMap.Sample(samplerAniso, i.uv + float2(0.003, -0.0045) * time);
    float3 v5 = specularMap.Sample(samplerAniso, i.uv * 5 + float2(-0.00153, -0.0159) * time + address.rb * (0.1 + 0.12 * lap)).rgb;
    // (where the wave stands its veins swell, those close together into one thick soft body, and part again as it sinks)
    float raw = saturate(dot(v5, 1.0 / 3) * 1.4), swell = saturate(lap + 0.35 * wet);
    float vein = lerp(raw * raw, smoothstep(0.12, 0.62, raw + 0.18 * swell), swell);
    float3 cool = float3(0.15, 0.55, 1.0), hot = float3(0.7, 0.93, 1.0);
    glow = tint * spark * 4 + lines * drizzle * 0.35 * (tint * 0.6 + 0.4) +
           (lerp(cool, hot, saturate(lap * vein * 1.5)) * lap * (0.18 + 2.6 * vein) * frameInfo.w + cool * wet * (0.05 + 1.1 * vein) + hot * spot * (0.6 + 2 * vein)) *
               on * lerp(0.45, 1, dark);
    if (shellCover.w > 1.5)
      glow = tint * spark * 4 + lines * drizzle * 0.35 * (tint * 0.6 + 0.4) +
             (lerp(cool, hot, core) * core * (0.35 + 1.5 * vein) + cool * edged * (0.3 + 0.9 * vein)) * frameInfo.w * on * lerp(0.45, 1, dark);
    glyph = saturate(lap * (0.3 + vein) + 0.4 * wet * vein);  // (what it covers, below)
  }
  glow *= 1 - 0.5 * nDotV * nDotV;  // (less where seen face on, where the units inside are looked at)
  glow *= outline;  // [softshell]
  // the world's light on it
  float shadow = SunShadow(i.world, N) * CloudShadow(i.world);
  float3 sun = ToLinear(sunColor) * (lightMultiplier * modern.x);
  float3 R = reflect(-v, N);
  // (the computed sky, which follows the hour; the map's own cube is a picture of its day, bright at night too)
  // ([clearshell] with shellMore.w, the hex shell's: the horizon in its mirror soft. A ball's mirror shows the horizon as a
  // sharp line round it, the bright low sky above, the dark land below; on a clear shell that line reads as a second shell
  // inside it, warm when the sun is low (Chris's big test, "during this time of day uef shields seem to show another
  // layer"). So the sky just above the horizon, darkening slowly below it.)
  float3 Rs = R;
  float below = 1;
  [branch] if (shellMore.w > 0.5 && info.w > 0.5) {
    Rs = normalize(float3(R.x, max(R.y, 0.06), R.z));
    below = lerp(0.3, 1, smoothstep(-0.6, 0.3, R.y));
  }
  float3 sky = (skyZenith.w > 0.5 ? ComputedSky(Rs) : ToLinear(environmentSky.SampleLevel(samplerLinear, Rs, 1).rgb) * modern.y) * below;
  float3 H = normalize(v + sunDirection);
  float nDotH = saturate(dot(N, H)), nDotL = saturate(dot(N, sunDirection));
  float glintF = 0.04 + 0.96 * pow(1 - saturate(dot(v, H)), 5);
  // ([shellglint] less of it, and none while the sun is low: its warm disc read as a lamp hanging over each dome)
  float glintOn = abs(shellGlint.x) * (shellGlint.y > 0.5 ? 1 : smoothstep(0.3, 0.55, sunDirection.y));
  float3 glint = sun * shadow * nDotL * glintF * (pow(nDotH, 4000) * 90 + pow(nDotH, 160) * 0.08) * glintOn;
  // [wideglint] (EnergyShields::wideGlint, a strength below nought: the Aeon's sheen, below, on this shell too)
  if (shellGlint.x < 0) glint = sun * shadow * nDotL * glintF * pow(nDotH, 40) * 0.25 * (0.25 + 1.5 * lines * calm) * glintOn;
  // [aeondomes] (on its smooth shell the sun's image was a hard white ball: a wide sheen, broken by the light flowing over it;
  // and its mirrored sky, in a fine noise, gave violet specks near the ground: in its own colour)
  [branch] if (aeonNew) {
    glint = sun * shadow * nDotL * glintF * pow(nDotH, 40) * 0.25 * (0.25 + 1.5 * hitLines) * glintOn;
    base = dot(base, float3(0.2126, 0.7152, 0.0722)) * float3(0.5, 1.12, 0.92);
  }
  float3 small = SmallLights(i.world, N, v, tint * (0.02 + 0.2 * lines * calm), float3(0.04, 0.04, 0.04), 0.0016, 0.1, nDotV + 1e-4);
  // (its lines a little lit, as a thing: the sunlit side brighter than the shaded)
  float3 lit = lines * calm * tint * (sun * nDotL * shadow * 0.06 + SkyAmbient(N) * 0.08);
  // (its faction's colour toward its rim, as the plain bubble's: the shield reads as its side's from afar)
  float edge = pow(1 - nDotV, 2.5);
  float pattern = hex > 0 ? lines * (0.08 + 0.25 * rim) * restLines * rest : baseAlpha * 0.8 * rest + (hitLines * (h + flare) * 0.3 + glyph * 0.3) * on;
  float alpha = saturate((0.012 + fresnel * lerp(0.35, 0.45, hex) + edge * lerp(0.12, 0.22, hex)) * veil * rest + pattern + (seraLap ? 0 : h * 0.12 + flare * 0.15) * on + spark * 0.3 +
                         lines * drizzle * 0.04) *
                lerp(0.6, 1, dark);
  float3 color = (sky * fresnel * lerp(0.5, 1, hex) + small + tint * ((0.03 + 0.9 * edge) * night * (0.06 + 0.22 * edge) / 0.28)) * veil * rest + glint * far * rest +
                 lit * restLines * rest + glow + base * (2.5 * baseAlpha) * night * veins;
  // (with its texture's pattern: all of it stutters below two fifths, as the plain bubble's)
  float stutter = info.w > 0.5 ? 0 : saturate((CloudNoise(float3(time * 6, info.z, 0.5)) - 0.55) * 5) * saturate((0.4 - health) * 5);
  color *= 1 - 0.6 * stutter;
  // (seen through the air: what of it comes through)
  float3 through = ThroughAirTo(float3(1, 1, 1), i.world) - ThroughAirTo(float3(0, 0, 0), i.world);
  return float4(color * through, alpha * dot(through, 1.0 / 3));
}

// [clearshell] Whether a place stands up off the map's ground (a unit, a structure, a tree): above the highest of the four
// grid points round it by more than shellGround.w (the ground the terrain draws there is never above them).
bool StandsUp(float3 p) {
  float2 xz = clamp(p.xz, 0, shellGround.xy);
  int2 c = int2(floor(xz)), most = int2(shellGround.xy);
  float g = max(max(groundHeights.Load(int3(min(c, most), 0)), groundHeights.Load(int3(min(c + int2(1, 0), most), 0))),
                max(groundHeights.Load(int3(min(c + int2(0, 1), most), 0)), groundHeights.Load(int3(min(c + int2(1, 1), most), 0))));
  return p.y > g * shellGround.z + shellGround.w;
}

// The picture behind the shell nearest the eye, bent, and lit by the bubbles it lies in.
float4 InsidePS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  float3 n = normalize(i.world - sphere.xyz);
  float3 v = normalize(cameraPosition - i.world);
  // (from outside, its near side only; from inside, all of it: a ray meets it once)
  if (info.y < 0.5 && dot(n, v) < 0) discard;
  // ([domecover] a nearer dome's own pass lays the picture behind it over this one's anyway)
  [branch] if (shellCover.x > 0.5 && OtherDomeNearer(i.world)) discard;
  // where in the pixel the scene lies behind the shell (a nearer thing has the larger depth)
  int2 pixel = int2(i.position.xy);
  coverage = 0;
  for (int sm = 0; sm < SAMPLES; ++sm)
    if (SCENE_DEPTH(pixel, sm) <= i.position.z) coverage |= 1u << sm;
  if (coverage == 0) discard;
  float facing = abs(dot(n, v));
  // (the bending: none face on, most a little inside the rim, falling to none at the very edge, where the picture
  // outside the bubble goes on unbent)
  float rim = (1 - facing) * (1 - facing) * saturate(facing * 6);
  float h, flare;
  float3 lean;
  Ripples(n, h, lean, flare);
  if (shellCover.w > 0.5 && abs(info.w + 4) < 0.5) lean = 0;  // [serahit] (no rings on a Seraphim shell)
  // a slow shimmer toward the rim: a drifting noise that leans the shell a little (none face on, where the units
  // inside are looked at)
  float3 q = n * 2.5 + float3(0.11, 0.07, -0.05) * time;
  float3 shimmer = float3(CloudNoise(q), CloudNoise(q + 19.7), CloudNoise(q + 37.3)) - 0.5;
  shimmer -= n * dot(shimmer, n);
  // what is behind is taken from toward the bubble's middle (it is drawn out toward the rim, as through a lens), and
  // along each ring as it passes; in world units at the shell, as a share of the bubble's size
  float3 across = n - v * dot(n, v);
  // ([clearshell] the shimmer at rest by shellRest.y: 1 as of 2026-10-28; it smeared the units under the rim)
  float3 moved = (-across * (0.1 * rim) + shimmer * (0.03 * rim * shellRest.y)) * frameInfo.y + lean * (0.05 * frameInfo.w);
  float4 to = mul(viewProj, float4(i.world + moved * sphere.w, 1));
  float2 straight = i.position.xy * viewport.zw;
  float2 uv = to.w > 1e-4 ? float2(to.x / to.w * 0.5 + 0.5, 0.5 - to.y / to.w * 0.5) : straight;
  // (never what stands in front of the shell, nor from outside the picture)
  int2 at = min(int2(saturate(uv) * viewport.xy), int2(viewport.xy) - 1);
  float depth = SCENE_DEPTH(at, 0);
  bool keep = any(uv < 0) || any(uv > 1) || depth > i.position.z;
  // [clearshell] (Chris, 2026-11-03: units under a shield's edge smeared, "should stay exactly the same".) With shellMore.z,
  // nothing is taken across an edge of what is behind: where the place it would be taken from lies much farther from the
  // place straight behind than the bending moves it (one is a unit, the other the ground beyond it), it is taken straight.
  // The ground bends on as before; a unit stays whole where it stands. What stands: what lies above the map's ground
  // (StandsUp), there or where it would be taken from.
  [branch] if (!keep && shellMore.z > 0.5 && shellGround.z > 0) {
    float d0 = SCENE_DEPTH(pixel, 0);
    float4 p0 = mul(fromScreen, float4(straight.x * 2 - 1, 1 - straight.y * 2, d0, 1));
    float4 p1 = mul(fromScreen, float4(uv.x * 2 - 1, 1 - uv.y * 2, depth, 1));
    keep = d0 <= 0 || depth <= 0 || StandsUp(p0.xyz / p0.w) || StandsUp(p1.xyz / p1.w);
  }
  if (keep) {
    uv = straight;
    depth = SCENE_DEPTH(pixel, 0);
  }
  // (read at a pixel's middle: read between pixels, what is inside would be blurred wherever it is moved by a fraction
  // of a pixel; this way it is moved by whole pixels and stays as sharp as it was)
  float3 seen = behind.Load(int3(min(int2(uv * viewport.xy), int2(viewport.xy) - 1), 0)).rgb;
  // the bubbles' light on what is inside them: faint in the middle, stronger toward the shell, ending at it
  float3 light = 0;  // (the tints of the bubbles the place lies in, each by how strongly)
  float strength = 0;
  [branch] if (depth > 0 && frameInfo.z > 0) {
    float4 p = mul(fromScreen, float4(uv.x * 2 - 1, 1 - uv.y * 2, depth, 1));
    float3 P = p.xyz / p.w;
    int count = (int)(frameInfo.x + 0.5);
    for (int b = 0; b < count; ++b) {
      float4 ball = lit[b * 2], t = lit[b * 2 + 1];
      float r = length(P - ball.xyz) / ball.w;
      if (r >= 1) continue;
      float toward = smoothstep(0.5, 1.0, r);
      float w = t.w * (0.05 + 0.95 * toward * toward) * (1 - smoothstep(0.94, 1.0, r));
      light += t.rgb * w;
      strength += w;
    }
  }
  // (its colour over what is there, keeping that's light and dark, and a little brighter: as a light it would only
  // brighten in its colour what is lit already, and the ground's own colours turn a blue light green; by night, when
  // little is lit, it adds a little of its own)
  const float3 luma = float3(0.2126, 0.7152, 0.0722);
  float amount = saturate(strength * 0.22 * frameInfo.z);
  float3 hue = light / max(dot(light, luma), 1e-4);
  float night = skyZenith.w > 0.5 ? skyHorizon.w : 0;
  // [litshell] where the shell meets the ground and what stands in it, a line of its light
  float3 contact = 0;
  [branch] if (shellLook.z > 0 && abs(info.w) > 0.5 && depth > 0) {
    float4 q = mul(fromScreen, float4(uv.x * 2 - 1, 1 - uv.y * 2, depth, 1));
    float off = abs(length(q.xyz / q.w - sphere.xyz) - sphere.w);
    float dim = falling.w > 0 ? falling.w : 1;
    // ([clearshell] on its far half, from outside, as much as its far side's look: there it is seen through the near side
    // and drew a second ring inside the dome)
    float side = dot(normalize(q.xyz / q.w - sphere.xyz), normalize(cameraPosition - sphere.xyz));
    float far = info.y < 0.5 ? lerp(shellRest.x, 1, smoothstep(-0.25, 0.25, side)) : 1;
    // ([softshell] wider and weaker, a glow and no line)
    contact = tintHealth.rgb * (exp(-off / ((0.15 + 0.008 * sphere.w) * (1 + 1.5 * Softness()))) * shellLook.z * 0.5 * dim * far * saturate(1 - 0.5 * Softness()));
  }
  return float4(lerp(seen, dot(seen, luma) * hue, amount) * (1 + 0.3 * amount) + light * (0.01 * night * frameInfo.z) + contact, 1);
}

// The shell itself, both sides, laid over by its alpha (premultiplied: its rings and flares add their light).
float4 Shell(VOut i) {
  float3 n = normalize(i.world - sphere.xyz);
  float3 v = normalize(cameraPosition - i.world);
  [branch] if (shellCover.x > 0.5 && shellCover.x < 2.5) {  // [domecover]
    if ((shellCover.x > 1.5 && info.y < 0.5 && dot(n, v) < 0) || OtherDomeNearer(i.world)) discard;
  }
  [branch] if (abs(info.w) > 0.5) return LitShell(i, n, v);  // [litshell]
  float rim = pow(1 - abs(dot(n, v)), 2.5);
  float pattern = saturate(albedoMap.Sample(samplerLinear, i.uv * 3 + float2(0.01, 0.03) * time).r *
                           albedoMap.Sample(samplerLinear, i.uv * 7 - float2(0.02, 0.013) * time).g * 2.5);
  // (by night much less of its own light, and less of it in the way, as the plain bubble)
  float dark = falling.w > 0 ? falling.w : 1;
  float3 tint = tintHealth.rgb * (dark * lerp(0.35, 1, dark));
  float alpha = saturate(0.05 + 0.45 * rim + 0.18 * pattern) * lerp(0.55, 1, dark);
  float3 plain = tint * (0.8 + 2.0 * rim + 1.2 * pattern);
  float h, flare;
  float3 lean;
  Ripples(n, h, lean, flare);
  // weakening: its pattern brighter the less is left; below two fifths it stutters, dimming now and then
  float health = saturate(tintHealth.w);
  float weak = 1 - health;
  float stutter = saturate((CloudNoise(float3(time * 6, info.z, 0.5)) - 0.55) * 5) * saturate((0.4 - health) * 5);
  // (a ring and a flare light the pattern's lines most, in the tint made deeper: a white band would read as mist)
  float3 deep = tint * tintHealth.rgb;
  float3 glow = deep * (h * (1.8 * frameInfo.w) * (0.5 + 3.0 * pattern) + flare * (0.15 + 4.0 * pattern) +
                        pattern * (1.2 * weak * weak * weak));
  // (half as much of it where the shell is seen face on: that is where the units inside are looked at)
  float faceOn = abs(dot(n, v));
  glow *= 1 - 0.5 * faceOn * faceOn;
  return float4((plain * alpha + glow) * (1 - 0.6 * stutter), alpha);
}
float4 ShellPS(VOut i) : SV_Target { return Shell(i); }

// [softshell] The shell where nothing solid lies nearer (asked of the scene's depth here, not by the pass), going out softly
// toward what stands or lies just behind it: the ground it comes down on, a unit that reaches through it.
float4 SoftPS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  int2 pixel = int2(i.position.xy);
  coverage = 0;
  float nearest = 0;
  for (int sm = 0; sm < SAMPLES; ++sm) {
    float d = SCENE_DEPTH(pixel, sm);
    if (d <= i.position.z) coverage |= 1u << sm, nearest = max(nearest, d);
  }
  if (coverage == 0) discard;
  float4 c = Shell(i);
  [branch] if (nearest > 0 && !DeepShell()) {
    float2 uv = i.position.xy * viewport.zw;
    float4 p = mul(fromScreen, float4(uv.x * 2 - 1, 1 - uv.y * 2, nearest, 1));
    // (how far it lies behind along the eye's way; over the map's ground also how high the shell stands above that: seen from
    // low the way behind its foot is long at once, and it would look cut again. A small shell's end is narrower.)
    float over = length(p.xyz / p.w - i.world);
    [branch] if (shellGround.z > 0 && all(i.world.xz >= 0) && all(i.world.xz < shellGround.xy)) {
      int2 a = int2(i.world.xz);
      float2 f = i.world.xz - a;
      float g = lerp(lerp(groundHeights.Load(int3(a, 0)), groundHeights.Load(int3(a + int2(1, 0), 0)), f.x),
                     lerp(groundHeights.Load(int3(a + int2(0, 1), 0)), groundHeights.Load(int3(a + int2(1, 1), 0)), f.x), f.y) * shellGround.z;
      over = min(over, abs(i.world.y - g));
    }
    c *= smoothstep(0, shellCover.y * min(clamp(0.05 * sphere.w, 0.4, 1.5), 0.12 * sphere.w), over);
  }
  return c;
}

#if FX_MIRROR
// [fxmirror] The shell's mirror image in the water (EnergyShields::DrawMirror; fx_mirror.h): the shell as the mirrored eye
// sees it, where it stands above the water and nothing solid hides it on the way from the water to it.
float4 MirrorShellPS(VOut i) : SV_Target {
  float shows = MirrorShows(i.world);
  if (shows <= 0) discard;
  return ShellPS(i) * shows;
}
#endif
)hlsl";

}  // namespace

// [litshell] An icosahedron's twenty faces (their corners on the unit sphere, each face's turned outward), for the shader.
std::string IcosahedronBlock() {
  const float g = 1.6180339887f;
  std::vector<Vec3> v;
  for (float a : {-1.0f, 1.0f})
    for (float b : {-g, g}) v.insert(v.end(), {Vec3{0, a, b}, Vec3{a, b, 0}, Vec3{b, 0, a}});
  std::string A, B, C;
  int faces = 0;
  for (size_t i = 0; i < v.size(); ++i)
    for (size_t j = i + 1; j < v.size(); ++j)
      for (size_t k = j + 1; k < v.size(); ++k) {
        auto edge = [](Vec3 p, Vec3 q) { return std::fabs(Length(p - q) - 2) < 1e-3f; };
        if (!edge(v[i], v[j]) || !edge(v[j], v[k]) || !edge(v[i], v[k])) continue;
        Vec3 a = Normalize(v[i]), b = Normalize(v[j]), c = Normalize(v[k]);
        if (Dot(Cross(b - a, c - a), a + b + c) < 0) std::swap(b, c);
        auto put = [](std::string* s, Vec3 p) {
          char text[96];
          std::snprintf(text, sizeof text, "%sfloat3(%.7f, %.7f, %.7f)", s->empty() ? "" : ", ", p.x, p.y, p.z);
          *s += text;
        };
        put(&A, a), put(&B, b), put(&C, c);
        ++faces;
      }
  if (faces != 20) fprintf(stderr, "render: energy shields: the icosahedron has %d faces\n", faces);
  return "static const float3 kIcoA[20] = {" + A + "};\nstatic const float3 kIcoB[20] = {" + B + "};\nstatic const float3 kIcoC[20] = {" + C + "};\n";
}

bool EnergyShields::Init() {
  std::string error;
  std::string source = "#define SAMPLES " + std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + kLightingShaderBlock + kOriginalShieldBlock + kDomeCoverBlock + IcosahedronBlock() + kShader;
  ApplyDenseBranches(&source);  // [densebranch] (nothing when off)
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, offsetof(ScmVertex, position)},
              {"NORMAL", 0, gfx::AttrType::Float3, offsetof(ScmVertex, normal)},  // [clearshell]
              {"TEXCOORD", 0, gfx::AttrType::Float4, offsetof(ScmVertex, uv0)}};
  pd.stride = sizeof(ScmVertex);
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.cull = gfx::Cull::None;  // (the shader picks the side: the dome's winding is not relied on)
  pd.depthWrite = false;
  pd.alphaWrite = false;  // (the scene's alpha is the original look's glow; this is the modern look's)
  pd.name = "energy shields, what is inside";
  pd.pixelEntry = "InsidePS";
  pd.depthTest = false;  // (the shader tests the scene's depth itself, which it reads)
  pd.depthTarget = false;
  inside_ = device_->CreatePipeline(pd, &error);
  if (inside_) {
    pd.name = "energy shields, the shell";
    pd.pixelEntry = "ShellPS";
    pd.depthTest = true;
    pd.depthTarget = true;
    pd.blend = gfx::Blend::Premultiplied;
    shell_ = device_->CreatePipeline(pd, &error);
    if (shell_) {  // [softshell] (where it cannot be made, the shell cut as before)
      std::string why;
      pd.name = "energy shields, the shell, soft";
      pd.pixelEntry = "SoftPS";
      pd.depthTest = pd.depthTarget = false;  // (the shader reads the scene's depth)
      soft_ = device_->CreatePipeline(pd, &why);
      if (!soft_) fprintf(stderr, "render: energy shields' shells cannot end softly (%s)\n", why.c_str());
    }
  }
  if (!inside_ || !shell_) {
    fprintf(stderr, "render: energy shields cannot be drawn (%s); the plain bubbles stay\n", error.c_str());
    return false;
  }
  return true;
}

bool EnergyShields::Prepare() {
  if (state_ == 0) state_ = Init() ? 1 : -1;
  return state_ > 0;
}

// [fxmirror] The shell's mirrored variant (DrawMirror; fx_mirror.h), the first time it is wanted: the same shader built
// with FX_MIRROR, into the mirrored picture (one sample a pixel, no depth: the shader asks what hides it; it writes its
// alpha, by which the water lays the picture over its mirror).
bool EnergyShields::MirrorReady() {
  if (mirrorTried_) return static_cast<bool>(mirrorShell_);
  mirrorTried_ = true;
  if (!Prepare()) return false;
  std::string error;
  std::string source = "#define FX_MIRROR 1\n#define FX_MIRROR_SAMPLES " + std::to_string(gSceneSamples) + "\n#define SAMPLES " +
                             std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + kFxMirrorShaderBlock + kLightingShaderBlock +
                             kOriginalShieldBlock + kDomeCoverBlock + IcosahedronBlock() + kShader;
  ApplyDenseBranches(&source);  // [densebranch] (nothing when off)
  gfx::PipelineDesc pd;
  pd.name = "energy shields, the shell mirrored in the water";
  pd.vertexSource = pd.pixelSource = source;
  pd.pixelEntry = "MirrorShellPS";
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float3, offsetof(ScmVertex, position)},
              {"NORMAL", 0, gfx::AttrType::Float3, offsetof(ScmVertex, normal)},
              {"TEXCOORD", 0, gfx::AttrType::Float4, offsetof(ScmVertex, uv0)}};
  pd.stride = sizeof(ScmVertex);
  pd.colorFormat = kFxMirrorFormat;
  pd.samples = 1;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.blend = gfx::Blend::Premultiplied;
  pd.alphaWrite = true;
  mirrorShell_ = device_->CreatePipeline(pd, &error);
  if (!mirrorShell_) fprintf(stderr, "render: energy shields cannot be mirrored in the water (%s)\n", error.c_str());
  return static_cast<bool>(mirrorShell_);
}

void EnergyShields::Begin() {
  bubbles_.clear();
  hits_.clear();
  owners_.clear();
}

void EnergyShields::AddBubble(const Model* model, const Mat4& world, bool hex) {
  if (!model || !model->ok || model->lods.empty()) return;
  Bubble b{};
  b.model = model;
  b.hex = hex;
  b.world = world;
  b.origin = {world.m[0][3], world.m[1][3], world.m[2][3]};
  // its sphere: the middle of the dome's bounds, half its width across (a dome cut off below is as wide)
  const Vec3 middle = (model->boundsMin + model->boundsMax) * 0.5f;
  const Vec4 c = world * Vec4{middle.x, middle.y, middle.z, 1};
  b.centre = {c.x, c.y, c.z};
  const float scale = std::sqrt(world.m[0][0] * world.m[0][0] + world.m[1][0] * world.m[1][0] + world.m[2][0] * world.m[2][0]);
  b.radius = std::max(model->boundsMax.x - model->boundsMin.x, model->boundsMax.z - model->boundsMin.z) * 0.5f * scale;
  if (b.radius <= 0) return;
  bubbles_.push_back(b);
}

bool EnergyShields::OwnHitAt(Vec3 at) const {
  const Bubble* best = nullptr;
  float nearest = 1e30f;
  for (const Bubble& b : bubbles_)
    if (const float d = Length(b.origin - at); d < std::max(1.0f, b.radius * 0.75f) && d < nearest) nearest = d, best = &b;
  if (!best || best->hex) return false;
  const int faction = best->model->lods[0].faction;
  return (aeonDomes && faction == 1) || (seraphimHit > 0 && litShell && faction == 3);  // [serahit]
}

void EnergyShields::AddHit(Vec3 at, Vec3 toward, float age, float size) {
  if (age < 0) return;
  hits_.push_back({at, toward, age, size});
}

void EnergyShields::AddOwner(Vec3 position, float shieldRatio) { owners_.push_back({position, shieldRatio}); }

// The bubbles `view` sees, the farthest from its eye first (order_), each with its hits and what is left of its shield,
// and the frame's constants (`frame`: kFrameFloats numbers). False: none in view. (Draw's; [fxmirror] and DrawMirror's,
// for the mirrored view before it: laid anew each time.)
bool EnergyShields::Lay(const View& view, float* frame) {
  const Vec3 eye{view.constants.cameraPosition[0], view.constants.cameraPosition[1], view.constants.cameraPosition[2]};
  order_.clear();
  for (Bubble& b : bubbles_) {
    b.hits = 0;
    const Vec3 r{b.radius, b.radius, b.radius};
    if (!view.BoxVisible(b.centre - r, b.centre + r)) continue;
    b.distance = Length(b.centre - eye);
    order_.push_back(&b);
  }
  if (order_.empty()) return false;
  // each hit to the bubble its flash was made at (its centre: the nearest, within three quarters of its radius, since
  // a flash stays where it was made while a mobile shield drives on), the newest kept
  for (const Hit& h : hits_) {
    Bubble* best = nullptr;
    float nearest = 1e30f;
    for (Bubble* b : order_) {
      const float d = Length(b->origin - h.at);
      if (d < std::max(1.0f, b->radius * 0.75f) && d < nearest) nearest = d, best = b;
    }
    if (!best) continue;
    int slot = best->hits;
    // [serahit] (a Seraphim shell under many small shots: the one with the least left to show gives way, so that a large hit's
    // wave is not cut off by them)
    if (slot >= kMostHits && seraphimHit > 0 && litShell && !best->hex && best->model->lods[0].faction == 3) {
      const auto left = [](float age, float size) { return std::min(size, 1.0f) * std::max(1 - age / 1.6f, 0.0f); };
      slot = 0;
      for (int k = 1; k < kMostHits; ++k)
        if (left(best->hit[k][3], best->hitSize[k]) < left(best->hit[slot][3], best->hitSize[slot])) slot = k;
      if (left(best->hit[slot][3], best->hitSize[slot]) >= left(h.age, h.size)) continue;
    } else if (slot >= kMostHits) {  // (full: in place of the oldest, if this one is newer)
      slot = 0;
      for (int k = 1; k < kMostHits; ++k)
        if (best->hit[k][3] > best->hit[slot][3]) slot = k;
      if (best->hit[slot][3] <= h.age) continue;
    } else {
      ++best->hits;
    }
    const Vec3 d = Normalize(h.toward);
    best->hit[slot][0] = d.x, best->hit[slot][1] = d.y, best->hit[slot][2] = d.z, best->hit[slot][3] = h.age, best->hitSize[slot] = h.size;
  }
  // how much of each shield is left: its unit's, the one standing under its centre
  for (Bubble* b : order_) {
    const float reach = std::max(2.0f, b->radius * 0.15f);
    float nearest = reach;
    for (const Owner& o : owners_) {
      const float across = std::hypot(o.at.x - b->origin.x, o.at.z - b->origin.z);
      if (across < nearest && std::fabs(o.at.y - b->origin.y) < b->radius) {
        nearest = across;
        b->health = std::clamp(o.ratio, 0.0f, 1.0f);
      }
    }
  }
  // the farthest first: each laid over those behind it
  std::sort(order_.begin(), order_.end(), [](const Bubble* a, const Bubble* b) { return a->distance > b->distance; });

  // the frame's constants: the way back from the picture into the world, and the bubbles whose light falls inside
  // them (the nearest kMostLit)
  std::memset(frame, 0, kFrameFloats * sizeof(float));
  const Mat4 back = Inverse(view.constants.viewProj);
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) frame[r * 4 + k] = back.m[r][k];
  int listed = 0;
  for (size_t k = order_.size(); k-- > 0 && listed < kMostLit;) {
    const Bubble& b = *order_[k];
    const Vec3 tint = b.model->lods[0].shieldTint;
    const float health = b.health >= 0 ? b.health : std::clamp(healthUnknown, 0.0f, 1.0f);
    float* o = frame + 20 + listed * 8;
    o[0] = b.centre.x, o[1] = b.centre.y, o[2] = b.centre.z, o[3] = b.radius;
    o[4] = tint.x, o[5] = tint.y, o[6] = tint.z, o[7] = 0.5f + 0.5f * health;  // (a weakened shield throws less)
    ++listed;
  }
  frame[16] = static_cast<float>(listed);
  frame[17] = std::max(bend, 0.0f);
  frame[18] = std::max(light, 0.0f);
  frame[19] = std::max(rings, 0.0f);
  float* look = frame + 20 + kMostLit * 8;  // [litshell]
  look[0] = std::max(veil, 0.0f), look[1] = std::max(hexLines, 0.0f), look[2] = std::max(contactGlow, 0.0f), look[3] = std::max(restLines, 0.0f);
  // [clearshell] its far side, the shimmer at rest, a weak hex's flicker; rain on it; units kept still; the map's ground
  look[4] = std::max(farSide, 0.0f), look[5] = std::max(restShimmer, 0.0f), look[6] = std::clamp(weakFlicker, 0.0f, 1.0f), look[7] = std::max(weakFlickerRate, 0.0f);
  look[8] = std::max(rainSparks, 0.0f), look[9] = std::max(rainShimmer, 0.0f), look[10] = steadyUnits ? 1.0f : 0.0f;
  look[11] = softHorizon ? 1.0f : 0.0f;
  const bool ground = static_cast<bool>(groundHeights_) && groundUnit_ > 0;
  look[12] = groundWidth_, look[13] = groundHeight_, look[14] = ground ? groundUnit_ : 0.0f, look[15] = 0.15f;
  look[16] = std::max(sunGlint, 0.0f) * (wideGlint ? -1.0f : 1.0f), look[17] = lowSunGlint ? 1.0f : 0.0f;  // [shellglint]
  if (calmThreads > 0) look[17] += (lowSunGlint ? 1.0f : -1.0f) * std::clamp(threadsAt / std::min(calmThreads, 1.0f), 0.001f, 0.45f);  // [calmthreads]
  look[18] = rainFromHits ? 1.0f : 0.0f;  // [rainhits] (shellGlint.z)
  look[19] = aeonDomes ? 1 + std::clamp(aeonFlow, 0.0f, 2.0f) : 0.0f;  // [aeondomes]
  look[20] = static_cast<float>(std::clamp(cover, 0, 3));  // [domecover] (shellCover)
  look[21] = std::clamp(softEdge, 0.0f, 2.0f), look[22] = std::clamp(keepVeins, 0.0f, 1.0f);  // [softshell]
  for (int k = 0; k < 4; ++k) look[24 + k] = std::clamp(thin[k], 0.0f, 2.0f);
  look[23] = static_cast<float>(std::clamp(seraphimHit, 0, 2));  // [serahit]
  look[28] = seaLevel;  // [deepshell] (shellSea)
  return true;
}

// A bubble's dome drawn with the pipeline set: its constants (`eye`: the view's), its textures, its mesh.
void EnergyShields::Dome(const Bubble& b, Vec3 eye) {
  auto bubbleConstants = [&](const Bubble& b, float* out) {
    for (int k = 0; k < 4; ++k) {
      out[k] = b.world.m[0][k];
      out[4 + k] = b.world.m[1][k];
      out[8 + k] = b.world.m[2][k];
    }
    out[12] = b.centre.x, out[13] = b.centre.y, out[14] = b.centre.z, out[15] = b.radius;
    const Vec3 tint = b.model->lods[0].shieldTint;
    out[16] = tint.x, out[17] = tint.y, out[18] = tint.z;
    out[19] = b.health >= 0 ? b.health : std::clamp(healthUnknown, 0.0f, 1.0f);
    out[20] = static_cast<float>(b.hits);
    out[21] = Length(eye - b.centre) < b.radius ? 1.0f : 0.0f;
    out[22] = std::fmod(std::fabs(b.origin.x * 0.37f + b.origin.z * 0.61f), 97.0f);
    // [litshell] (the UEF's, for now: Chris asked for it; the others keep their own look) its hex's cells hexSize apart: an
    // icosahedron's edge is 1.05 of its sphere's radius
    out[23] = !litShell ? 0.0f
              : b.hex && hexSize > 0 ? std::clamp(std::round(1.0515f * b.radius / hexSize), 2.0f, 200.0f)
                                     : -1.0f - static_cast<float>(std::clamp(b.model->lods[0].faction, 0, 3));  // [basepattern]
    for (int k = 0; k < kMostHits; ++k)
      for (int j = 0; j < 4; ++j) out[24 + k * 4 + j] = k < b.hits ? b.hit[k][j] : 0.0f;
    for (int k = 0; k < kMostHits; ++k) out[24 + kMostHits * 4 + k] = k < b.hits ? std::clamp(b.hitSize[k], 0.2f, 1.3f) : 1.0f;  // [serahit]
  };
  const ModelLod& lod = b.model->lods[0];
  float constants[24 + kMostHits * 5];
  bubbleConstants(b, constants);
  device_->SetConstants(2, constants, sizeof constants);
  device_->SetTexture(0, lod.albedo);
  device_->SetTexture(3, lod.normals);  // [basepattern]
  device_->SetTexture(4, lod.specular);
  device_->SetTexture(5, lod.secondary);
  device_->SetVertexBuffer(lod.vertices);
  device_->SetIndexBuffer(lod.indices);
  device_->DrawIndexed(lod.indexCount);
}

// [fxmirror] The shells as the water mirrors them, into the mirrored picture's pass (fx_mirror.h), before Draw: laid for
// the mirrored view (the farthest from the mirrored eye first), the shells alone (what is inside them is the scene's,
// which the water's own mirror shows).
void EnergyShields::DrawMirror(const View& mirrored, const FxMirror& mirror) {
  if (bubbles_.empty() || !MirrorReady()) return;
  float frame[kFrameFloats];
  if (!Lay(mirrored, frame)) return;
  const Vec3 eye{mirrored.constants.cameraPosition[0], mirrored.constants.cameraPosition[1], mirrored.constants.cameraPosition[2]};
  device_->SetPipeline(mirrorShell_);
  device_->SetConstants(0, &mirrored.constants, sizeof mirrored.constants);
  device_->SetConstants(1, frame, sizeof frame);
  mirror.Bind();
  for (const Bubble* b : order_) Dome(*b, eye);
}

void EnergyShields::Draw(const View& view, Post* post) {
  drawn = 0;
  if (bubbles_.empty() || !post) return;
  if (!Prepare()) return;
  float frame[kFrameFloats];
  if (!Lay(view, frame)) return;
  const Vec3 eye{view.constants.cameraPosition[0], view.constants.cameraPosition[1], view.constants.cameraPosition[2]};
  const bool ground = static_cast<bool>(groundHeights_) && groundUnit_ > 0;
  auto drawDome = [&](const Bubble& b) { Dome(b, eye); };

  // what is inside and behind each, bent and lit: from a copy of the picture as it is now (where none can be taken,
  // the shells alone)
  const bool inside = (bend > 0 || light > 0) && post->CopyBehind();
  if (inside) {
    post->BeginColorOnly();
    device_->SetPipeline(inside_);
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    device_->SetConstants(1, frame, sizeof frame);
    device_->SetTexture(1, post->Behind());
    device_->SetTexture(2, post->Depth());
    if (ground) device_->SetTexture(6, groundHeights_);  // [clearshell]
    for (const Bubble* b : order_) drawDome(*b);
    device_->SetTexture(1, {});
    device_->SetTexture(2, {});
    if (ground) device_->SetTexture(6, {});
  }
  if (softEdge > 0 && soft_) {  // [softshell] the shells over it, by the scene's depth as the shader reads it
    post->BeginColorOnly();
    device_->SetPipeline(soft_);
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    device_->SetConstants(1, frame, sizeof frame);
    device_->SetTexture(2, post->Depth());
    if (ground) device_->SetTexture(6, groundHeights_);
    for (const Bubble* b : order_) drawDome(*b);
    device_->SetTexture(2, {});
    if (ground) device_->SetTexture(6, {});
    post->ContinueScene();
    drawn = static_cast<int>(order_.size());
    return;
  }
  // then the shells over it, tested against the scene's depth
  post->ContinueScene();
  device_->SetPipeline(shell_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, frame, sizeof frame);
  for (const Bubble* b : order_) drawDome(*b);
  drawn = static_cast<int>(order_.size());
}

void EnergyShieldsTestFrame(int count, Vec3 around, double clock, float every, const std::function<float(float, float)>& ground,
                            Frame* frame, std::vector<std::string>* names) {
  // (the four T2 shield generators, as the game's blueprints have their shields: Defense.Shield's Mesh, ImpactMesh,
  // ShieldSize, ShieldVerticalOffset)
  struct Kind {
    const char* unit;
    const char* mesh;
    const char* flash;
    float size, up;
  };
  static const Kind kKinds[4] = {
      {"ueb4202", "/effects/entities/Shield01/Shield01_mesh", "/effects/entities/ShieldSection01/ShieldSection01_mesh", 26, -3},
      {"uab4202", "/effects/entities/AeonShield01/AeonShield01_mesh", "/effects/entities/ShieldSection01/ShieldSection01_mesh", 20, -3},
      {"urb4202", "/effects/entities/CybranShield01/CybranShield01_mesh", "/effects/entities/ShieldSection01/ShieldSection01b_mesh", 18, -3},
      {"xsb4202", "/effects/entities/SeraphimShield01/SeraphimShield01_mesh", "/effects/entities/ShieldSection01/ShieldSection01_mesh", 28, -3}};
  static const float kRatios[4] = {1.0f, 0.75f, 0.5f, 0.25f};
  if (names->empty()) {  // (0: none; then each kind's unit, bubble and flash)
    names->push_back(std::string());
    for (const Kind& k : kKinds) names->insert(names->end(), {k.unit, k.mesh, k.flash});
  }
  frame->blueprints = names;
  frame->units.clear();
  frame->entities.clear();
  auto hash = [](uint32_t a, uint32_t b) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 13;
    return static_cast<float>(h >> 8) / 16777216.0f;
  };
  every = std::max(every, 0.05f);
  const int across = (count + 1) / 2;
  for (int b = 0; b < count; ++b) {
    const Kind& kind = kKinds[b % 4];
    const int k = static_cast<int>(&kind - kKinds);
    // two rows, 22 apart: neighbours' bubbles overlap, as round a base
    const float x = around.x + (static_cast<float>(b % across) - (across - 1) * 0.5f) * 22, z = around.z + (b < across ? -11.0f : 11.0f);
    const Vec3 foot{x, ground(x, z), z};
    FrameUnit u;
    u.id = static_cast<uint32_t>(b + 1);
    u.blueprint = static_cast<uint32_t>(1 + k * 3);
    u.position[0] = foot.x, u.position[1] = foot.y, u.position[2] = foot.z;
    u.health = u.maxHealth = 1000;
    u.layer = 1;
    u.hasShield = true;
    u.shieldRatio = kRatios[(b / 4 + b) % 4];
    {  // [serahit] (each hit takes a tenth of the shield or a 250th, by turns, and it comes back; many a second: a tenth one in twelve)
      const double since = clock - hash(static_cast<uint32_t>(b), 7) * every, n = std::floor(since / every);
      if (n >= 0 && every < 100) u.shieldRatio *= 1 - (std::fmod(n, every < 0.15f ? 12.0 : 2.0) < 1 ? 0.1f : 0.004f) * static_cast<float>(std::exp(-(since - n * every) / 0.8));
    }
    frame->units.push_back(u);
    const Vec3 centre = foot + Vec3{0, kind.up, 0};
    FrameEntity e;
    e.id = 0x20000000u + static_cast<uint32_t>(b);
    e.mesh = static_cast<uint32_t>(2 + k * 3);
    e.army = 0;
    e.position[0] = centre.x, e.position[1] = centre.y, e.position[2] = centre.z;
    e.scale[0] = e.scale[1] = e.scale[2] = kind.size;
    e.shield = true;
    frame->entities.push_back(e);
    // its hits: one every `every` seconds from its own start, each a flash for two seconds
    const double phase = hash(static_cast<uint32_t>(b), 7) * every;
    const long last = static_cast<long>(std::floor((clock - phase) / every));
    for (long n = std::max(0L, last - static_cast<long>(2 / every)); n <= last; ++n) {
      const double at = phase + static_cast<double>(n) * every;
      if (at > clock || clock - at >= 2) continue;
      const float heading = hash(static_cast<uint32_t>(b), static_cast<uint32_t>(n) * 2 + 1) * 6.2831853f;
      const float rise = 0.15f + hash(static_cast<uint32_t>(b), static_cast<uint32_t>(n) * 2 + 2) * 1.1f;
      const Vec3 d{std::sin(heading) * std::cos(rise), std::sin(rise), std::cos(heading) * std::cos(rise)};
      // (turned toward the hit: heading about y, then pitch about x, so that its +z is d)
      const float pitch = -std::asin(std::clamp(d.y, -1.0f, 1.0f));
      const Quat turn = Mul(Quat{0, std::sin(heading * 0.5f), 0, std::cos(heading * 0.5f)}, Quat{std::sin(pitch * 0.5f), 0, 0, std::cos(pitch * 0.5f)});
      FrameEntity f;
      f.id = 0x30000000u + static_cast<uint32_t>(b) * 65536u + static_cast<uint32_t>(n & 0xffff);
      f.mesh = static_cast<uint32_t>(3 + k * 3);
      f.army = 0;
      f.position[0] = centre.x, f.position[1] = centre.y, f.position[2] = centre.z;
      f.orientation[0] = turn.x, f.orientation[1] = turn.y, f.orientation[2] = turn.z, f.orientation[3] = turn.w;
      f.scale[0] = f.scale[1] = f.scale[2] = kind.size;
      frame->entities.push_back(f);
    }
  }
}

}  // namespace render
