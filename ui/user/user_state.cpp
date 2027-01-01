#include "user/user_state.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

#include "user/keymap.h"
#include "user/events.h"
#include "user/notices.h"
#include "user/translation.h"
#include "user/retest.h"

#include "core/log.h"
#include "core/sim_heap.h"
#include "core/vfs.h"
#include "maui/control.h"
#include "maui/font.h"
#include "maui/host_call.h"
#include "script/script_state.h"
#include "script/threads.h"
#include "user/bindings.h"
#include "user/lua_sample.h"
#include "user/replay_timeline.h"
#include "sim/sim.h"
#include "sim/replay.h"
#include "sim/sim_snapshot.h"
#include "sim/sim_view.h"

extern "C" {
extern void (*lua_gpg_prof_gc)(lua_State* L, int end);  // (third_party/lua/lgc.c: around a collection's mark and sweep)
}

namespace moho::ui {

namespace {
// The long-frame log's watch on the Lua collections (MOHO64UI_LONG_FRAMES): whose state collected, and for how long.
std::vector<const UserState*> g_liveStates;  // (a session's state is made on the loading thread: g_liveStatesLock)
std::mutex g_liveStatesLock;
std::thread::id g_windowThread;
std::atomic<std::thread::id> g_mainThread;  // (OnMainThread: the first user state's)
void (*g_gcHookBefore)(lua_State*, int) = nullptr;  // (the engine's profile's, MOHO64_PROFILE_HITCH, when it was there first)
std::atomic<long long> g_beatThreadGcUs{0};
double NowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void LongFrameGcHook(lua_State* L, int end) {
  if (g_gcHookBefore) g_gcHookBefore(L, end);
  thread_local double began = 0;
  if (!end) {
    began = NowMs();
    return;
  }
  const double ms = NowMs() - began;
  if (std::this_thread::get_id() != g_windowThread) {
    g_beatThreadGcUs += static_cast<long long>(ms * 1000.0);
    return;
  }
  const auto* owner = static_cast<const UserState*>(lua_getextra(L, 1));
  bool ours;
  {
    std::lock_guard<std::mutex> lock(g_liveStatesLock);
    ours = std::find(g_liveStates.begin(), g_liveStates.end(), owner) != g_liveStates.end();
  }
  // (no text is made here: this may run inside the game's block of memory, which goes with the game)
  LongFrames().Note(ours ? "a Lua collection: the interface's state" : "a Lua collection: the simulation's state", ms,
                    lua_getgccount(L) / 1024);
}

// The chunks compiled ahead (UserState::PrecompileScripts): a registry table, file name -> its chunk.
const char kPrecompiledKey = 0;
// doscript(name [, env]) of the interface's states: the engine's own (src/script/core_bindings.cpp l_doscript: the
// file and its hooks as one chunk, LoadScriptWithHooks, its environment set, run), except that a chunk compiled ahead
// for that name is taken (once) instead of being compiled here. The same C function frame either way (a script's
// traceback is unchanged). import.lua keeps doscript as a local when it is first run, so this is in place before the
// state's first script (UserState's constructor).
int DoscriptAhead(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  const bool hasEnv = lua_istable(L, 2);
  bool kept = false;
  lua_pushlightuserdata(L, const_cast<char*>(&kPrecompiledKey));
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    if (lua_isfunction(L, -1)) {
      kept = true;
      lua_pushstring(L, name);
      lua_pushnil(L);
      lua_rawset(L, -4);  // (taken: a second doscript of the file compiles it again, as before)
      lua_remove(L, -2);
    } else {
      lua_pop(L, 2);
    }
  } else {
    lua_pop(L, 1);
  }
  if (!kept && LoadScriptWithHooks(L, name) != 0) return lua_error(L);
  if (hasEnv) {
    lua_pushvalue(L, 2);
    lua_setfenv(L, -2);
  }
  lua_call(L, 0, 0);
  return 0;
}
}  // namespace

double LongFramesVariable() {
  static const double value = [] {
    const char* v = std::getenv("MOHO64UI_LONG_FRAMES");
    if (!v) return -1.0;
    std::string s(v);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s == "off") return 0.0;
    char* end = nullptr;
    const double ms = std::strtod(v, &end);
    if (end != v) return ms > 0 ? ms : 0.0;  // (a number: "0" is off, no longer 16)
    return 16.0;                             // (a text that is not a number: as before)
  }();
  return value;
}

