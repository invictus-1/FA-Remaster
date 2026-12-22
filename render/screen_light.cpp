#include "screen_light.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

const char kShader[] = R"hlsl(
cbuffer Screen : register(b1) {
  float4 eyeRight;   // xyz the camera's right x tan(half the view's width) x 1 away; w the picture's half width
  float4 eyeUp;      // xyz up likewise; w its half height
  float4 eyeAhead;   // xyz forward; w the camera's near distance
  float4 screenHow;  // x how far a place looks (world units); y the thickness of what stands in the way; z the slices; w the steps
  float4 screenNow;  // x the frame's number; y how much of the frame before is kept; z pixels (half size) a world unit covers one unit away; w over how much of the height the light fades toward the edge
  row_major float4x4 lastAt;
};
#ifdef MSAA
Texture2DMS<float> sceneDepth : register(t0);
float DepthAt(int2 p) { return sceneDepth.Load(p, 0); }
#else
Texture2D<float> sceneDepth : register(t0);
float DepthAt(int2 p) { return sceneDepth.Load(int3(p, 0)); }
#endif
Texture2D sceneColour : register(t1);
Texture2D smallIn : register(t2);   // rgb the light a place sends, a how far it is along the view (0: the sky)
Texture2D facingIn : register(t3);  // its normal (world), halved
Texture2D rawIn : register(t4);
Texture2D lastIn : register(t5);
RWTexture2D<float4> smallOut : register(u0);
RWTexture2D<float4> facingOut : register(u1);
RWTexture2D<float4> rawOut : register(u2);
RWTexture2D<float4> settledOut : register(u3);

static const float3 kGrey = float3(0.3, 0.6, 0.1);
// where a half-size pixel's place is, from the eye (world directions), `away` along the view
float3 From(float2 p, float away) {
  float2 uv = (p * 2 + 0.5) * viewport.zw;  // (its depth is the upper left one's of its four pixels: Shrink)
  return (eyeAhead.xyz + eyeRight.xyz * (uv.x * 2 - 1) + eyeUp.xyz * (1 - uv.y * 2)) * away;
}
float AwayAt(int2 p) {  // (at the picture's own size)
  float z = DepthAt(clamp(p, 0, int2(viewport.xy) - 1));
  return z > 0 ? eyeAhead.w / z : 0;
}
float3 FullFrom(int2 p) {
  p = clamp(p, 0, int2(viewport.xy) - 1);
  float away = AwayAt(p);
  float2 uv = (p + 0.5) * viewport.zw;
  return (eyeAhead.xyz + eyeRight.xyz * (uv.x * 2 - 1) + eyeUp.xyz * (1 - uv.y * 2)) * (away > 0 ? away : 1e6);
}

[numthreads(8, 8, 1)] void Shrink(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= uint2(eyeRight.w, eyeUp.w))) return;
  int2 full = int2(id.xy) * 2, last = int2(viewport.xy) - 1;
  float away = AwayAt(full);
  float3 sum = 0;
  float weight = 0;
  for (int k = 0; k < 4; ++k) {  // (a bright speck counts for no more than its share: no fireflies)
    float3 c = max(sceneColour.Load(int3(min(full + int2(k & 1, k >> 1), last), 0)).rgb, 0);
    float w = 1 / (1 + dot(c, kGrey));
    sum += c * w;
    weight += w;
  }
  float3 colour = sum / weight;
  if (!all(isfinite(colour))) colour = 0;
  smallOut[id.xy] = float4(min(colour, 24), away);
  // the normal from whichever neighbour on each axis is nearer in depth
  float3 P = FullFrom(full), l = FullFrom(full + int2(-1, 0)), r = FullFrom(full + int2(1, 0)), u = FullFrom(full + int2(0, -1)), d = FullFrom(full + int2(0, 1));
  float3 dx = dot(P - l, P - l) < dot(r - P, r - P) ? P - l : r - P, dy = dot(P - u, P - u) < dot(d - P, d - P) ? P - u : d - P;
  float3 N = cross(dx, dy);
  float size = length(N);
  N = size > 1e-12 ? N / size : -normalize(P);
  if (dot(N, P) > 0) N = -N;
  facingOut[id.xy] = float4(N * 0.5 + 0.5, 1);
}

float Grain(float2 p, float turn) { return frac(52.9829189 * frac(dot(p + 5.588238 * turn, float2(0.06711056, 0.00583715)))); }

