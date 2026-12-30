#include "particles.h"

#include "fx_mirror.h"

#include "effect_files.h"

#include <algorithm>
#include <atomic>  // [gatherpool]
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>  // [views] (getenv: MOHO64_DEBUG_VIEWS)
#include <cstring>

#include "bp_reader.h"
#include "core/vfs.h"
#include "dds.h"
#include "jobs.h"  // [gatherpool]
#include "lighting.h"
#include "volfx_log.h"  // (MOHO64_DEBUG_VOLFX)
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr float kTick = 0.1f;  // seconds: the emitter blueprints count time in simulation ticks
constexpr float kPuffSeconds = 1.5f;  // how long a fresh explosion's hot air bends what is behind it (heat shimmer)

// A particle's place, size and turn from its start values and its age; its colour from its texture
// (one frame of one strip) times its ramp read along its age. Written after the game's
// effects/particle.fx (WorldVS, WorldVSAlign, WorldPS), with times in seconds.
const char kShader[] = R"hlsl(
cbuffer ParticleSet : register(b1) {
  float4 cameraRight;   // w: the time now, seconds
  float4 cameraUp;      // w: how it lies - 0 faces the camera, 1 flat on the ground, 2 stretched along its
                        // flight, 3 stretched along its start direction without moving (aligned to a bone)
  float4 options;       // x: first row of the set's particles, y: 1 = the texture has frames or strips,
                        // z: how the colour leaves (0 alpha, 1 darkening, 2 adding, 3 premultiplied,
                        // 4: it has none of its own and bends what is behind it),
                        // w: brightness of what glows in the modern look
  float4 sheet;         // x: 1 / frames, y: 1 / strips, z: 1 = particles are slowed as by air,
                        // w: the camera's near distance (the scene's depth is that over the distance)
  float4 meeting;       // x: over how many world units a particle fades where it meets something solid,
                        // yzw: [deathtest] another colour tried on it (linear, its strongest 1; 0: its own)
  float4 grid;          // x: 1 = frames run across the whole grid, y: 1 = and start again after the last,
                        // z: frames in the grid, w: 1 = each frame blends into the next
  float4 extra;         // x: 1 = lit through a normal map, y: how far it bends what is behind (x the
                        // original's), z: 1 = it stops on the ground (the row's last number: its height),
                        // w: [motionblend] MotionStrength (0: no motion texture; frames crossfade)
  float4 cut;           // x: [cardfade] over which share of its card a particle fades at the card's sides (0: it does not); y 1: [cardround] toward a circle, not the four sides;
                        // z: [harbourfoam] what is taken off how dense it lies, in the modern look (0: nothing)
#if LIT_SMOKE
  float4 lit;           // lit smoke (World::litSmoke): x 1 = this set is lit as a volume; y how dense it is to
                        // the light going through it; z how strongly the small lights light it; w (the smoke's
                        // shadow pass) what its optical depth is multiplied by
  float4 six;           // x 1 = six-way light maps (SixWayTexture), y how bright what they say glows is,
                        // z [smoke air light] 1 = lit by the air's own light too (Particles::airLight)
#endif
};
StructuredBuffer<float4> particleRows : register(t0, space1);
Texture2D particleTexture : register(t0);
Texture2D rampTexture : register(t1);
Texture2D behindTexture : register(t2);  // (bending particles only)
Texture2D particleNormals : register(t4);  // (lit particles only)
#if LIT_SMOKE
Texture2D sixWayTexture : register(t5);  // (six-way light maps' second texture: left, bottom, front; emission)
#endif
Texture2D particleMotion : register(t6);  // [motionblend] each frame's motion to the next (MotionTexture)
#if FX_MIRROR
// [fxmirror] (the mirrored variant, fx_mirror.h: the scene's depth is its block's, read along the mirrored ray)
#elif defined(MSAA)
Texture2DMS<float> sceneDepth : register(t3);
#else
Texture2D<float> sceneDepth : register(t3);
#endif

struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float2 rampUv : TEXCOORD1;
  float3 next : TEXCOORD3;  // the next frame's place in the texture, and how far toward it (blended frames)
  float3 across : TEXCOORD4;  // the texture's right and down in the world (lit particles)
  float3 down : TEXCOORD5;
  float3 world : TEXCOORD2;
#if LIT_SMOKE
  float4 light : TEXCOORD6;  // lit smoke: rgb the small lights' light where it is, a what of the sun's comes through
#endif
};

#if LIT_SMOKE
// The small lights at a place in smoke (lights.h; as lighting.h's SmallLights, a lamp's beam through its shadow):
// smoke sends light on to all sides about evenly, so only how near each light is counts.
float3 SmokeSmallLights(float3 p) {
  float3 sum = 0;
  [branch] if (lightGrid.w > 0.5) {
    float2 g = (p.xz - lightGrid.xy) * lightGrid.z;
    [branch] if (all(g >= 0) && all(g < lightGridSize.xy)) {
      float4 square = lightData[uint(g.y) * uint(lightGridSize.x) + uint(g.x)];
      uint first = uint(square.x), count = min(uint(square.y), 48u);
      for (uint s = 0; s < count; ++s) {
        uint at = first + s;
        uint which = uint(lightData[at >> 2][at & 3]);
        float4 where = lightData[uint(lightGridSize.z) + which * 4];
        float3 toLight = where.xyz - p;
        float far2 = dot(toLight, toLight) / (where.w * where.w);
        if (far2 >= 1) continue;
        float fade = (1 - far2) * (1 - far2) / (1 + 4 * far2);
        float4 colour = lightData[uint(lightGridSize.z) + which * 4 + 1];
        float4 beam = lightData[uint(lightGridSize.z) + which * 4 + 2];
        if (beam.w > -1.5) {  // a beam: within its cone, through its lamp's shadow (and a share round the lamp)
          float3 l = normalize(toLight);
          float off = sqrt(saturate((1 - dot(-l, beam.xyz)) / max(1 - beam.w, 1e-4)));
          float inside = 1 - smoothstep(0.7, 1.0, off);
          float map = lightData[uint(lightGridSize.z) + which * 4 + 3].x;
          float reaches = inside;
          [branch] if (map > -0.5 && inside > 0) reaches *= LampShadow(p, l, uint(map));
          fade = (1 - far2) * (1 - far2) / (1 + 1.5 * far2) * reaches + fade * colour.w * saturate(1 - far2 * 25);
        } else {
          fade *= LightShadeHulls(beam, p);  // [lightshade] (a larger light behind a ridge: the ground's shadow, lights.h)
        }
        // (in smoke, the smoke between the light and the place takes its share: a fire lights the smoke round it,
        // not a whole pall)
        sum += colour.rgb * (fade * exp(-0.2 * lit.y * sqrt(dot(toLight, toLight))));
      }
    }
  }
  return sum;
}
#endif

VOut VS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
  uint at = (uint)options.x + instance * 5;
  float4 p0 = particleRows[at], p1 = particleRows[at + 1], p2 = particleRows[at + 2], p3 = particleRows[at + 3], p4 = particleRows[at + 4];
  precise float t = cameraRight.w - p2.w;  // (as written, for the comparison below)
  float age = t / p3.x;
  VOut o;
  o.position = float4(0, 0, 0, 1);
  o.uv = 0;
  o.rampUv = 0;
  o.next = 0;
  o.across = float3(1, 0, 0);
  o.down = float3(0, 0, 1);
#if LIT_SMOKE
  o.light = float4(0, 0, 0, 1);
#endif
  // (the second as the processor has it, KeptParticles::Over: a division on the card may come out a little under 1)
  if (t < 0 || t >= p3.x || age >= 1) return o;  // not thrown yet, or over: a quad of no size

  const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
  float2 corner = corners[vertex];
  // where it is and which way it flies: thrown, pulled by its acceleration, and (some) slowed as by air
  float3 position = p0.xyz, flight = p1.xyz;
  if (cameraUp.w < 2.5) {
    if (sheet.z > 0.5 && p4.z > 0) {
      float r = p4.z, fade = exp(-r * t);
      position += (p2.xyz / (r * r) - p1.xyz / r) * (fade - 1) + p2.xyz * (t / r);
      flight = (p1.xyz - p2.xyz / r) * fade + p2.xyz / r;
    } else {
      position += p1.xyz * t + 0.5 * p2.xyz * t * t;
      flight = p1.xyz + p2.xyz * t;
      if (extra.z > 0.5) {
        // stops where its fall meets the ground: p0.y + v t + a t^2 / 2 = ground
        float qa = 0.5 * p2.y, qb = p1.y, qc = p0.y - p4.w, hit = -1;
        if (abs(qa) < 1e-5) {
          if (qb < 0) hit = -qc / qb;
        } else {
          float disc = qb * qb - 4 * qa * qc;
          if (disc >= 0) {
            float s = sqrt(disc), r1 = (-qb - s) / (2 * qa), r2 = (-qb + s) / (2 * qa);
            hit = min(r1 > 0 ? r1 : 1e9, r2 > 0 ? r2 : 1e9);
          }
        }
        if (hit > 0 && hit < 1e8 && t > hit) {
          position = p0.xyz + p1.xyz * hit + 0.5 * p2.xyz * hit * hit;
          flight = p1.xyz + p2.xyz * hit;
        }
      }
    }
  }
#if LIT_SMOKE
  float3 middle = position;
#endif
  float size = p3.y + p3.z * t;
  if (cameraUp.w > 1.5) {
    // stretched along its flight: across by what is square to the flight and to the line of sight
    float3 along = normalize(flight + float3(0, 1e-5, 0));
    float3 across = normalize(cross(along, cameraPosition - position));
    position += (across * corner.x + along * corner.y) * size;
    o.across = across;
    o.down = along;
  } else {
    float s, c;
    sincos(p0.w + p1.w * t, s, c);
    float2 turned = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c);
    float3 r = cameraUp.w > 0.5 ? float3(1, 0, 0) : cameraRight.xyz, u = cameraUp.w > 0.5 ? float3(0, 0, 1) : cameraUp.xyz;
    position += (turned.x * r + turned.y * u) * size;
    o.across = c * r + s * u;
    o.down = -s * r + c * u;
  }
  o.position = mul(viewProj, float4(position, 1));
  o.world = position;
  o.uv = (corner + 1) * 0.5;
#if LIT_SMOKE
  [flatten] if (six.x > 0.5) {
    // six-way light maps are shown the way up they were rendered: the game's particles show a texture's first row
    // at the bottom (corner -1 is the texture's top, as in its particle.fx), which a bake from Blender would have
    // to turn over for; each frame is turned within its own cell, and `down` with it (the texture's down)
    o.uv.y = 1 - o.uv.y;
    o.down = -o.down;
  }
#endif
  if (options.y > 0.5) {
    float2 cell = o.uv;
    float passed = p3.w * t;  // frames passed
    if (grid.x > 0.5) {
      // across the whole grid, from the first frame of the particle's strip
      float frames = round(1 / sheet.x), total = grid.z;
      float n = round(p4.x / sheet.y) * frames + passed;
      float n0 = floor(n), n1 = n0 + 1;
      if (grid.y > 0.5) {
        n0 = fmod(n0, total);
        n1 = fmod(n1, total);
      } else {
        n0 = min(n0, total - 1);
        n1 = min(n1, total - 1);
      }
      o.uv = (cell + float2(fmod(n0, frames), floor(n0 / frames))) * sheet.xy;
      o.next = float3((cell + float2(fmod(n1, frames), floor(n1 / frames))) * sheet.xy, grid.w > 0.5 ? frac(n) : 0);
    } else {
      o.uv.x = (cell.x + floor(passed)) * sheet.x;
      o.uv.y = cell.y * sheet.y + p4.x;
      o.next = float3(o.uv.x + sheet.x, o.uv.y, grid.w > 0.5 ? frac(passed) : 0);
    }
  }
  o.rampUv = float2(age, p4.y);
#if LIT_SMOKE
  [branch] if (lit.x > 0.5) {
    // the light where this corner of the puff is (a little in from the corner, where the puff is): the sun's
    // through the shadow maps, the clouds' and the smoke's own shadow, and the small lights'
    float3 p = lerp(middle, o.world, 0.6);
    float sun = SunShadowMaps(p, float3(0, 0, 0)) * CloudShadow(p);
    [branch] if (smokeShadow.w > 0.5) {
      // (the plume's own shadow, as light scattered on and on inside smoke has it: some reaches deep; looked up on the
      // puff's sunny side, so that it is the other smoke's shadow: its own thickness toward the sun the pixel shader
      // reads from its texture)
      float s = SmokeShadowAt(p + sunDirection * (size * 0.6), 0.6);
      sun *= (s + 0.6 * pow(s, 0.25)) / 1.6;
    }
    o.light = float4(SmokeSmallLights(p), sun);
  }
#endif
  return o;
}

// [cardfade] (Particles::cardFade) How much of a card is left near its sides, for a texture whose smoke is cut off there
// (CutAtSides): 1 in its middle, 0 at its sides. `uv` as the vertex shader gives it: the place in the frame's own cell of the sheet.
float CardFade(float2 uv) {
  [branch] if (cut.x <= 0) return 1;
  float2 f = options.y > 0.5 ? frac(uv / sheet.xy) : saturate(uv);
  [branch] if (cut.y > 0.5) return 1 - smoothstep(max(1 - 4 * cut.x, 0), 1, length(2 * f - 1));  // [cardround] (over twice the share: many on one spot fill up again)
  f = smoothstep(0, cut.x, min(f, 1 - f));
  return f.x * f.y;
}

// How much of the particle shows at this pixel: of the pixel's samples, those where nothing solid is
// in front of it (`coverage`); and less where it is about to meet something, so that it fades into
// the ground and into units instead of being cut off along a hard line.
float Meets(VOut i, out uint coverage) {
#if FX_MIRROR
  // [fxmirror] its mirror image in the water (Particles::DrawMirror): what of it stands above the water and is not
  // hidden, on the way from the water to it, by something solid (fx_mirror.h); it meets nothing to fade into
  coverage = 1;
  return MirrorShows(i.world);
#else
  coverage = 0;
  float nearest = 1e9;
#ifdef MSAA
  int2 pixel = int2(i.position.xy);
  for (uint s = 0; s < SAMPLES; ++s) {
    float d = sceneDepth.Load(pixel, s);
    float gap = (d > 0 ? sheet.w / d : 1e9) - i.position.w;
    if (gap > 0) {
      coverage |= 1u << s;
      nearest = min(nearest, gap);
    }
  }
#else
  float d = sceneDepth.Load(int3(i.position.xy, 0));
  float gap = (d > 0 ? sheet.w / d : 1e9) - i.position.w;
  if (gap > 0) {
    coverage = 1;
    nearest = gap;
  }
#endif
  return coverage == 0 ? 0 : saturate(nearest / max(meeting.x, 1e-3));
#endif
}

