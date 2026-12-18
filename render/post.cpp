#include "post.h"

#include "cinematic.h"  // [cinematic]

#include <algorithm>
#include <cstring>

#include "photo_look.h"

namespace render {
namespace {

// One triangle that covers the picture. The original look's colours are already what the screen
// shows. The modern look's are linear light: exposure, then a filmic curve (the fit of the ACES
// reference curve by K. Narkowicz), then the screen's gamma.
const char kShader[] = R"hlsl(
Texture2D scene : register(t0);
Texture2D glowPicture : register(t1);  // (black when there is none)

struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

VOut VS(uint id : SV_VertexID) {
  VOut o;
  o.uv = float2((id << 1) & 2, id & 2);
  o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
  return o;
}

// (the picture as it is, for the water to see through with one sample a pixel)
float4 Copy(VOut i) : SV_Target { return scene.Load(int3(i.position.xy, 0)); }

float3 Finished(float2 uv) {
  float3 c = scene.SampleLevel(samplerPointClamp, uv, 0).rgb;
  if (look > 0.5) {
    c += glowPicture.SampleLevel(samplerLinearClamp, uv, 0).rgb;
    c *= modern.z;
    c = saturate((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14));
    c = pow(c, 1.0 / 2.2);
  } else {
    // (the original's bloom, where it is on: added, the colours clamped as its 8-bit picture clamps them)
    c = saturate(c) + glowPicture.SampleLevel(samplerLinearClamp, uv, 0).rgb;
  }
  return saturate(c);
}

// (dither) The screen holds 256 levels a channel: a smooth dark gradient (a night or dusk sky, haze, a lamp's wide
// glow) written to it as it is shows its levels as bands. So the modern look's last pass adds a noise of one level
// before the write (each channel its own, two even numbers added: a triangle from -1 to 1 level, which leaves no
// level's edge and no pattern of its own), new every frame. The original's look is written as it was.
uint ScreenMix(uint x) {
  x = (x ^ (x >> 16)) * 0x6b43a9b5u;
  x = (x ^ (x >> 13)) * 0x9e2d61f3u;
  x = (x ^ (x >> 15)) * 0x4cf5ad43u;
  return x ^ (x >> 16);
}
float3 ScreenNoise(float2 pixel) {
  uint2 at = uint2(pixel);
  uint3 n;
  n.x = ScreenMix(at.x + ScreenMix(at.y + ScreenMix(uint(frac(time * 7.3) * 65536.0))));
  n.y = ScreenMix(n.x);
  n.z = ScreenMix(n.y);
  return ((float3(n & 0xffffu) + float3(n >> 16)) / 65535.0 - 1) * (look > 0.5 ? 1.0 / 255.0 : 0.0);
}

float4 PS(VOut i) : SV_Target { return float4(saturate(Finished(i.uv) + ScreenNoise(i.position.xy)), 1); }
// (before FSR 1, into a picture of half floats: nothing is lost there, and the noise is added where FSR writes to the screen)
float4 TargetPS(VOut i) : SV_Target { return float4(Finished(i.uv), 1); }

// [glitches] The same, sharpened (Post::sharpen; Chris's big test: "a lack of sharpness in some textures across the board ...
// extra sharpness so its more high res in looking is important"): each pixel pushed away from the mean of its four
// neighbours, as the screen shows them, by `sharpen.x`, less where they already span much of what the screen can show
// (the strong edges, which would ring, and what is near black or white), and never past the darkest and brightest of the
// five (no halo, no new jagged edge).
cbuffer Sharpen : register(b1) { float4 sharpen; };
float4 SharpPS(VOut i) : SV_Target {
  uint w, h;
  scene.GetDimensions(w, h);
  float2 px = 1.0 / float2(w, h);
  float3 c = Finished(i.uv);
  float3 n = Finished(i.uv - float2(0, px.y)), s = Finished(i.uv + float2(0, px.y));
  float3 e = Finished(i.uv + float2(px.x, 0)), wv = Finished(i.uv - float2(px.x, 0));
  float3 lo = min(c, min(min(n, s), min(e, wv))), hi = max(c, max(max(n, s), max(e, wv)));
  float3 room = sqrt(saturate(min(lo, 1 - hi) / max(hi, 1e-4)));
  float3 r = c + sharpen.x * room * (c - 0.25 * (n + s + e + wv)) * 2;
  return float4(saturate(clamp(r, lo, hi) + ScreenNoise(i.position.xy)), 1);
}
)hlsl";

// The glow (bloom): the picture made smaller step by step, keeping at the first step only what is
// brighter than the screen can show; then the small pictures laid back over each other from the
// smallest up, each spread a little. What comes out is added to the picture before it is mapped.
const char kGlowShader[] = R"hlsl(
cbuffer Glow : register(b1) {
  float4 glow;  // x, y: a step in the picture read, in its own 0..1; z: 1 = keep only the brightest; w: what the result is multiplied by
};
Texture2D source : register(t0);

struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

VOut VS(uint id : SV_VertexID) {
  VOut o;
  o.uv = float2((id << 1) & 2, id & 2);
  o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
  return o;
}

// smaller: four readings half a pixel of the picture read to each side of the middle: of a picture twice the size, the
// four pixels under this one
float4 Down(VOut i) : SV_Target {
  float3 c = 0;
  for (int k = 0; k < 4; ++k) {
    float2 at = i.uv + glow.xy * float2(k & 1 ? 1 : -1, k & 2 ? 1 : -1);
    float3 s = source.SampleLevel(samplerLinearClamp, at, 0).rgb;
    // (a pixel that is no number at all, or endless, must not be spread over the picture)
    if (!(dot(s, float3(1, 1, 1)) < 1e6)) s = 0;
    if (glow.z > 0.5) {
      // what of it is beyond what the screen shows, as the picture will be exposed
      float bright = max(s.r, max(s.g, s.b)) * modern.z;
      s *= saturate((bright - 0.9) / 1.2) * saturate(8 / max(bright, 1e-3));  // (and nothing blinding: one pixel must not flood the picture)
    }
    c += s;
  }
  return float4(c * (0.25 * glow.w), 1);  // (w: the strength, taken at the first step; 1 after)
}

// laid back, spread: nine readings round the place
float4 Up(VOut i) : SV_Target {
  float3 c = source.SampleLevel(samplerLinearClamp, i.uv, 0).rgb * 4;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(1, 0), 0).rgb * 2;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(-1, 0), 0).rgb * 2;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(0, 1), 0).rgb * 2;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(0, -1), 0).rgb * 2;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(1, 1), 0).rgb;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(-1, 1), 0).rgb;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(1, -1), 0).rgb;
  c += source.SampleLevel(samplerLinearClamp, i.uv + glow.xy * float2(-1, -1), 0).rgb;
  return float4(c * (glow.w / 16), 1);
}
)hlsl";