[numthreads(8, 8, 1)] void Gather(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= uint2(eyeRight.w, eyeUp.w))) return;
  float away = smallIn.Load(int3(id.xy, 0)).a;
  if (away <= 0) {
    rawOut[id.xy] = 0;
    return;
  }
  float3 P = From(id.xy, away), V = -normalize(P), N = normalize(facingIn.Load(int3(id.xy, 0)).xyz * 2 - 1);
  P += N * (0.02 + away * 0.0015);
  float reachPixels = min(screenHow.x * screenNow.z / away, eyeUp.w * 0.3);
  float3 light = 0;
  [branch] if (reachPixels > 1.5) {
    const int slices = int(screenHow.z), steps = int(screenHow.w);
    float turn = fmod(screenNow.x, 64);
    float spin = Grain(id.xy, turn), start = Grain(id.yx + 17.3, turn + 0.5);
    float thick = screenHow.y + away * 0.012;
    for (int s = 0; s < slices; ++s) {
      float angle = (s + spin) * 3.14159265 / slices;
      float2 way = float2(cos(angle), sin(angle));
      // the slice: the plane of the view's direction and of this way over the screen
      float3 along = normalize(eyeRight.xyz / length(eyeRight.xyz) * way.x - eyeUp.xyz / length(eyeUp.xyz) * way.y);
      along = normalize(along - V * dot(along, V));
      float3 across = cross(along, V);
      float3 Np = N - across * dot(N, across);
      float flat_ = length(Np);
      float bend = clamp(atan2(dot(Np, along), dot(Np, V)), -1.5707, 1.5707);  // (where the half circle over the place starts)
      uint hidden = 0;
      float3 its = 0;
      for (int side = 0; side < 2; ++side) {
        float sign_ = side ? -1 : 1;
        for (int k = 0; k < steps; ++k) {
          float share = (k + start) / steps;
          float2 q = id.xy + way * (sign_ * (share * share * reachPixels + 1));
          if (any(q < 0) || any(q >= float2(eyeRight.w, eyeUp.w))) break;
          float4 there = smallIn.Load(int3(q, 0));
          if (there.a <= 0) continue;
          float3 front = From(floor(q), there.a) - P;
          float far2 = dot(front, front);
          if (far2 > screenHow.x * screenHow.x * 4) continue;
          float3 back = front - V * thick;
          // both as angles over the half circle round the normal, 0 .. 1
          float a = atan2(dot(front, along), dot(front, V)), b = atan2(dot(back, along), dot(back, V));
          float2 span = saturate((float2(min(a, b), max(a, b)) - bend) / 3.14159265 + 0.5);
          uint first = uint(floor(span.x * 32)), count = uint(ceil(span.y * 32)) - first;
          if (count == 0 || first > 31) continue;
          uint bits = (count >= 32 ? 0xffffffffu : ((1u << count) - 1u)) << first;
          uint fresh = bits & ~hidden;
          hidden |= bits;
          if (fresh == 0) continue;
          float3 l = front / sqrt(max(far2, 1e-8));
          float faces = saturate(dot(facingIn.Load(int3(q, 0)).xyz * 2 - 1, -l) * 4 + 0.1);  // (its lit side turned this way)
          float edge = saturate(2 - 2 * sqrt(far2) / screenHow.x);  // (out toward the reach's end)
          // (and toward the picture's edge, over its last twelfth: what leaves the picture fades out before it is gone)
          float2 rim = min(q, float2(eyeRight.w, eyeUp.w) - q) / eyeUp.w;
          edge *= smoothstep(0, screenNow.w, min(rim.x, rim.y));
          its += there.rgb * (countbits(fresh) / 32.0 * saturate(dot(N, l)) * faces * edge);
        }
      }
      light += its * flat_;
    }
    light *= 1.5707963 / slices;
  }
  if (!all(isfinite(light))) light = 0;
  rawOut[id.xy] = float4(light, away);
}

