#include "user/bindings.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "core/log.h"
#include "script/script_handle.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

struct ClassInfo {
  const char* cpp;   // engine class name (binding table)
  const char* lua;   // name in the `moho` table
  const char* base;  // engine base class or nullptr
};

// Engine classes of the user state and their names in `moho`. The names are the ones the game's
// scripts derive from (`Class(moho.bitmap_methods)`); UserUnit and CameraImpl are never derived
// from in the scripts, so their `moho` names are a guess (the class name).
const ClassInfo kClasses[] = {
    {"CMauiControl", "control_methods", nullptr},
    {"CMauiBitmap", "bitmap_methods", "CMauiControl"},
    {"CMauiBorder", "border_methods", "CMauiControl"},
    {"CMauiEdit", "edit_methods", "CMauiControl"},
    {"CMauiFrame", "frame_methods", "CMauiControl"},
    {"CMauiGroup", "group_methods", "CMauiControl"},  // no methods of its own
    {"CMauiHistogram", "histogram_methods", "CMauiControl"},
    {"CMauiItemList", "item_list_methods", "CMauiControl"},
    {"CMauiMesh", "mesh_methods", "CMauiControl"},
    {"CMauiMovie", "movie_methods", "CMauiControl"},
    {"CMauiScrollbar", "scrollbar_methods", "CMauiControl"},
    {"CMauiText", "text_methods", "CMauiControl"},
    {"CUIWorldView", "UIWorldView", "CMauiControl"},
    {"CUIMapPreview", "ui_map_preview_methods", "CMauiControl"},
    {"CMauiCursor", "cursor_methods", nullptr},
    {"CMauiLuaDragger", "dragger_methods", nullptr},
    {"CUIWorldMesh", "world_mesh_methods", nullptr},
    {"CLuaWldUIProvider", "WldUIProvider_methods", nullptr},
    {"CLobby", "lobby_methods", nullptr},
    {"CDiscoveryService", "discovery_service_methods", nullptr},
    {"CPathDebugger", "PathDebugger_methods", nullptr},
    {"ScriptedDecal", "userDecal_methods", nullptr},
    {"UserUnit", "UserUnit", nullptr},
    {"CameraImpl", "CameraImpl", nullptr},
    {"EntityCategory", "EntityCategory", nullptr},
    {"CPrefetchSet", "CPrefetchSet", nullptr},
};

struct BindingName {
  const char* set;
  const char* cls;
  const char* name;
};
const BindingName kBindings[] = {
#include "user/user_binding_names.inc"
};

const ClassInfo* FindClass(const char* cpp) {
  for (const auto& c : kClasses)
    if (std::strcmp(c.cpp, cpp) == 0) return &c;
  return nullptr;
}

std::string Qualified(const char* cls, const char* name) {
  return *cls ? std::string(cls) + ":" + name : std::string(name);
}

// The lists below are the process's, every user state's: a session's state is made, and its first scripts run, on
// the loading thread while the front end's state runs on the main thread (main.cpp). Their lock: g_listsLock.
std::mutex g_listsLock;
std::map<std::string, int>& StubCounts() {
  static std::map<std::string, int> m;
  return m;
}
std::set<std::string>& Built() {
  static std::set<std::string> s;
  return s;
}
void MarkBuilt(const std::string& name) {
  std::lock_guard<std::mutex> lock(g_listsLock);
  Built().insert(name);
}

int l_Stub(lua_State* L) {
  const char* name = lua_tostring(L, lua_upvalueindex(1));
  int n;
  {
    std::lock_guard<std::mutex> lock(g_listsLock);
    n = StubCounts()[name]++;
  }
  if (n == 0) Logf(LogLevel::Debug, "moho64ui: stub %s", name);
  return 0;
}

void PushStub(lua_State* L, const std::string& qualified) {
  lua_pushstring(L, qualified.c_str());
  lua_pushcclosure(L, l_Stub, 1);
}

}  // namespace

