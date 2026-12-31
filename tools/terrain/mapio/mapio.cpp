#include "mapio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>

#include "core/hostfs.h"
#include "sim/map_check.h"
#include "sim/new_map.h"
#include "sim/terrain.h"

namespace terrain {
namespace {

uint8_t Byte(double v) { return static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

// A 32-bit .dds of size x size, its colours (0xaarrggbb) by at(x, z): the engine's head, our texels behind its 128 bytes.
template <class At>
std::string Picture(int size, const At& at) {
  std::string s = moho::PlainDds(size, size, 0);
  for (size_t z = 0, p = 128; z < static_cast<size_t>(size); ++z)
    for (size_t x = 0; x < static_cast<size_t>(size); ++x, p += 4) {
      const uint32_t c = at(x, z);
      for (int k = 0; k < 4; ++k) s[p + k] = static_cast<char>(c >> (8 * k));
    }
  return s;
}

uint32_t Argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) { return uint32_t{a} << 24 | uint32_t{r} << 16 | uint32_t{g} << 8 | b; }

// The ground's height anywhere, as the game interpolates it
float HeightAt(const GameMap& m, double x, double z) {
  const int ix = std::clamp(static_cast<int>(x), 0, m.cells - 1), iz = std::clamp(static_cast<int>(z), 0, m.cells - 1);
  const double u = std::clamp(x - ix, 0.0, 1.0), v = std::clamp(z - iz, 0.0, 1.0);
  const float* p = &m.heights[static_cast<size_t>(iz) * (m.cells + 1) + ix];
  return static_cast<float>((p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[m.cells + 1] * (1 - u) + p[m.cells + 2] * u) * v);
}

// The renderer's fine normals: x in the alpha, z in the green (terrain.cpp, "stored"), -1..1 as 0..255
uint32_t NormalTexel(double nx, double nz) { return Argb(Byte((nx + 1) * 127.5), 128, Byte((nz + 1) * 127.5), 128); }

bool Fits(const GameMap& m, std::string* why) {
  if (m.cells != 256 && m.cells != 512 && m.cells != 1024 && m.cells != 2048) return *why = "a map has 256, 512, 1024 or 2048 cells", false;
  if (m.heights.size() != static_cast<size_t>(m.cells + 1) * (m.cells + 1)) return *why = "the heights are not (cells + 1) x (cells + 1)", false;
  for (float h : m.heights)
    if (!(h > -1.0f / 256 && h < 65535.5f / 128)) return *why = "a height lies outside 0 to 511.99 (or is no number)", false;
  if (!std::isfinite(m.water)) return *why = "the water's level is no number", false;
  if (m.ground.size() != 9) return *why = "a map has nine ground layers", false;
  for (const Ground& g : m.ground)
    if (g.name.empty() || g.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != g.name.npos || !(g.scale > 0))
      return *why = "a ground layer has no good name (a-z, 0-9, _) or repeat", false;
  auto square = [](int n) { return static_cast<size_t>(n) * static_cast<size_t>(n); };
  if (m.maskSize < 0 || m.maskSize > 8192 || m.normalSize < 0 || m.normalSize > 8192) return *why = "a picture is larger than 8192", false;
  for (const auto& k : m.masks)
    if (!k.empty() && (m.maskSize == 0 || k.size() != square(m.maskSize))) return *why = "a mask is not maskSize x maskSize", false;
  if (m.nx.size() != m.nz.size() || (!m.nx.empty() && (m.normalSize == 0 || m.nx.size() != square(m.normalSize)))) return *why = "the normals are not normalSize x normalSize", false;
  for (size_t i = 0; i < m.nx.size(); ++i)
    if (!(m.nx[i] * m.nx[i] + m.nz[i] * m.nz[i] <= 1.0001f)) return *why = "a normal is longer than 1 (or no number)", false;
  const size_t water = square(GameMap::kWaterSize);
  if (m.waterRed.size() != m.waterGreen.size() || m.waterRed.size() != m.waterAlpha.size() || (!m.waterRed.empty() && m.waterRed.size() != water))
    return *why = "the water map is not three pictures of 1024 x 1024", false;
  return true;
}

}  // namespace

std::vector<Ground> DefaultGround() {
  return {{"rock_pale", 32, 0x7d7971, "tx_rock_pale", "hard"},
          {"rock", 26, 0x6a5e50, "tx_rock", "hard"},
          {"scree", 7, 0x757169, "tx_scree", "dirt+hard"},
          {"pebbles", 5, 0x6f6b62, "tx_pebbles", "dirt+hard"},
          {"sand", 8, 0x948870, "tx_sand", "sand"},
          {"forest_floor", 6, 0x423b26, "tx_forest_floor", "dirt"},
          {"grass_dry", 7, 0x686243, "tx_grass_dry", "grass"},
          {"grass", 10, 0x4c5532, "tx_grass", "grass"},
          {"snow", 10, 0xbabfc7, "setonsr_snow", "snow"}};
}

bool WriteGameMap(const std::string& mapsFolder, const GameMap& m, std::string* why) {
  if (!Fits(m, why)) return false;
  moho::ScmapFile f = moho::EmptyMap(m.cells, 0, m.water);
  for (size_t i = 0; i < m.heights.size(); ++i) f.heights[i] = static_cast<uint16_t>(std::clamp(std::lround(double{m.heights[i]} * 128), 0L, 65535L));
  f.shader = "TTerrainXP";  // (the one that lays strata 5 to 8 too)

  const std::string env = "/maps/" + m.name + "/env/layers/";
  for (size_t i = 0; i < 9; ++i) {
    f.albedo[i] = {env + m.ground[i].name + "_albedo.dds", m.ground[i].scale};
    f.normal[i] = {env + m.ground[i].name + "_normal.dds", m.ground[i].scale};
  }
  f.albedo[9] = {"", 128};  // (no map-wide picture over them)

  // Strata 1 to 4 in the first picture's red, green, blue, alpha; 5 to 8 in the second's. The shader takes 2 v - 1, so 128 already shows
  // nothing; but the original's formula lays a layer's normals by the raw v (creased ground in the Original look). So a texel is 0 where it
  // and its eight neighbours are "none", and 128 beside a layer, where 0 would pull the blend between two texels down.
  // Bare rock is the exception: its own relief, read from above and so drawn out down a wall, is hard flakes at full strength there. "None"
  // is 128 times the rock's share of the ground: the soft layers that are not there calm it. (By 2 v - 1 a 128 is still 1 / 255 of the layer: not to be seen.)
  const int masks = m.maskSize ? m.maskSize : 4;
  auto stored = [&](int layer, size_t i, size_t j) {  // (layer 0 to 7: the strata 1 to 8)
    const auto& mask = m.masks[layer];
    return mask.empty() ? uint8_t{0} : static_cast<uint8_t>(128 + (mask[j * masks + i] * 127 + 127) / 255);
  };
  auto rock = [&](size_t x, size_t z) {
    double share = m.ground[0].kind == "hard";
    for (int k = 0; k < 8; ++k) share += ((m.ground[k + 1].kind == "hard") - share) * (stored(k, x, z) > 128 ? 2 * stored(k, x, z) - 255 : 0) / 255;
    return share;
  };
  for (int half = 0; half < 2; ++half)
    (half ? f.maskHigh : f.maskLow) = Picture(masks, [&](size_t x, size_t z) {
      const auto calm = static_cast<uint8_t>(128 * rock(x, z) + 0.5);
      auto share = [&](int k) -> uint8_t {
        const int layer = half * 4 + k;
        const uint8_t v = stored(layer, x, z);
        if (v > 128) return v;
        const size_t last = static_cast<size_t>(masks) - 1;
        for (size_t j = z ? z - 1 : 0; j <= std::min(z + 1, last); ++j)
          for (size_t i = x ? x - 1 : 0; i <= std::min(x + 1, last); ++i)
            if (stored(layer, i, j) > 128) return 128;
        return calm;
      };
      return Argb(share(3), share(0), share(1), share(2));
    });

  if (!m.nx.empty()) {
    f.normalMaps = {Picture(m.normalSize, [&](size_t x, size_t z) { return NormalTexel(m.nx[z * m.normalSize + x], m.nz[z * m.normalSize + x]); })};
  } else {
    f.normalMaps = {Picture(m.cells, [&](size_t x, size_t z) {  // (a texel's middle is a cell's: the slope there is the cell's own)
      const float* p = &m.heights[z * (m.cells + 1) + x];
      const double a = p[0], b = p[1], c = p[m.cells + 1], d = p[m.cells + 2], dx = (b + d - a - c) / 2, dz = (c + d - a - b) / 2, l = std::sqrt(dx * dx + dz * dz + 1);
      return NormalTexel(-dx / l, -dz / l);
    })};
  }

  if (m.water >= 0) {
    constexpr int n = GameMap::kWaterSize;
    f.waterMaps = {Picture(n, [&](size_t x, size_t z) {
      const size_t i = z * n + x;
      if (!m.waterRed.empty()) return Argb(m.waterAlpha[i], m.waterRed[i], m.waterGreen[i], 0);
      const double cell = static_cast<double>(m.cells) / n, depth = m.water - HeightAt(m, (x + 0.5) * cell, (z + 0.5) * cell);
      return Argb(depth > 0 ? 0 : 255, Byte(255 * std::clamp(0.35 + depth / 4, 0.35, 1.0)), Byte(255 * std::clamp(depth / 15, 0.0, 1.0)), 0);
    })};
    // (the four moving wave pictures of the plain look, which the modern look's sea does not use: the game's own by name, long and short)
    f.waveRepeat = {0.08f, 0.01f, 0.06f, 0.5f};
    f.waves = {{{{0, 0.01f}, "/textures/engine/waves.dds"}, {{-0.08f, 0.05f}, "/textures/engine/waves.dds"},
                {{0.002f, 0.015f}, "/textures/engine/waves001.dds"}, {{0.005f, 0.005f}, "/textures/engine/waves001.dds"}}};
  }

  // the lobby's picture: the ground from above, lit from the north-west, by its topmost layers' colours
  f.preview = Picture(256, [&](size_t px, size_t pz) {
    const double x = (px + 0.5) * m.cells / 256, z = (pz + 0.5) * m.cells / 256, h = HeightAt(m, x, z), e = m.cells / 256.0;
    if (h < m.water) return Argb(255, 20, Byte(90 - 3 * std::min(m.water - h, 20.0)), Byte(120 - 3 * std::min(m.water - h, 20.0)));
    double c[3];
    for (int k = 0; k < 3; ++k) c[k] = m.ground[0].rgb >> (16 - 8 * k) & 255;
    for (int layer = 1; layer < 9; ++layer) {
      const auto& mask = m.masks[layer - 1];
      if (mask.empty()) continue;
      const double share = mask[static_cast<size_t>((pz + 0.5) * m.maskSize / 256) * m.maskSize + static_cast<size_t>((px + 0.5) * m.maskSize / 256)] / 255.0;
      for (int k = 0; k < 3; ++k) c[k] += ((m.ground[layer].rgb >> (16 - 8 * k) & 255) - c[k]) * share;
    }
    const double light = std::clamp(1.2 + 0.6 * ((HeightAt(m, x + e, z) - h) + (HeightAt(m, x, z + e) - h)) / e, 0.4, 1.9);
    return Argb(255, Byte(c[0] * light), Byte(c[1] * light), Byte(c[2] * light));
  });

  moho::NewMap n;
  n.name = m.name, n.title = m.title.empty() ? m.name : m.title, n.description = m.description;
  for (auto [from, to] : {std::pair(&m.starts, &n.starts), std::pair(&m.mass, &n.mass), std::pair(&m.hydrocarbon, &n.hydrocarbon)})
    for (GameMap::Point p : *from) to->push_back({p.x, p.z});
  if (!moho::WriteMap(mapsFolder, n, f, why)) return false;

  const std::filesystem::path folder = std::filesystem::path(std::u8string(mapsFolder.begin(), mapsFolder.end())) / m.name / "env" / "layers";
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  for (const Ground& g : m.ground) {
    const std::string base = mapsFolder + "/" + m.name + "/env/layers/" + g.name;
    if (!moho::hostfs::WriteFile(base + "_albedo.dds", moho::PlainDds(4, 4, 0xff000000 | g.rgb)) ||
        !moho::hostfs::WriteFile(base + "_normal.dds", moho::PlainDds(4, 4, 0x80808080)))
      return *why = "the ground layers' stand-in pictures cannot be written", false;
  }
  return true;
}

bool CheckGameMap(const std::string& mapsFolder, const std::string& name, MapReport* report, std::string* why) {
  const std::string base = mapsFolder + "/" + name + "/" + name;
  const std::optional<std::string> file = moho::hostfs::ReadFile(base + ".scmap"), save = moho::hostfs::ReadFile(base + "_save.lua");
  if (!file || !save) return *why = "there is no such map", false;
  moho::TerrainMap map;
  if (!map.Load(*file, why)) return false;
  bool blocking[256] = {};
  blocking[9] = blocking[230] = true;
  const moho::MapCheck c = moho::CheckMap(map, blocking, moho::MarkersOf(*save));

  MapReport r;
  r.cells = map.width();
  const int w = c.width, h = c.height;
  const auto [low, high] = std::minmax_element(map.heightData(), map.heightData() + static_cast<size_t>(w + 1) * (h + 1));
  r.lowest = *low * map.heightScale(), r.highest = *high * map.heightScale();
  r.heights.assign(map.heightData(), map.heightData() + static_cast<size_t>(w + 1) * (h + 1));
  std::vector<uint8_t> dry(c.ways.size());  // 1 dry, 2 dry and crossable
  size_t count[4] = {}, drys = 0, cross = 0, largest = 0;
  for (int z = 0; z < h; ++z)
    for (int x = 0; x < w; ++x) {
      const size_t i = static_cast<size_t>(z) * w + x;
      for (int k = 0; k < 4; ++k) count[k] += c.ways[i] >> k & 1;
      const float under = std::min({map.HeightAt(x, z), map.HeightAt(x + 1, z), map.HeightAt(x, z + 1), map.HeightAt(x + 1, z + 1)});
      if (map.hasWater && under < map.waterElevation) continue;
      ++drys, dry[i] = 1;
      if (c.ways[i] & moho::kWayLand) ++cross, dry[i] = 2;
    }
  std::vector<size_t> open;
  for (size_t first = 0; first < dry.size(); ++first) {
    if (dry[first] != 2) continue;
    size_t piece = 0;
    dry[first] = 3, open.assign(1, first);
    while (!open.empty()) {
      const size_t at = open.back();
      open.pop_back(), ++piece;
      const size_t x = at % w, z = at / w;
      auto go = [&](bool inside, size_t next) {
        if (inside && dry[next] == 2) dry[next] = 3, open.push_back(next);
      };
      go(x > 0, at - 1), go(x + 1 < static_cast<size_t>(w), at + 1), go(z > 0, at - w), go(z + 1 < static_cast<size_t>(h), at + w);
    }
    largest = std::max(largest, piece);
  }
  const double all = static_cast<double>(c.ways.size()) / 100, land = std::max<double>(static_cast<double>(drys), 1) / 100;
  r.land = count[0] / all, r.amphibious = count[1] / all, r.hover = count[2] / all, r.naval = count[3] / all;
  r.dry = drys / all, r.dryCrossable = cross / land, r.largestPiece = largest / land;
  for (const moho::MapCheck::Finding& f : c.findings) {
    char at[64];
    snprintf(at, sizeof at, "%s (%.1f, %.1f) ", f.fault ? "FAULT" : "note", f.x, f.z);
    r.faults += f.fault, r.findings.push_back(at + f.text);
  }
  *report = r;
  return true;
}

}  // namespace terrain