[numthreads(8, 8, 1)] void Settle(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= uint2(eyeRight.w, eyeUp.w))) return;
  float4 here = rawIn.Load(int3(id.xy, 0));
  if (here.a <= 0) {
    settledOut[id.xy] = 0;
    return;
  }
  int2 last = int2(eyeRight.w, eyeUp.w) - 1;
  float3 N = facingIn.Load(int3(id.xy, 0)).xyz * 2 - 1, P = From(id.xy, here.a);
  float3 sum = 0, square = 0;
  float weight = 0;
  float turn = Grain(id.xy, fmod(screenNow.x, 64)) * 6.2831853, sharp = 1 / (0.05 + here.a * 0.006);
  for (int k = 0; k < 16; ++k) {  // (a spiral over some eleven pixels, by how near a neighbour lies to this place's plane)
    float a = turn + k * 2.3999632, r = sqrt((k + 0.5) / 16) * 5.5;
    int2 q = clamp(int2(round(id.xy + float2(cos(a), sin(a)) * r)), 0, last);
    float4 v = rawIn.Load(int3(q, 0));
    if (v.a <= 0) continue;
    float3 n = facingIn.Load(int3(q, 0)).xyz * 2 - 1;
    float w = exp(-abs(dot(From(q, v.a) - P, N)) * sharp) * pow(saturate(dot(n, N)), 8);
    sum += v.rgb * w;
    square += v.rgb * v.rgb * w;
    weight += w;
  }
  float3 mean = weight > 1e-4 ? sum / weight : here.rgb;
  float3 spread = weight > 1e-4 ? sqrt(max(square / weight - mean * mean, 0)) : 0;
  float3 light = mean;
  [branch] if (screenNow.y > 0) {
    float4 clip = mul(lastAt, float4(cameraPosition + P, 1));
    if (clip.w > 1e-4) {
      float2 uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
      if (all(uv >= 0) && all(uv <= 1)) {
        float2 at = (uv * viewport.xy - 0.5) * 0.5;
        int2 b = int2(floor(at));
        float2 f = at - b;
        float4 kept = 0;
        for (int k = 0; k < 4; ++k) {
          int2 o = int2(k & 1, k >> 1), q = clamp(b + o, 0, last);
          float4 v = lastIn.Load(int3(q, 0));
          float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * (v.a > 0 && abs(v.a - clip.w) < 0.05 + clip.w * 0.02 ? 1 : 0);
          kept += float4(v.rgb, 1) * w;
        }
        if (kept.a > 0.05) {
          float3 before = clamp(kept.rgb / kept.a, mean - spread * 1.5 - 0.01, mean + spread * 1.5 + 0.01);
          light = lerp(mean, before, screenNow.y);
        }
      }
    }
  }
  if (!all(isfinite(light))) light = 0;
  settledOut[id.xy] = float4(light, here.a);
}
)hlsl";

struct Numbers {
  float right[4], up[4], ahead[4], how[4], now[4];
  Mat4 lastAt;
};

}  // namespace

ScreenLight::~ScreenLight() {
  for (gfx::Texture t : {small_, facing_, raw_, out_[0], out_[1]})
    if (t) device_->Destroy(t);
  for (gfx::Pipeline p : {shrink_, gather_, settle_})
    if (p) device_->Destroy(p);
}

bool ScreenLight::Make() {
  if (tried_) return static_cast<bool>(settle_);
  tried_ = true;
  std::string error;
  const std::string source = std::string(gSceneSamples > 1 ? "#define MSAA 1\n" : "") + kViewShaderBlock + kShader;
  auto make = [&](const char* name, const char* entry) {
    gfx::ComputeDesc cd;
    cd.name = name;
    cd.source = source;
    cd.entry = entry;
    return device_->CreateCompute(cd, &error);
  };
  shrink_ = make("screen light: the picture at half its size", "Shrink");
  if (shrink_) gather_ = make("screen light: gathered", "Gather");
  if (gather_) settle_ = make("screen light: smoothed, over the frames", "Settle");
  if (!settle_) fprintf(stderr, "render: bounce light from the screen cannot be drawn (%s)\n", error.c_str());
  return static_cast<bool>(settle_);
}

void ScreenLight::Bind(ViewConstants* c, bool on, bool photo) {
  if (photo != photo_) have_ = false;
  photo_ = photo;
  std::fill(std::begin(c->screenLight), std::end(c->screenLight), 0.0f);
  if (!on) {
    have_ = false;
    return;
  }
  if (!have_) return;
  c->screenLight[0] = std::max(strength, 0.0f);
  c->screenLight[1] = static_cast<float>(width_);
  c->screenLight[2] = static_cast<float>(height_);
  c->screenLast = lastViewProj_;
  device_->SetTexture(kScreenLightSlot, out_[now_]);
}