// The original look's bloom, as the original makes it (CBloomRenderer, read by the engine track, render
// 28): the picture at half its size, what glows (the picture's alpha: what the surfaces wrote) copied
// out, blurred along and across a number of times, and added to the picture. Targets of 8 bits, so
// every step clamps, as the original's.
// [whitelook] The glow is read from `glow`, the scene as it was drawn: what brings the scene up to the window's size or
// lays the lens over it (FSR 3, the depth of field) hands back a picture whose alpha is 1 everywhere, which made the land
// and the sea white (Chris, 2026-12-12).
const char kOriginalBloomShader[] = R"hlsl(
Texture2D source : register(t0);
Texture2D glow : register(t1);  // (Copy)
cbuffer Bloom : register(b1) {
  float4 bloom;  // copy: x GlowCopyScale, y GlowCopyAdd (the map's Bloom); blur: xy one texel of the picture read, the way it runs; z BlurScale
};

struct VOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

VOut VS(uint id : SV_VertexID) {
  VOut o;
  o.uv = float2((id << 1) & 2, id & 2);
  o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
  return o;
}

// (read at a half-size pixel's middle: the four pixels under it averaged, as the original's StretchRect;
// then its CopyGlowingPS, MinimumGlow 0.02)
float4 Copy(VOut i) : SV_Target {
  float4 c = saturate(source.SampleLevel(samplerLinearClamp, i.uv, 0));
  float a = saturate((saturate(glow.SampleLevel(samplerLinearClamp, i.uv, 0).a) - 0.02) * bloom.x + bloom.y);
  return float4(c.rgb * a, a * a);
}

