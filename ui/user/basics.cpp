// Small engine functions of the user state that need no control tree: time, the command line,
// the interface state, front-end data, random numbers.
#include <atomic>
#include <cctype>
#include <csignal>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/vfs.h"
#include "maui/control.h"
#include "script/script_state.h"
#include "sim/sim.h"
#include "user/bindings.h"
#include "user/user_state.h"

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#elif defined(MOHO64UI_SDL)
#include <SDL3/SDL.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
extern char** environ;
#endif
#ifndef _WIN32
#include <unistd.h>
#endif

namespace moho::ui {

extern const char kBuildCommit[];  // (build_ui.py: the commit the program was built from, and its date)
extern const char kBuildDate[];

namespace {

// CurrentTime() / GetSystemTimeSeconds(): the seconds of the host's clock (real time in a window, fixed frame
// steps in a test run; the game's WaitSeconds counts by it). DEVIATION: the original's system timer
// (time::GetSystemTimer 0x955730) runs from the program's start; ours from the state's, so a game's state
// starts again at 0. The scripts use differences; counting over all states shifted the restarted game's
// opening (the commander no longer selected; not found why, 2026-10-16), so it stays per state.
// In a live window it also runs on while a frame's scripts run, as the original's (UserState::clockNow): the
// lobby's CPU benchmark times a loop with it.
int l_CurrentTime(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(UserState::From(L)->clockNow()));
  return 1;
}

// GameTick(): the session's tick; 0 while no session runs.
int l_GameTick(lua_State* L) {
  lua_pushnumber(L, 0);
  return 1;
}

bool SameOption(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  return true;
}

// HasCommandLineArg("/option")
int l_HasCommandLineArg(lua_State* L) {
  std::string opt = luaL_checkstring(L, 1);
  bool has = false;
  for (const auto& a : UserState::From(L)->config().gameArgs) has = has || SameOption(a, opt);
  lua_pushboolean(L, has);
  return 1;
}

// GetCommandLineArg("/option", n): the n arguments after the option as a table, or false when the
// option (or enough arguments) is not there.
int l_GetCommandLineArg(lua_State* L) {
  std::string opt = luaL_checkstring(L, 1);
  int n = static_cast<int>(luaL_optnumber(L, 2, 1));
  const auto& args = UserState::From(L)->config().gameArgs;
  for (size_t i = 0; i < args.size(); ++i) {
    if (!SameOption(args[i], opt)) continue;
    if (n < 0 || i + static_cast<size_t>(n) >= args.size() + (n == 0)) break;  // not enough arguments after it
    lua_newtable(L);
    for (int k = 1; k <= n; ++k) {
      lua_pushstring(L, args[i + static_cast<size_t>(k)].c_str());
      lua_rawseti(L, -2, k);
    }
    return 1;
  }
  lua_pushboolean(L, 0);
  return 1;
}

int l_GetCurrentUIState(lua_State* L) {
  lua_pushstring(L, UserState::From(L)->uiState().c_str());
  return 1;
}

int l_DebugFacilitiesEnabled(lua_State* L) {
  lua_pushboolean(L, 0);
  return 1;
}

// SetFrontEndData(key, value) / GetFrontEndData(key): values the front end and a session's
// interface hand each other (the next operation's briefing after a won operation, a replay's
// name), kept across the user states as the original keeps them: a copy of plain values (nil,
// booleans, numbers, strings, and tables of those; functions and engine objects are not kept),
// made again in the state that asks. (Until 2026-10-16 they lived in one state's registry and were
// lost when the game's state gave way to the front end's.)
struct FrontEndValue {
  int type = LUA_TNIL;
  bool boolean = false;
  lua_Number number = 0;
  std::string text;
  std::vector<std::pair<FrontEndValue, FrontEndValue>> table;
};
std::map<std::string, FrontEndValue>& FrontEndStore() {  // by the key as text (FAF's keys are strings)
  static std::map<std::string, FrontEndValue> store;
  return store;
}
std::mutex g_frontEndLock;  // (a session's state runs its first scripts on the loading thread, beside the front end's)
FrontEndValue ReadFrontEndValue(lua_State* L, int idx, int depth) {
  FrontEndValue v;
  idx = idx < 0 ? lua_gettop(L) + idx + 1 : idx;
  switch (lua_type(L, idx)) {
    case LUA_TBOOLEAN: v.type = LUA_TBOOLEAN, v.boolean = lua_toboolean(L, idx) != 0; break;
    case LUA_TNUMBER: v.type = LUA_TNUMBER, v.number = lua_tonumber(L, idx); break;
    case LUA_TSTRING: v.type = LUA_TSTRING, v.text = lua_tostring(L, idx); break;
    case LUA_TTABLE:
      v.type = LUA_TTABLE;
      if (depth > 16 || !lua_checkstack(L, 4)) break;  // (each level its room on the stack: prefs.cpp PushCopy)
      lua_pushnil(L);
      while (lua_next(L, idx) != 0) {
        FrontEndValue key = ReadFrontEndValue(L, -2, depth + 1), value = ReadFrontEndValue(L, -1, depth + 1);
        if (key.type != LUA_TNIL && value.type != LUA_TNIL) v.table.emplace_back(std::move(key), std::move(value));
        lua_pop(L, 1);
      }
      break;
    default: break;  // (nil, functions, engine objects: nothing)
  }
  return v;
}
void PushFrontEndValue(lua_State* L, const FrontEndValue& v) {
  switch (v.type) {
    case LUA_TBOOLEAN: lua_pushboolean(L, v.boolean); break;
    case LUA_TNUMBER: lua_pushnumber(L, v.number); break;
    case LUA_TSTRING: lua_pushlstring(L, v.text.data(), v.text.size()); break;
    case LUA_TTABLE:
      luaL_checkstack(L, 4, "too many arguments");  // (each level its room on the stack: prefs.cpp PushCopy)
      lua_newtable(L);
      for (const auto& [key, value] : v.table) {
        PushFrontEndValue(L, key);
        PushFrontEndValue(L, value);
        lua_rawset(L, -3);
      }
      break;
    default: lua_pushnil(L); break;
  }
}
std::string FrontEndKey(lua_State* L, int idx) {
  if (lua_type(L, idx) == LUA_TSTRING || lua_type(L, idx) == LUA_TNUMBER) return lua_tostring(L, idx);
  return std::string();
}

int l_SetFrontEndData(lua_State* L) {
  luaL_checkany(L, 1);
  lua_settop(L, 2);
  const std::string key = FrontEndKey(L, 1);
  FrontEndValue value = lua_isnil(L, 2) ? FrontEndValue{} : ReadFrontEndValue(L, 2, 0);
  std::lock_guard<std::mutex> lock(g_frontEndLock);
  if (value.type == LUA_TNIL) FrontEndStore().erase(key);
  else FrontEndStore()[key] = std::move(value);
  return 0;
}

int l_GetFrontEndData(lua_State* L) {
  luaL_checkany(L, 1);
  lua_settop(L, 1);
  const std::string key = FrontEndKey(L, 1);
  FrontEndValue value;
  {
    std::lock_guard<std::mutex> lock(g_frontEndLock);
    auto it = FrontEndStore().find(key);
    if (it != FrontEndStore().end()) value = it->second;
  }
  PushFrontEndValue(L, value);
  return 1;
}

// Random(): [0, 1]; Random(n): 1..n; Random(a, b): a..b (FA exe 0x8bea00; FAF's config.lua makes it
// math.random, so the lobby's random map, random factions and AI names draw from it). The interface's
// own generator, never the simulation's: an MT19937 (CMersenneTwister 0x10a6a90) seeded once at the
// start with time(0) ^ GetTickCount() (0xbc32a0; here the steady clock's milliseconds stand in for the
// tick count), so math.randomseed does not touch it and its draws differ from run to run. As the
// original computes them: draw * 2^-32 rounded to a float; lo + (draw * (hi + 1 - lo)) >> 32 in 32 bits,
// with no check of the interval (Random(1, 0) is 1). The arguments are integers (cut towards zero, as
// the sim's Random 0x759010 takes them), at most two.
int32_t RandomArg(lua_State* L, int i) {
  if (lua_type(L, i) != LUA_TNUMBER) luaL_typerror(L, i, "integer");  // (LuaStackObject::GetInteger 0x41b520)
  float f = static_cast<float>(lua_tonumber(L, i));
  if (!(f > -2147483904.0f && f < 2147483648.0f)) return INT32_MIN;  // MSVC cvttss2si: NaN / out of range
  return static_cast<int32_t>(f);
}
uint32_t RandomDraw() {  // (every user state's one generator: a session's may draw on the loading thread)
  static std::mt19937 rng(static_cast<uint32_t>(std::time(nullptr)) ^
                          static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now().time_since_epoch()).count()));
  static std::mutex lock;
  std::lock_guard<std::mutex> hold(lock);
  return static_cast<uint32_t>(rng());
}
int l_Random(lua_State* L) {
  const int n = lua_gettop(L);
  if (n > 2) return luaL_error(L, "%s\n  expected between %d and %d args, but got %d", "Random", 0, 2, n);
  if (n == 0) {
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(RandomDraw()) * 0x1p-32f));
    return 1;
  }
  uint32_t lo = 1, span;
  if (n == 1) {
    span = static_cast<uint32_t>(RandomArg(L, 1));
  } else {
    const uint32_t hp1 = static_cast<uint32_t>(RandomArg(L, 2)) + 1u;
    lo = static_cast<uint32_t>(RandomArg(L, 1));
    span = hp1 - lo;
  }
  const uint32_t r = static_cast<uint32_t>((static_cast<uint64_t>(RandomDraw()) * span) >> 32) + lo;
  lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(static_cast<int32_t>(r))));
  return 1;
}

