// A running game as its interface's state sees it: the world interface provider the game script
// makes, the session's facts as functions (scenario, armies, focus army, economy, time), and the
// simulation's sync table after every beat.
//
// The facts come from the engine's view functions (sim/sim_view.h); the state's configuration
// names the simulation. Without one (the front end's state) the functions here are not registered
// and the front end's answers stay (no session, tick 0).
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"
#include "draw/draw.h"
#include "maui/host_call.h"
#include "script/script_handle.h"
#include "script/script_state.h"
#include "sim/replay.h"
#include "sim/session.h"
#include "sim/sim.h"
#include "sim/sim_view.h"
#include "sim/terrain.h"
#include "maui/world_source.h"
#include "user/bindings.h"
#include "user/keymap.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

Sim* TheSim(lua_State* L) { return UserState::From(L)->LiveSim(); }

void SetField(lua_State* L, const char* key, lua_Number v) {
  lua_pushstring(L, key);
  lua_pushnumber(L, v);
  lua_rawset(L, -3);
}
void SetField(lua_State* L, const char* key, bool v) {
  lua_pushstring(L, key);
  lua_pushboolean(L, v);
  lua_rawset(L, -3);
}
void SetField(lua_State* L, const char* key, const std::string& v) {
  lua_pushstring(L, key);
  lua_pushstring(L, v.c_str());
  lua_rawset(L, -3);
}

// --- the world interface provider ---
//
// The game script makes one object (InternalCreateWldUIProvider, from gamemain.CreateWldUIProvider)
// and the engine calls its methods as a session goes through its stages: StartLoadingDialog,
// UpdateLoadingDialog(elapsed), StopLoadingDialog, StartWaitingDialog, CreateGameInterface(isReplay),
// DestroyGameInterface (FA exe 0x86a640..: one small function per call).

class WldUIProvider : public ScriptObject {};

int l_InternalCreateWldUIProvider(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  WldUIProvider* p = new WldUIProvider;
  BindObject(L, 1, p);
  UserState::From(L)->provider.reset(p);
  return 0;
}

int l_ProviderDestroy(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->provider) user->provider->UnbindLua();
  user->provider.reset();
  return 0;
}

// --- the session's facts ---

int l_True(lua_State* L) {
  lua_pushboolean(L, 1);
  return 1;
}
int l_False(lua_State* L) {
  lua_pushboolean(L, 0);
  return 1;
}

// The simulation's tick as the interface knows it: the copy of the last beat's sync once there is
// one (asked every frame, also while a beat runs on its own thread), else asked now.
uint32_t TickNow(lua_State* L) {
  UserState* user = UserState::From(L);
  return user->economyCopied ? user->tickCopy : TheSim(L)->tick();
}
// The game's time in seconds as the interface's clock shows it: the tick of the last sync and the part
// of the next one gone by since (FA exe GameTime 0x8be320, GetGameTimeSeconds 0x843400, GetGameTime
// 0x843250: (CWldSession+0x458 + +0x460) * 0.1).
double SecondsNow(lua_State* L) {
  UserState* user = UserState::From(L);
  return (static_cast<double>(TickNow(L)) + (user->economyCopied ? user->tickFraction : 0.0)) * 0.1;
}
int l_GameTick(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(TickNow(L)));
  return 1;
}
// GetGameTimeSeconds(): the game's time; ten ticks are a second.
int l_GetGameTimeSeconds(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(SecondsNow(L)));
  return 1;
}
int l_Zero(lua_State* L) {
  lua_pushnumber(L, 0);
  return 1;
}
// GetGameSpeed() (FA exe 0x88e260: the client manager's slot 15, GetSimRateRequested 0x53e7e0) and
// GetSimRate() (0x843920: slot 14, GetSimRate 0x53e720): how much faster or slower than normal the
// game is asked to run, and runs, in the steps the speed keys count. They differ when a client's
// maxSP (message 57: the sim driver's measure of its PC's speed) holds the speed run down: in a
// network game every client's, in a local game or a replay this program's own (GamePace).
int l_GetGameSpeed(lua_State* L) {
  lua_pushnumber(L, GameSpeedOf(L));
  return 1;
}
int l_GetSimRate(lua_State* L) {
  const GamePace* pace = UserState::From(L)->config().pace;
  lua_pushnumber(L, pace ? pace->rate : 0);
  return 1;
}
// SetGameSpeed(rate) (FA exe 0x88e360): as given, without bounds.
int l_SetGameSpeed(lua_State* L) {
  SetGameSpeedTo(L, static_cast<int>(luaL_checknumber(L, 1)));
  return 0;
}
// SessionRequestPause() / SessionResume() (FA exe 0x897800 / 0x8978d0). The game script hears of
// the pause from the simulation's sync table (PausedBy), as in the original.
// Then this player's own script hears of it at once, gamemain.lua OnUserPause(pause), each time, paused already or not
// (CWldSession::RequestPause 0x8942b0 and the resume 0x894330 tell the session's PauseListener, 0x869630): the game's own
// holds a mission's spoken message with it (missiontext.lua), FAF's does nothing.
void CallModule(lua_State* L, const char* module, const char* fn, int nargs);
void TellUserPause(lua_State* L, bool pause) {
  UserState* user = UserState::From(L);
  if (!user->HasSim() || !user->gameInterface) return;
  lua_pushboolean(L, pause);
  CallModule(L, "/lua/ui/game/gamemain.lua", "OnUserPause", 1);
}
int l_SessionRequestPause(lua_State* L) {
  RequestSessionPause(L, true);
  TellUserPause(L, true);
  return 0;
}
int l_SessionResume(lua_State* L) {
  RequestSessionPause(L, false);
  TellUserPause(L, false);
  return 0;
}
// SessionGetCommandSourceNames() (FA exe 0x897af0): the names of the session's command sources
// (the players who can give orders), by their number from 1. SessionGetLocalCommandSource()
// (0x897c70): the number of the one this player speaks for, 0 when he can give no orders. The
// game's script names who paused by them.
// (Both from the beat's copies once there are some: CopyFromSimulation.)
std::vector<std::string> CommandSourceNames(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->economyCopied) return user->commandSourcesCopy;
  std::vector<std::string> names;
  for (const auto& source : TheSim(L)->cmdSources) names.push_back(source.name);
  return names;
}
int l_SessionGetCommandSourceNames(lua_State* L) {
  lua_newtable(L);
  int n = 0;
  for (const std::string& name : CommandSourceNames(L)) {
    lua_pushstring(L, name.c_str());
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
int l_SessionGetLocalCommandSource(lua_State* L) {
  UserState* user = UserState::From(L);
  int source = user->config().commandSource;
  const int focus = user->economyCopied ? user->focusArmyCopy : TheSim(L)->focusArmy;
  bool ours = focus >= 0 && source >= 0 && source < static_cast<int>(CommandSourceNames(L).size());
  lua_pushnumber(L, ours ? source + 1 : 0);
  return 1;
}
// SessionEndGame(): the game is over. As in the original it is an order like any other (the
// command stream's EndGame, FA exe 0x74b100): the simulation runs one more beat, in which its
// scripts hand over the final score, and then stands. SessionIsGameOver() says so from the
// moment it is asked for.
int l_SessionEndGame(lua_State* L) {
  if (GamePace* pace = UserState::From(L)->config().pace) pace->ended = true;
  RequestSessionEnd(L);
  return 0;
}
// (The simulation's flag from the beat's copy once there is one: the score screen's thread asks it every frame.)
int l_SessionIsGameOver(lua_State* L) {
  UserState* user = UserState::From(L);
  const GamePace* pace = user->config().pace;
  lua_pushboolean(L, (pace && pace->ended) || (user->economyCopied ? user->endGameCopy : TheSim(L)->endGame));
  return 1;
}
int l_GetSimTicksPerSecond(lua_State* L) {
  lua_pushnumber(L, 10);
  return 1;
}
// SessionIsReplay(): whether the game being shown is a replay played back (the simulation's own flag).
int l_SessionIsReplay(lua_State* L) {
  UserState* user = UserState::From(L);
  lua_pushboolean(L, user->economyCopied ? user->isReplayCopy : TheSim(L)->isReplay);
  return 1;
}
int l_SessionIsPaused(lua_State* L) {
  // (in a replay also while its viewer holds it: ReplayHeld; the simulation's pause from the beat's copy once there is
  // one: a pause or a resume is carried out in the beat it goes with, before that beat's sync)
  UserState* user = UserState::From(L);
  const bool paused = user->economyCopied ? user->pauseOwnerCopy != -1 : TheSim(L)->pauseOwner != -1;
  const bool replay = user->economyCopied ? user->isReplayCopy : TheSim(L)->isReplay;
  lua_pushboolean(L, paused || (replay && ReplayHeld()));
  return 1;
}
// GetFocusArmy(): the army the player looks through, counted from 1; -1 for an observer.
int l_GetFocusArmy(lua_State* L) {
  UserState* user = UserState::From(L);
  int a = user->economyCopied ? user->focusArmyCopy : TheSim(L)->focusArmy;  // (the beat's copy, once there is one)
  lua_pushnumber(L, a < 0 ? -1 : a + 1);
  return 1;
}

// SetFocusArmy(n) (FA exe 0x842ee0; the replay's army list, NoteGameOver's -1, the score screen):
// look through army n (1-based) or, with -1, at every army: n outside 1 .. armies (and not -1) is its Lua
// error; then CWldSession::RequestFocusArmy with n - 1 (RequestFocusArmyChecked).
int l_SetFocusArmy(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "SetFocusArmy", 1, lua_gettop(L));
  const int n = static_cast<int>(luaL_checknumber(L, 1));
  UserState* user = UserState::From(L);
  if (!user->HasSim()) return luaL_error(L, "No session started.");
  const int armies = static_cast<int>(user->economyCopied ? user->armiesCopy.size() : ArmyViews(*TheSim(L)).size());
  if (n != -1 && (n < 1 || n > armies))
    return luaL_error(L, "Invalid army index of %d; must be between 1 and %d inclusive.", n, armies);
  RequestFocusArmyChecked(L, n == -1 ? -1 : n - 1);
  return 0;
}

// IsObserver() (FA exe 0x843150): true when there is no focus army (a replay or an observer looking
// at every army); as GetFocusArmy, from the beat's copy.
int l_IsObserver(lua_State* L) {
  UserState* user = UserState::From(L);
  const int a = user->economyCopied ? user->focusArmyCopy : TheSim(L)->focusArmy;
  lua_pushboolean(L, a < 0);
  return 1;
}

// SessionGetScenarioInfo(): the scenario table the session was launched with; the same table on
// every call.
int l_SessionGetScenarioInfo(lua_State* L) {
  lua_pushstring(L, "moho64ui.scenario");
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (lua_istable(L, -1)) return 1;
  lua_pop(L, 1);
  Sim* sim = TheSim(L);
  if (sim->sessionScenario.empty() || !PushSerializedLua(L, sim->sessionScenario) || !lua_istable(L, -1)) {
    lua_settop(L, 0);
    lua_newtable(L);
  }
  lua_pushstring(L, "moho64ui.scenario");
  lua_pushvalue(L, -2);
  lua_rawset(L, LUA_REGISTRYINDEX);
  return 1;
}

// A colour of /lua/GameColors.lua by its list and index (1-based), as the "aarrggbb" string scripts
// use; empty when there is none.
std::string GameColor(lua_State* L, const char* list, int index) {
  std::string out;
  int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/GameColors.lua");
  if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "GameColors");
    GetHostTable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, list);
      GetHostTable(L, -2);
      if (lua_istable(L, -1)) lua_rawgeti(L, -1, index);  // (else the entry itself is the colour: CivilianArmyColor)
      if (lua_isstring(L, -1)) out = lua_tostring(L, -1);
    }
  }
  lua_settop(L, top);
  return out;
}

