// [clearwater] (clear_water.h)
#include "clear_water.h"

#include <cstdio>
#include <vector>

#include "log_print.h"  // [logsink]

namespace render {

namespace {

struct Edit {
  const char* anchor;
  std::string with;
};

// 1: in place of what the water takes from the bed and lays over it. (`hidden` is one number in the code after, the
// winter's and the hulls' rules work on it: the light that comes through and the light the water gives, a colour each, are
// given as their parts of it.)
constexpr char kOpticsWas[] =
    "  float3 kept = exp(-through * float3(1 / 3.0, 1 / 8.0, 1 / 10.0));\n"
    "  float hidden = 1 - exp(-through / 7.5);\n"
    "  float3 own = lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), saturate(1 - exp(-through / 5.0)));\n";
constexpr char kOptics[] = R"hlsl(  // [clearwater] the light's two ways: down along the sun's bent ray, up along the line of sight's
  const float3 kTake = float3(0.24, 0.072, 0.062);  // (lost a world unit of water: red soon, green and blue late)
  float wayDown = 1 / sqrt(1 - (1 - sunDirection.y * sunDirection.y) / 1.77);
  float wayUp = min(through / max(deepBent, 1e-3), 1 / sqrt(1 - (1 - toPixel.y * toPixel.y) / 1.77));
  float waterOver = min(deepBent, 60);
  // (what stands up off the bed, a rock, a pier, a hull under the surface, is met by the straight line of sight itself: all
  // of its length, as before, not the bent ray's to the level bed; else seen low across the water it stood out bare)
#if LIFT
  float bedGround = OceanSeaGround(bedBent.xz, mapSize.xy);
#else
  float bedGround = groundInfo.x > 0 ? GroundTop(bedBent.xz) : bedBent.y;
#endif
  wayUp = lerp(wayUp, through / max(waterOver, 0.05), saturate((bedBent.y - bedGround - 0.5) / 0.4));
  // (a ship's shadow on the bed: plain in the shallows; under deeper water the light comes from all round, scattered on its
  // way, and nothing down there is much darker than the rest. Left as dark as on land the shadow lay a ship's length beside
  // the hull: the ship hovered over the sea)
  const float3 kEye = float3(0.30, 0.59, 0.11);
  float bedLeast = dot(skyLight + sunLight * (saturate(sunDirection.y) * 0.85 * shadow), kEye) * 0.08;
  under += max(bedLeast - dot(under, kEye), 0) * float3(1.12, 1.0, 0.68) * smoothstep(1.5, 4.5, deepBent);
  float3 lost = kTake * (wayDown + wayUp) * waterOver;
  float3 kept = exp(-lost);
  // (what the water scatters back: its share grows with the water over the bed; the turquoise Chris chose over the shallows, the sea's navy deep)
  float3 scattered = lerp(float3(0.020, 0.560, 0.560), float3(0.001, 0.019, 0.058), 1 - exp(-waterOver / 3.0)) * (1 - exp(-waterOver / 5.5));
  float hidden = 1 - exp(-waterOver / 5.0);
  kept /= max(1 - hidden, 1e-4);
  float3 own = scattered / max(hidden, 1e-4);
)hlsl";

// 2: the net from the waves, beside the old one
constexpr char kSeaNetAt[] = "float4 PS(";
constexpr char kSeaNet[] = R"hlsl(// [clearwater] How much more of the sun's light than its share reaches a place on the bed (0: its share), `depth` under
// the surface. A ray comes down from where it entered, up along the sun's bent way; the wave there turns it by a quarter of
// its slope (1 - 1 / 1.33), so over the depth its foot moves by `reach` times the slope: the place it entered at is found by
// two steps back, and the light is gathered by the inverse of how much the feet's pattern is stretched there (the Jacobian).
float2 SeaNetSlope(float2 xz, float size, float calm) {
  float2 s = 0;
  [unroll] for (int c = 1; c < 3; ++c) {
    float level = max(log2(size * oceanCascade[c].x * kOceanSamples), 0);
    s += oceanSlope[c].SampleLevel(samplerLinear, xz * oceanCascade[c].x + oceanCascade[c].w, level).xy * (oceanCascade[c].z * calm);
  }
  return s;
}
float SeaNet(float2 bed, float depth, float calm, float grain) {
  float2 bend = sunDirection.xz / 1.33;
  float down = sqrt(1 - dot(bend, bend));
  float2 above = bed + bend / down * depth;
  float reach = min(depth, 5) * 0.25 / down * NET_FOCUS;
  float size = max(0.045 + 0.015 * depth, grain * 1.5);  // (the sun's width and the water's blur, or the pixel and its neighbours)
  float2 from = above - reach * SeaNetSlope(above, size, calm);
  from = above - reach * SeaNetSlope(from, size, calm);
  float2 x = (SeaNetSlope(from + float2(size, 0), size, calm) - SeaNetSlope(from - float2(size, 0), size, calm)) / (2 * size);
  float2 z = (SeaNetSlope(from + float2(0, size), size, calm) - SeaNetSlope(from - float2(0, size), size, calm)) / (2 * size);
  float stretched = (1 + reach * x.x) * (1 + reach * z.y) - reach * reach * x.y * z.x;
  return min(1 / max(abs(stretched), 0.2), 4) - 1;
}
)hlsl";
constexpr char kNetWas[] =
    "  under *= 1 + net * netStrength * saturate(deepBent * 3) * exp(-deepBent * 0.35) * shadow * saturate(sunDirection.y * 3);\n";
