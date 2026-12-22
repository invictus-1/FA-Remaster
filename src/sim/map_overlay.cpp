#include "sim/map_overlay.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

#include "core/hostfs.h"
#include "sim/navigation.h"
#include "sim/terrain.h"

namespace moho {
namespace {

// heights.bin, little-endian: the magic, u32 width, u32 height, the map's digest, u32 flags (1: inGame), u32 tiles; then
// per tile u16 x, u16 z and kTile x kTile i16, row by row (a vertex past the map's edge holds 0). Only changed tiles.
constexpr char kMagic[8] = {'F', 'A', 'H', 'G', 'T', '0', '1', 0};
constexpr int kTile = 32;
constexpr size_t kHead = 8 + 4 + 4 + 32 + 4 + 4, kTileBytes = 4 + kTile * kTile * 2;

void Put(std::string* s, uint32_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) s->push_back(static_cast<char>(v >> (8 * i)));
}
uint32_t Get(std::string_view s, size_t at, int bytes) {
  uint32_t v = 0;
  for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(static_cast<uint8_t>(s[at + i])) << (8 * i);
  return v;
}

}  // namespace

void MapOverlay::Begin(int width, int height, const uint16_t* heights) {
  width_ = width;
  height_ = height;
  const size_t n = static_cast<size_t>(width + 1) * (height + 1);
  base_.assign(heights, heights + n);
  difference_.assign(n, 0);
  protectedVertices.clear();
  inGame = false;
  std::string size;
  Put(&size, static_cast<uint32_t>(width), 4);
  Put(&size, static_cast<uint32_t>(height), 4);
  pack::Sha256 sha;
  sha.Add(size.data(), size.size());
  sha.Add(base_.data(), n * sizeof(uint16_t));
  map_ = sha.Done();
}

bool MapOverlay::Change(int x, int z, int difference) {
  if (!Inside(x, z)) return false;
  const size_t i = Index(x, z);
  if (i < protectedVertices.size() && protectedVertices[i]) return false;
  const int low = std::max(-32768, -static_cast<int>(base_[i])), high = std::min(32767, 65535 - static_cast<int>(base_[i]));
  difference_[i] = static_cast<int16_t>(std::clamp(difference, low, high));
  return true;
}

bool MapOverlay::empty() const {
  return std::all_of(difference_.begin(), difference_.end(), [](int16_t d) { return d == 0; });
}

bool MapOverlay::ReadHeights(const std::string& path, std::string* why) {
  const std::optional<std::string> file = hostfs::ReadFile(path);
  if (file) return ReadHeightsFrom(*file, why);
  *why = "the overlay cannot be read";
  return false;
}

bool MapOverlay::ReadHeightsFrom(std::string_view s, std::string* why) {
  const auto fail = [why](const char* text) {
    *why = text;
    return false;
  };
  if (s.size() < kHead || std::memcmp(s.data(), kMagic, sizeof kMagic) != 0) return fail("this is not a map overlay");
  if (Get(s, 8, 4) != static_cast<uint32_t>(width_) || Get(s, 12, 4) != static_cast<uint32_t>(height_) ||
      std::memcmp(s.data() + 16, map_.data(), map_.size()) != 0)
    return fail("the overlay was made for another map, or another version of it");
  const uint32_t flags = Get(s, 48, 4), tiles = Get(s, 52, 4);
  if (flags > 1 || (s.size() - kHead) / kTileBytes != tiles || (s.size() - kHead) % kTileBytes != 0)
    return fail("the overlay is damaged");
  std::vector<int16_t> read(difference_.size(), 0);
  for (uint32_t t = 0; t < tiles; ++t) {
    size_t at = kHead + t * kTileBytes;
    const int x0 = static_cast<int>(Get(s, at, 2)) * kTile, z0 = static_cast<int>(Get(s, at + 2, 2)) * kTile;
    at += 4;
    if (!Inside(x0, z0)) return fail("the overlay is damaged");
    for (int z = z0; z < z0 + kTile; ++z)
      for (int x = x0; x < x0 + kTile; ++x, at += 2) {
        const int d = static_cast<int16_t>(Get(s, at, 2));
        if (!d) continue;
        if (!Inside(x, z)) return fail("the overlay is damaged");
        const int sum = base_[Index(x, z)] + d;
        if (sum < 0 || sum > 65535) return fail("the overlay is damaged");
        read[Index(x, z)] = static_cast<int16_t>(d);
      }
  }
  difference_.swap(read);
  inGame = flags == 1;
  return true;
}