// (the original's 7 taps on whole texels, times BlurScale)
float4 Blur(VOut i) : SV_Target {
  const float weight[7] = {0.102734, 0.120985, 0.176033, 0.199471, 0.176033, 0.120985, 0.102734};
  float4 c = 0;
  [unroll] for (int k = 0; k < 7; ++k) c += weight[k] * source.SampleLevel(samplerLinearClamp, i.uv + bloom.xy * (k - 3), 0);
  return saturate(c * bloom.z);
}
)hlsl";

// The temporal upscaler's reactive mask (Post::Reactive): where what came after the solid scene (smoke,
// sparks, beams, the shimmer over heat) changed the picture, and by how much, as FSR's own automatic mask
// takes it: both pictures brought into 0..1 first, the largest change of a channel; [lenstwinkle] as AMD's own
// defaults (cutoff 0.2, then 0.9), nothing under the cutoff: the soft ramp below it (change x 2) took a lamp's faint beam
// over its own lens as a third reactive, so FSR 3 kept little of the lens's past frames and the sub-pixel lens showed the
// jitter's cycle (an SACU's lamp head dimmed every 22 frames at 0.59: Chris's re-test, 2026-11-06)
const char kReactiveShader[] = R"hlsl(
Texture2D opaque : register(t0);
Texture2D finished : register(t1);
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((id << 1) & 2, id & 2);
  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
float3 Squeezed(float3 c) { return c / (1 + max(max(c.r, c.g), c.b)); }
float PS(float4 position : SV_Position) : SV_Target {
  float3 a = Squeezed(opaque.Load(int3(position.xy, 0)).rgb * modern.z), b = Squeezed(finished.Load(int3(position.xy, 0)).rgb * modern.z);
  float change = max(max(abs(a.r - b.r), abs(a.g - b.g)), abs(a.b - b.b));
  return change > 0.2 ? 0.9 : 0;
}
)hlsl";

// [fsrthin] The temporal upscaler's mask of what is animated WITHOUT motion (Post::Animated): the water. The water writes
// no depth, so a pixel it covers holds the bed's depth: where the scene's surface lies under the water's level (and a
// reach above it, for the swell and the surf's run up the sand) the pixel is taken as water. A pixel with nothing behind
// it (the far plane) is water where its line of sight goes down under the level. The jitter is left out (half a pixel).
// And what came after the solid scene (dust, smoke, sparks, beams: Post::KeepOpaque's picture against the finished one,
// as the reactive mask reads them) wherever it changed the picture by more than a little: the reactive mask begins at a
// change of 0.2, and under it a drifting puff of dust is animated without motion all the same.
const char kAnimatedShader[] = R"hlsl(
Texture2D<float> sceneDepth : register(t0);
Texture2D opaque : register(t1);
Texture2D finished : register(t2);
Texture2D<float> groundHeights : register(t3);  // (Terrain::HeightTexture, one a grid point)
cbuffer Animated : register(b1) {
  float4 cameraRight;  // w: tan(half the field of view)
  float4 cameraUp;     // w: aspect
  float4 cameraBack;   // w: near distance
  float4 surface;      // x: the water's level and its reach, less the eye's height (very high: no water); y: the least change of what came after (0: not looked at)
  float4 ground;       // x, y: the map's width and height; z: world units of the heights' largest value (0: no ground given); w: how far above it a thing stands up
};
float3 Squeezed(float3 c) { return c / (1 + max(max(c.r, c.g), c.b)); }
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((id << 1) & 2, id & 2);
  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