constexpr char kNet[] = R"hlsl(  // [clearwater] the sea's own net where its waves run, over a quarter of the noise's; the noise's alone where the water lies still
  float netLight = net * netStrength * saturate(deepBent * 3) * exp(-deepBent * 0.35);
  // (its lines are a tenth of a unit wide: where a pixel takes in more they are handed back to the noise's broader ones, or
  // each pixel caught or missed one and the turquoise was salted with bright points: the ui's picture, 2026-12-17)
  float drawn = 1 - smoothstep(NET_FINE, NET_GONE, grain);
  [branch] if (oceanCalm > 0.35 && deepBent < 9 && drawn > 0 && shadow > 0 && sunDirection.y > 0) {
    float sea = SeaNet(bedBent.xz, deepBent, oceanCalm, grain) * saturate(deepBent * 4) * exp(-deepBent * 0.22) * (1 - smoothstep(6, 9, deepBent));
    netLight = lerp(netLight, max(sea, -0.6) * 1.3, 0.75 * smoothstep(0.35, 0.8, oceanCalm) * drawn);
  }
  under *= 1 + netLight * shadow * saturate(sunDirection.y * 3);
)hlsl";

// 4: the wind's lanes
constexpr char kGustWas[] =
    "  float gust = 0.55 + 0.9 * CloudNoise(float3((xz - oceanWind.xy * (time * 1.5)) * 0.012, time * 0.02));\n";