namespace {
bool g_liveWindowRun = false;
}  // namespace

void SetLiveWindowRun(bool live) { g_liveWindowRun = live; }

bool LongFrameDetail() {
  const double v = LongFramesVariable();
  return v > 0 || (v < 0 && g_liveWindowRun);
}

namespace {
// The log on at `ms` on this thread (it notes, and the Lua collections are watched from now on).
void LongFramesOn(LongFrameLog& l, double ms) {
  l.thresholdMs = ms;
  l.thread = g_windowThread = std::this_thread::get_id();
  if (lua_gpg_prof_gc != LongFrameGcHook) g_gcHookBefore = lua_gpg_prof_gc, lua_gpg_prof_gc = LongFrameGcHook;
}
}  // namespace

LongFrameLog& LongFrames() {
  static LongFrameLog log = [] {
    LongFrameLog l;
    if (const double v = LongFramesVariable(); v > 0) {
      LongFramesOn(l, v);
      Logf(LogLevel::Info, "moho64ui: frames longer than %.1f ms are logged (MOHO64UI_LONG_FRAMES=%s)", l.thresholdMs,
           std::getenv("MOHO64UI_LONG_FRAMES"));
    }
    return l;
  }();
  return log;
}

void LongFramesInWindow() {
  LongFrameLog& l = LongFrames();
  const double v = LongFramesVariable();
  if (v < 0 && l.thresholdMs <= 0) {
    LongFramesOn(l, LongFrameLog::kWindowDefaultMs);
    Logf(LogLevel::Info,
         "moho64ui: frames longer than %.1f ms are logged with what ran long in them (a live window's default; "
         "MOHO64UI_LONG_FRAMES=<ms> sets another, =0 or =off none), at most %d lines a minute",
         l.thresholdMs, LongFrameLimit::kLines);
  } else if (v == 0) {
    Logf(LogLevel::Info, "moho64ui: long frames are not logged (MOHO64UI_LONG_FRAMES=%s)", std::getenv("MOHO64UI_LONG_FRAMES"));
  }
}

std::string LongFrameLimit::Tick(double seconds) {
  if (from < 0 || seconds < from + kMinuteSeconds) return "";
  std::string line = Flush();
  from = -1, written = 0;
  return line;
}

bool LongFrameLimit::Take(double seconds, double ms, int frame) {
  if (from < 0) from = seconds, written = 0, held = 0, heldLongestMs = 0, heldLongestFrame = 0;
  if (written < kLines) return ++written, true;
  ++held;
  if (ms > heldLongestMs) heldLongestMs = ms, heldLongestFrame = frame;
  return false;
}

std::string LongFrameLimit::Flush() {
  if (held <= 0) return "";
  char buf[200];
  std::snprintf(buf, sizeof buf,
                "moho64ui: long frames: %d more in the minute from %.1f s not written (at most %d lines a minute), the "
                "longest %.1f ms (frame %d)",
                held, from, kLines, heldLongestMs, heldLongestFrame);
  held = 0, heldLongestMs = 0, heldLongestFrame = 0;
  return buf;
}

void LongFrameLog::Add(const char* what, double ms, int leftMB) {
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  notes.push_back({what, ms, leftMB});
}

std::string LongFrameLog::Entry::Text() const {
  return leftMB < 0 ? std::string(what) : "(" + std::string(what) + ", " + std::to_string(leftMB) + " MB left)";
}

std::string LongFrameCollectionForTests(Sim& sim, bool* outside) {
  LongFrameLog& log = LongFrames();
  std::vector<LongFrameLog::Entry>().swap(log.notes);  // (no room in it: the first note must grow it)
  {
    const simheap::InGame inGame(&sim);
    for (int i = 0; i < 2; ++i) {  // (the cycle under way ends, then a whole one: Sim::CollectorStep's own call)
      lua_gpg_gcdue(sim.L());
      lua_gpg_gcstep(sim.L(), 1);
    }
  }
  *outside = !log.notes.empty() && !simheap::Contains(log.notes.data());
  std::string text;
  for (const LongFrameLog::Entry& n : log.notes) {
    if (simheap::Contains(n.what)) *outside = false;
    text = n.Text();
  }
  return text;
}

