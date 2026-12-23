// (plasma_ball.h)
#include "plasma_ball.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "post.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr float kHalo = 1.45f;  // how far out the glow round it is drawn, in radii

const char kSource[] = R"(
cbuffer Ball : register(b1) {
  float4 ball;     // middle, radius
  float4 hot;      // rgb the hot places' light, w its beat
  float4 lane;     // rgb the lanes', w how much of the fine pattern a pixel can still show
  float4 right;    // xyz the card's sideways (its length: the glow's reach), w that reach in radii
  float4 up;       // w how far before its middle the card stands
};
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
};
// (a card facing the eye, moved to the ball's near side, so that it covers it from close by too; its depth: PS)
VOut VS(uint id : SV_VertexID) {
  float2 c = float2(id == 1 || id == 2 || id == 4 ? 1 : -1, id >= 2 && id != 3 ? 1 : -1);
  if (id == 3) c = float2(-1, -1);
  if (id == 4) c = float2(1, 1);
  if (id == 5) c = float2(-1, 1);
  VOut o;
  o.world = ball.xyz + normalize(cameraPosition - ball.xyz) * up.w + right.xyz * c.x + up.xyz * c.y;
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}
float Hash(int3 p) {
  uint h = (uint)p.x * 374761393u + (uint)p.y * 668265263u + (uint)p.z * 2147483647u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 0xffffff) / 16777215.0;
}
float Noise(float3 p) {
  float3 f = frac(p);
  int3 i = (int3)floor(p);
  f = f * f * (3 - 2 * f);
  float4 a = float4(Hash(i), Hash(i + int3(1, 0, 0)), Hash(i + int3(0, 1, 0)), Hash(i + int3(1, 1, 0)));
  float4 b = float4(Hash(i + int3(0, 0, 1)), Hash(i + int3(1, 0, 1)), Hash(i + int3(0, 1, 1)), Hash(i + int3(1, 1, 1)));
  float4 m = lerp(a, b, f.z);
  float2 n = lerp(m.xy, m.zw, f.y);
  return lerp(n.x, n.y, f.x);
}
// What boils at a place of the unit ball: x the granules (bright, their walls the dark lanes; about 0.6 in the mean), folded
// by slow large currents under them, y those currents (0 .. 1: where it wells up).
float2 Boil(float3 n, float t, float fine) {
  float3 drift = float3(0.31, 0.47, -0.23) * t;
  float3 slow = float3(Noise(n * 1.7 + drift), Noise(n * 1.7 + 7.3 - drift.yzx), Noise(n * 1.7 + 13.1 + drift.zxy)) - 0.5;
  float3 q = n * 4.8 + slow * 1.7;
  float large = 1 - abs(Noise(q + drift * 1.6) * 2 - 1);  // (1 along the lanes)
  float small = 1 - abs(Noise(q * 2.3 + slow * 2 - drift.zyx * 2.7) * 2 - 1);
  float tiny = 1 - abs(Noise(q * 5.2 + drift.yxz * 4.1) * 2 - 1);
  float lanes = pow(large, 5) * 0.62 + lerp(0.2, pow(small, 4), fine) * 0.42 + lerp(0.25, pow(tiny, 3), fine * fine) * 0.22;
  return float2(1 - saturate(lanes), saturate(0.5 + 1.5 * slow.x + 0.8 * slow.y));
}
struct POut {
  float4 light : SV_Target;
  float depth : SV_Depth;  // the ball's face itself, so that what stands close round it hides it where it is before it
};
POut PS(VOut i) {
  float3 ray = normalize(i.world - cameraPosition);
  float3 to = ball.xyz - cameraPosition;
  float along = dot(to, ray);
  float3 nearest = to - ray * along;               // from the ray to the middle
  float far = length(nearest) / ball.w;            // 0 the middle of the disc, 1 its rim
  float width = max(fwidth(far), 1e-4);
  float inside = saturate((1 - far) / width + 0.5);
  float t = hot.w;
  float3 light = 0;
  float3 at = cameraPosition + ray * along;       // (the glow round it: beside its middle)
  if (inside > 0) {
    float depth = sqrt(saturate(1 - far * far));   // (also how squarely one looks at the face)
    float3 n = normalize(-nearest / ball.w - ray * depth);
    at -= ray * (depth * ball.w);
    float2 boil = Boil(n, t, lane.w);
    // the lanes glow too, in their own colour; where it wells up the granules are whitest. 1 in the mean over the disc,
    // and a little darker toward the rim, as the sun's face
    float heat = smoothstep(0.15, 0.95, boil.x) * (0.72 + 0.28 * boil.y);
    float rim = 0.72 + 0.42 * depth;
    light = lerp(lane.rgb * 0.85, hot.rgb * 1.6, heat) * rim;
    light += hot.rgb * (pow(saturate(boil.x * boil.y * 1.25), 6) * 1.1);
  }
  // the glow round it: thin, and breathing with what boils at the rim there
  float3 out3 = normalize(-nearest + 1e-5);
  float breath = 0.75 + 0.5 * Noise(out3 * 2.3 + float3(0.4, 0.7, -0.5) * t);
  float off = max(far - 1, 0) / (right.w - 1);
  float halo = pow(saturate(1 - off), 2) * exp(-off * 3.2 / breath) * 0.5 * breath;
  float3 around = lane.rgb * halo * (1 - inside);
  POut o;
  float3 mist = ThroughAirTo(0, at);
  o.light = float4(ThroughAirTo(light, at) * inside + around * saturate(ThroughAirTo(1, at) - mist), inside);
  // (a little nearer than its face: the model's own ball under it need not sit quite in the middle)
  float4 clip = mul(viewProj, float4(at - ray * (0.12 * ball.w), 1));
  o.depth = clip.z / clip.w;
  return o;
}
)";

