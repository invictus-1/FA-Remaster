#include "ray_scene.h"
#include "marks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "jobs.h"  // [mcrec]
#include "linalg.h"
#include "mesh_renderer.h"
#include "models.h"
#include "scmap.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// A level's colour (RayScene): its albedo's average over a small level of the texture (about 4 x 4; the holes
// of leaves, by the albedo's alpha, left out), and its team colour's share, the specular's alpha averaged, or for
// leaves their coverage, the albedo's alpha averaged.
const char kAverage[] = RENDER_PROP_LOOK_HLSL R"hlsl(
Texture2D albedo : register(t0);
Texture2D specular : register(t1);
RWTexture2D<float4> colours : register(u0);
cbuffer Entry : register(b1) {
  uint4 entry;  // x: the entry; y: 1 = the albedo's alpha says where its holes are
  float4 propLook;  // [proplooks] (PropLook::Shader)
};
[numthreads(1, 1, 1)] void CS() {
  uint w, h, levels;
  albedo.GetDimensions(0, w, h, levels);
  uint level = levels > 3 ? levels - 3 : levels - 1;
  uint lw = max(w >> level, 1u), lh = max(h >> level, 1u);
  float3 sum = 0;
  float weight = 0, texels = 0;
  for (uint y = 0; y < min(lh, 8u); ++y)
    for (uint x = 0; x < min(lw, 8u); ++x) {
      float4 c = albedo.Load(int3(x, y, level));
      c.rgb = PropColour(c.rgb, propLook);
      float a = entry.y ? c.a : 1;
      sum += c.rgb * a;
      weight += a;
      texels += 1;
    }
  specular.GetDimensions(0, w, h, levels);
  level = levels > 3 ? levels - 3 : levels - 1;
  lw = max(w >> level, 1u);
  lh = max(h >> level, 1u);
  float team = 0, n = 0;
  for (uint j = 0; j < min(lh, 8u); ++j)
    for (uint i = 0; i < min(lw, 8u); ++i) {
      team += specular.Load(int3(i, j, level)).a;
      n += 1;
    }
  float share = entry.y ? (texels > 0 ? weight / texels : 1) : (n > 0 ? team / n : 0);
  colours[uint2(entry.x % 1024, entry.x / 1024)] = float4(weight > 0 ? sum / weight : float3(0.5, 0.5, 0.5), share);
}
)hlsl";