std::atomic<bool> g_exitRequested{false};  // (lock-free: also set from a signal's handler, ExitOnSignals)
// ExitApplication(): the program ends (the main menu's Exit, the game menu's "exit to Windows").
int l_ExitApplication(lua_State*) {
  ExitProgram();
  return 0;
}

// GetSystemTime() (FA exe 0x843500): not the clock on the wall but the clock GetSystemTimeSeconds gives
// (the original's: since the program started; ours: since the state's, see l_CurrentTime), as
// hours:minutes:seconds, the hours counted on past 24 ("01:23:45").
int l_GetSystemTime(lua_State* L) {
  if (lua_gettop(L) != 0)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "string GetSystemTime() - returns a formatted string displaying the System time", 0, lua_gettop(L));
  const long seconds = static_cast<long>(UserState::From(L)->clockNow());
  char text[48];
  std::snprintf(text, sizeof text, "%02ld:%02ld:%02ld", seconds / 3600, seconds / 60 % 60, seconds % 60);
  lua_pushstring(L, text);
  return 1;
}

// SetUIControlsAlpha(alpha), GetUIControlsAlpha() (FA exe 0x84df70, 0x84e080): the factor on the
// alpha of every control drawn (UiManager::controlsAlpha).
int l_SetUIControlsAlpha(lua_State* L) {
  if (lua_gettop(L) != 1)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "SetUIControlsAlpha(float alpha) -- set the alpha multiplier for 2d UI controls", 1, lua_gettop(L));
  UserState::From(L)->ui().controlsAlpha = static_cast<float>(luaL_checknumber(L, 1));
  return 0;
}
int l_GetUIControlsAlpha(lua_State* L) {
  if (lua_gettop(L) != 0)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "float GetUIControlsAlpha() -- get the alpha multiplier for 2d UI controls", 0, lua_gettop(L));
  lua_pushnumber(L, UserState::From(L)->ui().controlsAlpha);
  return 1;
}

