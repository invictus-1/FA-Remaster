#include "glow_light.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

const char kShader[] = R"hlsl(
cbuffer Glow : register(b1) {
  float4 eyeRight;  // xyz the camera's right x tan(half the view's width) x 1 away; w how high the glow hangs
  float4 eyeUp;     // xyz up likewise; w how much higher a share of the way to it
  float4 eyeAhead;  // xyz forward; w the camera's near distance
  float4 glowHow;   // x its strength; y no brighter than this; z the world size of a pixel one unit away; w over how much of the height it fades toward the edge
  float4 glowSize;  // xy the size of the picture read, zw 1 / it (Halve); x [glowroom] how strong by the daylight there is (Lay)
};
#ifdef MSAA
Texture2DMS<float> sceneDepth : register(t0);
float DepthAt(int2 p) { return sceneDepth.Load(p, 0); }
#else
Texture2D<float> sceneDepth : register(t0);
float DepthAt(int2 p) { return sceneDepth.Load(int3(p, 0)); }
#endif
Texture2D sceneColour : register(t1);
Texture2D beforeIn : register(t2);
Texture2D lightIn[7] : register(t3);   // rgb the light sent, a its brightness: averages over ever larger squares
Texture2D whereIn[7] : register(t10);  // xyz where from (from the eye) times that brightness
RWTexture2D<float4> firstOut : register(u0);
RWTexture2D<float4> secondOut : register(u1);

static const float3 kGrey = float3(0.3, 0.6, 0.1);
static const float kPainted = 100, kMost = 0.9;  // (Lay)

float AwayAt(int2 p) {
  float z = DepthAt(clamp(p, 0, int2(viewport.xy) - 1));
  return z > 0 ? eyeAhead.w / z : 0;
}
float3 From(float2 uv, float away) { return (eyeAhead.xyz + eyeRight.xyz * (uv.x * 2 - 1) + eyeUp.xyz * (1 - uv.y * 2)) * away; }
float3 FullFrom(int2 p) {
  p = clamp(p, 0, int2(viewport.xy) - 1);
  float away = AwayAt(p);
  return From((p + 0.5) * viewport.zw, away > 0 ? away : 1e6);
}
// the picture's sixteen pixels under one of the quarter size's
float3 Sixteen(uint2 id) {
  float3 sum = 0;
  int2 last = int2(viewport.xy) - 1;
  for (int k = 0; k < 16; ++k) sum += clamp(sceneColour.Load(int3(min(int2(id) * 4 + int2(k & 3, k >> 2), last), 0)).rgb, 0, glowHow.y);
  return sum / 16;
}

[numthreads(8, 8, 1)] void Small(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy * 4 >= uint2(viewport.xy))) return;
  float3 c = Sixteen(id.xy);
  firstOut[id.xy] = float4(all(isfinite(c)) ? c : 0, 1);
}

[numthreads(8, 8, 1)] void Measure(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy * 4 >= uint2(viewport.xy))) return;
  firstOut[id.xy] = secondOut[id.xy] = 0;
  float3 after = Sixteen(id.xy), before = beforeIn.Load(int3(id.xy, 0)).rgb;
  // (white in the full sun and the sky's light is the brightest a surface can be that does not glow)
  float3 white = pow(max(sunColor, 0), 2.2) * (lightMultiplier * modern.x * saturate(sunDirection.y + 0.2)) + skyZenith.rgb * modern.y;
  float bar = max(dot(before, kGrey), dot(white, kGrey) * 0.6) * 1.1, bright = dot(after, kGrey), more = bright - bar;
  if (!(more > 0)) return;
  float3 colour = max(after - before, 0);
  colour *= more / max(dot(colour, kGrey), 1e-4);
  colour = min(colour, glowHow.y);
  int2 at = int2(id.xy) * 4 + 2;
  float away = AwayAt(at);
  if (away <= 0 || !all(isfinite(colour))) return;  // (before the open sky nobody can say where it is)
  float2 uv = (at + 0.5) * viewport.zw;
  float2 rim = min(uv, 1 - uv) * float2(viewport.x * viewport.w, 1);
  float across = away * glowHow.z * 4;
  colour *= across * across * smoothstep(0, glowHow.w, min(rim.x, rim.y));
  float much = dot(colour, kGrey);
  firstOut[id.xy] = float4(colour, much);
  secondOut[id.xy] = float4(From(uv, away) * much, 0);
}

