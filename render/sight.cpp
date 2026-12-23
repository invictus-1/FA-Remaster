#include "sight.h"

#include <algorithm>
#include <cmath>

namespace render {

// [nukefog] What another shader needs to know how much the fog of war will darken a pixel (volume_blasts.cpp): its constants and its
// texture at the places SIGHT_CONSTANTS and SIGHT_TEXTURE name.
const char* const kSightShaderBlock = R"hlsl(
cbuffer SightCamera : register(SIGHT_CONSTANTS) {
  float4 cameraRight;  // w: tan(half the field of view)
  float4 cameraUp;     // w: aspect
  float4 cameraBack;   // w: near distance
  float4 mapInfo;      // x, y: 1 / the map's size; z: what an unseen place keeps of its light; w: a place never seen
  float4 cover;        // x: what an unseen place under radar keeps; y: the water's level; z: [fogframe] how far outside the map the dimming is held (0: let go from the edge on)
  float4 playable;     // BoundaryPS: the part of the map that can be played now, x0, z0, x1, z1
  float4 boundary;     // BoundaryPS: x what lies outside keeps of its light (0: black); y 1: only on the map; z [closedsoft] over how many world units it dims (0: the map's edge's), without a shadow along the line close in
};
Texture2D sight : register(SIGHT_TEXTURE);

// What a place of the map (uv: x and z as shares of the map's size) keeps of its light by what is seen there.
float3 SightKeeps(float2 uv, float3 world) {
  float4 grid = sight.SampleLevel(samplerLinearClamp, uv, 0);  // seen now; seen at some time; radar; sonar
  float seen = smoothstep(0.2, 0.8, grid.r);
  float known = smoothstep(0.2, 0.8, grid.g);
  // (sonar tells of water only; with the modern water the depth here is the bed's, which lies under the level)
  float radar = smoothstep(0.2, 0.8, max(grid.b, world.y < cover.y + 0.3 ? grid.a : 0));
  // unseen: darker, and a little toward blue; never seen: as dark as the game's option says; under
  // radar it keeps a little more, where the ground is known at all
  float keeps = lerp(mapInfo.w, lerp(mapInfo.z, cover.x, radar), known);
  return lerp(float3(0.85, 0.95, 1.2) * keeps, 1, seen);
}

// What the picture's pixel at `position` keeps of its light, the scene there `depth` deep (the scene's depth: 0 the sky).
float3 SightAt(float4 position, float depth) {
  if (depth <= 0) return 1;  // the sky
  float away = cameraBack.w / depth;
  float2 ndc = float2(position.x * viewport.z * 2 - 1, 1 - position.y * viewport.w * 2);
  float3 world = cameraPosition + (cameraRight.xyz * (ndc.x * cameraRight.w * cameraUp.w) + cameraUp.xyz * (ndc.y * cameraRight.w) - cameraBack.xyz) * away;
  float2 uv = world.xz * mapInfo.xy;
  if (any(uv < 0) || any(uv > 1)) {
    // what the map lies in: left as it is; the world that goes on beyond the edge: dimmed as
    // ground the army knows and does not see, less and less the farther out
    float outside = OutsideMap(world);
    if (outside <= 0) return 1;
    // [fogframe] held as far out as the game's farthest zoom shows (cover.z), let go over as far again: let go from
    // the edge on, the land outside was at its full light some 700 units out, and at the farthest zoom a paler frame
    // lay round the dimmed map (and the clouds under the eye there undimmed), coming and going with the wheel
    float let = cover.z > 0 ? saturate((outside - cover.z) / cover.z) : saturate(outside * beyond.z * 1.5);
    float3 far = lerp(float3(0.85, 0.95, 1.2) * mapInfo.z, 1, let);
    // (beyondland) the soft edge: going on from what the fog of war is at the edge over twice the soft edge's
    // width, not dimmed all at once there
    [branch] if (beyondLand.x > 0.5) far = lerp(SightKeeps(saturate(uv), world), far, smoothstep(0, beyondLand.y * 2, outside));
    // [edgeframe] (Chris's Flicker.mp4, 2026-12-03: far out in a storm at night the lit map stood in a dark hard-edged
    // frame; laid over the finished picture the dimming takes the rain's and the mist's light too, which is most of
    // what is seen then) cover.w > 0: the world beyond goes on as the map's EDGE beside it is - lit where the army
    // sees the edge, dark where it does not - a little dimmer (cover.w of it) so that the edge is still found, and
    // back to its full light where the frame is let go. Never a frame darker than the map beside it.
    [branch] if (cover.w > 0) far = lerp(SightKeeps(saturate(uv), world) * lerp(1, cover.w, smoothstep(0, max(beyondLand.y * 2, 8), outside)), 1, let);
    return far;
  }
  return SightKeeps(uv, world);
}
)hlsl";