// OpenURL(url) (FA exe 0x848050, read 2026-10-16): the text is taken as a web address the way the
// original's library (wxURL) takes one: the part before the first ':' exactly "http", "ftp" or
// "file", and "//" after it for the first two (so an https address does nothing: FAF's links.lua
// sends http for that reason); and that part must be one the init file's `protocols` table names
// (the case not counting). Then the system opens it (the default browser); otherwise nothing
// happens, and nothing is said either way. (moho64ui_OpenURLDryRun(true): the tests' way to see what
// would be opened, moho64ui_OpenedURL(), without opening it.)
bool g_openDryRun = false;
std::string g_opened;
bool SameNoCase(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  return true;
}
void OpenWithSystem(const std::string& url) {
#if defined(_WIN32)
  const int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
  std::wstring wide(static_cast<size_t>(n > 0 ? n : 1), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wide.data(), n);
  ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(MOHO64UI_SDL)
  SDL_OpenURL(url.c_str());
#else
#if defined(__APPLE__)
  const char* opener = "open";
#else
  const char* opener = "xdg-open";
#endif
  char* argv[] = {const_cast<char*>(opener), const_cast<char*>(url.c_str()), nullptr};
  pid_t pid = 0;
  if (posix_spawnp(&pid, opener, nullptr, nullptr, argv, environ) == 0)
    std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();  // (reaped when it ends: no zombie left)
#endif
}
int l_OpenURL(lua_State* L) {
  if (lua_gettop(L) != 1)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "OpenURL(string) - open the default browser window to the specified URL", 1, lua_gettop(L));
  const std::string url = luaL_checkstring(L, 1);
  const size_t colon = url.find(':');
  if (colon == std::string::npos) return 0;
  const std::string scheme = url.substr(0, colon);
  if (scheme != "http" && scheme != "ftp" && scheme != "file") return 0;
  if (scheme != "file" && url.compare(colon + 1, 2, "//") != 0) return 0;
  bool listed = false;
  for (const std::string& p : UserState::From(L)->config().protocols) listed = listed || SameNoCase(p, scheme);
  if (!listed) return 0;
  g_opened = url;
  if (g_openDryRun) Logf(LogLevel::Info, "moho64ui: OpenURL %s (not opened: a test)", url.c_str());
  else OpenWithSystem(url);
  return 0;
}
int l_OpenURLDryRun(lua_State* L) {
  g_openDryRun = lua_toboolean(L, 1) != 0;
  g_opened.clear();
  return 0;
}
int l_OpenedURL(lua_State* L) {
  lua_pushstring(L, g_opened.c_str());
  return 1;
}

