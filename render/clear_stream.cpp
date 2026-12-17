// [clearstream] (clear_stream.h)
#include "clear_stream.h"

#include <cstdio>
#include <vector>

#include "log_print.h"  // [logsink]

namespace render {

namespace {

struct Edit {
  const char* anchor;
  std::string with;
};

// the functions, before the water's own
constexpr char kHelpersAt[] = "// [streamjoin] Another ribbon's water (the join `j`) at `p`:";
constexpr char kHelpers[] = R"hlsl(// [clearstream] How deep the water looks, world units of the sea's clear water a unit of the ribbon's bed.
static const float kClearDeep = 2.0;
// Stones on the bed, `size` across: rgb their colour (about 1 on the whole), w how high the bed stands there (0 between
// them, 1 on a stone's top); finer than a pixel or two they go over into their mean. `lightFrom`: the sun's way, level.
float4 BedStones(float2 p, float size, float grain, float2 lightFrom) {
  float shown = saturate(1.6 - grain / size * 2.2);
  if (shown <= 0) return float4(1, 1, 1, 0.5);
  float2 at = p / size, cell = floor(at);
  float best = 9, next = 9;
  float2 toward = 0, mine = 0;
  [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x) {
      float2 c = cell + float2(x, y);
      float2 d = c + 0.05 + 0.9 * float2(CloudHash(float3(c, 2.3)), CloudHash(float3(c, 8.9))) - at;
      float l = length(d) / lerp(0.55, 1.3, CloudHash(float3(c, 21.9)));  // (large ones and small ones)
      if (l < best) {
        next = best;
        best = l;
        toward = d;
        mine = c;
      } else {
        next = min(next, l);
      }
    }
  float top = smoothstep(0.02, 0.28, next - best) * smoothstep(0.75, 0.35, best);
  float kind = CloudHash(float3(mine, 5.1)), tone = CloudHash(float3(mine, 13.7));
  float3 stone = lerp(float3(0.92, 0.98, 1.05), float3(1.16, 1.02, 0.84), kind) * lerp(0.60, 1.45, tone * tone);
  top *= step(0.28, CloudHash(float3(mine, 31.7)));  // (a place here and there is bare)
  float lit = 1 - clamp(dot(toward, lightFrom) * 0.9, -0.35, 0.35);  // (the side toward the light brighter)
  return float4(lerp(float3(1, 1, 1), stone * lit * lerp(0.45, 1.08, top), shown), lerp(0.5, top, shown));
}
// The bed, or the bank the water has left, at `p`: the ground's picture as gravel and stones in patches, in its own light.
float3 GravelOver(float3 ground, float2 p, float grain, float2 lightFrom, float most) {
  p += (float2(CloudNoise(float3(p * 1.9, 3.1)), CloudNoise(float3(p * 1.9, 7.7))) - 0.5) * 0.35;  // (in no rows)
  float patches = CloudNoise(float3(p * 0.7, 6.4)) * 0.6 + CloudNoise(float3(p * 2.3, 2.2)) * 0.4;
  float4 coarse = BedStones(p * float2(1, 1.15), 0.27, grain, lightFrom), small = BedStones(p + 3.7, 0.10, grain, lightFrom);
  float big = smoothstep(0.50, 0.62, patches) * smoothstep(0.15, 0.6, coarse.w);
  float3 stones = lerp(small.rgb, coarse.rgb, big);
  float silt = smoothstep(0.50, 0.34, patches);  // (finer, darker ground between the gravel)
  float3 gravel = dot(ground, float3(0.30, 0.59, 0.11)) * float3(1.95, 1.80, 1.50) * stones * lerp(1, 0.70, silt);
  return lerp(ground, gravel, most * lerp(0.85, 0.35, silt));
}
// The current's strands: long swells and threads on the water drawn out along the flow. 0..1, about a half. q: across, downstream.
float StrandAt(float2 q, float2 offsets, float w, float grain) {
  float shown = saturate(1.5 - grain * 2.4);
  float2 a = q - float2(0, offsets.x), b = q - float2(0, offsets.y) + float2(4.7, 9.1);
  float broad = CloudNoise(float3(a * float2(1.9, 0.42), time * 0.10)) * w + CloudNoise(float3(b * float2(1.9, 0.42), time * 0.10)) * (1 - w);
  float thin = CloudNoise(float3(a * float2(5.6, 0.9), time * 0.17)) * w + CloudNoise(float3(b * float2(5.6, 0.9), time * 0.17)) * (1 - w);
  return 0.5 + ((broad - 0.5) * 0.6 + (thin - 0.5) * 0.4 * shown) / max(sqrt(w * w + (1 - w) * (1 - w)), 0.5);
}
// The shore with tongues and bays: each bank its own (side -1..1, going over from one to the other across the middle), the water
// never wider than its ribbon.
float ShoreBays(float downstream, float side, float halfW) {
  float2 bay = float2(CloudNoise(float3(downstream * 0.42, -9.0, 4.2)), CloudNoise(float3(downstream * 0.42, 9.0, 4.2)));
  float2 tongue = float2(CloudNoise(float3(downstream * 1.7, -7.0, 8.8)), CloudNoise(float3(downstream * 1.7, 7.0, 8.8)));
  float2 bank = -min(0.45, halfW * 0.34) * saturate(bay * 1.5 - 0.35) - min(0.16, halfW * 0.14) * tongue;
  return lerp(bank.x, bank.y, side * 0.5 + 0.5);
}

)hlsl";

// 8: the banks
constexpr char kWaverWas[] = "  float waver = ShoreWaver(downstream, sideOf, halfW);\n";
constexpr char kWaver[] = "  float waver = ShoreWaver(downstream, sideOf, halfW) + ShoreBays(downstream, clamp(across / halfW * 3, -1, 1), halfW);  // [clearstream]\n";
constexpr char kOtherWas[] = "  inside = best + ShoreWaver(at.w, dot(p.xz - at.xy, more.zw) >= 0 ? 1 : -1, halfW) - (1 - ends * (2 - ends)) * halfW;\n";
constexpr char kOther[] =
    "  float otherSide = dot(p.xz - at.xy, more.zw) >= 0 ? 1 : -1;  // [clearstream]\n"
    "  inside = best + ShoreWaver(at.w, otherSide, halfW) + ShoreBays(at.w, clamp(dot(p.xz - at.xy, more.zw) / halfW * 3, -1, 1), halfW) - (1 - ends * (2 - ends)) * halfW;\n";
// (the bank the water has drawn back from is wet gravel, out to the ribbon's edge and a little over it)
constexpr char kWetWas[] = "  float3 sheenDir = reflect(toPixel, up);\n";
constexpr char kWet[] = R"hlsl(  {  // [clearstream] a margin of changing width, mottled as ground dries
    float width = 0.16 + 0.34 * CloudNoise(float3(i.world.xz * 0.9, 2.9));
    float damp = saturate(1 + inside / width);
    // (gravel it has washed out lies along its edge, over the ground's own picture)
    float washed = smoothstep(-0.55, -0.05, inside + (CloudNoise(float3(i.world.xz * 1.3, 5.5)) - 0.5) * 0.5) * saturate((halfW + kWetBank - abs(across)) / 0.2) * smoothstep(0, 0.6, damp);
    float3 bankAt = WorldAt(i.position.xy, depthBehind);
    washed *= saturate(1.5 - abs(bankAt.y - GroundAt(bankAt.xz)) * 12);  // (not over what lies or stands there)
    [branch] if (inside < 0.25 && washed > 0)
      straight = GravelOver(straight * 0.8, i.world.xz, grain, normalize(sunDirection.xz + 1e-5) * (saturate(sunDirection.y * 3) * shadow), washed * 0.9);
    wet = damp * lerp(0.55, 1, CloudNoise(float3(i.world.xz * 6.1, 1.8))) * saturate((halfW + kWetBank - abs(across)) / 0.12);
  }
  float3 sheenDir = reflect(toPixel, up);
)hlsl";

