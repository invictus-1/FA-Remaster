// stock_pictures.h - the remastered effects' pictures that begin with one of the game's own, made on the player's PC (ours,
// 2026-12-24).
//
// Such a picture (a glow of the game's drawn larger and cleaner, a flame in sixteen steps from its one picture) is not ours to
// give away, so a pack leaves it out and brings /remastered/stock_pictures.json, which says how each is made:
//   {"pictures": {"textures/particles/aeonrm/glow_01.dds": {"from": "/textures/particles/glow_01.dds", "format": "rgba8",
//                 "mips": 9, "steps": [["radial", 256], ["match"]]}}}
// The steps (effect_cards.h), each with its numbers:
//   ["enlarge", 1 = it repeats] twice or four times by its size; ["detail", strength]; ["match"] as bright as the game's;
//   ["radial", side]; ["column", side]; ["ramp"]; ["smaller", most]; ["flow", swirl, wander, detail, run, 1 = lightning];
//   ["size", w, h, "cubic" or none]; ["times", 2]; ["blur", s]; ["sharpen", s, share, least]; ["matchcolour"]; ["alpha", factor];
//   ["strands", gain, strength, from, over, alpha below, angle, the right half's]; ["flowlines", the same five, reach, blur];
//   ["tint", hue, sat, sat gain, value gain, share]; ["hue", the same four, from, keep, limit, sat extra];
//   ["contrail", side]; ["beam"]; ["trail"]; ["merge", ours or "", r, g, b, a]; ["relief", gain, ours, ours for the alpha];
//   ["scorch" or "scorchrelief", our ground, our height, down, right, 1 = a bowl, 1 = by its densest point].
// "Ours" are pictures of our own that lie below /remastered/maker. "sizes": ["weighed"], ["held", share] or ["game", factor, cells]:
// how the smaller sizes keep their light (cards::Sizes).
// "faf": true: only for a game with FAF. "seed": a number for the noise (without it: from the name of the game's).
// They are made at the first start, on several threads (777 of them: about 28 s on 8), and kept in the player's folder. Each file
// holds, in its header's spare bytes, what it was made from: made anew only when the game's picture, the recipe or the maker changed.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/vfs.h"

namespace moho::ui {

struct StockPictures {
  std::string folder;  // to be mounted at /remastered; empty when there is nothing to mount
  std::vector<std::pair<std::string, std::string>> unsaved;  // made but not written (a full disk): path and bytes, to be mounted from memory
  int made = 0, kept = 0, there = 0, without = 0, failed = 0;
  std::string damaged;  // the game's packed file ("textures.scd") that holds broken pictures, the one with the most of them; else empty
  int broken = 0;       // how many of the failed ones that file's damage cost
};

// `store`: the folder they are kept in; those of a game with FAF and without lie apart. `progress` is called from this thread,
// again and again while any are being made: how many are done, of how many to be made, and whether the disk has room to keep them.
StockPictures MakeStockPictures(const Vfs& vfs, const std::string& store, bool faf, const std::function<void(int done, int all, bool room)>& progress);

// Is there room in `store` (which need not be there yet) for this many more of them (about 0.6 MB each)? What cannot be asked counts as room.
bool RoomForPictures(const std::string& store, int pictures);

}  // namespace moho::ui
