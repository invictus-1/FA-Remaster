// [streamice] (stream_ice.h)
#include "stream_ice.h"

#include <cstdio>
#include <string>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// the functions, before the water's own
constexpr char kIceWas[] = "// [streamjoin] Another ribbon's water (the join `j`) at `p`:";
constexpr char kIce[] = R"hlsl(// [streamice] How far a stream is frozen over (0..1): by the snow that lies, and not where it runs steep, here or round about
// (`around`: the steepest near by). seaInfo.y: 0 with the ice switched off.
float StreamFrozen(float slope, float around) {
  float come = saturate((weather.y - 0.3) / 0.35) * seaInfo.y;
  return come * (1 - smoothstep(0.14, 0.34, max(slope, around * 0.8)));
}
// A smooth noise over the plane: x its value (0..1), yz how it climbs along x and z (`k`: which one).
float3 IceNoise(float2 p, float k) {
  float2 c = floor(p), f = p - c;
  float2 u = f * f * (3 - 2 * f), du = 6 * f * (1 - f);
  float a = CloudHash(float3(c, k)), b = CloudHash(float3(c + float2(1, 0), k));
  float d = CloudHash(float3(c + float2(0, 1), k)), e = CloudHash(float3(c + float2(1, 1), k));
  return float3(lerp(lerp(a, b, u.x), lerp(d, e, u.x), u.y), du.x * lerp(b - a, e - d, u.y), du.y * lerp(d - a, e - b, u.x));
}
// The same drawn out along the wind: `size` its repeats a world unit along it and across.
float3 IceStreaks(float2 p, float2 size, float k) {
  const float2 wind = float2(0.83, 0.56);
  float3 n = IceNoise(float2(dot(p, wind), dot(p, float2(-wind.y, wind.x))) * size, k);
  float2 climb = n.yz * size;
  return float3(n.x, climb.x * wind + climb.y * float2(-wind.y, wind.x));
}
// [iceface] (Chris, 2026-12-29, of the first frozen streams: "very blurry, just flat") The ice at `p`: rgb its colour (of what falls
// on it), a how much of the water it covers; `snow`: how much of it lies under snow; `climb`: how the surface climbs along x
// and z. `in01`: 0 at the bank, 1 in the middle; `grain`: the ground one pixel covers. All of it in the world's own frame, so
// that it goes on over a join.
float4 StreamIceAt(float2 p, float in01, float frozen, float grain, out float snow, out float2 climb) {
  float broad = CloudNoise(float3(p * 0.55, 21.3)), mid = CloudNoise(float3(p * 1.9, 4.7));
  // it closes from the banks; the last of it, in the middle, closes in an uneven line
  float cover = smoothstep(0, 0.18, frozen * 1.65 - 0.15 - in01 * 0.75 - (broad - 0.5) * 0.7 - (mid - 0.5) * 0.3) * saturate(frozen * 8);  // (from nothing on)
  // snow blown over it: thick along the banks, in the middle drifts drawn out by the wind, with ragged edges, and bare ice
  // between them (each size left out as it comes near a pixel's)
  float3 a = IceStreaks(p, float2(0.9, 2.1), 3.1), b = IceStreaks(p, float2(3.3, 6.1), 5.7), c = IceStreaks(p, float2(12, 19), 8.9), d = IceStreaks(p, float2(43, 37), 9.7);
  float seenA = saturate(1.6 - grain * 3), seenB = saturate(1.6 - grain * 9), seenC = saturate(1.6 - grain * 26), seenD = saturate(1.6 - grain * 60);
  float drift = 0.96 - 0.72 * in01 + (broad - 0.5) * 1.3 + (mid - 0.5) * 0.6 + (a.x - 0.5) * (0.75 * seenA) + (b.x - 0.5) * (0.42 * seenB) + (c.x - 0.5) * (0.24 * seenC) + (d.x - 0.5) * (0.12 * seenD);
  float soft = 0.035 + min(grain * 3, 0.25);
  snow = smoothstep(0.5 - soft, 0.5 + soft, drift);
  climb = (a.yz * (0.05 * seenA) + b.yz * (0.011 * seenB) + c.yz * (0.0028 * seenC) + d.yz * (0.0011 * seenD)) * snow;
  climb += (a.yz * (0.75 * seenA) + b.yz * (0.42 * seenB)) * (0.16 * snow * (1 - snow));  // (the step from the ice up onto a drift)
  // the bare ice: dark water under it, clouded, frosted toward the drifts, with cracks, scratches and bubbles near by
  float clouded = CloudNoise(float3(p * 3.7, 13.1));
  float3 bare = lerp(float3(0.045, 0.075, 0.095), float3(0.13, 0.19, 0.23), clouded * clouded * 1.4);
  bare = lerp(bare, float3(0.30, 0.35, 0.39), smoothstep(0.12, 0.5, drift) * (0.35 + 0.65 * lerp(0.5, b.x, seenB)) * 0.75);
  float near = saturate(1.6 - grain * 22);
  [branch] if (near > 0 && snow < 1) {
    float2 bent = p + (float2(mid, clouded) - 0.5) * 0.5;
    float wide = 0.007 + grain * 0.4;
    float crackA = saturate(1 - abs(CloudNoise(float3(bent * 1.1, 31.9)) - 0.5) / wide);
    float crackB = saturate(1 - abs(CloudNoise(float3(bent * 2.6, 47.2)) - 0.5) / (wide * 1.6));
    float crack = max(crackA, crackB * 0.7) * near;
    float scratch = smoothstep(0.80, 0.92, IceStreaks(float2(p.y, p.x) + mid * 0.3, float2(1.6, 34), 12.3).x) * saturate(1.6 - grain * 48);
    float2 cell = floor(p * 7), in7 = p * 7 - cell - 0.5;
    float h = CloudHash(float3(cell, 17.9));
    float2 at = (float2(CloudHash(float3(cell, 23.1)), h * 7.3 - floor(h * 7.3)) - 0.5) * 0.6;
    float bubble = step(0.62, h) * (1 - smoothstep(0.05, 0.05 + 0.10 * h + grain * 7, length(in7 - at))) * near;
    bare = lerp(bare, float3(0.50, 0.55, 0.59), saturate(crack * 0.85 + scratch * 0.3 + bubble * 0.4));
  }
  // (the snow as light as the ground's beside it, which takes more of the sun and less of a clear sky's blue)
  float3 white = lerp(float3(1.23, 1.13, 1.02), float3(1.55, 1.49, 1.47), saturate(snowShade.x));
  if (skyZenith.w > 0.5) white = lerp(white, float3(1.14, 1.18, 1.17), saturate(skyHorizon.w));
  return float4(lerp(bare, SNOW_COLOUR * white, snow), cover);
}