// GetArmiesTable(): {numArmies, focusArmy, armiesTable = {[army] = {name, nickname, faction, human,
// Colour Vision (ours; LookSettings::colorVision, Chris 2026-10-23): for each kind (1 Deuteranopia, 2 Protanopia,
// 3 Tritanopia, 4 High Contrast) the colours of the 16 army slots and the civilians'. Every colour is from a published
// colour-blind-safe set (Okabe & Ito 2008; Paul Tol 2021, SRON/EPS/TN/09-002; the IBM Design Library's; Kelly 1965),
// picked and ordered by ui/tools/colorvision_palettes.py: each slot the candidate farthest (CIEDE2000) from the slots
// before it, as that kind of eye sees them (Machado, Oliveira and Fernandes 2009, severity 1.0) and as normal vision
// does, the lesser of the two; High Contrast the least over normal vision and all three kinds. So the first two slots
// are the most distinct pair, the first eight the best eight. The civilians take Tol's pale grey. The script prints the
// distances; it writes this table with --cpp.
struct VisionPalette {
  uint32_t army[16];
  uint32_t civilian;
};
const VisionPalette kVisionPalettes[4] = {
    // Deuteranopia
    {{0xfff0e442, 0xff785ef0, 0xff117733, 0xff99ddff, 0xff44bb99, 0xffaa3377, 0xff999933, 0xff77aadd, 0xffe69f00, 0xffcc79a7, 0xffcc3311, 0xffee3377, 0xffddcc77, 0xff4477aa, 0xff648fff, 0xff009988}, 0xffdddddd},
    // Protanopia
    {{0xfff0e442, 0xff785ef0, 0xffcc3311, 0xff44aa99, 0xffee3377, 0xff66ccee, 0xff999933, 0xffcc79a7, 0xffaa4499, 0xff648fff, 0xffccbb44, 0xffd55e00, 0xffee6677, 0xffee8866, 0xff4477aa, 0xffeedd88}, 0xffdddddd},
    // Tritanopia
    {{0xff44bb99, 0xffdc267f, 0xfff0e442, 0xff785ef0, 0xff117733, 0xff999933, 0xffe69f00, 0xff99ddff, 0xffaa4499, 0xff648fff, 0xff0077bb, 0xffcc79a7, 0xffee6677, 0xff009988, 0xffccbb44, 0xffffaabb}, 0xffdddddd},
    // High Contrast
    {{0xff648fff, 0xffffb000, 0xffbe0032, 0xff604e97, 0xffa1caf1, 0xffee3377, 0xffc2b280, 0xffcc79a7, 0xff008856, 0xff785ef0, 0xffee7733, 0xff009988, 0xff56b4e9, 0xfff0e442, 0xff0077bb, 0xff875692}, 0xffdddddd},
};
// The colour an army is shown in under Colour Vision, 0xAARRGGBB; 0 when it is Off. The palette's slot is the army's
// number (army 1 the first slot, 17 the first again); a civilian army takes the civilians'. INFERRED (a choice of ours):
// by the army's number, not by the lobby's colour, as the lobby's list holds 19 colours and no 19 stay apart for a
// colour-blind eye; the game's armies are at most 16.
uint32_t ColorVisionColor(const ArmyView& a, int mode) {
  if (mode < 1 || mode > 4) return 0;
  const VisionPalette& p = kVisionPalettes[mode - 1];
  return a.civilian ? p.civilian : p.army[static_cast<size_t>(std::max(0, a.index - 1) % 16)];
}
uint32_t ColorVisionColor(const ArmyView& a) { return ColorVisionColor(a, Looks().colorVision); }
std::string ColorText(uint32_t argb) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%08x", argb);
  return buf;
}

// An army's two colours as "aarrggbb" strings, the player's and the icons', as the lobby or a script gave them.
void ArmyColorsGiven(lua_State* L, const ArmyView& a, std::string* color, std::string* icon) {
  if (a.rgb[0] >= 0) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "ff%02x%02x%02x", a.rgb[0] & 255, a.rgb[1] & 255, a.rgb[2] & 255);
    *color = *icon = buf;
    return;
  }
  // (READ 2026-12-24, the army's ctor 0x6fe9b9 .. 0x6fea4d: a civilian army both from GameColors.CivilianArmyColor,
  // whatever its options say; another its PlayerColor from the list PlayerColors, which the units, their icons and
  // `color` show, and its ArmyColor from ArmyColors, which only `iconColor` gives. The stock lobby leaves ArmyColor at 1
  // for a computer player. A list's entry may be a colour's name, "DarkGreen"; the scripts get digits, "%08x" 0x4b2e60.)
  if (a.civilian) *color = GameColor(L, "CivilianArmyColor", 0);
  if (!a.civilian && a.playerColor > 0) *color = GameColor(L, "PlayerColors", a.playerColor);
  if (!a.civilian && a.armyColor > 0) *icon = GameColor(L, "ArmyColors", a.armyColor);
  if (color->empty()) *color = *icon;
  if (icon->empty()) *icon = *color;
  if (color->empty()) *color = *icon = "ff808080";
  *color = ColorText(ParseColor(*color));
  *icon = ColorText(ParseColor(*icon));
}
// An army's two colours as the player sees them: as given, or both Colour Vision's for it while that is on.
void ArmyColors(lua_State* L, const ArmyView& a, std::string* color, std::string* icon) {
  if (const uint32_t seen = ColorVisionColor(a)) {
    *color = *icon = ColorText(seen);
    return;
  }
  ArmyColorsGiven(L, a, color, icon);
}

