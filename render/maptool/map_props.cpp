// (map_props.h)
#include "map_props.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "../bp_reader.h"
#include "../models.h"
#include "../prop_looks.h"
#include "map_sculpt.h"

namespace maptool {

namespace {

constexpr char kOurs[] = "/maps/setons_r/env";  // (our own props: they came with our map, which every copy of the game has)

bool Has(const std::string& text, std::initializer_list<const char*> any) {
  return std::any_of(any.begin(), any.end(), [&](const char* part) { return text.find(part) != std::string::npos; });
}

// A number the blueprint gives ("SizeY = 2.5"); 0: none.
float Given(const std::string& text, const char* name) {
  const size_t at = text.find(name);
  const size_t equals = at == std::string::npos ? at : text.find('=', at);
  return equals == std::string::npos ? 0 : std::strtof(text.c_str() + equals + 1, nullptr);
}

// 0..1, the same for the same four numbers.
float Chance(int x, int z, int seed, uint32_t what) {
  uint32_t h = static_cast<uint32_t>(x) * 0x9e3779b1u ^ static_cast<uint32_t>(z) * 0x85ebca77u ^ static_cast<uint32_t>(seed) * 0xc2b2ae3du ^ what * 0x27d4eb2fu;
  h = (h ^ h >> 15) * 0x2c1b3c6du;
  h = (h ^ h >> 12) * 0x297a2d39u;
  return static_cast<float>((h ^ h >> 15) >> 8) / 16777216.0f;
}

}  // namespace

std::vector<PropKind> PropKinds(const moho::Vfs& vfs, const std::string& folder, const std::vector<std::string>& used) {
  std::unordered_set<std::string> here;
  for (const std::string& u : used) here.insert(moho::Vfs::Normalize(u));
  std::vector<std::string> paths = vfs.FindFiles("/env", "*_prop.bp");
  for (const std::string& from : {std::string(kOurs), folder, std::string(render::kOwnProps)})
    for (const std::string& p : vfs.FindFiles(from, "*_prop.bp")) paths.push_back(p);
  for (std::string& p : paths) p = moho::Vfs::Normalize(p);
  paths.insert(paths.end(), here.begin(), here.end());
  std::sort(paths.begin(), paths.end());
  paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
  std::vector<PropKind> kinds;
  for (const std::string& path : paths) {
    if (path.size() < 10 || !path.ends_with("_prop.bp") || Has(path, {"/markers/", "/emitters/", "/devtest/", "/geysers/", "/common/props/marker", "/_trying/", "/sphere", "deposit01", "steam0", "bubbles0", "mist0", "adjacencynode"})) continue;  // (nothing to see, or the game's own)
    if (path.find("/takumi_props/") != std::string::npos && !path.starts_with(render::kOwnProps)) continue;  // [rocks] (a map's copy of one of yours)
    if (!render::OwnPropPlace(path)) continue;  // (in a folder within a folder: a map could not carry it)
    const auto text = vfs.ReadFile(path);
    if (!text) continue;
    kinds.push_back({path.substr(1, path.size() - 9), path, render::PropKindOf(path), path.starts_with(render::kOwnProps) ? "yours" : path.starts_with(kOurs) ? "ours" : path.starts_with("/env/") ? "game" : "map", Given(*text, "SizeY"), here.count(path) > 0});
  }
  std::stable_sort(kinds.begin(), kinds.end(), [](const PropKind& a, const PropKind& b) { return a.here && !b.here; });
  return kinds;
}

const PropKind* FindProp(const std::vector<PropKind>& kinds, const std::string& name) {
  const PropKind* found = nullptr;
  for (const PropKind& k : kinds) {
    if (k.name == name) return &k;
    if (name.find('/') != std::string::npos || k.name.substr(k.name.rfind('/') + 1) != name) continue;
    if (found) return nullptr;  // (two of that name: the whole one is needed)
    found = &k;
  }
  return found;
}

render::OverlayProp Standing(const PropKind& kind) {
  render::OverlayProp p;
  if (kind.from == "yours") return p.tilt = kind.height > 4 ? 0.2f : 0.7f, p;  // [rocks] (their foot is in the ground already)
  p.tilt = kind.kind == "rock" || kind.kind == "wreck" ? 0.7f : kind.kind == "bush" ? 0.4f : 0.0f;
  p.sink = kind.kind == "rock" ? 0.12f : 0.03f;
  return p;
}

bool DrawProp(const moho::Vfs& vfs, const std::string& blueprint, PropPicture* picture) {
  const auto text = vfs.ReadFile(blueprint);
  render::BpValue bp;
  if (!text || !render::ReadBlueprintFile(*text, &bp) || blueprint.size() < 10) return false;
  const std::string folder = blueprint.substr(0, blueprint.rfind('/') + 1), standard = blueprint.substr(0, blueprint.size() - 8);
  const render::BpValue& lods = bp["Display"]["Mesh"]["LODs"];
  auto file = [&](const render::BpValue& lod, const char* what, const std::string& otherwise) {
    const std::string given = lod[what].StringOr("");
    return given.empty() ? standard + otherwise : given[0] == '/' ? given : folder + given;
  };
  // its finest level of at most 1500 triangles (the coarsest where each has more)
  std::string mesh;
  int32_t h[11] = {};
  size_t level = 0, triangles = 0;
  for (size_t i = 0; i < std::max<size_t>(1, lods.items.size()); ++i) {
    const auto scm = vfs.ReadFile(file(lods.Item(i), "MeshName", "_lod" + std::to_string(i) + ".scm"));
    if (!scm || scm->size() < 48 || scm->compare(0, 4, "MODL") != 0) continue;
    int32_t head[11];
    std::memcpy(head, scm->data() + 4, sizeof head);
    const int64_t size = static_cast<int64_t>(scm->size());
    if (head[3] < 48 || head[5] <= 0 || head[3] + int64_t{head[5]} * 68 > size || head[6] < 48 || head[7] < 3 || head[6] + int64_t{head[7]} * 2 > size) continue;
    mesh = *scm;
    std::memcpy(h, head, sizeof h);
    level = i;
    triangles = static_cast<size_t>(h[7] / 3);
    if (triangles <= 1500) break;
  }
  if (mesh.empty() || triangles > 20000) return false;
  std::vector<render::ScmVertex> vertices(static_cast<size_t>(h[5]));
  std::memcpy(vertices.data(), mesh.data() + h[3], vertices.size() * sizeof(render::ScmVertex));
  std::vector<uint16_t> indices(triangles * 3);
  std::memcpy(indices.data(), mesh.data() + h[6], indices.size() * 2);
  // seen from the front and a little above: across, up, and how near
  struct Seen {
    float across, up, near;
  };
  std::vector<Seen> seen;
  const float turn = 0.6f, tilt = 0.35f;
  float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, a0 = 1e9f, a1 = -1e9f, u0 = 1e9f, u1 = -1e9f;
  for (const render::ScmVertex& v : vertices) {
    for (int k = 0; k < 3; ++k) {
      if (!std::isfinite(v.position[k])) return false;
      lo[k] = std::min(lo[k], v.position[k]), hi[k] = std::max(hi[k], v.position[k]);
    }
    const float across = v.position[0] * std::cos(turn) - v.position[2] * std::sin(turn), depth = v.position[0] * std::sin(turn) + v.position[2] * std::cos(turn);
    const Seen s{across, v.position[1] * std::cos(tilt) - depth * std::sin(tilt), depth * std::cos(tilt) + v.position[1] * std::sin(tilt)};
    a0 = std::min(a0, s.across), a1 = std::max(a1, s.across), u0 = std::min(u0, s.up), u1 = std::max(u1, s.up);
    seen.push_back(s);
  }
  const float scale = static_cast<float>(bp["Display"]["UniformScale"].NumberOr(1)), side = std::max({a1 - a0, u1 - u0, 1e-6f}) * 1.06f;
  picture->width = std::max(hi[0] - lo[0], hi[2] - lo[2]) * scale;
  picture->height = (hi[1] - lo[1]) * scale;
  PropPicture::Part& part = picture->part;
  part.texture = moho::Vfs::Normalize(file(lods.Item(level), "AlbedoName", "_albedo.dds"));
  std::string shader = lods.Item(level)["ShaderName"].StringOr("");
  for (char& c : shader) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  part.alpha = Has(shader, {"alpha", "undulating"});
  std::vector<std::pair<float, size_t>> order;
  for (size_t t = 0; t < triangles; ++t) {
    const uint16_t* i = &indices[3 * t];
    if (std::max({i[0], i[1], i[2]}) < seen.size()) order.emplace_back(seen[i[0]].near + seen[i[1]].near + seen[i[2]].near, t);
  }
  std::sort(order.begin(), order.end());
  part.corners.clear();
  for (const auto& [near, t] : order)
    for (size_t k = 0; k < 3; ++k) {
      const size_t i = indices[3 * t + k];
      const render::ScmVertex& v = vertices[i];
      // (light from the upper left, in front; leaves lit from both sides)
      float light = (-0.35f * v.normal[0] + 0.75f * v.normal[1] + 0.55f * v.normal[2]);
      light = std::clamp(0.45f + 0.55f * (part.alpha ? std::abs(light) : light), 0.2f, 1.0f);
      part.corners.push_back({0.5f + (seen[i].across - (a0 + a1) / 2) / side, 0.5f - (seen[i].up - (u0 + u1) / 2) / side, v.uv0[0], v.uv0[1], light});
    }
  return !part.corners.empty();
}

void PutProps(render::OverlayProps* props, const PropPatch& patch, bool after) {
  const auto &out = after ? patch.removed : patch.added, &in = after ? patch.added : patch.removed;
  std::unordered_set<uint32_t> numbers;
  for (const render::OverlayProp& p : out) numbers.insert(p.number);
  std::erase_if(props->placed, [&](const render::OverlayProp& p) { return numbers.count(p.number) > 0; });
  props->placed.insert(props->placed.end(), in.begin(), in.end());
  std::sort(props->placed.begin(), props->placed.end(), [](const render::OverlayProp& a, const render::OverlayProp& b) { return a.number < b.number; });
  if (after) props->gone.insert(props->gone.end(), patch.gone.begin(), patch.gone.end());
  else props->gone.resize(props->gone.size() - patch.gone.size());  // (the last ones: what came after them was undone before)
}

float AwayFrom(const std::vector<std::pair<float, float>>& points, float x, float z) {
  float best = 1e18f;
  for (size_t i = 0; i < points.size(); ++i) {
    const auto [ax, az] = points[i];
    const auto [bx, bz] = points[std::min(i + 1, points.size() - 1)];
    const float dx = bx - ax, dz = bz - az, length = dx * dx + dz * dz;
    const float t = length > 0 ? std::clamp(((x - ax) * dx + (z - az) * dz) / length, 0.0f, 1.0f) : 0;
    best = std::min(best, (x - ax - dx * t) * (x - ax - dx * t) + (z - az - dz * t) * (z - az - dz * t));
  }
  return std::sqrt(best);
}

bool ScatterProps(const Scatter& s, render::OverlayProps* props, PropPatch* patch) {
  float ax = 1e9f, az = 1e9f, bx = -1e9f, bz = -1e9f;
  for (const auto& [x, z] : s.points) ax = std::min(ax, x), az = std::min(az, z), bx = std::max(bx, x), bz = std::max(bz, z);
  auto column = [&](float v) { return static_cast<int>(std::floor(v / s.spacing)); };
  const int x0 = column(ax - s.radius), z0 = column(az - s.radius), x1 = column(bx + s.radius), z1 = column(bz + s.radius);
  if (static_cast<double>(x1 - x0 + 1) * (z1 - z0 + 1) > 400000) return false;
  // what stands already, by squares of the spacing
  std::unordered_multimap<uint64_t, Scatter::Taken> taken;
  auto square = [](int x, int z) { return static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32 | static_cast<uint32_t>(z); };
  for (const Scatter::Taken& t : s.taken) taken.emplace(square(column(t.x), column(t.z)), t);
  const float apart = s.spacing / 2;
  auto free = [&](float x, float z) {
    for (int j = -1; j <= 1; ++j)
      for (int i = -1; i <= 1; ++i) {
        const auto [from, to] = taken.equal_range(square(column(x) + i, column(z) + j));
        for (auto it = from; it != to; ++it)
          if (std::hypot(it->second.x - x, it->second.z - z) < (it->second.same ? apart : std::min(apart, 0.6f))) return false;
      }
    return true;
  };
  uint32_t number = props->NextNumber();
  for (int z = z0; z <= z1; ++z)
    for (int x = x0; x <= x1; ++x) {
      const float px = (static_cast<float>(x) + 0.15f + 0.7f * Chance(x, z, s.seed, 1)) * s.spacing, pz = (static_cast<float>(z) + 0.15f + 0.7f * Chance(x, z, s.seed, 2)) * s.spacing;
      const float out = AwayFrom(s.points, px, pz) / s.radius;
      if (out >= 1 || Chance(x, z, s.seed, 3) >= (1 - out) / std::max(1 - s.hardness, 0.001f)) continue;
      // (groups about eight times the spacing wide)
      if (s.clumps > 0 && Bumps(px / (8 * s.spacing), pz / (8 * s.spacing), static_cast<uint32_t>(s.seed) * 16 + 7, false) < s.clumps * 1.1f - 1 + 0.25f * Chance(x, z, s.seed, 4)) continue;
      const PropKind& kind = *s.kinds[std::min(static_cast<size_t>(Chance(x, z, s.seed, 5) * static_cast<float>(s.kinds.size())), s.kinds.size() - 1)];
      if (!s.may(kind, px, pz) || !free(px, pz)) continue;
      if (props->placed.size() + patch->added.size() >= render::OverlayProps::kMost) return false;
      render::OverlayProp p = Standing(kind);
      p.number = number++;
      p.kind = props->Kind(kind.blueprint);
      p.x = px, p.z = pz;
      p.heading = 6.2831853f * Chance(x, z, s.seed, 6);
      p.size = s.sizeFrom + (s.sizeTo - s.sizeFrom) * Chance(x, z, s.seed, 7);
      patch->added.push_back(p);
      taken.emplace(square(column(px), column(pz)), Scatter::Taken{px, pz, true});
    }
  return true;
}

}  // namespace maptool