[numthreads(8, 8, 1)] void Halve(uint3 id : SV_DispatchThreadID) {
  // (sixteen of the finer picture's, the middle four counting nine times the corners: a soft bell, no squares to be seen)
  static const float kWeight[4] = {0.125, 0.375, 0.375, 0.125};
  int2 first = int2(id.xy) * 2 - 1, last = int2(glowSize.xy) - 1;
  float4 a = 0, b = 0;
  for (int k = 0; k < 16; ++k) {
    int2 at = first + int2(k & 3, k >> 2);
    if (any(at < 0) || any(at > last)) continue;  // (past the picture's edge there is nothing)
    float w = kWeight[k & 3] * kWeight[k >> 2];
    a += lightIn[0].Load(int3(at, 0)) * w;
    b += whereIn[0].Load(int3(at, 0)) * w;
  }
  firstOut[id.xy] = a;
  secondOut[id.xy] = b;
}

// (read with a soft bell of its own over nine of its pixels: smooth however small the picture. The weights are reckoned here: the
// card's own way between two pixels has 256 steps, and far out from a bright blast they showed as bands. `place` in the finest
// picture's pixels: one of picture k's is exactly 2^k of them wide, whatever the picture's size)
void Soft(int k, float2 place, out float4 a, out float4 b) {
  float2 size;
  lightIn[k].GetDimensions(size.x, size.y);
  float2 p = place * exp2(-k) - 0.5, i = round(p), f = p - i;
  float2 w[3] = {0.5 * (0.5 - f) * (0.5 - f), 0.75 - f * f, 0.5 * (0.5 + f) * (0.5 + f)};
  a = b = 0;
  [unroll] for (int y = 0; y < 3; ++y)
    [unroll] for (int x = 0; x < 3; ++x) {
      int2 at = int2(i) + int2(x, y) - 1, held = clamp(at, 0, int2(size) - 1);
      float much = all(at == held) ? w[x].x * w[y].y : 0;  // (past the picture's edge: nothing)
      a += lightIn[k].Load(int3(held, 0)) * much;
      b += whereIn[k].Load(int3(held, 0)) * much;
    }
}
void Bell(int k, float2 place, out float4 a, out float4 b, out float wide) {  // what lies within this picture's bell round the place, the middle counting whole
  wide = 0.25 * (exp2(2.0 * k) - 1) + 0.3333 * exp2(2.0 * k);
  Soft(k, place, a, b);
  a *= 6.2831853 * wide;
  b *= 6.2831853 * wide;
}

[numthreads(8, 8, 1)] void Lay(uint3 id : SV_DispatchThreadID) {
  int2 full = int2(id.xy) * 2;
  if (any(full >= int2(viewport.xy))) return;
  float away = AwayAt(full);
  if (away <= 0) {
    firstOut[id.xy] = 0;
    return;
  }
  // its place and its normal (from whichever neighbour on each axis is nearer in depth)
  float3 P = FullFrom(full), l = FullFrom(full + int2(-1, 0)), r = FullFrom(full + int2(1, 0)), u = FullFrom(full + int2(0, -1)), d = FullFrom(full + int2(0, 1));
  float3 dx = dot(P - l, P - l) < dot(r - P, r - P) ? P - l : r - P, dy = dot(P - u, P - u) < dot(d - P, d - P) ? P - u : d - P;
  float3 N = cross(dx, dy);
  float size = length(N);
  N = size > 1e-12 ? N / size : -normalize(P);
  if (dot(N, P) > 0) N = -N;
  N = normalize(N + float3(0, 0.8, 0));  // (grass and leaves turn every way from pixel to pixel: more the ground's way than theirs)
  float2 place = (full + 0.5) / 4;
  float cell = away * glowHow.z * 4;  // the world size of one of the finest picture's pixels here
  float3 light = 0;
  float least = cell * cell * 5e-6 / max(glowHow.x * kPainted, 1e-3);  // (less than this around a place lights nothing one could see)
  float4 outer, outerWhere, inner = 0, innerWhere = 0;
  float outerWide, innerWide = 0;
  Bell(6, place, outer, outerWhere, outerWide);
  // from the widest look inward, each less the next one: a ring; done where nothing is left within
  // (unrolled: which picture is read is then fixed in the shader, as a plain Vulkan device wants it)
  [unroll] for (int k = 6; k >= 0; --k) [branch] if (outer.a > least) {
    if (k > 0) {
      Bell(k - 1, place, inner, innerWhere, innerWide);
    } else {
      inner = innerWhere = 0;
      innerWide = 0;
    }
    float4 ring = max(outer - inner, 0);
    if (ring.a > outer.a * 1e-4) {
      float3 way = (outerWhere.xyz - innerWhere.xyz) / max(outer.a - inner.a, 1e-20) - P;  // (to the middle of what glows in it)
      float far2 = (outerWide + innerWide) * cell * cell;
      way = clamp(way, -4 * sqrt(far2) - 1, 4 * sqrt(far2) + 1);
      far2 = max(far2, dot(way, way));
      float high = eyeRight.w + eyeUp.w * sqrt(far2);
      way.y += high;
      far2 += high * high;
      light += ring.rgb * (saturate((dot(N, way) / sqrt(far2) + 0.25) / 1.25) / (3.14159265 * far2));  // (a glow is wide: it reaches a little round)
    }
    outer = inner;
    outerWhere = innerWhere;
    outerWide = innerWide;
  }
  // (the game's fire is painted, not as many times brighter than the night as real fire is: kPainted makes that good; and as
  // the eye takes no brighter light than kMost, a great blast's comes near that and stays there)
  light *= glowHow.x * kPainted * glowSize.x;
  light /= 1 + dot(light, kGrey) / kMost;
  firstOut[id.xy] = float4(all(isfinite(light)) ? light : 0, away);
}
)hlsl";