// civilian, color, iconColor, showScore, outOfGame, authorizedCommandSources}}}. Field names as the
// game's scripts read them; an army's colours are the lobby's choices looked up in the game's colour
// lists (which takes which: ArmyColorsGiven).
int l_GetArmiesTable(lua_State* L) {
  UserState* user = UserState::From(L);
  const bool copied = user->economyCopied;  // (the beat's copies, once there are: no waiting for a beat)
  Sim* sim = copied ? nullptr : TheSim(L);
  const std::vector<ArmyView> armies = copied ? user->armiesCopy : ArmyViews(*sim);
  const int focus = copied ? user->focusArmyCopy : sim->focusArmy;
  lua_newtable(L);
  SetField(L, "numArmies", static_cast<lua_Number>(armies.size()));
  SetField(L, "focusArmy", static_cast<lua_Number>(focus < 0 ? -1 : focus + 1));
  lua_pushstring(L, "armiesTable");
  lua_newtable(L);
  for (const ArmyView& a : armies) {
    lua_newtable(L);
    SetField(L, "name", a.name);
    SetField(L, "nickname", a.nickname);
    SetField(L, "faction", static_cast<lua_Number>(a.faction));
    SetField(L, "human", a.human);
    SetField(L, "civilian", a.civilian);
    SetField(L, "showScore", a.showScore);
    SetField(L, "outOfGame", a.outOfGame);
    std::string color, icon;
    ArmyColors(L, a, &color, &icon);
    SetField(L, "color", color);
    SetField(L, "iconColor", icon);
    lua_pushstring(L, "authorizedCommandSources");
    lua_newtable(L);
    if (a.human) {
      lua_pushnumber(L, 1);
      lua_rawseti(L, -2, 1);
    }
    lua_rawset(L, -3);
    lua_rawseti(L, -2, a.index);
  }
  lua_rawset(L, -3);
  return 1;
}

// GetEconomyTotals(): the focus army's economy, each entry a table with ENERGY and MASS. The rates
// are per tick, as the engine keeps them.
int l_GetEconomyTotals(lua_State* L) {
  // (The copy of the last beat's sync: the economy panel asks every frame, also while a beat runs.)
  UserState* user = UserState::From(L);
  EconomyTotals e;
  static_assert(sizeof(EconomyTotals) == sizeof user->economyCopy, "EconomyTotals: twelve floats");
  if (user->economyCopied) {
    std::memcpy(&e, user->economyCopy, sizeof e);
  } else {
    Sim* sim = TheSim(L);
    e = EconomyTotalsOf(*sim, sim->focusArmy + 1);
  }
  auto pair = [&](const char* key, const float v[2]) {
    lua_pushstring(L, key);
    lua_newtable(L);
    SetField(L, "ENERGY", static_cast<lua_Number>(v[0]));
    SetField(L, "MASS", static_cast<lua_Number>(v[1]));
    lua_rawset(L, -3);
  };
  lua_newtable(L);
  pair("income", e.income);
  pair("lastUseRequested", e.lastUseRequested);
  pair("lastUseActual", e.lastUseActual);
  pair("stored", e.stored);
  pair("maxStorage", e.maxStorage);
  pair("reclaimed", e.reclaimed);
  return 1;
}

// GameTime(): the game's time in seconds. GetGameTime(): the same as text.
std::string TimeText(double seconds) {
  int s = seconds > 0 ? static_cast<int>(seconds) : 0;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  return buf;
}
int l_GameTime(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(SecondsNow(L)));
  return 1;
}
int l_GetGameTime(lua_State* L) {
  lua_pushstring(L, TimeText(SecondsNow(L)).c_str());
  return 1;
}
// FormatTime(seconds): hours, minutes and seconds as "HH:MM:SS" (READ, 0x843750: "%H:%M:%S").
int l_FormatTime(lua_State* L) {
  lua_pushstring(L, TimeText(luaL_checknumber(L, 1)).c_str());
  return 1;
}

// ValidateUnitsList(units): the units of a list that still exist. The interface has no units of
// its own yet, so none do.
int l_ValidateUnitsList(lua_State* L) {
  lua_newtable(L);
  return 1;
}

// IsAlly(army1, army2), IsEnemy, IsNeutral: how the first army stands towards the second
// (armies counted from 1). An army stands as an ally towards itself.
// (The armies from the beat's copy once there is one, as GetArmiesTable: alliances change only in a beat.)
int Stance(lua_State* L) {
  int a = static_cast<int>(luaL_checknumber(L, 1)), b = static_cast<int>(luaL_checknumber(L, 2));
  if (a == b) return 2;
  UserState* user = UserState::From(L);
  std::vector<ArmyView> asked;
  for (const ArmyView& v : user->economyCopied ? user->armiesCopy : (asked = ArmyViews(*TheSim(L))))
    if (v.index == a && b >= 1 && b <= static_cast<int>(v.alliance.size())) return v.alliance[static_cast<size_t>(b - 1)];
  return 0;
}
int l_IsAlly(lua_State* L) {
  lua_pushboolean(L, Stance(L) == 2);
  return 1;
}
int l_IsNeutral(lua_State* L) {
  lua_pushboolean(L, Stance(L) == 1);
  return 1;
}
int l_IsEnemy(lua_State* L) {
  lua_pushboolean(L, Stance(L) == 0);
  return 1;
}

// TeamColorMode(on | "aarrggbb,aarrggbb,...") (FA exe 0x847e10 with FAF's patch 0x12919a6): a
// boolean switches the team colours of the strategic icons; anything else is read as FAF's list of
// colours, one per army counted from 0 (hex digits; any other character ends a colour), and leaves
// the switch as it is. (The original's own rule, GameColors.TeamColorMode's Self / Ally / Enemy /
// Neutral by how each army stands to the player's, colours an army the list leaves out.)
int l_TeamColorMode(lua_State* L) {
  UserState* user = UserState::From(L);
  if (lua_type(L, 1) == LUA_TBOOLEAN) {
    user->teamColors = lua_toboolean(L, 1) != 0;
    return 0;
  }
  if (!lua_isstring(L, 1)) return 0;  // (the original's crashes on nil)
  // (As FAF's parser: every character that is not a hex digit, and the end, stores the colour so
  // far for the next army; FAF's table holds 32.)
  const std::string text = lua_tostring(L, 1);
  size_t army = 0;
  uint32_t color = 0;
  for (size_t i = 0; i <= text.size() && army < 32; ++i) {
    const char ch = i < text.size() ? static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))) : '\0';
    if (std::isxdigit(static_cast<unsigned char>(ch))) {
      color = color << 4 | static_cast<uint32_t>(ch <= '9' ? ch - '0' : ch - 'a' + 10);
      continue;
    }
    if (user->teamColorTable.size() <= army) user->teamColorTable.resize(army + 1, 0);
    user->teamColorTable[army++] = color;
    color = 0;
  }
  return 0;
}

// SessionIsMultiplayer(): a network game (the host's link: UserState::Config::multiplayer).
int l_SessionIsMultiplayer(lua_State* L) {
  lua_pushboolean(L, UserState::From(L)->config().multiplayer);
  return 1;
}