// A solid level's triangles as the rays see them (RayScene, the triangle table: kRayShaderBlock says how an entry is
// laid out), read from its vertex and index buffers: for each, its colour, the albedo read over the triangle (at its
// middle and halfway from there to each corner, at the texture's level whose texels come nearest a quarter of the
// triangle in size), its team colour's share there (the specular's alpha, as kAverage takes it), and the way it faces in
// the model's own space (from its corners: the side they go round anticlockwise, as the passes draw front faces in
// this right-handed world; a sliver with no area, by its corners' normals). A thread for each triangle.
const char kTriangles[] = R"hlsl(
ByteAddressBuffer vertices : register(t0, space1);  // ScmVertex (models.h): 68 bytes, the position at 0, the normal at 12, uv0 at 48
ByteAddressBuffer indices : register(t1, space1);   // three to a triangle, 16 bits (two to a word, the first low) or 32
Texture2D albedo : register(t0);
Texture2D specular : register(t1);
RWTexture2D<float4> table : register(u0);
cbuffer Level : register(b1) {
  uint4 level;  // x: its first entry in the table; y: its triangles; z: 1 = indices of 32 bits; w: the table's first row
};
uint Corner(uint i) {
  if (level.z) return indices.Load(i * 4);
  uint two = indices.Load((i >> 1) * 4);
  return i & 1 ? two >> 16 : two & 0xffff;
}
float3 VertexAt(uint v, uint offset) { return asfloat(vertices.Load3(v * 68 + offset)); }
float2 UvAt(uint v) { return asfloat(vertices.Load2(v * 68 + 48)); }
// a texture over the triangle a b c (its places in the texture)
float4 Over(Texture2D t, float2 a, float2 b, float2 c) {
  uint w, h, levels;
  t.GetDimensions(0, w, h, levels);
  float2 ab = (b - a) * float2(w, h), ac = (c - a) * float2(w, h);
  float texels = abs(ab.x * ac.y - ab.y * ac.x) * 0.5;  // (its area in the texture's texels)
  // (a whole level: NVIDIA's Direct3D 12 and Vulkan drivers blend between two levels differently, measured
  // 2026-10-17 on an RTX 4090: a level between two gave the backends' check views a mean difference of 0.05, a
  // whole one 0.000)
  float lod = floor(0.5 * log2(max(texels * 0.25, 1)) + 0.5);
  float2 m = (a + b + c) / 3;
  return (t.SampleLevel(samplerLinear, m, lod) + t.SampleLevel(samplerLinear, (m + a) * 0.5, lod) +
          t.SampleLevel(samplerLinear, (m + b) * 0.5, lod) + t.SampleLevel(samplerLinear, (m + c) * 0.5, lod)) * 0.25;
}
[numthreads(64, 1, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  if (id.x >= level.y) return;
  uint a = Corner(id.x * 3), b = Corner(id.x * 3 + 1), c = Corner(id.x * 3 + 2);
  float2 ua = UvAt(a), ub = UvAt(b), uc = UvAt(c);
  float3 colour = saturate(Over(albedo, ua, ub, uc).rgb);
  float share = saturate(Over(specular, ua, ub, uc).a);
  float3 pa = VertexAt(a, 0), face = cross(VertexAt(b, 0) - pa, VertexAt(c, 0) - pa);
  float area = length(face);
  float3 n = area > 1e-12 ? face / area : VertexAt(a, 12) + VertexAt(b, 12) + VertexAt(c, 12);
  n = dot(n, n) > 1e-12 ? normalize(n) : float3(0, 1, 0);
  uint3 c8 = uint3(round(colour * 255));
  uint e = level.x + id.x;
  table[uint2(e % 1024, level.w + e / 1024)] = float4(float(c8.r + c8.g * 256 + c8.b * 65536), share, BounceOct(n));
}
)hlsl";

// What each instance is, for every shader that traces (kRayShaderBlock's t37), from its data and its level's colour:
// rgb its albedo (linear; a unit's team colour in by its share), a 0..1 for leaves (their coverage), 2 something
// solid, 3 the ground, 4 the water; and in the rows after (count.y on) the rest of it: rgb its team colour (linear),
// a its level's first entry in the triangle table + 1, negative for what takes no team colour, 0 for none. A thread
// for each instance.
const char kResolve[] = R"hlsl(
Texture2D colours : register(t0);
StructuredBuffer<uint4> instanceData : register(t0, space1);
RWTexture2D<float4> picture : register(u0);
cbuffer Count : register(b1) {
  uint4 count;  // x: how many instances; y: the row the rest of what each is begins at
};
float3 Lin(float3 c) { return pow(max(c, 0), 2.2); }
[numthreads(64, 1, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  uint i = id.x;
  if (i >= count.x) return;
  uint4 info = instanceData[i];
  float4 o, rest = 0;
  if (info.y & 1) o = float4(0, 0, 0, 3);
  else if (info.y & 2) o = float4(0.02, 0.05, 0.08, 4);
  else {
    float4 e = colours.Load(int3(info.x % 1024, info.x / 1024, 0));
    float3 team = float3(info.z & 255, (info.z >> 8) & 255, (info.z >> 16) & 255) / 255.0;
    o.rgb = lerp(Lin(e.rgb), Lin(team), info.y & 12 ? 0 : e.a);
    o.a = info.y & 8 ? saturate(e.a) : 2;
    rest = float4(Lin(team), info.y & 12 ? -float(info.w) : float(info.w));
  }
  picture[uint2(i % 1024, i / 1024)] = o;
  picture[uint2(i % 1024, count.y + i / 1024)] = rest;
}
)hlsl";

