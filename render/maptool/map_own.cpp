// (map_own.h)
#include "map_own.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <unordered_map>

#include "../bp_reader.h"
#include "../terrain.h"

namespace maptool {
namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

struct Layer {
  const char* albedo;
  float scale;
  const char* normal;
  float normalScale;
  const char* ours;  // the material of ours it wears
};
struct Ground {
  const char* name;
  const char* sky;  // /textures/environment/skycube_<sky>.dds, and its envcube
  const char* macro;
  uint32_t low, high;  // the small pictures' colours
  std::array<Layer, 9> layers;
};
// Textures of the game's that its own maps lay together (names only; of ours the Poly Haven ones).
const std::vector<Ground>& Grounds() {
  static const std::vector<Ground> grounds = {
      {"grass", "evergreen01a", "evergreen/layers/macrotexture000", 0xff3a5c2a, 0xff8f8a6a,
       {{{"evergreen2/layers/evgrass005", 4, "evergreen2/layers/evtrans01_normals", 4, "setonsr_grass"},
         {"evergreen2/layers/evgrass010a", 4, "evergreen/layers/grass000_normals", 10, "setonsr_grass_dry"},
         {"evergreen2/layers/evgrass009", 4, "evergreen/layers/grass001_normals", 10, "setonsr_forest_floor"},
         {"evergreen2/layers/eg_dirt003", 6, "evergreen/layers/dirt001_normals", 4, "setonsr_soil"},
         {"tropical/layers/trop_sand", 4, "desert/layers/des_sandlight_normal", 4, "setonsr_sand_dry"},
         {"evergreen/layers/sandwet", 4, "evergreen/layers/sandwet_normals", 4, "setonsr_sand_wet"},
         {"evergreen2/layers/eg_gravel005", 4, "evergreen2/layers/eg_gravel_normal", 4, "setonsr_scree"},
         {"evergreen2/layers/evrock008", 16, "evergreen2/layers/eg_rock_normal", 8, "setonsr_rock"},
         {"evergreen2/layers/evrock006", 9, "evergreen2/layers/eg_rock_normal", 5, "setonsr_rock_pale"}}}},
      {"desert", "desert02a", "evergreen/layers/macrotexture000", 0xffb08d5c, 0xff8a6a48,
       {{{"desert/layers/des_sandmed02", 4, "desert/layers/des_sandlight_normal", 4, ""},
         {"desert/layers/des_sandlight", 4, "desert/layers/des_sandlight_normal", 4, ""},
         {"desert/layers/des_sanddark02", 4, "desert/layers/des_sanddark_normal", 4, ""},
         {"desert/layers/des_gravel", 4, "desert/layers/des_gravel_normal", 4, ""},
         {"desert/layers/des_gravel01", 4, "desert/layers/des_gravel_normal", 4, ""},
         {"desert/layers/des_sandwet", 4, "desert/layers/des_sandwet_normal", 4, ""},
         {"desert/layers/des_rock01", 8, "desert/layers/des_rock01_normal", 8, ""},
         {"desert/layers/des_rock05", 16, "desert/layers/des_rock_normal", 4, ""},
         {"evergreen2/layers/evgrass010a", 4, "evergreen/layers/grass000_normals", 10, ""}}}},
      {"snow", "tundra03a", "tundra/layers/macroice", 0xffc8d4dc, 0xff8894a0,
       {{{"tundra/layers/tund_snow", 4, "tundra/layers/tund_sandlight_normal", 4, "setonsr_snow"},
         {"tundra/layers/tund_snow", 8, "tundra/layers/tund_sandlight_normal", 8, "setonsr_snow_drift"},
         {"tundra/layers/tund_snow", 11, "tundra/layers/tund_sandlight_normal", 4, "setonsr_snow_packed"},
         {"tundra/layers/tund_ice001", 4, "tundra/layers/tund_rock_normal", 4, ""},
         {"tundra/layers/tund_ice004a", 7, "tundra/layers/tund_rock02_normal", 7, ""},
         {"evergreen2/layers/eg_dirt001", 6, "evergreen2/layers/eg_rock_normal", 6, "setonsr_soil"},
         {"tundra/layers/tund_rock03", 4, "tundra/layers/tund_rock_normal", 4, "setonsr_scree"},
         {"tundra/layers/tund_rock02", 30, "tundra/layers/tund_rock_normal", 8, "setonsr_rock"},
         {"evergreen2/layers/evgrass007", 6, "evergreen2/layers/eg_rock_normal", 6, "setonsr_grass_dry"}}}},
      {"red", "redrocks05a", "red barrens/layers/macrotexture001", 0xff9a5238, 0xff6e3a2a,
       {{{"red barrens/layers/rb_sand", 4, "red barrens/layers/rb_sand_normal", 4, ""},
         {"red barrens/layers/rb_redmud", 4, "red barrens/layers/rb_redmud_normal", 6, ""},
         {"red barrens/layers/rb_gravel01", 8, "red barrens/layers/rb_sand_normal", 8, ""},
         {"red barrens/layers/rb_cracked02", 4, "red barrens/layers/rb_cracked02_normal", 4, ""},
         {"red barrens/layers/rb_cracked", 6, "red barrens/layers/rb_cracked_normal", 6, ""},
         {"red barrens/layers/rb_sandwet", 4, "red barrens/layers/rb_sandwet_normal", 4, ""},
         {"red barrens/layers/rb_rock07", 8, "red barrens/layers/rb_rock_normal", 4, ""},
         {"red barrens/layers/rb_rock06", 16, "red barrens/layers/rb_rock_normal", 4, ""},
         {"red barrens/layers/rb_rock08", 8, "red barrens/layers/rb_rock06_normal", 8, ""}}}},
      {"lava", "lava01a", "lava/layers/lav_macrotexture000", 0xff3c3634, 0xff5a4a44,
       {{{"lava/layers/lav_gravel", 4, "lava/layers/lav_gravel_normals", 4, ""},
         {"lava/layers/lav_rock01", 4, "lava/layers/lav_rock01_normals", 4, ""},
         {"lava/layers/lav_rock03", 4, "lava/layers/lav_rock04_normals", 4, ""},
         {"lava/layers/lav_cracked02", 4, "lava/layers/lav_cracked02_normals", 8, ""},
         {"lava/layers/lav_ribbon01", 8, "lava/layers/lav_ribbon_normals", 8, ""},
         {"lava/layers/lav_lava01", 4, "lava/layers/lav_ribbon_normals", 4, ""},
         {"lava/layers/lav_lava02", 4, "lava/layers/lav_ribbon_normals", 4, ""},
         {"lava/layers/lav_rock09", 4, "lava/layers/lav_rock04_normals", 8, ""},
         {"lava/layers/lav_rock08", 8, "lava/layers/lav_rock04_normals", 4, ""}}}},
      {"crystal", "scx1proto02", "evergreen/layers/macrotexture000", 0xff5c6a78, 0xff8090a8,
       {{{"crystalline/layers/crystalwerk01", 6, "crystalline/layers/cr_04_01_normal", 15, ""},
         {"crystalline/layers/cr_07_01b", 20, "crystalline/layers/cr_07_01b_normal", 20, ""},
         {"crystalline/layers/crystalwerk04_b", 6, "crystalline/layers/cr_01_01_normal", 6, ""},
         {"crystalline/layers/cr_sandwet", 3, "red barrens/layers/rb_cracked02_normal", 10, ""},
         {"crystalline/layers/crystalwerk02b", 6, "crystalline/layers/crystalwerk02b_normal", 6, ""},
         {"crystalline/layers/cr_rock05", 10, "crystalline/layers/cr_09_01_normal", 10, ""},
         {"crystalline/layers/cr_rock002b", 8, "crystalline/layers/cr_rock002b_normal", 8, ""},
         {"crystalline/layers/cryst_rock01", 7, "crystalline/layers/cryst_rock01_normal", 7, ""},
         {"crystalline/layers/cr_rock001", 12, "crystalline/layers/cr_07_01b_normal", 8, ""}}}},
  };
  return grounds;
}

}  // namespace