bool MapOverlay::WriteHeights(const std::string& path, std::string* why) const {
  std::string tiles;
  uint32_t count = 0;
  for (int z0 = 0; z0 <= height_; z0 += kTile)
    for (int x0 = 0; x0 <= width_; x0 += kTile) {
      bool any = false;
      for (int z = z0; !any && z < z0 + kTile; ++z)
        for (int x = x0; !any && x < x0 + kTile; ++x) any = Difference(x, z) != 0;
      if (!any) continue;
      ++count;
      Put(&tiles, static_cast<uint32_t>(x0 / kTile), 2);
      Put(&tiles, static_cast<uint32_t>(z0 / kTile), 2);
      for (int z = z0; z < z0 + kTile; ++z)
        for (int x = x0; x < x0 + kTile; ++x) Put(&tiles, static_cast<uint16_t>(Difference(x, z)), 2);
    }
  std::string s(kMagic, sizeof kMagic);
  Put(&s, static_cast<uint32_t>(width_), 4);
  Put(&s, static_cast<uint32_t>(height_), 4);
  s.append(reinterpret_cast<const char*>(map_.data()), map_.size());
  Put(&s, inGame ? 1 : 0, 4);
  Put(&s, count, 4);
  s += tiles;
  if (!hostfs::WriteFile(path + ".new", s, true) || !hostfs::RenameOver(path + ".new", path)) {
    *why = "the overlay cannot be written";
    return false;
  }
  return true;
}

std::vector<MapPlace> MapPlaces(const std::string& s) {
  std::vector<MapPlace> out;
  // `key`, then only blanks, quotes, brackets and "=", then `open`; the place after it, or npos
  const auto value = [&s](size_t at, const char* open) {
    at = s.find_first_not_of("'\"] \t=", at);
    const size_t n = std::strlen(open);
    if (at == s.npos || s.compare(at, n, open) != 0) return s.npos;
    return s.find_first_not_of(" \t(", at + n);
  };
  std::string type;
  for (size_t at = 0; (at = s.find_first_of("tpP", at)) != s.npos;) {
    if (at && (std::isalnum(static_cast<unsigned char>(s[at - 1])) || s[at - 1] == '_')) {
      ++at;
      continue;
    }
    if (s.compare(at, 4, "type") == 0) {  // ['type'] = STRING( 'Mass' ), type = 'uab1101',
      const size_t string = value(at + 4, "STRING");
      size_t from = string != s.npos ? string : s.find('=', at + 4);
      from = from == s.npos ? from : s.find_first_of("'\"\n", from);
      const size_t to = from == s.npos || s[from] == '\n' ? s.npos : s.find(s[from], from + 1);
      if (to != s.npos && to - from < 100) type = s.substr(from + 1, to - from - 1);
      at += 4;
    } else if (s.compare(at + 1, 7, "osition") == 0) {  // ['position'] = VECTOR3( x, y, z ), Position = { x, y, z },
      const bool unit = s[at] == 'P';
      const size_t from = value(at + 8, unit ? "{" : "VECTOR3");
      float x, y, z;
      if (from != s.npos && std::sscanf(s.c_str() + from, "%f , %f , %f", &x, &y, &z) == 3) {
        out.push_back({unit, type, x, z, {}});
        const size_t table = unit ? s.npos : s.rfind('{', at), end = table == s.npos ? s.npos : s.find_last_of("'\"", table);  // ['ARMY_1'] = {
        const size_t begin = end == s.npos || end == 0 || table - end > 12 ? s.npos : s.find_last_of("'\"", end - 1);
        if (begin != s.npos && end - begin < 100) out.back().name = s.substr(begin + 1, end - begin - 1);
      }
      at += 8;
    } else {
      ++at;
    }
  }
  return out;
}