// The check view (RayScene::Check): a ray from the camera through each pixel; what it meets lit by the sun,
// whose shadow another ray finds, and by the sky. The ground by its own normals (the terrain's normal map) and a
// colour of its own; a model by the triangle met (RaySurfaceAt: its colour and the way it faces).
const char kCheck[] = R"hlsl(
RWTexture2D<float4> picture : register(u0);
cbuffer RayCheck : register(b1) {
  row_major float4x4 back;  // the picture's -1..1 and depth to the world (the inverse of the view's matrix)
  float4 size;              // x, y the picture's width and height; z, w the map's
};
[numthreads(8, 8, 1)] void CS(uint3 id : SV_DispatchThreadID) {
  if (id.x >= (uint)size.x || id.y >= (uint)size.y) return;
  float2 ndc = (id.xy + 0.5) / size.xy * float2(2, -2) + float2(-1, 1);
  float4 a = mul(back, float4(ndc, 1, 1)), b = mul(back, float4(ndc, 0.5, 1));
  float3 from = a.xyz / a.w, d = normalize(b.xyz / b.w - from);
  const uint seed = RayHash(id.x * 1973 + id.y * 9277 + 1);
  RayHit hit;
  float3 c;
  if (RayTrace(from, d, 0, 1e6, 0xff, seed, hit)) {
    float3 p = from + d * hit.t, albedo, n;
    RaySurfaceAt(hit, p, d, size.zw, albedo, n);
    c = RayLitAt(p, n, albedo, seed, 48);
  } else {
    c = skyZenith.w > 0.5 ? ComputedSky(d) : float3(0.4, 0.5, 0.65);
  }
  picture[id.xy] = float4(c, 1);
}
)hlsl";

// What the rays see of a level: solid surfaces only (not glass, shields, effects' shapes and the like).
bool Solid(const ModelLod& l) {
  return !l.glass && !l.shield && !l.hidden && !l.blend && l.unlit == 0 && l.nuke == 0 && !l.frame && !l.shell && l.impact == 0 &&
         !l.fades && !l.remasteredEffect && !l.chrome;
}

// The level of a model that rays meet: its coarsest solid one (a tree's coarsest is a card that faces the camera: the one before it).
// [farlevel] Of a unit with a fifth level, the fourth: rays meet a model near the camera too, and the fifth is made for one a few pixels high.
const ModelLod* RayLevel(const Model& model) {
  const size_t levels = model.levelPixels.size() == 4 && model.lods.size() == 5 ? 4 : model.lods.size();
  for (size_t i = levels; i-- > 0;)
    if (const ModelLod& l = model.lods[i]; Solid(l) && l.vertices && l.indices && l.vertexCount && l.indexCount) return &l;
  return nullptr;
}

uint32_t Pack(const float* c) {
  auto b = [](float v) { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
  return b(c[0]) | (b(c[1]) << 8) | (b(c[2]) << 16) | 0xff000000u;
}

constexpr int kColoursWide = 1024, kColoursHigh = 64;  // (65,536 levels' colours)
constexpr uint32_t kMostInstances = 1024 * RayScene::kInstanceRows;  // (what each instance is: 131,072 at most)
constexpr uint32_t kTableEntries = 1024 * RayScene::kTableRows;      // (the triangle table's room)
static_assert(RayScene::kInstanceRows == 128 && RayScene::kTableRow == 256, "kRayShaderBlock's numbers (ray_scene.h)");

}  // namespace

RayScene::~RayScene() {
  if (refitted + rebuilt > 0)  // [cardcost] (refit)
    printf("render: the ray tracing scene: %llu frames refitted, %llu built to be refitted\n",  // ([logsink] information)
            static_cast<unsigned long long>(refitted), static_cast<unsigned long long>(rebuilt));
  for (auto& [serial, level] : levels_) device_->Destroy(level.structure);
  for (gfx::Structure s : {scene_, ground_, water_}) device_->Destroy(s);
  for (gfx::Buffer b : {groundVertices_, groundIndices_, waterVertices_, instanceData_}) device_->Destroy(b);
  for (gfx::Texture t : {colours_, picture_, instancesPicture_}) device_->Destroy(t);
  for (gfx::Pipeline p : {average_, triangles_, check_, resolve_}) device_->Destroy(p);
}