void LongFrameLog::NoteAside(const std::string& what, double ms) {
  static const char* const kKinds[] = {"compute pipeline made ahead", "pipeline made ahead", "compute pipeline", "pipeline",
                                       "model made ahead", "model", "texture"};
  std::string kind;
  for (const char* k : kKinds)
    if (what.compare(0, std::strlen(k), k) == 0) {
      kind = k;
      break;
    }
  if (kind.empty()) kind = what.substr(0, what.find(' '));
  Aside* a = nullptr;
  for (Aside& x : asides)
    if (x.kind == kind) a = &x;
  if (!a) asides.push_back(Aside{kind}), a = &asides.back();
  ++a->count;
  a->ms += ms;
  if (const size_t d = what.find("(the driver "); d != std::string::npos) a->driverMs += std::atof(what.c_str() + d + 12);
  if (what.find(", kept)") != std::string::npos) ++a->kept;
  longestAsides.emplace_back(what, ms);
  std::stable_sort(longestAsides.begin(), longestAsides.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
  if (longestAsides.size() > 8) longestAsides.pop_back();
}

std::string LongFrameLog::AsideSummary() const {
  std::string s;
  char buf[160];
  for (const Aside& a : asides) {
    std::snprintf(buf, sizeof buf, "%s%s: %d, %.2f s", s.empty() ? "" : "; ", a.kind.c_str(), a.count, a.ms / 1000.0);
    s += buf;
    if (a.driverMs > 0 || a.kept > 0) std::snprintf(buf, sizeof buf, " (the driver %.2f s, %d kept)", a.driverMs / 1000.0, a.kept), s += buf;
  }
  if (!longestAsides.empty()) s += "; the longest:";
  for (const auto& [what, ms] : longestAsides) {
    std::snprintf(buf, sizeof buf, " %.0f ms ", ms);
    s += buf + what + ",";
  }
  if (!s.empty() && s.back() == ',') s.pop_back();
  return s;
}
double BeatThreadGcMs() { return static_cast<double>(g_beatThreadGcUs.load()) / 1000.0; }
bool OnMainThread() { return std::this_thread::get_id() == g_mainThread.load(); }

UserState::UserState(Vfs* vfs, Config config) : config_(std::move(config)) {
  std::thread::id none;
  g_mainThread.compare_exchange_strong(none, std::this_thread::get_id());  // (the first: the front end's, on the main thread)
  LongFrames();  // (the long-frame log's hooks, on the window's thread: made with the first state)
  {
    std::lock_guard<std::mutex> lock(g_liveStatesLock);
    g_liveStates.push_back(this);
  }
  state_ = std::make_unique<ScriptState>(ScriptState::Kind::User, vfs);
  state_->gameVersion = config_.gameVersion > 0 ? config_.gameVersion : NewGameVersion();
  state_->SetHookDirs(config_.hookDirs);
  lua_State* L = state_->L();
  // The engine's incremental collector (third_party/lua/lgcinc.c), stepped once a frame (Frame): Lua 5.0's own
  // collector stops the frame for a whole collection, 22-38 ms at 4K in a 4v4 every 30-40 s. Ours, not the
  // original's (it forces a full one every 5 s, IUIManager::UpdateFrameRate 0x84d267). MOHO64UI_GC=classic keeps
  // 5.0's (to compare).
  const char* gcMode = std::getenv("MOHO64UI_GC");
  incrementalGc_ = !(gcMode && std::string(gcMode) == "classic") && lua_gpg_setgcmode(L, 1) == 1;
  lua_setextra(L, 1, this);
  threads_ = std::make_unique<ThreadScheduler>(L);
  ui_ = std::make_unique<UiManager>();
  RegisterThreadBindings(L, threads_.get());
  LuaSampleAttach(L);  // (MOHO64UI_LUA_SAMPLE: where the scripts' time goes; nothing without it)
  RegisterUserClasses(L);
  RegisterPrefsBindings(L);
  RegisterNoticeBindings(L);
  RegisterTranslationBindings(L);
  RegisterEventBindings(L);
  RegisterCardMemoryBindings(L);
  RegisterReportBindings(L);
  RegisterRetestBindings(L);
  RegisterBasicBindings(L);
  RegisterControlBindings(L);
  RegisterFrameBindings(L);
  RegisterBitmapBindings(L);
  RegisterTextBindings(L);
  RegisterScrollbarBindings(L);
  RegisterItemListBindings(L);
  RegisterEditBindings(L);
  RegisterSimpleControlBindings(L);
  RegisterInputBindings(L);
  RegisterWindowTestBindings(L);
  RegisterLobbyBindings(L);
  RegisterSpecialFileBindings(L);
  RegisterKeyMapBindings(L);
  RegisterWorldViewBindings(L);
  RegisterSessionBindings(L);
  RegisterTimelineBindings(L);
  RegisterSoundBindings(L);
  RegisterUserUnitBindings(L);
  RegisterRangeBindings(L);
  RegisterWorldMeshBindings(L);
  RegisterMapPreviewBindings(L);
  RemoveTestHelpers(L);  // (outside a test run; before any script)
  lua_register(L, "doscript", DoscriptAhead);  // (the engine's, with the chunks compiled ahead: PrecompileScripts)
  InitFonts(vfs);
  if (!config_.prefsFile.empty()) LoadPrefs(L, config_.prefsFile);
  // Hooks of the active mods apply to the scripts of this state as well. (The original's front end
  // takes the active mods from the preferences; here they come from the host's mod list.)
  SetActiveMods(*state_, config_.modUids);
}

UserState::~UserState() {
  {
    std::lock_guard<std::mutex> lock(g_liveStatesLock);
    g_liveStates.erase(std::remove(g_liveStates.begin(), g_liveStates.end(), this), g_liveStates.end());
  }
  units.reset();
  ranges.reset();
  worldMeshes.reset();  // (its meshes let go of their Lua tables: before the state closes; a crash at the end of a run before)
  provider.reset();
  cameras.clear();
  ui_.reset();  // the controls let go of their Lua tables while the state is still there
  threads_.reset();
  state_.reset();
}

lua_State* UserState::L() const { return state_->L(); }

Sim* UserState::LiveSim(const char* where) {
  if (pretendBeat_ && !deliveringSync_ && config_.liveSim) {
    const char* in = CurrentBindingName();
    pretendWaits.push_back(std::string(*where ? where : "a script's call") + (*in ? " in " : "") + in);
  }
  if (config_.liveSim && config_.waitForBeat) {
    static const bool count = std::getenv("MOHO64UI_BEAT_LOG") != nullptr;
    if (count) {
      const auto t0 = std::chrono::steady_clock::now();
      config_.waitForBeat();
      const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      if (waited > 0.0005) {
        const char* in = CurrentBindingName();
        Logf(LogLevel::Info, "moho64ui: waited %.1f ms for the beat at %s%s%s", waited * 1000.0, *where ? where : "a script's call",
             *in ? " in " : "", in);
      }
    } else {
      config_.waitForBeat();
    }
  }
  return config_.liveSim;
}

void UserState::PretendBeatForTests(bool on) {
  if (on == pretendBeat_) return;
  pretendBeat_ = on;
  if (on) {
    pretendWaits.clear();
    realBeatRunning_ = config_.beatRunning;
    config_.beatRunning = [this]() { return (pretendBeat_ && !deliveringSync_) || (realBeatRunning_ && realBeatRunning_()); };
  } else {
    config_.beatRunning = realBeatRunning_;
    realBeatRunning_ = nullptr;
  }
}

bool UserState::BuildSite(const std::string& blueprint, const float at[3], float site[3], bool* canBuild) {
  if (!config_.liveSim) return false;
  if (auto snap = config_.liveSim->snapshots().Placement()) {
    PlacementQuery q;
    q.blueprint = blueprint;
    for (int i = 0; i < 3; ++i) q.position[i] = at[i];
    // (q.army stays 0: the test does not read it, and the live sim is not looked at here)
    return moho::BuildSiteOf(*snap, q, site, canBuild);
  }
  Sim* sim = LiveSim("a building's site (before the first copy)");
  return sim && moho::BuildSiteOf(*sim, blueprint, at, site, canBuild);
}

bool UserState::Reclaimable(const float at[3], float within, ReclaimableView* out, uint32_t armyMask) {
  if (!config_.liveSim) return false;
  auto seen = [&] { return GroundSeenAt(out->position[0], out->position[2]); };  // (nothing is told of black ground)
  if (auto snap = config_.liveSim->snapshots().Reclaim()) return moho::ReclaimableAt(*snap, at, within, out, armyMask) && seen();
  Sim* sim = LiveSim("the reclaimable prop (before the first copy)");
  return sim && moho::ReclaimableAt(*sim, at, within, out, armyMask) && seen();
}
bool UserState::Reclaimable(const ReclaimRay& ray, ReclaimableView* out, uint32_t armyMask) {
  if (!config_.liveSim) return false;
  auto seen = [&] { return GroundSeenAt(out->position[0], out->position[2]); };
  if (auto snap = config_.liveSim->snapshots().Reclaim()) return moho::ReclaimableOnRay(*snap, ray, out, armyMask) && seen();
  Sim* sim = LiveSim("the reclaimable prop under the mouse (before the first copy)");
  return sim && moho::ReclaimableOnRay(*sim, ray, out, armyMask) && seen();
}

UserState* UserState::From(lua_State* L) { return static_cast<UserState*>(lua_getextra(L, 1)); }

bool UserState::Boot() {
  bool ok = state_->DoScript(config_.bootScript);
  Logf(LogLevel::Info, "moho64ui: %s %s", config_.bootScript.c_str(), ok ? "ok" : "FAILED");
  return ok;
}

bool UserState::CallUiMain(const char* fn) {
  lua_State* L = state_->L();
  int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/uimain.lua");
  bool ok = lua_pcall(L, 1, 1, top + 1) == 0;
  if (ok) {
    lua_pushstring(L, fn);
    GetHostTable(L, -2);
    ok = lua_pcall(L, 0, 0, top + 1) == 0;
  }
  if (!ok) LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
  lua_settop(L, top);
  Logf(LogLevel::Info, "moho64ui: uimain.%s %s", fn, ok ? "ok" : "FAILED");
  return ok;
}

bool UserState::RunString(const std::string& code, const std::string& chunkName) {
  return state_->DoString(code, chunkName);
}

// The original's interface manager (FA exe 0x84cc50): the global __EngineStats, a root frame per
// head, then the main script.
void UserState::SetHeadSize(int width, int height) {
  config_.width = width, config_.height = height;
  ui_->Resize(width, height);
}

void UserState::SetSecondHead(int heads, int width, int height) {
  config_.heads = heads, config_.head1Width = width, config_.head1Height = height;
  if (heads >= 2) ui_->Resize(1, width, height);
}

int UserState::PrecompileScripts(const char* const* names, size_t count) {
  lua_State* L = state_->L();
  const int top = lua_gettop(L);
  lua_pushlightuserdata(L, const_cast<char*>(&kPrecompiledKey));
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushlightuserdata(L, const_cast<char*>(&kPrecompiledKey));
    lua_pushvalue(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
  }
  int kept = 0;
  for (size_t i = 0; i < count; ++i) {
    if (LoadScriptWithHooks(L, names[i]) != 0) {  // (left to doscript: its error comes where it came before)
      lua_pop(L, 1);
      continue;
    }
    lua_pushstring(L, names[i]);
    lua_insert(L, -2);
    lua_rawset(L, -3);
    ++kept;
  }
  lua_settop(L, top);
  return kept;
}

void UserState::DropPrecompiledScripts() {
  lua_State* L = state_->L();
  lua_pushlightuserdata(L, const_cast<char*>(&kPrecompiledKey));
  lua_pushnil(L);
  lua_rawset(L, LUA_REGISTRYINDEX);
}

void UserState::LinkSession(const Config& links) {
  config_.waitForBeat = links.waitForBeat;
  config_.readyViews = links.readyViews;
  config_.groundHeight = links.groundHeight;
  config_.surfaceHeight = links.surfaceHeight;
  config_.beatRunning = links.beatRunning;
  config_.syncsOwed = links.syncsOwed;
  config_.gameTime = links.gameTime;
  config_.commandSource = links.commandSource;
  config_.ownArmy = links.ownArmy;
  config_.world = links.world;
  config_.pace = links.pace;
  config_.timeline = links.timeline;
  config_.gameMoments = links.gameMoments;
  config_.watchMoment = links.watchMoment;
  config_.net = links.net;
  config_.multiplayer = links.multiplayer;
  SetHeadSize(links.width, links.height);
  SetSecondHead(links.heads, links.head1Width, links.head1Height);
}

bool UserState::StartMainScript() {
  lua_State* L = state_->L();
  SetEngineStats(L);  // (__EngineStats: engine_stats.cpp)
  // (a root frame per head: 0x84cdfc in a loop over the device's heads; head 1 the original's second head, DisplayMode)
  std::vector<std::pair<int, int>> sizes{{config_.width, config_.height}};
  if (config_.heads >= 2) sizes.push_back({config_.head1Width, config_.head1Height});
  if (const int failed = ui_->CreateRootFrames(L, sizes); failed >= 0) {
    Logf(LogLevel::Error, "CUIManager::Init - unable to create root frame for head %d.", failed);
    return false;
  }
  if (!CallUiMain("SetupUI")) return false;
  // The key handler's start (FA exe 0x839690): key names and the default bindings. Inferred:
  // that this comes after SetupUI.
  LoadKeyMappings(L);
  return true;
}

bool UserState::StartLoadingScreen() {
  uiState_ = "game";  // (the original's interface mode 3 from here: GetCurrentUIState() is "game")
  for (int h = 0; h < ui_->NumFrames(); ++h) ui_->GetFrame(h)->ClearChildren(state_->L());
  if (!CallUiMain("SetupUI") || !CallUiMain("StartGameUI")) return false;
  CallProvider("StartLoadingDialog");
  return true;
}

void UserState::EndLoadingScreen() {
  for (int h = 0; h < ui_->NumFrames(); ++h) ui_->GetFrame(h)->ClearChildren(state_->L());
  if (provider) provider->UnbindLua();
  provider.reset();
}

bool UserState::StartGame() {
  uiState_ = "game";
  return CallUiMain("StartGameUI");
}

void UserState::GameLoaded() {
  ++syncCount;
  RefreshUserUnits(state_->L());
  CopyFromSimulation();
  // CreateGameInterface(isReplay): a replay's screen has no orders panel (FAF's gamemain.lua 286).
  lua_State* L = state_->L();
  const int top = lua_gettop(L);
  lua_getglobal(L, "SessionIsReplay");
  const bool replay = lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0 && lua_toboolean(L, -1);
  lua_settop(L, top);
  // The original's order (DoInitializing 0x88c3f0, after the setup's beat): StopLoadingDialog
  // (0x88c577: FAF lays its fading "IN TRANSIT" cover over the screen), then CreateGameInterface
  // (0x88c5cd), then OnStart; the game's beats run after that.
  CallProvider("StopLoadingDialog");
  lua_pushboolean(L, replay ? 1 : 0);
  CallProvider("CreateGameInterface", 1);
  gameInterface = true;
  RetestScreenMade(L);  // (ours, only with --retest: the re-test panel made again over the game's screen if it was open)
}

bool UserState::AskToQuit() {
  lua_State* L = state_->L();
  const int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/uimain.lua");
  bool ok = lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1);
  if (ok) {
    lua_pushstring(L, "ShowEscapeDialog");
    GetHostTable(L, -2);
    ok = lua_isfunction(L, -1);
    if (ok) {
      lua_pushboolean(L, 1);
      ok = lua_pcall(L, 1, 0, top + 1) == 0;
    }
  }
  if (!ok && lua_isstring(L, -1)) Logf(LogLevel::Warning, "Error running '/lua/ui/uimain.lua:ShowEscapeDialog': %s", lua_tostring(L, -1));
  lua_settop(L, top);
  return ok;
}