void ProtectAround(const TerrainMap& map, float x, float z, float radius, std::vector<uint8_t>* vertices) {
  const int w = map.width(), h = map.height();
  if (!(x >= 0 && z >= 0 && x <= w && z <= h)) return;
  const int x0 = std::max(0, static_cast<int>(std::floor(x - radius))), x1 = std::min(w, static_cast<int>(std::ceil(x + radius)));
  const int z0 = std::max(0, static_cast<int>(std::floor(z - radius))), z1 = std::min(h, static_cast<int>(std::ceil(z + radius)));
  for (int j = z0; j <= z1; ++j)
    for (int i = x0; i <= x1; ++i) (*vertices)[static_cast<size_t>(j) * (w + 1) + i] = 1;
}

std::vector<uint8_t> WalkedVertices(const TerrainMap& map, const bool* blocking, int margin, int smallest) {
  const int w = map.width(), h = map.height();
  const size_t row = static_cast<size_t>(w) + 1;
  std::vector<uint8_t> out(row * (h + 1), 0);
  NamedFootprint fp;  // (the widest of /lua/footprints.lua's rules: one cell, the steepest slope, any depth)
  fp.sizeX = fp.sizeZ = 1;
  fp.caps = kLayerLand | kLayerSeabed;
  fp.maxSlope = 0.75f;
  fp.minWaterDepth = 0;
  fp.maxWaterDepth = 1e9f;
  const size_t cells = static_cast<size_t>(w) * h;
  std::vector<uint8_t> walked(cells, 0);  // 1: can be stood on, 2: and looked at below
  for (int z = 0; z < h; ++z)
    for (int x = 0; x < w; ++x) walked[static_cast<size_t>(z) * w + x] = MobileCheckCapsOf(map, fp, blocking, x, z) != 0;
  if (smallest > 1) {
    std::vector<size_t> piece;
    for (size_t first = 0; first < cells; ++first) {
      if (walked[first] != 1) continue;
      piece.assign(1, first);
      walked[first] = 2;
      for (size_t i = 0; i < piece.size(); ++i) {
        const int cx = static_cast<int>(piece[i] % w), cz = static_cast<int>(piece[i] / w);
        for (int z = std::max(0, cz - 1); z <= std::min(h - 1, cz + 1); ++z)
          for (int x = std::max(0, cx - 1); x <= std::min(w - 1, cx + 1); ++x) {
            const size_t n = static_cast<size_t>(z) * w + x;
            if (walked[n] != 1) continue;
            walked[n] = 2;
            piece.push_back(n);
          }
      }
      if (piece.size() < static_cast<size_t>(smallest))
        for (size_t n : piece) walked[n] = 0;
    }
  }
  for (int z = 0; z < h; ++z)
    for (int x = 0; x < w; ++x)
      if (walked[static_cast<size_t>(z) * w + x])
        out[z * row + x] = out[z * row + x + 1] = out[(z + 1) * row + x] = out[(z + 1) * row + x + 1] = 1;
  if (map.hasWater)
    for (int z = 0; z <= h; ++z)
      for (int x = 0; x <= w; ++x)
        if (map.HeightAt(x, z) <= map.waterElevation + 0.5f) out[z * row + x] = 1;
  // the margin, first along the rows, then along the columns
  if (margin > 0) {
    std::vector<uint8_t> wide(out.size(), 0);
    for (int z = 0; z <= h; ++z)
      for (int x = 0; x <= w; ++x)
        if (out[z * row + x])
          for (int i = std::max(0, x - margin); i <= std::min(w, x + margin); ++i) wide[z * row + i] = 1;
    std::fill(out.begin(), out.end(), uint8_t{0});
    for (int z = 0; z <= h; ++z)
      for (int x = 0; x <= w; ++x)
        if (wide[z * row + x])
          for (int j = std::max(0, z - margin); j <= std::min(h, z + margin); ++j) out[j * row + x] = 1;
  }
  return out;
}

}  // namespace moho