float PS(float4 position : SV_Position) : SV_Target {
  if (surface.y > 0) {
    float3 a = Squeezed(opaque.Load(int3(position.xy, 0)).rgb * modern.z), b = Squeezed(finished.Load(int3(position.xy, 0)).rgb * modern.z);
    if (max(max(abs(a.r - b.r), abs(a.g - b.g)), abs(a.b - b.b)) > surface.y) return 1;
  }
  float depth = sceneDepth.Load(int3(position.xy, 0));
  float2 ndc = float2(position.x * viewport.z * 2 - 1, 1 - position.y * viewport.w * 2);
  float3 ray = cameraRight.xyz * (ndc.x * cameraRight.w * cameraUp.w) + cameraUp.xyz * (ndc.y * cameraRight.w) - cameraBack.xyz;
  bool water = surface.x > -1e8;
  if (depth <= 0) return water && ray.y < 0 && surface.x < 0 ? 1 : 0;
  float away = cameraBack.w / depth;
  if (water && ray.y * away < surface.x) return 1;
  // the ground itself, and what lies low on it (grass, stones): not above the highest of the four grid points round the
  // place by more than ground.w (as the energy shields' StandsUp)
  if (ground.z > 0) {
    float3 p = cameraPosition + ray * away;
    if (all(p.xz >= 0) && all(p.xz <= ground.xy)) {
      int2 c = int2(floor(p.xz)), most = int2(ground.xy);
      float g = max(max(groundHeights.Load(int3(min(c, most), 0)), groundHeights.Load(int3(min(c + int2(1, 0), most), 0))),
                    max(groundHeights.Load(int3(min(c + int2(0, 1), most), 0)), groundHeights.Load(int3(min(c + int2(1, 1), most), 0))));
      if (p.y <= g * ground.z + ground.w) return 1;
    }
  }
  return 0;
}
)hlsl";

}  // namespace

bool Post::Init(std::string* error) {
  std::string source = std::string(kViewShaderBlock) + kShader;
  ApplyCinematic(&source, CinematicPart::kPresent);  // [cinematic] (nothing when off)
  gfx::PipelineDesc pd;
  pd.name = "present";
  pd.vertexSource = pd.pixelSource = source;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pipeline_ = device_->CreatePipeline(pd, error);
  if (!pipeline_) return false;
  pd.name = "present, sharpened";  // [glitches] (sharpen)
  pd.pixelEntry = "SharpPS";
  sharpened_ = device_->CreatePipeline(pd, error);
  if (!sharpened_) return false;
  pd.pixelEntry = "TargetPS";
  pd.name = "present, before FSR";
  pd.depthTarget = false;
  pd.colorFormat = gfx::Format::RGBA16F;  // (dither)
  toTarget_ = device_->CreatePipeline(pd, error);
  if (!toTarget_) return false;
  pd.name = "picture copied";
  pd.pixelEntry = "Copy";
  pd.colorFormat = kSceneFormat;
  copy_ = device_->CreatePipeline(pd, error);
  if (!copy_) return false;
  pd.name = "finished picture copied";
  pd.colorFormat = gfx::Format::RGBA8;
  copyFinished_ = device_->CreatePipeline(pd, error);
  if (!copyFinished_) return false;
  pd.pixelEntry = "PS";
  pd.colorFormat = gfx::Format::RGBA8;
  pd.depthTarget = true;
  std::string glow = std::string(kViewShaderBlock) + kGlowShader;
  pd.name = "glow, smaller";
  pd.vertexSource = pd.pixelSource = glow;
  pd.pixelEntry = "Down";
  pd.colorFormat = kSceneFormat;
  pd.depthTarget = false;
  glowDown_ = device_->CreatePipeline(pd, error);
  if (!glowDown_) return false;
  pd.name = "glow, laid back";
  pd.pixelEntry = "Up";
  pd.blend = gfx::Blend::Additive;
  glowUp_ = device_->CreatePipeline(pd, error);
  if (!glowUp_) return false;
  {  // the original look's bloom
    std::string bloom = std::string(kViewShaderBlock) + kOriginalBloomShader;
    pd.vertexSource = pd.pixelSource = bloom;
    pd.blend = gfx::Blend::Opaque;
    pd.colorFormat = gfx::Format::RGBA8;
    pd.name = "original bloom, what glows";
    pd.pixelEntry = "Copy";
    bloomCopy_ = device_->CreatePipeline(pd, error);
    if (!bloomCopy_) return false;
    pd.name = "original bloom, blurred";
    pd.pixelEntry = "Blur";
    bloomBlur_ = device_->CreatePipeline(pd, error);
    if (!bloomBlur_) return false;
  }
  {  // the temporal upscaler's reactive mask
    std::string reactive = std::string(kViewShaderBlock) + kReactiveShader;
    pd.vertexSource = pd.pixelSource = reactive;
    pd.name = "reactive mask";
    pd.pixelEntry = "PS";
    pd.colorFormat = gfx::Format::R8;
    reactiveMask_ = device_->CreatePipeline(pd, error);
    if (!reactiveMask_) return false;
    std::string animated = std::string(kViewShaderBlock) + kAnimatedShader;  // [fsrthin]
    pd.vertexSource = pd.pixelSource = animated;
    pd.name = "animated mask";
    animatedMask_ = device_->CreatePipeline(pd, error);
    if (!animatedMask_) return false;
  }
  // a black picture for when there is no glow
  const uint8_t black[4] = {0, 0, 0, 255};
  gfx::TextureDesc td;
  td.width = td.height = 1;
  td.format = gfx::Format::RGBA8;
  td.data = black;
  td.dataSize = sizeof black;
  black_ = device_->CreateTexture(td);
  return true;
}