void RayScene::Average(const ModelLod& lod, uint32_t colour) {
  struct {
    uint32_t entry[4];
    float look[4];
  } c = {{colour, lod.alphaCut > 0 || lod.leaves ? 1u : 0u, 0, 0}, {lod.propLook[0], lod.propLook[1], lod.propLook[2], lod.propLook[3]}};
  device_->SetPipeline(average_);
  device_->SetConstants(1, &c, sizeof c);
  device_->SetTexture(0, lod.albedo);
  device_->SetTexture(1, lod.specular);
  device_->SetStorage(0, colours_);
  device_->Dispatch(1);
}

void RayScene::Forget(const Model& model) {  // [rocks]
  for (const ModelLod& lod : model.lods) {
    std::erase(recolour_, &lod);
    std::erase(prepared_, &lod);
    if (const auto pre = premade_.find(lod.serial); pre != premade_.end()) device_->Destroy(pre->second), premade_.erase(pre);
    const auto it = levels_.find(lod.serial);
    if (it == levels_.end()) continue;
    device_->Destroy(it->second.structure);
    free_.push_back(it->second);
    levels_.erase(it);
  }
}

bool RayScene::Init(std::string* error) {
  available_ = false;
  if (!device_->RayTracing()) {
    if (error) *error = "no ray tracing on this device or backend";
    return false;
  }
  const std::string average = std::string(kViewShaderBlock) + kAverage, check = std::string(kViewShaderBlock) + kRayShaderBlock + kCheck;
  gfx::ComputeDesc cd;
  cd.name = "rays: a level's colour";
  cd.source = average;
  average_ = device_->CreateCompute(cd, error);
  const std::string triangles = std::string(kViewShaderBlock) + kTriangles;
  cd.name = "rays: a level's triangles";
  cd.source = triangles;
  if (average_) triangles_ = device_->CreateCompute(cd, error);
  cd.name = "rays: the check view";
  cd.source = check;
  if (triangles_) check_ = device_->CreateCompute(cd, error);
  const std::string resolve = std::string(kViewShaderBlock) + kResolve;
  cd.name = "rays: what each instance is";
  cd.source = resolve;
  if (check_) resolve_ = device_->CreateCompute(cd, error);
  gfx::TargetDesc td;
  td.storage = true;
  td.width = kColoursWide;
  td.height = kColoursHigh;
  td.format = gfx::Format::RGBA8;
  if (resolve_) colours_ = device_->CreateTarget(td);
  td.width = 1024;  // (what each instance is, the rest of it, the triangle table: kRayShaderBlock)
  td.height = static_cast<int>(kTableRow + kTableRows);
  td.format = gfx::Format::RGBA32F;
  if (colours_) instancesPicture_ = device_->CreateTarget(td);
  gfx::BufferDesc bd;
  bd.kind = gfx::BufferKind::Shader;
  bd.dynamic = true;
  bd.stride = 16;
  if (instancesPicture_) instanceData_ = device_->CreateBuffer(bd);
  available_ = static_cast<bool>(instanceData_);
  return available_;
}

