// find_game.h - where a player's copy finds FAF and Forged Alliance on Linux and Mac (ours).
//
// An installed copy (main.cpp, `installed`) plays with the player's own files: FAF's folder, and the game's folder that
// FAF's fa_path.lua names. On Windows that is enough. Elsewhere three things differ, and this file answers them:
//   FAF's folder       ~/.faforever, where FAF's client keeps everything there; a ~ or $HOME in install.cfg is understood.
//   fa_path.lua        FAF can write its paths without the home folder in front ("/.local/share/Steam/..."), and a file
//                      made by a Windows copy names a drive. The folder is then looked for below the home folder, and
//                      last in Steam's libraries. FAF's file stays as it is: the caller lets the path as FAF wrote it
//                      stand for the folder found (`maps`, for hostfs::MapPrefix).
//   the player's maps  custom_vault_path in the same file, with the same fault of the home folder left out.
// Plain functions that are given the home folder, so a test can make one up (ui/tests/find_game_test.cpp). They only
// read. For a game with FAF Steam is asked only when fa_path.lua is there: without it no game was ever opened in FAF,
// and its own game files are missing as well. FindGame is not called on Windows.
//
// WITHOUT FAF (Chris, 2026-12-22) the game's folder is all that is needed: FindPlainGame, on every system.
#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace moho::ui {

struct FoundGame {
  std::string faf;                                         // FAF's folder
  std::string fafHow;                                      // "" or why that folder is not the one named (replaydata)
  std::string game;                                        // Forged Alliance's folder on this PC ("": not found)
  std::string how;                                         // how it was found, for the log
  std::vector<std::pair<std::string, std::string>> maps;   // (a path as fa_path.lua writes it, the folder it stands for)
  std::string problem;                                     // why the program cannot start, for the player ("": it can)
};

// FAF's folder where install.cfg names none.
std::string DefaultFafFolder(const std::string& home);

// `path` with a leading ~ or $HOME (also ${HOME}) replaced.
std::string WithHome(const std::string& path, const std::string& home);

// The text a plain line `name = "..."` of `lua` gives ('...' and [[...]] too). The file is never run: FAF's has plain
// lines only. False when no line does.
bool ReadLuaPath(std::string_view lua, std::string_view name, std::string* out);

// The library folders that Steam's libraryfolders.vdf names, in its order.
std::vector<std::string> LibrariesIn(std::string_view vdf);

// The folders of every Steam library of this player: Steam itself, as a Flatpak, as a Snap, and what their
// libraryfolders.vdf names. `dataHome`: $XDG_DATA_HOME ("": ~/.local/share).
std::vector<std::string> SteamLibraries(const std::string& home, const std::string& dataHome);

// All of it. `faf`: the folder install.cfg names ("": the default).
FoundGame FindGame(const std::string& faf, const std::string& home, const std::string& dataHome);

// Forged Alliance's folder for a game without FAF: the one install.cfg names (`named`), else the one FAF's fa_path.lua
// names, else the first Steam library that has it. "" in `game`: none; `how`: how it was found, for the log.
struct PlainGame {
  std::string game;
  std::string how;
};
PlainGame FindPlainGame(const std::string& named, const std::string& faf, const std::string& home, const std::vector<std::string>& libraries);

// The Steam libraries on Windows: Steam's folder as the registry names it, its usual one, and their libraryfolders.vdf.
std::vector<std::string> WindowsSteamLibraries(const std::vector<std::string>& steams);

// install.cfg's lines `name = value` (# begins a comment); values may stand in quotes. The last of a name counts.
struct InstallConfig {
  std::string faf;    // FAF's folder ("": the default)
  std::string game;   // Forged Alliance's folder, for a game without FAF ("": look for it)
  std::string files;  // "faf" / "plain", the player's choice; "": FAF where it is there or `faf` names its folder, else without
};
InstallConfig ReadInstallConfig(std::string_view text);

}  // namespace moho::ui