// GetSessionClients(): the one local player. (Field names as the scripts read them.) A network game: its clients
// in the session's client order (CWldUiInterface 0x88d540: for each client of the client manager, name, uid,
// connected = not ejected by this program (slot 1, 0x53c960), ping and quiet (slots 2 / 3), local, its command
// sources, ejectedBy = the clients that asked to eject it (slot 11, CollectEjecters 0x53cc60), and FAF's exe's maxSP
// (0x1291178)).
int l_GetSessionClients(lua_State* L) {
  UserState* user = UserState::From(L);
  if (NetGameLink* net = user->config().net) {
    const std::vector<SessionClient> clients = net->Clients();
    lua_newtable(L);
    for (size_t i = 0; i < clients.size(); ++i) {
      const SessionClient& c = clients[i];
      lua_newtable(L);
      SetField(L, "maxSP", static_cast<lua_Number>(c.maxSP));
      SetField(L, "name", c.name);
      SetField(L, "uid", std::to_string(c.uid));
      SetField(L, "connected", c.connected);
      SetField(L, "ping", static_cast<lua_Number>(c.ping));
      SetField(L, "quiet", static_cast<lua_Number>(c.quiet));
      SetField(L, "local", c.local);
      lua_pushstring(L, "authorizedCommandSources");
      lua_newtable(L);
      for (size_t k = 0; k < c.sources.size(); ++k) {
        lua_pushnumber(L, static_cast<lua_Number>(c.sources[k] + 1));
        lua_rawseti(L, -2, static_cast<int>(k + 1));
      }
      lua_rawset(L, -3);
      lua_pushstring(L, "ejectedBy");
      lua_newtable(L);
      for (size_t k = 0; k < c.ejectedBy.size(); ++k) {
        lua_pushnumber(L, static_cast<lua_Number>(c.ejectedBy[k] + 1));
        lua_rawseti(L, -2, static_cast<int>(k + 1));
      }
      lua_rawset(L, -3);
      lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
  }
  std::string name = user->focusNickname;  // (the beat's copy; before the first: asked now)
  if (!user->economyCopied) {
    Sim* sim = TheSim(L);
    for (const ArmyView& a : ArmyViews(*sim))
      if (a.index == sim->focusArmy + 1) name = a.nickname;
  }
  lua_newtable(L);
  lua_newtable(L);
  const GamePace* pace = user->config().pace;  // (the local client's +0xd4: 50 until our first measure, MaxSimRate)
  SetField(L, "maxSP", static_cast<lua_Number>(pace ? pace->maxSP : 50));
  SetField(L, "name", name);
  SetField(L, "connected", true);
  SetField(L, "local", true);
  SetField(L, "quiet", static_cast<lua_Number>(0));
  SetField(L, "uid", std::string("0"));
  lua_pushstring(L, "authorizedCommandSources");
  lua_newtable(L);
  lua_pushnumber(L, 1);
  lua_rawseti(L, -2, 1);
  lua_rawset(L, -3);
  lua_pushstring(L, "ejectedBy");
  lua_newtable(L);
  lua_rawset(L, -3);
  lua_rawseti(L, -2, 1);
  return 1;
}

// EjectSessionClient(index) (FA exe 0x88d970): one argument ("%s\n  expected %d args, but got %d"), a session ("No
// active session."), an integer 1 .. the number of clients ("Invalid client index %d, must be >= 1 and <= %d"), not
// this program's own client ("Can't eject ourselves!"); then that client's Eject (vtable slot 10, CClientBase::Eject
// 0x53cb10): this program's vote to eject it (net/beat_exchange_net.h RequestEject). FAF's disconnect dialog calls it
// (its Eject button, and by itself after a while: /lua/ui/dialogs/disconnect.lua).
int l_EjectSessionClient(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "EjectSessionClient", 1, lua_gettop(L));
  UserState* user = UserState::From(L);
  if (!user->HasSim()) return luaL_error(L, "No active session.");
  if (lua_type(L, 1) != LUA_TNUMBER) luaL_typerror(L, 1, "integer");
  const int index = static_cast<int>(lua_tonumber(L, 1));
  NetGameLink* net = user->config().net;
  std::vector<SessionClient> clients;
  if (net) clients = net->Clients();
  const int count = net ? static_cast<int>(clients.size()) : 1;  // (a local game: its one client, this one)
  if (index < 1 || index > count) return luaL_error(L, "Invalid client index %d, must be >= 1 and <= %d", index, count);
  if (!net || clients[static_cast<size_t>(index - 1)].local) return luaL_error(L, "Can't eject ourselves!");
  net->Eject(index - 1);
  return 0;
}

// SessionSendChatMessage([clients,] message): a message to the session's clients, which the
// game's script uses for chat lines, pings, pause notices, taunts and more; each receiver's
// script hears it as gamemain.ReceiveChat(sender's name, message), and so does the sender's own
// when it is among the receivers (so the script expects: a ping shows by its own echo, and
// "Engine doesn't bounce private messages back to the sender" is the one case it works round).
// `clients`: a client's number or a list of them, as GetSessionClients lists them; left out,
// everyone. A local game has one client, the player's own (number 1): the message comes back to
// it on the next frame (written from the scripts' use, before the original was read). A network game as the
// original (FA exe 0x88db00): one or two arguments ("%s\n  expected between %d and %d args, but got %d"); `clients`
// an integer 1 .. the number of clients or a table of them ("Invalid client index.  Must be between 1 and %d
// inclusive, not %d.", "Invalid value for client-or-clients.  Must be either a single integer or a table of
// integers."), left out: every client, this one too; the message as bytes (LuaObject::ToByteStream; ours SerializeLua,
// which writes what it cannot encode as nil where the original says "Can't encode message."), at most 1024 of them
// ("Message too long."); then each client's CHAT (vtable slot 8, 0x53c9a0: control message 55; this program's own
// straight back to its interface), heard there as gamemain.ReceiveChat(the sender's name, message).
int l_SessionSendChatMessage(lua_State* L) {
  if (NetGameLink* net = UserState::From(L)->config().net) {
    const int n = lua_gettop(L);
    if (n < 1 || n > 2)
      return luaL_error(L, "%s\n  expected between %d and %d args, but got %d", "SessionSendChatMessage", 1, 2, n);
    const int count = static_cast<int>(net->Clients().size());
    std::vector<int> to;
    if (n == 1) {
      for (int i = 0; i < count; ++i) to.push_back(i);
    } else if (lua_type(L, 1) == LUA_TNUMBER) {
      const int i = static_cast<int>(lua_tonumber(L, 1));
      if (i < 1 || i > count) return luaL_error(L, "Invalid client index.  Must be between 1 and %d inclusive, not %d.", count, i);
      to.push_back(i - 1);
    } else if (lua_type(L, 1) == LUA_TTABLE) {
      std::vector<bool> mask(static_cast<size_t>(count), false);  // (0x88dc5c: a bit per client; one named twice gets one)
      lua_pushnil(L);
      while (lua_next(L, 1) != 0) {
        if (lua_type(L, -1) != LUA_TNUMBER)
          return luaL_error(L, "Invalid value for client-or-clients.  Must be either a single integer or a table of integers.");
        const int i = static_cast<int>(lua_tonumber(L, -1));
        if (i < 1 || i > count) return luaL_error(L, "Invalid client index.  Must be between 1 and %d inclusive, not %d.", count, i);
        mask[static_cast<size_t>(i - 1)] = true;
        lua_pop(L, 1);
      }
      for (int i = 0; i < count; ++i)
        if (mask[static_cast<size_t>(i)]) to.push_back(i);
    } else {
      return luaL_error(L, "Invalid value for client-or-clients.  Must be either a single integer or a table of integers.");
    }
    std::string bytes;
    SerializeLua(L, n, &bytes);
    if (bytes.size() > 0x400) return luaL_error(L, "Message too long.");
    net->SendChat(to, bytes);
    return 0;
  }
  if (!UserState::From(L)->HasSim()) return 0;  // (a session's state; the simulation itself is not asked: no wait for a beat)
  const int msg = lua_gettop(L) >= 2 ? 2 : 1;
  if (!lua_istable(L, msg) && !lua_isstring(L, msg)) return 0;
  bool toSelf = msg == 1;
  if (msg == 2) {
    if (lua_isnumber(L, 1)) toSelf = lua_tonumber(L, 1) == 1;
    else if (lua_istable(L, 1)) {
      lua_pushnil(L);
      while (lua_next(L, 1) != 0) {
        if (lua_isnumber(L, -1) && lua_tonumber(L, -1) == 1) toSelf = true;
        lua_pop(L, 1);
      }
    } else if (lua_isnil(L, 1)) toSelf = true;
  }
  if (!toSelf) return 0;
  // (kept in the registry until the frame's turn: registry.moho64ui_chat = {message, ...})
  lua_pushstring(L, "moho64ui_chat");
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushstring(L, "moho64ui_chat");
    lua_pushvalue(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
  }
  lua_pushvalue(L, msg);
  lua_rawseti(L, -2, luaL_getn(L, -2) + 1);
  lua_pop(L, 1);
  return 0;
}

}  // namespace