// moho64ui_ListFiles(file) -> the number of files: what the init file and this program mounted, written to a host
// file in a test run (TestFileWritesAllowed; elsewhere nothing is written and nil comes back): the hook folders and
// the protocols the init file named, in order, then every file of the file system, sorted, with the host file it is
// read from (its chunk name: an archive's member as "<archive>\<path in it>"; a file held in memory by its own path)
// and its size. Ours, for checking: two runs' lists compared show whether a change moved anything in the mounting
// (ui/tests/mount_list.lua).
int l_ListFiles(lua_State* L) {
  const std::string out = luaL_checkstring(L, 1);
  if (!TestFileWritesAllowed()) {
    Logf(LogLevel::Warning, "moho64ui_ListFiles: a file is written only in a run with --lua or --game-lua");
    return 0;
  }
  std::FILE* f = std::fopen(out.c_str(), "wb");
  if (!f) return luaL_error(L, "moho64ui_ListFiles: cannot write %s", out.c_str());
  const Vfs* vfs = ScriptState::From(L)->vfs();
  const UserState::Config& config = UserState::From(L)->config();
  for (const std::string& h : config.hookDirs) std::fprintf(f, "hook\t%s\n", h.c_str());
  for (const std::string& p : config.protocols) std::fprintf(f, "protocol\t%s\n", p.c_str());
  const std::vector<std::string> files = vfs->FindFiles("/", "*");
  for (const std::string& v : files) {
    const auto info = vfs->GetFileInfo(v);
    std::fprintf(f, "%s\t%s\t%llu\n", v.c_str(), vfs->ChunkName(v).c_str() + 1,
                 static_cast<unsigned long long>(info ? info->size : 0));
  }
  std::fclose(f);
  lua_pushnumber(L, static_cast<lua_Number>(files.size()));
  return 1;
}