// [motionblend] Where a blended frame and the next are read, moved along the frames' motion (MotionTexture): this frame's
// back by how far the blend has gone, the next one's forward by what is left (the motion of each read at its own place).
// The frames' places in i are moved, so that every reading of them (the colour, the six-way maps, the lit smoke's alpha
// steps) flows alike.
void MotionWarp(inout VOut i) {
  [branch] if (extra.w > 0 && i.next.z > 0) {
    const float2 frame = options.y > 0.5 ? sheet.xy : float2(1, 1);
    const float2 here = (particleMotion.SampleLevel(samplerLinear, i.uv, 0).rg * 2 - 1) * extra.w * frame;
    const float2 there = (particleMotion.SampleLevel(samplerLinear, i.next.xy, 0).rg * 2 - 1) * extra.w * frame;
    i.uv -= here * i.next.z;
    i.next.xy += there * (1 - i.next.z);
  }
}

// The particle's texture: its frame, blended into the next one where frames blend.
float4 Frame(VOut i) {
  float4 c = particleTexture.Sample(samplerLinear, i.uv);
  if (i.next.z > 0) c = lerp(c, particleTexture.Sample(samplerLinear, i.next.xy), i.next.z);
  return c;
}

#if LIT_SMOKE
// The texture's alpha along `step` from `uv`, three steps, kept within the frame's cell (from `low`, `cell` wide);
// `dx`, `dy` the uv's change across a pixel (read outside any branch).
float AlphaAlong(float2 uv, float2 step, float2 cell, float2 dx, float2 dy) {
  float2 low = floor(uv / cell) * cell, a = low + cell * 0.01, b = low + cell * 0.99;
  return particleTexture.SampleGrad(samplerLinear, clamp(uv + step, a, b), dx, dy).a +
         particleTexture.SampleGrad(samplerLinear, clamp(uv + step * 2, a, b), dx, dy).a +
         particleTexture.SampleGrad(samplerLinear, clamp(uv + step * 3, a, b), dx, dy).a;
}
// The sun's and the sky's colours as lit smoke takes them: their hue, as bright as white light (the smoke's texture
// is its colour as the day shows it; the light only shares that out); the sky's half-way to white.
float3 SmokeTint(float3 c) { return max(c, 1e-4) / max(dot(max(c, 1e-4), float3(0.2126, 0.7152, 0.0722)), 1e-4); }
float3 SmokeSunTint() { return SmokeTint(pow(max(sunColor, 0.001), 2.2)); }
float3 SmokeSkyTint() {
  return skyZenith.w > 0.5 ? lerp(float3(1, 1, 1), SmokeTint(skyZenith.rgb * 0.8 + skyHorizon.rgb * 0.2), 0.4) : float3(1, 1, 1);
}

// Smoke and dust lit as a volume (World::litSmoke). `day`: its colour as today's modern look has it (linear, by the
// day's brightness); `own`: its colour as light, before that; `c`: its colour and alpha as the texture and ramp give
// them. The sun's light that reaches a place in the puff is what the corner's light says comes through the shadows,
// times what comes through the puff itself on the way: its alpha read toward the sun across the texture (where the
// sun is to its side), or its thickness here (where the sun is behind it); light from the sun is sent on a little
// more forward than back, so thin smoke before the sun brightens. The sky lights it from round about, less where
// it is dense; the small lights as near as they are, less through a dense puff. What glows in a warm colour of its own (a fireball drawn
// covering, the first moments of a burning wreck's plume) keeps its own brightness.
float3 LitSmoke(VOut i, float3 day, float3 own, float4 c) {
  float3 L = sunDirection, V = normalize(cameraPosition - i.world);
  float3 out_ = normalize(cross(i.down, i.across));
  if (dot(out_, V) < 0) out_ = -out_;
  float2 inPlane = float2(dot(L, i.across), dot(L, i.down));  // (the texture's u runs along `across`, v along `down`)
  float side = saturate(dot(inPlane, inPlane));
  float2 cell = options.y > 0.5 ? sheet.xy : float2(1, 1);
  float2 step = inPlane * rsqrt(max(side, 1e-6)) * cell * 0.12;
  float2 dx = ddx(i.uv) * exp2(temporal.x), dy = ddy(i.uv) * exp2(temporal.x);  // (the upscaler's bias, as Sample has it)
  float toward = 0;
  [branch] if (side > 0.02) {  // (the sun nearly behind the puff or before it: its thickness here says it all)
    toward = AlphaAlong(i.uv, step, cell, dx, dy);
    if (i.next.z > 0) toward = lerp(toward, AlphaAlong(i.next.xy, step, cell, dx, dy), i.next.z);
  }
  float ramp = rampTexture.Sample(samplerLinearClamp, i.rampUv).a;
  float through = c.a * lerp(0.2, 1.0, saturate(0.5 - 0.5 * dot(L, out_)));
  float dense = lit.y * (side * toward * ramp / 3 + (1 - side) * through);
  float sun = i.light.a * (exp(-dense) + 0.6 * exp(-0.25 * dense)) / 1.6;  // (and inside the puff the same)
  float mu = dot(-L, V), g = 0.3;
  // (a third of the way to one scattering's phase: light scattered on and on inside a puff goes every way, and
  // seen with the sun behind the eye, as an overhead camera mostly is, smoke should not turn dull)
  float phase = lerp(1, (1 - g * g) / pow(max(1 + g * g - 2 * g * mu, 1e-4), 1.5), 0.3);
  // (its sunny side brighter than unlit, its far side darker)
  float3 shade = SmokeSkyTint() * (0.45 * (1 - 0.3 * saturate(c.a * lit.y * 0.5))) + SmokeSunTint() * (1.05 * sun * phase);
  float glows = saturate((c.r - c.b) / max(c.r, 1e-3) * 2 - 0.8);
  // (the small lights' light reaches the face the eye sees through part of the puff: a dense puff glows less on it
  // than a thin one, so a pall round a fire glows at its thin edges and near the flames, not all through)
  return day * lerp(shade, 1, glows) + own * i.light.rgb * (lit.z * exp(-0.6 * lit.y * c.a));
}

// [smoke air light] Smoke in thick air or at night lit by the air's own light too (Particles::airLight; the renderer's
// choice for Chris's snapshot test of 25 October, item 9: an anti-nuke's exhaust smoke rising in fog at night read as a
// dark line drawn up off the map). By day smoke is lit by the sun and the sky; in fog, and at night, the air round it is
// lit too and lights it from every side, so smoke never reads darker than the air it hangs in - unless it is dark smoke
// itself. `c` its colour lit so far (linear; with `premultiplied`, carrying its alpha `alpha`), `own` its colour as the
// day shows it. The air's light is its own colour as thick air (AirColor), or with the light in the air (air.h) what
// the air between the eye and the smoke gives per share of light it takes away there; times how light the smoke is as
// the day shows it (a grey of 0.127 - the game's smoke textures, cloud_smoke_alpha_13 at 100 of 255 - and lighter: as the
// air; darker smoke darker in proportion); by how thick the air is (the weather's fog) or how far into the night it is.
float3 SmokeAirLight(VOut i, float3 c, float3 own, float alpha, bool premultiplied) {
  float fog = saturate(weather.z / 0.0035);  // (World::Begin: 0.0035 a world unit in full fog)
  float night = skyZenith.w > 0.5 ? 1 - smoothstep(0.1, 0.5, skyGlow.w) : 0;  // (by day, from noon to dusk: none)
  float strength = max(fog, night * six.z);  // ([dustnight] the ground's dust takes a share of the night's)
  if (strength <= 0) return c;
  float3 light = AirColor();
  [branch] if (air.x > 0.5) {
    float4 a = AirAt(i.world);
    float taken = 1 - a.a;
    light = lerp(light, a.rgb / max(taken, 1e-3), saturate(taken * 10));  // (near the eye, too little air to say: its colour)
  }
  float3 tone = saturate((premultiplied ? own / max(alpha, 0.05) : own) / 0.127);
  return max(c, light * tone * (strength * (premultiplied ? alpha : 1)));
}

// A flipbook baked with light from six directions (particles.h, SixWayTexture): the light its frame gives back
// toward the eye where it is lit from `l` (toward the light, in the world), from its two textures' frames: `a`
// (the blueprint's Texture: lit from the right, from the top, from behind; alpha) and `b` (SixWayTexture: from
// the left, from below, from the front; what glows), each direction's map weighed by the square of the light's
// share along it (the six weights add up to 1). Right and top are the frame's own as rendered (`across`, and the
// texture's top, which lies along -`down`: upright, the vertex shader turns six-way frames back); front faces the eye.
// The maps are stored as a screen shows colours (gamma 2.2) and read back to light.
float SixWayLight(VOut i, float3 out_, float3 l, float3 a, float3 b) {
  float3 d = float3(dot(l, i.across), -dot(l, i.down), dot(l, out_));
  float3 w = d * d;
  return w.x * (d.x > 0 ? a.r : b.r) + w.y * (d.y > 0 ? a.g : b.g) + w.z * (d.z > 0 ? b.b : a.b);
}
// What glows in it, by the second texture's alpha (how hot it is, 0..1): dark red, orange, then yellow-white.
float3 SixWayFire(float hot) {
  [branch] if (any(meeting.yzw > 0)) return lerp(meeting.yzw * (0.5 + 0.5 * smoothstep(0.0, 0.5, hot)), 1, 0.35 * smoothstep(0.6, 1.0, hot)) * (hot * hot);  // [deathtest]
  float3 c = lerp(lerp(float3(0.5, 0.05, 0.01), float3(1.0, 0.36, 0.06), smoothstep(0.0, 0.5, hot)), float3(1.0, 0.82, 0.55), smoothstep(0.5, 1.0, hot));
  return c * (hot * hot);
}
float4 FrameSix(VOut i) {
  float4 c = sixWayTexture.Sample(samplerLinear, i.uv);
  if (i.next.z > 0) c = lerp(c, sixWayTexture.Sample(samplerLinear, i.next.xy), i.next.z);
  return c;
}
// Its colour, light (modern) or as the screen shows it (the original look, the map's sun unshadowed): the ramp's
// colour lit by the sun as the maps say for its direction, through what shadows it (the corner's light), by the
// sky round about as all six say on average, by the small lights; and what glows.
float3 SixWay(VOut i, bool modern) {
  float3 V = normalize(cameraPosition - i.world), out_ = normalize(cross(i.down, i.across));
  if (dot(out_, V) < 0) out_ = -out_;
  float4 a = Frame(i), b = FrameSix(i);
  float3 la = pow(max(a.rgb, 0), 2.2), lb = pow(max(b.rgb, 0), 2.2);
  float3 albedo = pow(max(rampTexture.Sample(samplerLinearClamp, i.rampUv).rgb, 0), 2.2);
  [branch] if (six.y <= 0 && any(meeting.yzw > 0)) albedo = max(albedo.r, max(albedo.g, albedo.b)) * meeting.yzw;  // [deathtest] (what burns keeps its smoke's own)
  float sun = SixWayLight(i, out_, sunDirection, la, lb);
  float round = (la.r + la.g + la.b + lb.r + lb.g + lb.b) / 6;
  float above = lerp(round, SixWayLight(i, out_, float3(0, 1, 0), la, lb), 0.5);  // (the sky: more from above)
  if (!modern) return pow(max(albedo * (0.45 * above + 1.05 * sun) + SixWayFire(b.a) * six.y, 0), 1 / 2.2);
  float day = skyZenith.w > 0.5 ? skyGlow.w : 1;
  return albedo * (day * (SmokeSkyTint() * (0.45 * above) + SmokeSunTint() * (1.05 * sun * i.light.a)) + i.light.rgb * (round * lit.z)) +
         SixWayFire(b.a) * (six.y * options.w * (falling.w > 0 ? falling.w : 1));
}

// The smoke's shadow pass (smoke.h): what of the sun's light the particle takes away here, as optical depth, with
// its height along the light and the height squared, to be added up.
float4 ShadowPS(VOut i) : SV_Target {
  const float side = CardFade(i.uv);  // [cardfade]
  MotionWarp(i);  // [motionblend]
  float4 c = Frame(i) * rampTexture.Sample(samplerLinearClamp, i.rampUv);
  c.a *= side;
  if (options.z < 0.5) c.a *= 1 - cut.z;  // [wetdust] (what is thinned casts as much less shadow)
  float a = options.z > 0.5 && options.z < 1.5 ? dot(saturate(c.rgb), 1.0 / 3) : saturate(c.a);  // (darkening: what it takes)
  float tau = -log(1 - min(a, 0.95)) * lit.w;
  if (tau < 1e-3) discard;
  float h = dot(smokeMatrix[2], float4(i.world, 1));
  return float4(tau, tau * h, tau * h * h, 1);
}
#endif

