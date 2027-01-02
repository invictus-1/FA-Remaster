// Replay files (.SCFAReplay): the header holds everything needed to start the same session
// (map, mods, scenario info with lobby options, the armies' player options, the random seed);
// the command stream follows.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "script/lua.hpp"

namespace moho {
class Vfs;

struct ReplayHeader {
  std::string version;  // "Supreme Commander v1.50.3839"
  std::string replayVersion;
  std::string map;      // "/maps/SCMP_009/SCMP_009.scmap"
  std::string mods;     // serialized Lua values (see PushSerializedLua)
  std::string scenario; // (without the note `mapSum` is: what plays the replay gets the options the game had)
  std::string mapSum;   // Options.RemasterMapSum: a sum of the map the game was played on (the interface host writes and
                        // compares it), "" without one
  struct Source {
    std::string name;
    int32_t pausesAllowed = -1;  // source+0x20: pauses it may request (-1 = unlimited) (command_stream.md 2)
  };
  std::vector<Source> sources;
  bool cheats = false;
  struct Army {
    std::string options;  // serialized Lua table: the army's player options
    std::vector<int> sources;  // the command sources allowed to command it (army+0x130); u8 list ending in 0xFF
    int source = 255;     // the first of them, 255 = none
  };
  std::vector<Army> armies;
  uint32_t seed = 0;
  size_t streamOffset = 0;
};

std::optional<ReplayHeader> ReadReplayHeader(const std::string& data, std::string* error);

// Push the Lua value serialized in `blob` (the engine's format: 0 float, 1 string, 2 nil,
// 3 bool, 4 table start ... 5 table end). Returns false if the blob is malformed.
bool PushSerializedLua(lua_State* L, const std::string& blob);

// The mark a game played with this engine's script fixes (Sim::fixes, docs/deviations.md) leaves in its replay:
// Options.RemasterFixes = "on" in the scenario info of the header (the interface host writes it,
// GameSession::StartReplayFile; the original ignores option keys it does not know). True when `scenario` (as
// the header holds it, serialized) carries it.
bool ScenarioMarksFixes(const std::string& scenario);

// The simulation order a game was launched with (docs/parallel-mode.md 5), in the scenario info of the header (the
// host's launch writes it, the same on every client; the replay keeps it): Options.RemasterSimOrder = "parallel" or
// "original", and Options.RemasterSimOrderVersion, an integer. 1 for "parallel"; 0 for "original", a missing field
// or anything else (every recording of the original, every FAF replay). *version: the version, 0 when missing.
int ScenarioSimOrder(const std::string& scenario, int* version);

// Options.RemasterOrdersAfterDefeat = "on" in the scenario info of the header (Chris, 2026-11-13: units he spawned
// for his own army after its defeat took no orders): with cheats on, a defeated army's units take orders. The host's
// launch writes it with a game that has cheats on, and the replay keeps it. False for a missing field or anything
// else (every recording of the original, every FAF replay): the original's refusal (Sim::OkayToMessWith 0x747320).
bool ScenarioOrdersAfterDefeat(const std::string& scenario);
// Options.RemasterPathWork = "fast": paths for a big group answered sooner (HPathTables::ArmyWork). A missing field (the
// original's recordings, our games before the rule) means the original's work per beat.
bool ScenarioFastPaths(const std::string& scenario);
// Options.RemasterFreeCap = "walls_storage": walls and the storages for mass and energy count nothing against an army's
// unit cap (CapCostOf). Ours, a choice of the lobby; a missing field: what their blueprints say, as the original.
bool ScenarioFreeCap(const std::string& scenario);
// Options.RemasterThinkApart = "teams": the computer players of a mod with a think.lua think apart, one script state a team,
// from three teams on and at most four states (sim/think.cpp, ThinkSpacesFor: the word stands for these numbers). "teams2": from
// two teams on, and the beat's path searches run at the same time as the thinking (ThinkRun). A missing field: in the match's own
// state, as in every game before. 0, 1 or 2.
int ScenarioThinkApart(const std::string& scenario);

// The FAF game version a session plays by (engine-ref/specs/faf3840.md): the number at the end of the header's
// version line, "Supreme Commander v1.50.3839" -> 3839 (VCR_CreateReplay 0x876190 writes the exe's own, 0x87612c;
// FAF 3840's exe is the same build with 0xf00 there). This engine knows the rules of three: 3839 (everything was read
// from it) and 3840 (a hotfix of the exe only: repairs of shields, aircraft leaving a platform, shells under the map,
// the replay client's command sources). Of 3841 (FAF, 2026-11-13) it knows the one rule of the simulation its exe changed:
// a shell outside the map meets the ground there (combat's CheckCollision). Sim::gameVersion keeps the one a session plays by.
constexpr int kGameVersion3839 = 3839, kGameVersion3840 = 3840, kGameVersion3841 = 3841;
// The stock game's own number (its last patch, Steam's files): a game made here without FAF (PlainGameFiles) says so in
// its header. It plays by 3839's rules: that exe is this one with FAF's repairs, and 3840's belong to FAF's scripts.
constexpr int kGameVersion3599 = 3599;
// The version a NEW game is made with, written into its header (SessionFromGameConfig / SessionFromSinglePlayerInfo)
// so that its replay plays by the same rules. The single switch for new games: 3840 (Chris, 2026-11-04: its changes
// are all repairs). MOHO64_GAME_VERSION=3839 | 3840 | 3841 overrides it (and, in Sim::Start, the version of any session, a
// replay's too: for tests).
constexpr int kNewGameVersion = kGameVersion3840;
// The number at the end of a header's version line; 0 when it has none.
int HeaderGameVersion(const std::string& versionLine);
// The version line of a header made by this engine for a game of `version`.
std::string GameVersionLine(int version);
// kNewGameVersion, or what SetNewGameVersion was told, or MOHO64_GAME_VERSION when it names a version.
int NewGameVersion();
// The version new games are made with from here on: a host that has mounted the plain game's files says
// kGameVersion3599, once, before it makes its first script state. Another number than the three above changes nothing.
void SetNewGameVersion(int version);
// The mounted files are the plain game's: no FAF among them (its /lua/version.lua is not there).
bool PlainGameFiles(const Vfs& vfs);
// Of a set of files without FAF: whether its scripts are the original game's (six large files by their length), not those
// of a mod that brings a whole set of its own. The plain repairs are for the original's scripts alone.
bool OriginalScripts(const Vfs& vfs);

}  // namespace moho
