// (planet_air.h)
#include "planet_air.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kMostCrystals = 512;   // (the nearest to what the camera looks at)
constexpr int kGlintsEach = 3;       // round each crystal

const char kShader[] = R"hlsl(
cbuffer PlanetAir : register(b1) {
  float4 box;       // xyz: the box's middle; w: its edge
  float4 velocity;  // xyz: world units a second; w: how much it sways
  float4 shape;     // x: half its width in pixels; y: world units per pixel at distance 1; z: how much of it shows; w: 0 ash, 1 glints in the box, 2 round the crystals
  float4 tint;      // its light, linear; w: how far from the box's middle the crystals' glints reach
  float4 shown;     // x: how many of the box show; y: over how many of them the last ones fade out
  float4 crystals[512];  // (shape.w 2) xyz: where; w: its number on the map
};
struct VOut {
  float4 position : SV_Position;
  float2 at : TEXCOORD0;
  float4 colour : TEXCOORD1;  // (w: how much of it shows)
};
float Hash1(float n) { return frac(sin(n * 12.9898) * 43758.5453); }

VOut VS(uint id : SV_VertexID) {
  uint one = id / 6, corner = id % 6;
  float n = float(one);
  float3 p;
  float fade;
  [branch] if (shape.w > 1.5) {
    float4 crystal = crystals[one / 3];
    n = crystal.w * 3 + float(one % 3);
    float round = Hash1(n + 0.7) * 6.2832 + time * 0.03 * (Hash1(n + 3.1) - 0.5), away = 0.6 + 6.5 * Hash1(n + 1.9) * Hash1(n + 8.3);
    p = crystal.xyz + float3(cos(round) * away, 0.5 + 5.5 * frac(Hash1(n + 4.4) + time * 0.012 * (0.5 + Hash1(n + 6.1))), sin(round) * away);
    fade = saturate((1 - distance(crystal.xz, box.xz) / tint.w) * 4);
  } else {
    float3 start = float3(Hash1(n + 0.13), Hash1(n * 1.7 + 4.1), Hash1(n * 2.3 + 9.7)) * box.w;
    float3 moved = start + velocity.xyz * (time * (0.6 + 0.8 * Hash1(n + 7.7)));
    moved.xz += velocity.w * float2(sin(time * (0.35 + 0.5 * Hash1(n + 2.2)) + n), cos(time * (0.3 + 0.5 * Hash1(n + 3.3)) + n * 1.3));
    float3 local = frac((moved - box.xyz) / box.w + 0.5);
    p = box.xyz + (local - 0.5) * box.w;
    float3 edge = abs(local - 0.5) * 2;
    fade = saturate((1 - max(edge.x, max(edge.y, edge.z))) * 6) * saturate((shown.x - n) / max(shown.y, 1));
  }
  float2 uv = corner == 0 ? float2(-1, -1) : corner == 1 ? float2(1, -1) : corner == 2 ? float2(1, 1)
            : corner == 3 ? float2(-1, -1) : corner == 4 ? float2(1, 1) : float2(-1, 1);
  float4 clip = mul(viewProj, float4(p, 1));
  float pixel = shape.y * max(clip.w, 0.01);
  float3 toEye = normalize(cameraPosition - p);
  float3 side = normalize(cross(float3(0, 1, 0), toEye)), up = cross(toEye, side);
  VOut o;
  o.at = uv;
  float size = shape.x * pixel;
  [branch] if (shape.w < 0.5) {  // ash: a flake that turns over as it falls; dark ones and pale ones
    float turn = time * (0.5 + Hash1(n + 5.1)) + n, over = time * (0.7 + 1.1 * Hash1(n + 6.6)) + n * 2.1;
    float sn = sin(turn), cs = cos(turn), thin = 0.35 + 0.65 * abs(cos(over));
    size *= 0.65 + 0.8 * Hash1(n + 9.2);
    float2 q = float2(uv.x, uv.y * thin);
    uv = float2(q.x * cs - q.y * sn, q.x * sn + q.y * cs);
    o.colour = float4(tint.rgb * lerp(0.16, 0.62, Hash1(n + 11.3)) * (0.75 + 0.25 * thin), shape.z * fade * (0.6 + 0.4 * Hash1(n + 5.5)));
  } else {  // a glint: dark most of the time, bright for a moment
    float flash = pow(0.5 + 0.5 * sin(time * (0.5 + 1.1 * Hash1(n + 2.9)) + n * 4.7), 26);
    o.colour = float4(tint.rgb * lerp(float3(0.75, 0.9, 1.15), float3(1.1, 0.95, 1.1), Hash1(n + 12.1)), shape.z * fade * flash);
    size *= 0.7 + 0.6 * Hash1(n + 9.2);
  }
  o.position = mul(viewProj, float4(p + (side * uv.x + up * uv.y) * size, 1));
  return o;
}