void Post::BeginScene(int width, int height, const float clearColor[4]) {
  if (width != width_ || height != height_ || !color_) {
    for (gfx::Texture t : {color_, depth_, depthCopy_, drawn_, behind_, ldr_, opaque_, reactive_, composition_, animated_})
      if (t) device_->Destroy(t);
    depthCopy_ = {};
    drawn_ = {};
    behind_ = {};
    ldr_ = {};
    opaque_ = {};
    reactive_ = {};
    composition_ = {};  // [falltrail]
    animated_ = {};     // [fsrthin]
    gfx::TargetDesc td;
    td.width = width;
    td.height = height;
    td.format = kSceneFormat;
    std::memcpy(td.clearValue, clearColor, sizeof td.clearValue);
    color_ = device_->CreateTarget(td);  // the picture as the last pass reads it
    behind_ = device_->CreateTarget(td);  // a copy taken on the way (CopyBehind)
    td.samples = gSceneSamples;
    if (gSceneSamples > 1) drawn_ = device_->CreateTarget(td);  // what is drawn into, several samples a pixel
    td.format = gfx::Format::D32;
    depth_ = device_->CreateTarget(td);
    width_ = width;
    height_ = height;
  }
  gfx::PassDesc pass;
  pass.color = drawn_ ? drawn_ : color_;
  pass.depth = depth_;
  std::memcpy(pass.clearValue, clearColor, sizeof pass.clearValue);
  device_->BeginPass(pass);
}

void Post::ContinueScene() {
  gfx::PassDesc pass;
  pass.color = drawn_ ? drawn_ : color_;
  pass.depth = depth_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
}

bool Post::CopyBehind() {
  if (!behind_) return false;
  if (drawn_) {
    device_->Resolve(drawn_, behind_);
    return true;
  }
  if (device_->SupportsTextureCopy() && device_->CopyTexture(color_, behind_)) return true;
  // (one sample a pixel: nothing to resolve, the picture copied by drawing it)
  if (!copy_) return false;
  gfx::PassDesc pass;
  pass.color = behind_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
  device_->SetPipeline(copy_);
  device_->SetTexture(0, color_);
  device_->Draw(3);
  device_->SetTexture(0, {});
  return true;
}

bool Post::CopyDepth() {
  if (!depth_ || drawn_ || !device_->SupportsTextureCopy()) return false;
  if (!depthCopy_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = gfx::Format::D32;
    depthCopy_ = device_->CreateTarget(td);
    if (!depthCopy_) return false;
  }
  return device_->CopyTexture(depth_, depthCopy_);
}

void Post::KeepOpaque() {
  keptOpaque_ = false;
  if (drawn_ || !copy_) return;  // (one sample a pixel only)
  if (!opaque_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = kSceneFormat;
    opaque_ = device_->CreateTarget(td);
    if (!opaque_) return;
  }
  gfx::PassDesc pass;
  pass.color = opaque_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
  device_->SetPipeline(copy_);
  device_->SetTexture(0, color_);
  device_->Draw(3);
  device_->SetTexture(0, {});
  keptOpaque_ = true;
}

