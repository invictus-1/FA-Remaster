#include "models.h"

#include <atomic>  // [bgload]

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_set>

#include "bp_reader.h"
#include "effect_files.h"
#include "core/vfs.h"
#include "sim/effect_aliases.h"
#include "factory_flow.h"  // [factoryflow]
#include "hitch_log.h"  // [hitches]
#include "machinery.h"  // [machinery]
#include "png.h"
#include "scm_mend.h"  // [scmmend]
#include "unit_wear.h"
#include "remasters.h"  // [mapprops] kRemasteredMaps
#include "setons_astra_look.h"  // [setonsv123]
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

// .scm: "MODL", then 11 ints (version 5 or 6, bone offset, weighted bone count, vertex offset, extra vertex
// offset, vertex count, index offset, index count, info offset, info count, total bone count);
// vertices of 68 bytes; indices of 16 bits, three per triangle. Each bone is 108 bytes: the rest
// pose's inverse (16 floats), position (3 floats) and rotation (w, x, y, z) relative to the parent,
// the offset of its name, the parent's index (-1: none), two unused ints.
//
// The bones of an .scm file, each composed with its parents as the simulation does it
// (src/sim/skeleton.cpp), so a pose the simulation hands over and this rest pose agree exactly.
void ReadScmBones(const std::string& file, std::vector<ModelBone>* bones) {
  bones->clear();
  if (file.size() < 48 || file.compare(0, 4, "MODL") != 0) return;
  int32_t h[11];
  std::memcpy(h, file.data() + 4, sizeof h);
  const int64_t offset = h[1], total = h[10];
  if (offset < 48 || total <= 0 || offset + total * 108 > static_cast<int64_t>(file.size())) return;
  bones->resize(static_cast<size_t>(total));
  for (int64_t i = 0; i < total; ++i) {
    const char* at = file.data() + offset + i * 108 + 64;
    float f[7];
    int32_t n[2];
    std::memcpy(f, at, sizeof f);
    std::memcpy(n, at + 28, sizeof n);
    ModelBone& b = (*bones)[static_cast<size_t>(i)];
    if (n[0] >= 0 && static_cast<size_t>(n[0]) < file.size()) b.name = file.c_str() + n[0];
    for (char& c : b.name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const Vec3 position{f[0], f[1], f[2]};
    const Quat rotation{f[4], f[5], f[6], f[3]};
    if (n[1] >= 0 && n[1] < i) {
      const ModelBone& parent = (*bones)[static_cast<size_t>(n[1])];
      b.parent = n[1];
      b.rotation = Mul(parent.rotation, rotation);
      b.position = parent.position + Rotate(parent.rotation, position);
    } else {
      b.rotation = rotation;
      b.position = position;
    }
  }
}

// [restinverse] (the engine track's reading, 2026-11-20; Chris's tests of 13 and 18 November: Total Mayhem's Totem and Rhyolite
// drove lying on their side) The original skins a vertex with ITS FILE'S inverse rest matrix of the vertex's bone (the 16
// floats at the bone's start, a row vector times the matrix), then the bone's pose. ReadScmBones composes the rest pose from
// the bones' positions and rotations, and the skinning here takes that pose's inverse: the same thing in every file whose
// two say the same, which is every stock unit's. Some mods' files do not: those two tanks are stored Z-up with an identity
// root rotation and a root inverse of a quarter turn about x, so by the composed rest they lie as stored and by the file's
// inverse they stand. So: where a bone's stored inverse, followed by its composed rest, is not the identity (by more than a
// thousandth of a model unit over ten units), every vertex on that bone is moved through the two (place, normal, tangent and
// binormal), in a copy of the file. After that the composed rest is right for it, and everything read from the vertices
// (the bounds, the bones' boxes, the hit shape, the ray scene) stands with it. Bones that agree are not touched: a file
// that agrees with itself is used as it is, byte for byte. Returns the file to read: `file`, or `stood` when it was made.
// [restscale] (Chris, 2026-12-07: "high up t2 aeon gun ship wrecks are massive") Nor is a bone touched whose stored inverse is
// no plain turn (it sizes or skews: by more than a fiftieth). FAF's UAA0203_lod1 has its vertices at the right size and
// inverses 6.179 times as large, and through them the gunship stood six times too big from afar; fourteen of FAF's props (docks, sea
// rocks, a building) have skewed ones, and their vertices as stored fit the sizes their blueprints give. The original's
// palette holds a turn, a place and one scale for each bone (mesh.fx, ComputePaletteMatrix): no skew can come through it.
const std::string& StandScm(const std::string& file, std::string* stood) {
  if (file.size() < 48 || file.compare(0, 4, "MODL") != 0) return file;
  int32_t h[11];
  std::memcpy(h, file.data() + 4, sizeof h);
  const int64_t boneOffset = h[1], total = h[10], vertexOffset = h[3], vertexCount = h[5];
  if (boneOffset < 48 || total <= 0 || total > 256 || boneOffset + total * 108 > static_cast<int64_t>(file.size()) || vertexOffset < 0 ||
      vertexCount <= 0 || vertexOffset + vertexCount * 68 > static_cast<int64_t>(file.size()))
    return file;
  std::vector<ModelBone> rest;
  ReadScmBones(file, &rest);
  if (rest.size() != static_cast<size_t>(total)) return file;
  // each bone's map: a stored place times the file's inverse (into the bone's own frame), then the composed rest (out again)
  struct Map {
    float m[16];
    bool off = false;
  };
  std::vector<Map> maps(static_cast<size_t>(total));
  const auto into = [](const float* m, Vec3 v, bool place) {  // (a row vector times the matrix; a direction without its last row)
    return Vec3{v.x * m[0] + v.y * m[4] + v.z * m[8] + (place ? m[12] : 0), v.x * m[1] + v.y * m[5] + v.z * m[9] + (place ? m[13] : 0),
                v.x * m[2] + v.y * m[6] + v.z * m[10] + (place ? m[14] : 0)};
  };
  int off = 0;
  float worst = 0;
  std::string first;
  for (int64_t i = 0; i < total; ++i) {
    Map& map = maps[static_cast<size_t>(i)];
    std::memcpy(map.m, file.data() + boneOffset + i * 108, sizeof map.m);
    const ModelBone& b = rest[static_cast<size_t>(i)];
    float by = 0;
    for (const Vec3 p : {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{0, 10, 0}, Vec3{0, 0, 10}}) {
      const Vec3 q = b.position + Rotate(b.rotation, into(map.m, p, true));
      if (!(Length(q - p) <= 1e-3f)) map.off = true;
      by = std::max(by, Length(q - p));
    }
    for (int r = 0; r < 3; ++r)  // [restscale]
      for (int s = r; s < 3; ++s) {
        const float dot = map.m[r * 4] * map.m[s * 4] + map.m[r * 4 + 1] * map.m[s * 4 + 1] + map.m[r * 4 + 2] * map.m[s * 4 + 2];
        if (!(std::fabs(dot - (r == s ? 1.0f : 0.0f)) <= 0.04f)) map.off = false;  // ([scmmend] nor by a matrix of no numbers)
      }
    {  // ([scmmend] nor by a place, a turn or a matrix's last row that are no numbers)
      const float own[7] = {b.position.x, b.position.y, b.position.z, b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w};
      for (const float x : {own[0], own[1], own[2], own[3], own[4], own[5], own[6], map.m[12], map.m[13], map.m[14]})
        if (!std::isfinite(x)) map.off = false;
    }
    if (map.off) worst = std::max(worst, by);
    if (map.off && off++ == 0) first = b.name;
  }
  if (off == 0) return file;
  *stood = file;
  int64_t moved = 0;
  for (int64_t i = 0; i < vertexCount; ++i) {
    char* v = stood->data() + vertexOffset + i * 68;
    const size_t bone = static_cast<uint8_t>(v[64]);
    if (bone >= maps.size() || !maps[bone].off) continue;
    const ModelBone& b = rest[bone];
    float f[12];  // (the place, the normal, the tangent, the binormal)
    std::memcpy(f, v, sizeof f);
    for (int k = 0; k < 4; ++k) {
      const Vec3 own = into(maps[bone].m, Vec3{f[k * 3], f[k * 3 + 1], f[k * 3 + 2]}, k == 0);
      const Vec3 out = k == 0 ? b.position + Rotate(b.rotation, own) : Rotate(b.rotation, own);
      f[k * 3] = out.x, f[k * 3 + 1] = out.y, f[k * 3 + 2] = out.z;
    }
    std::memcpy(v, f, sizeof f);
    ++moved;
  }
  printf("render: a mesh's stored inverse rest disagrees with its bones' composed rest on %d of %d bones (the first: %s): %lld of its %lld "
         "vertices taken through the file's inverse, as the original skins them (off by up to %.3f)\n", off, static_cast<int>(total), first.c_str(),
         static_cast<long long>(moved), static_cast<long long>(vertexCount), worst);
  return *stood;
}

// [machinery] A remastered factory's parts (machinery.h): its finest level's own bones that the skeleton has not (by name)
// appended to the skeleton, their parents by name, so that every level's vertices on them keep them (LoadScm matches its
// file's bones to the skeleton's by name; those it does not find fall to the first). Bones already there are left.
// ([sidefiles] the finest mesh's own bones read already, on the meshes' thread: AppendOwnBonesFrom)
void AppendOwnBonesFrom(const std::vector<ModelBone>& own, std::vector<ModelBone>* bones) {
  auto named = [&](const std::string& name) {
    for (size_t k = 0; k < bones->size(); ++k)
      if ((*bones)[k].name == name) return static_cast<int>(k);
    return -1;
  };
  for (const ModelBone& b : own) {
    if (named(b.name) >= 0 || bones->size() >= 256) continue;
    ModelBone extra = b;
    extra.parent = b.parent >= 0 ? named(own[static_cast<size_t>(b.parent)].name) : -1;
    bones->push_back(extra);
  }
}

void AppendOwnBones(const std::string& finest, std::vector<ModelBone>* bones) {
  std::vector<ModelBone> own;
  ReadScmBones(finest, &own);
  AppendOwnBonesFrom(own, bones);
}

// Trees of a group (ModelLod::treeStep), for a level of what sways: `bytes` its vertices as the file has them, `bones`
// the file's own bones. A tree is a bone that carries vertices, and it stands where that bone stands at rest (x, z;
// the same in every level of a group, whatever order or names a level lists its bones by). Only where two or more
// bones carry vertices and stand apart is the level a group; otherwise (a single tree, a group's far card) the bytes
// are cleared and the model's own beat holds.
void TagTrees(const std::vector<ModelBone>& bones, std::string* bytes, ModelLod* lod) {
  const size_t count = bytes->size() / sizeof(ScmVertex);
  auto tagOf = [&](size_t v) { return reinterpret_cast<uint8_t*>(&(*bytes)[v * sizeof(ScmVertex) + offsetof(ScmVertex, bones)]); };
  std::vector<char> carries(256, 0);
  for (size_t v = 0; v < count; ++v) carries[tagOf(v)[0]] = 1;
  float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f}, farthest = 0;
  int trees = 0;
  for (size_t b = 0; b < bones.size() && b < carries.size(); ++b) {
    if (!carries[b]) continue;
    ++trees;
    const float at[2] = {bones[b].position.x, bones[b].position.z};
    for (int k = 0; k < 2; ++k) {
      lo[k] = std::min(lo[k], at[k]);
      hi[k] = std::max(hi[k], at[k]);
      farthest = std::max(farthest, std::fabs(at[k]));
    }
  }
  const bool group = trees >= 2 && std::max(hi[0] - lo[0], hi[1] - lo[1]) > 1e-3f;
  lod->treeStep = group ? std::max(farthest, 1e-3f) / 127 : 0;
  for (size_t v = 0; v < count; ++v) {
    uint8_t* tag = tagOf(v);
    tag[1] = tag[2] = tag[3] = 0;
    if (!group || tag[0] >= bones.size()) continue;
    const float x = bones[tag[0]].position.x, z = bones[tag[0]].position.z;
    tag[1] = static_cast<uint8_t>(std::clamp(std::lround(x / lod->treeStep) + 128, 0L, 255L));
    tag[2] = static_cast<uint8_t>(std::clamp(std::lround(z / lod->treeStep) + 128, 0L, 255L));
    // its own beat, a share of a whole swing, from where it stands: smooth in the place (each level's bones stand
    // where the others' do, to a hair, and the beat must not jump when the level changes), yet unrelated between
    // trees a few model units apart
    const float s = std::sin(x * 0.13f + z * 0.29f) * 3.7f + x * 0.071f + z * 0.053f;
    tag[3] = static_cast<uint8_t>(1 + std::min(253, static_cast<int>((s - std::floor(s)) * 254)));
  }
}

// [standin] The bones the game's files split a part's over that this model has as one part still (Model::standsFor): only
// where the model has nothing on the newer bone, so the game's own mesh, and a model made with both, stay as they are.
void FindStandIn(Model* m) {
  static const struct {
    const char *part, *other;
  } kPairs[] = {{"left_upgrade", "left_upgrade_amplifier"}};  // (the Seraphim commander's arm, FAF 3841)
  for (const auto& pair : kPairs) {
    int part = -1, other = -1;
    for (size_t i = 0; i < m->bones.size() && i < m->boneBoxes.size(); ++i) {
      const bool holds = m->boneBoxes[i].lo.x <= m->boneBoxes[i].hi.x;
      if (holds && m->bones[i].name == pair.part) part = static_cast<int>(i);
      if (!holds && m->bones[i].name == pair.other) other = static_cast<int>(i);
    }
    if (part >= 0 && other >= 0 && m->bones[static_cast<size_t>(part)].parent == m->bones[static_cast<size_t>(other)].parent)
      m->standsFor = part, m->standsWhile = other;
  }
}

// `skeleton`: the bones the model's vertices are to follow by index (Model::bones). Where the file
// lists its own bones in another order, its vertices are renumbered by the bones' names.
// `trees`: a level of what sways: its trees of a group are told apart first (TagTrees).
}  // namespace

