#include "bed_light.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace render {
namespace {

struct Constants {
  float area[4];     // x, z of the picture's corner, its side, a cell of the grid
  float lengths[4];  // 1 / the ocean's squares' lengths; w how much the waves lean for the rays
  float ground[4];   // the map's width and height, the ground's height unit, the water's level
  float sun[4];      // toward the light; w the grid's corner lies so far before the picture's (world units, both ways)
  float shift[4];    // xy where a ray lands under flat water, by a unit of depth; z the waves' lean once more (a coarse grid's); w how much of the net
};

const char kShader[] = R"hlsl(
cbuffer BedLight : register(b1) {
  float4 area, lengths, ground, sun, shift;
};
Texture2D slopes[3] : register(t0);
Texture2D<float> heights : register(t3);
SamplerState samplerLinear : register(s3);
struct VOut {
  float4 position : SV_Position;
  float2 water : TEXCOORD0;  // the place on the water it comes from
  float2 lattice : TEXCOORD1;
};
float GroundAt(float2 xz) {
  float2 p = clamp(xz, 0, ground.xy), f = floor(p), t = p - f;
  int2 c = int2(f), most = int2(ground.xy);
  float a = heights.Load(int3(min(c, most), 0)), b = heights.Load(int3(min(c + int2(1, 0), most), 0));
  float d = heights.Load(int3(min(c + int2(0, 1), most), 0)), e = heights.Load(int3(min(c + int2(1, 1), most), 0));
  return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y) * ground.z;
}
VOut VS(float2 corner : POSITION, uint patch : SV_InstanceID) {
  VOut o;
  // (whole cells of a lattice fixed to the world: the rays start at the same places while the camera moves)
  float2 cell = corner + float2(patch % PATCHES, patch / PATCHES) * PATCH;
  float2 water = area.xy - sun.w + cell * area.w;
  o.lattice = water;
  float depth = max(ground.w - GroundAt(water), 0);
  water -= shift.xy * min(depth, 30.0);  // (from where the light comes: the grid covers the bed, not the water)
  o.water = water;
  // How the waves lean there. The shallower, the shorter the ripples that focus their light just at the bed, and those are
  // finer than the ocean's squares hold: the rays bent more there in their place, so that the net runs on up to the shore.
  float still = ground.w - GroundAt(water);
  float more = clamp(3.2 / max(still, 0.1), 1.0, 6.0) * saturate(still * 4) * shift.z;
  float2 lean = 0;
  [unroll] for (int c = 0; c < 3; ++c) {
    float finest = max(log2(area.w * lengths[c] * 256), 0);  // (a cell's worth of samples)
    lean += slopes[c].SampleLevel(samplerLinear, water * lengths[c] + 0.5 / 256, finest).xy;
  }
  lean *= more * lengths.w;
  float3 n = normalize(float3(-lean.x, 1, -lean.y));
  float3 ray = refract(-sun.xyz, n, 1 / 1.33);
  float2 run = ray.xz / max(-ray.y, 0.2);
  float2 at = water + run * max(still, 0);
  at = water + run * max(ground.w - GroundAt(at), 0);  // (on a slope: the depth where it lands)
  float2 uv = (at - area.xy) / area.z;
  o.position = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0.5, 1);
  return o;
}
float4 PS(VOut i) : SV_Target {
  float2 dx = ddx(i.water), dy = ddy(i.water);
  float texel = area.z / SIZE, light = dx.x * dy.y - dx.y * dy.x;
  // (where the bed falls away steeply from the light the lattice, laid by the bed under it, folds on the water and has the
  // same water more than once: the folded part counts against the others, so that each ray lands once)
  float2 lx = ddx(i.lattice), ly = ddy(i.lattice);
  float side = (lx.x * ly.y - lx.y * ly.x) * light < 0 ? -1 : 1;
  return float4(side * min(abs(light) / (texel * texel), 10.0) * shift.w, 0, 0, 1);  // (on what the picture is cleared to: 1 - shift.w)
}
)hlsl";

}  // namespace