float4 PS(VOut i, out uint coverage : SV_Coverage) : SV_Target {
  const float side = CardFade(i.uv);  // [cardfade]
  MotionWarp(i);  // [motionblend]
  float meets = Meets(i, coverage);
  meets *= side;
  if (meets <= 0) discard;
  if (options.z > 3.5) {
    // it bends what is behind it: the picture as it was, taken a little to the side, by the
    // texture's red and green (the original's measure: half a hundredth of the picture at most);
    // how much of that shows, by the texture's alpha and the ramp's
    float4 bend = Frame(i);
    float shows = bend.a * rampTexture.Sample(samplerLinearClamp, i.rampUv).a;
    float2 at = i.position.xy * viewport.zw + 0.005 * extra.y * (2 * bend.rg - 1);
    return float4(behindTexture.SampleLevel(samplerLinearClamp, at, 0).rgb, shows * meets);
  }
  float4 c = Frame(i) * rampTexture.Sample(samplerLinearClamp, i.rampUv);
  [branch] if (any(meeting.yzw > 0)) c.rgb = max(c.r, max(c.g, c.b)) * pow(meeting.yzw, 1 / 2.2);  // [deathtest]
  if (options.z > 0.5 && options.z < 1.5) return float4(saturate(c.rgb) * meets, 1);  // darkening: what is there x (1 - this)
  if (look > 0.5) {
    if (options.z < 0.5) c.a *= 1 - cut.z;  // [harbourfoam]
#if LIT_SMOKE
    float4 given = c;
    float3 own = pow(max(c.rgb, 0), 2.2);
#endif
    // the modern look's picture is linear light; what adds its light is given more of it, to glow
    // (what does not add light, smoke and dust, is lit by the day: darker in a computed night)
    c.rgb = pow(max(c.rgb, 0), 2.2) * (options.z > 1.5 && options.z < 2.5 ? options.w * (falling.w > 0 ? falling.w : 1) : skyZenith.w > 0.5 ? skyGlow.w : 1);
#if LIT_SMOKE
    [branch] if (six.x > 0.5) {
      c.rgb = SixWay(i, true) * (options.z > 2.5 ? c.a : 1);  // (premultiplied: the colour carries its alpha)
    } else if (lit.x > 0.5) {
      c.rgb = LitSmoke(i, c.rgb, own, given);
    } else {
#endif
    [branch] if (extra.x > 0.5 && (options.z < 0.5 || options.z > 2.5)) {
      // smoke and dust lit through its normal map: the sun on the side that faces it (softly: smoke
      // lets light through), the sky from above, around the brightness it had unlit
      float3 t = particleNormals.Sample(samplerLinear, i.uv).xyz * 2 - 1;
      float3 out_ = normalize(cross(i.down, i.across));
      if (dot(out_, cameraPosition - i.world) < 0) out_ = -out_;
      float3 n = normalize(i.across * t.x - i.down * t.y + out_ * max(t.z, 0.05));
      float sunSide = saturate((dot(n, sunDirection) + 0.35) / 1.35);
      float3 sunTint = pow(max(sunColor, 0.001), 2.2);
      sunTint /= max(max(sunTint.r, sunTint.g), max(sunTint.b, 1e-3));
      float above = saturate(n.y * 0.5 + 0.5);
      c.rgb *= 0.45 + 0.85 * sunSide * sunTint + 0.25 * above;
    }
#if LIT_SMOKE
    }
    [branch] if (six.z > 0.01) c.rgb = SmokeAirLight(i, c.rgb, own, c.a, options.z > 2.5);  // [smoke air light] ([dustnight] six.z: its share of the night's)
#endif
    [branch] if (air.x > 0.5) {  // light in the air (air.h): what comes through of its own, and the air's light before it
      float4 a = AirAt(i.world);
      c.rgb = options.z > 1.5 && options.z < 2.5 ? c.rgb * a.a : c.rgb * a.a + a.rgb * (options.z > 2.5 ? c.a : 1);
    } else {
      if (weather.z > 0) {  // thick air between it and the eye: its own light is lost in it, its colour goes to the air's
        float lost = min(1 - exp(-i.position.w * weather.z), weather.w);
        c.rgb = options.z > 1.5 && options.z < 2.5 ? c.rgb * (1 - lost) : lerp(c.rgb, AirColor() * (options.z > 2.5 ? c.a : 1), lost);
      }
      if (mist.x > 0) {  // and the mist on low ground
        float lost = MistLost(i.world);
        c.rgb = options.z > 1.5 && options.z < 2.5 ? c.rgb * (1 - lost) : lerp(c.rgb, MistColor() * (options.z > 2.5 ? c.a : 1), lost);
      }
    }
  }
#if LIT_SMOKE
  else if (six.x > 0.5) {
    c.rgb = SixWay(i, false) * (options.z > 2.5 ? c.a : 1);
  }
#endif
  if (options.z > 2.5) c *= meets;  // (premultiplied: the colour carries its alpha)
  else c.a *= meets;
  return c;
}
)hlsl";

// Heat shimmer (World::heatShimmer): over what is hot, a patch of air that bends what is behind it, as the
// particles that bend (blend mode 5) do it: the picture as it was, taken a little to the side by two noises that
// rise with the hot air, laid over by how strong the bending is there. Strongest just over the source and fading
// up and to the sides; a few pixels at most, so that it reads as air and never swims.
const char kHeatShader[] = R"hlsl(
cbuffer HeatSet : register(b1) {
  float4 heat;  // x: the most it bends, in pixels of a picture 1080 high; y: the camera's near distance; z: how fast the hot air rises
};
StructuredBuffer<float4> heatRows : register(t0, space1);  // two rows each: place, size; strength, seed
Texture2D behindTexture : register(t2);
#ifdef MSAA
Texture2DMS<float> sceneDepth : register(t3);
#else
Texture2D<float> sceneDepth : register(t3);
#endif

struct HOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;    // -1..1 across, -1 at the source .. 1 at the top
  float4 info : TEXCOORD1;  // strength, seed, the most it bends here (pixels), its size
};

HOut HeatVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
  float4 a = heatRows[instance * 2], b = heatRows[instance * 2 + 1];
  const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
  float2 corner = corners[vertex];
  float3 right = normalize(viewProj[0].xyz), up = normalize(viewProj[1].xyz);
  // (facing the camera, standing on the source and reaching up over it)
  float3 middle = a.xyz + float3(0, a.w * 0.9, 0);
  HOut o;
  o.position = mul(viewProj, float4(middle + right * (corner.x * a.w * 1.2) + up * (corner.y * a.w * 1.5), 1));
  o.uv = corner;
  // how many pixels a world unit is there: the bend is a share of the source's size, a few pixels at most
  float4 m = mul(viewProj, float4(middle, 1)), n = mul(viewProj, float4(middle + up, 1));
  float perUnit = length((n.xy / max(n.w, 1e-3) - m.xy / max(m.w, 1e-3)) * viewport.xy * 0.5);
  o.info = float4(b.x, b.y, min(heat.x * viewport.y / 1080, 0.04 * a.w * perUnit), a.w);
  return o;
}

float4 HeatPS(HOut i, out uint coverage : SV_Coverage) : SV_Target {
  // only over what lies behind the hot air: of the pixel's samples, those where nothing solid is in front
  coverage = 0;
#ifdef MSAA
  int2 pixel = int2(i.position.xy);
  for (uint s = 0; s < SAMPLES; ++s) {
    float d = sceneDepth.Load(pixel, s);
    if ((d > 0 ? heat.y / d : 1e9) > i.position.w) coverage |= 1u << s;
  }
#else
  float d = sceneDepth.Load(int3(i.position.xy, 0));
  if ((d > 0 ? heat.y / d : 1e9) > i.position.w) coverage = 1;
#endif
  if (coverage == 0) discard;
  float across = saturate(1 - i.uv.x * i.uv.x);
  float strength = across * across * smoothstep(-1, -0.55, i.uv.y) * (1 - smoothstep(-0.3, 1, i.uv.y)) * i.info.x;
  if (strength < 0.01 || i.info.z < 0.05) discard;
  // two noises over the patch, rising with the air (in the patch's own measure: a larger fire has larger waves)
  float3 q = float3(i.uv * float2(5.0, 4.0) - float2(0, time * heat.z), i.info.y + time * 0.6);
  float2 bend = float2(CloudNoise(q), CloudNoise(q + float3(5.2, 1.3, 7.7))) * 2 - 1;
  float2 at = i.position.xy * viewport.zw + bend * (i.info.z * strength) * viewport.zw;
  return float4(behindTexture.SampleLevel(samplerLinearClamp, at, 0).rgb, saturate(strength * 1.5));
}
)hlsl";

float Number(const BpValue& v, float fallback) { return static_cast<float>(v.NumberOr(fallback)); }
bool Flag(const BpValue& v, bool fallback) { return v.kind == BpValue::Bool ? v.boolean : fallback; }

// The colour a particle texture shows on average, as light (linear; each texel weighed by its alpha): with its
// ramp's, the colour of a fire's glow (Particles::HotEmitters). White where the texture cannot be read.
Vec3 TextureGlow(const moho::Vfs& vfs, const std::string& path) {
  DdsImage image;
  std::vector<uint8_t> pixels;
  std::string error;
  auto file = vfs.ReadFile(path);
  if (!file || !ParseDds(*file, &image, &error) || !DecodeRgba(image, 0, &pixels) || pixels.empty()) return {1, 1, 1};
  double r = 0, g = 0, b = 0;
  const size_t count = pixels.size() / 4, stride = std::max<size_t>(1, count / 4096);
  for (size_t i = 0; i < count; i += stride) {
    const uint8_t* p = &pixels[i * 4];
    const double a = p[3] / 255.0;
    r += std::pow(p[0] / 255.0, 2.2) * a;
    g += std::pow(p[1] / 255.0, 2.2) * a;
    b += std::pow(p[2] / 255.0, 2.2) * a;
  }
  const double most = std::max({r, g, b, 1e-9});
  return {static_cast<float>(r / most), static_cast<float>(g / most), static_cast<float>(b / most)};
}

// [cardfade] Whether a particle texture's smoke (by its file's name: smoke, cloud, dust, steam; a line of light or a spark is drawn to
// its picture's side on purpose) is cut off at its frames' sides: it runs on to the side (a side's mean of 1 of 255, or a texel of
// 4 and more there). Not one as strong there as anywhere (its alpha says nothing of its shape). A file over 512 KB is not read: it
// would take the frame that asks tens of milliseconds, and those are the visuals track's large sheets, whose smoke ends inside its
// frames (12-20: the strongest texel at a side is 1 of 255 in all of them; the game's largest smoke is 342 KB).
constexpr uint64_t kCutFileMost = 512 * 1024;
bool CutAtSides(const moho::Vfs& vfs, const std::string& path, int frames, int strips) {
  std::string name = path.substr(path.find_last_of('/') + 1);
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  bool smoke = false;
  for (const char* word : {"smoke", "cloud", "dust", "steam"}) smoke = smoke || name.find(word) != std::string::npos;
  if (!smoke) return false;
  const auto info = vfs.GetFileInfo(path);
  if (!info || info->size > kCutFileMost) return false;
  DdsImage image;
  std::vector<uint8_t> pixels;
  std::string error;
  auto file = vfs.ReadFile(path);
  if (!file || !ParseDds(*file, &image, &error) || !DecodeRgba(image, 0, &pixels) || pixels.empty()) return false;
  const int width = static_cast<int>(image.width), height = static_cast<int>(image.height), w = width / std::max(frames, 1), h = height / std::max(strips, 1);
  if (w < 8 || h < 8 || pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4) return false;
  const auto alpha = [&](int x, int y) { return static_cast<int>(pixels[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4 + 3]); };
  int strongest = 0, side = 0;
  double mean = 0;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) strongest = std::max(strongest, alpha(x, y));
  for (int strip = 0; strip < std::max(strips, 1); ++strip)
    for (int frame = 0; frame < std::max(frames, 1); ++frame) {
      const int x0 = frame * w, y0 = strip * h;
      double sums[4] = {};
      for (int x = 0; x < w; ++x) {
        const int top = alpha(x0 + x, y0), bottom = alpha(x0 + x, y0 + h - 1);
        sums[0] += top, sums[1] += bottom, side = std::max({side, top, bottom});
      }
      for (int y = 0; y < h; ++y) {
        const int left = alpha(x0, y0 + y), right = alpha(x0 + w - 1, y0 + y);
        sums[2] += left, sums[3] += right, side = std::max({side, left, right});
      }
      mean = std::max({mean, sums[0] / w, sums[1] / w, sums[2] / h, sums[3] / h});
    }
  return (mean >= 1 || side >= 4) && mean < strongest * 0.9;
}

void ReadCurve(const BpValue& v, EmitterCurve* out) {
  out->xRange = Number(v["XRange"], 1);
  for (const BpValue& key : v["Keys"].items) out->keys.push_back({Number(key["x"], 0), Number(key["y"], 0), Number(key["z"], 0)});
  std::stable_sort(out->keys.begin(), out->keys.end(), [](Vec3 a, Vec3 b) { return a.x < b.x; });
}

}  // namespace

void EmitterCurve::At(float x, float* value, float* spread) const {
  *value = *spread = 0;
  if (keys.empty()) return;
  size_t i = 0;
  while (i + 1 < keys.size() && keys[i + 1].x <= x) ++i;
  const Vec3& a = keys[i];
  if (x <= a.x || i + 1 == keys.size()) {
    *value = a.y;
    *spread = a.z;
    return;
  }
  const Vec3& b = keys[i + 1];
  const float t = (x - a.x) / (b.x - a.x);
  *value = a.y + (b.y - a.y) * t;
  *spread = a.z + (b.z - a.z) * t;
}

bool Particles::Init(std::string* error) {
  std::string source = std::string(gSceneSamples > 1 ? "#define MSAA 1\n" : "") + "#define SAMPLES " + std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;  // (the shader tests the scene's depth itself)
  pd.depthTarget = false;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  const struct {
    const char* name;
    gfx::Blend blend;
  } kinds[4] = {{"particles, alpha", gfx::Blend::Alpha},
                {"particles, darkening", gfx::Blend::InverseModulate},
                {"particles, adding", gfx::Blend::Additive},
                {"particles, premultiplied", gfx::Blend::Premultiplied}};
  for (int i = 0; i < 4; ++i) {
    pd.name = kinds[i].name;
    pd.blend = kinds[i].blend;
    pd.alphaWrite = false;  // (the original's particles leave the glow as it is)
    pipelines_[i] = device_->CreatePipeline(pd, error);
    if (!pipelines_[i]) return false;
  }
  gfx::BufferDesc bd;
  bd.kind = gfx::BufferKind::Shader;
  bd.stride = 16;
  bd.dynamic = true;
  buffer_ = device_->CreateBuffer(bd);
  heatBuffer_ = device_->CreateBuffer(bd);
  litTried_ = litMade_ = heatTried_ = false;  // (lit smoke's and the heat's pipelines made again when wanted: the samples may differ)
  mirrorTried_ = mirrorMade_ = false;         // [fxmirror] (the mirrored ones too)
  return true;
}