void RayScene::SetGround(const MapData& map, int step) {
  if (!available_ || map.width <= 0 || map.height <= 0 || map.heights.empty()) return;
  step = std::max(step, 1);
  const int across = map.width / step + 1, down = map.height / step + 1;
  std::vector<float> vertices;
  vertices.reserve(static_cast<size_t>(across) * static_cast<size_t>(down) * 3);
  for (int j = 0; j < down; ++j)
    for (int i = 0; i < across; ++i) {
      const int x = std::min(i * step, map.width), z = std::min(j * step, map.height);
      const float h = static_cast<float>(map.heights[static_cast<size_t>(z) * static_cast<size_t>(map.width + 1) + static_cast<size_t>(x)]) * map.heightScale;
      vertices.insert(vertices.end(), {static_cast<float>(x), h, static_cast<float>(z)});
    }
  std::vector<uint32_t> indices;
  indices.reserve(static_cast<size_t>(across - 1) * static_cast<size_t>(down - 1) * 6);
  for (int j = 0; j + 1 < down; ++j)
    for (int i = 0; i + 1 < across; ++i) {
      const uint32_t a = static_cast<uint32_t>(j * across + i), b = a + 1, c = a + static_cast<uint32_t>(across), d = c + 1;
      indices.insert(indices.end(), {a, c, b, b, c, d});
    }
  for (gfx::Buffer bf : {groundVertices_, groundIndices_}) device_->Destroy(bf);
  device_->Destroy(ground_);
  gfx::BufferDesc bd;
  bd.stride = 12;
  bd.size = static_cast<uint32_t>(vertices.size() * sizeof(float));
  bd.data = vertices.data();
  groundVertices_ = device_->CreateBuffer(bd);
  bd.kind = gfx::BufferKind::Index;
  bd.stride = 4;
  bd.size = static_cast<uint32_t>(indices.size() * sizeof(uint32_t));
  bd.data = indices.data();
  groundIndices_ = device_->CreateBuffer(bd);
  gfx::GeometryPart part;
  part.vertices = groundVertices_;
  part.vertexCount = static_cast<uint32_t>(vertices.size() / 3);
  part.indices = groundIndices_;
  part.indexCount = static_cast<uint32_t>(indices.size());
  ground_ = groundVertices_ && groundIndices_ ? device_->CreateGeometry(&part, 1) : gfx::Structure{};
  mapWidth_ = static_cast<float>(map.width);
  mapHeight_ = static_cast<float>(map.height);
  // the water's surface: two triangles over the map at its elevation
  device_->Destroy(water_);
  device_->Destroy(waterVertices_);
  water_ = {};
  waterVertices_ = {};
  if (map.water.present) {
    const float w = mapWidth_, h = mapHeight_, y = map.water.elevation;
    const float quad[18] = {0, y, 0, 0, y, h, w, y, 0, w, y, 0, 0, y, h, w, y, h};
    gfx::BufferDesc wd;
    wd.stride = 12;
    wd.size = sizeof quad;
    wd.data = quad;
    waterVertices_ = device_->CreateBuffer(wd);
    gfx::GeometryPart wp;
    wp.vertices = waterVertices_;
    wp.vertexCount = 6;
    if (waterVertices_) water_ = device_->CreateGeometry(&wp, 1);
  }
}

// [session] (ray_scene.h)
void RayScene::PrepareModel(const Model* model, bool whole) {
  if (!available_ || !model) return;
  const ModelLod* chosen = RayLevel(*model);  // (as Build chooses)
  if (!chosen || levels_.count(chosen->serial)) return;
  if (premade_.count(chosen->serial)) {
    if (whole && std::find(prepared_.begin(), prepared_.end(), chosen) == prepared_.end()) prepared_.push_back(chosen);
    return;
  }
  gfx::GeometryPart part;
  part.vertices = chosen->vertices;
  part.positionOffset = offsetof(ScmVertex, position);
  part.vertexCount = chosen->vertexCount;
  part.indices = chosen->indices;
  part.indexCount = chosen->indexCount;
  part.opaque = !(chosen->alphaCut > 0 || chosen->leaves);
  if (gfx::Structure made = device_->CreateGeometry(&part, 1)) premade_[chosen->serial] = made;
  if (whole) prepared_.push_back(chosen);
}