bool ScreenLight::Size(int width, int height) {
  const int w = std::max(1, (width + 1) / 2), h = std::max(1, (height + 1) / 2);
  if (w == width_ && h == height_ && small_ && raw_ && facing_ && out_[0] && out_[1]) return true;
  for (gfx::Texture* t : {&small_, &facing_, &raw_, &out_[0], &out_[1]}) {
    if (*t) device_->Destroy(*t);
    *t = {};
  }
  gfx::TargetDesc td;
  td.storage = true;
  td.width = w;
  td.height = h;
  td.format = gfx::Format::RGBA16F;
  small_ = device_->CreateTarget(td);
  raw_ = device_->CreateTarget(td);
  out_[0] = device_->CreateTarget(td);
  out_[1] = device_->CreateTarget(td);
  td.format = gfx::Format::RGBA8;
  facing_ = device_->CreateTarget(td);
  width_ = w;
  height_ = h;
  have_ = false;
  return small_ && raw_ && out_[0] && out_[1] && facing_;
}

void ScreenLight::Build(const View& view, const Camera& camera, gfx::Texture colour, gfx::Texture depth) {
  if (!Make() || !colour || !depth || !Size(view.width, view.height)) {
    have_ = false;
    return;
  }
  Numbers n = {};
  Vec3 right, up, back;
  camera.Axes(&right, &up, &back);
  const float t = std::tan(camera.fovY * 0.5f), aspect = static_cast<float>(view.width) / static_cast<float>(std::max(view.height, 1));
  const Vec3 r = right * (t * aspect), u = up * t, a = back * -1.0f;
  const float r4[4] = {r.x, r.y, r.z, static_cast<float>(width_)}, u4[4] = {u.x, u.y, u.z, static_cast<float>(height_)}, a4[4] = {a.x, a.y, a.z, camera.zNear};
  const float how[4] = {std::max(reach, 0.1f), std::max(thickness, 0.01f), static_cast<float>(std::clamp(slices, 1, 8)), static_cast<float>(std::clamp(steps, 2, 32))};
  const float now[4] = {static_cast<float>(frame_ % 1024), have_ ? std::clamp(std::pow(std::clamp(keep, 0.0f, 1.0f), frameShare), 0.0f, 0.98f) : 0.0f,
                        static_cast<float>(height_) / (2 * t),
                        // (a photo's tiles overlap by 112 pixels at least: the fade stays within that)
                        photo_ ? std::min(0.08f, 48.0f / static_cast<float>(height_)) : 0.08f};
  std::memcpy(n.right, r4, sizeof r4);
  std::memcpy(n.up, u4, sizeof u4);
  std::memcpy(n.ahead, a4, sizeof a4);
  std::memcpy(n.how, how, sizeof how);
  std::memcpy(n.now, now, sizeof now);
  n.lastAt = lastViewProj_;
  const uint32_t across = static_cast<uint32_t>((width_ + 7) / 8), down = static_cast<uint32_t>((height_ + 7) / 8);
  device_->SetTexture(kScreenLightSlot, {});  // (the frame before's is written over below, or read as `lastIn`)
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &n, sizeof n);
  device_->SetPipeline(shrink_);
  device_->SetTexture(0, depth);
  device_->SetTexture(1, colour);
  device_->SetStorage(0, small_);
  device_->SetStorage(1, facing_);
  device_->Dispatch(across, down);
  device_->SetStorage(0, {});
  device_->SetStorage(1, {});
  device_->SetPipeline(gather_);
  device_->SetTexture(2, small_);
  device_->SetTexture(3, facing_);
  device_->SetStorage(2, raw_);
  device_->Dispatch(across, down);
  device_->SetStorage(2, {});
  const int before = now_;
  now_ = 1 - now_;
  device_->SetPipeline(settle_);
  device_->SetTexture(4, raw_);
  device_->SetTexture(5, out_[before]);
  device_->SetStorage(3, out_[now_]);
  device_->Dispatch(across, down);
  device_->SetStorage(3, {});
  for (int slot = 0; slot < 6; ++slot) device_->SetTexture(slot, {});
  // (what this frame still draws reads what the frame's constants speak of: the light its surfaces read)
  if (have_) device_->SetTexture(kScreenLightSlot, out_[before]);
  lastViewProj_ = unjittered ? *unjittered : view.constants.viewProj;
  have_ = true;
  ++frame_;
}

}  // namespace render