void PushUserClassTable(lua_State* L, const char* cppClass) {
  const ClassInfo* c = FindClass(cppClass);
  lua_pushstring(L, "moho");
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_pushstring(L, c ? c->lua : cppClass);
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

void RegisterUserClasses(lua_State* L) {
  // The `_c_object` handle's metatable, made as the engine makes it (script_handle.cpp): IsDestroyed knows it by the
  // address RegisterObjectHandle keeps (engine 5397f39); made here by hand it was not known, and every destroyed
  // control read as alive (FAF's main menu's veil then took the lobby's clicks).
  RegisterObjectHandle(L);
  lua_pushstring(L, "moho");
  lua_newtable(L);
  int moho = lua_gettop(L);
  for (const auto& c : kClasses) {
    lua_pushstring(L, c.lua);
    lua_newtable(L);
    lua_rawset(L, moho);
  }
  // Bases are entries of the derived class table; the game's class.lua flattens them.
  for (const auto& c : kClasses) {
    if (!c.base) continue;
    lua_pushstring(L, c.lua);
    lua_rawget(L, moho);
    lua_pushnumber(L, 1);
    lua_pushstring(L, FindClass(c.base)->lua);
    lua_rawget(L, moho);
    lua_rawset(L, -3);
    lua_pop(L, 1);
  }
  for (const auto& b : kBindings) {
    if (!*b.cls) continue;
    const ClassInfo* c = FindClass(b.cls);
    if (!c) {
      Logf(LogLevel::Debug, "moho64ui: no class table for %s", b.cls);
      continue;
    }
    lua_pushstring(L, c->lua);
    lua_rawget(L, moho);
    lua_pushstring(L, b.name);
    PushStub(L, Qualified(b.cls, b.name));
    lua_rawset(L, -3);
    lua_pop(L, 1);
  }
  lua_rawset(L, LUA_GLOBALSINDEX);  // moho = {...}
  for (const auto& b : kBindings) {
    if (*b.cls) continue;
    lua_pushstring(L, b.name);
    lua_rawget(L, LUA_GLOBALSINDEX);
    bool exists = !lua_isnil(L, -1);  // the functions every state has (LOG, doscript, ForkThread, ...)
    lua_pop(L, 1);
    if (exists) {
      MarkBuilt(b.name);
      continue;
    }
    lua_pushstring(L, b.name);
    PushStub(L, b.name);
    lua_rawset(L, LUA_GLOBALSINDEX);
  }
}

namespace {
// MOHO64UI_BINDING_PROFILE=1: every engine function the scripts call is timed (calls and time,
// its own and what it calls back into), and the costliest are logged at the end.
struct BindingCost {
  long long calls = 0;
  double seconds = 0;
  const char* name = "";  // (its key in BindingCosts: the map's keys stay where they are)
};
thread_local const char* g_bindingNow = "";  // the engine function running now (for UserState::LiveSim's log)
std::map<std::string, BindingCost>& BindingCosts() {
  static std::map<std::string, BindingCost> costs;  // (a map: the records stay where they are)
  return costs;
}
bool Profiling() {  // (MOHO64UI_BEAT_LOG too: its waits are logged with the function that waited; MOHO64UI_LONG_FRAMES set
                    // to a threshold, or a live window with it unset: a long frame names the functions that ran long in
                    // it. The cost was measured before the window's default took it on, 2026-11-27: user_state.h,
                    // LongFrameDetail)
  static const bool on = std::getenv("MOHO64UI_BINDING_PROFILE") != nullptr || std::getenv("MOHO64UI_BEAT_LOG") != nullptr ||
                         LongFrameDetail();
  return on;
}
int TimedBinding(lua_State* L) {
  auto f = reinterpret_cast<lua_CFunction>(lua_touserdata(L, lua_upvalueindex(1)));
  if (!OnMainThread()) return f(L);  // (a session's state on the loading thread: not counted, the counts are the frames')
  auto* cost = static_cast<BindingCost*>(lua_touserdata(L, lua_upvalueindex(2)));
  const char* outer = g_bindingNow;
  g_bindingNow = cost->name;
  const auto t0 = std::chrono::steady_clock::now();
  const int results = f(L);  // (an error leaves the call uncounted)
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  cost->seconds += took;
  LongFrames().Note(cost->name, took * 1000.0);
  ++cost->calls;
  g_bindingNow = outer;
  return results;
}
void PushBinding(lua_State* L, const std::string& name, lua_CFunction f) {
  if (!Profiling()) return lua_pushcfunction(L, f);
  BindingCost* cost;
  {
    std::lock_guard<std::mutex> lock(g_listsLock);
    auto& entry = *BindingCosts().try_emplace(name).first;
    entry.second.name = entry.first.c_str();
    cost = &entry.second;
  }
  lua_pushlightuserdata(L, reinterpret_cast<void*>(f));
  lua_pushlightuserdata(L, cost);
  lua_pushcclosure(L, TimedBinding, 2);
}
}  // namespace

bool BindingProfileOn() { return Profiling(); }
const char* CurrentBindingName() { return g_bindingNow; }
void AddProfileCost(const char* part, double seconds) {
  if (!Profiling() || !OnMainThread()) return;
  std::lock_guard<std::mutex> lock(g_listsLock);
  auto& entry = *BindingCosts().try_emplace(part).first;
  entry.second.seconds += seconds;
  LongFrames().Note(entry.first.c_str(), seconds * 1000.0);
  ++entry.second.calls;
}

void SetGlobal(lua_State* L, const char* name, lua_CFunction f) {
  lua_pushstring(L, name);
  PushBinding(L, name, f);
  lua_rawset(L, LUA_GLOBALSINDEX);
  MarkBuilt(name);
}

// The host's functions that only tests call (no script of ui/data does; suite/own_files.sh compares the two).
void RemoveTestHelpers(lua_State* L) {
  if (TestFileWritesAllowed()) return;
  static const char* const kForTests[] = {
      "moho64ui_AddNoticeForTests", "moho64ui_AltEnter", "moho64ui_BeatParts", "moho64ui_BeatTimes",
      "moho64ui_BuildGhosts", "moho64ui_CameraLodScale", "moho64ui_CameraShake", "moho64ui_CameraStep",
      "moho64ui_CanReclaimAt", "moho64ui_CineCamera", "moho64ui_ConsolePostFromThread", "moho64ui_ControlAt",
      "moho64ui_Cursor", "moho64ui_Describe", "moho64ui_DeviceState", "moho64ui_DragState", "moho64ui_EconomyMarks",
      "moho64ui_EdgeScroll", "moho64ui_Events", "moho64ui_FalseBlips", "moho64ui_GameMomentsCaptureForTests", "moho64ui_HandedGhosts",
      "moho64ui_IconColors", "moho64ui_InterfacePng", "moho64ui_Key", "moho64ui_KeyMapAction", "moho64ui_LifeBars",
      "moho64ui_ListFiles", "moho64ui_LongFrameCollectionForTests", "moho64ui_LongFrameLimitForTests",
      "moho64ui_Looks", "moho64ui_MapBorders", "moho64ui_MenuFlight", "moho64ui_ModelColors", "moho64ui_MouseButton",
      "moho64ui_MouseMove", "moho64ui_MouseWheel", "moho64ui_MovieStep", "moho64ui_NetTestForTests",
      "moho64ui_OpenURLDryRun", "moho64ui_OpenedURL", "moho64ui_OrderEtas", "moho64ui_OrderGraph", "moho64ui_PixelAt",
      "moho64ui_PngInfo", "moho64ui_PointerStands", "moho64ui_PrefsNotice", "moho64ui_PretendBeat",
      "moho64ui_PropSeenBy", "moho64ui_RangeRings", "moho64ui_ReclaimableAt", "moho64ui_RecoverDevice",
      "moho64ui_ReplayCaptureForTests", "moho64ui_ReplayWatchForTests", "moho64ui_ReplayWatchedForTests",
      "moho64ui_Resize", "moho64ui_RestartFrameStats", "moho64ui_RetestReadForTests", "moho64ui_ScriptEntities",
      "moho64ui_SdlCmdIsCtrl", "moho64ui_SdlKey", "moho64ui_SdlMods", "moho64ui_SdlMouse", "moho64ui_SdlText",
      "moho64ui_SentMessages", "moho64ui_SetFrameCostForTests", "moho64ui_SimOrderVersion", "moho64ui_SimPrint",
      "moho64ui_SoundAt", "moho64ui_SoundBanks", "moho64ui_SoundBanksRead", "moho64ui_SoundCategory",
      "moho64ui_SoundDevice", "moho64ui_SoundGround", "moho64ui_SoundInfo", "moho64ui_SoundListener",
      "moho64ui_SoundMeasure", "moho64ui_SoundMix", "moho64ui_SoundPlace", "moho64ui_SoundPlaceEcho",
      "moho64ui_SoundRemastered", "moho64ui_SoundTrace", "moho64ui_SoundVoices", "moho64ui_StopSpeedTest",
      "moho64ui_TranslationOfText", "moho64ui_Type", "moho64ui_UnitBuilt", "moho64ui_UserDecals", "moho64ui_ViewAt",
      "moho64ui_ViewNumber", "moho64ui_Views", "moho64ui_WindowFocus", "moho64ui_WindowPlaceRead",
      "moho64ui_WindowPoke", "moho64ui_WindowProbe", "moho64ui_WorldMeshes", "moho64ui_WriteFileForTests",
  };
  for (const char* name : kForTests) {
    lua_pushnil(L);
    lua_setglobal(L, name);
  }
}

void SetMethod(lua_State* L, const char* cppClass, const char* name, lua_CFunction f) {
  PushUserClassTable(L, cppClass);
  lua_pushstring(L, name);
  PushBinding(L, Qualified(cppClass, name), f);
  lua_rawset(L, -3);
  lua_pop(L, 1);
  MarkBuilt(Qualified(cppClass, name));
}

void ReportStubCalls() {
  for (auto& [name, n] : StubCounts()) Logf(LogLevel::Debug, "moho64ui: stub calls %6d %s", n, name.c_str());
  if (!Profiling()) return;
  std::vector<std::pair<double, std::string>> rows;
  for (const auto& [name, cost] : BindingCosts())
    if (cost.calls) rows.emplace_back(cost.seconds, name);
  std::sort(rows.rbegin(), rows.rend());
  for (size_t i = 0; i < rows.size() && i < 30; ++i) {
    const BindingCost& cost = BindingCosts()[rows[i].second];
    Logf(LogLevel::Info, "moho64ui: engine function %-40s %9.1f ms in all, %8lld calls, %7.3f ms a call", rows[i].second.c_str(),
         cost.seconds * 1000.0, cost.calls, cost.seconds * 1000.0 / static_cast<double>(cost.calls));
  }
}

void NoteRealGlobals(lua_State* L) {
  for (const auto& b : kBindings) {
    if (*b.cls) continue;
    {
      std::lock_guard<std::mutex> lock(g_listsLock);
      if (Built().count(b.name)) continue;
    }
    lua_pushstring(L, b.name);
    lua_rawget(L, LUA_GLOBALSINDEX);
    if (lua_iscfunction(L, -1) && lua_tocfunction(L, -1) != l_Stub) MarkBuilt(b.name);
    else if (lua_isfunction(L, -1) && !lua_iscfunction(L, -1)) MarkBuilt(b.name);  // (a script's own)
    lua_pop(L, 1);
  }
  // A category's operators are its metatable's, the core's (not moho.EntityCategory's stubs).
  const int top = lua_gettop(L);
  lua_pushstring(L, "ParseEntityCategory");
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_pushstring(L, "ALLUNITS");
  if (lua_isfunction(L, -2) && lua_pcall(L, 1, 1, 0) == 0 && lua_getmetatable(L, -1)) {
    for (const char* op : {"__add", "__mul", "__sub"}) {
      lua_pushstring(L, op);
      lua_rawget(L, -2);
      if (lua_isfunction(L, -1)) MarkBuilt(std::string("EntityCategory:") + op);
      lua_pop(L, 1);
    }
  }
  lua_settop(L, top);
}

void ListBindings() {
  int built = 0, total = 0;
  for (const auto& b : kBindings) {
    std::string q = Qualified(b.cls, b.name);
    bool isBuilt = Built().count(q) != 0;
    ++total;
    built += isBuilt;
    Logf(LogLevel::Info, "moho64ui: binding %-5s %s", isBuilt ? "built" : "stub", q.c_str());
  }
  Logf(LogLevel::Info, "moho64ui: %d of %d engine functions built", built, total);
}

}  // namespace moho::ui