void RayScene::Build(const MeshRenderer& meshes) {
  if (!available_) return;
  instances_.clear();
  info_.clear();
  auto add = [&](gfx::Structure geometry, const float* r0, const float* r1, const float* r2, uint32_t colour, uint32_t flags, uint32_t team,
                 uint32_t table = 0, uint8_t mask = 0x01) {
    gfx::SceneInstance s;
    std::memcpy(s.transform, r0, 4 * sizeof(float));
    std::memcpy(s.transform + 4, r1, 4 * sizeof(float));
    std::memcpy(s.transform + 8, r2, 4 * sizeof(float));
    s.geometry = geometry;
    s.id = static_cast<uint32_t>(instances_.size());
    s.mask = mask;
    instances_.push_back(s);
    info_.insert(info_.end(), {colour, flags, team, table});
  };
  // (masks: 0x01 the ground and what stands on it, 0x02 the water; for the small lights' shadows, lighting.h's
  // RayLightSeen, also 0x08 the ground alone, 0x04 what stands on it and is solid, 0x10 leaves and what else has holes)
  if (ground_) {
    const float identity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    add(ground_, identity, identity + 4, identity + 8, 0, 1, 0, 0, 0x09);
    if (water_) add(water_, identity, identity + 4, identity + 8, 0, 2, 0, 0, 0x02);
  }
  bool averaged = false;
  for (const ModelLod* lod : recolour_)  // [proplooks]
    if (const auto it = levels_.find(lod->serial); it != levels_.end() && lod->albedo) Average(*lod, it->second.colour), averaged = true;
  recolour_.clear();
  // a level seen the first time (or before it is: PrepareModel): its structure, its colour worked out, its triangles' place
  auto make = [&](const ModelLod& lod) -> const Level* {
    Level level;
    gfx::GeometryPart part;
    part.vertices = lod.vertices;
    part.positionOffset = offsetof(ScmVertex, position);
    part.vertexCount = lod.vertexCount;
    part.indices = lod.indices;
    part.indexCount = lod.indexCount;
    part.opaque = !(lod.alphaCut > 0 || lod.leaves);  // (leaves: taken by chance, the shaders' TakesLeaf)
    const auto pre = premade_.find(lod.serial);  // [session] (made ahead: PrepareModel)
    if (pre != premade_.end()) {
      level.structure = pre->second;
      premade_.erase(pre);
    } else {
      level.structure = device_->CreateGeometry(&part, 1);
    }
    level.leaves = !part.opaque;
    const auto room = std::find_if(free_.begin(), free_.end(), [&](const Level& f) { return f.triangles >= lod.indexCount / 3; });  // [rocks]
    const bool reused = room != free_.end();
    if (reused) level.colour = room->colour, level.table = room->table, level.triangles = room->triangles, free_.erase(room);
    else level.colour = std::min<uint32_t>(nextColour_++, kColoursWide * kColoursHigh - 1);
    if (lod.albedo) {
      Average(lod, level.colour);
      averaged = true;
      // a solid level's triangles, each with its colour and the way it faces, while the table has room (leaves
      // keep their one colour: a ray takes their triangles by chance); worked out below, after the colours
      const uint32_t count = lod.indexCount / 3;
      if (reused && level.structure && !level.leaves && count) {
        newTables_.push_back({&lod, level.table - 1, count});
      } else if (level.structure && !level.leaves && count && nextTriangle_ + count <= kTableEntries) {
        newTables_.push_back({&lod, nextTriangle_, count});
        level.table = nextTriangle_ + 1;
        level.triangles = count;
        nextTriangle_ += count;
      } else if (level.structure && !level.leaves && count && !tableFull_) {
        tableFull_ = true;
        fprintf(stderr, "render: the rays' triangle table is full (%u triangles): levels seen from now on keep one colour\n",
                nextTriangle_);
      }
    }
    return &levels_.emplace(lod.serial, level).first->second;
  };
  for (size_t n = 0; n < prepared_.size() && n < 8; ++n)  // [unitslive] (a few a frame)
    if (!levels_.count(prepared_[n]->serial)) make(*prepared_[n]);
  prepared_.erase(prepared_.begin(), prepared_.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(prepared_.size(), 8)));
  // [mcrec] the models: on several threads, what each is (its coarsest solid level, the level's record where it has one); the
  // levels seen the first time made here, in the list's order (their colours, triangle tables and structures as one loop
  // would make them); then each model laid at its place in the list, on several threads again
  const size_t pieces = meshes.AddedPieces();
  if (seen_.size() < pieces) seen_.resize(pieces);
  Jobs::Shared().Run(static_cast<int>(pieces), [&](int k) {
    std::vector<Seen>& out = seen_[static_cast<size_t>(k)];
    out.clear();
    meshes.ForEachAddedIn(static_cast<size_t>(k), [&](const Model* model, const float* r0, const float* r1, const float* r2, const float* color, bool scenery) {
      if (!model) return;
      const ModelLod* chosen = RayLevel(*model);
      if (!chosen) return;
      if (chosen->stream && meshes.divertStream) return;  // [stream] (a stream drawn as water: stream_water.h; no ribbon to cast)
      const auto known = levels_.find(chosen->serial);  // (only read here: nothing is made while the threads look)
      out.push_back({chosen, known == levels_.end() ? nullptr : &known->second, r0, r1, r2, color, scenery});
    });
  });
  const auto started = std::chrono::steady_clock::now();
  static const Level later{};  // [unitslive] (laid from a next frame on: makeMs)
  for (size_t k = 0; k < pieces; ++k)
    for (Seen& seen : seen_[k]) {
      if (seen.level) continue;
      const auto it = levels_.find(seen.lod->serial);
      if (it != levels_.end()) seen.level = &it->second;  // (a map's records stay where they are as it grows)
      else if (makeMs > 0 && std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count() > makeMs) seen.level = &later;
      else seen.level = make(*seen.lod);
    }
  seenAt_.resize(pieces + 1);
  size_t total = instances_.size();
  for (size_t k = 0; k < pieces; ++k) {
    seenAt_[k] = total;
    for (const Seen& seen : seen_[k]) total += seen.level->structure ? 1 : 0;
  }
  seenAt_[pieces] = total;
  instances_.resize(total);
  info_.resize(total * 4);
  Jobs::Shared().Run(static_cast<int>(pieces), [&](int k) {
    size_t i = seenAt_[static_cast<size_t>(k)];
    for (const Seen& seen : seen_[static_cast<size_t>(k)]) {
      const Level& level = *seen.level;
      if (!level.structure) continue;
      gfx::SceneInstance& o = instances_[i];
      std::memcpy(o.transform, seen.row0, 4 * sizeof(float));
      std::memcpy(o.transform + 4, seen.row1, 4 * sizeof(float));
      std::memcpy(o.transform + 8, seen.row2, 4 * sizeof(float));
      o.geometry = level.structure;
      o.id = static_cast<uint32_t>(i);
      o.mask = level.leaves ? 0x11 : 0x05;
      // [aeonbuild] (no ray meets a building whose liquid has not closed over it yet, or its pool would mirror the finished one)
      if (meshes.aeonBuild && seen.lod->faction == 1 && !seen.scenery && seen.color[3] < 0.42f) o.mask = 0;
      if (meshes.seraBuild && seen.lod->buildMap && !seen.scenery && seen.color[3] < 0.7f) o.mask = 0;  // [serabuild] (nor one still drawn in light)
      uint32_t* to = info_.data() + i * 4;
      to[0] = level.colour;
      to[1] = (seen.scenery ? 4u : 0u) | (level.leaves ? 8u : 0u);
      to[2] = seen.scenery ? 0u : Pack(seen.color);
      to[3] = level.table;
      ++i;
    }
  });
  if (!newTables_.empty()) {  // the triangles of the levels seen the first time, each level's into its part of the table
    device_->SetPipeline(triangles_);
    device_->SetStorage(0, instancesPicture_);
    for (const NewTable& t : newTables_) {
      const uint32_t k[4] = {t.first, t.count, t.lod->indexBytes == 4 ? 1u : 0u, kTableRow};
      device_->SetConstants(1, k, sizeof k);
      device_->SetTexture(0, t.lod->albedo);
      device_->SetTexture(1, t.lod->specular);
      device_->SetShaderBuffer(t.lod->vertices, 0);
      device_->SetShaderBuffer(t.lod->indices, 1);
      device_->Dispatch((t.count + 63) / 64);
    }
    newTables_.clear();
    // (the shader buffers' slot 1 is left holding the last level's indices: what reads the small lights there binds
    // them again first, Lights::Bind; slot 0 is taken by the instances' data below)
  }
  if (averaged) {
    device_->SetStorage(0, {});
    device_->SetTexture(0, {});
    device_->SetTexture(1, {});
  }
  Mark("ray scene: instances", instances_.size(), kMostInstances);
  if (instances_.size() > kMostInstances) {  // (what is past the picture's room is left out of the scene)
    instances_.resize(kMostInstances);
    info_.resize(static_cast<size_t>(kMostInstances) * 4);
  }
  if (!info_.empty()) {  // what each instance is, as the shaders that trace read it
    device_->UpdateBuffer(instanceData_, info_.data(), static_cast<uint32_t>(info_.size() * sizeof(uint32_t)));
    const uint32_t count[4] = {static_cast<uint32_t>(instances_.size()), kInstanceRows, 0, 0};
    device_->SetPipeline(resolve_);
    device_->SetConstants(1, count, sizeof count);
    device_->SetTexture(0, colours_);
    device_->SetShaderBuffer(instanceData_, 0);
    device_->SetStorage(0, instancesPicture_);
    device_->Dispatch((count[0] + 63) / 64, 1, 1);
    device_->SetStorage(0, {});
    device_->SetTexture(0, {});
  }
  // [cardcost] (refit) refitted where the frame's instances are the frame before's, each of the same structure in the same
  // place in the list (only where they stand and their masks may differ: units moving, turning, being built), and
  // built again at least every refitEvery frames; built where they are not (something came or went)
  if (refit) {
    uint64_t sameness = 1469598103934665603ull ^ instances_.size();
    for (const gfx::SceneInstance& s : instances_) sameness = (sameness ^ s.geometry.id) * 1099511628211ull;
    const bool rebuild = sameness != refitSameness_ || ++refitAge_ >= std::max(refitEvery, 1);
    if (device_->RefitScene(&scene_, instances_.data(), static_cast<uint32_t>(instances_.size()), rebuild)) {
      refitSameness_ = sameness;
      if (rebuild) refitAge_ = 0, ++rebuilt; else ++refitted;
      return;
    }
    refitSameness_ = 0;
  }
  device_->BuildScene(&scene_, instances_.data(), static_cast<uint32_t>(instances_.size()));
}