// [fxmirror] The mirrored variants (DrawMirror; fx_mirror.h), the first time they are wanted: the same shader built
// with FX_MIRROR (the scene's depth read along the mirrored ray in place of at the pixel), into the mirrored picture
// (one sample a pixel). What covers writes its alpha there (the water lays the picture over its mirror by it), what
// adds its light leaves it. With lit smoke's pipelines made, theirs too; where these cannot be made, the particles
// are not mirrored.
bool Particles::MirrorReady() {
  if (mirrorTried_) return mirrorMade_;
  mirrorTried_ = true;
  std::string error;
  const std::string head = "#define FX_MIRROR 1\n#define FX_MIRROR_SAMPLES " + std::to_string(gSceneSamples) + "\n#define SAMPLES 1\n";
  const std::string source = head + kViewShaderBlock + kFxMirrorShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.colorFormat = kFxMirrorFormat;
  pd.samples = 1;
  const struct {
    const char* name;
    gfx::Blend blend;
    bool alpha;
  } kinds[3] = {{"particles, mirrored in the water, alpha", gfx::Blend::Alpha, true},
                {"particles, mirrored in the water, adding", gfx::Blend::Additive, false},
                {"particles, mirrored in the water, premultiplied", gfx::Blend::Premultiplied, true}};
  mirrorMade_ = true;
  for (int i = 0; i < 3; ++i) {
    pd.name = kinds[i].name;
    pd.blend = kinds[i].blend;
    pd.alphaWrite = kinds[i].alpha;
    mirrorPipelines_[i] = device_->CreatePipeline(pd, &error);
    if (!mirrorPipelines_[i]) mirrorMade_ = false;
  }
  // (lit smoke's and the six-way maps': made with them, so that smoke is lit in the mirror as it is over it)
  const std::string lit = "#define LIT_SMOKE 1\n" + head + kViewShaderBlock + kFxMirrorShaderBlock + kLightingShaderBlock + kShader;
  if (mirrorMade_ && LitReady()) {
    pd.vertexSource = pd.pixelSource = lit;
    pd.alphaWrite = true;
    pd.name = "particles, mirrored in the water, lit smoke, alpha";
    pd.blend = gfx::Blend::Alpha;
    mirrorLit_[0] = device_->CreatePipeline(pd, &error);
    pd.name = "particles, mirrored in the water, lit smoke, premultiplied";
    pd.blend = gfx::Blend::Premultiplied;
    mirrorLit_[1] = device_->CreatePipeline(pd, &error);
    if (!mirrorLit_[0] || !mirrorLit_[1]) mirrorLit_[0] = mirrorLit_[1] = {};
  }
  if (!mirrorMade_) fprintf(stderr, "render: the particles cannot be mirrored in the water (%s)\n", error.c_str());
  return mirrorMade_;
}

// The lit smoke's pipelines and the smoke's shadow pass's (World::litSmoke; the particles' shader with LIT_SMOKE and
// the lighting block), the first time they are wanted; where they cannot be made, smoke stays as it was.
bool Particles::LitReady() {
  if (litTried_) return litMade_;
  litTried_ = true;
  std::string error;
  const std::string source = std::string("#define LIT_SMOKE 1\n") + (gSceneSamples > 1 ? "#define MSAA 1\n" : "") + "#define SAMPLES " +
                             std::to_string(gSceneSamples) + "\n" + kViewShaderBlock + kLightingShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.vertexSource = pd.pixelSource = source;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.alphaWrite = false;
  pd.name = "particles, lit smoke, alpha";
  pd.blend = gfx::Blend::Alpha;
  litPipelines_[0] = device_->CreatePipeline(pd, &error);
  pd.name = "particles, lit smoke, premultiplied";
  pd.blend = gfx::Blend::Premultiplied;
  if (litPipelines_[0]) litPipelines_[1] = device_->CreatePipeline(pd, &error);
  // the smoke as the sun sees it: added up into the smoke's shadow map (one sample a texel)
  pd.name = "particles, the smoke's shadow";
  pd.pixelEntry = "ShadowPS";
  pd.blend = gfx::Blend::Additive;
  pd.colorFormat = gfx::Format::RGBA16F;
  pd.samples = 1;
  pd.alphaWrite = true;
  if (litPipelines_[1]) shadowPipeline_ = device_->CreatePipeline(pd, &error);
  litMade_ = litPipelines_[0] && litPipelines_[1] && shadowPipeline_;
  if (!litMade_) fprintf(stderr, "render: lit smoke cannot be drawn (%s)\n", error.c_str());
  return litMade_;
}

bool Particles::HeatReady() {
  if (heatTried_) return static_cast<bool>(heatPipeline_);
  heatTried_ = true;
  std::string error;
  const std::string source = std::string(gSceneSamples > 1 ? "#define MSAA 1\n" : "") + "#define SAMPLES " + std::to_string(gSceneSamples) + "\n" +
                             kViewShaderBlock + kHeatShader;
  gfx::PipelineDesc pd;
  pd.name = "heat shimmer";
  pd.vertexSource = pd.pixelSource = source;
  pd.vertexEntry = "HeatVS";
  pd.pixelEntry = "HeatPS";
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.blend = gfx::Blend::Alpha;
  pd.alphaWrite = false;
  heatPipeline_ = device_->CreatePipeline(pd, &error);
  if (!heatPipeline_) fprintf(stderr, "render: heat shimmer cannot be drawn (%s)\n", error.c_str());
  return static_cast<bool>(heatPipeline_);
}

void Particles::SetWater(float level, std::function<float(float, float)> groundHeight) {
  haveWater_ = true;
  waterLevel_ = level;
  groundHeight_ = std::move(groundHeight);
}

float Particles::Random() {
  seed_ ^= seed_ << 13;
  seed_ ^= seed_ >> 17;
  seed_ ^= seed_ << 5;
  return static_cast<float>(seed_ >> 8) * (1.0f / 16777216.0f);
}

const EmitterBlueprint* Particles::Blueprint(const std::string& path, const std::string& faction) {
  if (remastered && (aeonBuild || aeonDomes))  // [aeonbuild]
    if (const std::string made = AeonNewFile(*vfs_, path, faction, aeonBuild, aeonDomes, aeonGold); !made.empty()) return Blueprint(made, std::string());
  // (each look its own: the remastered one may take a remastered texture for the game's blueprint;
  // and in it a faction its own blueprint where the visuals track has made one - where it has not, the
  // faction plays the same blueprint as no faction)
  // ([alias] a remaster alias the visuals track has made nothing for, or in the original look: the stock emitter it stands for)
  if (const char* stock = EffectAlias(moho::Vfs::Normalize(path))) {
    const bool made = remastered && ((!faction.empty() && vfs_->Exists(FactionEffectFile(path, faction))) ||
                                     vfs_->Exists(std::string(kRemasteredEffects) + moho::Vfs::Normalize(path)));
    if (!made) return Blueprint(stock, faction);
  }
  std::string key = moho::Vfs::Normalize(path) + (remastered ? "|remastered" : "");
  bool own = false;
  if (remastered && !faction.empty()) {
    const std::string asked = key + "|" + faction;
    auto there = factionFiles_.find(asked);
    if (there == factionFiles_.end()) there = factionFiles_.emplace(asked, vfs_->Exists(FactionEffectFile(path, faction))).first;
    if (there->second) {
      key = asked;
      own = true;
    }
  }
  auto known = blueprints_.find(key);
  if (known != blueprints_.end()) return known->second.get();
  EmitterBlueprint* bp = blueprints_.emplace(key, std::make_unique<EmitterBlueprint>()).first->second.get();
  {  // (a fire by its name: flames, embers, burning; never a build's sparks, a warp-in's, an engine's or an exhaust's glow)
    std::string name = moho::Vfs::Normalize(path);
    // [hitown] (a unit's or a shell's own version, .../by_unit/<unit>/x: by the emitter's own name, as the stock one it stands
    // for is told, not by its folder's - a napalm shell's smoke is no fire, and the dust of a hit is dust there too)
    if (name.starts_with(kRemasteredEffects) && name.find("/by_unit/") != std::string::npos) name = "/effects/emitters" + name.substr(name.rfind('/'));
    auto has = [&](const char* word) { return name.find(word) != std::string::npos; };
    bp->fire = (has("fire") || has("flame") || has("burn") || has("ember") || has("napalm")) && !has("build") &&
               !has("teleport") && !has("afterburn") && !has("exhaust") && !has("engine") && !has("thrust");
    bp->status = name.rfind("/effects/emitters/light_", 0) == 0;  // [statuslights] (the game's signal lamps)
    bp->hoverExhaust = has("/cybran_hover_01_emit");  // [hoverglow] (the Cybran gunships' hover exhaust)
    bp->groundDust = (has("/emitters/tt_") || has("/emitters/tti_") || has("/emitters/dust_cloud_")) && !has("water");  // [dustnight]
    bp->kickDust = has("/tt_") && has("_groundkickup") && !has("water") && !has("snowy");  // [wetdust]
    bp->moveDust = bp->kickDust || (has("/tt_") && (has("_footfall") || has("_hover") || has("_landing") || has("_takeoff")) && !has("water") && !has("snowy"));
    bp->harbourFoam = (has("/water_idle_ripples_") || has("/tt_water02_seaidle")) && !has("gunship");  // [harbourfoam] (not the rings under a hovering gunship)
  }
  const std::string file = own ? FactionEffectFile(path, faction) : moho::Vfs::Normalize(EffectFile(*vfs_, path, remastered));
  bp->ours = file.starts_with(kRemasteredEffects);
  bp->aeonPool = file.find("/build_new") != std::string::npos && file.find("/aeon_being_built_") != std::string::npos;  // [aeonbuild]
  auto text = vfs_->ReadFile(file);
  BpValue v;
  if (!text || !ReadBlueprintFile(*text, &v)) {
    fprintf(stderr, "render: emitter %s: %s\n", file.c_str(), text ? "the blueprint cannot be read" : "no such blueprint");
    return bp;
  }
  bp->lifetime = Number(v["Lifetime"], 1);
  bp->repeatTime = Number(v["Repeattime"], 1);
  bp->frameCount = std::max(1, static_cast<int>(Number(v["TextureFramecount"], 1)));
  bp->stripCount = std::max(1, static_cast<int>(Number(v["TextureStripcount"], 1)));
  bp->blendMode = static_cast<int>(Number(v["Blendmode"], 0));
  bp->localVelocity = Flag(v["LocalVelocity"], false);
  bp->localAcceleration = Flag(v["LocalAcceleration"], false);
  bp->gravity = Flag(v["Gravity"], false);
  bp->alignRotation = Flag(v["AlignRotation"], false);
  bp->alignToBone = Flag(v["AlignToBone"], false);
  bp->flat = Flag(v["Flat"], false);
  bp->interpolateEmission = Flag(v["InterpolateEmission"], true);
  bp->emitIfVisible = Flag(v["EmitIfVisible"], true);
  bp->createIfVisible = Flag(v["CreateIfVisible"], false);
  bp->snapToWaterline = Flag(v["SnapToWaterline"], false);
  bp->onlyEmitOnWater = Flag(v["OnlyEmitOnWater"], false);
  bp->resistance = Flag(v["ParticleResistance"], false);
  bp->gridAnimate = Flag(v["TextureGridAnimate"], false);
  bp->gridLoop = Flag(v["TextureGridLoop"], false);
  bp->frameBlend = Flag(v["TextureFrameBlend"], false) || bp->gridAnimate;
  bp->normalPath = v["NormalTexture"].StringOr(std::string());
  bp->sixWayPath = v["SixWayTexture"].StringOr(std::string());
  bp->sixWayEmission = Number(v["SixWayEmission"], 1);
  bp->motionPath = v["MotionTexture"].StringOr(std::string());  // [motionblend]
  bp->motionStrength = std::max(0.0f, Number(v["MotionStrength"], 0.1f));
  bp->refractionScale = Number(v["RefractionScale"], 1);
  bp->collideGround = Flag(v["CollideGround"], false);
  bp->keepAtLowQuality = Flag(v["KeepAtLowQuality"], false);
  bp->lightRadius = Number(v["LightRadius"], 0);
  bp->lightSeconds = Number(v["LightSeconds"], 0);
  bp->lightStrength = Number(v["LightStrength"], 1);
  bp->volumeReplaced = Flag(v["VolumeReplaces"], false);
  {  // (VolumeReplaces = "inside")
    std::string replaces = v["VolumeReplaces"].StringOr(std::string());
    for (char& c : replaces) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    bp->volumeInside = replaces == "inside";
  }
  bp->sortOrder = static_cast<int>(Number(v["SortOrder"], 0));
  bp->lodCutoff = std::max(0.0f, Number(v["LODCutoff"], 0));
  bp->texturePath = v["Texture"].StringOr(std::string());
  bp->rampPath = v["RampTexture"].StringOr(std::string());
  const struct {
    const char* name;
    EmitterCurve* curve;
  } curves[] = {{"XDirectionCurve", &bp->xDirection}, {"YDirectionCurve", &bp->yDirection}, {"ZDirectionCurve", &bp->zDirection},
                {"EmitRateCurve", &bp->emitRate}, {"LifetimeCurve", &bp->particleLifetime}, {"VelocityCurve", &bp->velocity},
                {"XAccelCurve", &bp->xAccel}, {"YAccelCurve", &bp->yAccel}, {"ZAccelCurve", &bp->zAccel},
                {"XPosCurve", &bp->xPos}, {"YPosCurve", &bp->yPos}, {"ZPosCurve", &bp->zPos},
                {"SizeCurve", &bp->size}, {"StartSizeCurve", &bp->startSize}, {"EndSizeCurve", &bp->endSize},
                {"InitialRotationCurve", &bp->initialRotation}, {"RotationRateCurve", &bp->rotationRate},
                {"FrameRateCurve", &bp->frameRate}, {"TextureSelectionCurve", &bp->textureSelection},
                {"RampSelectionCurve", &bp->rampSelection}, {"ResistanceCurve", &bp->resistanceCurve}};
  for (const auto& c : curves) ReadCurve(v[c.name], c.curve);
  bp->longestLife = 1;
  for (const Vec3& key : bp->particleLifetime.keys) bp->longestLife = std::max(bp->longestLife, key.y + std::fabs(key.z) * 0.5f);
  bp->textureFile = EffectFile(*vfs_, bp->texturePath, remastered);
  // (a picture or a ramp that is named and cannot be had, as in an install with files missing: the emitter is left out, as one
  // without a blueprint is; drawn with white in its place, each particle was a solid square. One that names none: white, as ever)
  bp->texture = bp->textureFile.empty() ? textures_->White() : textures_->Get(bp->textureFile);
  bp->ramp = bp->rampPath.empty() ? textures_->White() : textures_->Get(EffectFile(*vfs_, bp->rampPath, remastered));
  if (!bp->texture || !bp->ramp) {
    fprintf(stderr, "render: emitter %s: left out, its %s cannot be had\n", file.c_str(), !bp->texture ? "texture" : "ramp");
    return bp;
  }
  bp->normals = bp->normalPath.empty() ? textures_->FlatNormal() : textures_->Get(EffectFile(*vfs_, bp->normalPath, remastered), textures_->FlatNormal());
  if (!bp->sixWayPath.empty()) bp->sixWay = textures_->Get(EffectFile(*vfs_, bp->sixWayPath, remastered), textures_->White());
  if (!bp->motionPath.empty()) bp->motion = textures_->Get(EffectFile(*vfs_, bp->motionPath, remastered), gfx::Texture{});  // [motionblend]
  for (const EmitterCurve* c : {&bp->size, &bp->startSize, &bp->endSize})
    for (const Vec3& key : c->keys) bp->largestSize = std::max(bp->largestSize, key.y + std::fabs(key.z) * 0.5f);
  if (cardFade > 0) FadesAtSides(*bp);  // [cardfade] (measured with the rest of its files, as the emitter is first started: its texture read and decoded once)
  bp->ok = true;
  return bp;
}