// CWldSession::RequestFocusArmy (FA exe 0x8965e0) for a 0-based army or -1, from SetFocusArmy (the Lua function's n - 1)
// and the console's SetFocusArmy (keymap.cpp, 0x834e50): an index outside -1 .. armies - 1 is only logged (0x896633);
// else ValidateFocusArmyRequest (0x896670) checks it: allowed with no command source of one's own (a replay's viewer),
// with cheats on, for an army the player's source may command (one's own), or once the game is over; else only where
// observing is allowed (SessionIsObservingAllowed below) and the player's source is in NO army's set of sources (the
// loop 0x8966bf..0x89671f; the engine's answer to ui 58). That last case is the watching after a defeat: FAF's
// ToObserver (AbstractVictoryCondition.lua) takes a defeated player's source off every army when no allied human
// plays on, and from then every army and -1 may be asked. Nothing in the exe asks by itself (the same answer): the
// view stays the defeated army's until the player clicks a name in the score list (score.lua: the console's
// SetFocusArmy) or the game ends (NoteGameOver's SetFocusArmy(-1)). A request the checks refuse is dropped quietly. The engine
// applies it at its next Sync (Sim::RequestFocusArmy, engine request 29; the original's sim driver slot 0x30); this
// state takes the change from that beat's copy (CopyFromSimulation). The request is the simulation's queued atomic
// slot, taken at its next Sync (the engine, 2026-11-03), so it is written without waiting for a running beat (no
// LiveSim); the checks read the sync's copies (before the first sync, when no beat has run yet, the simulation).
// The scenario's Options[key] pushed (nil where there is none); the caller restores the stack's top.
static void PushScenarioOption(lua_State* L, const char* key) {
  lua_getglobal(L, "SessionGetScenarioInfo");
  if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, key);
      lua_gettable(L, -2);
      return;
    }
  }
  lua_pushnil(L);
}

// SessionIsObservingAllowed() (FA exe 0x8980c0: the byte session+0x487, set once in CWldSession's constructor
// 0x8935ee..0x8936b4): true for a replay (session+0x484; the engine's reading: "taken to be a replay"), else the
// BOOLEAN of the launch scenario's Options.AllowObservers (FAF's lobby keeps that option a boolean for this reason,
// lobby.lua 2701, and sets it true in every single-player game, 4499), else false. Until 2026-11-09 ours said false
// always.
static bool ObservingAllowed(lua_State* L) {
  UserState* user = UserState::From(L);
  const Sim* sim = user->config().liveSim;
  if (user->economyCopied ? user->isReplayCopy : (sim && sim->isReplay)) return true;
  const int top = lua_gettop(L);
  PushScenarioOption(L, "AllowObservers");
  const bool allowed = lua_isboolean(L, -1) && lua_toboolean(L, -1) != 0;
  lua_settop(L, top);
  return allowed;
}
static int l_SessionIsObservingAllowed(lua_State* L) {
  lua_pushboolean(L, ObservingAllowed(L));
  return 1;
}

void RequestFocusArmyChecked(lua_State* L, int wanted) {
  UserState* user = UserState::From(L);
  Sim* sim = user->config().liveSim;
  if (!sim) return;
  const int armies = static_cast<int>(user->economyCopied ? user->armiesCopy.size() : ArmyViews(*sim).size());
  if (wanted < -1 || wanted >= armies) {
    Logf(LogLevel::Info, "CWldSession::RequestFocusArmy(): invalid army index %d.  Must be between -1 and %d inclusive", wanted,
         armies - 1);
    return;
  }
  const bool replay = user->economyCopied ? user->isReplayCopy : sim->isReplay;
  bool cheats = false;
  {
    const int top = lua_gettop(L);
    PushScenarioOption(L, "CheatsEnabled");
    cheats = lua_isstring(L, -1) && std::string(lua_tostring(L, -1)) == "true";
    lua_settop(L, top);
  }
  const GamePace* pace = user->config().pace;
  const bool over = (pace && pace->ended) || user->endGameCopy;
  const int own = user->config().ownArmy;
  // (the armies' sources: the beat's copy; before the first beat, the simulation's own, as the armies above)
  std::vector<std::vector<int>> asked;
  if (!user->economyCopied)
    for (const auto& a : sim->armies()) asked.push_back(a->sources);
  const std::vector<std::vector<int>>& sources = user->economyCopied ? user->armySourcesCopy : asked;
  const int source = user->config().commandSource;
  auto commands = [&](size_t army) {
    return army < sources.size() && std::find(sources[army].begin(), sources[army].end(), source) != sources[army].end();
  };
  bool allowed = replay || own < 0 || cheats || (wanted != -1 && (wanted == own || commands(static_cast<size_t>(wanted)))) || over;
  if (!allowed && ObservingAllowed(L)) {
    allowed = true;  // (watching after a defeat: the player's source commands no army any more)
    for (size_t i = 0; i < sources.size(); ++i)
      if (commands(i)) allowed = false;
  }
  if (!allowed) return;
  sim->RequestFocusArmy(wanted);
}

// moho64ui_Watching() -> true for a player who only watches (ours: a loaded game's score list, savedgame.lua): launched
// without an army, or defeated and his source in no army's set any more, with observing allowed; not in a replay.
static int l_Watching(lua_State* L) {
  UserState* user = UserState::From(L);
  const Sim* sim = user->config().liveSim;
  bool watching = sim && !(user->economyCopied ? user->isReplayCopy : sim->isReplay);
  if (watching && user->config().ownArmy >= 0) {
    watching = ObservingAllowed(L);
    const int source = user->config().commandSource;
    auto holds = [&](const std::vector<int>& set) { return std::find(set.begin(), set.end(), source) != set.end(); };
    if (user->economyCopied)
      for (const std::vector<int>& set : user->armySourcesCopy) watching = watching && !holds(set);
    else
      for (const auto& a : sim->armies()) watching = watching && !holds(a->sources);
  }
  lua_pushboolean(L, watching);
  return 1;
}

// The chat messages sent since the last frame reach the game's script (see above).
void DeliverChat(lua_State* L) {
  const int top = lua_gettop(L);
  lua_pushstring(L, "moho64ui_chat");
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (!lua_istable(L, -1) || luaL_getn(L, -1) == 0 || !UserState::From(L)->HasSim()) {
    lua_settop(L, top);
    return;
  }
  // The sender's name: the focus army's player, from the last beat's copy (CopyFromSimulation, the same list; the
  // focus army changes only at a beat's sync), so that chat never waits for a beat running on its own thread (40-57 ms
  // at 4K in the 4v4 replay, a sim's collection in that beat); before the first copy it is asked of the simulation.
  UserState* user = UserState::From(L);
  std::string name = user->focusNickname;
  if (!user->economyCopied) {
    Sim* sim = user->LiveSim("chat");
    for (const ArmyView& a : ArmyViews(*sim))
      if (a.index == sim->focusArmy + 1) name = a.nickname;
  }
  const int list = lua_gettop(L);
  lua_pushstring(L, "moho64ui_chat");  // (a fresh list: a handler may send again)
  lua_pushnil(L);
  lua_rawset(L, LUA_REGISTRYINDEX);
  const int n = luaL_getn(L, list);
  for (int i = 1; i <= n; ++i) {
    lua_getglobal(L, "import");
    lua_pushstring(L, "/lua/ui/game/gamemain.lua");
    if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
      lua_pushstring(L, "ReceiveChat");
      GetHostTable(L, -2);
      if (lua_isfunction(L, -1)) {
        lua_pushstring(L, name.c_str());
        lua_rawgeti(L, list, i);
        if (lua_pcall(L, 2, 0, 0) != 0) Logf(LogLevel::Warning, "ReceiveChat: %s", lua_tostring(L, -1));
      }
    }
    lua_settop(L, list);
  }
  lua_settop(L, top);
}

namespace {
// import(module)[fn](args at the stack's top, nargs of them), its error logged as the original's
// "Error running '<module>:<fn>': %s" (0x83d658, 0x83d72a, 0x83ecce); the arguments are taken.
void CallModule(lua_State* L, const char* module, const char* fn, int nargs) {
  const int base = lua_gettop(L) - nargs;
  lua_pushcfunction(L, ScriptTraceback);
  const int traceback = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, module);
  if (lua_pcall(L, 1, 1, traceback) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, fn);
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      for (int i = 1; i <= nargs; ++i) lua_pushvalue(L, base + i);
      if (lua_pcall(L, nargs, 0, traceback) != 0)
        Logf(LogLevel::Warning, "Error running '%s:%s': %s", module, fn, lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
    }
  }
  lua_settop(L, base);
}
}  // namespace