// 4: the current
constexpr char kFlowWas[] = "  // the surface: as steep as the stream runs; the ripples carried downstream on it, rougher where it runs fast\n";
constexpr char kFlow[] = R"hlsl(  // [clearstream] faster where it is narrow or shallow, slower in its pools and along the banks
  speed = min(speed * clamp(1.25 / (halfW + 0.35), 0.7, 1.7) * lerp(0.7, 1.25, saturate(1 - abs(across) / halfW)) * 1.6, 2.6);
  FlowLayers(speed, offsets, w);
  // the surface: as steep as the stream runs; the ripples carried downstream on it, rougher where it runs fast
)hlsl";
constexpr char kChopWas[] = "  // near the eye: a finer chop, drifting\n";
constexpr char kChop[] = R"hlsl(  // [clearstream] the strands, and over the shallows swells that stand where the bed makes them, crossing the stream
  float strand = StrandAt(q, offsets, w, grain);
  float shoal = saturate(1 - bedDepth / max(0.16 * halfW, 0.05)) * saturate(inside / 0.15);
  {
    const float e = 0.12;
    float2 rise = float2(StrandAt(q + float2(e, 0), offsets, w, grain), StrandAt(q + float2(0, e), offsets, w, grain)) - strand;
    tilt += rise / e * float2(0.10, 0.16) * (0.6 + 0.8 * saturate(speed));
    float swell = q.y * 5.2 + CloudNoise(float3(q * float2(1.3, 0.6), 3.3)) * 9 - time * 0.4;
    tilt.y += sin(swell) * (0.05 + 0.10 * saturate(slope * 3)) * (0.25 + 0.75 * shoal) * saturate(1.5 - grain * 3);
  }
  // near the eye: a finer chop, drifting
)hlsl";
constexpr char kMuchWas[] = "  float much = min(0.05 + rough * 0.45";
constexpr char kMuch[] = "  color *= 1 + (strand - 0.5) * 1.1 * saturate(inside / 0.2);  // [clearstream] (the current seen from above: its strands lighter and darker)\n"
                         "  float much = min(-0.12 + 0.30 * shoal * saturate(speed * 1.2 - 0.35) + rough * 0.45";

