// stock_builds.h - a map's blueprints that are made on the player's PC (ours; Chris 2026-12-16).
//
// Some of our maps' props are the game's own props with our models on them: their blueprints are the player's files
// (env.nx2 / env.scd) with a few fields of ours. Those blueprints are not ours to give away, so a map's pack leaves
// them out and brings STOCK_BUILDS.json instead, which says for each one which file of the game it starts from and
// what is changed (ui/tools/package.py checks it when packing):
//   {"files": {"<path below the map>.bp": {"base": "/env/.../x_prop.bp",
//                                          "set": {"Display.Mesh.LODs": [...], "SizeY": 1.17},  (a field replaced whole)
//                                          "unset": ["CollisionOffsetX"]}}}
// The blueprint is made by changing those fields in the base's text, so all the rest stays as the player's game has
// it, word for word; it is held in memory (Vfs::MountMemoryFile) and made anew at every start, so it follows an update
// of the player's game files. A blueprint that is there as a file (the lab's own copies) is left alone.
#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "core/vfs.h"

namespace moho::ui {

struct StockBuild {
  std::string path;  // "/maps/setons_r/env/trees2/pine06_prop.bp"
  std::string text;
};

// One blueprint's text: `base` with the fields of `recipe` (the JSON object with "set" and "unset") changed. False with
// `why` when the base is no plain blueprint, or the recipe asks for what cannot be done.
bool BuildStockBlueprint(std::string_view base, std::string_view recipe, std::string* out, std::string* why);

// Every blueprint the maps under /maps ask for, made from the files mounted now. `all`: those too that are there as
// files (for the comparison with the lab's own, ui/tests/stock_builds_test.cpp). What could not be made is said in the log
// and counted in `failed`.
std::vector<StockBuild> MakeStockBuilds(const Vfs& vfs, bool all, int* failed);

// Puts them in the file system. After the maps are mounted, before anything lists or reads a map's blueprints.
void MountStockBuilds(const std::vector<StockBuild>& builds, Vfs* vfs);

}  // namespace moho::ui