int Stage::Players() const {
  return static_cast<int>(std::count_if(points.begin(), points.end(), [](const Point& p) { return p.kind == "start"; }));
}
const Stage::Unit* Stage::FindUnit(uint32_t number) const {
  const auto at = std::find_if(units.begin(), units.end(), [&](const Unit& u) { return u.number == number; });
  return at == units.end() ? nullptr : &*at;
}
const Stage::Point* Stage::FindPoint(uint32_t number) const {
  const auto at = std::find_if(points.begin(), points.end(), [&](const Point& p) { return p.number == number; });
  return at == points.end() ? nullptr : &*at;
}

Stage Stage::From(const moho::NewMap& map) {
  Stage s;
  s.title = map.title, s.description = map.description;
  s.areas = map.areas, s.places = map.places;
  for (const auto& p : map.starts) s.points.push_back({s.next++, "start", p.x, p.z});
  for (const auto& p : map.mass) s.points.push_back({s.next++, "mass", p.x, p.z});
  for (const auto& p : map.hydrocarbon) s.points.push_back({s.next++, "hydrocarbon", p.x, p.z});
  const uint32_t first = s.next;
  for (const auto& a : map.aiMarkers) s.points.push_back({s.next++, a.type, a.at.x, a.at.z});
  for (const auto& [a, b] : map.links) s.links.emplace_back(first + static_cast<uint32_t>(a), first + static_cast<uint32_t>(b));
  for (const auto& u : map.units) s.units.push_back({s.next++, u});
  return s;
}

