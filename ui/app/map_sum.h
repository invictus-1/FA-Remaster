// A sum of what of a map the simulation plays on, noted in a replay's header (Options.RemasterMapSum) so that a replay
// opened after the map was changed says so. Ours, not the original's.
#pragma once
#include <string>

namespace moho {
class Vfs;
namespace ui {

// The .scmap's heights, ground types, water and props, and its save and script files, as "1:" and sixteen hex digits;
// "" when the map cannot be read. The map's textures, decals and light are left out: a map with a new look alone plays
// the same. Any thread.
std::string MapSum(const Vfs& vfs, const std::string& map, const std::string& save, const std::string& script);

}  // namespace ui
}  // namespace moho
