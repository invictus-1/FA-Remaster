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
// The ice at `p`: rgb its colour (of what falls on it), a how much of the water it covers. `in01`: 0 at the bank, 1 in the
// middle; `grain`: the ground one pixel covers. All of it in the world's own frame, so that it goes on over a join.
float4 StreamIceAt(float2 p, float in01, float frozen, float grain) {
  float broad = CloudNoise(float3(p * 0.55, 21.3)), mid = CloudNoise(float3(p * 1.9, 4.7));
  // it closes from the banks; the last of it, in the middle, closes in an uneven line
  float cover = smoothstep(0, 0.18, frozen * 1.65 - 0.15 - in01 * 0.75 - (broad - 0.5) * 0.7 - (mid - 0.5) * 0.3) * saturate(frozen * 8);  // (from nothing on)
  // snow blown over it: thick along the banks, in drifts and bare patches in the middle
  float drift = saturate(1.05 - 0.75 * in01 + (broad - 0.5) * 1.7 + (mid - 0.5) * 0.9);
  // the bare ice: dark water under it, clouded, with cracks (finer than a pixel or two they are left out)
  float clouded = CloudNoise(float3(p * 3.7, 13.1));
  float3 bare = lerp(float3(0.13, 0.17, 0.20), float3(0.27, 0.32, 0.36), clouded);
  float near = saturate(1.6 - grain * 22);
  [branch] if (near > 0 && drift < 1) {
    float2 bent = p + (float2(mid, clouded) - 0.5) * 0.5;
    float wide = 0.012 + grain * 0.5;
    float crackA = saturate(1 - abs(CloudNoise(float3(bent * 1.1, 31.9)) - 0.5) / wide);
    float crackB = saturate(1 - abs(CloudNoise(float3(bent * 2.6, 47.2)) - 0.5) / (wide * 1.6));
    bare = lerp(bare, float3(0.44, 0.48, 0.52), max(crackA, crackB * 0.6) * 0.7 * near);
  }
  return float4(lerp(bare, SNOW_COLOUR * 0.92, smoothstep(0.25, 0.8, drift)), cover);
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
  [branch] if (frozen > 0) {
    ice = StreamIceAt(i.world.xz, saturate(inside / max(min(halfW, 1.6), 0.1)), frozen, grain);
    N = normalize(lerp(N, normalize(up + alongDir * slope), ice.a));
  }
)hlsl";

// the ice over the water, its foam and the rain's rings; what the mirror and the glint take from `foam` they leave on it
constexpr char kLaidWas[] = "  color += light * (rings * 0.04);\n";
constexpr char kLaid[] = R"hlsl(  color += light * (rings * 0.04);
  [branch] if (ice.a > 0) {  // [streamice]
    color = lerp(color, (light + lamps) * ice.rgb, ice.a);
    foam = lerp(foam, 0.8, ice.a);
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