float Soft(VOut i) {
  float r = length(i.at);
  if (shape.w < 0.5) return saturate((1 - r) * 2);
  // (a bright middle and four short thin rays)
  float2 a = abs(i.at);
  return saturate(saturate(1 - r * 2.6) * 1.6 + 0.45 * saturate(1 - min(a.x, a.y) * 7) * saturate(1 - r));
}
float4 PS(VOut i) : SV_Target { return float4(i.colour.rgb, i.colour.a * Soft(i)); }
float4 ReactivePS(VOut i) : SV_Target { return float4(0.9, 0, 0, saturate(i.colour.a * Soft(i) * 2)); }
)hlsl";

struct AirConstants {
  float box[4], velocity[4], shape[4], tint[4], shown[4];
  float crystals[kMostCrystals][4];
};

}  // namespace

void PlanetAir::SetMap(const MapData& map) {
  crystals_.clear();
  for (const MapProp& p : map.props) {
    std::string name = p.blueprint.substr(p.blueprint.find_last_of("/\\") + 1);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    if (name.find("crystal") == std::string::npos) continue;
    crystals_.push_back({p.position.x, map.water.present ? std::max(p.position.y, map.water.elevation) : p.position.y, p.position.z});
  }
}

bool PlanetAir::Ready(bool reactive) {
  gfx::Pipeline& pipeline = reactive ? reactive_ : pipeline_;
  bool& tried = reactive ? reactiveTried_ : tried_;
  if (tried) return static_cast<bool>(pipeline);
  tried = true;
  const std::string source = std::string(kViewShaderBlock) + kShader;
  gfx::PipelineDesc pd;
  pd.name = reactive ? "a planet's air, into the reactive mask" : "a planet's air (ash, crystal dust)";
  pd.vertexSource = pd.pixelSource = source;
  if (reactive) pd.pixelEntry = "ReactivePS";
  pd.cull = gfx::Cull::None;
  pd.depthTest = !reactive;
  pd.depthWrite = false;
  pd.blend = gfx::Blend::Alpha;
  pd.colorFormat = reactive ? gfx::Format::R8 : kSceneFormat;
  pd.samples = reactive ? 1 : gSceneSamples;
  pd.alphaWrite = false;
  std::string why;
  pipeline = device_->CreatePipeline(pd, &why);
  if (!pipeline) fprintf(stderr, "render: %s cannot be drawn (%s)\n", pd.name, why.c_str());
  return static_cast<bool>(pipeline);
}

void PlanetAir::Draw(const View& view, const Camera& camera, float ash, float dust) {
  // (from high up none of it, earlier than the snow: there is little of it, and it is small)
  auto left = [&camera](float from, float to) {
    const float t = std::clamp((camera.distance - from) / (to - from), 0.0f, 1.0f);
    return 1 - t * t * (3 - 2 * t);
  };
  ash_ = std::clamp(ash, 0.0f, 1.0f) * left(450, 900);
  dust_ = std::clamp(dust, 0.0f, 1.0f) * left(260, 520);
  camera_ = camera;
  drawn_ = (ash_ > 0 || dust_ > 0) && view.height > 0;
  if (drawn_ && Ready(false)) Put(view, false);
}

void PlanetAir::DrawReactive(const View& view) {
  if (drawn_ && Ready(true)) Put(view, true);
  drawn_ = false;
}