// GetArmyScore(army) (FA exe 0x843ed0): the original's is empty: one argument, never read; no session
// is an error ("No session started."); else nothing comes back (nil).
int l_GetArmyScore(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "int GetArmyScore(armyIndex)", 1, lua_gettop(L));
  if (!UserState::From(L)->config().liveSim) return luaL_error(L, "No session started.");
  return 0;
}
// SessionCanRestart() (FA exe 0x8981b0): no session is an error ("no active session."); else
// whether the session keeps what it was started from, which only a single-player game started anew
// does (FA exe 0x88c293: not a multiplayer game, not a replay).
int l_SessionCanRestart(lua_State* L) {
  if (lua_gettop(L) != 0)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "Return true iff the active session can be restarted.", 0, lua_gettop(L));
  UserState* user = UserState::From(L);
  if (!user->HasSim()) return luaL_error(L, "no active session.");
  lua_pushboolean(L, !(user->economyCopied ? user->isReplayCopy : user->LiveSim("SessionCanRestart")->isReplay));  // (the beat's copy)
  return 1;
}

int g_sessionRequest = 0;
// ExitGame(): the game ends and the front end comes back. RestartSession(): the same game starts
// over. Both are the host's to do, between two frames.
int l_ExitGame(lua_State*) {
  g_sessionRequest = 1;
  return 0;
}
int l_RestartSession(lua_State*) {
  g_sessionRequest = 2;
  return 0;
}

}  // namespace

void SetFrontEndText(const std::string& key, const std::string& text) {
  FrontEndValue value;
  value.type = LUA_TSTRING;
  value.text = text;
  std::lock_guard<std::mutex> lock(g_frontEndLock);
  FrontEndStore()[key] = std::move(value);
}

bool ExitRequested() { return g_exitRequested; }
void ExitProgram() {
  g_exitRequested = true;
  Logf(LogLevel::Info, "moho64ui: ExitApplication");
}
void RequestExit() { g_exitRequested = true; }
#ifdef _WIN32
void ExitOnSignals() {}
#else
namespace {
std::atomic<long long> g_firstEndSignal{0};  // (when the first one came, in milliseconds; 0: none yet)
void OnEndSignal(int sig) {  // (only what a signal's handler may do)
  timespec at{};
  clock_gettime(CLOCK_MONOTONIC, &at);
  const long long now = 1 + at.tv_sec * 1000LL + at.tv_nsec / 1000000;
  long long first = 0;
  if (g_firstEndSignal.compare_exchange_strong(first, now)) {
    g_exitRequested = true;
    alarm(15);
  } else if (now - first >= 500) {  // (`timeout` sends its signal twice at once, to the program and to its group: one ask)
    std::signal(sig, SIG_DFL);
    std::raise(sig);
  }
}
}  // namespace
void ExitOnSignals() {
  static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<long long>::is_always_lock_free);
  struct sigaction on {};
  on.sa_handler = OnEndSignal;
  sigemptyset(&on.sa_mask);
  for (int sig : {SIGTERM, SIGINT, SIGHUP}) sigaction(sig, &on, nullptr);
}
#endif
void RequestSessionRestart() { g_sessionRequest = 2; }
void RequestSessionWatch() { g_sessionRequest = 3; }
void RequestSessionSaved() { g_sessionRequest = 4; }
int TakeSessionRequest() {
  int request = g_sessionRequest;
  g_sessionRequest = 0;
  return request;
}