moho::NewMap Stage::Map(const std::string& name) const {
  moho::NewMap m;
  m.name = name, m.title = title, m.description = description;
  m.areas = areas, m.places = places;
  std::unordered_map<uint32_t, int> marker;
  for (const Point& p : points) {
    if (p.kind == "start") m.starts.push_back({p.x, p.z});
    else if (p.kind == "mass") m.mass.push_back({p.x, p.z});
    else if (p.kind == "hydrocarbon") m.hydrocarbon.push_back({p.x, p.z});
    else marker[p.number] = static_cast<int>(m.aiMarkers.size()), m.aiMarkers.push_back({p.kind, {p.x, p.z}});
  }
  for (const auto& [a, b] : links) m.links.emplace_back(marker.at(a), marker.at(b));
  for (const Unit& u : units) m.units.push_back(u.is);
  return m;
}

std::string PointKind(const std::string& written) {
  const std::string low = Lower(written);
  for (const char* k : {"start", "mass", "hydrocarbon"})
    if (low == k) return k;
  for (const moho::AiMarkerType& t : moho::AiMarkerTypes())
    if (Lower(t.type) == low) return t.type;
  return "";
}
bool IsPath(const std::string& kind) {
  return std::any_of(moho::AiMarkerTypes().begin(), moho::AiMarkerTypes().end(), [&](const moho::AiMarkerType& t) { return t.graph && kind == t.type; });
}

UnitSeat ReadSeat(const moho::Vfs& vfs, const std::string& blueprint) {
  UnitSeat s;
  render::BpValue bp;
  const auto text = vfs.ReadFile(blueprint);
  if (!text || !render::ReadBlueprintFile(*text, &bp)) return s;
  const std::string motion = bp["Physics"]["MotionType"].StringOr("");
  const render::BpValue& stands = bp["Physics"]["BuildOnLayerCaps"];  // (a table, or the names in one text)
  auto on = [&](const char* layer) { return stands.IsTable() ? stands[std::string("LAYER_") + layer].boolean : stands.StringOr("").find(layer) != std::string::npos; };
  for (const render::BpValue& c : bp["Categories"].items) {
    const std::string is = c.StringOr("");
    if (is == "STRUCTURE") s.structure = true;
    if (is == "MASSEXTRACTION") s.extractor = true;
    if (is == "HYDROCARBON") s.hydrocarbon = true;
  }
  s.seabed = motion == "RULEUMT_Amphibious" || (s.structure && on("Seabed") && !on("Water"));
  if (motion == "RULEUMT_SurfacingSub") s.under = std::max(0.0f, -static_cast<float>(bp["Physics"]["Elevation"].NumberOr(0)));
  s.sizeX = static_cast<float>(bp["Footprint"]["SizeX"].NumberOr(std::ceil(bp["SizeX"].NumberOr(1))));
  s.sizeZ = static_cast<float>(bp["Footprint"]["SizeZ"].NumberOr(std::ceil(bp["SizeZ"].NumberOr(1))));
  return s;
}

bool Twins(const std::string& mirror, float w, float h, Spot of, std::vector<Spot>* twins) {
  constexpr float kHalf = 3.14159265f;
  const Spot turned{w - of.x, h - of.z, of.heading + kHalf}, across{w - of.x, of.z, -of.heading}, down{of.x, h - of.z, kHalf - of.heading};
  if (mirror == "turn") *twins = {turned};
  else if (mirror == "left_right") *twins = {across};
  else if (mirror == "top_bottom") *twins = {down};
  else if (mirror == "four") *twins = {across, down, turned};
  else if (mirror != "none" && !mirror.empty()) return false;
  // (on the middle line it is its own twin)
  std::vector<Spot> kept{of};
  for (const Spot& t : *twins)
    if (std::none_of(kept.begin(), kept.end(), [&](const Spot& k) { return std::hypot(k.x - t.x, k.z - t.z) < 1; })) kept.push_back(t);
  twins->assign(kept.begin() + 1, kept.end());
  return true;
}