constexpr char kGust[] = R"hlsl(  // [clearwater] gusts some 150 units across, drawn out along the wind into lanes about twenty wide
  float gust;
  {
    float2 drift = xz - oceanWind.xy * (time * 1.5);
    float broad = CloudNoise(float3(drift * 0.0065, time * 0.015));
    float alongWind = dot(drift, oceanWind.xy), acrossWind = dot(drift, float2(-oceanWind.y, oceanWind.x));
    float lane = CloudNoise(float3(alongWind * 0.007, acrossWind * 0.05 + broad * 3, 7.3 + time * 0.01));
    float blown = smoothstep(0.32, 0.68, broad * 0.55 + lane * 0.45);
    gust = lerp(0.72, 1.50, blown);
  }
)hlsl";
constexpr char kShownWas[] = "    float shown = oceanCascade[c].z * k * lerp(1, gust, c == 2 ? 1.0 : c == 1 ? 0.5 : 0.0);\n";
constexpr char kShown[] = "    float shown = oceanCascade[c].z * k * lerp(1, gust, c == 2 ? 1.0 : c == 1 ? 0.7 : 0.0);\n";
// 8: the short waves from a second way
constexpr char kCrossing[] = "  float crossing = smoothstep(0.35, 0.65, CloudNoise(float3((xz - oceanWind.xy * (time * 1.5)) * 0.021 + 31, time * 0.03)));  // [clearwater]\n";
constexpr char kSlopeWas[] = "    o.slope += s.xy * (shown * tilt);\n";
constexpr char kSlope[] = R"hlsl(    // [clearwater] the short waves from a second way as well (the same square read turned by some 70 degrees), more of them in
    // one patch, fewer in the next: no one comb of lines over the whole sea
    [branch] if (c > 0) {
      const float2 turn = float2(0.342, 0.940);  // (its cosine and sine)
      float2 uv2 = float2(dot(xz, turn), dot(xz, float2(-turn.y, turn.x))) * oceanCascade[c].x + 0.37;
      float2 gx2 = float2(dot(gx, turn), dot(gx, float2(-turn.y, turn.x))), gy2 = float2(dot(gy, turn), dot(gy, float2(-turn.y, turn.x)));
      float4 s2;
      [branch] if (sampleShare <= 0.5) s2 = OceanSmoothly(oceanSlope[c], uv2);
      else {
        s2 = oceanSlope[c].SampleGrad(samplerAniso, uv2, gx2, gy2);
        [branch] if (sampleShare < 1) s2 = lerp(OceanSmoothly(oceanSlope[c], uv2), s2, sampleShare * 2 - 1);
      }
      float2 back = float2(s2.x * turn.x - s2.y * turn.y, s2.x * turn.y + s2.y * turn.x);
      float wide = (max(s2.z - s2.x * s2.x, 0) + max(s2.w - s2.y * s2.y, 0)) * 0.5;
      float second = lerp(0.35, 0.80, crossing), first = sqrt(1 - second * second);
      float3 var = float3(max(s.z - s.x * s.x, 0), max(s.w - s.y * s.y, 0), d.w - s.x * s.y) * (first * first) + float3(wide, wide, 0) * (second * second);
      s.xy = s.xy * first + back * second;
      s.zw = s.xy * s.xy + var.xy;
      d.w = s.x * s.y + var.z;
    }
    o.slope += s.xy * (shown * tilt);
)hlsl";

}  // namespace

bool ApplyClearWater(std::string* source, int bits, bool ocean) {
  std::vector<Edit> edits;
  if (bits & 1) edits.push_back({kOpticsWas, kOptics});
  if ((bits & 2) && ocean) edits.push_back({kNetWas, kNet});
  if ((bits & 12) && ocean) edits.push_back({kGustWas, std::string((bits & 4) ? kGust : kGustWas) + ((bits & 8) ? kCrossing : "")});
  if ((bits & 4) && ocean) edits.push_back({kShownWas, kShown});
  if ((bits & 8) && ocean) edits.push_back({kSlopeWas, kSlope});
  if (edits.empty()) return true;
  std::string s = *source;
  auto place = [&](const char* anchor) -> size_t {
    const size_t at = s.find(anchor);
    if (at == std::string::npos || s.find(anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the clear water: the shader's source is not as expected (at \"%.60s\"): left as it is\n", anchor);
      return std::string::npos;
    }
    return at;
  };
  for (const Edit& e : edits) {
    const size_t at = place(e.anchor);
    if (at == std::string::npos) return false;
    s.replace(at, std::char_traits<char>::length(e.anchor), e.with);
  }
  if ((bits & 2) && ocean) {
    const size_t at = place(kSeaNetAt);
    if (at == std::string::npos) return false;
    s.insert(at, std::string("#define NET_FOCUS 2.2\n#define NET_FINE 0.07\n#define NET_GONE 0.2\n") + kSeaNet);
  }
  *source = s;
  return true;
}

}  // namespace render