gfx::Texture Post::Reactive(const std::function<void()>& more) {
  if (!keptOpaque_ || !reactiveMask_) return {};
  if (!reactive_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = gfx::Format::R8;
    reactive_ = device_->CreateTarget(td);
    if (!reactive_) return {};
  }
  gfx::PassDesc pass;
  pass.color = reactive_;
  pass.clearColor = false;  // (the mask is drawn over every pixel)
  device_->BeginPass(pass);
  device_->SetPipeline(reactiveMask_);
  device_->SetTexture(0, opaque_);
  device_->SetTexture(1, color_);
  device_->Draw(3);
  device_->SetTexture(0, {});
  device_->SetTexture(1, {});
  if (more) more();
  keptOpaque_ = false;
  return reactive_;
}

gfx::Texture Post::Animated(const View& view, const float axes[12], float eyeHeight, float waterLevel, float leastChange, gfx::Texture groundHeights,
                            float mapWidth, float mapHeight, float heightUnit, float standsUp) {  // [fsrthin]
  if (!animatedMask_ || !depth_ || width_ <= 0 || height_ <= 0) return {};
  if (!animated_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = gfx::Format::R8;
    animated_ = device_->CreateTarget(td);
    if (!animated_) return {};
  }
  float k[20];
  std::memcpy(k, axes, 12 * sizeof(float));
  const bool ground = groundHeights && heightUnit > 0;
  k[16] = mapWidth, k[17] = mapHeight, k[18] = ground ? heightUnit : 0, k[19] = standsUp;
  const bool after = keptOpaque_ && opaque_ && leastChange > 0;  // (KeepOpaque's picture of this frame; before Reactive, which ends it)
  k[12] = waterLevel - eyeHeight;
  k[13] = after ? leastChange : 0;
  k[14] = k[15] = 0;
  gfx::PassDesc pass;
  pass.color = animated_;
  pass.clearColor = false;  // (the mask is drawn over every pixel)
  device_->BeginPass(pass);
  device_->SetPipeline(animatedMask_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, k, sizeof k);
  device_->SetTexture(0, depth_);
  device_->SetTexture(1, after ? opaque_ : color_);
  device_->SetTexture(2, color_);
  device_->SetTexture(3, ground ? groundHeights : depth_);  // (not read without a ground)
  device_->Draw(3);
  for (int slot = 0; slot < 4; ++slot) device_->SetTexture(slot, {});
  return animated_;
}

gfx::Texture Post::Composition(const std::function<void()>& draw) {  // [falltrail]
  if (!draw || width_ <= 0 || height_ <= 0) return {};
  if (!composition_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = gfx::Format::R8;
    composition_ = device_->CreateTarget(td);
    if (!composition_) return {};
  }
  gfx::PassDesc pass;
  pass.color = composition_;
  device_->BeginPass(pass);
  draw();
  return composition_;
}

bool Post::BeginKept() {
  if (!keptOpaque_ || !opaque_) return false;
  gfx::PassDesc pass;
  pass.color = opaque_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
  return true;
}

void Post::UpscaleTemporal(Fsr3* fsr3, Fsr3::Inputs in, int screenWidth, int screenHeight) {
  upscaledNow_ = false;
  if (!fsr3 || drawn_ || !color_ || screenWidth <= 0 || screenHeight <= 0) return;
  if (!upscaled_ || upscaledWidth_ != screenWidth || upscaledHeight_ != screenHeight) {
    if (upscaled_) device_->Destroy(upscaled_);
    gfx::TargetDesc td;
    td.width = screenWidth;
    td.height = screenHeight;
    td.format = kSceneFormat;
    td.storage = true;
    upscaled_ = device_->CreateTarget(td);
    upscaledWidth_ = screenWidth;
    upscaledHeight_ = screenHeight;
    if (!upscaled_) return;
  }
  if (!in.color) in.color = color_;
  if (!in.depth) in.depth = depth_;
  if (in.renderWidth <= 0 || in.renderHeight <= 0) {
    in.renderWidth = width_;
    in.renderHeight = height_;
  }
  fsr3->Run(in, upscaled_, screenWidth, screenHeight);
  upscaledNow_ = true;
}