// [streamjoin] Another ribbon's water (the join `j`) at `p`:)hlsl";

// how far it is frozen here, before what is laid beside and under the water
constexpr char kFrozenWas[] = "  if (share < 0.002) {\n";
constexpr char kFrozen[] =
    "  float frozen = StreamFrozen(slope, i.more.w);  // [streamice]\n"
    "  if (share < 0.002) {\n";

// the bank beside it: neither wet nor washed gravel (the ground's own snow lies there)
constexpr char kBankWas[] = "  float3 wetBank = ";
constexpr char kBank[] =
    "  wet *= 1 - frozen;  // [streamice]\n"
    "  float3 wetBank = ";
// (only in the clear streams' source: clear_stream.cpp, its banks)
constexpr char kWashedMaybeWas[] = "    [branch] if (inside < 0.25 && washed > 0)\n";
constexpr char kWashedMaybe[] =
    "    washed *= 1 - frozen;  // [streamice]\n"
    "    [branch] if (inside < 0.25 && washed > 0)\n";

// the surface: still
constexpr char kStillWas[] = "  N = normalize(N);\n";
constexpr char kStill[] = R"hlsl(  N = normalize(N);
  float4 ice = 0;  // [streamice]
  float iceSnow = 0;
  [branch] if (frozen > 0) {
    float2 iceClimb;
    ice = StreamIceAt(i.world.xz, saturate(inside / max(min(halfW, 1.6), 0.1)), frozen, grain, iceSnow, iceClimb);
    N = normalize(lerp(N, normalize(up + alongDir * slope - float3(iceClimb.x, 0, iceClimb.y)), ice.a));
  }
)hlsl";

// the ice over the water, its foam and the rain's rings; what the mirror and the glint take from `foam` they leave on it
constexpr char kLaidWas[] = "  color += light * (rings * 0.04);\n";
constexpr char kLaid[] = R"hlsl(  color += light * (rings * 0.04);
  [branch] if (ice.a > 0) {  // [streamice]
    // ([iceface] lit by how its surface leans: the sun, and the sky a little brighter on the sun's side)
    float3 leans = N - normalize(up + alongDir * slope);
    float side = dot(leans.xz, sunDirection.xz / max(length(sunDirection.xz), 0.1));
    float3 onIce = skyLight * clamp(1 + 1.3 * side, 0.5, 1.5) + sunLight * (saturate(sunDirection.y + dot(leans, sunDirection) * 1.5) * 0.6 * shadow);
    color = lerp(color, (onIce + lamps) * ice.rgb, ice.a);
    foam = lerp(foam, lerp(0.15, 0.95, iceSnow), ice.a);  // (bare ice mirrors the sky and the sun, snow does not)
  }
)hlsl";

// the white water: only where the stream runs on (its plume on the sea stays: that is the sea's)
constexpr char kWhiteWas[] = "  if (a <= 0.002) {\n";
constexpr char kWhite[] =
    "  if (!plume) a *= 1 - StreamFrozen(slope, i.more.w);  // [streamice]\n"
    "  if (a <= 0.002) {\n";

struct Piece {
  const char* anchor;
  const char* with;
  bool maybe;  // (its place is only in some of the sources)
};
const Piece kPieces[] = {{kIceWas, kIce, false},     {kFrozenWas, kFrozen, false}, {kBankWas, kBank, false},  {kWashedMaybeWas, kWashedMaybe, true},
                         {kStillWas, kStill, false}, {kLaidWas, kLaid, false},     {kWhiteWas, kWhite, false}};

}  // namespace

bool ApplyStreamIce(std::string* source) {
  std::string s = *source;
  for (const Piece& p : kPieces) {
    const size_t at = s.find(p.anchor);
    if (at == std::string::npos && p.maybe) continue;
    if (at == std::string::npos || s.find(p.anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the streams' ice: the shader's source is not as expected (at \"%.60s\"): left without it\n", p.anchor);
      return false;
    }
    s.replace(at, std::char_traits<char>::length(p.anchor), p.with);
  }
  *source = s;
  return true;
}

}  // namespace render