// A network game's events since the last frame (NetGameLink::TakeEvents), to its scripts as the original hands them
// over: the provider's waiting dialog (DoPostInitializing 0x88c72d / DoWaiting 0x88c781), the desync dialog
// (CWldSession::DoBeat 0x895434 -> UI_ShowDesyncDialog 0x83d500: uimain.ShowDesyncDialog(beat, the names of the clients
// whose checksum differs)), who changed the game's speed (CWldUiInterface 0x88b960 -> 0x83d670:
// uimain.NoteGameSpeedChanged(client + 1, rate)), the chat (0x88b880 -> 0x83ebd0: gamemain.ReceiveChat(the sender's
// name, the message)) and a lost connection's console line (0x88b810 -> 0x88b9d0: "<LOC Engine0002>%s disconnected.").
// The original hands the chat, the speed and the console line to the main thread as it gets them (THREAD_InvokeAsync
// 0x413b70); here they come before the frame's script threads. INFERRED: that order among them. Then ours, not the
// original's: after a desync, a console line saying which parts of the game's state differ (GameSession::NetAfterBeat),
// shown as the disconnect line is (FAF's consoleecho on the game's screen, and the console).
void DeliverNetEvents(lua_State* L) {
  UserState* user = UserState::From(L);
  NetGameLink* net = user->config().net;
  if (!net || !user->HasSim()) return;
  NetEvents ev = net->TakeEvents();
  const int top = lua_gettop(L);
  if (ev.waiting > 0) user->CallProvider("StartWaitingDialog");
  for (const auto& [beat, names] : ev.desyncs) {
    lua_pushnumber(L, static_cast<lua_Number>(beat));
    lua_newtable(L);
    for (size_t i = 0; i < names.size(); ++i) {
      lua_pushstring(L, names[i].c_str());
      lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    CallModule(L, "/lua/ui/uimain.lua", "ShowDesyncDialog", 2);
  }
  for (const auto& [client, rate] : ev.speeds) {
    lua_pushnumber(L, static_cast<lua_Number>(client + 1));
    lua_pushnumber(L, static_cast<lua_Number>(rate));
    CallModule(L, "/lua/ui/uimain.lua", "NoteGameSpeedChanged", 2);
  }
  for (const auto& [name, message] : ev.chats) {
    lua_pushstring(L, name.c_str());
    if (!PushSerializedLua(L, message)) lua_pushnil(L);
    CallModule(L, "/lua/ui/game/gamemain.lua", "ReceiveChat", 2);
  }
  for (const std::string& name : ev.disconnects) {
    std::string text = "<LOC Engine0002>%s disconnected.";
    lua_getglobal(L, "LOC");  // (moho::Loc 0x4797b0 in the original)
    if (lua_isfunction(L, -1)) {
      lua_pushstring(L, text.c_str());
      if (lua_pcall(L, 1, 1, 0) == 0 && lua_isstring(L, -1)) text = lua_tostring(L, -1);
    }
    lua_settop(L, top);
    const size_t at = text.find("%s");
    if (at != std::string::npos) text.replace(at, 2, name);
    ConsolePrint(L, text);
  }
  for (const std::string& note : ev.notes) ConsolePrint(L, note);  // (ours: GameSession::NetAfterBeat)
  if (ev.waiting < 0) user->CallProvider("StopWaitingDialog");
  lua_settop(L, top);
}

void UserState::CallProvider(const char* fn, int nargs) {
  lua_State* L = state_->L();
  int base = lua_gettop(L) - nargs;
  if (!provider || !provider->HasLuaObject()) {
    lua_settop(L, base);
    return;
  }
  lua_pushcfunction(L, ScriptTraceback);
  lua_insert(L, base + 1);
  PushObject(L, provider.get());
  lua_pushstring(L, fn);
  GetHostTable(L, -2);
  if (lua_isfunction(L, -1)) {
    lua_insert(L, base + 2);  // function, then the arguments, with self to go before them
    lua_insert(L, base + 3);
    bool ok = lua_pcall(L, nargs + 1, 0, base + 1) == 0;
    if (!ok) LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
    Logf(LogLevel::Info, "moho64ui: provider:%s %s", fn, ok ? "ok" : "FAILED");
  }
  lua_settop(L, base);
}

// After a beat (the original's hand-over, as /lua/UserSync.lua expects it): the table the
// simulation's scripts filled becomes the global Sync, the one before it PreviousSync, and
// OnSync() runs.
void UserState::CopyFromSimulation() {
  Sim* sim = LiveSim("the beat's copies");  // (between beats: no wait)
  if (!sim) return;
  EconomyTotals e = EconomyTotalsOf(*sim, sim->focusArmy + 1);
  std::memcpy(economyCopy, &e, sizeof e);
  // A new focus army (SetFocusArmy, applied by the engine at this beat's Sync): the selection is
  // emptied, as the original's CWldSession::DoBeat does (0x8945b9 .. 0x894663); GetFocusArmy,
  // IsObserver and what goes by the focus army read the copy from here on.
  const bool focusChanged = economyCopied && focusArmyCopy != sim->focusArmy;
  focusArmyCopy = sim->focusArmy;
  if (focusChanged) {
    Logf(LogLevel::Info, "moho64ui: the focus army is now %d (0: none)", focusArmyCopy + 1);
    SelectUnitsById(state_->L(), {}, false);
  }
  // (a sync whose beat ran takes its ticks off the clock's part of a tick; a paused one leaves it)
  const uint32_t ticks = economyCopied && sim->tick() > tickCopy ? sim->tick() - tickCopy : 0;
  lastSyncTicked = !economyCopied || ticks > 0;
  tickFraction = std::clamp(tickFraction - static_cast<double>(ticks), 0.0, 1.0);
  tickCopy = sim->tick();
  isReplayCopy = sim->isReplay;
  endGameCopy = sim->endGame;
  pauseOwnerCopy = sim->pauseOwner;
  commandSourcesCopy.clear();
  for (const auto& source : sim->cmdSources) commandSourcesCopy.push_back(source.name);
  armiesCopy = ArmyViews(*sim);
  armySourcesCopy.clear();
  for (const auto& a : sim->armies()) armySourcesCopy.push_back(a->sources);
  // (the deposits: the map's script makes them at the start, CreateResourceDeposit; a script may add more)
  if (const int focus = sim->focusArmy; focus != groundSeenFocus || sim->tick() < groundSeenTick || sim->tick() >= groundSeenTick + 5) {
    groundSeenFocus = focus, groundSeenTick = sim->tick();
    if (focus < 0 || !sim->map() || !GroundSeen(*sim, focus + 1, kGroundCells, kGroundCells, &groundSeen)) groundSeen.clear();
    else groundSeenW = static_cast<float>(sim->map()->width()), groundSeenH = static_cast<float>(sim->map()->height());
  }
  if (depositsCopy.size() != sim->deposits.size()) {
    depositsCopy.clear();
    for (const ResourceDeposit& d : sim->deposits) depositsCopy.push_back({d.x0, d.z0, d.x1, d.z1, d.type});
  }
  if (const TerrainMap* map = sim->map()) hasWaterCopy = map->hasWater, waterElevationCopy = map->waterElevation;
  focusNickname.clear();
  for (const ArmyView& a : armiesCopy)
    if (a.index == sim->focusArmy + 1) focusNickname = a.nickname;
  economyCopied = true;
}

void UserState::AdvanceTickFraction(double seconds) {
  if (!economyCopied) return;
  if (!lastSyncTicked) {
    tickFraction = 1.0;
    return;
  }
  const GamePace* pace = config_.pace;
  const double rate = std::pow(10.0, (pace ? pace->rate : 0) / 10.0);  // (WLD_GetSimRate: the speed run)
  tickFraction = std::min(1.0, tickFraction + rate * seconds * 10.0);
}

void UserState::DeliverSync(const std::string& blob) {
  lua_State* L = state_->L();
  struct Delivering {  // (between beats: PretendBeatForTests)
    bool& on;
    explicit Delivering(bool& b) : on(b) { on = true; }
    ~Delivering() { on = false; }
  } delivering(deliveringSync_);
  ++syncCount;
  using Clock = std::chrono::steady_clock;
  const auto t0 = Clock::now();
  auto from = t0;
  auto part = [&from](double* sum) {
    const auto now = Clock::now();
    *sum += std::chrono::duration<double>(now - from).count();
    from = now;
  };
  RefreshUserUnits(L);
  CopyFromSimulation();
  part(&Times().syncUnits);
  ReportDamagedUnits(L);
  int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "Sync");
  lua_setglobal(L, "PreviousSync");
  if (!PushSerializedLua(L, blob) || !lua_istable(L, -1)) {
    lua_settop(L, top + 1);
    lua_newtable(L);
  }
  lua_setglobal(L, "Sync");
  part(&Times().syncRead);
  lua_getglobal(L, "OnSync");
  if (lua_isfunction(L, -1) && lua_pcall(L, 0, 0, top + 1) != 0)
    LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
  lua_settop(L, top + 1);
  // The first sync that says the game is over, once: uimain.NoteGameOver() (CWldSession::DoBeat 0x895478..0x895491, READ
  // 2026-12-24; not here before): the whole map is seen (its SetFocusArmy(-1)) and "Game over." or "Replay over." shown.
  if (endGameCopy && !gameOverNoted && gameInterface) {
    gameOverNoted = true;
    CallUiMain("NoteGameOver");
  }
  // The selection after the sync (CWldSession::DoBeat: OnSync() at 0x8950a3, CheckForNecessaryUIRefresh at 0x89570a):
  // its dead units leave it, and a unit's request to make its panels again reaches the script (user_units.cpp).
  CheckForNecessaryUIRefresh(L);
  part(&Times().syncScripts);
  // Then the beat itself: gamemain.OnBeat() runs what the panels registered to do every beat
  // (the original calls it by name, FA exe 0x83dd08). Inferred: that it follows the sync.
  if (gameInterface) {
    lua_getglobal(L, "import");
    lua_pushstring(L, "/lua/ui/game/gamemain.lua");
    if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
      lua_pushstring(L, "OnBeat");
      GetHostTable(L, -2);
      if (lua_isfunction(L, -1) && lua_pcall(L, 0, 0, top + 1) != 0)
        LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
    }
  }
  lua_settop(L, top);
  part(&Times().syncBeat);
  Times().syncMost = std::max(Times().syncMost, std::chrono::duration<double>(from - t0).count());
}