void Post::SizeFinishing(int width, int height) {
  if (width == finishWidth_ && height == finishHeight_ && glowSteps_[0]) return;
  for (gfx::Texture& t : glowSteps_) {
    if (t) device_->Destroy(t);
    t = {};
  }
  for (gfx::Texture& t : bloom_) {
    if (t) device_->Destroy(t);
    t = {};
  }
  {  // the glow's smaller pictures: a half, a quarter, ... of the picture
    gfx::TargetDesc small;
    small.width = width;
    small.height = height;
    small.format = kSceneFormat;
    for (int i = 0; i < kGlowSteps; ++i) {
      small.width = std::max(1, small.width / 2);
      small.height = std::max(1, small.height / 2);
      glowSteps_[i] = device_->CreateTarget(small);
      glowWidth_[i] = small.width;
      glowHeight_[i] = small.height;
    }
  }
  {  // the original look's bloom: two pictures of 8 bits at half the size
    gfx::TargetDesc half;
    half.width = std::max(1, width / 2);
    half.height = std::max(1, height / 2);
    half.format = gfx::Format::RGBA8;
    for (gfx::Texture& t : bloom_) t = device_->CreateTarget(half);
    bloomWidth_ = half.width;
    bloomHeight_ = half.height;
  }
  finishWidth_ = width;
  finishHeight_ = height;
}

void Post::BeginColorOnly() {
  gfx::PassDesc pass;
  pass.color = drawn_ ? drawn_ : color_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
}