gfx::Texture RayScene::Check(const View& view, gfx::Texture groundNormals, gfx::Texture groundColours) {
  if (!available_ || !scene_ || view.width <= 0 || view.height <= 0) return {};
  if (!picture_ || pictureWidth_ != view.width || pictureHeight_ != view.height) {
    device_->Destroy(picture_);
    gfx::TargetDesc td;
    td.storage = true;
    td.width = view.width;
    td.height = view.height;
    td.format = kSceneFormat;
    picture_ = device_->CreateTarget(td);
    pictureWidth_ = view.width;
    pictureHeight_ = view.height;
    if (!picture_) return {};
  }
  struct {
    Mat4 back;
    float size[4];
  } k;
  k.back = Inverse(view.constants.viewProj);
  k.size[0] = static_cast<float>(view.width);
  k.size[1] = static_cast<float>(view.height);
  k.size[2] = mapWidth_;
  k.size[3] = mapHeight_;
  device_->SetPipeline(check_);
  device_->SetConstants(0, &view.constants, sizeof view.constants);
  device_->SetConstants(1, &k, sizeof k);
  Bind(groundNormals, groundColours);
  device_->SetStorage(0, picture_);
  device_->Dispatch(static_cast<uint32_t>((view.width + 7) / 8), static_cast<uint32_t>((view.height + 7) / 8), 1);
  device_->SetStorage(0, {});
  Unbind();
  return picture_;
}

void RayScene::Bind(gfx::Texture groundNormals, gfx::Texture groundColours) {
  device_->SetScene(kRaySceneSlot, scene_);
  device_->SetTexture(kRayInstancesSlot, instancesPicture_);
  device_->SetTexture(kRayGroundSlot, groundNormals);
  device_->SetTexture(kRayGroundSlot + 1, groundColours);
}

void RayScene::Unbind() {
  for (int slot : {kRayInstancesSlot, kRayGroundSlot, kRayGroundSlot + 1}) device_->SetTexture(slot, {});
  device_->SetScene(kRaySceneSlot, {});
}

}  // namespace render