std::vector<std::string> GroundKinds() {
  std::vector<std::string> names;
  for (const Ground& g : Grounds()) names.push_back(g.name);
  return names;
}

bool NewGround(const std::string& ground, int cells, float height, float water, moho::ScmapFile* file, std::vector<std::string>* materials) {
  const auto g = std::find_if(Grounds().begin(), Grounds().end(), [&](const Ground& k) { return ground == k.name; });
  if (g == Grounds().end()) return false;
  *file = moho::EmptyMap(cells, height, water);
  file->shader = "TTerrainXP";  // (the look with all nine layers)
  file->skyCubemap = file->waterCubemap = std::string("/textures/environment/skycube_") + g->sky + ".dds";
  file->environments = {{"<default>", std::string("/textures/environment/envcube_") + g->sky + ".dds"}};
  for (size_t i = 0; i < g->layers.size(); ++i) {
    const Layer& l = g->layers[i];
    file->albedo[i] = {std::string("/env/") + l.albedo + "_albedo.dds", l.scale};
    file->normal[i] = {std::string("/env/") + l.normal + ".dds", l.normalScale};
    materials->push_back(l.ours);
  }
  file->albedo[9] = {std::string("/env/") + g->macro + "_albedo.dds", 128};
  file->minimap[4] = static_cast<int32_t>(g->low), file->minimap[5] = static_cast<int32_t>(g->high);
  PictureHeights(file);
  return true;
}

Stage NewStage(int players, float w, float h) {
  Stage s;
  auto point = [&](const char* kind, float x, float z) { s.points.push_back({s.next++, kind, std::floor(x) + 0.5f, std::floor(z) + 0.5f}); };
  struct Start {
    float x, z, toX, toZ;  // (toward the middle)
  };
  std::vector<Start> starts;
  for (int i = 0; i < players; ++i) {
    const float a = (static_cast<float>(i) / static_cast<float>(players) + (players == 2 || players == 4 ? 0.125f : 0.0f)) * 6.2831853f;
    const float far = players == 1 ? 0.0f : players == 2 || players == 4 ? 0.46f : 0.38f;
    const float toX = -std::sin(a), toZ = std::cos(a);  // (the first in the north-east, then with the clock)
    starts.push_back({w * (0.5f - toX * far), h * (0.5f - toZ * far), toX, toZ});
  }
  for (const Start& p : starts) point("start", p.x, p.z);
  for (const Start& p : starts)
    for (int k = 0; k < 4; ++k) point("mass", p.x + (k == 0 ? 8.0f : k == 1 ? -8.0f : 0.0f), p.z + (k == 2 ? 8.0f : k == 3 ? -8.0f : 0.0f));
  for (const Start& p : starts) point("hydrocarbon", p.x + p.toX * 18, p.z + p.toZ * 18);
  return s;
}

void SetWater(moho::ScmapFile* f, float water) {
  const moho::ScmapFile plain = moho::EmptyMap(256, 0, water);
  f->hasWater = plain.hasWater, f->waterElevation = plain.waterElevation, f->waterDeep = plain.waterDeep, f->waterAbyss = plain.waterAbyss;
  f->waterMaps = {moho::PlainDxt5(f->width / 2, f->height / 2, 0xffff, 0)};
}