uint32_t Particles::Start(const std::string& blueprint, Vec3 position, const Quat& orientation, float scale, double startedAt, bool attached,
                          const std::string& faction, bool hidden) {
  const EmitterBlueprint* bp = Blueprint(blueprint, faction);
  if (!bp->ok) return 0;
  const double when = startedAt >= 0 ? startedAt : now_;
  // (volume explosions: one whose volume is drawn in its place; or, VolumeReplaces = "inside", a volume born just now over it)
  const bool covered = volumesOn && bp->volumeInside && volumeCovers && volumeCovers(position, when);
  if (VolfxLog* log = VolfxLog::Get()) log->Emitter(blueprint, *bp, position, scale, when, (volumesOn && bp->volumeReplaced) || covered);  // (MOHO64_DEBUG_VOLFX: volfx_log.h)
  const Try* asked = nullptr;  // [deathtest]
  if (remastered && (played || !tries_.empty())) {
    const std::string path = moho::Vfs::Normalize(blueprint);
    if (played) {
      auto it = std::find_if(played->begin(), played->end(), [&](const Played& p) { return p.path == path; });
      if (it == played->end()) it = played->insert(played->end(), {path, 0, bp->blendMode, when, bp->ours, false});
      ++it->count;
      it->covered = (volumesOn && bp->volumeReplaced) || covered;
    }
    if (const auto t = tries_.find(path); t != tries_.end()) {
      if (!t->second.on) return 0;
      asked = &t->second;
    }
  }
  if ((volumesOn && bp->volumeReplaced) || covered) return 0;  // (volume explosions: its volume is drawn in its place)
  if (asked) bp = Tried(bp, *asked);
  std::unique_ptr<Set>& set = sets_[bp];
  if (!set) {
    set = std::make_unique<Set>();
    set->blueprint = bp;
    order_.push_back(set.get());
    // by the blueprints' sort order; within it what adds its light after what covers or darkens
    std::stable_sort(order_.begin(), order_.end(), [](const Set* a, const Set* b) {
      if (a->blueprint->sortOrder != b->blueprint->sortOrder) return a->blueprint->sortOrder < b->blueprint->sortOrder;
      return (a->blueprint->blendMode == 3) < (b->blueprint->blendMode == 3);
    });
  }
  Emitter e;
  e.id = nextId_++;
  e.blueprint = bp;
  e.set = set.get();
  e.position = e.positionBefore = e.frameBefore = position;
  e.orientation = orientation;
  e.scale = scale;
  if (asked) e.trySize = asked->size;
  e.lifetime = bp->lifetime;
  e.repeatTime = bp->repeatTime;
  e.lodCutoff = bp->lodCutoff;
  e.emitIfVisible = bp->emitIfVisible;
  e.attached = attached;
  e.started = startedAt >= 0 ? startedAt : now_;
  e.hidden = hidden;  // [fogflash]
  // [oneleast] at a lower effects quality what throws ONE particle (a flash) would throw none: the emitter is over before its
  // fractions add up to one. So it begins with what is missing to one (nothing at full quality; a hair more, for the rounding)
  if (quality > 0 && quality < 1 && !bp->keepAtLowQuality) e.carry = 1.0001f - quality;
  index_[e.id] = emitters_.size();
  emitters_.push_back(e);
  if (volumesOn && bp->volumeInside) {  // (VolumeReplaces = "inside": remembered a moment, VolumeBorn)
    inside_.erase(std::remove_if(inside_.begin(), inside_.end(), [&](const Inside& i) { return std::fabs(e.started - i.started) > 2; }), inside_.end());
    inside_.push_back({e.id, position, e.started, blueprint});
  }
  // the remastered look: a flash or an explosion lights what is around it for a moment. By
  // default a short emitter (three seconds at most) whose particles add their light, as large as
  // they are; the blueprint may say otherwise (LightRadius, LightSeconds, LightStrength)
  const bool adds = (bp->blendMode == 2 || bp->blendMode == 3) && !bp->rampPath.empty();
  const bool brief = bp->lifetime > 0 && bp->lifetime <= 30;
  if (remastered && !hidden && bp->lightStrength > 0 && (bp->lightRadius > 0 || (adds && brief)) && flashes.size() < 400) {
    Flash f;
    f.position = position;
    f.born = e.started;
    f.radius = bp->lightRadius > 0 ? bp->lightRadius * scale : std::clamp(bp->largestSize * scale * 3.0f, 1.5f, 14.0f);
    f.seconds = bp->lightSeconds > 0 ? bp->lightSeconds : std::clamp(bp->longestLife * kTick, 0.12f, 0.8f);
    f.strength = bp->lightStrength;
    f.ramp = EffectFile(*vfs_, bp->rampPath, remastered);
    if (asked) f.radius *= asked->size;
    if (asked && asked->colored) f.color = asked->color, f.colored = true;
    if (heat && puffs_.size() < 256) puffs_.push_back({position, e.started, f.radius});  // (and hot air, a moment longer)
    flashes.push_back(std::move(f));
  }
  return e.id;
}

Particles::Emitter* Particles::Find(uint32_t id) {
  auto it = index_.find(id);
  return it == index_.end() ? nullptr : &emitters_[it->second];
}

bool Particles::Glows(uint32_t emitter, std::string* rampPath, float* scale, std::string* picture) const {
  auto it = index_.find(emitter);
  if (it == index_.end()) return false;
  const Emitter& e = emitters_[it->second];
  if (!e.blueprint || (e.blueprint->blendMode != 2 && e.blueprint->blendMode != 3) || e.blueprint->rampPath.empty()) return false;
  *rampPath = e.blueprint->rampPath;
  *scale = e.scale;
  if (picture) {  // [shotlight]
    *picture = EffectFile(*vfs_, e.blueprint->texturePath, remastered);
    *rampPath = EffectFile(*vfs_, e.blueprint->rampPath, remastered);
  }
  return true;
}

float Particles::ScaleOf(uint32_t emitter) const {
  auto it = index_.find(emitter);
  return it == index_.end() ? 1.0f : emitters_[it->second].scale;
}

void Particles::SetScale(uint32_t emitter, float scale) {
  if (Emitter* e = Find(emitter)) e->scale = scale;
}

void Particles::SetParam(uint32_t emitter, const std::string& name, float value) {
  Emitter* e = Find(emitter);
  if (!e) return;
  std::string n = name;
  for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  if (n == "LIFETIME") e->lifetime = value;
  else if (n == "REPEATTIME") e->repeatTime = value;
  else if (n == "SCALE") e->scale = value;
  else if (n == "LODCUTOFF") e->lodCutoff = std::max(0.0f, value);
  else if (n == "EMITIFVISIBLE") e->emitIfVisible = value > 0;
}

namespace {
// The curve of a blueprint a script names ("VELOCITY_CURVE"); null: none of that name.
EmitterCurve EmitterBlueprint::* CurveNamed(const std::string& name) {
  std::string n = name;
  for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  if (n.size() > 6 && n.compare(n.size() - 6, 6, "_CURVE") == 0) n.resize(n.size() - 6);
  static const struct {
    const char* name;
    EmitterCurve EmitterBlueprint::* curve;
  } kCurves[] = {{"XDIR", &EmitterBlueprint::xDirection}, {"YDIR", &EmitterBlueprint::yDirection}, {"ZDIR", &EmitterBlueprint::zDirection},
                 {"EMITRATE", &EmitterBlueprint::emitRate}, {"LIFETIME", &EmitterBlueprint::particleLifetime}, {"VELOCITY", &EmitterBlueprint::velocity},
                 {"X_ACCEL", &EmitterBlueprint::xAccel}, {"Y_ACCEL", &EmitterBlueprint::yAccel}, {"Z_ACCEL", &EmitterBlueprint::zAccel},
                 {"RESISTANCE", &EmitterBlueprint::resistanceCurve}, {"SIZE", &EmitterBlueprint::size},
                 {"X_POSITION", &EmitterBlueprint::xPos}, {"Y_POSITION", &EmitterBlueprint::yPos}, {"Z_POSITION", &EmitterBlueprint::zPos},
                 {"BEGINSIZE", &EmitterBlueprint::startSize}, {"ENDSIZE", &EmitterBlueprint::endSize},
                 {"ROTATION", &EmitterBlueprint::initialRotation}, {"ROTATION_RATE", &EmitterBlueprint::rotationRate},
                 {"FRAMERATE", &EmitterBlueprint::frameRate}, {"TEXTURESELECTION", &EmitterBlueprint::textureSelection},
                 {"RAMPSELECTION", &EmitterBlueprint::rampSelection}};
  for (const auto& known : kCurves)
    if (n == known.name) return known.curve;
  return nullptr;
}
}  // namespace

void Particles::SetCurve(uint32_t emitter, const std::string& name, float height, float size) {
  Emitter* e = Find(emitter);
  const auto named = e ? CurveNamed(name) : nullptr;
  if (!named) return;
  EmitterCurve set;
  set.xRange = (e->blueprint->*named).xRange;
  set.keys.push_back({0, height, size});
  for (auto& have : e->curves)
    if (have.first == named) {
      have.second = set;
      return;
    }
  e->curves.emplace_back(named, set);
}

void Particles::ResizeCurve(uint32_t emitter, const std::string& name, float ticks) {
  Emitter* e = Find(emitter);
  const auto named = e ? CurveNamed(name) : nullptr;
  if (!named || !(ticks > 0) || !std::isfinite(ticks)) return;
  EmitterCurve* set = nullptr;
  for (auto& have : e->curves)
    if (have.first == named) set = &have.second;
  if (!set) set = &e->curves.emplace_back(named, e->blueprint->*named).second;
  const float by = set->xRange > 0 ? ticks / set->xRange : 1.0f;
  for (Vec3& key : set->keys) key.x *= by;
  set->xRange = ticks;
}

void Particles::Move(uint32_t emitter, Vec3 position, const Quat& orientation) {
  if (Emitter* e = Find(emitter)) {
    e->position = position;
    e->orientation = orientation;
  }
}

void Particles::Stop(uint32_t emitter) {
  if (Emitter* e = Find(emitter)) e->stopped = true;
}

bool Particles::EmitsOnlySeen(uint32_t emitter) const {  // [fxstill]
  auto it = index_.find(emitter);
  return it != index_.end() && emitters_[it->second].emitIfVisible;
}

bool Particles::Placed(uint32_t emitter, const Vec3* position, const Quat* orientation, const bool* hidden, bool jumped, float* farCutoff) {  // [fxlean]
  auto it = index_.find(emitter);
  if (it == index_.end()) return false;
  Emitter& e = emitters_[it->second];
  if (e.stopped) return false;
  e.left = false;  // [fxfar]
  if (position && orientation) {  // (Move)
    e.position = *position;
    e.orientation = *orientation;
    if (jumped) e.positionBefore = e.frameBefore = e.position;  // [fxstill]
  }
  if (hidden && e.hidden != *hidden) {  // (Hide)
    e.hidden = *hidden;
    e.positionBefore = e.frameBefore = e.position;
  }
  if (farCutoff) {  // [fxfar]
    // (may it be one of HotEmitters', which says where it is whether it throws or not? as long as its colour is not known: yes)
    const EmitterBlueprint& bp = *e.blueprint;
    const bool hot = (bp.blendMode == 2 || bp.blendMode == 3) && !bp.rampPath.empty() && !(bp.lifetime > 0 && bp.lifetime <= 30) && bp.warm != 0;
    *farCutoff = e.attached && e.emitIfVisible && e.pending.empty() && !hot ? e.lodCutoff : 0.0f;
  }
  return true;
}

void Particles::Left(uint32_t emitter) {  // [fxfar]
  auto it = index_.find(emitter);
  if (it != index_.end()) emitters_[it->second].left = true;
}

bool Particles::Running(uint32_t emitter) const {
  auto it = index_.find(emitter);
  return it != index_.end() && !emitters_[it->second].stopped;
}