namespace {

// One triangle over the picture: the place under each pixel from the scene's depth (as decals.cpp
// finds it), and from the grid how much of it is seen.
const char kShader[] = R"hlsl(
#ifdef MSAA
Texture2DMS<float> sceneDepth : register(t1);
float DepthAt(int2 p) { return sceneDepth.Load(p, 0); }
#else
Texture2D<float> sceneDepth : register(t1);
float DepthAt(int2 p) { return sceneDepth.Load(int3(p, 0)); }
#endif

float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((id << 1) & 2, id & 2);
  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 PS(float4 position : SV_Position) : SV_Target { return float4(SightAt(position, DepthAt(int2(position.xy))), 1); }

// What lies outside the part of the map that can be played now.
float4 BoundaryPS(float4 position : SV_Position) : SV_Target {
  float depth = DepthAt(int2(position.xy));
  if (depth <= 0) return 1;  // the sky
  float away = cameraBack.w / depth;
  float2 ndc = float2(position.x * viewport.z * 2 - 1, 1 - position.y * viewport.w * 2);
  float3 world = cameraPosition + (cameraRight.xyz * (ndc.x * cameraRight.w * cameraUp.w) + cameraUp.xyz * (ndc.y * cameraRight.w) - cameraBack.xyz) * away;
  float outside = length(max(max(playable.xy - world.xz, world.xz - playable.zw), 0));
  if (outside <= 0) return 1;
  float2 uv = world.xz * mapInfo.xy;
  if (boundary.y > 0.5 && (any(uv < 0) || any(uv > 1))) return 1;  // (the original's: on the map only)
  if (boundary.x <= 0) return float4(0, 0, 0, 1);
  // (one pixel's width on the ground there, square to the line of sight: the line keeps its width
  // in the picture however far the camera is)
  float pixel = away * 2 * cameraRight.w * viewport.w;
  // [groundfix] (beyondland: World::beyondLand) the soft edge the map's own edge has (lighting.h, BeyondFar): dimmed and
  // turned toward blue little by little over beyondLand.y world units past the line, with a soft shadow along it fading
  // out over beyondLand.x pixels at any zoom, in place of the dark line
  [branch] if (beyondLand.x > 0.5 || boundary.z > 0) {  // ([closedsoft] without the land outside too: no line)
    float band = boundary.z > 0 ? boundary.z : beyondLand.y;
    float grow = smoothstep(0, band, outside);
    float3 keeps = lerp(1, float3(0.9, 0.95, 1.08) * boundary.x, grow);
    float shadow = beyondLand.z * (boundary.z > 0 ? 1 - smoothstep(6, 24, band / max(pixel, 1e-5)) : 1);  // (lighting.h, BeyondFar: from far up only)
    return float4(keeps * (1 - shadow * exp(-outside / max(pixel * beyondLand.x, 1e-4))), 1);
  }
  float edge = saturate(1 - outside / max(pixel * 1.6, 1e-4));
  return float4(float3(0.9, 0.95, 1.08) * boundary.x * (1 - 0.8 * edge), 1);
}
)hlsl";

}  // namespace

bool SightShade::Init(std::string* error) {
  std::string source = std::string(gSceneSamples > 1 ? "#define MSAA 1\n" : "") + "#define SIGHT_CONSTANTS b1\n#define SIGHT_TEXTURE t0\n" + kViewShaderBlock + kSightShaderBlock + kShader;
  gfx::PipelineDesc pd;
  pd.name = "sight";
  pd.vertexSource = pd.pixelSource = source;
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.depthTarget = false;
  pd.blend = gfx::Blend::Multiply;
  pd.colorFormat = kSceneFormat;
  pd.samples = gSceneSamples;
  pd.alphaWrite = false;
  pipeline_ = device_->CreatePipeline(pd, error);
  if (!pipeline_) return false;
  pd.name = "playable boundary";
  pd.pixelEntry = "BoundaryPS";
  boundary_ = device_->CreatePipeline(pd, error);
  return static_cast<bool>(boundary_);
}

void SightShade::Set(const std::vector<uint8_t>& grid, int cells) {
  grid_.clear();
  cells_ = 0;
  if (cells <= 0 || grid.size() < static_cast<size_t>(cells) * static_cast<size_t>(cells)) {
    if (texture_) device_->Destroy(texture_);
    texture_ = {};
    made_ = 0;
    fresh_ = false;
    return;
  }
  grid_ = grid;
  cells_ = cells;
  pixels_.resize(static_cast<size_t>(cells) * static_cast<size_t>(cells) * 4);
  for (size_t i = 0; i < static_cast<size_t>(cells) * static_cast<size_t>(cells); ++i) {
    // ([fogwar] how much of it a vision circle clears, where the grid says: the fog's soft round edge)
    const int share = (grid[i] & kSightShare) >> kSightShareShift;
    pixels_[i * 4] = static_cast<uint8_t>(share ? share * 17 : (grid[i] & kSightNow) ? 255 : 0);
    pixels_[i * 4 + 1] = (grid[i] & kSightEver) ? 255 : 0;
    pixels_[i * 4 + 2] = (grid[i] & kSightRadar) ? 255 : 0;
    pixels_[i * 4 + 3] = (grid[i] & kSightSonar) ? 255 : 0;
  }
  // (the same picture kept from grid to grid, its pixels sent in the frame, Upload: it was destroyed and made anew each
  // beat, ten a second: an upload buffer, a copy and a retired texture every time)
  if (texture_ && made_ == cells) {
    fresh_ = true;
    return;
  }
  if (texture_) device_->Destroy(texture_);
  gfx::TextureDesc td;
  td.width = td.height = cells;
  td.format = gfx::Format::RGBA8;
  td.data = pixels_.data();
  td.dataSize = pixels_.size();
  texture_ = device_->CreateTexture(td);
  made_ = texture_ ? cells : 0;
  fresh_ = false;
}