// 2: the bed
constexpr char kBedWas[] = "  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb * 0.7;  // (a wet bed is darker)\n";
constexpr char kBed[] = R"hlsl(  float3 under = behind.SampleLevel(samplerLinearClamp, bent, 0).rgb * 0.7;  // (a wet bed is darker)
  {  // [clearstream] gravel and stones in patches over the map's ground (not over what else lies or stands there), in its light
    float3 bedAt = WorldAt(i.position.xy, depthBehind);
    float ground = saturate(1.5 - abs(bedAt.y - GroundAt(bedAt.xz)) * 12);
    [branch] if (ground > 0) {
      float2 p = bedAt.xz + toPixel.xz / max(-toPixel.y, 0.35) * (0.7 * bedDepth) - N.xz * (bedDepth * 0.5);
      under = GravelOver(under, p, grain, normalize(sunDirection.xz + 1e-5) * (saturate(sunDirection.y * 3) * shadow), ground);
    }
  }
)hlsl";
constexpr char kNetWas[] = "  under *= 1 + net * 0.8 * saturate(bedDepth * 10) * exp(-bedDepth * 4) * shadow * saturate(sunDirection.y * 3);\n";
constexpr char kNet[] = R"hlsl(  // [clearstream] (drawn out along the current and carried by it, two sizes)
  float netFine = saturate(1.5 - grain * 9);
  {
    float2 a = (q - float2(0, offsets.x)) * float2(4.2, 2.3), b = (q - float2(0, offsets.y)) * float2(4.2, 2.3) + 5.5;
    float t = time * 0.5;
    float ridgeA = 1 - saturate(abs(CloudNoise(float3(a, t)) - CloudNoise(float3(a + 19.1, t))) * 5);
    float ridgeB = 1 - saturate(abs(CloudNoise(float3(b, t)) - CloudNoise(float3(b + 19.1, t))) * 5);
    net = lerp(0.18, pow(ridgeA * w + ridgeB * (1 - w), 3), netFine);
  }
  under *= 1 + (net * 1.5 - 0.22) * saturate(bedDepth * 8) * exp(-bedDepth * 1.5) * shadow * saturate(sunDirection.y * 3);
)hlsl";

// 1: the water
constexpr char kOpticsWas[] =
    "  float3 kept = exp(-through * 0.5 * float3(1 / 3.0, 1 / 8.0, 1 / 10.0)) * exp(-bedDepth * streamLook.y * 0.25);\n"
    "  float hidden = 1 - exp(-through / 4.0);\n"
    "  float3 own = lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), saturate(1 - exp(-through / 0.8)));\n";
constexpr char kOptics[] = R"hlsl(  // [clearstream] the sea's clear water (clear_water.h), a little greener: down along the sun's bent way, up along the eye's
  float waterOver = bedDepth * kClearDeep * (1 + 1.5 * weather.x);
  float wayDown = 1 / sqrt(1 - (1 - sunDirection.y * sunDirection.y) / 1.77);
  float3 kept = exp(-float3(0.30, 0.085, 0.095) * ((wayDown + 1 / max(cosOut, 0.2)) * waterOver));
  float hidden = 1 - exp(-waterOver / 6.5);
  float3 own = lerp(float3(0.040, 0.40, 0.34), float3(0.010, 0.105, 0.110), 1 - exp(-waterOver / 2.5));
)hlsl";

}  // namespace

bool ApplyClearStream(std::string* source, int bits) {
  if (!bits) return true;
  std::vector<Edit> edits;
  if (bits & 1) edits.push_back({kOpticsWas, kOptics});
  if (bits & 2) edits.push_back({kBedWas, kBed}), edits.push_back({kNetWas, kNet});
  if (bits & 4) edits.push_back({kFlowWas, kFlow}), edits.push_back({kChopWas, kChop}), edits.push_back({kMuchWas, kMuch});
  if (bits & 8) edits.push_back({kWaverWas, kWaver}), edits.push_back({kOtherWas, kOther}), edits.push_back({kWetWas, kWet});
  edits.push_back({kHelpersAt, std::string(kHelpers) + kHelpersAt});
  std::string s = *source;
  for (const Edit& e : edits) {
    const size_t at = s.find(e.anchor);
    if (at == std::string::npos || s.find(e.anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the clear streams: the shader's source is not as expected (at \"%.60s\"): left as it is\n", e.anchor);
      return false;
    }
    s.replace(at, std::char_traits<char>::length(e.anchor), e.with);
  }
  // (a map's own swift stretch has no wet margin: setons_astra_stream.cpp)
  const std::string margin = "abs(across)) / 0.12)";
  const std::string gravel = "smoothstep(0, 0.6, damp)";
  if ((bits & 8) && s.find("float swift=") != std::string::npos)
    for (const std::string& where : {margin, gravel}) s.insert(s.find(where) + where.size(), " * (1 - swift)");
  *source = s;
  return true;
}

}  // namespace render