struct Constants {
  float ball[4], hot[4], lane[4], right[4], up[4];
};

}  // namespace

void PlasmaBalls::Prepare() {
  if (state_ == 0) {
    std::string error, source = std::string(kViewShaderBlock) + kSource;
    gfx::PipelineDesc pd;
    pd.name = "plasma ball";
    pd.vertexSource = pd.pixelSource = source;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    pd.cull = gfx::Cull::None;
    pd.depthWrite = false;
    pd.alphaWrite = false;
    pd.blend = gfx::Blend::Premultiplied;
    pipeline_ = device_->CreatePipeline(pd, &error);
    state_ = pipeline_ ? 1 : -1;
    if (state_ < 0) {
      fprintf(stderr, "render: plasma balls cannot be drawn (%s); the models' own stay\n", error.c_str());
    }
  }
}

void PlasmaBalls::Draw(const View& view) {
  drawn = 0;
  if (balls_.empty()) return;
  Prepare();
  if (state_ < 0) return;
  const Vec3 eye{view.constants.cameraPosition[0], view.constants.cameraPosition[1], view.constants.cameraPosition[2]};
  const float night = view.constants.falling[3] > 0 ? view.constants.falling[3] : 1;  // (as every glowing thing)
  const float focal = static_cast<float>(view.height) / (2 * std::tan(view.fovY * 0.5f));
  std::sort(balls_.begin(), balls_.end(), [&](const Ball& a, const Ball& b) { return Length(a.at - eye) > Length(b.at - eye); });
  device_->SetPipeline(pipeline_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  for (const Ball& b : balls_) {
    const Vec3 to = b.at - eye;
    const float away = Length(to);
    if (b.radius <= 0 || away < b.radius * 1.5f) continue;
    const float pixels = focal * b.radius / away;
    if (pixels < 0.5f || !view.BoxVisible(b.at - Vec3{b.radius, b.radius, b.radius} * kHalo, b.at + Vec3{b.radius, b.radius, b.radius} * kHalo)) continue;
    const Vec3 ahead = to * (1 / away);
    const Vec3 side = Normalize(std::fabs(ahead.y) > 0.99f ? Vec3{1, 0, 0} : Cross({0, 1, 0}, ahead)), above = Cross(ahead, side);
    // (the card stands where the ball's face is nearest, a little before the model's own; so much smaller as it is nearer)
    const float forward = b.radius * 1.02f, nearer = (away - forward) / away, half = b.radius * kHalo * nearer * 1.08f;
    Constants c{};
    const Vec3 hot = b.color * (b.strength * night), lane = b.edge * (b.strength * night);
    const float beat = view.constants.time * b.speed * 0.35f + b.turn, fine = std::clamp((pixels - 6) / 24, 0.0f, 1.0f);
    const float values[5][4] = {{b.at.x, b.at.y, b.at.z, b.radius}, {hot.x, hot.y, hot.z, beat}, {lane.x, lane.y, lane.z, fine},
                                {side.x * half, side.y * half, side.z * half, kHalo}, {above.x * half, above.y * half, above.z * half, forward}};
    for (int k = 0; k < 4; ++k) c.ball[k] = values[0][k], c.hot[k] = values[1][k], c.lane[k] = values[2][k], c.right[k] = values[3][k], c.up[k] = values[4][k];
    device_->SetConstants(1, &c, sizeof c);
    device_->Draw(6);
    ++drawn;
  }
}

}  // namespace render