void SightShade::Upload() {
  if (!fresh_ || !texture_) return;
  device_->UpdateTexture(texture_, 0, 0, made_, made_, pixels_.data(), static_cast<uint32_t>(made_) * 4);
  fresh_ = false;
}

void SightShade::Constants(const View& view, const Camera& camera, float mapWidth, float mapHeight, float out[28]) const {
  Vec3 right, up, back;
  camera.Axes(&right, &up, &back);
  // [fogframe] how far outside the map the game's farthest zoom shows in a view of this shape (the map takes 1 / 1.4 of
  // the view: cloud_zoom.h, ZoomPath; the interface's camera), to its corner, and a third more for a camera one notch
  // nearer moved to the map's edge
  const float aspect = static_cast<float>(view.width) / static_cast<float>(view.height);
  const float across = std::max(mapWidth * 1.4f, mapHeight * 1.4f * aspect);
  const float reachX = std::max((across - mapWidth) * 0.5f, 0.0f), reachZ = std::max((across / aspect - mapHeight) * 0.5f, 0.0f);
  const float held = holdOutside ? std::sqrt(reachX * reachX + reachZ * reachZ) * 1.3f : 0.0f;
  const float constants[28] = {right.x, right.y, right.z, std::tan(camera.fovY * 0.5f),
                               up.x, up.y, up.z, aspect,
                               back.x, back.y, back.z, camera.zNear,
                               1 / mapWidth, 1 / mapHeight, darkness, neverSeen,
                               std::max(covered, darkness), waterLevel, held, frameByEdge ? edgeKeeps : 0.0f,
                               0, 0, 0, 0,
                               0, 0, 0, 0};
  std::copy(constants, constants + 28, out);
}

void SightShade::Bind(const View& view, const Camera& camera, float mapWidth, float mapHeight, int constantSlot, int textureSlot) {  // [nukefog]
  float constants[28] = {};
  const bool on = texture_ && shown && mapWidth > 0 && mapHeight > 0 && view.height > 0;
  if (on) Constants(view, camera, mapWidth, mapHeight, constants), constants[27] = 1;
  device_->SetConstants(constantSlot, constants, sizeof constants);
  device_->SetTexture(textureSlot, on ? texture_ : gfx::Texture{});
}

void SightShade::Draw(const View& view, const Camera& camera, gfx::Texture sceneDepth, float mapWidth, float mapHeight) {
  if (!texture_ || mapWidth <= 0 || mapHeight <= 0 || view.height <= 0) return;
  float constants[28];
  Constants(view, camera, mapWidth, mapHeight, constants);
  device_->SetPipeline(pipeline_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, constants, sizeof constants);
  device_->SetTexture(0, texture_);
  device_->SetTexture(1, sceneDepth);
  device_->Draw(3);
}

void SightShade::DrawBoundary(const View& view, const Camera& camera, gfx::Texture sceneDepth, const float rect[4], float mapWidth, float mapHeight, bool dimmed) {
  if (!boundary_ || mapWidth <= 0 || mapHeight <= 0 || view.height <= 0 || rect[2] <= rect[0] || rect[3] <= rect[1]) return;
  Vec3 right, up, back;
  camera.Axes(&right, &up, &back);
  const float constants[28] = {right.x, right.y, right.z, std::tan(camera.fovY * 0.5f),
                               up.x, up.y, up.z, static_cast<float>(view.width) / static_cast<float>(view.height),
                               back.x, back.y, back.z, camera.zNear,
                               1 / mapWidth, 1 / mapHeight, 0, 0,
                               0, 0, 0, 0,
                               rect[0], rect[1], rect[2], rect[3],
                               dimmed ? (closedSoft > 0 ? closedKeeps : outsideKeeps) : 0.0f, dimmed ? 0.0f : 1.0f, closedSoft, 0};
  device_->SetPipeline(boundary_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, constants, sizeof constants);
  device_->SetTexture(1, sceneDepth);
  device_->Draw(3);
}

}  // namespace render