// What an emitter throws out in one tick of its own time, as the original does it
// (docs/engine-answers.md, render 9): the curves are read at the emitter's age modulo its repeat
// time, each reading with its own random spread; so many particles a tick, the fraction carried on;
// with InterpolateEmission the tick's particles are spread over the tick, in time and along the
// emitter's way.
void Particles::Emit(Emitter* emitter, int tick) {
  const EmitterBlueprint& bp = *emitter->blueprint;
  auto curveTime = [&](float age) {
    if (emitter->repeatTime <= 0) return age;
    const float x = std::fmod(age, emitter->repeatTime);
    return x < 0 ? x + emitter->repeatTime : x;
  };
  float x = curveTime(static_cast<float>(tick));
  auto read = [&](const EmitterCurve& ofBlueprint) {
    const EmitterCurve* curve = &ofBlueprint;
    for (const auto& set : emitter->curves)  // (one a script set on this emitter takes the blueprint's place)
      if (&(bp.*set.first) == curve) {
        curve = &set.second;
        break;
      }
    float value, spread;
    curve->At(x, &value, &spread);
    return value + (Random() - 0.5f) * spread;
  };
  const float share = bp.keepAtLowQuality ? 1.0f : std::clamp(quality, 0.0f, 1.0f);
  float pool = 1;
  if (bp.aeonPool && aeonPoolLeft) {  // [aeonbuild] (below 0: the look was switched off in the running game, and its drops end)
    pool = aeonPoolLeft(emitter->position);
    if (pool >= 0) pool = emitter->aeonLeft = std::min(emitter->aeonLeft, pool);
    else pool = 0;
  }
  const float wanted = std::max(0.0f, read(bp.emitRate)) * share * pool * pool + emitter->carry;
  // ([lightcheck] a mod's rate of millions would stop the game; and what lives has an end, room_: rates and lifetimes together have none)
  const int whole = wanted > 0 ? static_cast<int>(std::min(wanted, 100000.0f)) : 0, count = std::min(whole, room_);
  room_ -= count;
  emitter->carry = wanted < 100000 ? wanted - static_cast<float>(whole) : 0;
  const double tickStart = emitter->started + static_cast<double>(tick) * kTick;
  const float scale = emitter->scale * emitter->trySize;
  const Vec3 forward = Rotate(emitter->orientation, {0, 0, 1});
  const bool animated = bp.frameCount > 1 || bp.stripCount > 1;
  for (int i = 0; i < count; ++i) {
    const float fraction = bp.interpolateEmission ? static_cast<float>(i) / static_cast<float>(count) : 0;
    x = curveTime(static_cast<float>(tick) + fraction);
    const float life = read(bp.particleLifetime) * kTick;
    if (!(life > 0)) continue;  // (no number too: it would live for ever)
    // where it starts: its place in the emitter's own frame, then anywhere on the emitter's disc
    // (a level disc, denser toward the middle)
    // ([emitahead] with it: thrown from where the emitter is, and moved to where it is at the birth: Release)
    const Vec3 origin = bp.interpolateEmission && !emitAhead ? Lerp(emitter->positionBefore, emitter->position, fraction) : emitter->position;
    Vec3 place{read(bp.xPos), read(bp.yPos), read(bp.zPos)};
    place.x *= pool, place.z *= pool;
    Vec3 position = origin + Rotate(emitter->orientation, place * scale);
    const float disc = read(bp.size) * scale * pool;
    if (disc != 0) {
      const Vec3 way = Normalize(Vec3{Random() - 0.5f, 0, Random() - 0.5f});
      position += way * ((Random() - 0.5f) * disc);
    }
    Vec3 direction = Vec3{read(bp.xDirection), read(bp.yDirection), read(bp.zDirection)} * scale;  // (not made unit length)
    if (bp.localVelocity) direction = Rotate(emitter->orientation, direction);
    Vec3 velocity = direction * (read(bp.velocity) / kTick);
    Vec3 acceleration = Vec3{read(bp.xAccel), read(bp.yAccel), read(bp.zAccel)} * scale;
    if (bp.localAcceleration) acceleration = Rotate(emitter->orientation, acceleration);
    if (bp.gravity) acceleration.y -= 0.02f;  // per tick squared
    acceleration = acceleration * (1 / (kTick * kTick));
    float rotation = read(bp.initialRotation) * (3.14159265f / 180);
    if (bp.alignToBone && !bp.alignRotation) {
      if (bp.flat) rotation = std::atan2(-forward.x, forward.z);  // lying flat, turned as the bone is
      else velocity = forward;                                    // standing along the bone, where it is
    }
    // the water's surface
    uint8_t snap = 0;  // ([emitahead] Pending::snap)
    if (haveWater_) {
      if (bp.onlyEmitOnWater) {
        if (groundHeight_ && groundHeight_(position.x, position.z) > waterLevel_) continue;
        position.y = waterLevel_ + 0.01f;
        snap = 1;
      } else if (bp.snapToWaterline) {
        if (bp.sortOrder < -101) position.y = std::min(position.y, waterLevel_ - 0.01f);
        else position.y = std::max(position.y, waterLevel_ + 0.01f);
        snap = bp.sortOrder < -101 ? 2 : 3;
      }
    }
    const float size0 = read(bp.startSize) * scale, size1 = read(bp.endSize) * scale;
    Particle p;
    p.position[0] = position.x;
    p.position[1] = position.y;
    p.position[2] = position.z;
    p.rotation = rotation;
    p.velocity[0] = velocity.x;
    p.velocity[1] = velocity.y;
    p.velocity[2] = velocity.z;
    p.rotationRate = read(bp.rotationRate) * (3.14159265f / 180) / kTick;
    p.acceleration[0] = acceleration.x;
    p.acceleration[1] = acceleration.y;
    p.acceleration[2] = acceleration.z;
    p.startTime = static_cast<float>(tickStart + static_cast<double>(fraction * kTick));
    p.lifetime = life;
    p.size = size0;
    p.sizeRate = (size1 - size0) / life;
    p.frameRate = read(bp.frameRate) / kTick;
    p.stripV = animated ? std::floor(read(bp.textureSelection)) / static_cast<float>(bp.stripCount) : 0;
    p.rampV = read(bp.rampSelection);  // (as it is: the ramp texture is read at this height, held at its edges)
    p.drag = bp.resistance ? std::max(0.0f, read(bp.resistanceCurve)) / kTick : 0;
    p.unused = bp.collideGround ? (groundHeight_ ? groundHeight_(position.x, position.z) : emitter->position.y) : 0;
    // [emitahead] (particles.h) one of an emitter that spreads its births over the tick waits for its moment
    if (emitAhead && bp.interpolateEmission) emitter->pending.push_back({p, emitter->position, snap, bp.collideGround});
    else emitter->set->particles.push_back(p);
  }
  emitter->positionBefore = emitter->position;
}

// [emitahead] (particles.h) What the emitter threw for moments up to `now` is born: each where the emitter is at its
// moment, between its places at the frame before (`before`: that frame's time) and at this one.
void Particles::Release(Emitter* emitter, double before, double now) {
  std::vector<Pending>& waiting = emitter->pending;
  const double span = now - before;
  size_t kept = 0;
  for (size_t i = 0; i < waiting.size(); ++i) {
    Pending& w = waiting[i];
    const double born = static_cast<double>(w.p.startTime);
    if (born > now) {
      // (still to come; one more than two ticks ahead is of a clock that has gone back, a replay's rewind: dropped)
      if (born <= now + 2 * static_cast<double>(kTick)) {
        if (kept != i) waiting[kept] = w;
        ++kept;
      }
      continue;
    }
    const float share = span > 1e-6 ? static_cast<float>(std::clamp((born - before) / span, 0.0, 1.0)) : 1.0f;
    const Vec3 at = Lerp(emitter->frameBefore, emitter->position, share);
    const Vec3 shift = at - w.from;
    if (shift.x != 0 || shift.y != 0 || shift.z != 0) {  // (an emitter that stands still: exactly as thrown)
      w.p.position[0] += shift.x;
      w.p.position[1] += shift.y;
      w.p.position[2] += shift.z;
      if (w.snap == 1) w.p.position[1] = waterLevel_ + 0.01f;
      else if (w.snap == 2) w.p.position[1] = std::min(w.p.position[1], waterLevel_ - 0.01f);
      else if (w.snap == 3) w.p.position[1] = std::max(w.p.position[1], waterLevel_ + 0.01f);
      if (w.collide) w.p.unused = groundHeight_ ? groundHeight_(w.p.position[0], w.p.position[2]) : at.y;
    }
    emitter->set->particles.push_back(w.p);
  }
  waiting.resize(kept);
}

float Particles::ShowsFor(const std::string& blueprint) {  // [heldworld] (particles.h)
  // (whose the emitter is, is not known yet, and in the remastered look a faction may play a blueprint of its own with
  // another lifetime: the longest of them all)
  float longest = 0;
  for (const char* faction : {"", "uef", "aeon", "cybran", "seraphim"}) {
    const EmitterBlueprint* bp = Blueprint(blueprint, faction);
    if (!bp->ok) continue;
    if (bp->lifetime < 0) return -1;
    longest = std::max(longest, bp->lifetime + bp->longestLife);
    if (!remastered) break;  // (one blueprint for all)
  }
  return longest;
}

void Particles::VolumeBorn(Vec3 at, float radius, double born, float seconds) {
  auto under = [&](Vec3 p, float slack) { return std::hypot(p.x - at.x, p.z - at.z) <= radius + 0.5f + slack; };
  bool any = false;  // (one under it, running yet or done already: a short one, a fire's puff of three ticks, may be)
  for (const Inside& i : inside_) {
    if (std::fabs(i.started - born) > seconds || !under(i.at, 0)) continue;
    any = true;
    if (Emitter* e = Find(i.id); e && !e->stopped) e->stopped = true;
    if (VolfxLog* log = VolfxLog::Get()) log->TakenBack(i.path, i.at, i.started);  // (MOHO64_DEBUG_VOLFX)
  }
  if (!any) return;
  // what they threw: the particles of such emitters started since a moment before the volume, under it (they start on
  // their emitter's disc, so a little farther out)
  for (Set* set : order_) {
    if (!set->blueprint->volumeInside) continue;
    for (Particle& p : set->particles)
      if (p.startTime >= static_cast<float>(born - seconds) - 0.05f && under({p.position[0], p.position[1], p.position[2]}, 2)) {
        p.lifetime = -1;
        KeptParticles<Particle>::Changed(&set->place, static_cast<size_t>(&p - set->particles.data()));  // [partkeep]
      }
  }
}

void Particles::Hide(uint32_t emitter, bool hidden) {
  Emitter* e = Find(emitter);
  if (!e || e->hidden == hidden) return;
  e->hidden = hidden;
  e->positionBefore = e->frameBefore = e->position;  // (seen again: it starts where it is, not along the way it came unseen)
}

// [restart] (particles.h)
// [deathtest] A blueprint as tried: its times stretched (its way and size the same), another colour (the shader's), its ramp stronger or weaker.
// The emitter's size is Emitter::trySize.
const EmitterBlueprint* Particles::Tried(const EmitterBlueprint* bp, const Try& t) {
  if (t.time == 1 && t.strength == 1 && t.count == 1 && t.speed == 1 && !t.colored) return bp;
  std::unique_ptr<EmitterBlueprint>& made = tried_[bp];
  if (made) return made.get();
  made = std::make_unique<EmitterBlueprint>(*bp);
  EmitterBlueprint& b = *made;
  auto times = [](EmitterCurve* c, float by) {
    for (Vec3& key : c->keys) key.y *= by, key.z *= by;
  };
  if (t.time != 1) {
    const float slow = 1 / std::max(t.time, 0.01f);
    if (b.lifetime > 0) b.lifetime *= t.time;
    b.repeatTime *= t.time;
    b.longestLife *= t.time;
    b.lightSeconds *= t.time;
    for (EmitterCurve* c : {&b.xDirection, &b.yDirection, &b.zDirection, &b.emitRate, &b.particleLifetime, &b.velocity, &b.xAccel, &b.yAccel, &b.zAccel, &b.xPos, &b.yPos, &b.zPos, &b.size,
                            &b.startSize, &b.endSize, &b.initialRotation, &b.rotationRate, &b.frameRate, &b.textureSelection, &b.rampSelection, &b.resistanceCurve}) {
      c->xRange *= t.time;
      for (Vec3& key : c->keys) key.x *= t.time;
    }
    times(&b.particleLifetime, t.time);
    for (EmitterCurve* c : {&b.emitRate, &b.velocity, &b.rotationRate, &b.frameRate, &b.resistanceCurve}) times(c, slow);
    for (EmitterCurve* c : {&b.xAccel, &b.yAccel, &b.zAccel}) times(c, slow * slow);
  }
  if (t.count != 1) times(&b.emitRate, t.count);
  if (t.speed != 1) times(&b.velocity, t.speed);
  b.lightStrength *= t.strength;
  b.refractionScale *= t.strength;
  b.sixWayEmission *= t.strength;
  if (t.colored) {
    const float most = std::max({t.color.x, t.color.y, t.color.z});
    b.tryColor = most > 0 ? t.color * (1 / most) : Vec3{1e-4f, 1e-4f, 1e-4f};  // (black: hardly any light)
  }
  if (t.strength == 1) return made.get();
  const bool adds = b.blendMode == 2 || b.blendMode == 3;
  DdsImage image;
  std::vector<uint8_t> pixels;
  std::string error;
  const auto file = b.rampPath.empty() ? std::optional<std::string>() : vfs_->ReadFile(EffectFile(*vfs_, b.rampPath, remastered));
  if (!file || !ParseDds(*file, &image, &error) || !DecodeRgba(image, 0, &pixels) || image.width <= 0) {  // (no ramp: white)
    image.width = image.height = 1;
    pixels.assign(4, 255);
  }
  std::vector<float> ramp(pixels.size());
  for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
    float c[4];
    for (size_t k = 0; k < 4; ++k) c[k] = static_cast<float>(pixels[i + k]) / 255;
    for (size_t k = 0; k < 3 && adds; ++k) c[k] *= t.strength;
    if (!adds) c[3] = std::min(c[3] * t.strength, 1.0f);
    std::copy(c, c + 4, &ramp[i]);
  }
  gfx::TextureDesc td;
  td.width = image.width, td.height = image.height;
  td.format = gfx::Format::RGBA32F;
  td.data = ramp.data(), td.dataSize = ramp.size() * sizeof(float);
  if (const gfx::Texture made32 = device_->CreateTexture(td)) b.ramp = made32, triedRamps_.push_back(made32);
  return made.get();
}

void Particles::SetTries(const std::unordered_map<std::string, Try>& tries) {
  Clear();
  for (const auto& t : tried_) {
    const auto set = sets_.find(t.second.get());
    if (set == sets_.end()) continue;
    order_.erase(std::remove(order_.begin(), order_.end(), set->second.get()), order_.end());
    kept_.Drop(&set->second->place);  // [partkeep]
    sets_.erase(set);
  }
  tried_.clear();
  for (gfx::Texture t : triedRamps_) device_->Destroy(t);
  triedRamps_.clear();
  tries_ = tries;
}

