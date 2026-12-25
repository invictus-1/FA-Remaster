// game_points.h - models of ours that hold points of the game's own (ours; Chris 2026-12-24: the points come from the player's own
// files). In the packs such an .scm keeps its name, but begins with "FARPART1": every point that lies on a point of the game's
// model of the same unit (or on one of a part of the game's that was moved, turned or sized as a whole) is a number into that model
// and the difference of the bits, so is every bone against the game's bone of its name, and every triangle that is the game's is a
// number into the game's. It is put together again whenever it is read: nothing is written to the player's disk. The layout, and the side
// that makes such files: ui/tools/game_models.py.
#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/vfs.h"

namespace moho::ui {

struct PointsBase {  // one of the game's models such a file needs
  std::string path;  // "/units/uel0201/uel0201_lod0.scm"
  uint32_t size = 0, crc = 0;
};

// The whole file; nothing, and why, when `made` is damaged or a base is missing. `read` gives a base's bytes ("" when there is none such).
std::optional<std::string> FillPoints(std::string_view made, const std::function<std::string(const PointsBase&)>& read, std::string* why);

// From here on `vfs` gives such files whole.
void FillPointsIn(Vfs* vfs);

// The units below `root` (<root>/<ID>/export/moho64/game_points.txt lists what a unit needs: "size crc path" on each line) whose
// models cannot be put together from this game's files, in lower case: MountRemasters leaves them out, the game's own are drawn.
std::vector<std::string> UnitsWithoutPoints(const Vfs& vfs, const std::string& root);

}  // namespace moho::ui