// [treeground] (models.h)
static size_t TreesFolder(std::string* low) {
  for (char& c : *low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return low->find("/trees");
}
// [plantmaker] A tree among a player's own props, takumi_props/<set>/tree_<name>_prop.bp; a group of them has _group at its name's end.
static bool OwnTree(const std::string& low, bool* group) {
  const size_t name = low.rfind('/');
  if (name == std::string::npos || low.find("/takumi_props/") == std::string::npos) return false;
  *group = low.find("_group_prop.bp", name) != std::string::npos;
  return low.compare(name + 1, 5, "tree_") == 0 || (*group && low.compare(name + 1, 5, "bush_") == 0);  // (a group of bushes stands and sways as one of trees)
}
bool IsTreeGroup(const std::string& blueprint) {
  std::string low = blueprint;
  const size_t trees = TreesFolder(&low);
  if (bool group = false; OwnTree(low, &group)) return group;
  return trees != std::string::npos && low.find("/groups/", trees) != std::string::npos;
}
bool IsLoneTree(const std::string& blueprint) {
  std::string low = blueprint;
  const size_t trees = TreesFolder(&low);
  if (bool group = false; OwnTree(low, &group)) return !group;
  return trees != std::string::npos && low.find("/groups/", trees) == std::string::npos;
}

uint32_t NextLodSerial() {
  static std::atomic<uint32_t> made{0};  // [bgload] (worlds opened on threads of their own count on it too)
  return ++made;
}

namespace {

// (debris, debris.h; Model::paintSpots) Where a mesh's paint lies on its texture: 24 of its triangles picked evenly by
// their area along the file's list (so spread over its parts), each its middle in the texture and how much texture a
// model unit of its surface takes there. Triangles that are flat in the texture or reach out of it are left out.
// [hull sit] (Model::deckHeight) The height of a model's top at the rim of its plan, in model units: over a grid of 32 x 32
// squares across its box seen from above, the highest of its corners, its triangles' middles and its edges' middles in
// each square, and of the squares it covers the lowest quarter's highest (a ship's deck at its sides, not its towers).
float DeckHeight(const char* vertices, int64_t vertexCount, const char* indices, int64_t indexCount, int indexBytes, Vec3 lo, Vec3 hi) {
  constexpr int kGrid = 32;
  std::vector<float> top(kGrid * kGrid, -1e30f);
  const float sx = kGrid / std::max(hi.x - lo.x, 1e-6f), sz = kGrid / std::max(hi.z - lo.z, 1e-6f);
  auto lay = [&](float x, float y, float z) {
    const int gx = std::clamp(static_cast<int>((x - lo.x) * sx), 0, kGrid - 1), gz = std::clamp(static_cast<int>((z - lo.z) * sz), 0, kGrid - 1);
    float& t = top[static_cast<size_t>(gz) * kGrid + gx];
    t = std::max(t, y);
  };
  auto at = [&](int64_t i, float p[3]) {
    int64_t v = 0;
    if (indexBytes == 4) {
      uint32_t k;
      std::memcpy(&k, indices + i * 4, 4);
      v = k;
    } else {
      uint16_t k;
      std::memcpy(&k, indices + i * 2, 2);
      v = k;
    }
    if (v >= vertexCount) return false;
    std::memcpy(p, vertices + v * static_cast<int64_t>(sizeof(ScmVertex)), 3 * sizeof(float));
    return true;
  };
  for (int64_t t = 0; t + 2 < indexCount; t += 3) {
    float a[3], b[3], c[3];
    if (!at(t, a) || !at(t + 1, b) || !at(t + 2, c)) continue;
    lay(a[0], a[1], a[2]);
    lay(b[0], b[1], b[2]);
    lay(c[0], c[1], c[2]);
    lay((a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3);
    lay((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2);
    lay((b[0] + c[0]) / 2, (b[1] + c[1]) / 2, (b[2] + c[2]) / 2);
    lay((a[0] + c[0]) / 2, (a[1] + c[1]) / 2, (a[2] + c[2]) / 2);
  }
  std::vector<float> covered;
  for (float t : top)
    if (t > -1e29f) covered.push_back(t);
  if (covered.empty()) return 1e30f;
  const size_t quarter = covered.size() / 4;
  std::nth_element(covered.begin(), covered.begin() + static_cast<std::ptrdiff_t>(quarter), covered.end());
  return covered[quarter];
}

void MakePaintSpots(const char* vertices, int64_t vertexCount, const char* indices, int64_t indexCount, int indexBytes, std::vector<Vec3>* out) {
  out->clear();
  auto index = [&](int64_t i) -> int64_t {
    if (indexBytes == 4) {
      uint32_t v;
      std::memcpy(&v, indices + i * 4, 4);
      return v;
    }
    uint16_t v;
    std::memcpy(&v, indices + i * 2, 2);
    return v;
  };
  struct Tri {
    float area, u, v, density;
  };
  std::vector<Tri> tris;
  double total = 0;
  for (int64_t t = 0; t + 2 < indexCount; t += 3) {
    ScmVertex c[3];
    bool ok = true;
    for (int k = 0; k < 3 && ok; ++k) {
      const int64_t i = index(t + k);
      ok = i >= 0 && i < vertexCount;
      if (ok) std::memcpy(&c[k], vertices + i * static_cast<int64_t>(sizeof(ScmVertex)), sizeof(ScmVertex));
    }
    if (!ok) continue;
    const Vec3 a{c[0].position[0], c[0].position[1], c[0].position[2]}, b{c[1].position[0], c[1].position[1], c[1].position[2]},
        d{c[2].position[0], c[2].position[1], c[2].position[2]};
    const float area = 0.5f * Length(Cross(b - a, d - a));
    const float du1 = c[1].uv0[0] - c[0].uv0[0], dv1 = c[1].uv0[1] - c[0].uv0[1], du2 = c[2].uv0[0] - c[0].uv0[0], dv2 = c[2].uv0[1] - c[0].uv0[1];
    const float texture = 0.5f * std::abs(du1 * dv2 - du2 * dv1);
    bool inside = true;
    for (const ScmVertex& v : c) inside = inside && v.uv0[0] >= -0.01f && v.uv0[0] <= 1.01f && v.uv0[1] >= -0.01f && v.uv0[1] <= 1.01f;
    if (area < 1e-8f || texture < 1e-9f || !inside) continue;
    tris.push_back({area, (c[0].uv0[0] + c[1].uv0[0] + c[2].uv0[0]) / 3, (c[0].uv0[1] + c[1].uv0[1] + c[2].uv0[1]) / 3, std::sqrt(texture / area)});
    total += area;
  }
  if (tris.empty() || total <= 0) return;
  constexpr int kSpots = 24;
  double reached = 0;
  size_t at = 0;
  for (int k = 0; k < kSpots; ++k) {
    const double want = total * (k + 0.5) / kSpots;
    while (at + 1 < tris.size() && reached + tris[at].area < want) reached += tris[at++].area;
    out->push_back({tris[at].u, tris[at].v, tris[at].density});
  }
}

}  // namespace

// [serabuild] Which plate each vertex of a remastered Seraphim unit's finest level is of (<file>_build.bin, the visuals track's:
// "SBLD", version 1, the vertices' count, the .scm's CRC-32; then four bytes a vertex in the .scm's order: when its plate comes, 0
// the hull, which never moves; the way it comes from, octahedral, two bytes; how far, a byte: 255 a tenth of the model's largest
// side), into the three spare bytes after its bone: when (8 bits), the way (6 and 6), how far (4). False: not of this mesh by its
// count of vertices (the CRC-32 is for the check of the files, tools' side: not read here).
bool PackPlates(const std::string& plates, int64_t vertexCount, const char* vertices, std::string* packed) {
  if (plates.size() != 16 + static_cast<size_t>(vertexCount) * 4 || plates.compare(0, 4, "SBLD") != 0) return false;
  uint32_t head[3];
  std::memcpy(head, plates.data() + 4, sizeof head);
  if (head[0] != 1 || head[1] != static_cast<uint32_t>(vertexCount)) return false;
  packed->assign(vertices, static_cast<size_t>(vertexCount) * sizeof(ScmVertex));
  const auto* from = reinterpret_cast<const uint8_t*>(plates.data()) + 16;
  for (int64_t i = 0; i < vertexCount; ++i, from += 4) {
    const uint32_t x = (from[1] * 63u + 127u) / 255u, y = (from[2] * 63u + 127u) / 255u, away = (from[3] * 15u + 127u) / 255u;
    const uint32_t rest = x | y << 6 | away << 12;
    char* to = packed->data() + static_cast<size_t>(i) * sizeof(ScmVertex) + offsetof(ScmVertex, bones);
    to[1] = static_cast<char>(from[0]);
    to[2] = static_cast<char>(rest & 255u);
    to[3] = static_cast<char>(rest >> 8);
  }
  return true;
}

// [spikes] A mesh made ahead (ModelCache::MakeAhead, on the meshes' thread): what LoadScm made of its file with the inputs
// Build will give it, its two buffers prepared on the device (PrepareBuffer), finished when Build takes it (TakeScm).
struct ScmAhead {
  bool ok = false, missing = false;  // (missing: no such file)
  std::string error;
  ModelLod lod;  // (its counts and its trees' step; no buffers)
  Vec3 boundsMin, boundsMax;
  float deckHeight = 1e30f;  // [hull sit] (Model::deckHeight)
  std::vector<Model::BoneBox> boneBoxes;
  std::shared_ptr<const HitShape> hitShape;
  std::vector<Vec3> paintSpots;
  std::unique_ptr<gfx::Device::Prepared> vertices, indices;
  size_t bytes = 0;  // (what its prepared buffers hold)
  bool noBuffers = false;  // [meshstream] (asked: everything but its buffers, which are made when wanted: FineMesh)
};

namespace {

// `ahead` ([spikes]): the buffers prepared into it, not made (on any thread; Build finishes them, TakeScm)
// `name`: the file's, for the line that says what was mended in it ([scmmend])
bool LoadScm(gfx::Device* device, const std::string& given, const std::vector<ModelBone>& skeleton, ModelLod* lod, Vec3* boundsMin,
             Vec3* boundsMax, std::string* error, std::vector<Model::BoneBox>* boneBoxes = nullptr,
             std::shared_ptr<const HitShape>* hitShape = nullptr, int64_t hitShapeMost = 0, bool trees = false,
             std::vector<Vec3>* paintSpots = nullptr, ScmAhead* ahead = nullptr, float* deckHeight = nullptr, bool fileInverse = true,
             const std::string& name = {}, const std::string* plates = nullptr) {
  auto fail = [&](const char* what) {
    *error = what;
    return false;
  };
  // [restinverse] (a file whose stored inverse rest and composed rest disagree: read as the original skins it. Not a
  // remastered mesh, `fileInverse` false: those are made for this renderer, which has always gone by the composed rest,
  // and their makers checked them so; some of them carry a stored inverse that is off on a few bones.)
  std::string stood;
  const std::string& standing = fileInverse ? StandScm(given, &stood) : given;
  if (standing.size() < 48 || standing.compare(0, 4, "MODL") != 0) return fail("not an .scm file");
  int32_t h[11];
  std::memcpy(h, standing.data() + 4, sizeof h);
  const int64_t vertexOffset = h[3], vertexCount = h[5], indexOffset = h[6], indexCount = h[7];
  // version 6 is this project's extension for models of more than 65,535 vertices: version 5 with
  // indices of 32 bits (render/REQUESTS.md, item 4)
  // [scm7] version 7: one mod's file is stamped so (of 400 mod models looked at, 2026-11-27): version 5's layout to the
  // byte (68 bytes a vertex, indices of 16 bits), with the header's second vertex stream in use (4 bytes a vertex after
  // the indices, which nothing here reads). Read as version 5; before, the unit was not drawn at all.
  if (h[0] != 5 && h[0] != 6 && h[0] != 7) return fail("unsupported .scm version");
  const int64_t indexBytes = h[0] == 6 ? 4 : 2;
  if (vertexCount <= 0 || indexCount <= 0 || vertexOffset < 0 || indexOffset < 0 ||
      vertexOffset + vertexCount * static_cast<int64_t>(sizeof(ScmVertex)) > static_cast<int64_t>(standing.size()) ||
      indexOffset + indexCount * indexBytes > static_cast<int64_t>(standing.size()))
    return fail("the .scm file is cut short");
  static_assert(sizeof(ScmVertex) == 68, "the file's vertex layout");
  // [scmmend] from here on every index names a vertex and every value is a number: for the card, the ray scene and all below
  std::string mended, said;
  bool nothing = false;
  const std::string& file =
      MendScm(standing, vertexOffset, vertexCount, indexOffset, indexCount, static_cast<int>(indexBytes), &mended, &said, &nothing);
  if (nothing) return fail("no triangle of the .scm file can be drawn: they name vertices it does not have, or places that are no numbers");
  if (!said.empty()) fprintf(stderr, "render: mesh %s: a damaged .scm file, mended: %s\n", name.c_str(), said.c_str());

  const char* vertices = file.data() + vertexOffset;
  // [factoryflow] a mesh of the private factory flow's (by its size, vertex count and hash as stood, before [scmmend], as the
  // fork took them): the spare bytes after its vertices' bone index tagged (y 173 + the carried product, z when it is welded in)
  std::string flowTagged;
  if (factory_flow::on && factory_flow::TagVertices(standing, vertexCount, vertices, &flowTagged)) vertices = flowTagged.data();
  // [serabuild] (`plates`: its <file>_build.bin)
  std::string platesPacked;
  if (plates && flowTagged.empty() && !trees) {
    if (PackPlates(*plates, vertexCount, vertices, &platesPacked)) {
      vertices = platesPacked.data();
      lod->buildPlates = true;
    } else {
      fprintf(stderr, "render: mesh %s: its build file is not of this mesh: it is built as a unit without one\n", name.c_str());
    }
  }
  if (boundsMin) {
    *boundsMin = {1e30f, 1e30f, 1e30f};
    *boundsMax = {-1e30f, -1e30f, -1e30f};
    for (int64_t i = 0; i < vertexCount; ++i) {
      float p[3];
      std::memcpy(p, vertices + i * static_cast<int64_t>(sizeof(ScmVertex)), sizeof p);
      *boundsMin = {std::min(boundsMin->x, p[0]), std::min(boundsMin->y, p[1]), std::min(boundsMin->z, p[2])};
      *boundsMax = {std::max(boundsMax->x, p[0]), std::max(boundsMax->y, p[1]), std::max(boundsMax->z, p[2])};
    }
  }
  // which of the skeleton's bones each of the file's bones is; left alone when they are the same list
  std::vector<ModelBone> own;
  ReadScmBones(file, &own);
  std::string tagged;  // (trees of a group: by the file's own bones, before they are renumbered)
  if (trees) {
    tagged.assign(vertices, static_cast<size_t>(vertexCount) * sizeof(ScmVertex));
    TagTrees(own, &tagged, lod);
    vertices = tagged.data();
  }
  bool same = own.size() <= skeleton.size();
  for (size_t i = 0; same && i < own.size(); ++i) same = own[i].name == skeleton[i].name;
  std::string renumbered;
  const bool byPlace = trees && lod->treeStep > 0;  // [treeground] (a group's levels name one tree differently, but it stands in one place)
  if ((!same || byPlace) && !skeleton.empty()) {
    std::vector<uint8_t> to(256, 0);
    for (size_t i = 0; i < own.size() && i < 256; ++i)
      for (size_t k = 0; k < skeleton.size() && k < 256; ++k)
        if (skeleton[k].name == own[i].name) {
          to[i] = static_cast<uint8_t>(k);
          break;
        }
    if (byPlace)
      for (size_t i = 0; i < own.size() && i < 256; ++i) {
        auto off = [&](size_t k) {
          const float dx = skeleton[k].position.x - own[i].position.x, dz = skeleton[k].position.z - own[i].position.z;
          return dx * dx + dz * dz;
        };
        size_t of = to[i];  // (the bone of its name, where that stands there too)
        if (skeleton[of].name == own[i].name && off(of) < 1e-4f) continue;
        for (size_t k = 0; k < skeleton.size() && k < 256; ++k)
          if (off(k) < off(of)) of = k;
        to[i] = static_cast<uint8_t>(of);
      }
    renumbered.assign(vertices, static_cast<size_t>(vertexCount) * sizeof(ScmVertex));
    for (int64_t i = 0; i < vertexCount; ++i) {
      char& bone = renumbered[static_cast<size_t>(i) * sizeof(ScmVertex) + offsetof(ScmVertex, bones)];
      bone = static_cast<char>(to[static_cast<uint8_t>(bone)]);
    }
    vertices = renumbered.data();
  } else if (!skeleton.empty() && skeleton.size() < 256) {
    // (the bytes go to the card as they are, and its shader adds them to the unit's first row unchecked: a vertex that
    // names a bone past the skeleton's last - a damaged or hand-edited file - would take another unit's bones. Such
    // vertices are put on the first bone.)
    const size_t at = offsetof(ScmVertex, bones);
    bool past = false;
    for (int64_t i = 0; i < vertexCount && !past; ++i)
      past = static_cast<uint8_t>(vertices[static_cast<size_t>(i) * sizeof(ScmVertex) + at]) >= skeleton.size();
    if (past) {
      renumbered.assign(vertices, static_cast<size_t>(vertexCount) * sizeof(ScmVertex));
      for (int64_t i = 0; i < vertexCount; ++i) {
        char& bone = renumbered[static_cast<size_t>(i) * sizeof(ScmVertex) + at];
        if (static_cast<uint8_t>(bone) >= skeleton.size()) bone = 0;
      }
      vertices = renumbered.data();
    }
  }
  if (boneBoxes) {  // (battle scars, unit_wear.h: which bone's part of the model a hit lies on)
    boneBoxes->assign(std::max<size_t>(skeleton.size(), 1), Model::BoneBox{});
    for (int64_t i = 0; i < vertexCount; ++i) {
      ScmVertex v;
      std::memcpy(&v, vertices + i * static_cast<int64_t>(sizeof(ScmVertex)), sizeof v);
      Model::BoneBox& b = (*boneBoxes)[std::min<size_t>(v.bones[0], boneBoxes->size() - 1)];
      b.lo = {std::min(b.lo.x, v.position[0]), std::min(b.lo.y, v.position[1]), std::min(b.lo.z, v.position[2])};
      b.hi = {std::max(b.hi.x, v.position[0]), std::max(b.hi.y, v.position[1]), std::max(b.hi.z, v.position[2])};
    }
  }
  if (hitShape && indexCount / 3 <= hitShapeMost)  // (battle scars, unit_wear.h: where on the model a hit lies)
    *hitShape = MakeHitShape(vertices, vertexCount, file.data() + indexOffset, indexCount, static_cast<int>(indexBytes), std::max<size_t>(skeleton.size(), 1));
  if (deckHeight && boundsMin)  // [hull sit] (a ship's deck at its sides: how deep it may sit in the lifted sea, World::RideWaves)
    *deckHeight = DeckHeight(vertices, vertexCount, file.data() + indexOffset, indexCount, static_cast<int>(indexBytes), *boundsMin, *boundsMax);
  if (paintSpots)  // (debris, debris.h: where its paint lies on its texture)
    MakePaintSpots(vertices, vertexCount, file.data() + indexOffset, indexCount, static_cast<int>(indexBytes), paintSpots);
  gfx::BufferDesc vb;
  vb.stride = sizeof(ScmVertex);
  vb.size = static_cast<uint32_t>(vertexCount * static_cast<int64_t>(sizeof(ScmVertex)));
  vb.data = vertices;
  gfx::BufferDesc ib;
  ib.kind = gfx::BufferKind::Index;
  ib.stride = static_cast<uint32_t>(indexBytes);
  ib.size = static_cast<uint32_t>(indexCount * indexBytes);
  ib.data = file.data() + indexOffset;
  lod->indexCount = static_cast<uint32_t>(indexCount);
  lod->vertexCount = static_cast<uint32_t>(vertexCount);
  lod->indexBytes = static_cast<uint32_t>(indexBytes);
  if (ahead && ahead->noBuffers) return true;  // [meshstream]
  if (ahead) {  // [spikes] (made ahead: the buffers prepared, here, off the frames' thread)
    ahead->vertices = device->PrepareBuffer(vb);
    ahead->indices = device->PrepareBuffer(ib);
    ahead->bytes = static_cast<size_t>(vb.size) + ib.size;
    if (!ahead->vertices || !ahead->indices) return fail("the device refused the mesh");
    return true;
  }
  lod->vertices = device->CreateBuffer(vb);
  lod->indices = device->CreateBuffer(ib);
  if (!lod->vertices || !lod->indices) return fail("the device refused the mesh");
  return true;
}

// [spikes] Build's shader name of a level as the kind it is drawn as (Build, and the meshes made ahead): the first game's
// names, which many blueprints still carry, as today's techniques (the original program's own table, docs/engine-answers.md,
// render 17; no name at all is "Unit"), and a stream's water and white water as LabPBR and LabPBRAlpha (`stream` 1 or 2).
std::string DrawnKind(std::string kind, int* stream) {
  static const char* const kOld[][2] = {
      {"tmeshnolighting", "flat"}, {"tmeshnonormals", "vertexnormal"}, {"tmeshalpha", "normalmappedalpha"},
      {"tmeshglow", "normalmappedglow"}, {"tmeshterrain", "normalmappedterrain"}, {"simple", "unit"},
      {"team", "unit"}, {"tmeshalphaglowfade", "unitbuild"}, {"tmeshmetalbuild", "aeonbuild"},
      {"tmeshshield", "shield"}, {"tmeshzfill", "shieldfill"}, {"tmeshadd", "effect"},
      {"tmeshexplosion", "explosion"}, {"tmeshcloud", "cloud"}, {"tmeshoutercloud", "outercloud"},
      {"tmeshempnuke", "nukeemp"}, {"tmeshquantumnuke", "nukequantum"}, {"tmeshtemporalbubble", "temporalbubble"}};
  for (const auto& old : kOld)
    if (kind == old[0]) {
      kind = old[1];
      break;
    }
  if (kind.empty()) kind = "unit";
  *stream = 0;
  if (kind == "streamwater") *stream = 1, kind = "labpbr";
  else if (kind == "streamfoam") *stream = 2, kind = "labpbralpha";
  return kind;
}

// [spikes] (the inputs a level's LoadScm is given, as one key: what a mesh made ahead is taken by)
std::string ScmKey(const std::string& mesh, const std::vector<ModelBone>& skeleton, bool first, bool shape, int64_t most, bool trees, bool spots) {
  std::string key = mesh;
  key += '|';
  for (const ModelBone& b : skeleton) key += b.name + ',';
  key += '|' + std::to_string(first) + std::to_string(shape) + std::to_string(trees) + std::to_string(spots) + '|' + std::to_string(most);
  return key;
}

// [meshstream] whether a finest level's buffers wait until it is wanted: of a model to the four- or five-level standard
bool LaterFine(bool may, size_t levels) { return may && (levels == 4 || levels == 5); }

// [serabuild] a mesh's build file: beside it
std::string PlatesFile(const std::string& mesh) { return mesh.size() > 4 ? mesh.substr(0, mesh.size() - 4) + "_build.bin" : std::string(); }

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

int ModelCache::LoadDisplayTable(const std::string& hostPath) {
  std::ifstream in(hostPath);
  std::string line;
  int count = 0;
  while (std::getline(in, line)) {
    const size_t at = line.find("DISPLAY\t");
    if (at == std::string::npos) continue;
    std::vector<std::string> f;
    for (size_t p = at + 8;;) {
      const size_t e = line.find('\t', p);
      f.push_back(line.substr(p, e == std::string::npos ? std::string::npos : e - p));
      if (e == std::string::npos) break;
      p = e + 1;
    }
    if (f.size() < 11) continue;
    while (!f.back().empty() && (f.back().back() == '\r' || f.back().back() == ' ')) f.back().pop_back();
    auto name = [](const std::string& v) { return v == "-" ? std::string() : v; };
    DisplayEntry& entry = display_[Lower(f[0])];
    entry.scale = f[10] == "-" ? 1.0f : static_cast<float>(atof(f[10].c_str()));  // ([zerosize] not said: 1; a 0 is meant)
    LodSource lod;
    lod.cutoff = f[2] == "-" ? 1e9f : static_cast<float>(atof(f[2].c_str()));
    lod.shader = f[3] == "-" ? "Unit" : f[3];
    lod.mesh = name(f[4]);
    lod.albedo = name(f[5]);
    lod.normals = name(f[6]);
    lod.specular = name(f[7]);
    lod.secondary = name(f[8]);
    entry.lods.push_back(std::move(lod));
    ++count;
  }
  return count;
}

void ModelCache::SetLook(const BlueprintLook& look) {
  if (look.levels.empty()) return;
  // a unit by its id; a projectile or a prop by its blueprint file's path
  DisplayEntry& entry = display_[look.kind == 0 ? Lower(look.id) : moho::Vfs::Normalize(look.id)];
  entry.scale = look.scale;
  entry.lods.clear();
  for (const BlueprintLook::Level& l : look.levels) {
    LodSource s;
    s.cutoff = l.cutoff > 0 ? l.cutoff : 1e9f;
    s.scrolling = l.scrolling;
    s.shader = l.shader.empty() ? "Unit" : l.shader;
    s.mesh = l.mesh;
    s.albedo = l.albedo;
    s.normals = l.normals;
    s.specular = l.specular;
    s.secondary = l.secondary;
    entry.lods.push_back(std::move(s));
  }
}

// [unitslive] (models.h)
bool ModelCache::There(const std::string& path) const {
  if (looksOf_) {
    const std::string n = moho::Vfs::Normalize(path);
    if (n.compare(0, 9, "/preview/") == 0 || n.compare(0, 17, "/mods/labvisuals/") == 0) return false;
  }
  return vfs_->Exists(path);
}

void ModelCache::TellPlain() {
  if (!plainUnits_) return;
  ModelCache& p = *plainUnits_;
  p.hitShapes = hitShapes, p.wearArt = wearArt;
  p.readAhead = readAhead && plainOn_, p.shotsAhead = shotsAhead;
  p.treadDepth = treadDepth, p.lampScale = lampScale;
}

void ModelCache::AskUnits(bool plain, const std::vector<std::string>& unitIds, const std::vector<std::string>& shots) {
  if (plain && !plainUnits_) {
    plainUnits_ = std::make_unique<ModelCache>(device_, vfs_, textures_);
    plainUnits_->looksOf_ = this;
  }
  TellPlain();
  ModelCache& to = plain ? *plainUnits_ : *this;
  const bool was = plainOn_;
  plainOn_ = false;  // (these asked of that cache itself)
  to.MakeAhead(unitIds);
  if (shotsAhead)
    for (const std::string& s : shots) to.AskShot(s, std::string());
  // (waited for: these alone, and before what else that set still has to make, the kinds that can be built)
  to.asked_.clear();
  for (const std::string& id : unitIds) to.asked_.insert(Lower(id));
  for (const std::string& s : shots) to.asked_.insert(moho::Vfs::Normalize(s));
  std::stable_partition(to.ahead_.begin(), to.ahead_.end(), [&](const Ahead& a) { return to.asked_.count(a.to) > 0; });
  plainOn_ = was;
}

size_t ModelCache::UnitsAsked(bool plain) const {
  const ModelCache* of = plain ? plainUnits_.get() : this;
  if (!of) return 0;
  size_t left = 0;
  for (const Ahead& a : of->ahead_)
    if (!a.wreckOnly) left += of->asked_.count(a.to);  // (a kind's wreck made later on: its model is there already, nobody waits)
  if (shotsAhead)
    for (const ShotAhead& s : of->shots_) left += of->asked_.count(s.path);
  return left;
}

const Model* ModelCache::UnitIn(bool plain, const std::string& unitId) {
  const Model* m = nullptr;
  Within(plain, [&] { m = Unit(unitId); });
  return m;
}
void ModelCache::Within(bool plain, const std::function<void()>& ask) {
  if (plain && !plainUnits_) return;
  const bool was = plainOn_;
  plainOn_ = plain;
  ask();
  plainOn_ = was;
}
void ModelCache::ShowUnits(bool plain) {
  if (plain) AskUnits(true, {}, {});  // (it is there)
  plainOn_ = plain;
  TellPlain();
}

// (a unit's or a shot's blueprint, the game's or a mod's: what the second cache answers for)
static bool OfUnits(const std::string& path) { return path.find("/units/") != std::string::npos || path.find("/projectiles/") != std::string::npos; }

const Model* ModelCache::Unit(const std::string& blueprintId, bool original) {
  if (ModelCache* shown = original ? nullptr : Shown()) {  // [unitslive]
    const Model* m = shown->Unit(blueprintId);
    if (m && m->ok) return m;
    const Model* own = UnitIn(false, blueprintId);  // (it could not be made: ours, not nothing)
    return own && own->ok ? own : m;
  }
  std::string id = Lower(blueprintId);
  const size_t before = models_.size();  // [hitches] (a model made now: what its kind upgrades to read ahead)
  const Model* m = nullptr;
  if (!original) {
    auto listed = Looks().find(id);
    if (listed != Looks().end()) m = FromDisplay(id, id, listed->second, std::string());
  }
  if (!m) m = Blueprint(UnitBlueprintPath(id), original);
  if (readAhead && !original && !makingAhead_ && models_.size() != before) {
    ReadAheadUpgrade(id);  // [hitches]
    // [wreckahead] A kind made as it was wanted (what stands there as a game opens or is loaded, among them) had its wreck made in
    // the frame its first one died. Nothing is shown or said of it: a player learns nothing.
    wreckLater_.push_back(id);
  }
  return m;
}

const std::string& ModelCache::UnitBlueprintPath(const std::string& blueprintId) {
  const std::string id = Lower(blueprintId);
  auto known = unitPaths_.find(id);
  if (known != unitPaths_.end()) return known->second;
  // the game's own units are in /units; a mod's are in its own folder under /mods
  std::string path = "/units/" + id + "/" + id + "_unit.bp";
  if (!There(path)) {
    if (!modUnitsListed_) {
      modUnitsListed_ = true;
      for (std::string& found : vfs_->FindFiles("/mods", "*_unit.bp")) {
        const std::string name = Lower(found.substr(found.rfind('/') + 1));
        modUnits_.emplace(name, std::move(found));  // (sorted: the first of a name is kept)
      }
    }
    auto mod = modUnits_.find(id + "_unit.bp");
    if (mod != modUnits_.end()) path = mod->second;
  }
  return unitPaths_.emplace(id, path).first->second;
}

const Model* ModelCache::RemasteredWreck(const std::string& blueprintId) {
  if (plainOn_ || looksOf_) return nullptr;  // [unitslive]
  const std::string id = Lower(blueprintId);
  const std::string name = "wreck:" + id;
  auto it = models_.find(name);
  if (it != models_.end()) return it->second.get();
  const std::string first = "/preview/" + id + "/" + id + "_wreck_lod0.scm";
  if (!There(first)) {
    models_.emplace(name, nullptr);  // (none: asked once)
    return nullptr;
  }
  // the unit's levels as its blueprint lists them (their distances), the meshes and textures then the wreck's own
  std::vector<LodSource> sources;
  float scale = 1;
  std::string error;
  if (!ReadSources(UnitBlueprintPath(id), &sources, &scale, &error) || sources.empty()) sources.assign(1, LodSource{});
  sources[0].mesh = first;  // (its skeleton: the wreck's own, every vertex on its first bone)
  Model* m = models_.emplace(name, std::make_unique<Model>()).first->second.get();
  Build(m, name, id, sources, false, false, std::string(), false, id + "_wreck");
  if (!m->ok) {  // [ownback] (its file is damaged: the unit's own model as its wreck, as for a unit without one of ours)
    models_[name] = nullptr;
    return nullptr;
  }
  m->unitWreck = true;  // [scenlod]
  // (it lies in the pose its unit died in: by the size the unit is drawn at, the simulation's word before the file's, as Unit)
  const auto look = Looks().find(id);
  m->poseScale = look == Looks().end() ? scale : look->second.scale > 0 ? look->second.scale : 1;
  m->scale = 1;  // (its prop gives its size: the unit's UniformScale)
  m->lights.clear();
  for (ModelLod& lod : m->lods) lod.sway = 0;
  return m;
}

// [bakeddebris] (models.h) One level: the chunks' mesh on its own bones (one a chunk, every vertex on its chunk's), each bone's
// box at rest kept (Model::boneBoxes: how far a chunk reaches from its middle), the unit's finest level's textures and material.
const Model* ModelCache::DebrisChunks(const std::string& blueprintId, const std::string& meshPath) {
  if (plainOn_) return nullptr;  // [unitslive]
  const std::string id = Lower(blueprintId);
  const std::string name = "debris:" + id + ":" + moho::Vfs::Normalize(meshPath);
  auto it = models_.find(name);
  if (it != models_.end()) return it->second.get();
  models_.emplace(name, nullptr);  // (none until made: asked once)
  const Model* unit = Unit(id);
  if (!unit || !unit->ok || unit->lods.empty() || !unit->lods[0].labPbr) {
    fprintf(stderr, "render: %s: its baked debris %s is not used: the unit is not drawn remastered\n", id.c_str(), meshPath.c_str());
    return nullptr;
  }
  std::optional<std::string> file = vfs_->ReadFile(meshPath);
  if (!file) return nullptr;
  auto m = std::make_unique<Model>();
  ReadScmBones(*file, &m->bones);
  // [debrispile] each vertex's height over its chunk's lowest point at rest (model units) in its second texture coordinates'
  // v, which the chunks do not use otherwise: how far a molten part sags (the vertex shader's melt). The file read as LoadScm
  // reads it: 68 bytes a vertex, its position first, the second coordinates at 56, its bone the first byte at 64.
  if (file->size() >= 48 && file->compare(0, 4, "MODL") == 0) {
    int32_t h[11];
    std::memcpy(h, file->data() + 4, sizeof h);
    const int64_t offset = h[3], count = h[5];
    if (offset >= 0 && count > 0 && offset + count * 68 <= static_cast<int64_t>(file->size())) {
      std::vector<float> lowest(256, 1e30f);
      for (int64_t i = 0; i < count; ++i) {
        float y;
        std::memcpy(&y, file->data() + offset + i * 68 + 4, sizeof y);
        float& low = lowest[static_cast<uint8_t>((*file)[static_cast<size_t>(offset + i * 68 + 64)])];
        low = std::min(low, y);
      }
      for (int64_t i = 0; i < count; ++i) {
        char* v = file->data() + offset + i * 68;
        float y;
        std::memcpy(&y, v + 4, sizeof y);
        const float over = y - lowest[static_cast<uint8_t>(v[64])];
        std::memcpy(v + 60, &over, sizeof over);
      }
    }
  }
  ModelLod lod;
  lod.serial = NextLodSerial();
  std::string error;
  if (m->bones.empty() || !LoadScm(device_, *file, m->bones, &lod, &m->boundsMin, &m->boundsMax, &error, &m->boneBoxes, nullptr, 0, false, nullptr,
                                   nullptr, nullptr, false, meshPath)) {  // ([restinverse] a remastered unit's: by the composed rest)
    fprintf(stderr, "render: %s: %s\n", meshPath.c_str(), m->bones.empty() ? "no bones (one a chunk is needed)" : error.c_str());
    return nullptr;
  }
  const ModelLod& like = unit->lods[0];
  lod.albedo = like.albedo;
  lod.normals = like.normals;
  lod.specular = like.specular;
  lod.secondary = like.secondary;
  lod.wearMasks = like.wearMasks;
  lod.labPbr = like.labPbr;
  lod.plainMaterial = like.plainMaterial;
  lod.teamMask = like.teamMask;
  lod.faction = like.faction;
  lod.shaderName = like.shaderName;
  lod.cutoff = like.cutoff;
  lod.heatMask = true;
  // [debrispile] the unit's remastered wreck's textures (the same texture places), which the chunks take on as they cool
  {
    const std::string preview = "/preview/" + id + "/";
    const std::string wreck = preview + (There(preview + "textures/" + id + "_wreck_lab_albedo.dds") ? "textures/" : "") + id + "_wreck_lab_";
    if (There(wreck + "albedo.dds")) {
      lod.burntAlbedo = textures_->Get(wreck + "albedo.dds", like.albedo);
      lod.burntNormals = textures_->Get(wreck + "normal.dds", like.normals);
      lod.burntSpecular = textures_->Get(wreck + "spec.dds", like.specular);
      lod.burntSecondary = There(wreck + "ao.dds") ? textures_->Get(wreck + "ao.dds", textures_->White()) : textures_->White();
    }
  }
  m->lods.push_back(std::move(lod));
  m->scale = unit->scale;
  m->ok = true;
  Model* made = m.get();
  models_[name] = std::move(m);
  printf("render: %s: baked debris, %zu chunks, %u triangles (%s)\n", id.c_str(), made->bones.size(), made->lods[0].indexCount / 3, meshPath.c_str());
  return made;
}

const Model* ModelCache::DebrisHull(const std::string& blueprintId, const std::string& meshPath) {  // [debrishull]
  if (plainOn_) return nullptr;  // [unitslive]
  const std::string id = Lower(blueprintId);
  const std::string name = "debrishull:" + id + ":" + moho::Vfs::Normalize(meshPath);
  auto it = models_.find(name);
  if (it != models_.end()) return it->second.get();
  models_.emplace(name, nullptr);  // (none until made: asked once)
  const Model* unit = Unit(id);
  if (!unit || !unit->ok || unit->lods.empty() || !unit->lods[0].labPbr) {
    fprintf(stderr, "render: %s: its hull %s is not used: the unit is not drawn remastered\n", id.c_str(), meshPath.c_str());
    return nullptr;
  }
  std::optional<std::string> file = vfs_->ReadFile(meshPath);
  if (!file) return nullptr;
  auto m = std::make_unique<Model>();
  // (on the unit's skeleton as drawn - the game's, which the remastered meshes are mapped onto by their bones' names, as
  // LoadScm does for every level - so that the game's sinking poses it as the ship; each of the file's bones must be there)
  std::vector<ModelBone> own;
  ReadScmBones(*file, &own);
  for (const ModelBone& b : own) {
    bool found = false;
    for (const ModelBone& s : unit->bones) found = found || s.name == b.name;
    if (!found) {
      fprintf(stderr, "render: %s: its hull %s is not used: its bone %s is not the unit's\n", id.c_str(), meshPath.c_str(), b.name.c_str());
      return nullptr;
    }
  }
  m->bones = unit->bones;
  ModelLod lod;
  lod.serial = NextLodSerial();
  std::string error;
  if (!LoadScm(device_, *file, m->bones, &lod, &m->boundsMin, &m->boundsMax, &error, &m->boneBoxes, nullptr, 0, false, nullptr, nullptr, nullptr,
               false, meshPath)) {  // ([restinverse] a remastered unit's: by the composed rest)
    fprintf(stderr, "render: %s: %s\n", meshPath.c_str(), error.c_str());
    return nullptr;
  }
  const ModelLod& like = unit->lods[0];
  lod.albedo = like.albedo;
  lod.normals = like.normals;
  lod.specular = like.specular;
  lod.secondary = like.secondary;
  lod.wearMasks = like.wearMasks;
  lod.labPbr = like.labPbr;
  lod.plainMaterial = like.plainMaterial;
  lod.teamMask = like.teamMask;
  lod.faction = like.faction;
  lod.shaderName = like.shaderName;
  lod.cutoff = like.cutoff;
  m->lods.push_back(std::move(lod));
  m->scale = unit->scale;
  m->deckHeight = unit->deckHeight;
  m->hitShape = unit->hitShape;
  m->paintSpots = unit->paintSpots;
  m->paintMaterial = unit->paintMaterial;
  m->ok = true;
  Model* made = m.get();
  models_[name] = std::move(m);
  printf("render: %s: its hull without the thrown parts, %u triangles (%s)\n", id.c_str(), made->lods[0].indexCount / 3, meshPath.c_str());
  return made;
}

bool ModelCache::Remastered(const std::string& blueprintId) const {
  if (plainOn_) return false;  // [unitslive]
  const std::string id = Lower(blueprintId);
  return There("/preview/" + id + "/" + id + "_lod0.scm") || There("/mods/labvisuals/textures/" + id + "/" + id + "_lab_albedo.dds");
}

const Model* ModelCache::FromDisplay(const std::string& key, const std::string& base, const DisplayEntry& entry, const std::string& faction,
                                     bool effect) {
  const std::string name = "display:" + key + (faction.empty() ? std::string() : "#" + faction) + (effect ? "#effect" : "");
  auto it = models_.find(name);
  if (it != models_.end()) return it->second.get();
  Model* m = models_.emplace(name, std::make_unique<Model>()).first->second.get();
  // [zerosize] (visuals' request 219) A unit whose blueprint gives it the size 0 has nothing to show: the campaign's jammer crystal
  // XSC9002 sets two such decoys (XSC9010, XSC9011) on its own place, for the radar only. (Units come here by their id, everything
  // else by its blueprint's path.)
  if (entry.scale == 0 && !effect && !key.empty() && key[0] != '/' && key.compare(0, 5, "mesh:") != 0) {
    m->nothing = true;
    return m;
  }
  m->scale = MeshScale(entry.scale);
  // [spikes] A prop's look as the simulation has it that names the very files its blueprint file does (a map's props once
  // the game has begun: every kind of them had its model made from its .bp file as the map opened, and was made again
  // from the simulation's looks in the game's first frames, a hundred models of the map in one frame): the model made
  // from the file taken as it is (what Build makes of the same files: the same buffers and textures), its levels numbered
  // anew as Build would number them, the rest as this way makes it (no simTree, as before).
  if (!effect && faction.empty() && !key.empty() && key[0] == '/') {
    auto from = builtFrom_.find(key);
    auto made = models_.find(key);
    if (from != builtFrom_.end() && made != models_.end() && made->second && made->second->ok && from->second.scale == m->scale &&
        made->second->lods.size() == entry.lods.size() && SameSources(from->second.sources, entry.lods)) {
      *m = *made->second;
      m->simTree = false;
      // (its levels numbered anew, as Build numbers them: the model renderer draws a level's instances together by the
      // level itself, sorted by these numbers, so two copies under one number would be drawn one instance at a time)
      for (size_t i = 0; i < m->lods.size(); ++i) {
        m->lods[i].serial = NextLodSerial();
        m->lods[i].cutoff = entry.lods[i].cutoff;  // (the simulation's distances, often its own: FAF sets the props'; not drawn by)
      }
      ++madeAlike;
      if (HitchLog::on) HitchLog::Add("same model as its file's: " + key, 0);
      return m;
    }
  }
  Build(m, key, base, entry.lods, false, true, faction, effect);
  return m;
}

// [spikes] (FromDisplay) the levels name the same files, shaders and treads (paths as the file system takes them; their
// distances may differ, which Build only keeps: ModelLod::cutoff)
bool ModelCache::SameSources(const std::vector<LodSource>& a, const std::vector<LodSource>& b) {
  if (a.size() != b.size()) return false;
  auto same = [](const std::string& x, const std::string& y) { return x == y || moho::Vfs::Normalize(x) == moho::Vfs::Normalize(y); };
  for (size_t i = 0; i < a.size(); ++i) {
    const LodSource &x = a[i], &y = b[i];
    if (x.scrolling != y.scrolling || x.shader != y.shader || !same(x.mesh, y.mesh) || !same(x.albedo, y.albedo) ||
        !same(x.normals, y.normals) || !same(x.specular, y.specular) || !same(x.secondary, y.secondary))
      return false;
  }
  return true;
}

const Model* ModelCache::Mesh(const std::string& meshPath, const std::string& albedoPath, const std::string& shader, float uniformScale) {
  const std::string mesh = moho::Vfs::Normalize(meshPath);
  const std::string any = "mesh:" + mesh + "|" + albedoPath + "|" + shader, key = any + "|" + std::to_string(uniformScale);
  auto it = models_.find("display:" + key);
  if (it != models_.end()) return it->second.get();
  auto& [sizes, first] = meshScales_[any];
  if (sizes >= kMeshScales) return first;
  DisplayEntry entry;
  entry.scale = uniformScale;
  LodSource lod;
  lod.shader = shader;
  lod.mesh = mesh;
  if (!albedoPath.empty()) {
    lod.albedo = moho::Vfs::Normalize(albedoPath);
    lod.albedoNamed = true;
  }
  entry.lods.push_back(std::move(lod));
  const size_t slash = mesh.rfind('/');
  std::string base = mesh.substr(slash == std::string::npos ? 0 : slash + 1);
  base = base.substr(0, base.rfind('.'));
  const Model* made = FromDisplay(key, base, entry, std::string());
  if (!sizes++) first = made;
  return made;
}

const Model* ModelCache::Wreck(const Model* of, bool ownScale) {
  if (!of || !of->ok) return of;
  auto& kept = wrecks_[ownScale ? 1 : 0];
  auto it = kept.find(of);
  if (it != kept.end()) return it->second.get();
  auto wreck = std::make_unique<Model>(*of);  // (the same buffers and textures)
  if (!ownScale) wreck->poseScale = of->scale, wreck->scale = 1;
  wreck->unitWreck = !ownScale;  // [scenlod] (a unit's; a burnt tree keeps its own size)
  wreck->lights.clear();
  for (ModelLod& lod : wreck->lods) {
    lod.serial = NextLodSerial();
    lod.wreck = true;
    lod.sway = 0;  // (a burnt tree does not wave)
  }
  return kept.emplace(of, std::move(wreck)).first->second.get();
}

const PersonalShieldLook& ModelCache::PersonalShield(const std::string& blueprintId) {
  const std::string id = Lower(blueprintId);
  auto known = personalShields_.find(id);
  if (known != personalShields_.end()) return known->second;
  PersonalShieldLook& look = personalShields_[id];
  const std::string& path = UnitBlueprintPath(id);
  auto text = path.empty() ? std::optional<std::string>() : vfs_->ReadFile(path);
  BpValue bp;
  if (!text || !ReadBlueprintFile(*text, &bp)) return look;
  const BpValue& own = bp["Display"]["PersonalShield"];
  if (!own.IsTable()) return look;
  look.any = true;
  look.hitOnly = own["HitOnly"].kind == BpValue::Bool && own["HitOnly"].boolean;
  look.capsule = Lower(own["Shell"].StringOr(std::string())) == "capsule";
  const std::string lattice = own["Lattice"].StringOr(std::string());
  if (!lattice.empty() && There(lattice)) look.lattice = textures_->Get(lattice);
  const BpValue& size = own["ShellSize"];
  if (size.IsTable() && size.items.size() >= 3) {
    look.sized = true;
    for (int k = 0; k < 3; ++k) look.size[k] = static_cast<float>(size.Item(static_cast<size_t>(k)).NumberOr(0));
    look.sized = look.size[0] > 0 && look.size[1] > 0 && look.size[2] > 0;
  }
  const BpValue& centre = own["ShellCentre"];
  if (centre.IsTable() && centre.items.size() >= 3) {
    look.centred = true;
    for (int k = 0; k < 3; ++k) look.centre[k] = static_cast<float>(centre.Item(static_cast<size_t>(k)).NumberOr(0));
  }
  return look;
}

const std::string& ModelCache::Faction(const std::string& blueprintId) {  // [wakes]
  const std::string id = Lower(blueprintId);
  auto known = factions_.find(id);
  if (known != factions_.end()) return known->second;
  std::string& faction = factions_[id];
  faction = UnitFaction(id);  // (the game's own units: by the id, as always)
  if (!faction.empty()) return faction;
  const std::string& path = UnitBlueprintPath(id);
  auto text = path.empty() ? std::optional<std::string>() : vfs_->ReadFile(path);
  BpValue bp;
  if (!text || !ReadBlueprintFile(*text, &bp)) return faction;
  auto named = [](const std::string& name) {
    const std::string n = Lower(name);
    return n == "uef" || n == "aeon" || n == "cybran" || n == "seraphim" ? n : std::string();
  };
  faction = named(bp["General"]["FactionName"].StringOr(std::string()));
  for (size_t k = 0; faction.empty() && k < bp["Categories"].items.size(); ++k) faction = named(bp["Categories"].Item(k).StringOr(std::string()));
  return faction;
}

bool ModelCache::HasCategory(const std::string& blueprintId, const std::string& category) {  // [debriscommander]
  const std::string id = Lower(blueprintId);
  auto known = categories_.find(id);
  if (known == categories_.end()) {
    std::vector<std::string>& list = categories_[id];
    const std::string& path = UnitBlueprintPath(id);
    auto text = path.empty() ? std::optional<std::string>() : vfs_->ReadFile(path);
    BpValue bp;
    if (text && ReadBlueprintFile(*text, &bp))
      for (size_t k = 0; k < bp["Categories"].items.size(); ++k) list.push_back(bp["Categories"].Item(k).StringOr(std::string()));
    known = categories_.find(id);
  }
  for (const std::string& c : known->second)
    if (c == category) return true;
  return false;
}

Vec3 OnShell(const Model& shell, Vec3 rest) {
  const Model::ShellShape& s = shell.shellShape;
  const float scale = shell.scale > 0 ? shell.scale : 1;
  const float p[3] = {rest.x / scale, rest.y / scale, rest.z / scale};
  const float t = std::clamp(p[s.along] - s.centre[s.along], -s.half, s.half);
  const float into = std::fabs(t) - (s.half - s.cap);
  const float section = into <= 0 ? 1.0f : std::sqrt(std::max(0.0f, 1 - (into / s.cap) * (into / s.cap)));
  const float dx = p[s.acrossA] - s.centre[s.acrossA], dy = p[s.acrossB] - s.centre[s.acrossB];
  float out[3];
  out[s.along] = s.centre[s.along] + t;
  out[s.acrossA] = s.centre[s.acrossA];
  out[s.acrossB] = s.centre[s.acrossB];
  const float a = s.a * section, b = s.b * section;
  if (a > 1e-4f && b > 1e-4f && (std::fabs(dx) > 1e-4f || std::fabs(dy) > 1e-4f)) {
    // (the superellipse's |x/a|^3.2 + |y/b|^3.2 = 1, met along the point's way from the axis)
    const float k = std::pow(std::pow(std::fabs(dx) / a, 3.2f) + std::pow(std::fabs(dy) / b, 3.2f), -1 / 3.2f);
    out[s.acrossA] += dx * k;
    out[s.acrossB] += dy * k;
  }
  return Vec3{out[0] * scale, out[1] * scale, out[2] * scale};
}

const Model* ModelCache::ShieldShell(const Model* of, const PersonalShieldLook& look) {
  auto known = shells_.find(of);
  if (known != shells_.end()) return known->second.get();
  auto m = std::make_unique<Model>();
  const gfx::Texture lattice = look.lattice;
  const Vec3 lo = of->boundsMin, hi = of->boundsMax;
  float c[3] = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
  const float h[3] = {(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f};
  if (look.centred)
    for (int k = 0; k < 3; ++k) c[k] = look.centre[k];
  // (its long axis the model's longest side, or z with the blueprint's size; the other two across it)
  const int along = look.sized ? 2 : h[2] >= h[0] && h[2] >= h[1] ? 2 : h[0] >= h[1] ? 0 : 1;
  const int acrossA = along == 0 ? 1 : 0, acrossB = along == 2 ? 1 : 2;
  const float margin = 0.22f * std::min(h[acrossA], h[acrossB]);
  const float a = look.sized ? look.size[0] : h[acrossA] + margin, b = look.sized ? look.size[1] : h[acrossB] + margin;
  const float half = look.sized ? look.size[2] * 0.5f : h[along] + margin;
  const float cap = std::min(std::max(a, b), half);  // (how long each rounded end is)
  constexpr int kRings = 64, kAround = 72;
  constexpr float kPower = 3.2f;
  std::vector<ScmVertex> vertices;
  vertices.reserve(static_cast<size_t>(kRings) * kAround);
  auto at = [&](int ring, int k) {
    // along: the ends' rings closer together, where the shape turns
    const float u = static_cast<float>(ring) / (kRings - 1) * 2 - 1;  // -1 .. 1
    const float t = std::copysign(std::pow(std::fabs(u), 0.85f), u) * half;
    const float into = std::fabs(t) - (half - cap);
    const float s = into <= 0 ? 1.0f : std::sqrt(std::max(0.0f, 1 - (into / cap) * (into / cap)));
    const float angle = static_cast<float>(k) / kAround * 6.2831853f;
    const float ca = std::cos(angle), sa = std::sin(angle);
    float p[3];
    p[along] = c[along] + t;
    p[acrossA] = c[acrossA] + s * a * std::copysign(std::pow(std::fabs(ca), 2 / kPower), ca);
    p[acrossB] = c[acrossB] + s * b * std::copysign(std::pow(std::fabs(sa), 2 / kPower), sa);
    return Vec3{p[0], p[1], p[2]};
  };
  for (int ring = 0; ring < kRings; ++ring)
    for (int k = 0; k < kAround; ++k) {
      const Vec3 p = at(ring, k);
      // its way out: from its neighbours along and around (at the very ends, along the axis)
      const Vec3 du = at(std::min(ring + 1, kRings - 1), k) - at(std::max(ring - 1, 0), k);
      const Vec3 dv = at(ring, (k + 1) % kAround) - at(ring, (k + kAround - 1) % kAround);
      Vec3 n = Cross(dv, du);
      float axis[3] = {0, 0, 0};
      axis[along] = ring < kRings / 2 ? -1.0f : 1.0f;
      if (Length(n) < 1e-6f) n = {axis[0], axis[1], axis[2]};
      n = Normalize(n);
      float centre[3] = {c[0], c[1], c[2]};
      centre[along] = along == 0 ? p.x : along == 1 ? p.y : p.z;  // (the axis's point level with it)
      if (Dot(n, p - Vec3{centre[0], centre[1], centre[2]}) < 0 && Length(p - Vec3{centre[0], centre[1], centre[2]}) > 1e-4f) n = n * -1.0f;
      const Vec3 tangent = Normalize(du.x == 0 && du.y == 0 && du.z == 0 ? Vec3{axis[0], axis[1], axis[2]} : du);
      const Vec3 binormal = Cross(n, tangent);
      ScmVertex v{};
      v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
      v.normal[0] = n.x, v.normal[1] = n.y, v.normal[2] = n.z;
      v.tangent[0] = tangent.x, v.tangent[1] = tangent.y, v.tangent[2] = tangent.z;
      v.binormal[0] = binormal.x, v.binormal[1] = binormal.y, v.binormal[2] = binormal.z;
      v.uv0[0] = static_cast<float>(k) / kAround;
      v.uv0[1] = static_cast<float>(ring) / (kRings - 1);
      vertices.push_back(v);
    }
  std::vector<uint32_t> indices;
  indices.reserve(static_cast<size_t>(kRings - 1) * kAround * 6);
  for (int ring = 0; ring + 1 < kRings; ++ring)
    for (int k = 0; k < kAround; ++k) {
      const uint32_t i0 = static_cast<uint32_t>(ring * kAround + k), i1 = static_cast<uint32_t>(ring * kAround + (k + 1) % kAround);
      const uint32_t i2 = i0 + kAround, i3 = i1 + kAround;
      for (uint32_t i : {i0, i2, i1, i1, i2, i3}) indices.push_back(i);
    }
  ModelLod lod;
  lod.serial = NextLodSerial();
  gfx::BufferDesc vb;
  vb.stride = sizeof(ScmVertex);
  vb.size = static_cast<uint32_t>(vertices.size() * sizeof(ScmVertex));
  vb.data = vertices.data();
  lod.vertices = device_->CreateBuffer(vb);
  gfx::BufferDesc ib;
  ib.kind = gfx::BufferKind::Index;
  ib.stride = 4;
  ib.size = static_cast<uint32_t>(indices.size() * sizeof(uint32_t));
  ib.data = indices.data();
  lod.indices = device_->CreateBuffer(ib);
  lod.indexCount = static_cast<uint32_t>(indices.size());
  lod.vertexCount = static_cast<uint32_t>(vertices.size());
  lod.indexBytes = 4;
  lod.albedo = lattice;
  lod.normals = textures_->White();
  lod.specular = textures_->White();
  lod.shaderName = "PersonalShieldShell";
  lod.shell = lod.glass = lod.blend = true;
  lod.teamMask = false;
  lod.noShadow = true;
  m->lods.push_back(lod);
  m->scale = of->scale;
  {  // (its box: the capsule's extent along each of the model's axes)
    float e[3];
    e[along] = half;
    e[acrossA] = a;
    e[acrossB] = b;
    m->boundsMin = {c[0] - e[0], c[1] - e[1], c[2] - e[2]};
    m->boundsMax = {c[0] + e[0], c[1] + e[1], c[2] + e[2]};
  }
  m->shellShape.along = along;
  m->shellShape.acrossA = acrossA;
  m->shellShape.acrossB = acrossB;
  for (int k = 0; k < 3; ++k) m->shellShape.centre[k] = c[k];
  m->shellShape.a = a;
  m->shellShape.b = b;
  m->shellShape.half = half;
  m->shellShape.cap = cap;
  m->ok = static_cast<bool>(lod.vertices) && static_cast<bool>(lod.indices);
  return shells_.emplace(of, std::move(m)).first->second.get();
}

namespace {

// [byunit] "/projectiles/tdfgauss01/tdfgauss01_proj.bp": "tdfgauss01" (as ModelCache::Blueprint names the files beside it)
std::string ShotBase(const std::string& path) {
  std::string base = path.substr(path.rfind('/') + 1);
  const size_t under = base.rfind('_');
  return under == std::string::npos ? base.substr(0, base.rfind('.')) : base.substr(0, under);
}

}  // namespace

const Model* ModelCache::ShotByUnit(const std::string& blueprintPath, const std::string& unit) {
  if (plainOn_) return nullptr;  // [unitslive] (a shell of ours)
  const std::string path = moho::Vfs::Normalize(blueprintPath);
  const std::string base = ShotBase(path);
  const std::string own = base + "/by_unit/" + Lower(unit);
  if (unit.empty() || !There("/preview/" + own + "/" + base + "_lod0.scm")) return nullptr;
  const std::string key = path + "#by_unit#" + Lower(unit);
  auto it = models_.find(key);
  if (it != models_.end()) return it->second.get();
  Model* m = models_.emplace(key, std::make_unique<Model>()).first->second.get();
  std::vector<LodSource> sources;
  std::string error;
  if (!ReadSources(path, &sources, &m->scale, &error, nullptr)) {
    if (!error.empty()) fprintf(stderr, "render: model %s (%s's): %s\n", path.c_str(), unit.c_str(), error.c_str());
    return m;
  }
  Build(m, path + " (" + unit + ")", own, sources, false, false, std::string(), false, base);
  if (m->ok) printf("render: %s drawn %s's way (by_unit)\n", base.c_str(), Lower(unit).c_str());
  return m;
}

std::string ModelCache::ShotEffectByUnit(const std::string& blueprintPath, const std::string& effect, const std::string& unit) {
  if (unit.empty() || effect.empty()) return std::string();
  const std::string path = moho::Vfs::Normalize(blueprintPath), named = moho::Vfs::Normalize(effect);
  const std::string file = std::string(kRemasteredEffects) + path.substr(0, path.rfind('/') + 1) + "by_unit/" + Lower(unit) +
                           named.substr(named.rfind('/'));
  auto there = byUnitFiles_.find(file);
  if (there == byUnitFiles_.end()) {
    there = byUnitFiles_.emplace(file, There(file)).first;
    if (there->second) printf("render: %s drawn %s's way (by_unit)\n", file.c_str(), Lower(unit).c_str());
  }
  if (there->second) return file;
  // ([hitown] an alias: the stock file's version, as EmitterByUnit below; hits name several)
  for (const auto& [alias, stock] : moho::EffectAliases())
    if (alias == named) return ShotEffectByUnit(blueprintPath, stock, unit);
  return std::string();
}

std::string ModelCache::EmitterByUnit(const std::string& effect, const std::string& unit) {  // [unitfx] (models.h)
  if (unit.empty() || effect.empty()) return std::string();
  const std::string named = moho::Vfs::Normalize(effect);
  const size_t slash = named.rfind('/');
  if (slash == std::string::npos) return std::string();
  const std::string file = std::string(kRemasteredEffects) + named.substr(0, slash + 1) + "by_unit/" + Lower(unit) + named.substr(slash);
  auto there = byUnitFiles_.find(file);
  if (there == byUnitFiles_.end()) {
    there = byUnitFiles_.emplace(file, There(file)).first;
    if (there->second) printf("render: %s played %s's way (by_unit)\n", named.c_str(), Lower(unit).c_str());
  }
  if (there->second) return file;
  // (a remaster alias of a stock emitter, sim/effect_aliases.h: in a game the scripts name the alias, and the same stock
  // file has several; the unit's version of the STOCK file serves them all where the alias has none of its own, so that
  // one file in effects/emitters/by_unit/<unit>/ is that unit's fire in a game and on the stand alike)
  for (const auto& [alias, stock] : moho::EffectAliases())
    if (alias == named) return EmitterByUnit(stock, unit);
  return std::string();
}

std::string ModelCache::DrawnOnly(const std::string& normalized) const {  // [mapprops] (models.h)
  if (normalized.compare(0, 6, "/maps/") != 0 || There(normalized)) return normalized;
  std::string own = std::string(kRemasteredMaps) + normalized.substr(5);
  return There(own) ? own : normalized;
}

const Model* ModelCache::Blueprint(const std::string& blueprintPath, bool original, const std::string& faction, bool effect) {
  std::string path = moho::Vfs::Normalize(blueprintPath);
  if (plainOn_ && !original && OfUnits(path)) return Shown()->Blueprint(path, false, faction, effect);  // [unitslive]
  // "/units/uel0201/uel0201_unit.bp": the files beside it are named after the blueprint file
  const size_t slash = path.rfind('/');
  const std::string dir = path.substr(0, slash + 1);
  std::string base = path.substr(slash + 1);
  const size_t under = base.rfind('_');
  base = under == std::string::npos ? base.substr(0, base.rfind('.')) : base.substr(0, under);
  if (!original) {
    auto listed = Looks().find(path);
    if (listed != Looks().end()) return FromDisplay(path, base, listed->second, faction, effect);
  }
  const std::string key = original ? path + "#original" : (faction.empty() ? path : path + "#" + faction) + (effect ? "#effect" : "");
  auto it = models_.find(key);
  if (it != models_.end()) return it->second.get();
  Model* m = models_.emplace(key, std::make_unique<Model>()).first->second.get();
  std::vector<LodSource> sources;
  std::string error;
  std::string named;
  // [mapprops] a map's prop the picture alone draws: read from the drawn-only root where /maps lacks it (remasters.h)
  const std::string from = DrawnOnly(path);
  if (!ReadSources(from, &sources, &m->scale, &error, &named)) {
    if (!error.empty()) fprintf(stderr, "render: model %s: %s\n", path.c_str(), error.c_str());
    // [nomesh] A unit's blueprint that was read and names no mesh has nothing to show: FAF 3841's helper ZXA0003, which every
    // mobile factory and carrier carries (it had a hidden mesh before). One with a mesh file of its own all the same (the
    // game's or ours) keeps the box: that is a file not used, not a unit without a body.
    if (error.empty() && named.empty() && path.size() > 8 && path.compare(path.size() - 8, 8, "_unit.bp") == 0 &&
        !vfs_->Exists(dir + base + "_lod0.scm") && !vfs_->Exists("/preview/" + base + "/" + base + "_lod0.scm"))
      m->nothing = true;
    // (a blueprint that names a mesh blueprint instead of holding its mesh: the debris a dying unit
    // throws, "/meshes/projectiles/debris_misc_04_mesh"; that one's levels, at this blueprint's scale)
    if (!named.empty()) {
      named = moho::Vfs::Normalize(named);
      if (named.size() < 3 || named.compare(named.size() - 3, 3, ".bp") != 0) named += ".bp";
      if (named != path && There(DrawnOnly(named))) {
        const float scale = m->scale;
        const Model* of = Blueprint(named, original, faction, effect);
        if (of->ok) {
          *m = *of;  // (the same buffers and textures)
          m->scale = scale;
          if (const auto old = oldMesh_.find(of); old != oldMesh_.end()) oldMesh_[m] = old->second;  // [outline]
          if (const auto old = oldTextures_.find(of); old != oldTextures_.end()) oldTextures_[m] = old->second;  // [lines]
          // (a level's number stands for the level AND the model's scale wherever a drawn thing is kept by it: its own here,
          // as FromDisplay gives a model made from another's levels)
          for (ModelLod& lod : m->lods) lod.serial = NextLodSerial();
        }
      }
    }
    return m;
  }
  Build(m, path, base, sources, original, false, faction, effect);  // ([mapprops] by its given path: its prop look is found by that)
  // [spikes] (what it was made from, for the simulation's look of it that names the same: FromDisplay. Not where the lab's
  // LabVisuals textures stand in for the finest level's, which a look from the simulation does not take)
  if (!original && faction.empty() && !effect && m->ok && !There("/mods/labvisuals/textures/" + base + "/" + base + "_lab_albedo.dds"))
    builtFrom_[path] = {sources, m->scale};
  // [plants] (the game's trees: Model::simTree)
  if (auto text = vfs_->ReadFile(from)) {
    BpValue bp;
    if (ReadBlueprintFile(*text, &bp)) {
      const std::string kind = bp["ScriptClass"].StringOr(std::string());
      m->simTree = kind == "Tree" || kind == "TreeGroup";
    }
  }
  return m;
}

const Model* ModelCache::Made(const std::string& blueprintPath) const {  // [rocks]
  const auto it = models_.find(moho::Vfs::Normalize(blueprintPath));
  return it == models_.end() ? nullptr : it->second.get();
}

void ModelCache::Renew(const std::string& blueprintPath) {
  const std::string path = moho::Vfs::Normalize(blueprintPath);
  const auto it = models_.find(path);
  if (it == models_.end()) return;
  for (const ModelLod& lod : it->second->lods) device_->Destroy(lod.vertices), device_->Destroy(lod.indices);
  std::vector<LodSource> sources;
  float scale = 1;
  std::string error;
  if (ReadSources(DrawnOnly(path), &sources, &scale, &error)) {  // [mapprops]
    AstraMeshes(&sources);  // [setonsv123] (the files Build read)
    for (const LodSource& s : sources)
      for (const std::string* f : {&s.mesh, &s.albedo, &s.normals, &s.specular, &s.secondary}) textures_->Drop(*f);
  }
  std::unique_ptr<Model> model = std::move(it->second);  // (made as any other, then put where the old one was)
  models_.erase(it);
  Blueprint(path);
  std::unique_ptr<Model>& fresh = models_[path];
  *model = std::move(*fresh);
  lightsFrom_.erase(fresh.get());
  fresh = std::move(model);
}

bool ModelCache::ReadSources(const std::string& path, std::vector<LodSource>* sources, float* scale, std::string* error,
                             std::string* meshBlueprint) {
  const size_t slash = path.rfind('/');
  const std::string dir = path.substr(0, slash + 1);
  std::string base = path.substr(slash + 1);
  const size_t under = base.rfind('_');
  base = under == std::string::npos ? base.substr(0, base.rfind('.')) : base.substr(0, under);
  auto text = vfs_->ReadFile(path);
  BpValue bp;
  if (!text || !ReadBlueprintFile(*text, &bp)) {
    *error = text ? "the blueprint cannot be read" : "no such blueprint";
    return false;
  }
  const BpValue& display = bp["Display"];
  const bool meshFile = !display.IsTable() && bp["LODs"].IsTable();  // a mesh blueprint itself
  if (!meshFile && !display["Mesh"].IsTable()) {
    // (nothing to draw here, as many projectiles are effects only; but it may name a mesh blueprint
    // instead of holding its mesh, at its own scale: Blueprint takes that one's)
    if (meshBlueprint) *meshBlueprint = display["MeshBlueprint"].StringOr(std::string());
    *scale = static_cast<float>(display["UniformScale"].NumberOr(1));
    return false;
  }
  const BpValue& lods = meshFile ? bp["LODs"] : display["Mesh"]["LODs"];
  *scale = static_cast<float>((meshFile ? bp : display)["UniformScale"].NumberOr(1));
  const size_t count = std::max<size_t>(1, lods.items.size());
  for (size_t i = 0; i < count; ++i) {
    const BpValue& entry = lods.Item(i);
    // a name in the blueprint is beside the blueprint unless it starts at the root; a texture the
    // blueprint does not name has a standard name and may well not be there
    static const std::string drawnRoot = std::string(kRemasteredMaps) + "/";
    const bool drawnOnly = path.compare(0, drawnRoot.size(), drawnRoot) == 0;  // [mapprops]
    auto file = [&](const char* k, const std::string& standard, bool* named) {
      const std::string given = entry[k].StringOr(std::string());
      if (named) *named = !given.empty();
      std::string at = given.empty() ? (standard.empty() ? std::string() : dir + base + standard) : given[0] == '/' ? given : dir + given;
      // [mapprops] a map's file the picture alone draws (a mesh or texture named /maps/<map>/... by a drawn-only prop's
      // blueprint): from the drawn-only root where /maps lacks it, as the blueprint itself (remasters.h)
      // (only for a blueprint read from there: a map's own blueprint takes nothing of it)
      if (!drawnOnly || at.empty()) return at;
      const std::string low = moho::Vfs::Normalize(at);
      if (low.compare(0, 6, "/maps/") == 0 && !There(low)) {
        const std::string own = std::string(kRemasteredMaps) + low.substr(5);
        if (There(own)) at = own;
      }
      return at;
    };
    LodSource s;
    s.cutoff = static_cast<float>(entry["LODCutoff"].NumberOr(1e9));
    s.scrolling = entry["Scrolling"].kind == BpValue::Bool && entry["Scrolling"].boolean;
    s.shader = entry["ShaderName"].StringOr("Unit");
    s.mesh = file("MeshName", "_lod" + std::to_string(i) + ".scm", nullptr);
    s.albedo = file("AlbedoName", "_albedo.dds", &s.albedoNamed);
    s.normals = file("NormalsName", "_normalsts.dds", &s.normalsNamed);
    s.specular = file("SpecularName", "_specteam.dds", &s.specularNamed);
    s.secondary = file("SecondaryName", "", &s.secondaryNamed);
    sources->push_back(std::move(s));
  }
  return true;
}

void ModelCache::Prefetch(const std::vector<std::string>& unitIds) {
  if (ModelCache* shown = Shown()) return shown->Prefetch(unitIds);  // [unitslive]
  std::vector<std::string> files;
  for (const std::string& unitId : unitIds) {
    const std::vector<std::string> own = UnitFiles(unitId);  // [hitches] (the list, as before, in UnitFiles)
    files.insert(files.end(), own.begin(), own.end());
  }
  textures_->Fetch(files);
}

// (Prefetch's list of one unit's files; none when its model is made already)
std::vector<std::string> ModelCache::UnitFiles(const std::string& unitId) {
  std::vector<std::string> files;
  const std::string id = Lower(unitId);
  std::vector<LodSource> sources;
  auto listed = Looks().find(id);
  if (listed != Looks().end()) {
    if (models_.count("display:" + id)) return files;
    sources = listed->second.lods;
  } else {
    const std::string& path = UnitBlueprintPath(id);
    if (models_.count(path)) return files;
    float scale = 1;
    std::string error;
    if (!ReadSources(path, &sources, &scale, &error)) return files;
  }
  FilesOf(id, std::string(), std::move(sources), listed != Looks().end(), &files);
  return files;
}

void ModelCache::FilesOf(const std::string& id, const std::string& stem, std::vector<LodSource> sources, bool merged, std::vector<std::string>* out) const {
  std::vector<std::string>& files = *out;
  // [ownskins] (what Build takes, by its own plan: a remastered one's meshes and textures, its own or those of the unit whose
  // mesh it draws; of the blueprint's only the skeleton's mesh and the textures nothing of ours stands in for)
  const BuildPlan plan = PlanBuild(id, std::move(sources), false, stem);
  std::string lab = plan.previewed ? OwnLab(plan) : merged ? std::string() : "/mods/labvisuals/textures/" + id + "/" + id + "_lab_";
  if (!lab.empty() && !There(lab + "albedo.dds")) lab.clear();
  if (!plan.skeletonMesh.empty()) files.push_back(plan.skeletonMesh);
  for (size_t i = 0; i < plan.sources.size(); ++i) {
    if (!plan.sources[i].mesh.empty()) files.push_back(plan.sources[i].mesh);
    NamedTextures(plan.sources[i], plan.previewed || i == 0 ? lab : std::string(), &files);
  }
  if (!lab.empty())
    for (const char* kind : {"albedo", "normal", "spec", "ao"}) files.push_back(lab + kind + ".dds");
  for (const char* end : {"_build.dds", "_lod0_build.bin"})  // [serabuild]
    if (plan.previewed && There(plan.preview + plan.file + end)) files.push_back(plan.preview + plan.file + end);
  if (wearArt && plan.previewed && !lab.empty())  // [grime] (its wear art, where Build takes it)
    for (const char* kind : {"masks", "damage_albedo", "damage_normal"}) files.push_back(lab + kind + ".dds");
}

// [shotahead] (models.h) One projectile of a kind's weapons asked for: its shell, and the kind's own where it has one
void ModelCache::AskShot(const std::string& blueprint, const std::string& unit) {
  std::string path = moho::Vfs::Normalize(blueprint);
  if (path.size() < 4 || path.compare(path.size() - 3, 3, ".bp") != 0) return;  // (a weapon that fires none)
  if (path.compare(0, 9, "/effects/") == 0) return;  // (an effect's entity: World asks for it as one, another model than Blueprint's)
  if (shotsAsked_.insert(path).second) shots_.push_back({path, std::string(), {}, {}});
  const std::string base = ShotBase(path);
  if (!unit.empty() && There("/preview/" + base + "/by_unit/" + unit + "/" + base + "_lod0.scm") && shotsAsked_.insert(path + "#" + unit).second)
    shots_.push_back({path, unit, {}, {}});
}

bool ModelCache::ShotStep() {
  for (size_t k = 0; k < shots_.size(); ++k) {
    ShotAhead& s = shots_[k];
    const std::string key = s.unit.empty() ? s.path : s.path + "#by_unit#" + s.unit;
    auto drop = [&] { shots_.erase(shots_.begin() + static_cast<std::ptrdiff_t>(k)); };
    if (models_.count(key) || models_.count("display:" + key)) {  // (its first shot came first)
      drop();
      return false;
    }
    if (!s.asked) {
      std::vector<LodSource> sources;
      const auto listed = Looks().find(s.path);
      const bool merged = s.unit.empty() && listed != Looks().end();
      if (merged) {
        sources = listed->second.lods;
      } else {
        float scale = 1;
        std::string error;
        if (!ReadSources(s.path, &sources, &scale, &error)) sources.clear();
      }
      if (sources.empty()) {  // (an effect without a model, or one named elsewhere: left to its first use)
        drop();
        return false;
      }
      const std::string base = ShotBase(s.path);
      std::vector<std::string> files;
      FilesOf(s.unit.empty() ? base : base + "/by_unit/" + s.unit, s.unit.empty() ? std::string() : base, std::move(sources), merged, &files);
      for (const std::string& f : files) {
        const std::string n = moho::Vfs::Normalize(f);
        std::vector<std::string>& to = n.size() > 4 && n.compare(n.size() - 4, 4, ".dds") == 0 ? s.textures : s.others;
        if (n.empty() || std::find(to.begin(), to.end(), n) != to.end() || !There(n)) continue;
        to.push_back(n);
      }
      textures_->MakeAhead(s.textures);
      textures_->FetchLater(s.others);
      s.asked = true;
      return false;
    }
    bool all = true;
    for (const std::string& f : s.textures) all = all && !textures_->Ahead(f);
    for (const std::string& f : s.others) all = all && textures_->Arrived(f) != 0;
    if (!all) continue;
    const std::string path = s.path, unit = s.unit;
    drop();
    HitchLog::Scope note("model made ahead, a shot:", key);
    if (unit.empty()) Blueprint(path);
    else ShotByUnit(path, unit);
    ++shotsMade;
    return true;
  }
  return false;
}

// [ownskins] (models.h)
std::string ModelCache::OwnLab(const BuildPlan& plan) const {
  return plan.preview + (There(plan.preview + "textures/" + plan.file + "_lab_albedo.dds") ? "textures/" : "") + plan.file + "_lab_";
}

void ModelCache::NamedTextures(const LodSource& s, const std::string& lab, std::vector<std::string>* out) const {
  const std::pair<const std::string*, const char*> all[] = {{&s.albedo, "albedo.dds"}, {&s.normals, "normal.dds"}, {&s.specular, "spec.dds"}, {&s.secondary, nullptr}};
  for (const auto& [name, ours] : all)  // (the second one, its occlusion: never the blueprint's beside a remastered set)
    if (!name->empty() && (lab.empty() || (ours && !There(lab + ours)))) out->push_back(*name);
}

const Model* ModelCache::UnitTogether(const std::string& blueprintId) {  // [freshkinds]
  PrefetchNew({blueprintId});
  return Unit(blueprintId);
}

void ModelCache::PrefetchNew(std::vector<std::string> unitIds) {  // [remkinds]
  if (ModelCache* shown = Shown()) return shown->PrefetchNew(std::move(unitIds));  // [unitslive]
  std::erase_if(unitIds, [&](const std::string& id) { return UnitMade(id); });
  if (!unitIds.empty()) Prefetch(unitIds);
}

bool ModelCache::UnitMade(const std::string& unitId) {
  const std::string id = Lower(unitId);
  return Looks().count(id) ? models_.count("display:" + id) > 0 : models_.count(UnitBlueprintPath(id)) > 0;
}

// [hitches] (ReadAheadUpgrade: the kind's blueprint read on the textures' thread; AheadStep goes on from there)
void ModelCache::ReadAheadUpgrade(const std::string& unitId) {
  if (ModelCache* shown = Shown()) return shown->ReadAheadUpgrade(unitId);  // [unitslive]
  const std::string id = Lower(unitId);
  if (id.empty() || std::find(aheadSeen_.begin(), aheadSeen_.end(), id) != aheadSeen_.end()) return;
  aheadSeen_.push_back(id);
  Ahead a;
  a.of = id;
  a.path = UnitBlueprintPath(id);
  textures_->FetchLater({a.path});
  ahead_.push_back(std::move(a));
}

// [spikes] (MakeAhead: each kind straight to its files, stage 1)
void ModelCache::MakeAhead(const std::vector<std::string>& unitIds) {
  if (ModelCache* shown = Shown()) return shown->MakeAhead(unitIds);  // [unitslive]
  for (const std::string& unitId : unitIds) {
    const std::string id = Lower(unitId);
    if (id.empty() || UnitMade(id)) continue;
    bool asked = false;
    for (const Ahead& a : ahead_) asked = asked || a.to == id;
    if (asked) continue;
    Ahead a;
    a.to = id;
    AskFiles(&a);
    if (a.files.empty()) continue;  // (nothing to draw: no model to make)
    ahead_.push_back(std::move(a));
  }
}

// [spikes] A kind's files as its model's making will want them (Build): of UnitFiles' list those that are there, and a remastered
// kind's own wreck's (RemasteredWreck). Its textures are made ahead, and its meshes (MeshJob, the meshes' own thread).
void ModelCache::AskFiles(Ahead* a) {
  const std::string& id = a->to;
  std::vector<std::string> listed;
  if (!a->wreckOnly) listed = UnitFiles(id);
  const std::string preview = "/preview/" + id + "/";
  a->wreck = (a->wreckOnly || !listed.empty()) && !models_.count("wreck:" + id) && There(preview + id + "_wreck_lod0.scm");
  if (a->wreck) {
    for (int i = 0; i < 8 && There(preview + id + "_wreck_lod" + std::to_string(i) + ".scm"); ++i)
      listed.push_back(preview + id + "_wreck_lod" + std::to_string(i) + ".scm");
    for (const char* kind : {"albedo", "normal", "spec", "ao"})
      listed.push_back(preview + (There(preview + "textures/" + id + "_wreck_lab_albedo.dds") ? "textures/" : "") + id + "_wreck_lab_" + kind + ".dds");
  }
  std::vector<std::string> textures, others;
  for (std::string& f : listed) {
    const std::string n = moho::Vfs::Normalize(f);
    if (n.empty() || std::find(textures.begin(), textures.end(), n) != textures.end() || std::find(others.begin(), others.end(), n) != others.end()) continue;
    if (!There(n)) continue;
    (n.size() > 4 && n.compare(n.size() - 4, 4, ".dds") == 0 ? textures : others).push_back(n);
  }
  textures_->MakeAhead(textures);
  a->files = std::move(textures);
  a->files.insert(a->files.end(), others.begin(), others.end());  // (its meshes: made ahead below, not read here)
  a->stage = 1;
  if (a->files.empty()) return;
  // its meshes made ahead on the meshes' thread, as Build will make them: the kind's (from the simulation's looks where
  // they name it, else from its blueprint file), then its own wreck's (RemasteredWreck's sources)
  MeshJob job;
  job.what = id;
  job.base = id;
  job.hitShapes = hitShapes;
  auto look = Looks().find(id);
  if (look != Looks().end()) {
    job.sources = look->second.lods;
  } else {
    job.blueprint = UnitBlueprintPath(id);
    job.what = job.blueprint;  // (Build's `what` for a model from a blueprint file: its path)
    const size_t slash = job.what.rfind('/');
    job.base = job.what.substr(slash + 1);
    const size_t under = job.base.rfind('_');
    job.base = under == std::string::npos ? job.base.substr(0, job.base.rfind('.')) : job.base.substr(0, under);
  }
  if (!a->wreckOnly) {
    a->meshesOf = job.what;
    AskMeshes(std::move(job));
  }
  if (a->wreck) {
    MeshJob wreck;
    wreck.what = "wreck:" + id;
    wreck.base = id;
    wreck.stem = id + "_wreck";
    wreck.blueprint = UnitBlueprintPath(id);
    wreck.first = "/preview/" + id + "/" + id + "_wreck_lod0.scm";  // (as RemasteredWreck names it)
    AskMeshes(std::move(wreck));
  }
}

// [spikes] (AheadStep) an asked-for kind done with: what was made ahead for it and not taken let go of
void ModelCache::FinishAhead(size_t k) {
  DropMeshes(ahead_[k].meshesOf);
  if (ahead_[k].wreck) DropMeshes("wreck:" + ahead_[k].to);
  ahead_.erase(ahead_.begin() + static_cast<std::ptrdiff_t>(k));
}

// [spikes] The meshes made ahead (MeshJob): one thread of the cache's own works the jobs in the order asked; what it made is
// kept by each mesh's inputs (ScmKey) until Build takes it or the kind is done with (DropMeshes). It stays at most a quarter
// of a gigabyte of prepared buffers ahead of what is taken.
struct ModelCache::MeshesAhead {
  mutable std::mutex mutex;
  std::condition_variable wake;
  std::deque<MeshJob> queue;
  std::unordered_map<std::string, int> pending;  // (jobs queued or being worked on, by their `what`)
  std::unordered_set<std::string> dropped;       // (dropped while being worked on: let go of when done)
  struct Kept {
    std::string what;
    std::unique_ptr<ScmAhead> scm;
  };
  std::unordered_map<std::string, Kept> scms;  // (by ScmKey)
  std::unordered_map<std::string, std::pair<std::string, std::vector<ModelBone>>> bones;  // (by skeleton mesh: whose, its bones)
  std::unordered_map<std::string, std::vector<std::string>> textures;  // (a wreck's textures from its blueprint, those it has none of its own for, by `what`)
  // [sidefiles] the small files beside a remastered model Build reads (SideFilesOf), by path: whose, and the text (none:
  // not there); and a factory's finest mesh's own bones ([machinery]), by that mesh: whose, and the bones
  std::unordered_map<std::string, std::pair<std::string, std::optional<std::string>>> side;
  std::unordered_map<std::string, std::pair<std::string, std::vector<ModelBone>>> ownBones;
  size_t held = 0;  // (the bytes of the buffers prepared and not taken)
  static constexpr size_t kMostHeld = 256u << 20;
  bool stop = false;
  std::thread thread;
};

// [meshstream] (models.h) The finest levels asked for, made one after another on a thread of their own.
struct ModelCache::FineLoader {
  std::mutex mutex;
  std::condition_variable wake, made;
  std::deque<std::shared_ptr<FineMesh>> queue;
  std::vector<std::pair<std::shared_ptr<FineMesh>, std::unique_ptr<ScmAhead>>> done;
  int left = 0;  // (asked for and not in `done` yet)
  bool stop = false;
  std::thread thread;
};

bool ModelCache::FineMake(const FineMesh& f, ScmAhead* scm) const {
  std::optional<std::string> file, plates;
  {
    const std::shared_lock<std::shared_mutex> files(FilesLock());  // [landmaker]
    file = vfs_->ReadFile(f.mesh);
    if (!f.plates.empty()) plates = vfs_->ReadFile(f.plates);
  }
  if (!file) {
    scm->error = "file not found";
    return false;
  }
  // (as Build and MeshesWork make a remastered unit's finest level: nothing sways, and what does not touch the buffers left out)
  return LoadScm(device_, *file, f.bones, &scm->lod, nullptr, nullptr, &scm->error, nullptr, nullptr, 0, false, nullptr, scm, nullptr, false, f.mesh,
                 plates ? &*plates : nullptr);
}

void ModelCache::FineRun() {
  FineLoader& l = *fineLoader_;
  std::unique_lock<std::mutex> lock(l.mutex);
  for (;;) {
    l.wake.wait(lock, [&] { return l.stop || !l.queue.empty(); });
    if (l.stop) return;
    std::shared_ptr<FineMesh> f = std::move(l.queue.front());
    l.queue.pop_front();
    lock.unlock();
    auto scm = std::make_unique<ScmAhead>();
    scm->ok = FineMake(*f, scm.get());
    lock.lock();
    l.done.emplace_back(std::move(f), std::move(scm));
    --l.left;
    l.made.notify_all();
  }
}

// (into every model that shares it, the wrecks made of a unit's own model too: Wreck)
size_t ModelCache::FineSet(const FineMesh* f, gfx::Buffer vertices, gfx::Buffer indices) {
  size_t took = 0;
  auto set = [&](Model* m) {
    if (m && !m->lods.empty())
      if (ModelLod& lod = m->lods[0]; lod.fine.get() == f) lod.vertices = vertices, lod.indices = indices, ++took;
  };
  for (auto& kept : models_) set(kept.second.get());
  for (auto& kind : wrecks_)
    for (auto& kept : kind) set(kept.second.get());
  return took;
}

void ModelCache::FineStep(bool settle) {
  if (fine_.empty()) return;
  ++fineFrame_;
  std::vector<std::shared_ptr<FineMesh>> ask;
  for (size_t i = 0; i < fine_.size();) {
    FineMesh& f = *fine_[i];
    if (fine_[i].use_count() == 1) {  // (its models gone: Renew let go of its buffers with them)
      if (f.there) --fineThere, fineBytes -= std::min(fineBytes, f.bytes);
      else --fineAway;
      fine_[i] = std::move(fine_.back());
      fine_.pop_back();
      continue;
    }
    if (f.wanted.load(std::memory_order_relaxed)) {
      f.wanted.store(false, std::memory_order_relaxed);
      if (!f.there && !f.asked && fineFrame_ >= f.again) f.asked = true, ask.push_back(fine_[i]);
    }
    ++i;
  }
  if (!ask.empty()) {
    if (!fineLoader_) {
      fineLoader_ = std::make_unique<FineLoader>();
      fineLoader_->thread = std::thread([this] { FineRun(); });
    }
    std::lock_guard<std::mutex> lock(fineLoader_->mutex);
    fineLoader_->left += static_cast<int>(ask.size());
    for (auto& f : ask) fineLoader_->queue.push_back(std::move(f));
    fineLoader_->wake.notify_all();
  }
  if (fineLoader_) {
    std::vector<std::pair<std::shared_ptr<FineMesh>, std::unique_ptr<ScmAhead>>> done;
    {
      std::unique_lock<std::mutex> lock(fineLoader_->mutex);
      if (settle) fineLoader_->made.wait(lock, [&] { return fineLoader_->left == 0; });
      done.swap(fineLoader_->done);
    }
    for (auto& [f, scm] : done) {
      f->asked = false;
      gfx::Buffer vertices, indices;
      if (scm->ok) vertices = device_->FinishBuffer(std::move(scm->vertices)), indices = device_->FinishBuffer(std::move(scm->indices));
      if (!vertices || !indices) {  // (the next level goes on being drawn)
        if (vertices) device_->Destroy(vertices);
        if (indices) device_->Destroy(indices);
        if (!f->told) fprintf(stderr, "render: mesh %s: %s\n", f->mesh.c_str(), scm->ok ? "the device refused the mesh" : scm->error.c_str());
        f->told = true;
        f->again = fineFrame_ + 600;  // (tried again after some seconds: the card may have been out of room)
        continue;
      }
      if (!FineSet(f.get(), vertices, indices)) {  // (its models let go of while it was made: the list lets go of it next time)
        device_->Destroy(vertices), device_->Destroy(indices);
        continue;
      }
      f->there = true;
      f->bytes = scm->bytes;
      ++fineThere, --fineAway, fineBytes += f->bytes;
    }
  }
}

ModelCache::ModelCache(gfx::Device* device, const moho::Vfs* vfs, TextureCache* textures) : device_(device), vfs_(vfs), textures_(textures) {}

// [modelcheck] (models.h)
void ModelCache::WriteForCheck(FILE* out) const {
  std::vector<const std::pair<const std::string, std::unique_ptr<Model>>*> all;
  for (const auto& kept : models_) all.push_back(&kept);
  std::sort(all.begin(), all.end(), [](auto* a, auto* b) { return a->first < b->first; });
  auto v = [&](Vec3 p) { fprintf(out, " %a %a %a", p.x, p.y, p.z); };
  for (const auto* kept : all) {
    fflush(out);
    if (!kept->second) {
      fprintf(out, "model %s none\n", kept->first.c_str());
      continue;
    }
    const Model& m = *kept->second;
    fprintf(out, "model %s ok %d scrolls %d pace %a scale %a deck %a", kept->first.c_str(), m.ok, m.scrolls, m.treadPace, m.scale, m.deckHeight);
    v(m.boundsMin), v(m.boundsMax);
    fprintf(out, "\n  bones %zu:", m.bones.size());
    for (const ModelBone& b : m.bones) fprintf(out, " %s/%d %a %a %a %a %a %a %a", b.name.c_str(), b.parent, b.position.x, b.position.y, b.position.z, b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w);
    fprintf(out, "\n  machinery %d", m.machinery ? static_cast<int>(m.machinery->parts.size()) : -1);
    fprintf(out, "\n  lamps %zu:", m.lights.size());
    for (const ModelLight& l : m.lights) {
      fprintf(out, " [%d", l.bone), v(l.place), v(l.color), v(l.direction);
      fprintf(out, " %a %a %a %a %a %d %d]", l.radius, l.strength, l.blink, l.cone, l.glow, l.hull, l.head);
    }
    fprintf(out, "\n  prints %s %a %a %s %a %a %s %a %a", m.prints.tread.texture.c_str(), m.prints.tread.width, m.prints.tread.length, m.prints.tyre.texture.c_str(),
            m.prints.tyre.width, m.prints.tyre.length, m.prints.foot.texture.c_str(), m.prints.foot.width, m.prints.foot.length);
    fprintf(out, "\n  contrails");
    for (const std::string& c : m.contrailBones) fprintf(out, " %s", c.c_str());
    fprintf(out, "\n  levels %zu:", m.lods.size());
    for (const ModelLod& l : m.lods) fprintf(out, " [%u %u %d %a]", l.indexCount, l.vertexCount, l.scrolling, l.treadDepth);
    fprintf(out, "\n");
  }
  if (plainUnits_) fprintf(out, "the game's own units:\n"), plainUnits_->WriteForCheck(out);  // [unitslive]
}

ModelCache::~ModelCache() {
  if (fineLoader_) {  // [meshstream]
    {
      std::lock_guard<std::mutex> lock(fineLoader_->mutex);
      fineLoader_->stop = true;
    }
    fineLoader_->wake.notify_all();
    if (fineLoader_->thread.joinable()) fineLoader_->thread.join();
    fineLoader_.reset();
  }
  if (!meshesAhead_) return;
  {
    std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
    meshesAhead_->stop = true;
  }
  meshesAhead_->wake.notify_all();
  if (meshesAhead_->thread.joinable()) meshesAhead_->thread.join();
  meshesAhead_.reset();  // (what was prepared and not taken let go of, while the device is there)
}

void ModelCache::AskMeshes(MeshJob job) {
  if (!meshesAhead_) {
    meshesAhead_ = std::make_unique<MeshesAhead>();
    meshesAhead_->thread = std::thread([this] { MeshesRun(); });
  }
  {
    std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
    ++meshesAhead_->pending[job.what];
    meshesAhead_->dropped.erase(job.what);
    meshesAhead_->queue.push_back(std::move(job));
  }
  meshesAhead_->wake.notify_all();
}

bool ModelCache::MeshesPending(const std::string& what) const {
  if (!meshesAhead_) return false;
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  return meshesAhead_->pending.count(what) > 0;
}

std::unique_ptr<ScmAhead> ModelCache::TakeScm(const std::string& key) {
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  auto it = meshesAhead_->scms.find(key);
  if (it == meshesAhead_->scms.end()) return nullptr;
  std::unique_ptr<ScmAhead> scm = std::move(it->second.scm);
  meshesAhead_->scms.erase(it);
  meshesAhead_->held -= std::min(meshesAhead_->held, scm->bytes);
  meshesAhead_->wake.notify_all();
  return scm;
}

bool ModelCache::TakeBones(const std::string& skeletonMesh, std::vector<ModelBone>* out) {
  if (skeletonMesh.empty()) return false;
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  auto it = meshesAhead_->bones.find(skeletonMesh);
  if (it == meshesAhead_->bones.end()) return false;
  *out = std::move(it->second.second);
  meshesAhead_->bones.erase(it);
  return true;
}

// [sidefiles] (models.h)
std::vector<std::string> ModelCache::SideFilesOf(const BuildPlan& plan, const std::string& base, const std::string& stem) {
  std::vector<std::string> out;
  if (!stem.empty()) return out;  // (a wreck: none of these)
  if (plan.previewed) {
    for (const char* end : {"_machinery.json", "_treads.bp", "_contrails.bp", "_prints.bp", "_plasma.bp"}) out.push_back(plan.preview + plan.file + end);
    out.push_back(plan.preview + plan.own + "_lights.bp");
  } else {
    out.push_back("/mods/labvisuals/textures/" + base + "/" + base + "_lights.bp");
  }
  return out;
}

std::optional<std::string> ModelCache::SideFile(const std::string& path) {
  if (meshesAhead_) {
    std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
    auto it = meshesAhead_->side.find(path);
    if (it != meshesAhead_->side.end()) {
      std::optional<std::string> text = std::move(it->second.second);
      meshesAhead_->side.erase(it);
      return text;
    }
  }
  return There(path) ? vfs_->ReadFile(path) : std::nullopt;
}

bool ModelCache::TakeOwnBones(const std::string& finest, std::vector<ModelBone>* out) {
  if (!meshesAhead_ || finest.empty()) return false;
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  auto it = meshesAhead_->ownBones.find(finest);
  if (it == meshesAhead_->ownBones.end()) return false;
  *out = std::move(it->second.second);
  meshesAhead_->ownBones.erase(it);
  return true;
}

std::vector<std::string> ModelCache::MeshesTextures(const std::string& what) {
  std::vector<std::string> out;
  if (!meshesAhead_) return out;
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  auto it = meshesAhead_->textures.find(what);
  if (it == meshesAhead_->textures.end()) return out;
  out = std::move(it->second);
  meshesAhead_->textures.erase(it);
  return out;
}

void ModelCache::DropMeshes(const std::string& what) {
  if (!meshesAhead_ || what.empty()) return;
  std::vector<std::unique_ptr<ScmAhead>> gone;  // (let go of outside the lock: declared first, destroyed last)
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  MeshesAhead& h = *meshesAhead_;
  for (auto it = h.queue.begin(); it != h.queue.end();) {
    if (it->what != what) {
      ++it;
      continue;
    }
    if (--h.pending[what] <= 0) h.pending.erase(what);
    it = h.queue.erase(it);
  }
  if (h.pending.count(what)) h.dropped.insert(what);  // (being worked on)
  for (auto it = h.scms.begin(); it != h.scms.end();) {
    if (it->second.what != what) {
      ++it;
      continue;
    }
    h.held -= std::min(h.held, it->second.scm->bytes);
    gone.push_back(std::move(it->second.scm));
    it = h.scms.erase(it);
  }
  for (auto it = h.bones.begin(); it != h.bones.end();) it = it->second.first == what ? h.bones.erase(it) : std::next(it);
  for (auto it = h.side.begin(); it != h.side.end();) it = it->second.first == what ? h.side.erase(it) : std::next(it);  // [sidefiles]
  for (auto it = h.ownBones.begin(); it != h.ownBones.end();) it = it->second.first == what ? h.ownBones.erase(it) : std::next(it);
  h.textures.erase(what);
  h.wake.notify_all();
}

void ModelCache::MeshesRun() {
  MeshesAhead& h = *meshesAhead_;
  std::unique_lock<std::mutex> lock(h.mutex);
  for (;;) {
    h.wake.wait(lock, [&] { return h.stop || (!h.queue.empty() && h.held < MeshesAhead::kMostHeld); });
    if (h.stop) return;
    MeshJob job = std::move(h.queue.front());
    h.queue.pop_front();
    lock.unlock();
    MeshesWork(job);
    lock.lock();
    if (--h.pending[job.what] <= 0) h.pending.erase(job.what);
  }
}

// (on the meshes' thread: Build's reading and LoadScm calls for one model, with the inputs Build will give them)
void ModelCache::MeshesWork(const MeshJob& job) {
  HitchLog::Scope note("meshes made ahead,", job.what);  // [hitches] (on the meshes' thread: no frame waits for it)
  auto read = [&](const std::string& path) -> std::optional<std::string> {
    const std::string key = moho::Vfs::Normalize(path);
    if (key.empty()) return std::nullopt;
    return vfs_->ReadFile(key);
  };
  std::vector<LodSource> sources = job.sources;
  std::vector<std::string> wreckTextures;
  if (!job.blueprint.empty()) {
    float scale = 1;
    std::string error;
    const bool listed = ReadSources(job.blueprint, &sources, &scale, &error);
    if (!job.first.empty()) {  // (a remastered wreck: RemasteredWreck's sources)
      if (!listed || sources.empty()) sources.assign(1, LodSource{});
      sources[0].mesh = job.first;
      // (the textures its blueprint names that the wreck has none of its own for: made ahead too)
      std::string lab = "/preview/" + job.base + "/textures/" + job.stem + "_lab_";
      if (!There(lab + "albedo.dds")) lab = "/preview/" + job.base + "/" + job.stem + "_lab_";
      if (!There(lab + "albedo.dds")) lab.clear();
      for (const LodSource& s : sources) NamedTextures(s, lab, &wreckTextures);
      std::erase_if(wreckTextures, [&](const std::string& f) { return !There(f); });
    } else if (!listed) {
      sources.clear();
    }
  }
  std::vector<std::pair<std::string, std::unique_ptr<ScmAhead>>> made;
  std::vector<ModelBone> bones;
  BuildPlan plan = PlanBuild(job.base, std::move(sources), false, job.stem);
  std::optional<std::string> skeletonFile = plan.skeletonMesh.empty() ? std::nullopt : read(plan.skeletonMesh);
  if (skeletonFile) ReadScmBones(*skeletonFile, &bones);
  std::vector<ModelBone> own;  // [sidefiles]
  bool ownRead = false;
  if (plan.previewed && job.stem.empty() && !bones.empty() && !plan.sources.empty() &&  // [machinery]
      There(plan.preview + plan.file + "_machinery.json"))
    if (std::optional<std::string> finest = read(plan.sources[0].mesh)) {
      ReadScmBones(*finest, &own);
      ownRead = true;
      AppendOwnBonesFrom(own, &bones);
    }
  // [sidefiles] the small files beside it Build reads, read here: no frame waits for the disk for them
  std::vector<std::pair<std::string, std::optional<std::string>>> side;
  for (const std::string& path : SideFilesOf(plan, job.base, job.stem)) side.emplace_back(path, There(path) ? vfs_->ReadFile(path) : std::nullopt);
  const bool unit = job.stem.empty() && (job.what.find('/') == std::string::npos ||
                                         (job.what.size() > 8 && job.what.compare(job.what.size() - 8, 8, "_unit.bp") == 0));
  bool firstSways = false, shaped = false;
  for (size_t i = 0; i < plan.sources.size(); ++i) {
    const LodSource& s = plan.sources[i];
    int stream = 0;
    const std::string kind = DrawnKind(Lower(s.shader), &stream);
    const bool ownSway = kind.compare(0, 10, "undulating") == 0 || kind == "labpbralpha";
    if (i == 0) firstSways = ownSway;
    const bool sways = ownSway || (i > 0 && firstSways) || IsTreeGroup(job.what);  // ([treeground] dead ones too)
    const bool first = i == 0;
    const bool shape = job.hitShapes && unit && !shaped;
    const int64_t most = i + 1 == plan.sources.size() ? INT64_MAX : kHitShapeTriangles;
    const bool spots = unit && first;
    auto scm = std::make_unique<ScmAhead>();
    scm->noBuffers = LaterFine(fineLater && plan.previewed && first && (unit || !job.stem.empty()) && !sways && !bones.empty(), plan.sources.size());  // [meshstream]
    std::optional<std::string> file = s.mesh == plan.skeletonMesh ? skeletonFile : read(s.mesh);
    if (!file) {
      scm->missing = true;
    } else {
      const std::string platesPath = plan.previewed && unit && first ? PlatesFile(s.mesh) : std::string();  // [serabuild]
      const std::optional<std::string> plates = !platesPath.empty() && There(platesPath) ? read(platesPath) : std::nullopt;
      scm->ok = LoadScm(device_, *file, bones, &scm->lod, first ? &scm->boundsMin : nullptr, first ? &scm->boundsMax : nullptr, &scm->error,
                        first ? &scm->boneBoxes : nullptr, shape ? &scm->hitShape : nullptr, most, sways, spots ? &scm->paintSpots : nullptr,
                        scm.get(), first && unit ? &scm->deckHeight : nullptr,
                        s.mesh.compare(0, 9, "/preview/") != 0, s.mesh, plates ? &*plates : nullptr);  // ([restinverse] not a remastered mesh)
    }
    if (scm->ok && shape && scm->hitShape) shaped = true;
    const bool stop = i == 0 && !scm->ok;  // (Build makes nothing more of a model whose finest level failed)
    made.emplace_back(ScmKey(s.mesh, bones, first, shape, most, sways, spots), std::move(scm));
    if (stop) break;
  }
  std::vector<std::unique_ptr<ScmAhead>> gone;  // (dropped meanwhile: let go of outside the lock, destroyed after it)
  std::lock_guard<std::mutex> lock(meshesAhead_->mutex);
  MeshesAhead& h = *meshesAhead_;
  if (h.dropped.count(job.what)) {
    for (auto& m : made) gone.push_back(std::move(m.second));
    if (h.pending[job.what] <= 1) h.dropped.erase(job.what);
    return;
  }
  for (auto& m : made) {
    if (h.scms.count(m.first)) continue;  // (another kind's job made the same already: the first is kept)
    h.held += m.second->bytes;
    h.scms.emplace(m.first, MeshesAhead::Kept{job.what, std::move(m.second)});
  }
  if (skeletonFile && !plan.skeletonMesh.empty() && !h.bones.count(plan.skeletonMesh))
    h.bones.emplace(plan.skeletonMesh, std::make_pair(job.what, std::move(bones)));
  for (auto& [path, text] : side)  // [sidefiles]
    if (!h.side.count(path)) h.side.emplace(path, std::make_pair(job.what, std::move(text)));
  if (ownRead && !h.ownBones.count(plan.sources[0].mesh)) h.ownBones.emplace(plan.sources[0].mesh, std::make_pair(job.what, std::move(own)));
  if (!wreckTextures.empty()) h.textures[job.what] = std::move(wreckTextures);
}

// [setonsv123] (models.h)
void ModelCache::AstraMeshes(std::vector<LodSource>* sources) const {
  static const std::string kPlaces[2] = {"/maps/setons_r/env/props/stream_", "/maps/setons_r_old/env/props/stream_"};  // [setonsold]
  static const char* const kNames[4] = {"spring_water", "trib_water", "fall_water", "fall_foam"};
  auto hers = [](const std::string& name) { return std::string(kRemasteredMaps) + "/SETONS_R/astra/env/props/stream_" + name; };
  bool all = false, asked = false;
  for (LodSource& s : *sources) {
    const std::string low = moho::Vfs::Normalize(s.mesh);
    const std::string& place = kPlaces[low.starts_with(kPlaces[1]) ? 1 : 0];
    if (!low.starts_with(place)) continue;
    const std::string name = low.substr(place.size());
    bool listed = false;
    for (const char* n : kNames)
      for (int l = 0; l < 4; ++l) listed = listed || name == std::string(n) + "_lod" + std::to_string(l) + ".scm";
    if (!listed) continue;
    if (!asked) {  // (her set whole, or none of it)
      asked = true;
      all = astraSetons && astraSetons->on();
      for (const char* n : kNames)
        for (int l = 0; all && l < 4; ++l) all = There(hers(std::string(n) + "_lod" + std::to_string(l) + ".scm"));
    }
    if (all) s.mesh = hers(name);
  }
}

// [spikes] Build's choice of files (its old own code, unchanged): the skeleton is that of the mesh the blueprint names, which
// is what the simulation poses; the remaster is looked for under the blueprint's own name first, then under the name of
// the mesh it draws (several projectiles draw one projectile's mesh by their MeshName - the cruise missiles Cruise01's -
// and take its remaster, at their own scale; visuals section 23); a remastered model brings as many levels as it has files
// (<file>_lod0.scm, _lod1, ...), whatever the blueprint lists.
ModelCache::BuildPlan ModelCache::PlanBuild(const std::string& base, std::vector<LodSource> sources, bool original, const std::string& stem) const {
  AstraMeshes(&sources);  // [setonsv123] (before anything reads them: its skeleton, its levels, Build's stream meshes)
  BuildPlan p;
  p.skeletonMesh = sources.empty() ? std::string() : sources[0].mesh;
  p.own = base;
  // ([byunit] a unit's own version of a shell, base "<id>/by_unit/<unit>", is its folder's or none: ShotByUnit asks only then)
  if (!original && base.find('/') == std::string::npos && !There("/preview/" + base + "/" + base + "_lod0.scm") &&
      !p.skeletonMesh.empty()) {
    std::string mesh = Lower(p.skeletonMesh.substr(p.skeletonMesh.rfind('/') + 1));
    const size_t lod = mesh.rfind("_lod0.scm");
    mesh = lod != std::string::npos ? mesh.substr(0, lod) : mesh.substr(0, mesh.rfind('.'));
    if (!mesh.empty() && mesh != base && There("/preview/" + mesh + "/" + mesh + "_lod0.scm")) p.own = mesh;
  }
  p.preview = "/preview/" + p.own + "/";
  p.file = stem.empty() ? p.own : stem;  // (the files' own name in the folder: a wreck's is "<id>_wreck")
  p.previewed = !original && There(p.preview + p.file + "_lod0.scm");
  if (p.previewed) {
    size_t count = 1;
    while (count < 8 && There(p.preview + p.file + "_lod" + std::to_string(count) + ".scm")) ++count;
    sources.resize(count, sources.empty() ? LodSource{} : sources.back());
    for (size_t i = 0; i < count; ++i) sources[i].mesh = p.preview + p.file + "_lod" + std::to_string(i) + ".scm";
  }
  p.sources = std::move(sources);
  return p;
}

bool ModelCache::AheadStep() {  // [unitslive] (both sets': the one not shown is being made for the switch)
  const bool other = plainUnits_ && plainUnits_->AheadOwn();
  const bool was = plainOn_;
  plainOn_ = false;  // (this one's own are made by this one)
  const bool own = AheadOwn();
  plainOn_ = was;
  return own || other;
}

bool ModelCache::AheadOwn() {
  auto dds = [](const std::string& f) { return f.size() > 4 && f.compare(f.size() - 4, 4, ".dds") == 0; };
  for (size_t k = 0; k < ahead_.size();) {
    Ahead& a = ahead_[k];
    bool drop = false;
    if (a.stage == 0) {  // its blueprint: what it upgrades to
      const int arrived = textures_->Arrived(a.path);
      if (arrived == 0) {
        ++k;
        continue;
      }
      // (2: another has taken the bytes read ahead - movement dust, deep tracks and the surf read unit blueprints too -
      // so it is read again here, a small file)
      std::optional<std::string> text = arrived > 0 ? textures_->ReadFile(a.path) : std::nullopt;
      BpValue bp;
      if (text && ReadBlueprintFile(*text, &bp)) a.to = Lower(bp["General"]["UpgradesTo"].StringOr(std::string()));
      if (shotsAhead)  // [shotahead]
        for (const BpValue& w : bp["Weapon"].items) AskShot(w["ProjectileId"].StringOr(std::string()), a.of);
      bool known = a.to.empty() || UnitMade(a.to);
      for (size_t j = 0; j < ahead_.size() && !known; ++j) known = j != k && ahead_[j].to == a.to;
      if (!known) {
        AskFiles(&a);  // [spikes] (its textures made ahead off the frames' thread, the rest read ahead)
        known = a.files.empty();
      }
      drop = known;
      if (HitchLog::on) HitchLog::Add("read ahead: " + a.of + (a.to.empty() ? std::string(" upgrades to nothing") : " upgrades to " + a.to + (drop ? std::string(" (made or asked for already)") : ", " + std::to_string(a.files.size()) + " files asked for")), 0);
    }
    // (its first use came first: made as it was wanted; one with a wreck of its own goes on for that)
    if (!drop && a.stage >= 1 && a.stage <= 3 && !a.wreck && UnitMade(a.to)) drop = true;
    if (!drop && a.stage == 1) {  // [spikes] its textures made and its meshes prepared (off the frames' thread)
      const std::string wreck = "wreck:" + a.to;
      bool all = !MeshesPending(a.meshesOf) && !(a.wreck && MeshesPending(wreck));
      if (all && a.wreck && !a.wreckAsked) {  // (the textures its wreck's blueprint names, found by the meshes' thread)
        a.wreckAsked = true;
        a.wreckFiles = MeshesTextures(wreck);
        textures_->MakeAhead(a.wreckFiles);
      }
      for (const std::string& f : a.files) all = all && (!dds(f) || !textures_->Ahead(f));
      for (const std::string& f : a.wreckFiles) all = all && !textures_->Ahead(f);
      if (!all) {
        ++k;
        continue;
      }
      a.stage = 3;
    }
    if (!drop && a.stage == 3) {  // the model itself, as its first use would make it
      bool made = false;
      if (!UnitMade(a.to)) {
        HitchLog::Scope note("model made ahead,", a.of.empty() ? a.to : a.to + " (the next tier of " + a.of + ")");
        makingAhead_ = true;  // (its own next tier is asked about when it appears in the game, not now)
        Unit(a.to);
        makingAhead_ = false;
        ++madeAhead;
        made = true;
      }
      if (a.wreck) {
        a.stage = 4;  // (its wreck at the next step)
        if (made) return true;
      } else {
        FinishAhead(k);
        if (made) return true;
        continue;
      }
    }
    if (!drop && a.stage == 4) {  // [spikes] a remastered kind's own wreck, as the first of them to die would make it
      const bool made = !models_.count("wreck:" + a.to);
      if (made) {
        HitchLog::Scope note("model made ahead, the wreck of", a.to);
        RemasteredWreck(a.to);
      }
      FinishAhead(k);
      if (made) return true;
      continue;
    }
    if (drop) {
      FinishAhead(k);
      continue;
    }
    ++k;
  }
  if (!kinds_.empty() && KindStep()) return true;  // [edgelive]
  if (wrecksAhead && ahead_.empty() && !wreckLater_.empty()) {  // [wreckahead] (one at a time, after all else)
    Ahead a;
    a.to = std::move(wreckLater_.back());
    wreckLater_.pop_back();
    a.wreckOnly = true;
    if (UnitMade(a.to)) AskFiles(&a);
    if (a.wreck && !a.files.empty()) ahead_.push_back(std::move(a));
  }
  return shotsAhead && !shots_.empty() && ShotStep();  // [shotahead] (after the units' own; those asked for wait while there is no room)
}

void ModelCache::KindFiles(const std::string& path, std::vector<std::string>* files) {
  std::vector<LodSource> sources;
  std::string base = path.substr(path.rfind('/') + 1);
  const size_t under = base.rfind('_');
  base = under == std::string::npos ? base.substr(0, base.rfind('.')) : base.substr(0, under);
  auto listed = Looks().find(path);
  if (listed != Looks().end()) {
    sources = listed->second.lods;
  } else {
    float scale = 1;
    std::string error;
    if (!ReadSources(DrawnOnly(path), &sources, &scale, &error)) return;  // [mapprops]
    // (the lab's LabVisuals textures for the finest level, as Build looks for them)
    for (const char* kind : {"albedo", "normal", "spec", "ao"})
      files->push_back("/mods/labvisuals/textures/" + base + "/" + base + "_lab_" + kind + ".dds");
  }
  AstraMeshes(&sources);  // [setonsv123] (the meshes Build will read)
  for (const LodSource& s : sources)
    for (const std::string* f : {&s.mesh, &s.albedo, &s.normals, &s.specular, &s.secondary})
      if (!f->empty()) files->push_back(*f);
}

void ModelCache::PrefetchBlueprints(const std::vector<std::string>& blueprintPaths) {
  std::vector<std::string> files;
  for (const std::string& given : blueprintPaths) {
    const std::string path = moho::Vfs::Normalize(given);
    if (!models_.count(path)) KindFiles(path, &files);
  }
  textures_->Fetch(files);
}

void ModelCache::AskKinds(const std::vector<std::string>& blueprintPaths) {
  for (const std::string& given : blueprintPaths) {
    const std::string path = moho::Vfs::Normalize(given);
    if (!models_.count(path)) kinds_.push_back({path, std::string(), {}, {}});
  }
}

bool ModelCache::KindStep() {
  for (size_t k = 0; k < kinds_.size(); ++k) {
    ShotAhead& s = kinds_[k];
    const std::string path = s.path;
    auto drop = [&] { kinds_.erase(kinds_.begin() + static_cast<std::ptrdiff_t>(k)); };
    if (models_.count(path)) {  // (made for something else meanwhile)
      drop();
      return true;
    }
    if (!s.asked) {
      std::vector<std::string> files;
      KindFiles(path, &files);
      for (const std::string& f : files) {
        const std::string n = moho::Vfs::Normalize(f);
        std::vector<std::string>& to = n.size() > 4 && n.compare(n.size() - 4, 4, ".dds") == 0 ? s.textures : s.others;
        if (n.empty() || std::find(to.begin(), to.end(), n) != to.end() || !vfs_->Exists(n)) continue;
        to.push_back(n);
      }
      textures_->MakeAhead(s.textures);
      textures_->FetchLater(s.others);
      s.asked = true;
      return true;
    }
    bool all = true;
    for (const std::string& f : s.textures) all = all && !textures_->Ahead(f);
    for (const std::string& f : s.others) all = all && textures_->Arrived(f) != 0;
    if (!all) continue;
    drop();
    HitchLog::Scope note("model made ahead, a kind of scenery:", path);
    Blueprint(path);
    return true;
  }
  return false;
}

// A list of lights (docs/render-unit-lights.md) put on a model. `mesh`: its finest remastered mesh ("": none), for [lightbones].
// `bones`: the bone each light's entry names.
bool ModelCache::ReadLights(Model* m, const std::string& text, const std::string& file, const std::string& mesh, std::vector<std::string>* bones) {
  BpValue list;
  if (!ReadBlueprintFile(text, &list)) {
    fprintf(stderr, "render: %s: the list of lights cannot be read\n", file.c_str());
    return false;
  }
  // [lightbones] (visuals, 2026-11-07: the Jericho's lamps on its new barrels) a lamp on a bone the remastered mesh has but
  // the game's skeleton does not (a mount the remaster added): it rides the nearest of that bone's parents the skeleton
  // has, where the lamp is; the mesh's own bones read once, when such a lamp is found
  std::vector<ModelBone> ownBones;
  bool ownRead = false;
  for (const BpValue& entry : list.items) {
    if (m->lights.size() >= 16) break;
    auto three = [&](const char* name, Vec3 fallback) {
      const BpValue& v = entry[name];
      if (v.items.size() < 3) return fallback;
      return Vec3{static_cast<float>(v.Item(0).NumberOr(0)), static_cast<float>(v.Item(1).NumberOr(0)), static_cast<float>(v.Item(2).NumberOr(0))};
    };
    ModelLight light;
    const Vec3 at = three("Position", {0, 0, 0});  // in the mesh's own coordinates, at rest
    light.place = at;
    const std::string bone = Lower(entry["Bone"].StringOr(std::string()));
    for (size_t b = 0; !bone.empty() && b < m->bones.size(); ++b)
      if (Lower(m->bones[b].name) == bone) {
        light.bone = static_cast<int>(b);
        light.place = Rotate(Conjugate(m->bones[b].rotation), at - m->bones[b].position);
        break;
      }
    if (!bone.empty() && light.bone < 0 && !mesh.empty()) {  // ([lightbones])
      if (!ownRead) {
        ownRead = true;
        if (std::optional<std::string> finest = textures_->ReadFile(mesh)) ReadScmBones(*finest, &ownBones);
      }
      int own = -1;
      for (size_t o = 0; o < ownBones.size(); ++o)
        if (Lower(ownBones[o].name) == bone) {
          own = static_cast<int>(o);
          break;
        }
      for (int up = own >= 0 ? ownBones[own].parent : -1, guard = 0; up >= 0 && light.bone < 0 && guard < 256; up = ownBones[up].parent, ++guard) {
        const std::string name = Lower(ownBones[up].name);
        for (size_t b = 0; b < m->bones.size(); ++b)
          if (Lower(m->bones[b].name) == name) {
            light.bone = static_cast<int>(b);
            light.place = Rotate(Conjugate(m->bones[b].rotation), at - m->bones[b].position);
            break;
          }
      }
    }
    if (!bone.empty() && light.bone < 0) fprintf(stderr, "render: %s: no bone named %s (the light rides on the unit itself)\n", file.c_str(), bone.c_str());
    light.color = three("Color", {1, 1, 1});
    light.radius = static_cast<float>(entry["Radius"].NumberOr(1.5));
    // ([unit lamps] lampScale: the viewer's --lamp-scale, to try a unit's lamps' strengths before they are written; 1)
    light.strength = static_cast<float>(entry["Strength"].NumberOr(1)) * lampScale;
    light.blink = static_cast<float>(entry["Blink"].NumberOr(0));
    // a beam: Direction is the lamp's facing in the mesh's coordinates at rest, and turns with the bone
    const Vec3 facing = three("Direction", {0, 0, 0});
    light.cone = static_cast<float>(entry["Cone"].NumberOr(0));
    if (Length(facing) < 0.01f || light.cone >= 179) light.cone = 0;
    light.direction = light.bone >= 0 ? Rotate(Conjugate(m->bones[static_cast<size_t>(light.bone)].rotation), facing) : facing;
    light.glow = static_cast<float>(entry["Glow"].NumberOr(0.15));
    light.hull = Lower(entry["Kind"].StringOr(std::string())) == "hull";
    light.head = Lower(entry["Kind"].StringOr(std::string())) == "head";  // [headcolour]
    m->lights.push_back(light);
    bones->push_back(entry["Bone"].StringOr(std::string()));
  }
  return true;
}

std::vector<const ModelLod*> ModelCache::SetPropLooks(const PropLooks& looks) {
  std::vector<const ModelLod*> changed;
  if (looks == propLooks_) return changed;
  propLooks_ = looks;
  for (auto& [key, m] : models_) {
    const size_t from = key.find('/');  // ("display:/env/...")
    if (!m || from == std::string::npos || (key.find("_prop.bp") == std::string::npos && key.find("_mesh.bp") == std::string::npos)) continue;
    float look[4], also[4];
    const PropLook its = looks.Of(std::string_view(key).substr(from));
    its.Shader(look);
    its.AlsoShader(also);
    for (ModelLod& lod : m->lods) std::copy(also, also + 4, lod.propAlso);
    for (ModelLod& lod : m->lods)
      if (!std::equal(look, look + 4, lod.propLook)) {
        std::copy(look, look + 4, lod.propLook);
        changed.push_back(&lod);
      }
  }
  return changed;
}

void ModelCache::SetUnitLook(const std::string& blueprintId, const UnitLook& look) {
  Model* m = const_cast<Model*>(Unit(blueprintId));
  if (!m || !m->ok) return;
  std::shared_ptr<const UnitLookDraw> draw;
  if (look.Any()) {
    const auto made = std::make_shared<UnitLookDraw>(look, m->boundsMin * m->scale, m->boundsMax * m->scale);
    const PartMap& map = PartMapOf(blueprintId);
    made->parts = map.map, made->wear = map.wear;
    std::vector<UnitMaterial> slices;
    std::string names;
    for (const auto& [part, p] : look.parts)
      for (const UnitMaterial& u : UnitMaterials())
        if (u.name == p.material && std::none_of(slices.begin(), slices.end(), [&](const UnitMaterial& s) { return s.name == u.name; })) slices.push_back(u), names += u.name + "\n";
    if (!slices.empty()) {
      const auto [set, fresh] = materialSets_.try_emplace(names);
      if (fresh) {
        std::vector<std::string> files[3];
        for (const UnitMaterial& s : slices)
          for (int k = 0; k < 3; ++k) files[k].push_back(s.files + (k == 0 ? "albedo.dds" : k == 1 ? "normal.dds" : "arh.dds"));
        if (slices.size() == 1)  // (a set of one is no set of layers: the same one twice)
          for (auto& f : files) f.push_back(f[0]);
        gfx::Texture* to[3] = {&set->second.albedo, &set->second.normal, &set->second.arh};
        for (int k = 0; k < 3; ++k) {
          std::vector<bool> present;
          *to[k] = textures_->Layers(files[k], &present);
          for (size_t i = 0; i < present.size(); ++i)
            if (!present[i]) fprintf(stderr, "render: a unit's material: %s cannot be read with the others\n", files[k][i].c_str());
        }
      }
      made->albedo = set->second.albedo, made->normal = set->second.normal, made->arh = set->second.arh;
      if (!made->albedo || !made->normal || !made->arh) slices.clear();
    }
    made->SetParts(look, map.parts, slices);
    draw = made;
    while (materialSets_.size() > 4) {  // (the pictures of a set are large; the one just asked for stays)
      auto old = materialSets_.begin();
      if (old->first == names) ++old;
      bool worn = false;
      for (const auto& [key, model] : models_)
        for (const ModelLod& lod : model ? model->lods : std::vector<ModelLod>())
          if (lod.unitLook && lod.unitLook->albedo.id == old->second.albedo.id) worn = true;
      if (worn) break;
      for (gfx::Texture t : {old->second.albedo, old->second.normal, old->second.arh})
        if (t) device_->Destroy(t);
      materialSets_.erase(old);
    }
  }
  for (ModelLod& lod : m->lods) lod.unitLook = draw;
}

void ModelCache::SetSkin(const std::string& blueprintId, const gfx::Texture (&from)[3], const gfx::Texture (&to)[3]) {
  Model* m = const_cast<Model*>(Unit(blueprintId));
  if (!m || !m->ok) return;
  for (ModelLod& lod : m->lods) {
    gfx::Texture* worn[3] = {&lod.albedo, &lod.normals, &lod.specular};
    for (int k = 0; k < 3; ++k)
      if (from[k] && to[k] && worn[k]->id == from[k].id) *worn[k] = to[k];
  }
}

std::vector<UnitPart> ModelCache::UnitParts(const std::string& blueprintId) { return PartMapOf(blueprintId).parts; }

const ModelCache::PartMap& ModelCache::PartMapOf(const std::string& blueprintId) {
  const auto [at, fresh] = partMaps_.try_emplace(blueprintId);
  if (!fresh) return at->second;
  const std::string base = std::string(kUnitLibrary) + "/units/" + blueprintId + "/" + blueprintId + "_";
  const auto json = textures_->ReadFile(base + "parts.json"), parts = textures_->ReadFile(base + "parts.png"), wear = textures_->ReadFile(base + "wear.png");
  if (!json || !parts || !wear) return at->second;
  JsonValue v;
  std::string why;
  int w = 0, h = 0, ww = 0, wh = 0;
  std::vector<uint8_t> map, rgb;
  if (!ReadJson(*json, &v, &why) || !ReadPng8(*parts, 1, &w, &h, &map, &why) || !ReadPng8(*wear, 3, &ww, &wh, &rgb, &why)) {
    fprintf(stderr, "render: the part map of %s cannot be read: %s\n", blueprintId.c_str(), why.c_str());
    return at->second;
  }
  for (const JsonValue& p : v["parts"].items) {
    UnitPart part;
    part.id = static_cast<int>(p["id"].NumberOr(0));
    part.name = p["name"].StringOr("");
    part.share = static_cast<float>(p["share"].NumberOr(0));
    for (size_t i = 0; i < 3 && i < p["colour"].items.size(); ++i) part.color[i] = static_cast<float>(p["colour"].items[i].number);
    if (part.id > 0 && part.id < UnitLookDraw::kParts && !part.name.empty()) at->second.parts.push_back(part);
  }
  gfx::TextureDesc d;
  d.width = w, d.height = h;
  d.format = gfx::Format::R8;
  d.data = map.data(), d.dataSize = map.size();
  at->second.map = device_->CreateTexture(d);
  std::vector<uint8_t> rgba;  // (with its smaller sizes)
  std::vector<uint8_t> level(static_cast<size_t>(ww) * static_cast<size_t>(wh) * 4, 255);
  for (size_t i = 0; i < level.size() / 4; ++i)
    for (size_t c = 0; c < 3; ++c) level[i * 4 + c] = rgb[i * 3 + c];
  int lw = ww, lh = wh, levels = 0;
  for (;; ++levels) {
    rgba.insert(rgba.end(), level.begin(), level.end());
    if (lw < 2 || lh < 2) break;
    const int nw = lw / 2, nh = lh / 2;
    std::vector<uint8_t> next(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
    for (int y = 0; y < nh; ++y)
      for (int x = 0; x < nw; ++x)
        for (int c = 0; c < 4; ++c) {
          auto of = [&](int i, int j) { return static_cast<int>(level[(static_cast<size_t>(j) * static_cast<size_t>(lw) + static_cast<size_t>(i)) * 4 + static_cast<size_t>(c)]); };
          next[(static_cast<size_t>(y) * static_cast<size_t>(nw) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] =
              static_cast<uint8_t>((of(x * 2, y * 2) + of(x * 2 + 1, y * 2) + of(x * 2, y * 2 + 1) + of(x * 2 + 1, y * 2 + 1) + 2) / 4);
        }
    level.swap(next);
    lw = nw, lh = nh;
  }
  gfx::TextureDesc e;
  e.width = ww, e.height = wh;
  e.mips = levels + 1;
  e.format = gfx::Format::RGBA8;
  e.data = rgba.data(), e.dataSize = rgba.size();
  at->second.wear = device_->CreateTexture(e);
  return at->second;
}

const std::vector<UnitMaterial>& ModelCache::UnitMaterials() {
  if (unitMaterialsRead_) return unitMaterials_;
  unitMaterialsRead_ = true;
  std::string why;
  JsonValue v;
  const std::string ours = std::string(kUnitLibrary) + "/materials/";
  if (const auto json = textures_->ReadFile(ours + "materials.json")) {
    if (!ReadJson(*json, &v, &why)) fprintf(stderr, "render: the units' materials cannot be read: %s\n", why.c_str());
    for (const auto& [name, m] : v.members)
      if (textures_->Exists(ours + name + "_albedo.dds")) unitMaterials_.push_back({name, m["what"].StringOr(""), ours + name + "_", static_cast<float>(m["size"].NumberOr(1))});
  }
  return unitMaterials_;
}

bool ModelCache::ReloadLights(const std::string& blueprintId, const std::string* text, std::string* why) {
  const Model* made = Unit(blueprintId);
  const auto from = lightsFrom_.find(made);
  if (!made->ok || from == lightsFrom_.end()) return *why = "that unit's model cannot have lights", false;
  std::optional<std::string> own;
  if (!text) {
    own = There(from->second.file) ? vfs_->ReadFile(from->second.file) : std::nullopt;
    if (own) text = &*own;
  }
  Model* m = const_cast<Model*>(made);  // (this cache's own)
  std::vector<ModelLight> before;
  before.swap(m->lights);
  std::vector<std::string> bones;
  if (text && !ReadLights(m, *text, from->second.file, from->second.mesh, &bones)) {
    m->lights.swap(before);
    return *why = "its list of lights cannot be read (a comma or a bracket missing?); the lights are as they were", false;
  }
  from->second.bones = bones;
  return true;
}

const std::vector<std::string>* ModelCache::LightBones(const Model* model) const {
  const auto from = lightsFrom_.find(model);
  return from == lightsFrom_.end() ? nullptr : &from->second.bones;
}

std::string ModelCache::LightsText(const std::string& blueprintId) {
  const auto from = lightsFrom_.find(Unit(blueprintId));
  if (from == lightsFrom_.end() || !There(from->second.file)) return {};
  return vfs_->ReadFile(from->second.file).value_or(std::string());
}

std::shared_ptr<const UnitSurface> ModelCache::Surface(const std::string& blueprintId) {
  const Model* m = Unit(blueprintId);
  if (m == surfaceOf_) return surface_;
  surfaceOf_ = m;
  return surface_ = ReadSurface(m);
}

std::string ModelCache::OriginalTexture(const Model* m, bool normals) const {
  const auto old = oldTextures_.find(m);
  return old == oldTextures_.end() ? std::string() : old->second[normals ? 1 : 0];
}

std::shared_ptr<const UnitSurface> ModelCache::ReadSurface(const Model* m) const {
  const auto from = lightsFrom_.find(m);
  const auto old = oldMesh_.find(m);
  if (!m->ok || (from == lightsFrom_.end() && old == oldMesh_.end())) return nullptr;
  const bool ours = from != lightsFrom_.end() && from->second.ours;
  const std::optional<std::string> given = textures_->ReadFile(from != lightsFrom_.end() ? from->second.finest : old->second);
  if (!given) return nullptr;
  std::string stood;
  const std::string& standing = ours ? *given : StandScm(*given, &stood);  // (as LoadScm)
  if (standing.size() < 48 || standing.compare(0, 4, "MODL") != 0) return nullptr;
  int32_t h[11];
  std::memcpy(h, standing.data() + 4, sizeof h);
  const int64_t points = h[5], corners = h[7], bytes = h[0] == 6 ? 4 : 2;
  if (points <= 0 || corners <= 0 || h[3] < 0 || h[6] < 0 || h[3] + points * 68 > static_cast<int64_t>(standing.size()) || h[6] + corners * bytes > static_cast<int64_t>(standing.size())) return nullptr;
  std::string mended, said;  // [scmmend] (as LoadScm: what the card was given)
  bool nothing = false;
  const std::string& file = MendScm(standing, h[3], points, h[6], corners, static_cast<int>(bytes), &mended, &said, &nothing);
  if (nothing) return nullptr;
  std::vector<ModelBone> own;
  ReadScmBones(file, &own);
  std::vector<uint8_t> to(256, 0);
  for (size_t i = 0; i < own.size() && i < 256; ++i)
    for (size_t k = 0; k < m->bones.size() && k < 256; ++k)
      if (m->bones[k].name == own[i].name) {
        to[i] = static_cast<uint8_t>(k);
        break;
      }
  const auto s = std::make_shared<UnitSurface>();
  for (int64_t i = 0; i < points; ++i) {
    ScmVertex v;
    std::memcpy(&v, file.data() + h[3] + i * 68, sizeof v);
    s->points.push_back({v.position[0], v.position[1], v.position[2]});
    s->normals.push_back({v.normal[0], v.normal[1], v.normal[2]});
    s->tangents.push_back({v.tangent[0], v.tangent[1], v.tangent[2]});
    s->binormals.push_back({v.binormal[0], v.binormal[1], v.binormal[2]});
    s->places.push_back({v.uv0[0], v.uv0[1], v.uv1[0], v.uv1[1]});
    s->bones.push_back(to[v.bones[0]]);
  }
  for (int64_t i = 0; i < corners; ++i) {
    uint32_t c = 0;
    std::memcpy(&c, file.data() + h[6] + i * bytes, static_cast<size_t>(bytes));
    s->corners.push_back(c < points ? c : 0);
  }
  return s;
}

// Loads a model's levels from their file names. `merged`: the names come from the simulation's merged
// blueprints (mods' changes are in them already; every texture has a name, there or not).
void ModelCache::Build(Model* m, const std::string& what, const std::string& base, std::vector<LodSource> sources, bool original, bool merged,
                       const std::string& faction, bool effect, const std::string& stem) {
  HitchLog::Scope made("model", stem.empty() ? what : what + " (" + stem + ")");  // [hitches]
  // A remastered model being tried out (the viewer's --preview): its folder, mounted at
  // /preview/<id>, replaces the meshes, and its LabPBR textures (there, or in textures/) replace the
  // blueprint's for every level. It brings as many levels as it has files (<id>_lod0.scm, _lod1, ...),
  // whatever the blueprint lists. The scale stays the blueprint's.
  // the skeleton is that of the mesh the blueprint names, which is what the simulation poses ([spikes] its plan: PlanBuild)
  const std::vector<LodSource> given = sources;  // [ownback] (for the game's own model, where ours cannot be read)
  BuildPlan plan = PlanBuild(base, std::move(sources), original, stem);
  const std::string& skeletonMesh = plan.skeletonMesh;
  std::optional<std::string> skeletonFile;
  bool skeletonRead = false;
  // [spikes] (made ahead: the skeleton's bones, read on the meshes' thread; else its file read here)
  // (the game's own model reads its own: those kept may have a remastered factory's machinery's bones after them)
  if (original || !meshesAhead_ || !TakeBones(skeletonMesh, &m->bones)) {
    skeletonFile = skeletonMesh.empty() ? std::nullopt : textures_->ReadFile(skeletonMesh);
    skeletonRead = true;
    if (skeletonFile) ReadScmBones(*skeletonFile, &m->bones);
  }
  const std::string& own = plan.own;
  const std::string& preview = plan.preview;
  const std::string& file = plan.file;  // (the files' own name in the folder: a wreck's is "<id>_wreck")
  const bool previewed = plan.previewed;
  sources = std::move(plan.sources);
  // [machinery] a remastered factory's parts: their bones after the skeleton's (made ahead too: TakeBones gives them),
  // and how they move
  if (previewed && stem.empty() && !m->bones.empty() && !sources.empty() && There(preview + file + "_machinery.json")) {
    std::vector<ModelBone> ownBones;  // [sidefiles] (read ahead on the meshes' thread, else read here)
    if (TakeOwnBones(sources[0].mesh, &ownBones)) {
      AppendOwnBonesFrom(ownBones, &m->bones);
      textures_->LetGoFetched(sources[0].mesh);  // (as the read here did: a copy Prefetch read is not kept on)
    } else if (std::optional<std::string> finest = textures_->ReadFile(sources[0].mesh)) AppendOwnBones(*finest, &m->bones);
    std::string why;
    if (std::optional<std::string> text = SideFile(preview + file + "_machinery.json"))
      m->machinery = ReadMachinery(*text, m->bones, &why);
    if (!m->machinery) fprintf(stderr, "render: model %s: its machinery cannot be used: %s\n", what.c_str(), why.c_str());
    else printf("render: model %s: machinery, %zu parts on bones %zu-%zu\n", what.c_str(), m->machinery->parts.size(), m->machinery->simBones, m->bones.size() - 1);
  }
  if (original && stem.empty() && !sources.empty()) oldMesh_[m] = sources[0].mesh;  // [outline]
  if (original && stem.empty() && !sources.empty()) oldTextures_[m] = {sources[0].albedo, sources[0].normals};  // [lines]
  // a remastered unit's lamps: a list beside its meshes (docs/render-unit-lights.md); a wreck has none
  if (!original && stem.empty()) {
    LightsFrom& from = lightsFrom_[m] = {};
    from.file = previewed ? preview + own + "_lights.bp" : "/mods/labvisuals/textures/" + base + "/" + base + "_lights.bp";
    if (previewed && !sources.empty()) from.mesh = sources[0].mesh;
    if (!sources.empty()) from.finest = sources[0].mesh;
    from.ours = previewed;
    if (auto text = SideFile(from.file)) ReadLights(m, *text, from.file, from.mesh, &from.bones);  // [sidefiles]
  }
  // a remastered unit's treads (its folder's <file>_treads.bp, Treads { Scrolling = true, Height = true }): whether they
  // scroll on the strips at the foot of its texture as the original's do, on every level (they share the texture), and
  // whether its albedo's alpha holds their height there ([treads] the eye looks into the grooves: ModelLod::treadDepth)
  bool ownTreadsScroll = false, ownTreadsHeight = false;
  float ownTreadsPace = 1;  // [treadpace]
  if (previewed && stem.empty()) {
    const std::string treads = preview + file + "_treads.bp";
    auto text = SideFile(treads);  // [sidefiles]
    BpValue t;
    if (text && !ReadBlueprintFile(*text, &t)) fprintf(stderr, "render: %s: cannot be read\n", treads.c_str());
    ownTreadsScroll = t["Scrolling"].kind == BpValue::Bool && t["Scrolling"].boolean;
    ownTreadsHeight = ownTreadsScroll && t["Height"].kind == BpValue::Bool && t["Height"].boolean;
    if (ownTreadsScroll) ownTreadsPace = static_cast<float>(t["Pace"].NumberOr(1));  // [treadpace]
  }
  // [wingtips] its own contrails besides its blueprint's (its folder's <file>_contrails.bp: Model::contrailBones)
  if (previewed && stem.empty()) {
    const std::string contrails = preview + file + "_contrails.bp";
    auto text = SideFile(contrails);  // [sidefiles]
    BpValue t;
    if (text && !ReadBlueprintFile(*text, &t)) fprintf(stderr, "render: %s: cannot be read\n", contrails.c_str());
    for (const BpValue& b : t["Bones"].items) {
      const std::string bone = Lower(b.StringOr(std::string()));
      if (!bone.empty()) m->contrailBones.push_back(bone);
    }
  }
  // [plasma] a ball of plasma on one of its bones (its folder's <file>_plasma.bp: Model::plasma)
  if (previewed && stem.empty()) {
    const std::string plasmaFile = preview + file + "_plasma.bp";
    auto text = SideFile(plasmaFile);  // [sidefiles]
    BpValue t;
    if (text && !ReadBlueprintFile(*text, &t)) fprintf(stderr, "render: %s: cannot be read\n", plasmaFile.c_str());
    const std::string bone = Lower(t["Bone"].StringOr(std::string()));
    auto three = [&](const char* name, Vec3 other) {
      const BpValue& v = t[name];
      if (v.items.size() < 3) return other;
      return Vec3{static_cast<float>(v.Item(0).NumberOr(0)), static_cast<float>(v.Item(1).NumberOr(0)), static_cast<float>(v.Item(2).NumberOr(0))};
    };
    for (size_t b = 0; !bone.empty() && b < m->bones.size(); ++b)
      if (Lower(m->bones[b].name) == bone) {
        Model::Plasma& p = m->plasma;
        p.bone = static_cast<int>(b);
        // (Position in the mesh's own coordinates at rest, as a lamp's; without one the bone itself)
        const Vec3 at = three("Position", m->bones[b].position);
        p.place = Rotate(Conjugate(m->bones[b].rotation), at - m->bones[b].position);
        p.radius = std::max(static_cast<float>(t["Radius"].NumberOr(0)), 0.0f);
        p.color = three("Color", p.color), p.edge = three("Edge", p.edge);
        p.strength = static_cast<float>(t["Strength"].NumberOr(1)), p.speed = static_cast<float>(t["Speed"].NumberOr(1));
        if (!std::isfinite(p.radius + p.strength + p.speed + Length(p.place) + Length(p.color) + Length(p.edge))) p.radius = 0;  // (no number: no ball)
        break;
      }
    if (text && m->plasma.bone < 0) fprintf(stderr, "render: %s: no bone named %s\n", plasmaFile.c_str(), bone.c_str());
  }
  // [hdprints] its own ground prints for the deep tracks (its folder's <file>_prints.bp: Model::prints); a picture named
  // without a folder lies in the unit's folder
  if (previewed && stem.empty()) {
    const std::string printsFile = preview + file + "_prints.bp";
    auto text = SideFile(printsFile);  // [sidefiles]
    BpValue t;
    if (text && !ReadBlueprintFile(*text, &t)) fprintf(stderr, "render: %s: cannot be read\n", printsFile.c_str());
    auto print = [&](const char* kind, Model::Print* out) {
      const BpValue& e = t[kind];
      const std::string name = e["Texture"].StringOr(std::string());
      if (name.empty()) return;
      float w = static_cast<float>(e["Width"].NumberOr(0)), l = static_cast<float>(e["Length"].NumberOr(0));
      const BpValue& size = e["Size"];
      if (size.items.size() >= 2) w = static_cast<float>(size.Item(0).NumberOr(0)), l = static_cast<float>(size.Item(1).NumberOr(0));
      if (w <= 0 || l <= 0) {
        fprintf(stderr, "render: %s: %s has no size (not used)\n", printsFile.c_str(), kind);
        return;
      }
      out->texture = name[0] == '/' ? name : preview + name;
      out->width = w, out->length = l;
      if (!There(out->texture)) {
        fprintf(stderr, "render: %s: %s's picture %s is not there (not used)\n", printsFile.c_str(), kind, out->texture.c_str());
        *out = Model::Print{};
      }
    };
    if (text) {
      print("Tread", &m->prints.tread);
      print("Tyre", &m->prints.tyre);
      print("Foot", &m->prints.foot);
    }
  }
  for (size_t i = 0; i < sources.size(); ++i) {
    const LodSource& s = sources[i];
    ModelLod lod;
    lod.serial = NextLodSerial();
    lod.cutoff = s.cutoff;
    lod.scrolling = previewed ? ownTreadsScroll : s.scrolling;
    if (lod.scrolling) m->scrolls = true;
    if (lod.scrolling && ownTreadsScroll) m->treadPace = ownTreadsPace;  // [treadpace]
    lod.shaderName = s.shader;
    // (the first game's names, which many blueprints still carry, mean today's techniques: the
    // original program's own table, docs/engine-answers.md, render 17; no name at all is "Unit")
    std::string kind = Lower(lod.shaderName);
    const bool solidScenery = kind == "tmeshnonormals";  // rocks, logs, debris
    lod.noShadow = kind.find("noshadow") != std::string::npos;
    {  // (the names as the first game's are turned into today's below; both spellings here)
      static const char* const kRgbOnly[] = {"glassalpha", "uefbuildcube", "cloud", "tmeshcloud", "outercloud", "tmeshoutercloud", "explosion",
                                             "tmeshexplosion", "effect", "tmeshadd", "nukeuef", "shieldseraphim"};
      for (const char* name : kRgbOnly) lod.rgbOnly = lod.rgbOnly || kind == name;
    }
    {  // (the first game's names as today's; [stream] a stream's water and its white water, stream_water.h: by their own shader
       // names, the visuals track's stream props, drawn as LabPBR and LabPBRAlpha while World::streamWater is off: DrawnKind)
      int stream = 0;
      kind = DrawnKind(kind, &stream);
      lod.stream = static_cast<decltype(lod.stream)>(stream);
      if (lod.stream) lod.streamMesh = s.mesh;
    }
    if (kind.compare(0, 4, "aeon") == 0) lod.faction = 1;
    else if (kind == "insect" || kind.compare(0, 6, "cybran") == 0) lod.faction = 2;
    else if (kind.compare(0, 8, "seraphim") == 0) lod.faction = 3;
    if (kind == "vertexnormal") {  // the far-away cards of trees: alpha test above 0x23, blended
      lod.alphaCut = 35.0f / 255;
      lod.vertexNormals = true;
      // (what the first game called "TMeshNoNormals" is rocks, logs and debris: solid things; they
      // keep their shadows and are not blended)
      lod.blend = !solidScenery;
      lod.teamMask = false;
    } else if (kind.find("aeonbuildpuddle") != std::string::npos) {  // the Aeon's pool of liquid metal
      lod.chrome = true;
      lod.teamMask = false;
    } else if (kind == "shieldfill") {
      lod.hidden = true;
    } else if (kind.find("shieldimpact") != std::string::npos) {
      // the patch that flashes on a shield where it is hit
      lod.blend = lod.glass = true;
      lod.teamMask = false;
      lod.impact = kind.find("cybran") != std::string::npos ? 2 : 1;
    } else if (kind.compare(0, 6, "shield") == 0) {
      // a shield's bubble, tinted by whose it is
      lod.blend = lod.glass = lod.shield = true;
      lod.teamMask = false;
      // ([basepattern] Chris, 2026-10-28: in the base game's colours: the Aeon's a pale sea green, the Cybran's violet, the
      // Seraphim's a pale blue; the UEF's blue as it was)
      if (kind.find("aeon") != std::string::npos) lod.shieldTint = {0.55f, 0.95f, 0.85f};
      else if (kind.find("cybran") != std::string::npos) lod.shieldTint = {0.5f, 0.3f, 1.0f};
      else if (kind.find("seraphim") != std::string::npos) lod.shieldTint = {0.45f, 0.78f, 1.0f};
      // [ogshield] whose kind of shield, for the original look's own way of drawing each (mesh_renderer.cpp)
      lod.faction = kind.find("aeon") != std::string::npos ? 1 : kind.find("cybran") != std::string::npos ? 2 : kind.find("seraphim") != std::string::npos ? 3 : 0;
    } else if (kind == "uefbuildcube") {  // the UEF's box of light round what it builds
      lod.blend = lod.frame = lod.glass = true;
      lod.teamMask = false;
    } else if (kind == "glassalpha") {
      // glass: a dome or a window, lit like the unit it sits on and seen through by its albedo's
      // alpha and its glow (an alpha cut of -1 says so to the shader); drawn after the water
      lod.blend = lod.glass = true;
      lod.alphaCut = -1;
    } else if (kind == "nukeuef" || kind == "nukeemp" || kind == "nukequantum" || kind == "outercloud" || kind == "cloud") {
      // a nuke's ball of fire, and the shells of cloud round one ("OuterCloud" is the EMP shell's
      // very look; "Cloud" stands still, and is lit by the sun in the original: here it is not)
      lod.blend = lod.glass = true;
      lod.teamMask = false;
      lod.nuke = kind == "nukeuef" ? 1 : 2;
      if (kind == "nukeemp" || kind == "outercloud") lod.nukeShell = {1.0f, -0.008f, 180.0f};
      if (kind == "nukequantum") lod.nukeShell = {0.5f, -0.006f, 150.0f};
      if (kind == "cloud") lod.nukeShell = {1.0f, 0.0f, 180.0f};
    } else if (kind == "sonancefade") {  // [motes] a mote of light: its texture as it is, added; thinned by its own number
      lod.blend = lod.glass = lod.mote = true;
      lod.teamMask = false;
      lod.nuke = 2;  // (drawn as a shell of cloud that does not slide, whose age thins it)
      lod.nukeShell = {1.0f, 0.0f, 0.0f};
    } else if (kind == "alphafade") {  // a see-through slab that fades with its age: the UEF's build slices, its teleport box
      lod.blend = lod.glass = lod.fades = true;
      lod.teamMask = false;
    } else if (kind == "mapimager") {  // the machinery around the map
      lod.border = true;
      lod.teamMask = false;
    } else if (kind == "labpbralpha") {  // remastered foliage and the like
      lod.alphaCut = 0.5f;
      lod.leaves = true;
      lod.teamMask = false;
    } else if (kind.find("alpha") != std::string::npos) {  // NormalMappedAlpha and its relatives: alpha test above 0x80
      lod.alphaCut = 128.0f / 255;
      lod.teamMask = false;
    } else if (kind == "flat") {  // its texture's own colours, cut where the alpha is not above 0x7F
      lod.alphaCut = 127.0f / 255;
      lod.teamMask = false;
      lod.unlit = 1;
    } else if (kind == "uefquantumgate" || kind == "phalanxeffect") {
      lod.blend = lod.glass = true;
      lod.teamMask = false;
      lod.unlit = kind == "uefquantumgate" ? 2 : 3;
    } else if (kind.find("terrain") != std::string::npos || kind.find("tmesh") != std::string::npos || kind.find("clutter") != std::string::npos ||
               kind == "normalmappedglow" || kind == "effect" || kind == "explosion") {
      lod.teamMask = false;  // rocks and other scenery
    }
    m->treeGroup = IsTreeGroup(what);  // [treeground]
    HitchLog::Scope meshNote("mesh", s.mesh);  // [hitches] (its reading and making, up to its textures)
    std::string error;
    // (a unit's, for battle scars while they are on: the finest level small enough, else the coarsest; unit_wear.h)
    const bool unit = !effect && stem.empty() && (what.find('/') == std::string::npos ||
                                                  (what.size() > 8 && what.compare(what.size() - 8, 8, "_unit.bp") == 0));
    std::shared_ptr<const HitShape>* shape = hitShapes && unit && !m->hitShape ? &m->hitShape : nullptr;
    // (what sways, below: its trees of a group told apart, each to sway on its own; ModelLod::treeStep)
    const bool sways = kind.compare(0, 10, "undulating") == 0 || kind == "labpbralpha" || (!m->lods.empty() && m->lods[0].sway > 0) || IsTreeGroup(what);  // ([treeground] dead ones too)
    const bool first = m->lods.empty();
    const int64_t most = i + 1 == sources.size() ? INT64_MAX : kHitShapeTriangles;
    // [spikes] made ahead with these very inputs (MakeAhead, on the meshes' thread): its buffers finished here, nothing read
    std::unique_ptr<ScmAhead> pre = meshesAhead_ ? TakeScm(ScmKey(s.mesh, m->bones, first, shape != nullptr, most, sways, unit && first)) : nullptr;
    bool there = true, loaded = false;
    ScmAhead none;  // [meshstream] (its finest level's buffers when it is wanted, not now)
    none.noBuffers = LaterFine(fineLater && previewed && first && i == 0 && (unit || !stem.empty()) && !sways && !m->bones.empty(), sources.size());
    const std::string platesPath = previewed && unit && first ? PlatesFile(s.mesh) : std::string();  // [serabuild]
    const bool later = pre ? pre->noBuffers : none.noBuffers;
    if (pre) {
      there = !pre->missing;
      error = pre->error;
      if (pre->ok) {
        lod.indexCount = pre->lod.indexCount;
        lod.vertexCount = pre->lod.vertexCount;
        lod.indexBytes = pre->lod.indexBytes;
        lod.treeStep = pre->lod.treeStep;
        lod.buildPlates = pre->lod.buildPlates;  // [serabuild]
        if (!later) lod.vertices = device_->FinishBuffer(std::move(pre->vertices));
        if (!later) lod.indices = device_->FinishBuffer(std::move(pre->indices));
        loaded = later || (lod.vertices && lod.indices);
        if (!loaded) error = "the device refused the mesh";
        if (loaded && first) m->boundsMin = pre->boundsMin, m->boundsMax = pre->boundsMax, m->boneBoxes = std::move(pre->boneBoxes);
        if (loaded && first) m->deckHeight = pre->deckHeight;  // [hull sit]
        if (loaded && shape) *shape = std::move(pre->hitShape);
        if (loaded && unit && first) m->paintSpots = std::move(pre->paintSpots);
      }
    } else {
      if (s.mesh == skeletonMesh && !skeletonRead) {  // ([spikes] the skeleton's bones were made ahead, this level was not)
        skeletonFile = textures_->ReadFile(skeletonMesh);
        skeletonRead = true;
      }
      auto mesh = s.mesh == skeletonMesh ? skeletonFile : textures_->ReadFile(s.mesh);
      there = mesh.has_value();
      const std::optional<std::string> plates = !platesPath.empty() && There(platesPath) ? textures_->ReadFile(platesPath) : std::nullopt;
      loaded = mesh && LoadScm(device_, *mesh, m->bones, &lod, first ? &m->boundsMin : nullptr, first ? &m->boundsMax : nullptr, &error,
                               first ? &m->boneBoxes : nullptr, shape, most, sways, unit && first ? &m->paintSpots : nullptr, later ? &none : nullptr,
                               unit && first ? &m->deckHeight : nullptr,  // ([hull sit] a unit's deck)
                               s.mesh.compare(0, 9, "/preview/") != 0, s.mesh, plates ? &*plates : nullptr);  // ([restinverse] not a remastered mesh)
    }
    if (!loaded) {
      // a missing coarser level is common: the finer ones then stand in
      if (i == 0 || there) fprintf(stderr, "render: model %s: mesh %s: %s\n", what.c_str(), s.mesh.c_str(), there ? error.c_str() : "file not found");
      if (i == 0 && previewed && stem.empty()) {
        // [ownback] (ui's request, 2026-12-24) one of our models whose finest level is damaged: the game's own in its place,
        // not a red box. (Nothing of it is made yet but its bones, its lamps and its machinery, which go with it.)
        fprintf(stderr, "render: model %s: the game's own model is drawn in its place\n", what.c_str());
        const float scale = m->scale;
        *m = Model{};
        m->scale = scale;
        lightsFrom_.erase(m);
        meshNote.End();
        Build(m, what, base, given, true, merged, faction, effect);
        return;
      }
      if (i == 0) return;
      continue;
    }
    if (later) {  // [meshstream]
      lod.fine = std::make_shared<FineMesh>();
      lod.fine->mesh = moho::Vfs::Normalize(s.mesh);
      if (lod.buildPlates) lod.fine->plates = moho::Vfs::Normalize(platesPath);
      lod.fine->bones = m->bones;
    }
    if (pre) meshNote.Append(" (made ahead)");  // [spikes]
    meshNote.End();  // [hitches]
    // a texture that is not there is simply not used (many props have no normal or specular
    // texture); one a blueprint file names itself and that is missing gets reported (where it is drawn with)
    auto texture = [&](std::string name, bool named, gfx::Texture fallback, bool* remastered = nullptr, std::string* used = nullptr, bool make = true) {
      // (an effect's mesh, as a nuke's ball of fire: in the remastered look the visuals track's
      // texture of that path where it has made one, effect_files.h; for an effect entity's or a script
      // entity's mesh wherever its texture is, as the build cube's /meshes/generic/cube02_albedo.dds)
      if (!original && !name.empty() && (effect || moho::Vfs::Normalize(name).compare(0, 9, "/effects/") == 0)) {
        // (and first, with a faction, the visuals track's one for that faction: "<folder>/<faction>/<file>")
        std::string ours;
        if (!faction.empty()) {
          const std::string n = moho::Vfs::Normalize(name);
          const size_t slash = n.rfind('/');
          const std::string mine = std::string(kRemasteredEffects) + n.substr(0, slash + 1) + faction + n.substr(slash);
          if (There(mine)) ours = mine;
        }
        if (ours.empty()) ours = EffectFile(*vfs_, name, true);
        if (remastered) *remastered = ours != name;
        name = ours;
      }
      if (name.empty() || (!(named && !merged) && !There(name))) return fallback;
      if (used) *used = name;
      return make ? textures_->Get(name, fallback) : fallback;
    };
    // Remastered textures from outside the blueprint: a previewed model's own, for every level; or,
    // when the names were read from a .bp file (which does not show what mods' scripts change), the
    // lab's LabVisuals mod's for the finest level, as that mod's script would set them.
    std::string lab;
    if (previewed) lab = OwnLab(plan);
    else if (!merged && !original && i == 0) lab = "/mods/labvisuals/textures/" + base + "/" + base + "_lab_";
    const bool ours = !lab.empty() && There(lab + "albedo.dds");
    // [ownskins] (one of them that can be made: the blueprint's own texture, which it is drawn in place of, is not made then.
    // It was, for every remastered unit: up to 12 MB a unit on the card, drawn only where the game's own model of it is shown
    // too, which gets them itself)
    auto lab1 = [&](const char* name) { return ours ? textures_->Get(lab + name, gfx::Texture{}) : gfx::Texture{}; };
    lod.albedo = lab1("albedo.dds"), lod.normals = lab1("normal.dds"), lod.specular = lab1("spec.dds");
    const gfx::Texture named = texture(s.albedo, s.albedoNamed, textures_->White(), &lod.remasteredEffect, nullptr, !lod.albedo);
    if (!lod.albedo) lod.albedo = named;
    if (!lod.normals) lod.normals = lod.mote ? textures_->White() : texture(s.normals, s.normalsNamed, textures_->FlatNormal());
    std::string specularFile;  // (debris: where a unit's paint glows, Model::paintMaterial)
    if (!lod.specular) lod.specular = texture(s.specular, s.specularNamed, gfx::Texture{}, nullptr, &specularFile);  // (none: black, or see plainMaterial below)
    if (!ours) lod.secondary = texture(s.secondary, s.secondaryNamed, textures_->White());
    if (first) FindStandIn(m);  // [standin]
    lod.labPbr = kind == "labpbr" || kind == "labpbralpha";
    lod.ownScenery = lod.labPbr && !ours && !unit;
    if (ours) {
      specularFile = There(lab + "spec.dds") ? lab + "spec.dds" : specularFile;
      lod.secondary = There(lab + "ao.dds") ? textures_->Get(lab + "ao.dds", textures_->White()) : textures_->White();
      lod.labPbr = true;
      lod.shaderName = "LabPBR";
    }
    // [grime] its wear art (ModelCache::wearArt), for every level of a remastered unit (they share their textures' layout):
    // the masks in place of the crease shading's texture (their red is the same), and its damage set
    if (wearArt && previewed && stem.empty() && !lab.empty() && lod.labPbr) {
      const bool tried = std::find(wearArtTrial.begin(), wearArtTrial.end(), own) != wearArtTrial.end();
      auto art = [&](const char* named, const std::string& trialName) {
        const std::string trial = "/wear-art/" + own + "/" + trialName;
        return tried && There(trial) ? trial : There(lab + named) ? lab + named : std::string();
      };
      const std::string masks = art("masks.dds", "masks/" + file + "_ao_masks.dds");
      const std::string damage = art("damage_albedo.dds", "damage/" + file + "_damage_albedo.dds");
      const std::string damageNormal = art("damage_normal.dds", "damage/" + file + "_damage_normal.dds");
      if (!masks.empty()) {
        lod.secondary = textures_->Get(masks, lod.secondary);
        lod.wearMasks = true;
      }
      if (!damage.empty() && !damageNormal.empty()) {
        lod.damageAlbedo = textures_->Get(damage);
        lod.damageNormal = textures_->Get(damageNormal);
      }
      if (i == 0 && (lod.wearMasks || lod.damageAlbedo))
        printf("render: %s: wear art%s%s\n", what.c_str(), lod.wearMasks ? ", masks " : "", lod.wearMasks ? masks.c_str() : "");
    }
    // [serabuild] its build picture, for every level (they share their textures' layout)
    if (previewed && unit && lod.labPbr && lod.faction == 3 && There(plan.preview + file + "_build.dds")) {
      lod.buildMap = textures_->Get(plan.preview + file + "_build.dds", gfx::Texture{});
      const Vec3 size = m->boundsMax - m->boundsMin;
      lod.buildReach = 0.1f * std::max({size.x, size.y, size.z});
    }
    // [treads] (not the Seraphim's, whose albedo's alpha is their team colour)
    if (ownTreadsHeight && treadDepth > 0 && lod.labPbr && lod.faction != 3) lod.treadDepth = treadDepth;
    if (!lod.labPbr && !lod.specular) lod.specular = textures_->Black();
    if (kind.compare(0, 10, "undulating") == 0 || kind == "labpbralpha") lod.sway = 1;
    lod.plainMaterial = lod.labPbr && !lod.specular;
    if (lod.plainMaterial) lod.specular = textures_->Black();
    if (unit && m->lods.empty() && !lod.plainMaterial) m->paintMaterial = specularFile;
    if (!propLooks_.by.empty()) propLooks_.Of(what).Shader(lod.propLook), propLooks_.Of(what).AlsoShader(lod.propAlso);  // [proplooks]
    m->lods.push_back(std::move(lod));
  }
  // a model that sways does so at every level (or it would stand still from afar and jump when
  // the level changes), by its height
  if (!m->lods.empty() && m->lods[0].sway > 0)
    for (ModelLod& l : m->lods) {
      l.sway = m->lods[0].sway;
      l.swayHeight = std::max(m->boundsMax.y, 1e-3f);
    }
  m->ok = !m->lods.empty();
  // the four-level standard (LOD0 above 250 pixels, LOD1 to 100, LOD2 to 30, LOD3 below)
  if (previewed && m->lods.size() == 4) m->levelPixels = {250, 100, 30};
  // [farlevel] (and a fifth, LOD4, below 12: a unit about 16 pixels across, its wreck the same; its shadow, drawn at half the sizes or less, sooner; rays keep to the fourth: RayLevel. A battle of 16,000 units, 1440p, RTX 4090, its
  // twelve kinds with a trial level of 400 triangles: 21.5 -> 2.6 million triangles drawn, the card's frame 11.15 -> 8.44 ms)
  if (previewed && m->lods.size() == 5) m->levelPixels = {250, 100, 30, 12};
  if (m->ok && m->lods[0].fine) {  // [meshstream]
    if (m->levelPixels.empty()) {  // (a level of its set is missing: its finest made now, as ever)
      ScmAhead scm;
      ModelLod& lod = m->lods[0];
      if (FineMake(*lod.fine, &scm)) lod.vertices = device_->FinishBuffer(std::move(scm.vertices)), lod.indices = device_->FinishBuffer(std::move(scm.indices));
      lod.fine.reset();
      m->ok = lod.vertices && lod.indices;
    } else {
      fine_.push_back(m->lods[0].fine);
      ++fineAway;
    }
  }
}

}  // namespace render