bool UserState::StartFrontEnd() {
  uiState_ = "frontend";
  const bool ok = CallUiMain("StartFrontEndUI");
  RetestScreenMade(state_->L());  // (ours, only with --retest: the re-test panel over the front end if it was open)
  return ok;
}

double UserState::clockNow() const {
  if (!config_.liveClock) return now_;
  const double real = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  return now_ + std::clamp(real - frameBegan_, 0.0, 0.25);
}

void UserState::Frame(double seconds) {
  now_ += seconds;
  smoothFrame = smoothFrame > 0 ? smoothFrame * 0.9 + seconds * 0.1 : seconds;
  frameBegan_ = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  ++frame_;
  AdvanceTickFraction(seconds);  // (the game's clock first, as the original's SessionFrame)
  // A network game's disconnect dialog: the original calls uimain.UpdateDisconnectDialog() every playing frame right
  // after the session's frame (func_DoPlayingAction 0x88c7c0 -> 0x83d420, at 0x88c83e), the script deciding from
  // GetSessionClients whether a dialog shows. Ours: in a network game only (a local game's one client never needs it).
  // (The original's waiting state, DoWaiting 0x88c7b8, calls it too: so does this, every frame of a network game.)
  if (config_.net) {
    lua_State* L = state_->L();
    DeliverNetEvents(L);  // (the waiting dialog first: DoPostInitializing opens it, DoWaiting then updates this one)
    const int top = lua_gettop(L);
    lua_pushcfunction(L, ScriptTraceback);
    lua_getglobal(L, "import");
    lua_pushstring(L, "/lua/ui/uimain.lua");
    bool ok = lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1);
    if (ok) {
      lua_pushstring(L, "UpdateDisconnectDialog");
      GetHostTable(L, -2);
      ok = lua_isfunction(L, -1) && lua_pcall(L, 0, 0, top + 1) == 0;
      if (!ok && lua_isstring(L, -1))  // (the original's words, 0x83d4d1)
        Logf(LogLevel::Warning, "Error running '/lua/ui/uimain.lua:UpdateDisconnectDialog': %s", lua_tostring(L, -1));
    }
    lua_settop(L, top);
  } else if (!speedNotes.empty()) {
    DeliverSpeedNotes(state_->L());  // (a local game's or a replay's speed changes: as a network game's, above)
  }
  // The original's frame (CScApp::Main 0x8d1470, READ): WLD_Frame (0x8d1af6: the session's frame, its beats and their
  // OnSync), the cameras (RCamManager::Frame 0x8d1b52), the user Lua state's script threads (its CTaskStage, the
  // global 0x10a6340 that the user state's init 0x8c6659 sets, run by 0x409ac0 at 0x8d1b5d), the sounds, then the
  // controls' frame updates, their OnFrame (CUIManager slot 5, IUIManager::UpdateFrameRate 0x84d160, at 0x8d1bb1:
  // each root frame's CMauiFrame::Frame 0x7965a0), and only then the window is redrawn (CD3DDevice::Refresh 0x42e9e0
  // at 0x8d1c2e). So a control a script thread makes has had its first OnFrame before it is first drawn. FAF's ping
  // arrow (offscreenmarkerindicator.lua: a button laid over the whole world view until its first OnFrame places it
  // at the view's edge or hides it) flashed over the whole screen for a frame when the threads ran after the frame
  // updates (Chris's snapshot test, 2026-10-25, item 15). Our beats and their OnSync come after the frame is drawn
  // (GameSession::Advance), which is the same cycle. INFERRED: the chat and the console's lines where the session's
  // frame hands them over, before the threads.
  AdvanceCameras(state_->L(), static_cast<float>(seconds));
  DeliverChat(state_->L());
  DeliverConsoleLines(state_->L());  // (the console's lines from other threads: user/keymap.cpp)
  PumpLobbies(state_->L());  // (the lobby's network, before the threads: the original's lobby tasks on the user thread)
  threads_->RunTick(frame_);
  ui_->Update(state_->L(), static_cast<float>(seconds));
  // (the collector's step: every frame, menus and loading screens too, as an incremental state no longer collects by
  // itself; `point' always, the interface's collections need not fall on the game's beats)
  if (incrementalGc_) lua_gpg_gcstep(state_->L(), 1);
}

}  // namespace moho::ui