void RegisterBasicBindings(lua_State* L) {
  SetGlobal(L, "ExitApplication", l_ExitApplication);
  SetGlobal(L, "ExitGame", l_ExitGame);
  SetGlobal(L, "RestartSession", l_RestartSession);
  SetGlobal(L, "CurrentTime", l_CurrentTime);
  SetGlobal(L, "GetSystemTimeSeconds", l_CurrentTime);
  SetGlobal(L, "GetSystemTime", l_GetSystemTime);
  SetGlobal(L, "SetUIControlsAlpha", l_SetUIControlsAlpha);
  SetGlobal(L, "GetUIControlsAlpha", l_GetUIControlsAlpha);
  SetGlobal(L, "OpenURL", l_OpenURL);
  SetGlobal(L, "GetArmyScore", l_GetArmyScore);
  SetGlobal(L, "SessionCanRestart", l_SessionCanRestart);
  lua_register(L, "moho64ui_OpenURLDryRun", l_OpenURLDryRun);
  lua_register(L, "moho64ui_OpenedURL", l_OpenedURL);
  lua_register(L, "moho64ui_ListFiles", l_ListFiles);
  // moho64ui_SimOrderVersion() -> this engine's parallel order's version (moho::Sim::kSimOrderVersion), the one a new
  // game in our own order is made with and records (Options.RemasterSimOrderVersion); for the tests
  lua_register(L, "moho64ui_SimOrderVersion", [](lua_State* S) -> int {
    lua_pushnumber(S, moho::Sim::kSimOrderVersion);
    return 1;
  });
  SetGlobal(L, "GameTick", l_GameTick);
  SetGlobal(L, "HasCommandLineArg", l_HasCommandLineArg);
  SetGlobal(L, "GetCommandLineArg", l_GetCommandLineArg);
  SetGlobal(L, "GetCurrentUIState", l_GetCurrentUIState);
  SetGlobal(L, "DebugFacilitiesEnabled", l_DebugFacilitiesEnabled);
  SetGlobal(L, "SetFrontEndData", l_SetFrontEndData);
  SetGlobal(L, "GetFrontEndData", l_GetFrontEndData);
  SetGlobal(L, "Random", l_Random);

  // The front end: no session runs, no world loads, and no GPGNet is connected (sending to it
  // does nothing).
  static const lua_CFunction kFalse = [](lua_State* S) -> int {
    lua_pushboolean(S, 0);
    return 1;
  };
  static const lua_CFunction kNothing = [](lua_State*) -> int { return 0; };
  for (const char* name : {"SessionIsActive", "SessionIsReplay", "WorldIsPlaying", "GpgNetActive"})
    SetGlobal(L, name, kFalse);
  // WorldIsLoading(): from the launch call until the world is loaded (FA exe 0x88df50: the session
  // states Preload and Loading); FAF's loading screen shows its tips while it says so.
  SetGlobal(L, "WorldIsLoading", [](lua_State* S) -> int {
    const auto& loading = UserState::From(S)->config().worldLoading;
    lua_pushboolean(S, loading && loading() ? 1 : 0);
    return 1;
  });
  // moho64ui_Build() -> { commit = "1a2b3c4d", date = "2026-11-27" }: the build that runs (build_ui.py's stamp: the
  // commit it was built from and that commit's date; date "" where git gave none). Ours, for the main menu's line
  // "build of ..." (ui/data/lua/whatsnew.lua).
  lua_register(L, "moho64ui_Build", [](lua_State* S) -> int {
    lua_newtable(S);
    lua_pushstring(S, "commit");
    lua_pushstring(S, kBuildCommit);
    lua_rawset(S, -3);
    lua_pushstring(S, "date");
    // (MOHO64UI_BUILD_DATE=<date>: another date said, for the stored pictures of the main menu, whose line names it)
    static const char* const said = std::getenv("MOHO64UI_BUILD_DATE");
    lua_pushstring(S, said && *said ? said : kBuildDate);
    lua_rawset(S, -3);
    return 1;
  });
  // moho64ui_LoadStep() -> which step of a load is running, 1 to 5 (UserState::Config::loadStep), 0 while none loads:
  // ours, for the loading screen's line (ui/data/hook/lua/ui/game/gamemain.lua).
  lua_register(L, "moho64ui_LoadStep", [](lua_State* S) -> int {
    const auto& step = UserState::From(S)->config().loadStep;
    lua_pushnumber(S, step ? step() : 0);
    return 1;
  });
  SetGlobal(L, "GpgNetSend", kNothing);
  // moho64ui_MenuFlight() -> the main menu's flight as it stands (the host's own function for tests, app/menu_flight.h:
  // {state, map, tick, moment, loops, endTick, paused, fallbackReason, mode, ...}); nil without one.
  lua_register(L, "moho64ui_MenuFlight", [](lua_State* S) -> int {
    const auto& info = UserState::From(S)->config().menuFlightInfo;
    if (!info) return 0;
    info(S);
    return 1;
  });
  // moho64ui_RecoverDevice([mode]) -> true, or false and the reason (the host's own function for tests; ours, the
  // original has none): the program's recovery of a lost graphics device (app/game_session.h, ServeDevice; the
  // renderer's request 71 B) run at the next frame boundary. `mode` "check" (or none): though the device is not lost;
  // "lose": the program's own device really lost first (only in a run with --shader-cache), the next frame drawn
  // notices and the boundary after it recovers; "wear": the same, counted as a loss of the card's own (the third within a
  // minute closes the program); "fail": a recovery that finds no device played through, at whose
  // end the program closes. What happened: moho64ui_DeviceState().recoveries and .last.
  lua_register(L, "moho64ui_RecoverDevice", [](lua_State* S) -> int {
    const auto& recover = UserState::From(S)->config().recoverDevice;
    if (!recover) return 0;
    std::string why;
    const bool asked = recover(luaL_optstring(S, 1, "check"), &why);
    lua_pushboolean(S, asked);
    if (asked) return 1;
    lua_pushstring(S, why.c_str());
    return 2;
  });
  // moho64ui_DeviceState() -> how the pictures and their device stand (GameSession::PushDeviceState names the
  // fields); nil without a host that has them.
  lua_register(L, "moho64ui_DeviceState", [](lua_State* S) -> int {
    const auto& state = UserState::From(S)->config().deviceState;
    if (!state) return 0;
    state(S);
    return 1;
  });
  // moho64ui_SettingsHeld() -> the seconds the picture has been held for changed graphics settings, 0 when it is not
  // (ours; asked each frame by /moho64ui/lua/settingsline.lua).
  lua_register(L, "moho64ui_SettingsHeld", [](lua_State* S) -> int {
    const auto& held = UserState::From(S)->config().settingsHeld;
    lua_pushnumber(S, held ? held() : 0);
    return 1;
  });
  // GetAntiAliasingOptions(): the anti-aliasing sample counts the graphics card offers (the game's
  // Fidelity Presets take the last as Ultra's, the middle one as High's). Here the renderer's:
  // 2 and 4 samples (its scene draws with 1, 2 or 4).
  SetGlobal(L, "GetAntiAliasingOptions", [](lua_State* L) -> int {
    lua_newtable(L);
    lua_pushnumber(L, 2);
    lua_rawseti(L, -2, 1);
    lua_pushnumber(L, 4);
    lua_rawseti(L, -2, 2);
    return 1;
  });
}

}  // namespace moho::ui
