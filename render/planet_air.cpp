// (planet_air.h)
#include "planet_air.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr int kMostCrystals = 512;   // (the nearest to what the camera looks at)
constexpr int kGlintsEach = 6;       // round each crystal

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
  float flare : TEXCOORD2;    // (a glint with four short rays)
};
float Hash1(float n) { return frac(sin(n * 12.9898) * 43758.5453); }

VOut VS(uint id : SV_VertexID) {
  uint one = id / 6, corner = id % 6;
  float n = float(one);
  float3 p;
  float fade;
  [branch] if (shape.w > 1.5) {
    float4 crystal = crystals[one / 6];
    n = crystal.w * 6 + float(one % 6);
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
  o.flare = 0;
  float size = shape.x * pixel;
  [branch] if (shape.w < 0.5) {  // ash: a flake that turns over as it falls; dark ones and pale ones
    float turn = time * (0.5 + Hash1(n + 5.1)) + n, over = time * (0.7 + 1.1 * Hash1(n + 6.6)) + n * 2.1;
    float sn = sin(turn), cs = cos(turn), thin = 0.35 + 0.65 * abs(cos(over));
    // (three sizes: most of them small, one in ten large)
    float kind = Hash1(n + 9.2);
    size *= kind < 0.6 ? 0.6 : kind < 0.9 ? 1.0 : 1.6;
    float2 q = float2(uv.x, uv.y * thin);
    uv = float2(q.x * cs - q.y * sn, q.x * sn + q.y * cs);
    o.colour = float4(tint.rgb * (Hash1(n + 11.3) < 0.2 ? 0.7 : lerp(0.04, 0.32, Hash1(n + 13.9))) * (0.75 + 0.25 * thin), shape.z * fade * (0.6 + 0.4 * Hash1(n + 5.5)));
  } else {  // a glint: dark most of the time, bright for a moment
    float flash = pow(0.5 + 0.5 * sin(time * (0.5 + 1.1 * Hash1(n + 2.9)) + n * 4.7), 26);
    o.colour = float4(tint.rgb * lerp(float3(0.35, 1.0, 1.15), float3(0.85, 0.5, 1.25), Hash1(n + 12.1)), shape.z * fade * flash);
    o.flare = Hash1(n + 14.3) < 0.033 ? 1 : 0;
    size *= (0.5 + 0.35 * Hash1(n + 9.2)) * (1 + o.flare);
  }
  o.position = mul(viewProj, float4(p + (side * uv.x + up * uv.y) * size, 1));
  return o;
}

float Soft(VOut i) {
  float r = length(i.at);
  if (shape.w < 0.5) return saturate((1 - r) * 2);
  // (soft and round; one in thirty a bright middle and four short thin rays)
  if (i.flare < 0.5) return saturate(1 - r) * saturate(1.5 - r);
  float2 a = abs(i.at);
  return saturate(saturate(1 - r * 2.6) * 1.6 + 0.45 * saturate(1 - min(a.x, a.y) * 7) * saturate(1 - r));
}
float4 PS(VOut i) : SV_Target { return float4(i.colour.rgb, i.colour.a * Soft(i)); }
float4 ReactivePS(VOut i) : SV_Target { return float4(0.9, 0, 0, saturate(i.colour.a * Soft(i) * 2)); }
)hlsl";