struct Numbers {
  float right[4], up[4], ahead[4], how[4], size[4];
};

}  // namespace

GlowLight::~GlowLight() {
  for (gfx::Texture t : light_)
    if (t) device_->Destroy(t);
  for (gfx::Texture t : where_)
    if (t) device_->Destroy(t);
  for (gfx::Texture t : {before_, out_})
    if (t) device_->Destroy(t);
  for (gfx::Pipeline p : {small_, glow_, halve_, lay_})
    if (p) device_->Destroy(p);
}

bool GlowLight::Make() {
  if (tried_) return static_cast<bool>(lay_);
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
  small_ = make("light of effects: the picture before them", "Small");
  if (small_) glow_ = make("light of effects: what they added", "Measure");
  if (glow_) halve_ = make("light of effects: over larger squares", "Halve");
  if (halve_) lay_ = make("light of effects: on the surfaces", "Lay");
  if (!lay_) fprintf(stderr, "render: the light of effects cannot be drawn (%s)\n", error.c_str());
  return static_cast<bool>(lay_);
}

void GlowLight::Bind(ViewConstants* c, bool on, bool photo) {
  if (photo != photo_) have_ = false;
  photo_ = photo;
  begun_ = false;
  if (!on) have_ = false;
  if (!have_) return;
  c->screenLight[1] = static_cast<float>((width_ + 1) / 2);
  c->screenLight[2] = static_cast<float>((height_ + 1) / 2);
  c->screenLight[3] = std::max(room, 0.01f) * (daylight < 0 ? 5.0f : 1.0f);
  c->screenLast = lastViewProj_;
}

bool GlowLight::Size(int width, int height) {
  if (width == width_ && height == height_ && out_) return true;
  for (int k = 0; k < kLevels; ++k)
    for (gfx::Texture* t : {&light_[k], &where_[k]}) {
      if (*t) device_->Destroy(*t);
      *t = {};
    }
  for (gfx::Texture* t : {&before_, &out_}) {
    if (*t) device_->Destroy(*t);
    *t = {};
  }
  device_->SetTexture(kGlowLightSlot, {});  // (the one read this frame is gone)
  have_ = false;
  width_ = width;
  height_ = height;
  gfx::TargetDesc td;
  td.storage = true;
  td.format = gfx::Format::RGBA16F;
  td.width = (width + 3) / 4;
  td.height = (height + 3) / 4;
  before_ = device_->CreateTarget(td);
  bool whole = static_cast<bool>(before_);
  td.format = gfx::Format::RGBA32F;  // (a spark's share of the widest picture is as small as a nuke's is great: more than half a float holds)
  for (int k = 0; k < kLevels; ++k) {
    light_[k] = device_->CreateTarget(td);
    where_[k] = device_->CreateTarget(td);
    whole = whole && light_[k] && where_[k];
    td.width = std::max((td.width + 1) / 2, 1);
    td.height = std::max((td.height + 1) / 2, 1);
  }
  if (!whole) return false;
  td.format = gfx::Format::RGBA16F;
  td.width = (width + 1) / 2;
  td.height = (height + 1) / 2;
  out_ = device_->CreateTarget(td);
  return static_cast<bool>(out_);
}

