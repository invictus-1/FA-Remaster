// stock_pictures.h - the remastered effects' pictures that begin with one of the game's own, made on the player's PC (ours,
// 2026-12-24).
//
// Such a picture (a glow of the game's drawn larger and cleaner, a flame in sixteen steps from its one picture) is not ours to
// give away, so a pack leaves it out and brings /remastered/stock_pictures.json, which says how each is made:
//   {"pictures": {"textures/particles/aeonrm/glow_01.dds": {"from": "/textures/particles/glow_01.dds", "format": "rgba8",
//                 "mips": 9, "steps": [["radial", 256], ["match"]]}}}
// The steps (effect_cards.h): ["enlarge", wrap 0 or 1] twice or four times by its size; ["detail", strength]; ["match"] as bright
// as the game's; ["radial", side]; ["column", side]; ["ramp"]; ["smaller", most]; ["flow", swirl, wander, detail, run, jagged];
// ["light", factor] the colours times that.
// "faf": true: only for a game with FAF. "seed": a number for the noise (without it: from the picture's name).
// They are made at the first start, on several threads (650 of them: about 13 s on 8), and kept in the player's folder. Each file
// holds, in its header's spare bytes, what it was made from: made anew only when the game's picture, the recipe or the maker changed.
#pragma once
#include <functional>
#include <string>

#include "core/vfs.h"

namespace moho::ui {

struct StockPictures {
  std::string folder;  // to be mounted at /remastered; empty when there is nothing to mount
  int made = 0, kept = 0, there = 0, without = 0, failed = 0;
};

// `store`: the folder they are kept in; those of a game with FAF and without lie apart. `progress` is called from this thread,
// again and again while any are being made: how many are done, of how many to be made.
StockPictures MakeStockPictures(const Vfs& vfs, const std::string& store, bool faf, const std::function<void(int done, int all)>& progress);

}  // namespace moho::ui