// Mist: two level sheets over each place, all cut from one drifting field, so that they join. Steam: a wisp that rises, widens
// and is gone, again and again, each time from a little beside.
constexpr int kMostVapour = 1024;
const char kVapourShader[] = R"hlsl(
cbuffer Vapour : register(b1) {
  float4 vapour; // x: 0 mist, 1 steam; y: how much; z: the camera's near distance; w: a sheet's half width
  float4 tint;   // its light, linear; w: how far from `middle` it reaches
  float4 middle;
  float4 places[1024];  // xyz; w: how much there
};
#ifdef MSAA
Texture2DMS<float> sceneDepth : register(t3);
#else
Texture2D<float> sceneDepth : register(t3);
#endif
struct VOut {
  float4 position : SV_Position;
  float3 world : TEXCOORD0;
  float4 at : TEXCOORD1;  // xy: -1..1 across; z: how much of it shows; w: its number
};
float Hash1(float n) { return frac(sin(n * 12.9898) * 43758.5453); }
VOut VS(uint id : SV_VertexID) {
  uint quad = id / 6, corner = id % 6, one = vapour.x < 0.5 ? quad / 2 : quad;
  float2 uv = corner == 0 ? float2(-1, -1) : corner == 1 ? float2(1, -1) : corner == 2 ? float2(1, 1)
            : corner == 3 ? float2(-1, -1) : corner == 4 ? float2(1, 1) : float2(-1, 1);
  float4 place = places[one];
  float n = frac(place.x * 0.137 + place.z * 0.071) * 517;
  VOut o;
  o.at = float4(uv, vapour.y * place.w * saturate((1 - distance(place.xz, middle.xz) / tint.w) * 5), n);
  [branch] if (vapour.x < 0.5) {
    o.world = place.xyz + float3(uv.x * vapour.w, 0.9 + 1.5 * float(quad & 1), uv.y * vapour.w);
    o.at.w = float(quad & 1);
  } else {
    float lasts = 9 + 8 * Hash1(n), turn = time / lasts + Hash1(n + 1.3), age = frac(turn), again = floor(turn) % 64;
    float3 p = place.xyz + float3(Hash1(n + again + 2.1) - 0.5, 0, Hash1(n + again + 5.7) - 0.5) * 9;
    float wide = 5 + 8 * age, tall = (8 + 9 * age) * (0.75 + 0.5 * Hash1(n + 3.9));
    p += float3(2.6 * age + 0.8 * sin(time * 0.4 + n), tall * 0.55 + 4 * age, 1.1 * age);
    float3 toEye = normalize(cameraPosition - p), side = normalize(cross(float3(0, 1, 0), toEye)), up = normalize(cross(toEye, side) + float3(0, 1, 0));
    // (a long wisp, leaning over with the wind as it rises)
    o.world = p + side * (uv.x * wide) + up * (uv.y * tall) + float3(1.6, 0, 0.7) * (uv.y * (1 + 2 * age));
    float shown = smoothstep(0, 0.3, age) * (1 - smoothstep(0.45, 1, age));
    o.at.z *= shown;
  }
  o.position = mul(viewProj, float4(o.world, 1));
  return o;
}
float4 PS(VOut i) : SV_Target {
#ifdef MSAA
  float d = sceneDepth.Load(int2(i.position.xy), 0);
#else
  float d = sceneDepth.Load(int3(i.position.xy, 0));
#endif
  float gap = (d > 0 ? vapour.z / d : 1e9) - i.position.w;
  if (gap <= 0) discard;
  float r = length(i.at.xy), a;
  [branch] if (vapour.x < 0.5) {
    // (by the height it hangs over what lies under it, not by the way the eye looks: the same from every side)
    float over = gap * abs(normalize(i.world - cameraPosition).y);
    float2 q = i.world.xz + float2(time * 0.55, time * 0.2) * (1 + 0.5 * i.at.w);
    float field = CloudNoise(float3(q * 0.026, time * 0.010 + i.at.w * 3.7)) * 0.58 + CloudNoise(float3(q.yx * 0.071 + 5.3, time * 0.022)) * 0.29 +
                  CloudNoise(float3(float2(q.x * 0.8 - q.y * 0.6, q.x * 0.6 + q.y * 0.8) * 0.19 + 1.9, time * 0.05)) * 0.13;
    a = smoothstep(0.33, 0.78, field) * saturate(1 - r) * saturate(1.6 - r) * saturate(over / 1.1) * saturate((i.position.w - 18) / 60);
  } else {
    // (it winds, and fades out sideways, at its foot and at its top)
    float across = i.at.x + 0.42 * sin(i.at.y * 2.9 + i.at.w - time * 0.35);
    float2 q = float2(across * 1.6, i.at.y * 2.3) + i.at.w;
    q += 0.5 * (CloudNoise(float3(q * 0.9, i.at.w + time * 0.05)) - 0.5);
    float field = CloudNoise(float3(q.x, q.y - time * 0.22, i.at.w + time * 0.06)) * 0.6 + CloudNoise(float3(q * 2.6 - float2(0, time * 0.4), i.at.w * 1.7)) * 0.4;
    float beside = saturate(1 - across * across * 2.4) * saturate(3 - 3 * abs(i.at.x));
    a = smoothstep(0.36, 0.8, field) * beside * beside * smoothstep(-1, -0.2, i.at.y) * (1 - smoothstep(-0.1, 1, i.at.y)) * saturate(gap / 5) * saturate((i.position.w - 10) / 30);
  }
  return float4(tint.rgb, saturate(a * i.at.z));
}
)hlsl";