std::string ArmyColorOf(lua_State* L, int army) {
  std::string color, icon;
  UserState* user = UserState::From(L);
  std::vector<ArmyView> asked;
  for (const ArmyView& a : user->economyCopied ? user->armiesCopy : (asked = ArmyViews(*TheSim(L))))
    if (a.index == army) ArmyColors(L, a, &color, &icon);
  return color.empty() ? "ff808080" : color;
}

int GameSpeedOf(lua_State* L) {
  const GamePace* pace = UserState::From(L)->config().pace;
  return pace ? pace->asked : 0;
}
// (A network game: a request to every client, control message 56, SetSimRate 0x53e590 through SetGameSpeed 0x88e42d;
// the rate changes once the clients agree on it, GameSession takes it from the exchange each frame. INFERRED: the
// original's check before it, 0x88e3aa (a player who has an army, or a session whose byte +0x486 is off), is left
// out: every client may ask.)
// A local game or a replay goes the same way in the original, with its one local client: SetSimRate (where +0x454,
// adjustable: the single player's CLIENT_CreateClientManager(1, 0, 0, 1) at 0x88bcb9 and the replay's (2, 0, 0, 1) at
// 0x876c14 make it so) broadcasts SPEED, the local client takes it as its own (CLocalClient::Process 0x53d190 ->
// CClientBase::Process; a replay's CReplayClient::Process drops it), ApplyIncomingGameSpeedRequest 0x53e810 sets the
// speed asked for (+0x450) and tells the interface (slot 3: CWldUiInterface, set for every session by DoPreload at
// 0x88bf86): uimain.NoteGameSpeedChanged(client + 1, rate), handed to the main thread for later (DeliverSpeedNotes).
// The speed run is then the smaller of it and the clients' maxSP (GamePace::LocalRate). Which games are adjustable
// (GamePace::adjustable, from SessionDescription::adjustableSpeed), read 2026-11-11: a game launched by a LOBBY, a
// skirmish with AIs included, gets what the lobby's launch reads from the game option GameSpeed (CLobby's launch,
// 0x7c49ee: "fast" gives the rate 4, "adjustable" the adjustable byte, anything else neither; both go to
// CLIENT_CreateClientManager 0x53faf0 at 0x7c4a8e), so with the option at Normal or Fast the speed keys do nothing
// there, in the original as in ours. A game not launched by a lobby (the campaign, a map from the command line:
// 0x88bcb9) and a replay (0x876c14) are always adjustable. (The review of 2026-11-09 took the lobby's gate for a
// deviation of ours, 4.2 item 7: it is the original's.)
void SetGameSpeedTo(lua_State* L, int rate) {
  UserState* user = UserState::From(L);
  if (NetGameLink* net = user->config().net) return net->RequestSpeed(rate);
  GamePace* pace = user->config().pace;
  if (!pace || !pace->adjustable) return;
  pace->asked = rate;
  pace->rate = pace->LocalRate();
  user->speedNotes.push_back(rate);
}

// A local game's or a replay's speed changes since the last frame (SetGameSpeedTo) to its scripts:
// uimain.NoteGameSpeedChanged(client + 1, rate) as in a network game (DeliverNetEvents), which the speed display
// (score.lua / objectives2.lua: "(asked / run)" with GetSimRate) and a replay's speed slider read. The client is the
// local one: 1 in a local game; in a replay the original's is 2 (its CReplayClient is client 0, the local one, "Local",
// client 1: VCR_SetupReplaySession 0x876c45 / 0x876c9e), but ours lists that one client only (GetSessionClients), so 1.
void DeliverSpeedNotes(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->speedNotes.empty()) return;
  std::vector<int> notes;
  notes.swap(user->speedNotes);
  if (!user->HasSim()) return;
  for (int rate : notes) {
    lua_pushnumber(L, 1);
    lua_pushnumber(L, static_cast<lua_Number>(rate));
    CallModule(L, "/lua/ui/uimain.lua", "NoteGameSpeedChanged", 2);
  }
}

// The colour of a blip never made out, by radar or sonar alone (GameColors.UnidentifiedColor, a mod's too: the original
// takes it for such an icon, 0x85db11). Read once a game; FF808080 where the file has none.
uint32_t UnidentifiedColorForWorld(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->unidentifiedColor) return user->unidentifiedColor;
  user->unidentifiedColor = 0xff808080u;
  const int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/GameColors.lua");
  if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "GameColors");
    GetHostTable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "UnidentifiedColor");
      GetHostTable(L, -2);
      if (lua_isstring(L, -1)) user->unidentifiedColor = ParseColor(lua_tostring(L, -1)) | 0xff000000u;
    }
  }
  lua_settop(L, top);
  return user->unidentifiedColor;
}

void IconColorsForWorld(lua_State* L, std::vector<uint32_t>* out) {
  UserState* user = UserState::From(L);
  const int focus = user->economyCopied ? user->focusArmyCopy : -1;
  if (user->armiesCopy.empty()) return;
  if ((!user->teamColors || focus < 0) && Looks().colorVision != 0) {
    // Colour Vision (ours): every army's icons in its palette colour, as GetArmiesTable gives the scripts. (The team
    // colour button, where it is on, keeps its own colours: the player chose those in its window.)
    int count = 0;
    for (const ArmyView& a : user->armiesCopy) count = std::max(count, a.index);
    out->assign(static_cast<size_t>(count), 0xff808080u);
    for (const ArmyView& a : user->armiesCopy)
      if (a.index >= 1) (*out)[static_cast<size_t>(a.index - 1)] = ColorVisionColor(a);
    return;
  }
  if (!user->teamColors || focus < 0) return;
  // The original's own colours (struct_TeamColors 0x85b2a0, from /lua/gameColors.lua's
  // GameColors.TeamColorMode), for an army FAF's list leaves out.
  uint32_t own[4] = {0xff4169e1u, 0xff006400u, 0xffe80a0au, 0xffdaa520u};  // Self, Ally, Enemy, Neutral
  int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/GameColors.lua");
  if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "GameColors");
    GetHostTable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "TeamColorMode");
      GetHostTable(L, -2);
      if (lua_istable(L, -1)) {
        const char* keys[4] = {"Self", "Ally", "Enemy", "Neutral"};
        for (int k = 0; k < 4; ++k) {
          lua_pushstring(L, keys[k]);
          lua_gettable(L, -2);
          if (lua_isstring(L, -1)) own[k] = ParseColor(lua_tostring(L, -1));
          lua_pop(L, 1);
        }
      }
    }
  }
  lua_settop(L, top);
  const ArmyView* mine = nullptr;
  for (const ArmyView& a : user->armiesCopy)
    if (a.index == focus + 1) mine = &a;
  int count = 0;
  for (const ArmyView& a : user->armiesCopy) count = std::max(count, a.index);
  for (int army = 0; army < count; ++army) {
    if (static_cast<size_t>(army) < user->teamColorTable.size() && user->teamColorTable[static_cast<size_t>(army)] != 0) {
      out->push_back(user->teamColorTable[static_cast<size_t>(army)]);
      continue;
    }
    const int stance = army == focus ? 3 : mine && static_cast<size_t>(army) < mine->alliance.size() ? mine->alliance[static_cast<size_t>(army)] : 1;
    out->push_back(stance == 3 ? own[0] : stance == 2 ? own[1] : stance == 0 ? own[2] : own[3]);
  }
}