void Post::Present(const View& view, Upscaler* upscaler, int screenWidth, int screenHeight) {
  if (drawn_) device_->Resolve(drawn_, color_);
  // (brought up by FSR 3 this frame: its picture at the screen's size is finished, and FSR 1 is not run)
  const bool upscaled = upscaledNow_ && upscaled_ && !shown;
  upscaledNow_ = false;
  gfx::Texture picture = upscaled ? upscaled_ : shown ? shown : color_;
  const int pictureWidth = upscaled ? upscaledWidth_ : width_, pictureHeight = upscaled ? upscaledHeight_ : height_;
  if (beforeFinish && !shown) picture = beforeFinish(picture, pictureWidth, pictureHeight, depth_, width_, height_);  // (cinecam: depth of field)
  SizeFinishing(pictureWidth, pictureHeight);
  // the glow (modern look): smaller and smaller, then laid back over each other into the first
  const bool glowing = view.constants.look > 0.5f && glow > 0 && glowSteps_[0];
  if (glowing) {
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    for (int i = 0; i < kGlowSteps; ++i) {
      gfx::PassDesc step;
      step.color = glowSteps_[i];
      step.clearColor = false;  // (drawn over every pixel)
      device_->BeginPass(step);
      const int w = i ? glowWidth_[i - 1] : pictureWidth, h = i ? glowHeight_[i - 1] : pictureHeight;
      const float c[4] = {0.5f / static_cast<float>(w), 0.5f / static_cast<float>(h), i ? 0.0f : 1.0f, i ? 1.0f : glow / static_cast<float>(kGlowSteps)};
      device_->SetPipeline(glowDown_);
      device_->SetConstants(0, &view.constants, sizeof view.constants);
      device_->SetConstants(1, c, sizeof c);
      device_->SetTexture(0, i ? glowSteps_[i - 1] : picture);
      device_->Draw(3);
    }
    for (int i = kGlowSteps - 2; i >= 0; --i) {
      gfx::PassDesc step;
      step.color = glowSteps_[i];
      step.clearColor = false;
      device_->BeginPass(step);
      const float c[4] = {1.0f / static_cast<float>(glowWidth_[i + 1]), 1.0f / static_cast<float>(glowHeight_[i + 1]), 0, 1};
      device_->SetPipeline(glowUp_);
      device_->SetConstants(0, &view.constants, sizeof view.constants);
      device_->SetConstants(1, c, sizeof c);
      device_->SetTexture(0, glowSteps_[i + 1]);
      device_->Draw(3);
    }
    // (the first now holds all of them; the strength was taken at the first step)
  }
  // the original look's bloom: what glows copied out at half the size, then blurred along and across
  const bool blooming = view.constants.look < 0.5f && originalBloom.on && bloom_[0] && bloom_[1];
  if (blooming) {
    auto run = [&](gfx::Texture into, gfx::Pipeline pipeline, gfx::Texture from, const float c[4]) {
      gfx::PassDesc step;
      step.color = into;
      step.clearColor = false;  // (drawn over every pixel)
      device_->BeginPass(step);
      device_->SetPipeline(pipeline);
      device_->SetConstants(0, &view.constants, sizeof view.constants);
      device_->SetConstants(1, c, 4 * sizeof(float));
      device_->SetTexture(0, from);
      device_->Draw(3);
    };
    const float copy[4] = {originalBloom.copyScale, originalBloom.copyAdd, 0, 0};
    device_->SetTexture(1, shown ? shown : color_);  // [whitelook]
    run(bloom_[0], bloomCopy_, picture, copy);
    const float along[4] = {1.0f / static_cast<float>(bloomWidth_), 0, originalBloom.blurScale, 0};
    const float across[4] = {0, 1.0f / static_cast<float>(bloomHeight_), originalBloom.blurScale, 0};
    for (int k = 0; k < originalBloom.blurCount; ++k) {
      run(bloom_[1], bloomBlur_, bloom_[0], along);
      run(bloom_[0], bloomBlur_, bloom_[1], across);
    }
  }
  // (photolook) the photographic look: its eye meters the picture (it dispatches), then the last pass is its own
  PhotoFinish* const photo =
      photoFinish && view.constants.look > 0.5f && photoFinish->Prepare(view, picture, pictureWidth, pictureHeight) ? photoFinish : nullptr;
  // drawn smaller than the screen: the picture as a screen shows it first, then FSR brings it up
  const bool scaled = !upscaled && upscaler && screenWidth > 0 && screenHeight > 0 && (screenWidth != width_ || screenHeight != height_);
  if (scaled && !ldr_) {
    gfx::TargetDesc td;
    td.width = width_;
    td.height = height_;
    td.format = gfx::Format::RGBA16F;  // (dither: the 256 levels only at the screen)
    ldr_ = device_->CreateTarget(td);
  }
  gfx::PassDesc pass;
  if (scaled && ldr_) {
    pass.color = ldr_;
    pass.clearColor = photo != nullptr;  // (drawn over every pixel, but for the photographic look's comparison panels)
  } else {
    pass.window = true;
    pass.clearColor = false;
  }
  device_->BeginPass(pass);
  if (photo) {  // (photolook)
    photo->Finish(view, scaled && ldr_, picture, glowing ? glowSteps_[0] : blooming ? bloom_[0] : black_);
  } else {
    // ([glitches] sharpened at the screen's size only: not before an upscaler, which sharpens after itself)
    const bool sharp = sharpen > 0 && !(scaled && ldr_) && !upscaled && sharpened_;
    device_->SetPipeline(scaled && ldr_ ? toTarget_ : sharp ? sharpened_ : pipeline_);
    device_->SetConstants(0, &view.constants, sizeof view.constants);
    if (sharp) {
      const float k[4] = {std::min(sharpen, 1.0f), 0, 0, 0};
      device_->SetConstants(1, k, sizeof k);
    }
    device_->SetTexture(0, picture);
    device_->SetTexture(1, glowing ? glowSteps_[0] : blooming ? bloom_[0] : black_);
    device_->Draw(3);
  }
  if (scaled && ldr_)
    upscaler->Run(ldr_, width_, height_, screenWidth, screenHeight, view.constants.look > 0.5f ? 1.0f / 255.0f : 0.0f, view.constants.time);
}

gfx::Texture Post::KeepFinished(gfx::Texture window, int width, int height) {
  if (!window || !copyFinished_ || width <= 0 || height <= 0) return {};
  if (!finished_ || finishedWidth_ != width || finishedHeight_ != height) {
    if (finished_) device_->Destroy(finished_);
    gfx::TargetDesc td;
    td.width = width;
    td.height = height;
    td.format = gfx::Format::RGBA8;
    finished_ = device_->CreateTarget(td);
    finishedWidth_ = width;
    finishedHeight_ = height;
    if (!finished_) return {};
  }
  gfx::PassDesc pass;
  pass.color = finished_;
  pass.clearColor = pass.clearDepth = false;
  device_->BeginPass(pass);
  device_->SetPipeline(copyFinished_);
  device_->SetTexture(0, window);
  device_->Draw(3);
  device_->SetTexture(0, {});
  gfx::PassDesc back;  // (as Present's own: the window's colour kept, its depth cleared)
  back.window = true;
  back.clearColor = false;
  device_->BeginPass(back);
  return finished_;
}

}  // namespace render