struct VapourConstants {
  float vapour[4], tint[4], middle[4];
  float places[kMostVapour][4];
};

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
  // Where its vapour lies. Mist: on water with land both ways across (a river, a narrow bay), on the flat beside it, and in
  // hollows. Steam: off the land alone, most of it off slopes and where trees stand.
  mistPlaces_.clear();
  steamPlaces_.clear();
  if (map.heights.empty()) return;
  const float w = static_cast<float>(map.width), h = static_cast<float>(map.height), sea = map.water.present ? map.water.elevation : -1e9f;
  auto jitter = [](int x, int z, int k) {
    const float v = std::sin(static_cast<float>(x) * 12.99f + static_cast<float>(z) * 78.23f + static_cast<float>(k) * 37.7f) * 437.585f;
    return v - std::floor(v);
  };
  auto ground = [&](float x, float z) { return map.Height(std::clamp(x, 0.0f, w), std::clamp(z, 0.0f, h)); };
  constexpr float kMistCell = 17, kSteamCell = 9;
  for (int cz = 0; static_cast<float>(cz) * kMistCell < h; ++cz)
    for (int cx = 0; static_cast<float>(cx) * kMistCell < w; ++cx) {
      const float x = (static_cast<float>(cx) + jitter(cx, cz, 1)) * kMistCell, z = (static_cast<float>(cz) + jitter(cx, cz, 2)) * kMistCell;
      if (x > w || z > h) continue;
      const float y = ground(x, z);
      float much = 0;
      if (y < sea + 1.5f) {
        for (int k = 0; k < 4; ++k) {
          const float dx = std::cos(static_cast<float>(k) * 0.7854f), dz = std::sin(static_cast<float>(k) * 0.7854f);
          float to[2] = {1e9f, 1e9f};
          for (int side = 0; side < 2; ++side)
            for (float far = 6; far <= 66; far += 6) {
              const float ax = x + dx * (side ? -far : far), az = z + dz * (side ? -far : far);
              if (ax < 0 || az < 0 || ax > w || az > h) break;
              if (ground(ax, az) > sea + 0.3f) {
                to[side] = far;
                break;
              }
            }
          much = std::max(much, std::clamp((110 - to[0] - to[1]) / 40, 0.0f, 1.0f));
        }
      } else {
        float round = 0;
        for (int k = 0; k < 8; ++k) round += ground(x + std::cos(static_cast<float>(k) * 0.7854f) * 28, z + std::sin(static_cast<float>(k) * 0.7854f) * 28) / 8;
        much = std::clamp((round - y - 1.2f) / 3, 0.0f, 1.0f) * 0.55f;
      }
      if (much > 0.05f) mistPlaces_.push_back({{x, std::max(y, sea), z}, much});
    }
  const int across = static_cast<int>(w / kSteamCell) + 1, down = static_cast<int>(h / kSteamCell) + 1;
  std::vector<uint8_t> trees(static_cast<size_t>(across) * static_cast<size_t>(down));
  for (const MapProp& p : map.props) {
    std::string name = p.blueprint;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    const int x = static_cast<int>(p.position.x / kSteamCell), z = static_cast<int>(p.position.z / kSteamCell);
    if (name.find("tree") != std::string::npos && x >= 0 && z >= 0 && x < across && z < down) trees[static_cast<size_t>(z * across + x)] = 1;
  }
  for (int cz = 0; cz < down; ++cz)
    for (int cx = 0; cx < across; ++cx) {
      const float x = (static_cast<float>(cx) + jitter(cx, cz, 3)) * kSteamCell, z = (static_cast<float>(cz) + jitter(cx, cz, 4)) * kSteamCell;
      if (x > w || z > h) continue;
      const float y = ground(x, z);
      if (y < sea + 1) continue;
      const float steep = std::hypot(ground(x + 3, z) - ground(x - 3, z), ground(x, z + 3) - ground(x, z - 3)) / 6;
      const float much = trees[static_cast<size_t>(cz * across + cx)] ? 1.0f : std::clamp(steep * 2, 0.25f, 0.9f);
      if (jitter(cx, cz, 5) < 0.12f + 0.3f * much) steamPlaces_.push_back({{x, y, z}, much});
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

void PlanetAir::DrawVapour(const View& view, const Camera& camera, gfx::Texture sceneDepth, float mist, float steam) {
  if (!vapourTried_) {
    vapourTried_ = true;
    const std::string source = std::string(gSceneSamples > 1 ? "#define MSAA 1\n" : "") + kViewShaderBlock + kVapourShader;
    gfx::PipelineDesc pd;
    pd.name = "a planet's vapour (mist, steam)";
    pd.vertexSource = pd.pixelSource = source;
    pd.cull = gfx::Cull::None;
    pd.depthTest = pd.depthWrite = false;  // (the shader tests the scene's depth itself)
    pd.depthTarget = false;
    pd.blend = gfx::Blend::Alpha;
    pd.colorFormat = kSceneFormat;
    pd.samples = gSceneSamples;
    pd.alphaWrite = false;
    std::string why;
    vapour_ = device_->CreatePipeline(pd, &why);
    if (!vapour_) fprintf(stderr, "render: %s cannot be drawn (%s)\n", pd.name, why.c_str());
  }
  if (!vapour_) return;
  const ViewConstants& c = view.constants;
  auto put = [&](const std::vector<Place>& places, bool rising, float much, float reach, float full) {
    if (places.empty() || much <= 0.004f) return;
    std::vector<std::pair<float, size_t>> near;
    for (size_t i = 0; i < places.size(); ++i) {
      const float x = places[i].at.x - camera.target.x, z = places[i].at.z - camera.target.z, d = x * x + z * z;
      if (d < reach * reach) near.emplace_back(d, i);
    }
    if (near.empty()) return;
    if (near.size() > kMostVapour) {  // (the nearest, fading out where they end)
      std::nth_element(near.begin(), near.begin() + kMostVapour, near.end());
      reach = std::sqrt(near[kMostVapour].first);
      near.resize(kMostVapour);
    }
    VapourConstants k{};
    k.vapour[0] = rising ? 1.0f : 0.0f;
    k.vapour[1] = much * full;
    k.vapour[2] = camera.zNear;
    k.vapour[3] = 27;
    const float sky[3] = {c.skyZenith[0] + c.skyHorizon[0], c.skyZenith[1] + c.skyHorizon[1], c.skyZenith[2] + c.skyHorizon[2]}, grey = (sky[0] + sky[1] + sky[2]) / 3;
    for (int i = 0; i < 3; ++i) k.tint[i] = rising ? (sky[i] * 0.35f + grey * 0.65f) * 0.58f : (sky[i] * 0.75f + grey * 0.25f) * 0.5f;  // (what the sky gives it, nearer to white)
    k.tint[3] = reach;
    k.middle[0] = camera.target.x;
    k.middle[2] = camera.target.z;
    for (size_t i = 0; i < near.size(); ++i) {
      const Place& p = places[near[i].second];
      const float at[4] = {p.at.x, p.at.y, p.at.z, p.much};
      std::copy(at, at + 4, k.places[i]);
    }
    device_->SetPipeline(vapour_);
    device_->SetConstants(0, &c, sizeof c);
    device_->SetConstants(1, &k, sizeof k);
    device_->SetTexture(3, sceneDepth);
    device_->Draw(static_cast<uint32_t>(near.size()) * (rising ? 6 : 12));
  };
  auto left = [&camera](float from, float to) { return 1 - std::clamp((camera.distance - from) / (to - from), 0.0f, 1.0f); };
  put(mistPlaces_, false, mist * left(700, 1300), std::clamp(camera.distance * 2.2f, 150.0f, 1500.0f), 0.13f);
  put(steamPlaces_, true, steam * left(300, 600), std::clamp(camera.distance * 1.6f, 90.0f, 420.0f), 0.24f);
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
    k.shape[0] = std::max(3.3f * pixels, 1.7f);
    k.shape[2] = 0.85f;
    k.shape[3] = 0;
    const float velocity[4] = {1.2f, -0.95f, 0.45f, 2.6f};
    std::copy(velocity, velocity + 4, k.velocity);
    // (grey: the sky's light with most of its colour taken out, a little warm)
    const float grey = (light[0] + light[1] + light[2]) / 3, warm[3] = {1.05f, 1.0f, 0.93f};
    for (int i = 0; i < 3; ++i) k.tint[i] = (light[i] * 0.25f + grey * 0.75f * warm[i]) * 0.62f;
    inBox(36000 * ash_);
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
    inBox(350 * dust_);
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