void PlanetAir::Put(const View& view, bool reactive) {
  const ViewConstants& c = view.constants;
  AirConstants k{};
  const float edge = std::clamp(camera_.distance * 1.6f, 30.0f, 900.0f);
  const float pixels = std::clamp(windowShare, 0.25f, 1.0f);
  k.shape[1] = 2 * std::tan(camera_.fovY * 0.5f) / static_cast<float>(view.height) * pixelScale;
  k.box[0] = camera_.target.x;
  k.box[1] = camera_.target.y + edge * 0.25f;
  k.box[2] = camera_.target.z;
  device_->SetPipeline(reactive ? reactive_ : pipeline_);
  device_->SetConstants(0, &c, sizeof c);
  // (what the sky gives to what hangs in the air, as the snow's)
  const float light[3] = {(c.skyZenith[0] + c.skyHorizon[0]) * 0.6f, (c.skyZenith[1] + c.skyHorizon[1]) * 0.6f, (c.skyZenith[2] + c.skyHorizon[2]) * 0.6f};
  // in the two boxes of the ladder round the wanted size (weather.cpp, [rainladder], [fallpace])
  auto inBox = [&](float most) {
    for (int rung = 0; rung < 2; ++rung) {
      const float place = std::log2(edge) * 2, size = std::exp2((std::floor(place) + static_cast<float>(rung)) * 0.5f), ratio = size / edge;
      const float share = rung ? place - std::floor(place) : 1 - (place - std::floor(place));
      const float count = most * ratio * ratio * ratio;
      const float pace = size / 181.02f;
      AirConstants b = k;
      b.box[3] = size;
      for (float& v : b.velocity) v *= pace;
      b.shown[0] = count * share * 1.15f;
      b.shown[1] = std::max(count * 0.15f, 1.0f);
      device_->SetConstants(1, &b, sizeof b);
      const uint32_t drawn = static_cast<uint32_t>(std::ceil(std::min(count, b.shown[0])));
      if (drawn) device_->Draw(drawn * 6);
    }
  };
  if (ash_ > 0) {
    k.shape[0] = std::max(2.8f * pixels, 1.5f);
    k.shape[2] = 0.75f;
    k.shape[3] = 0;
    const float velocity[4] = {0.55f, -1.3f, 0.2f, 2.6f};
    std::copy(velocity, velocity + 4, k.velocity);
    // (grey: the sky's light with most of its colour taken out, a little warm)
    const float grey = (light[0] + light[1] + light[2]) / 3, warm[3] = {1.05f, 1.0f, 0.93f};
    for (int i = 0; i < 3; ++i) k.tint[i] = (light[i] * 0.25f + grey * 0.75f * warm[i]) * 0.62f;
    inBox(3600 * ash_);
  }
  if (dust_ > 0) {
    // (smaller and fainter from far: there are many crystals in a wide view)
    const float close = 1 - 0.5f * std::clamp((camera_.distance - 80) / 200, 0.0f, 1.0f);
    k.shape[0] = std::max(3.6f * pixels, 2.4f) * (0.5f + 0.5f * close);
    k.shape[2] = 0.95f * close * std::min(dust_ * 2, 1.0f);
    const float velocity[4] = {0.2f, -0.25f, 0.1f, 1.2f};
    std::copy(velocity, velocity + 4, k.velocity);
    for (int i = 0; i < 3; ++i) k.tint[i] = light[i] * 7;
    k.shape[3] = 1;
    inBox(900 * dust_);
    // round the crystals: the nearest to what the camera looks at
    const float reach = std::clamp(camera_.distance * 1.6f, 60.0f, 420.0f);
    std::vector<std::pair<float, size_t>> near;
    for (size_t i = 0; i < crystals_.size(); ++i) {
      const float x = crystals_[i].x - camera_.target.x, z = crystals_[i].z - camera_.target.z, d = x * x + z * z;
      if (d < reach * reach) near.emplace_back(d, i);
    }
    if (near.size() > kMostCrystals) {
      std::nth_element(near.begin(), near.begin() + kMostCrystals, near.end());
      near.resize(kMostCrystals);
    }
    for (size_t i = 0; i < near.size(); ++i) {
      const Vec3 at = crystals_[near[i].second];
      k.crystals[i][0] = at.x;
      k.crystals[i][1] = at.y;
      k.crystals[i][2] = at.z;
      k.crystals[i][3] = static_cast<float>(near[i].second);
    }
    k.shape[3] = 2;
    k.tint[3] = reach;
    device_->SetConstants(1, &k, sizeof k);
    if (!near.empty()) device_->Draw(static_cast<uint32_t>(near.size()) * kGlintsEach * 6);
  }
}

}  // namespace render