bool BedLight::Make() {
  if (tried_) return static_cast<bool>(pipeline_);
  tried_ = true;
  const std::string source = "#define PATCH " + std::to_string(kPatch) + "\n#define PATCHES " + std::to_string(kPatches) + "\n#define SIZE " + std::to_string(kSize) + "\n" + kShader;
  gfx::PipelineDesc pd;
  pd.name = "light on the bed";
  pd.vertexSource = pd.pixelSource = source;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, 0}};
  pd.stride = 8;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = pd.depthTarget = false;
  pd.blend = gfx::Blend::Additive;
  pd.colorFormat = gfx::Format::R16F;
  std::string why;
  pipeline_ = device_->CreatePipeline(pd, &why);
  if (!pipeline_) {
    fprintf(stderr, "render: the waves' light on the bed cannot be drawn (%s)\n", why.c_str());
    return false;
  }
  std::vector<float> corners;
  std::vector<uint16_t> order;
  for (int z = 0; z <= kPatch; ++z)
    for (int x = 0; x <= kPatch; ++x) corners.push_back(static_cast<float>(x)), corners.push_back(static_cast<float>(z));
  for (int z = 0; z < kPatch; ++z)
    for (int x = 0; x < kPatch; ++x) {
      const uint16_t a = static_cast<uint16_t>(z * (kPatch + 1) + x), b = static_cast<uint16_t>(a + kPatch + 1);
      for (const int i : {a + 0, b + 0, a + 1, a + 1, b + 0, b + 1}) order.push_back(static_cast<uint16_t>(i));
    }
  gfx::BufferDesc bd;
  bd.stride = 8;
  bd.size = static_cast<uint32_t>(corners.size() * sizeof(float)), bd.data = corners.data();
  vertices_ = device_->CreateBuffer(bd);
  bd.kind = gfx::BufferKind::Index;
  bd.stride = 2;
  bd.size = static_cast<uint32_t>(order.size() * sizeof(uint16_t)), bd.data = order.data();
  indices_ = device_->CreateBuffer(bd);
  gfx::TargetDesc td;
  td.width = td.height = kSize;
  td.format = gfx::Format::R16F;
  picture_ = device_->CreateTarget(td);
  return true;
}

bool BedLight::Draw(const View& view, const Camera& camera, const gfx::Texture slopes[3], const float lengths[3], gfx::Texture heights, float heightUnit,
                    float level, float mapWidth, float mapHeight) {
  shown_ = std::clamp((kGone - camera.distance) / (kGone - kWhole), 0.0f, 1.0f);
  if (!heights || shown_ <= 0 || view.constants.sunDirection[1] <= 0.01f || !Make() || !picture_) return false;
  if (unwaited && !device_->PipelineReady(pipeline_)) {  // [oceansoft]
    device_->HurryPipeline(pipeline_);
    return false;
  }
  // Its side by the camera's distance, in steps of a twelfth of a doubling (its texels, and the lattice its rays start on,
  // stay as they are while the camera moves over the ground)
  // (a step is left only well past its middle, so that a camera on the line between two does not go to and fro)
  const float at = std::log2(std::clamp(camera.distance, 12.0f, kGone)) * 12;
  if (std::fabs(at - static_cast<float>(step_)) > 0.7f) step_ = static_cast<int>(std::round(at));
  const float side = reach * std::exp2(static_cast<float>(step_) / 12);
  // (a cell of the lattice is three texels exactly: moved by whole cells, the texels too stay where they were on the ground)
  const float margin = side * 0.0625f, cell = (side + 2 * margin) / static_cast<float>(kPatch * kPatches);
  Constants k = {};
  area_[0] = std::floor((camera.target.x - side * 0.5f) / cell) * cell;
  area_[1] = std::floor((camera.target.z - side * 0.5f) / cell) * cell;
  area_[2] = 1 / side;
  area_[3] = side / kSize;
  k.area[0] = area_[0], k.area[1] = area_[1], k.area[2] = side, k.area[3] = cell;
  for (int c = 0; c < 3; ++c) k.lengths[c] = 1 / lengths[c];
  k.lengths[3] = bend;
  k.ground[0] = mapWidth, k.ground[1] = mapHeight, k.ground[2] = heightUnit, k.ground[3] = level;
  // (never flatter than about 17 degrees over the water: the light of a low sun is spread too thin to draw lines)
  const ViewConstants& c = view.constants;
  Vec3 sun{c.sunDirection[0], std::max(c.sunDirection[1], 0.3f), c.sunDirection[2]};
  sun = Normalize(sun);
  k.sun[0] = sun.x, k.sun[1] = sun.y, k.sun[2] = sun.z;
  k.sun[3] = std::round(margin / cell) * cell;
  const float flat = std::sqrt(sun.x * sun.x + sun.z * sun.z), bent = flat / 1.33f, down = std::sqrt(1 - bent * bent);
  if (flat > 1e-4f) k.shift[0] = -sun.x / flat * bent / down, k.shift[1] = -sun.z / flat * bent / down;
  k.shift[2] = std::clamp(std::sqrt(cell / 0.15f), 1.0f, 2.5f);  // (farther off the grid holds the longer waves alone, which lean less)
  k.shift[3] = shown_;
  gfx::PassDesc pass;
  pass.color = picture_;
  pass.clearValue[0] = 1 - shown_;
  device_->BeginPass(pass);
  device_->Mark("light on the bed");
  device_->SetPipeline(pipeline_);
  device_->SetConstants(1, &k, sizeof k);
  for (int s = 0; s < 3; ++s) device_->SetTexture(s, slopes[s]);
  device_->SetTexture(3, heights);
  device_->SetVertexBuffer(vertices_);
  device_->SetIndexBuffer(indices_);
  device_->DrawIndexed(kPatch * kPatch * 6, 0, 0, kPatches * kPatches);
  for (int s = 0; s < 4; ++s) device_->SetTexture(s, {});
  return true;
}

}  // namespace render
