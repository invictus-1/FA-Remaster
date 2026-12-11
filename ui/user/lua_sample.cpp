#include "user/lua_sample.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

using Clock = std::chrono::steady_clock;

struct Totals {
  std::unordered_map<std::string, double> run, frame;  // place -> ms (the whole run; this frame)
};
Totals& Sampled() {
  static Totals t;
  return t;
}
std::thread::id g_thread;  // (the thread that attached first: the window's; others are not counted)
Clock::time_point g_last;
const lua_State* g_lastState = nullptr;  // (the thread of the last event; none after a frame's start)

std::string PlaceOf(lua_Debug& d) {
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s:%d", d.short_src, d.linedefined);
  return buf;
}

// Every call and return of a function (Lua's or C's) in a sampled thread. The time since the last event, in the same
// thread, was spent by the Lua function running then, with whatever C it called: for a call, the caller's side of
// the stack (level 1 on); for a return, the returning function's (level 0 on); the nearest Lua function there takes
// it. With no Lua function there the time was C++'s own (the interface between two calls into Lua), and with another
// thread's event before it the switch went through C++: neither is counted.
void Hook(lua_State* L, lua_Debug* ar) {
  if (std::this_thread::get_id() != g_thread) return;
  const Clock::time_point now = Clock::now();
  const bool same = g_lastState == L;
  const double ms = std::chrono::duration<double, std::milli>(now - g_last).count();
  g_last = now, g_lastState = L;
  if (!same || ms <= 0) return;
  lua_Debug d;
  int level = ar->event == LUA_HOOKCALL ? 1 : 0;
  std::string place;
  for (; lua_getstack(L, level, &d); ++level)
    if (lua_getinfo(L, "S", &d) && d.what && d.what[0] == 'L') {
      place = PlaceOf(d);
      break;
    }
  if (place.empty()) return;
  // the outermost Lua function under it: what began the work (a handler, a thread's function)
  int deepest = level;
  while (lua_getstack(L, deepest + 1, &d)) ++deepest;
  for (int at = deepest; at > level; --at)
    if (lua_getstack(L, at, &d) && lua_getinfo(L, "S", &d) && d.what && d.what[0] == 'L') {
      place += " < " + PlaceOf(d);
      break;
    }
  Totals& t = Sampled();
  t.run[place] += ms;
  t.frame[place] += ms;
}

std::vector<std::pair<double, std::string>> Heaviest(const std::unordered_map<std::string, double>& m, size_t n) {
  std::vector<std::pair<double, std::string>> rows;
  rows.reserve(m.size());
  for (const auto& [place, ms] : m) rows.emplace_back(ms, place);
  std::partial_sort(rows.begin(), rows.begin() + std::min(n, rows.size()), rows.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  rows.resize(std::min(n, rows.size()));
  return rows;
}

// ForkThread with the switch on: the engine's (its upvalue), then the new thread (its result: the coroutine itself,
// threads.cpp l_ForkThread) gets the hook too, as Lua 5.0 gives a new thread none.
int ForkThreadSampled(lua_State* L) {
  const int n = lua_gettop(L);
  lua_pushvalue(L, lua_upvalueindex(1));
  lua_insert(L, 1);
  lua_call(L, n, LUA_MULTRET);
  if (lua_gettop(L) >= 1) {
    if (lua_State* co = lua_tothread(L, 1)) lua_sethook(co, Hook, LUA_MASKCALL | LUA_MASKRET, 0);
  }
  return lua_gettop(L);
}

}  // namespace

bool LuaSampleOn() {
  static const bool on = std::getenv("MOHO64UI_LUA_SAMPLE") != nullptr;
  return on;
}

void LuaSampleAttach(lua_State* L) {
  if (!LuaSampleOn()) return;
  if (g_thread == std::thread::id()) g_thread = std::this_thread::get_id();
  lua_sethook(L, Hook, LUA_MASKCALL | LUA_MASKRET, 0);
  lua_pushstring(L, "ForkThread");
  lua_rawget(L, LUA_GLOBALSINDEX);
  if (lua_iscfunction(L, -1)) {
    lua_pushcclosure(L, ForkThreadSampled, 1);
    lua_pushstring(L, "ForkThread");
    lua_insert(L, -2);
    lua_rawset(L, LUA_GLOBALSINDEX);
  } else {
    lua_pop(L, 1);
  }
}

void LuaSampleFrameStart() {
  if (!LuaSampleOn()) return;
  Sampled().frame.clear();
  g_lastState = nullptr;  // (the time before this frame's first event: not a script's)
}

void LuaSampleNoteFrame() {
  if (!LuaSampleOn()) return;
  static std::set<std::string> names;  // (a note's name must stay)
  static const size_t n = [] {
    const int v = std::atoi(std::getenv("MOHO64UI_LUA_SAMPLE"));
    return static_cast<size_t>(v > 0 ? v : 3);
  }();
  for (const auto& [ms, place] : Heaviest(Sampled().frame, n))
    LongFrames().Note(names.insert("(Lua: " + place + ")").first->c_str(), ms);
}

void LuaSampleReport() {
  if (!LuaSampleOn()) return;
  for (const auto& [ms, place] : Heaviest(Sampled().run, 30))
    Logf(LogLevel::Info, "moho64ui: Lua place %9.1f ms  %s", ms, place.c_str());
}

}  // namespace moho::ui