// The armies' colours on the units themselves (the models' team colour, lamps, debris, the minimap's units:
// WorldPicture::SetArmyColors, render request 36): Colour Vision's palette while it is on, else empty (the game's
// own). Unlike the icons, FAF's team colour button does not reach the models (in the original it recolours the
// strategic icons only).
void ArmyColorsForWorld(lua_State* L, std::vector<uint32_t>* out) {
  UserState* user = UserState::From(L);
  if (user->armiesCopy.empty() || Looks().colorVision == 0) return;
  int count = 0;
  for (const ArmyView& a : user->armiesCopy) count = std::max(count, a.index);
  out->assign(static_cast<size_t>(count), 0xff808080u);
  for (const ArmyView& a : user->armiesCopy)
    if (a.index >= 1) (*out)[static_cast<size_t>(a.index - 1)] = ColorVisionColor(a);
}

void RegisterSessionBindings(lua_State* L) {
  SetGlobal(L, "InternalCreateWldUIProvider", l_InternalCreateWldUIProvider);
  SetMethod(L, "CLuaWldUIProvider", "Destroy", l_ProviderDestroy);
  SetGlobal(L, "FormatTime", l_FormatTime);
  if (!TheSim(L)) return;
  SetGlobal(L, "GameTime", l_GameTime);
  SetGlobal(L, "GetGameTime", l_GetGameTime);
  SetGlobal(L, "ValidateUnitsList", l_ValidateUnitsList);
  for (const char* name : {"SessionIsActive", "WorldIsPlaying"}) SetGlobal(L, name, l_True);
  SetGlobal(L, "SessionIsReplay", l_SessionIsReplay);
  for (const char* name : {"WorldIsLoading", "SessionIsBeingRecorded"}) SetGlobal(L, name, l_False);
  SetGlobal(L, "SessionIsObservingAllowed", l_SessionIsObservingAllowed);
  SetGlobal(L, "SessionIsMultiplayer", l_SessionIsMultiplayer);
  SetGlobal(L, "IsObserver", l_IsObserver);
  SetGlobal(L, "TeamColorMode", l_TeamColorMode);
  SetGlobal(L, "SetFocusArmy", l_SetFocusArmy);
  SetGlobal(L, "moho64ui_Watching", l_Watching);
  // moho64ui_ModelColors() -> the units' own colours by army as handed over now (empty: the game's own); for tests.
  lua_register(L, "moho64ui_ModelColors", [](lua_State* L) -> int {
    std::vector<uint32_t> colors;
    ArmyColorsForWorld(L, &colors);
    lua_newtable(L);
    for (size_t i = 0; i < colors.size(); ++i) {
      lua_pushnumber(L, static_cast<double>(colors[i]));
      lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
  });
  // moho64ui_IconColors() -> the icons' colours by army as handed over now (empty: the armies'
  // own); the host's own function for tests.
  lua_register(L, "moho64ui_IconColors", [](lua_State* L) -> int {
    std::vector<uint32_t> colors;
    IconColorsForWorld(L, &colors);
    lua_newtable(L);
    for (size_t i = 0; i < colors.size(); ++i) {
      lua_pushnumber(L, static_cast<double>(colors[i]));
      lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
  });
  // moho64ui_ArmyColors(army [, kind]) -> the army's colour as given (the lobby's or a script's) and as the player
  // sees it (Colour Vision's while it is on, else the same; with `kind`, 1 .. 4, that kind's colour for the army
  // whatever is chosen now), "aarrggbb"; nil for no such army (army counted from 1). Our hook of
  // /lua/ui/game/ping.lua sends the given one to the simulation (a marker ping's colour is stored there and so in the
  // replay), and shows the seen one.
  lua_register(L, "moho64ui_ArmyColors", [](lua_State* L) -> int {
    const int army = static_cast<int>(luaL_checknumber(L, 1));
    UserState* user = UserState::From(L);
    Sim* sim = user->economyCopied ? nullptr : TheSim(L);  // (the beat's copies, as GetArmiesTable)
    if (!user->economyCopied && !sim) return 0;
    for (const ArmyView& a : user->economyCopied ? user->armiesCopy : ArmyViews(*sim)) {
      if (a.index != army) continue;
      std::string given[2];  // (no commas: lua_register is a macro)
      std::string seen[2];
      ArmyColorsGiven(L, a, &given[0], &given[1]);
      ArmyColors(L, a, &seen[0], &seen[1]);
      if (lua_isnumber(L, 2)) {
        const uint32_t kind = ColorVisionColor(a, static_cast<int>(lua_tonumber(L, 2)));
        seen[0] = kind ? ColorText(kind) : given[0];
      }
      lua_pushstring(L, given[0].c_str());
      lua_pushstring(L, seen[0].c_str());
      return 2;
    }
    return 0;
  });
  // moho64ui_ColorVision() -> Colour Vision's kind now (0 Off .. 4 High Contrast) and whether the team colour button
  // (TeamColorMode) is on; for our options hook and the tests.
  lua_register(L, "moho64ui_ColorVision", [](lua_State* L) -> int {
    lua_pushnumber(L, Looks().colorVision);
    lua_pushboolean(L, UserState::From(L)->teamColors);
    return 2;
  });
  SetGlobal(L, "GameTick", l_GameTick);
  SetGlobal(L, "GetGameTimeSeconds", l_GetGameTimeSeconds);
  SetGlobal(L, "GetSimTicksPerSecond", l_GetSimTicksPerSecond);
  SetGlobal(L, "GetSimRate", l_GetSimRate);
  SetGlobal(L, "GetGameSpeed", l_GetGameSpeed);
  SetGlobal(L, "SetGameSpeed", l_SetGameSpeed);
  SetGlobal(L, "SessionRequestPause", l_SessionRequestPause);
  SetGlobal(L, "SessionResume", l_SessionResume);
  SetGlobal(L, "SessionEndGame", l_SessionEndGame);
  SetGlobal(L, "SessionGetCommandSourceNames", l_SessionGetCommandSourceNames);
  SetGlobal(L, "SessionGetLocalCommandSource", l_SessionGetLocalCommandSource);
  SetGlobal(L, "SessionIsGameOver", l_SessionIsGameOver);
  SetGlobal(L, "SessionIsPaused", l_SessionIsPaused);
  SetGlobal(L, "GetFocusArmy", l_GetFocusArmy);
  SetGlobal(L, "SessionGetScenarioInfo", l_SessionGetScenarioInfo);
  SetGlobal(L, "GetArmiesTable", l_GetArmiesTable);
  SetGlobal(L, "GetEconomyTotals", l_GetEconomyTotals);
  SetGlobal(L, "GetSessionClients", l_GetSessionClients);
  SetGlobal(L, "EjectSessionClient", l_EjectSessionClient);
  SetGlobal(L, "SessionSendChatMessage", l_SessionSendChatMessage);
  // moho64ui_NetTestForTests(what [, beat [, arg]]): a network game's test switch (NetGameLink::TestSwitch: "freeze",
  // "corrupt", "move", "draw", "maxsp" (arg: our message 57 value from now on; "": measured again), "split" (arg: the
  // 0-based client our next beat with orders goes to alone, then frozen)); nothing in a local game. The host's own
  // function for tests.
  lua_register(L, "moho64ui_NetTestForTests", [](lua_State* L) -> int {
    const std::string what = luaL_checkstring(L, 1);
    const uint32_t beat = lua_isnumber(L, 2) ? static_cast<uint32_t>(lua_tonumber(L, 2)) : 0;
    const std::string arg = lua_isstring(L, 3) ? lua_tostring(L, 3) : "";
    if (NetGameLink* net = UserState::From(L)->config().net) net->TestSwitch(what, beat, arg);
    return 0;
  });
  SetGlobal(L, "IsAlly", l_IsAlly);
  SetGlobal(L, "IsNeutral", l_IsNeutral);
  SetGlobal(L, "IsEnemy", l_IsEnemy);
}

}  // namespace moho::ui