void GlowLight::Before(const View& view, gfx::Texture colour) {
  begun_ = false;
  if (!Make() || !colour || !Size(view.width, view.height)) return;
  Numbers n = {};
  n.how[1] = std::max(most, 0.1f);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &n, sizeof n);
  device_->SetPipeline(small_);
  device_->SetTexture(1, colour);
  device_->SetStorage(0, before_);
  device_->Dispatch(static_cast<uint32_t>((width_ + 31) / 32), static_cast<uint32_t>((height_ + 31) / 32));
  device_->SetStorage(0, {});
  device_->SetTexture(1, {});
  begun_ = true;
}

void GlowLight::After(const View& view, const Camera& camera, gfx::Texture colour, gfx::Texture depth) {
  if (!begun_ || !colour || !depth || view.width != width_ || view.height != height_) {
    have_ = false;
    return;
  }
  begun_ = false;
  Numbers n = {};
  Vec3 right, up, back;
  camera.Axes(&right, &up, &back);
  const float t = std::tan(camera.fovY * 0.5f), aspect = static_cast<float>(width_) / static_cast<float>(std::max(height_, 1));
  const Vec3 r = right * (t * aspect), u = up * t, a = back * -1.0f;
  const float r4[4] = {r.x, r.y, r.z, std::max(lift, 0.05f)}, u4[4] = {u.x, u.y, u.z, std::max(spread, 0.0f)}, a4[4] = {a.x, a.y, a.z, camera.zNear};
  const float how[4] = {std::max(strength, 0.0f), std::max(most, 0.1f), 2 * t / static_cast<float>(height_),
                        // (a photo's tiles overlap by 112 pixels at least: the fade stays within that)
                        photo_ ? std::min(0.08f, 96.0f / static_cast<float>(height_)) : 0.08f};
  std::memcpy(n.right, r4, sizeof r4);
  std::memcpy(n.up, u4, sizeof u4);
  std::memcpy(n.ahead, a4, sizeof a4);
  std::memcpy(n.how, how, sizeof how);
  device_->SetTexture(kGlowLightSlot, {});  // (what this frame's surfaces read is written over below)
  // (the levels' slots, only some of them set for each pass below: emptied of what other passes left there, textures of
  // other kinds among it, which Vulkan's rules do not allow even where they are not read)
  for (int slot = 3; slot < 17; ++slot) device_->SetTexture(slot, {});
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &n, sizeof n);
  int w = (width_ + 3) / 4, h = (height_ + 3) / 4;
  auto groups = [](int size) { return static_cast<uint32_t>((size + 7) / 8); };
  device_->SetPipeline(glow_);
  device_->SetTexture(0, depth);
  device_->SetTexture(1, colour);
  device_->SetTexture(2, before_);
  device_->SetStorage(0, light_[0]);
  device_->SetStorage(1, where_[0]);
  device_->Dispatch(groups(w), groups(h));
  device_->SetTexture(1, {});
  device_->SetTexture(2, {});
  device_->SetPipeline(halve_);
  for (int k = 1; k < kLevels; ++k) {
    n.size[0] = static_cast<float>(w), n.size[1] = static_cast<float>(h), n.size[2] = 1.0f / static_cast<float>(w), n.size[3] = 1.0f / static_cast<float>(h);
    device_->SetConstants(1, &n, sizeof n);
    w = std::max((w + 1) / 2, 1), h = std::max((h + 1) / 2, 1);
    device_->SetStorage(0, light_[k]);
    device_->SetStorage(1, where_[k]);
    device_->SetTexture(3, light_[k - 1]);
    device_->SetTexture(10, where_[k - 1]);
    device_->Dispatch(groups(w), groups(h));
  }
  device_->SetStorage(1, {});
  // [glowroom] (what makes good that the fire is painted is made for the night's dark: by what daylight there is, less)
  n.size[0] = 1 / (1 + std::max(dusk, 0.0f) * std::max(daylight - 0.055f, 0.0f));  // (a clear night with its moon has 0.053)
  device_->SetConstants(1, &n, sizeof n);
  device_->SetPipeline(lay_);
  device_->SetStorage(0, out_);
  for (int k = 0; k < kLevels; ++k) device_->SetTexture(3 + k, light_[k]), device_->SetTexture(10 + k, where_[k]);
  device_->Dispatch(groups((width_ + 1) / 2), groups((height_ + 1) / 2));
  device_->SetStorage(0, {});
  for (int slot = 0; slot < 17; ++slot) device_->SetTexture(slot, {});
  lastViewProj_ = unjittered ? *unjittered : view.constants.viewProj;
  have_ = true;
}

}  // namespace render