Particles::~Particles() {  // [keepdefault]
  if (cardBuffer_ && device_) device_->Destroy(cardBuffer_);
}

void Particles::Clear() {
  emitters_.clear();
  index_.clear();
  for (auto& s : sets_) s.second->particles.clear(), kept_.Drop(&s.second->place);  // ([partkeep])
  keptGivenUp_ = false;
  inside_.clear();
  puffs_.clear();
  flashes.clear();
  liveParticles = liveEmitters = quietEmitters = 0;
  seed_ = 0x2545f491u;  // (as at first: a game begun again throws as it threw)
  now_ = 0;
}

void Particles::Update(double now, const View* view) {
  const auto t0 = std::chrono::steady_clock::now();
  const double nowBefore = now_;  // [emitahead] (the frame before's time)
  now_ = now;
  gathered_ = false;  // (a new frame: what was gathered for the last one is old)
  quietEmitters = 0;
  flashes.erase(std::remove_if(flashes.begin(), flashes.end(), [now](const Flash& f) { return now - f.born > f.seconds || now < f.born - 1; }),
                flashes.end());
  puffs_.erase(std::remove_if(puffs_.begin(), puffs_.end(), [now](const Puff& p) { return now - p.born > kPuffSeconds || now < p.born - 1; }),
               puffs_.end());
  room_ = std::max(kMostLiving - liveParticles, 0);
  for (Emitter& e : emitters_) {
    // every whole tick of the emitter's own time that has begun, up to its lifetime
    const int due = static_cast<int>((now - e.started) / kTick) + 1;
    const int last = e.lifetime < 0 || e.lifetime >= static_cast<float>(due) ? due : std::max(1, static_cast<int>(std::ceil(e.lifetime)));  // (a lifetime past any whole number: for ever)
    // one that is behind makes up only its last ticks: at most 24, and no more than a particle lives
    const int makeUp = static_cast<int>(std::ceil(std::min(24.0f, e.blueprint->longestLife)));
    if (last - e.ticksDone > makeUp + 1) e.ticksDone = last - makeUp - 1;
    if (e.hidden) {  // what it hangs on is not seen: nothing now, and nothing made up later
      ++quietEmitters;
      e.ticksDone = last;
      e.pending.clear();  // [emitahead] (nor what it threw for moments still to come)
      e.frameBefore = e.position;
      if (e.lifetime >= 0 && due > last) e.stopped = true;
      continue;
    }
    if (view && e.emitIfVisible && e.ticksDone < last) {
      const float margin = 8 * std::max(1.0f, e.scale);  // how far its particles may be from it and still be seen
      const Vec3 r{margin, margin, margin};
      // ([fxcutoff] by the original's measure: the view's width at its depth, times the camera's LOD scale; View::CutoffMeasure)
      auto unseenBy = [&](const View& v) {
        const bool tooFar = e.attached && e.lodCutoff > 0 && v.CutoffMeasure(e.position) > e.lodCutoff;
        return tooFar || !v.BoxVisible(e.position - r, e.position + r);
      };
      bool unseen = unseenBy(*view);
      if (unseen && !frameViews.empty()) {  // [views] (by none of the frame's)
        for (size_t k = 0; unseen && k < frameViews.size(); ++k) unseen = unseenBy(frameViews[k]);
        // (MOHO64_DEBUG_VIEWS=1 says each emitter that this view alone would have stopped for good just now)
        static const bool say = std::getenv("MOHO64_DEBUG_VIEWS") != nullptr;
        const bool first = e.blueprint->createIfVisible && e.ticksDone == 0, ranOut = e.lifetime >= 0 && due > last;
        if (say && !unseen && (first || ranOut))
          printf("render: particles: [views] an emitter at %.1f %.1f %.1f kept: another view of the frame sees it (%s)\n", e.position.x, e.position.y, e.position.z,
                 first ? "CreateIfVisible, never seen by this view" : "its time ran out unseen by this view");
      }
      if (unseen) {
        ++quietEmitters;
        if (e.blueprint->createIfVisible && e.ticksDone == 0) e.stopped = true;  // never seen: never there
        if (e.lifetime >= 0 && due > last) e.stopped = true;                     // its time ran out unseen
        if (!e.pending.empty()) Release(&e, nowBefore, now);  // [emitahead] (what it threw while seen)
        e.frameBefore = e.position;
        continue;  // (its ticks wait; the last of them are made up when it is seen again)
      }
    }
    if (e.left && view && e.emitIfVisible && e.ticksDone < last) {  // [fxfar] (seen after all, but not where it stands now: Left)
      ++quietEmitters;
      if (!e.pending.empty()) Release(&e, nowBefore, now);
      e.frameBefore = e.position;
      continue;
    }
    while (!e.stopped && e.ticksDone < last) Emit(&e, e.ticksDone++);
    // [emitahead] what is due of what it has thrown is born, where it is now; one whose own time is over stays until
    // its last are born (one stopped from outside, Stop, goes with this frame and what is not due with it)
    if (!e.pending.empty()) Release(&e, nowBefore, now);
    e.frameBefore = e.position;
    if (e.lifetime >= 0 && e.ticksDone >= last && due > last && e.pending.empty()) e.stopped = true;
  }
  if (std::any_of(emitters_.begin(), emitters_.end(), [](const Emitter& e) { return e.stopped; })) {
    emitters_.erase(std::remove_if(emitters_.begin(), emitters_.end(), [](const Emitter& e) { return e.stopped; }), emitters_.end());
    index_.clear();
    for (size_t i = 0; i < emitters_.size(); ++i) index_[emitters_[i].id] = i;
  }
  liveEmitters = static_cast<int>(emitters_.size());
  updateMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void Particles::Gather() {
  const auto t0 = std::chrono::steady_clock::now();
  gathered_ = true;
  if (keepOnCard && !keptGivenUp_ && device_->IndirectDraws() && GatherKept()) {  // [partkeep]
    drawn_ = cardBuffer_;
    gatherMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return;
  }
  drawn_ = buffer_;
  if (static const bool check = std::getenv("MOHO64_DEBUG_PARTKEEP") != nullptr; check && keepOnCard && ++keptNot_ % 200 == 1)
    printf("PARTKEEP not kept: %llu frames so far%s\n", static_cast<unsigned long long>(keptNot_), keptGivenUp_ ? ", given up" : "");
  if (keeping_) {  // (what lies on the card is no longer followed)
    keeping_ = false;
    if (!keepOnCard && cardBuffer_) {  // [keepdefault] (switched off: its buffer let go of, made again if it is switched on)
      device_->Destroy(cardBuffer_);
      cardBuffer_ = {};
    }
    for (Set* set : order_) set->place = {};
  }
  // drop what is over, and gather the rest in one buffer, set after set
  // [gatherpool] in two goes, each on the work pool when there is much of it: every set's own over ones dropped; then, the
  // sets' places in the buffer known, all of it written straight into the card's memory (from far above a full battle there
  // are 250,000 particles, 20 MB: copied twice on one thread before)
  const float now = static_cast<float>(now_);
  size_t kept = 0;
  for (const Set* set : order_) kept += set->particles.size();
  const int threads = gatherThreads > 0 ? gatherThreads : Jobs::Shared().Workers() + 1;
  const bool pool = threads > 1 && kept >= 8192;
  // (the sets taken one by one by whichever thread is free: they differ a thousandfold in size)
  auto each = [&](const std::function<void(size_t)>& one) {
    if (!pool) {
      for (size_t i = 0; i < order_.size(); ++i) one(i);
      return;
    }
    std::atomic<size_t> next{0};
    Jobs::Shared().Run(threads, [&](int) {
      for (size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < order_.size();) one(i);
    });
  };
  each([&](size_t i) {
    std::vector<Particle>& ps = order_[i]->particles;
    ps.erase(std::remove_if(ps.begin(), ps.end(), [now](const Particle& p) { return now - p.startTime >= p.lifetime; }), ps.end());
  });
  spans_.clear();
  bending_ = false;
  size_t total = 0;
  for (const Set* set : order_) {
    spans_.push_back({total * (sizeof(Particle) / 16), set->particles.size()});
    if (!set->particles.empty() && set->blueprint->blendMode == 5) bending_ = true;
    total += set->particles.size();
  }
  liveParticles = static_cast<int>(total);
  if (total) {
    if (char* to = static_cast<char*>(device_->WriteBuffer(buffer_, static_cast<uint32_t>(total * sizeof(Particle))))) {
      // (the copying cut by bytes: one set may hold most of it)
      const size_t runs = pool ? static_cast<size_t>(threads) : 1, share = (total + runs - 1) / runs;
      auto copy = [&](size_t run) {
        const size_t from = std::min(total, run * share), until = std::min(total, from + share);
        for (size_t i = 0; i < order_.size(); ++i) {
          const size_t first = spans_[i].first / (sizeof(Particle) / 16), last = first + spans_[i].second;
          const size_t a = std::max(from, first), b = std::min(until, last);
          if (a < b) std::memcpy(to + a * sizeof(Particle), order_[i]->particles.data() + (a - first), (b - a) * sizeof(Particle));
          if (last >= until) break;
        }
      };
      if (pool) Jobs::Shared().Run(static_cast<int>(runs), [&](int k) { copy(static_cast<size_t>(k)); });
      else copy(0);
    }
  }
  gatherMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// [partkeep] (kept_particles.h) Gather with the particles on the card: each set's place there, and the newborn sent. False:
// it cannot be done (no buffer, too many); everything is then gathered as without it.
bool Particles::GatherKept() {
  static const bool check = std::getenv("MOHO64_DEBUG_PARTKEEP") != nullptr;
  keptSets_.clear();
  for (Set* set : order_) keptSets_.push_back({&set->particles, &set->place});
  if (!keeping_) kept_.Reset(keptSets_, cardBuffer_ ? kept_.capacity : 0);
  keeping_ = true;
  const float now = static_cast<float>(now_);
  if (check) {  // (the particles that live, as the old way finds them, before Step may touch them)
    keptBefore_.assign(order_.size(), {});
    for (size_t i = 0; i < order_.size(); ++i)
      for (const Particle& p : order_[i]->particles)
        if (!KeptParticles<Particle>::Over(p, now)) keptBefore_[i].push_back(p);
  }
  for (int tries = 0; !kept_.Step(keptSets_, now, &keptSend_); ++tries) {
    // (a larger buffer; the old one is let go of once the frames that read it are done)
    if (cardBuffer_) device_->Destroy(cardBuffer_);
    cardBuffer_ = {};
    // ([keepdefault] and no larger than a shader may be given whole: Vulkan's maxStorageBufferRange, 128 MB on some cards)
    if (tries < 2 && kept_.capacity <= KeptParticles<Particle>::kMost &&
        static_cast<uint64_t>(kept_.capacity) * sizeof(Particle) <= device_->MostShaderBufferBytes()) {
      gfx::BufferDesc bd;
      bd.kind = gfx::BufferKind::Card;
      bd.stride = 16;
      bd.size = kept_.capacity * static_cast<uint32_t>(sizeof(Particle));
      bd.blank = true;  // (only what was sent is drawn)
      cardBuffer_ = device_->CreateBuffer(bd);
    }
    if (!cardBuffer_) {
      kept_.Reset(keptSets_, 0);
      keptGivenUp_ = true;  // (not tried again each frame: a large buffer each time)
      fprintf(stderr, "render: the particles are not kept on the card (too many, or no room for them there)\n");
      return false;
    }
    kept_.Reset(keptSets_, kept_.capacity);
    if (check) keptCheck_.assign(kept_.capacity, Particle{});
  }
  keptRanges_.clear();
  for (const auto& r : keptSend_)
    keptRanges_.push_back({r.to * static_cast<uint32_t>(sizeof(Particle)), static_cast<uint32_t>(r.count * sizeof(Particle)), r.from});
  if (!device_->UpdateBufferRanges(cardBuffer_, keptRanges_.data(), keptRanges_.size())) {
    kept_.Reset(keptSets_, kept_.capacity);
    return false;
  }
  spans_.clear();
  bending_ = false;
  size_t total = 0;
  for (const Set* set : order_) {
    const size_t many = set->particles.size() - set->place.over;
    spans_.push_back({(set->place.first + set->place.over) * (sizeof(Particle) / 16), many});
    if (many && set->blueprint->blendMode == 5) bending_ = true;
    total += many;
  }
  liveParticles = static_cast<int>(total);
  if (check) CheckKept();
  return true;
}

// [partkeep] (checks) What was sent laid into a copy of the card's buffer, and each set's stretch of it held against the
// particles of the set that lived before Step: all of them there, in their order, to the byte, and no other. (What the card
// makes of it - the copies, the draws, the shader - only pictures show.)
void Particles::CheckKept() {
  const float now = static_cast<float>(now_);
  for (const auto& r : keptSend_) std::copy(r.from, r.from + r.count, keptCheck_.begin() + r.to), keptSent_ += r.count;
  for (size_t i = 0; i < order_.size(); ++i) {
    const std::vector<Particle>& ps = keptBefore_[i];
    size_t n = 0;
    bool same = true;
    for (size_t k = 0; k < spans_[i].second && same; ++k) {
      const Particle& p = keptCheck_[spans_[i].first / (sizeof(Particle) / 16) + k];
      if (KeptParticles<Particle>::Over(p, now)) continue;
      same = n < ps.size() && std::memcmp(&p, &ps[n], sizeof p) == 0;
      ++n, ++keptLive_;
    }
    if ((!same || n != ps.size()) && ++keptFaults_ <= 20) printf("PARTKEEP differs: frame %llu, set %zu\n", static_cast<unsigned long long>(keptFrames_), i);
  }
  if (++keptFrames_ % 200 == 0)
    printf("PARTKEEP %llu frames: %.0f live, %.0f sent a frame, room for %u; %llu sets differ\n", static_cast<unsigned long long>(keptFrames_),
           static_cast<double>(keptLive_) / static_cast<double>(keptFrames_), static_cast<double>(keptSent_) / static_cast<double>(keptFrames_), kept_.capacity,
           static_cast<unsigned long long>(keptFaults_));
}

void Particles::Draw(const View& view, gfx::Texture sceneDepth, float zNear) {
  // (lit smoke's pipelines made in the first frame it is on, smoke or not: made when the first smoke rose, they held
  // up that frame of a fight by a tenth of a second or so)
  if (litSmoke) LitReady();
  const auto t0 = std::chrono::steady_clock::now();
  if (!gathered_) Gather();  // (unless the smoke's shadow pass did it already this frame)
  gathered_ = false;
  if (!liveParticles) {
    cpuMs = cpuMs * 0.95f + updateMs_ * 0.05f;
    return;
  }
  DrawSets(view, 0, {}, sceneDepth, zNear);
  const float ms = updateMs_ + gatherMs_ + std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  cpuMs = cpuMs == 0 ? ms : cpuMs * 0.95f + ms * 0.05f;
}

// Whether a set's particles cover what is behind them as smoke and dust do (lit smoke: lit as a volume; the smoke's
// shadow: they cast it): covering or darkening, not adding light or bending, and not lying flat (a ring on the
// water, the original's dark patch under an explosion, which is its shadow already).
bool Particles::Smoky(const EmitterBlueprint& bp, bool darkening) {
  const bool covers = bp.blendMode == 0 || bp.blendMode == 4 || (darkening && bp.blendMode == 1);
  return covers && !(bp.flat && !bp.alignRotation);
}

// [cardfade] Whether a set's cards fade at their sides: those that face the eye (what lies flat, or is stretched along its way, is
// cut where it was drawn to be), that neither darken nor bend, and whose texture's smoke is cut off there (each texture measured once).
bool Particles::FadesAtSides(const EmitterBlueprint& bp) {
  if (bp.cutAtSides < 0) {
    bp.cutAtSides = 0;
    if (!bp.alignRotation && !bp.alignToBone && !bp.flat && bp.blendMode != 1 && bp.blendMode != 5) {
      const auto [known, fresh] = cutTextures_.try_emplace(bp.textureFile + "|" + std::to_string(bp.frameCount) + "|" + std::to_string(bp.stripCount), false);
      if (fresh) known->second = CutAtSides(*vfs_, bp.textureFile, bp.frameCount, bp.stripCount);
      bp.cutAtSides = known->second ? 1 : 0;
    }
  }
  return bp.cutAtSides == 1;
}

void Particles::DrawSmokeShadow(const View& sunView) {
  if (!gathered_) Gather();
  if (!liveParticles || !LitReady()) return;
  DrawSets(sunView, 2, {}, {}, 0);
}

void Particles::HotEmitters(Vec3 near, size_t most, std::vector<Hot>* out) {
  out->clear();
  if (!rampGlow) return;
  for (const Emitter& e : emitters_) {
    const EmitterBlueprint& bp = *e.blueprint;
    if (e.stopped || e.hidden || (bp.blendMode != 2 && bp.blendMode != 3) || bp.rampPath.empty()) continue;
    if (bp.lifetime > 0 && bp.lifetime <= 30) continue;  // (a short burst: an explosion's, which throws a flash)
    if (bp.warm < 0) {  // (the first time: is its glow's colour, its ramp's times its texture's, that of something hot?)
      const Vec3 ramp = rampGlow(EffectFile(*vfs_, bp.rampPath, remastered));
      const Vec3 hue = TextureGlow(*vfs_, EffectFile(*vfs_, bp.texturePath, remastered));
      const Vec3 c{ramp.x * hue.x, ramp.y * hue.y, ramp.z * hue.z};
      bp.warm = c.x > 0.04f && c.x >= c.z * 1.4f && c.x >= c.y * 0.9f ? 1 : 0;
      bp.warmColor = c;
    }
    if (!bp.warm) continue;
    const float size = bp.largestSize * e.scale;
    if (size < 0.15f) continue;  // (a spark of a lamp)
    out->push_back({e.position, size, bp.warmColor, e.id, Length(e.position - e.positionBefore) > 0.6f, bp.fire});
  }
  if (out->size() > most) {
    std::nth_element(out->begin(), out->begin() + static_cast<std::ptrdiff_t>(most), out->end(),
                     [near](const Hot& a, const Hot& b) { return Length(a.position - near) < Length(b.position - near); });
    out->resize(most);
  }
}

bool Particles::PrepareHeat(const View& view) {
  heatCount_ = 0;
  if (!HeatReady()) return false;
  std::vector<Hot> hot;
  HotEmitters(view.eye, 128, &hot);
  heatRows_.clear();
  const float perPixel = 2 * std::tan(view.fovY * 0.5f) / static_cast<float>(std::max(view.height, 1));  // (world units a pixel at distance 1)
  auto add = [&](Vec3 at, float size, float strength, float seed) {
    const float away = Length(at - view.eye);
    // (far off, or a few pixels across: nothing a player would see bend)
    if (away > 220 || size < away * perPixel * 6 || strength < 0.02f || heatCount_ >= 384) return;
    if (!view.BoxVisible(at - Vec3{size * 1.5f, size, size * 1.5f}, at + Vec3{size * 1.5f, size * 3, size * 1.5f})) return;
    heatRows_.insert(heatRows_.end(), {at.x, at.y, at.z, size, strength, seed, 0, 0});
    ++heatCount_;
  };
  // (the hot air over a fire about as large as its flames, at most 3 units: a burning wreck's glow particles are larger
  // than its flames, and a patch as large as they are bent most of a close camera's picture)
  for (const Hot& h : hot) add(h.position, std::clamp(h.size, 0.3f, 3.0f), h.moving ? 0.5f : 1.0f, static_cast<float>(h.id % 97));
  for (const Puff& p : puffs_) {
    const float age = static_cast<float>(now_ - p.born) / kPuffSeconds;
    if (age < 0 || age >= 1) continue;
    // (a fresh explosion's hot air: it swells and fades over a second and a half)
    add(p.position, std::clamp(p.radius * 0.3f, 0.4f, 3.0f) * (1 + 0.6f * age), 1.3f * (1 - age) * (1 - age), static_cast<float>(p.born * 13.0));
  }
  if (!heatCount_) return false;
  device_->UpdateBuffer(heatBuffer_, heatRows_.data(), static_cast<uint32_t>(heatRows_.size() * sizeof(float)));
  return true;
}

void Particles::DrawHeat(const View& view, gfx::Texture behind, gfx::Texture sceneDepth, float zNear) {
  if (!heatCount_ || !behind) return;
  device_->SetPipeline(heatPipeline_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  const float constants[4] = {heatBend, zNear, heatRise, 0};
  device_->SetConstants(1, constants, sizeof constants);
  device_->SetShaderBuffer(heatBuffer_);
  device_->SetTexture(2, behind);
  device_->SetTexture(3, sceneDepth);
  device_->Draw(6, 0, static_cast<uint32_t>(heatCount_));
}

void Particles::DrawBending(const View& view, gfx::Texture behind, gfx::Texture sceneDepth, float zNear) {
  if (bending_ && behind) DrawSets(view, 1, behind, sceneDepth, zNear);
}

// [fxmirror] The particles as the water mirrors them, into the mirrored picture's pass (fx_mirror.h), before the scene's
// own Draw (which finds them gathered).
void Particles::DrawMirror(const View& mirrored, const FxMirror& mirror) {
  if (!gathered_) Gather();
  if (!liveParticles || !MirrorReady()) return;
  mirror_ = &mirror;
  DrawSets(mirrored, 3, {}, {}, 0);
  mirror_ = nullptr;
}

// The sets of the last Draw: those that bend what is behind them (`pass` 1), or all the others (0), or (2) those
// that cast the smoke's shadow, into its map; [fxmirror] or (3) those the water mirrors, into the mirrored picture
// (`view` the mirrored view): all but what bends or darkens what is behind it (neither has anything behind it there)
// and what lies flat (a ring on the water is no image in it).
void Particles::DrawSets(const View& view, int pass, gfx::Texture behind, gfx::Texture sceneDepth, float zNear) {
  const bool bending = pass == 1, shadow = pass == 2, mirror = pass == 3;
  const bool litNow = (pass == 0 || (mirror && mirrorLit_[0])) && litSmoke && LitReady();
  const float now = static_cast<float>(now_);
  const std::vector<std::pair<size_t, size_t>>& spans = spans_;
  // the camera's sideways and upward directions, from the rows of the view-projection matrix
  const Mat4& m = view.constants.viewProj;
  const Vec3 right = Normalize(Vec3{m.m[0][0], m.m[0][1], m.m[0][2]});
  // ([fxmirror] the mirrored view's rows are the camera's axes mirrored; a particle that faces the mirrored eye stands
  // the other way up for it, so that, mirrored, its top is at the bottom, as a flame's image in the water is)
  const Vec3 up = Normalize(Vec3{m.m[1][0], m.m[1][1], m.m[1][2]}) * (mirror ? -1.0f : 1.0f);
  int bound = -1;
  for (size_t i = 0; i < order_.size(); ++i) {
    if (!spans[i].second) continue;
    const EmitterBlueprint& bp = *order_[i]->blueprint;
    if (shadow ? !Smoky(bp, true) : (bp.blendMode == 5) != bending) continue;
    // 0 alpha, 1 darkening, 2 adding, 3 premultiplied ("modulate 2x inverse" is drawn as adding);
    // 4: bending what is behind it, laid over by its alpha
    const int kind = bending ? 4 : bp.blendMode == 1 ? 1 : (bp.blendMode == 2 || bp.blendMode == 3) ? 2 : bp.blendMode == 4 ? 3 : 0;
    if (mirror && (kind == 1 || (bp.flat && !bp.alignRotation))) continue;  // [fxmirror]
    // (lit smoke: covering sets drawn through the lit pipelines, numbered after the others)
    // (and six-way maps' sets always, in either look: their colours are light maps, which only the lit shader reads)
    const bool sixWay = (pass == 0 || (mirror && mirrorLit_[0])) && bp.sixWay && (kind == 0 || kind == 3) && LitReady();
    const bool litSet = sixWay || (litNow && (kind == 0 || kind == 3) && Smoky(bp, false));
    const int pipeline = shadow ? 6 : litSet ? 4 + (kind == 3 ? 1 : 0) : kind == 4 ? 0 : kind;
    if (pipeline != bound) {
      if (mirror)  // [fxmirror] (alpha, adding, premultiplied; lit smoke's two)
        device_->SetPipeline(litSet ? mirrorLit_[kind == 3 ? 1 : 0] : mirrorPipelines_[kind == 0 ? 0 : kind == 2 ? 1 : 2]);
      else
        device_->SetPipeline(shadow ? shadowPipeline_ : litSet ? litPipelines_[kind == 3 ? 1 : 0] : pipelines_[kind == 4 ? 0 : kind]);
      if (bending) device_->SetTexture(2, behind);
      if (mirror) mirror_->Bind();
      else if (!shadow) device_->SetTexture(3, sceneDepth);
      device_->SetConstants(0, &view.constants, sizeof view.constants);
      device_->SetShaderBuffer(drawn_);
      bound = pipeline;
    }
    // which of the original's vertex paths: Align, else AlignToBone (Flat with Flat), else Flat, else plain
    const float shape = bp.alignRotation ? 2.0f : bp.alignToBone ? (bp.flat ? 1.0f : 3.0f) : bp.flat ? 1.0f : 0.0f;
    // [cardfade] (what faces the eye alone: what lies flat, or is stretched along its way, is cut where it was drawn to be)
    float fadeOver = 0;
    if (cardFade > 0 && FadesAtSides(bp)) fadeOver = std::min(cardFade, 0.5f);
    const float constants[40] = {right.x, right.y, right.z, now,
                                 up.x, up.y, up.z, shape,
                                 static_cast<float>(spans[i].first), bp.frameCount > 1 || bp.stripCount > 1 ? 1.0f : 0.0f, static_cast<float>(kind),
                                 bp.status ? glow * std::max(statusLights, 0.0f)  // [statuslights]
                                 : bp.hoverExhaust ? glow * std::max(hoverExhaust, 0.0f) : glow,  // [hoverglow]
                                 1 / static_cast<float>(bp.frameCount), 1 / static_cast<float>(bp.stripCount), bp.resistance ? 1.0f : 0.0f, zNear,
                                 soften, bp.tryColor.x, bp.tryColor.y, bp.tryColor.z,  // [deathtest]
                                 bp.gridAnimate ? 1.0f : 0.0f, bp.gridLoop ? 1.0f : 0.0f,
                                 static_cast<float>(bp.frameCount * bp.stripCount), bp.frameBlend ? 1.0f : 0.0f,
                                 bp.normalPath.empty() ? 0.0f : 1.0f, bp.refractionScale, bp.collideGround ? 1.0f : 0.0f,
                                 bp.motion && bp.frameBlend ? bp.motionStrength : 0.0f,  // [motionblend]
                                 fadeOver, cardRound ? 1.0f : 0.0f,                                             // [cardfade]
                                 bp.harbourFoam ? 1 - std::clamp(harbourFoam, 0.0f, 1.0f)
                                 : bp.moveDust ? 1 - std::clamp(moveDust * (bp.kickDust ? kickDust : 1.0f), 0.0f, 1.0f) : 0.0f, 0,  // [wetdust]
                                            // [harbourfoam]
                                 // (lit smoke: lit as a volume; the smoke's shadow: how much it casts)
                                 litSet && litNow ? 1.0f : 0.0f, smokeDensity, smokeSmallLights, shadow ? 1.0f : 0.0f,
                                 // (six-way frames turned upright in the smoke's shadow too, so that it has their shape)
                                 sixWay || (shadow && bp.sixWay) ? 1.0f : 0.0f, bp.sixWayEmission,
                                 // ([smoke air light] lit by the air's own light too: lit smoke's sets, with the switch on)
                                 // ([dustnight] and how much of the night's: the ground's dust a share)
                                 litSet && litNow && airLight ? (bp.groundDust ? std::clamp(dustNight, 0.02f, 1.0f) : 1.0f) : 0.0f, 0};
    // (the unlit pipelines read the first 32)
    device_->SetConstants(1, constants, litSet || shadow ? sizeof constants : 32 * sizeof(float));
    device_->SetTexture(0, bp.texture);
    device_->SetTexture(1, bp.ramp);
    device_->SetTexture(4, bp.normals);
    if (sixWay) device_->SetTexture(5, bp.sixWay);
    device_->SetTexture(6, bp.motion ? bp.motion : textures_->Black());  // [motionblend]
    device_->Draw(6, 0, static_cast<uint32_t>(spans[i].second));
  }
}

}  // namespace render
