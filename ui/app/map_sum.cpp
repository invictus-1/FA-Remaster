#include "app/map_sum.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "core/vfs.h"
#include "sim/terrain.h"

namespace moho::ui {
namespace {

struct Sum {
  uint64_t value = 0x9ae16a3b2f90404full;
  void Word(uint64_t w) {
    value = (value ^ w) * 0x9fb21c651e98df25ull;
    value ^= value >> 32;
  }
  void Bytes(const void* data, size_t size) {
    Word(size);
    const char* at = static_cast<const char*>(data);
    for (; size >= 8; at += 8, size -= 8) {
      uint64_t w;
      std::memcpy(&w, at, 8);
      Word(w);
    }
    uint64_t rest = 0;
    std::memcpy(&rest, at, size);
    Word(rest);
  }
  void Text(const std::string& s) { Bytes(s.data(), s.size()); }
};

}  // namespace

std::string MapSum(const Vfs& vfs, const std::string& map, const std::string& save, const std::string& script) {
  const auto data = vfs.ReadFile(map);
  TerrainMap terrain;
  std::string error;
  if (!data || !terrain.Load(*data, &error)) return "";
  Sum sum;
  const int w = terrain.width(), h = terrain.height();
  sum.Word(static_cast<uint64_t>(w)), sum.Word(static_cast<uint64_t>(h));
  const float numbers[5] = {terrain.heightScale(), terrain.hasWater ? 1.0f : 0.0f, terrain.waterElevation, terrain.waterElevationDeep,
                            terrain.waterElevationAbyss};
  sum.Bytes(numbers, sizeof numbers);
  for (int z = 0; z <= h; ++z) sum.Bytes(terrain.heightRow(z), static_cast<size_t>(w + 1) * sizeof(uint16_t));
  std::string types(static_cast<size_t>(w), '\0');
  for (int z = 0; z < h; ++z) {
    for (int x = 0; x < w; ++x) types[static_cast<size_t>(x)] = static_cast<char>(terrain.TerrainType(x, z));
    sum.Text(types);
  }
  for (const TerrainMap::MapProp& p : terrain.props) {
    sum.Text(p.blueprint);
    const float at[6] = {p.position.x, p.position.y, p.position.z, p.scale.x, p.scale.y, p.scale.z};
    sum.Bytes(at, sizeof at), sum.Bytes(p.rotation, sizeof p.rotation);
  }
  for (const std::string& file : {save, script}) sum.Text(file.empty() ? std::string() : vfs.ReadFile(file).value_or(""));
  char text[24];
  std::snprintf(text, sizeof text, "1:%016llx", static_cast<unsigned long long>(sum.value));
  return text;
}

bool IsMapSum(const std::string& text) {
  return text.size() == 18 && text.compare(0, 2, "1:") == 0 && text.find_first_not_of("0123456789abcdef", 2) == std::string::npos;
}

}  // namespace moho::ui