void PictureHeights(moho::ScmapFile* f) {
  const int w = f->width, h = f->height;
  auto at = [&](int x, int z) { return static_cast<float>(f->heights[static_cast<size_t>(std::clamp(z, 0, h)) * static_cast<size_t>(w + 1) + static_cast<size_t>(std::clamp(x, 0, w))]) * f->heightScale; };
  // the normals: a texel a cell, its middle between four points; each point's as the stock maps have them (terrain.cpp, normalAt)
  f->normalMapSize = {w, h};
  std::string normals = moho::PlainDxt5(w, h, 0, 0);
  auto lean = [&](int x, int z, float* a, float* g) {
    const int xa = std::max(x - 1, 0), xb = std::min(x + 1, w), za = std::max(z - 1, 0), zb = std::min(z + 1, h);
    const float gx = (at(xb, z) - at(xa, z)) / static_cast<float>(xb - xa), gz = (at(x, zb) - at(x, za)) / static_cast<float>(zb - za), length = std::sqrt(gx * gx + gz * gz + 1);
    *a += (-gx / length * 0.5f + 0.5f) * 255.0f / 4;
    *g += (-gz / length * 0.5f + 0.5f) * 255.0f / 4;
  };
  auto* blocks = reinterpret_cast<uint8_t*>(normals.data()) + 128;
  for (int bz = 0; bz < h / 4; ++bz)
    for (int bx = 0; bx < w / 4; ++bx, blocks += 16) {
      float a[16] = {}, g[16] = {};
      for (int p = 0; p < 16; ++p)
        for (int k = 0; k < 4; ++k) lean(bx * 4 + (p & 3) + (k & 1), bz * 4 + (p >> 2) + (k >> 1), &a[p], &g[p]);
      render::EncodeNormalBlock(a, g, blocks);
    }
  f->normalMaps = {std::move(normals)};
  // the water: red how wavy, green how deep (0 at the surface, 1 at the abyss; measured on SCMP_009), blue the land
  if (f->hasWater) {
    std::string water = moho::PlainDxt5(w / 2, h / 2, 0, 0);
    blocks = reinterpret_cast<uint8_t*>(water.data()) + 128;
    for (int bz = 0; bz < h / 8; ++bz)
      for (int bx = 0; bx < w / 8; ++bx, blocks += 16) {
        float none[16] = {}, deep[16];
        bool wet = false;
        for (int p = 0; p < 16; ++p) {
          const float d = f->waterElevation - at((bx * 4 + (p & 3)) * 2 + 1, (bz * 4 + (p >> 2)) * 2 + 1);
          wet = wet || d > 0;
          deep[p] = std::clamp(d / std::max(f->waterElevation - f->waterAbyss, 0.1f), 0.0f, 1.0f) * 255;
        }
        render::EncodeNormalBlock(none, deep, blocks);
        for (int k : {8, 10}) blocks[k + 1] |= 0xf8, blocks[k] |= wet ? 0 : 0x1f;
      }
    f->waterMaps = {std::move(water)};
  }
  // the lobby's small picture, lit from the north-west
  constexpr int kSide = 256;
  std::string small = moho::PlainDds(kSide, kSide, 0);
  const auto ends = std::minmax_element(f->heights.begin(), f->heights.end());
  const float low = f->hasWater ? f->waterElevation : static_cast<float>(*ends.first) * f->heightScale, high = std::max(static_cast<float>(*ends.second) * f->heightScale, low + 10);
  for (int z = 0; z < kSide; ++z)
    for (int x = 0; x < kSide; ++x) {
      const int px = (x * 2 + 1) * w / (2 * kSide), pz = (z * 2 + 1) * h / (2 * kSide), step = std::max(1, w / kSide);
      const float y = at(px, pz), t = std::clamp((y - low) / (high - low), 0.0f, 1.0f);
      const float lit = std::clamp(1 + (at(px + step, pz) - at(px - step, pz) + at(px, pz + step) - at(px, pz - step)) / static_cast<float>(step) * 0.35f, 0.35f, 1.6f);
      const bool wet = f->hasWater && y < f->waterElevation;
      const float deep = std::clamp((f->waterElevation - y) / 15, 0.0f, 1.0f);
      for (int c = 0; c < 3; ++c) {  // (blue, green, red)
        auto part = [&](uint32_t colour) { return static_cast<float>((colour >> (8 * c)) & 255); };
        const float land = (part(static_cast<uint32_t>(f->minimap[4])) * (1 - t) + part(static_cast<uint32_t>(f->minimap[5])) * t) * lit;
        const float sea = part(0xff4a86a8) * (1 - deep) + part(0xff16324e) * deep;
        small[128 + (static_cast<size_t>(z) * kSide + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] = static_cast<char>(static_cast<uint8_t>(std::clamp(wet ? sea : land, 0.0f, 255.0f)));
      }
      small[128 + (static_cast<size_t>(z) * kSide + static_cast<size_t>(x)) * 4 + 3] = static_cast<char>(255);
    }
  f->preview = std::move(small);
}

}  // namespace maptool
