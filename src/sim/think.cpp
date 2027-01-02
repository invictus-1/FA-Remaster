// Computer players that think apart (sim/think.h): the traffic between the match's script state and the spaces' own. The
// news the match's scripts hand over, the fields of a game object that live in the match's state, and the orders, which
// are carried out there. In a phase (Phase, below) a space reads the match through its peek thread only: no string is
// made there, nothing is collected, nothing grows (lua_gpg_task_allow checks it).
#include "sim/think.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "core/log.h"
#include "core/sim_heap.h"
#include "core/vfs.h"
#include "core/workers.h"
#include "script/script_handle.h"
#include "script/script_state.h"
#include "script/threads.h"
#include "sim/blueprints.h"
#include "sim/hpath.h"
#include "sim/landnav.h"
#include "sim/replay.h"
#include "sim/script_object.h"
#include "sim/sim.h"
#include "sim/think_scripts.h"
#include "sim/units.h"

namespace moho {
namespace {

// The match's that L belongs to (its own state or one of its spaces'); nullptr: it has none, or has ended.
ThinkTraffic* TrafficOf(lua_State* L) {
  const ScriptState* s = ScriptState::From(L);
  return s ? s->traffic : nullptr;
}
using Clock = std::chrono::steady_clock;
double Since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

bool IsKey(lua_State* L, int i) { return lua_type(L, i) == LUA_TSTRING; }

// Push onto `to` what the value at idx of `from` is there: plain values, categories and game objects as they are, a
// blueprint as that state's own table, any other table as a copy. A function or anything else is nil.
// The tables of one Carry made so far (two fields may hold the same one): the first by its place on the stack, which it keeps
// until the end, the others in a list in the registry.
struct Copies {
  std::map<const void*, int> of;
  int first = 0, list = LUA_NOREF;
  void Add(lua_State* to, const void* table, int t) {
    if (of.empty()) {
      first = t;
    } else {
      if (list == LUA_NOREF) lua_newtable(to), list = luaL_ref(to, LUA_REGISTRYINDEX);
      lua_rawgeti(to, LUA_REGISTRYINDEX, list);
      lua_pushvalue(to, t);
      lua_rawseti(to, -2, static_cast<int>(of.size()));
      lua_pop(to, 1);
    }
    of.emplace(table, static_cast<int>(of.size()));
  }
  bool Push(lua_State* to, const void* table) const {
    auto it = of.find(table);
    if (it == of.end()) return false;
    if (it->second == 0) return lua_pushvalue(to, first), true;
    lua_rawgeti(to, LUA_REGISTRYINDEX, list);
    lua_rawgeti(to, -1, it->second);
    lua_remove(to, -2);
    return true;
  }
  void End(lua_State* to) { if (list != LUA_NOREF) luaL_unref(to, LUA_REGISTRYINDEX, list); }
};
void CarryFields(lua_State* from, int idx, lua_State* to, int t, Copies* seen, int depth);
void Carry(lua_State* from, int idx, lua_State* to, Copies* seen, int depth) {
  if (idx < 0) idx = lua_gettop(from) + idx + 1;
  lua_checkstack(to, 8);
  lua_checkstack(from, 8);
  switch (lua_type(from, idx)) {
    case LUA_TNUMBER: lua_pushnumber(to, lua_tonumber(from, idx)); return;
    case LUA_TBOOLEAN: lua_pushboolean(to, lua_toboolean(from, idx)); return;
    case LUA_TSTRING: lua_pushlstring(to, lua_tostring(from, idx), lua_strlen(from, idx)); return;
    case LUA_TUSERDATA:
      if (const uint64_t* bits = ToCategory(from, idx)) {
        uint64_t* out = PushCategory(to);
        std::memcpy(out, bits, static_cast<size_t>(CategoryWordCount(from)) * sizeof(uint64_t));
        return;
      }
      lua_pushnil(to);
      return;
    case LUA_TTABLE: break;
    default: lua_pushnil(to); return;
  }
  if (ScriptObject* o = GetObject(from, idx)) return PushObject(to, o);
  if (seen->Push(to, lua_topointer(from, idx))) return;
  lua_gpg_rawgetstr(from, idx, "BlueprintId");
  if (IsKey(from, -1)) {
    const SimBlueprints* own = SimBlueprints::From(to);
    if (const BlueprintInfo* bp = own->Find(lua_tostring(from, -1))) {
      lua_pop(from, 1);
      return own->PushTable(to, *bp);
    }
  }
  lua_pop(from, 1);
  if (ThinkTwins* twins = ThinkTwins::Of(to)) {  // (a game object that has ended: this space's own table of it, if it is still kept)
    lua_rawgetcobject(from, idx);
    const bool ended = !lua_isnil(from, -1);
    lua_pop(from, 1);
    if (ended && twins->PushGone(to, lua_topointer(from, idx))) return;
  }
  lua_newtable(to);
  const int t = lua_gettop(to);
  lua_rawgetcobject(from, idx);
  const bool gone = !lua_isnil(from, -1);  // (a game object that has ended)
  lua_pop(from, 1);
  if (gone) {  // its empty handle (an order over a list leaves it out, as in the match), its plain fields, the class of its kind, and what the match's table says of it by now
    SetEndedHandle(to, t);
    for (const char* k : {"UnitId", "EntityId", "Army", "MaxMassReclaim", "MaxEnergyReclaim", "IsWreckage", "CachePosition"}) {
      lua_gpg_rawgetstr(from, idx, k);
      if (!lua_isnil(from, -1)) {
        lua_pushstring(to, k);
        Carry(from, -1, to, seen, depth + 1);
        lua_rawset(to, t);
      }
      lua_pop(from, 1);
    }
    lua_pushstring(to, "Dead");
    lua_pushboolean(to, 1);
    lua_rawset(to, t);
    lua_pushstring(to, "__thinkGone");
    lua_rawget(to, LUA_GLOBALSINDEX);
    if (lua_isfunction(to, -1)) {
      lua_pushvalue(to, t);
      if (lua_pcall(to, 1, 0, 0) != 0) lua_pop(to, 1);
    } else {
      lua_pop(to, 1);
    }
    return;
  }
  if (depth >= 6) return;
  seen->Add(to, lua_topointer(from, idx), t);
  if (seen->of.size() > 2000) {
    if (seen->of.size() == 2001) Logf(LogLevel::Warning, "moho64 think: a table of more than 2000 tables is not carried whole");
    return;
  }
  // (what it has through its metatable first: a shell's DamageData is an empty table over its weapon's)
  if (lua_getmetatable(from, idx)) {
    const int meta = lua_gettop(from);
    lua_gpg_rawgetstr(from, meta, "__index");
    if (lua_istable(from, -1) && !lua_rawequal(from, -1, idx)) CarryFields(from, lua_gettop(from), to, t, seen, depth);
    lua_settop(from, meta - 1);
  }
  CarryFields(from, idx, to, t, seen, depth);
}

// The number and text keys of the table at idx, into the table t.
void CarryFields(lua_State* from, int idx, lua_State* to, int t, Copies* seen, int depth) {
  lua_pushnil(from);
  while (lua_next(from, idx)) {
    const int kt = lua_type(from, -2);
    if (kt == LUA_TNUMBER || kt == LUA_TSTRING) {
      // (a copy of the key: lua_tostring on a number would change it under lua_next)
      if (kt == LUA_TNUMBER) lua_pushnumber(to, lua_tonumber(from, -2));
      else lua_pushlstring(to, lua_tostring(from, -2), lua_strlen(from, -2));
      Carry(from, -1, to, seen, depth + 1);
      if (lua_isnil(to, -1)) lua_pop(to, 2);
      else lua_rawset(to, t);
    }
    lua_pop(from, 1);
  }
}
void Carry(lua_State* from, int idx, lua_State* to) {
  Copies seen;
  Carry(from, idx, to, &seen, 0);
  seen.End(to);
}

// The arguments first..last of `from`, then the call of the function below them on `to`, and its results back on `from`.
// The function (and whatever stands before the arguments) is on `to` already, `below` values of it.
int CallThere(lua_State* from, int first, int last, lua_State* to, int below, const char* what) {
  const int base = lua_gettop(to) - below;
  for (int i = first; i <= last; ++i) Carry(from, i, to);
  if (lua_pcall(to, below - 1 + (last >= first ? last - first + 1 : 0), LUA_MULTRET, 0) != 0) {
    lua_pushfstring(from, "%s: %s", what, lua_isstring(to, -1) ? lua_tostring(to, -1) : "?");
    lua_settop(to, base);
    return lua_error(from);
  }
  const int n = lua_gettop(to) - base;
  for (int i = 1; i <= n; ++i) Carry(to, base + i, from);
  lua_settop(to, base);
  return n;
}

// A script function of a game object, called from the think state: upvalue 1 its name. Not while the spaces think: the
// match's scripts stand still then. What such a script calls is an order or has a version of its own (kThinkMake).
int l_Method(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  if (!tr) return 0;  // (the match has ended)
  const char* name = lua_tostring(L, lua_upvalueindex(1));
  if (InParallelTask()) return luaL_error(L, "moho64 think: %s is a script function of the match", name);
  ScriptObject* o = CheckAnyObject(L, 1);
  lua_checkstack(tr->main, 40);
  PushObject(tr->main, o);
  const int self = lua_gettop(tr->main);
  lua_pushstring(tr->main, name);
  lua_gettable(tr->main, self);
  lua_insert(tr->main, self);  // function, self
  return CallThere(L, 2, lua_gettop(L), tr->main, 2, name);
}

// __index of a stand-in: upvalue 1 its kind's engine class, 2 the table of its own script functions, 3 the kept forwarders.
int l_Index(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  lua_settop(L, 2);
  lua_pushvalue(L, 2);
  lua_rawget(L, lua_upvalueindex(2));
  if (!lua_isnil(L, -1)) return 1;
  lua_pop(L, 1);
  ScriptObject* o = IsKey(L, 2) ? GetObject(L, 1) : nullptr;
  if (!o || !tr) {  // (gone, or the match has ended)
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    return 1;
  }
  if (!tr->own.empty() && !std::strncmp(lua_tostring(L, 2), tr->own.c_str(), tr->own.size())) return 0;  // (think.lua's Own)
  lua_State* M = ThinkSpace::Of(L)->peek;
  const int top = lua_gettop(M);
  PushObject(M, o);
  if (!lua_istable(M, -1)) {
    lua_settop(M, top);
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    return 1;
  }
  const char* key = lua_tostring(L, 2);
  if (lua_gpg_pushfound(M, key, lua_strlen(L, 2))) lua_gettable(M, -2);
  else lua_pushnil(M);
  const int type = lua_type(M, -1);
  if (type == LUA_TFUNCTION) {
    const bool engine = lua_iscfunction(M, -1);
    const lua_CFunction f = engine ? lua_tocfunction(M, -1) : nullptr;
    const bool plain = engine && !lua_getupvalue(M, -1, 1);
    lua_settop(M, top);
    if (engine) {
      lua_pushvalue(L, 2);
      lua_rawget(L, lua_upvalueindex(1));
      if (!lua_isnil(L, -1)) return 1;
      lua_pop(L, 1);
      // (an object of a kind that has no list of its own here, a manipulator: its questions; the rest runs in the match only, l_Method)
      if (plain && (!std::strncmp(key, "Get", 3) || !std::strncmp(key, "Is", 2) || !std::strncmp(key, "Been", 4))) {
        lua_pushcfunction(L, f);
        return 1;
      }
    }
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(3));
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, l_Method, 1);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, lua_upvalueindex(3));
    return 1;
  }
  if (type == LUA_TTABLE && !std::strcmp(key, "Sync")) {  // (FAF keeps a unit's Sync values in UnitData[id].Data)
    lua_gpg_rawgetstr(M, -1, "id");
    lua_gpg_rawgetstr(M, LUA_GLOBALSINDEX, "UnitData");
    lua_insert(M, -2);
    if (lua_istable(M, -2)) {
      lua_rawget(M, -2);
      if (lua_istable(M, -1)) {
        lua_gpg_rawgetstr(M, -1, "Data");
      }
    }
  }
  Carry(M, -1, L);
  lua_settop(M, top);
  // (what a wreck or a tree is worth and where it lies, asked for all the time and set when it is made: kept on the
  // stand-in; a later change: l_Forget)
  if ((o->typeBits & kTypeProp) &&
      (type == LUA_TNUMBER ? !std::strcmp(key, "MaxMassReclaim") || !std::strcmp(key, "MaxEnergyReclaim") : type == LUA_TTABLE && !std::strcmp(key, "CachePosition"))) {
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
  }
  return 1;
}

// __thinkIndex(engine class, own functions, script functions that are orders): the function above for one kind of
// object. The third table's are taken only where the object has a script function of that name in the match.
int l_MakeIndex(lua_State* L) {
  lua_settop(L, 3);
  lua_pushcclosure(L, l_Index, 3);
  return 1;
}

// __thinkScripted(object, names): of these engine functions, which the kind's own table answers, the ones a script of the
// object's class has replaced in the match become fields of the stand-in that run that script.
int l_Scripted(lua_State* L) {
  ScriptObject* o = GetObject(L, 1);
  if (!o) return 0;
  lua_State* M = ThinkSpace::Of(L)->peek;
  const int top = lua_gettop(M);
  PushObject(M, o);
  for (int i = 1; lua_istable(M, top + 1); ++i) {
    lua_settop(L, 2);
    lua_rawgeti(L, 2, i);
    if (!lua_isstring(L, 3)) break;
    if (lua_gpg_pushfound(M, lua_tostring(L, 3), lua_strlen(L, 3))) {
      lua_gettable(M, top + 1);
      if (lua_isfunction(M, -1) && !lua_iscfunction(M, -1)) {
        lua_pushvalue(L, 3);
        lua_pushvalue(L, 3);
        lua_pushcclosure(L, l_Method, 1);
        lua_rawset(L, 1);
      }
    }
    lua_settop(M, top + 1);
  }
  lua_settop(M, top);
  return 0;
}
// In the match's state, __thinkForget(prop): its reclaim values have been set anew: no space keeps the old ones (l_Index).
int l_Forget(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  ScriptObject* o = GetObject(L, 1);
  if (!o || !tr || InParallelTask()) return 0;
  for (const auto& space : *tr->spaces) {
    if (!space->twins || !space->twins->Has(o)) continue;
    lua_State* T = space->L();
    PushObject(T, o);
    for (const char* k : {"MaxMassReclaim", "MaxEnergyReclaim"}) {
      lua_pushstring(T, k);
      lua_pushnil(T);
      lua_rawset(T, -3);
    }
    lua_pop(T, 1);
  }
  return 0;
}

// __thinkSame(object, name, state): is the object's script function of that name the one of that state of its class (its
// table in the match: what a call there would run)?
int l_Same(lua_State* L) {
  ScriptObject* o = CheckAnyObject(L, 1);
  lua_State* M = ThinkSpace::Of(L)->peek;
  const int top = lua_gettop(M);
  PushObject(M, o);
  bool same = false;
  if (lua_istable(M, -1) && lua_gpg_pushfound(M, lua_tostring(L, 3), lua_strlen(L, 3))) {
    lua_gettable(M, top + 1);
    if (lua_istable(M, -1) && lua_gpg_pushfound(M, lua_tostring(L, 2), lua_strlen(L, 2))) {
      lua_gettable(M, top + 2);
      lua_gpg_pushfound(M, lua_tostring(L, 2), lua_strlen(L, 2));
      lua_gettable(M, top + 1);
      same = lua_isfunction(M, -1) && lua_rawequal(M, -1, -2);
    }
  }
  lua_settop(M, top);
  lua_pushboolean(L, same);
  return 1;
}

// __thinkPeek(name, key): the entry of one of the match's global tables
int l_Peek(lua_State* L) {
  lua_State* M = ThinkSpace::Of(L)->peek;
  const int top = lua_gettop(M);
  lua_gpg_rawgetstr(M, LUA_GLOBALSINDEX, luaL_checkstring(L, 1));
  bool found = lua_istable(M, -1);
  if (found && lua_type(L, 2) == LUA_TNUMBER) lua_pushnumber(M, lua_tonumber(L, 2));
  else found = found && lua_type(L, 2) == LUA_TSTRING && lua_gpg_pushfound(M, lua_tostring(L, 2), lua_strlen(L, 2));
  if (found) {
    lua_rawget(M, -2);
    Carry(M, -1, L);
  } else {
    lua_pushnil(L);
  }
  lua_settop(M, top);
  return 1;
}

// __thinkDo(object, name, ...): a function of a game object, engine or script, run in the match's state
int l_Do(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  if (!tr) return 0;  // (the match has ended)
  ScriptObject* o = GetObject(L, 1);
  if (!o) return 0;  // (gone since the order was given)
  const char* name = luaL_checkstring(L, 2);
  lua_checkstack(tr->main, 40);
  PushObject(tr->main, o);
  const int self = lua_gettop(tr->main);
  lua_pushstring(tr->main, name);
  lua_gettable(tr->main, self);
  lua_insert(tr->main, self);
  return CallThere(L, 3, lua_gettop(L), tr->main, 2, name);
}

// __thinkDoThread(object, name, ...): the same as a thread of the object's own (its ForkThread), for a script function that
// waits: an order is carried out under a pcall, across which nothing can wait
int l_DoThread(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  if (!tr) return 0;  // (the match has ended)
  ScriptObject* o = GetObject(L, 1);
  if (!o) return 0;  // (gone since the order was given)
  const char* name = luaL_checkstring(L, 2);
  lua_State* M = tr->main;
  lua_checkstack(M, 40);
  const int top = lua_gettop(M);
  PushObject(M, o);
  lua_pushstring(M, "ForkThread");
  lua_gettable(M, top + 1);
  lua_pushvalue(M, top + 1);
  lua_pushstring(M, name);
  lua_gettable(M, top + 1);
  lua_remove(M, top + 1);  // ForkThread, self, self[name]
  if (!lua_isfunction(M, -1)) {
    lua_settop(M, top);
    return luaL_error(L, "the unit has no %s", name);
  }
  CallThere(L, 3, lua_gettop(L), M, 3, name);
  return 0;
}

// __thinkCall(module path ('': the globals), function name, ...): a game function that acts in the match's state
int l_Call(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  if (!tr) return 0;  // (the match has ended)
  const char *module = luaL_checkstring(L, 1), *fn = luaL_checkstring(L, 2);  // (they stay on L's stack)
  lua_State* M = tr->main;
  lua_checkstack(M, 40);
  if (!*module) {
    lua_pushvalue(M, LUA_GLOBALSINDEX);
  } else {
    lua_pushstring(M, "import");
    lua_rawget(M, LUA_GLOBALSINDEX);
    lua_pushstring(M, module);
    if (lua_pcall(M, 1, 1, 0) != 0 || !lua_istable(M, -1)) {
      lua_pop(M, 1);
      return luaL_error(L, "%s is not there", module);
    }
  }
  lua_pushstring(M, fn);
  lua_rawget(M, -2);
  lua_remove(M, -2);
  return CallThere(L, 3, lua_gettop(L), M, 1, fn);
}

// The function `fn` of the mod's file `module` in the space, with values 3..n of the n on top of L: at once, or as a thread.
void SendTo(ThinkSpace& space, lua_State* L, const char* module, const char* fn, int n, bool now) {
  lua_State* T = space.L();
  lua_checkstack(T, 40);
  const int top = lua_gettop(T);
  lua_pushstring(T, "__thinkGet");
  lua_rawget(T, LUA_GLOBALSINDEX);
  lua_pushstring(T, module);
  lua_pushstring(T, fn);
  if (lua_pcall(T, 2, 1, 0) != 0 || !lua_isfunction(T, -1)) {
    Logf(LogLevel::Warning, "moho64 think: no %s in %s", fn, module);
    lua_settop(T, top);
    return;
  }
  const int f = lua_gettop(T);
  const int base = lua_gettop(L) - n;  // (n: with the module's and the function's name; 0: no arguments)
  for (int i = 3; i <= n; ++i) Carry(L, base + i, T);
  if (now) {
    if (lua_pcall(T, n > 2 ? n - 2 : 0, 0, 0) != 0) Logf(LogLevel::Warning, "Error running lua script: (news %s) %s", fn, lua_isstring(T, -1) ? lua_tostring(T, -1) : "?");
  } else {
    space.threads->Fork(T, f, n - 2);
  }
  lua_settop(T, top);
}

// The news kept since the last run, as threads of the space (in its phase: read through its peek thread).
void ThinkNews(ThinkSpace& space) {
  ThinkTraffic* const tr = TrafficOf(space.L());
  lua_State* M = space.peek;
  const int top = lua_gettop(M);
  for (const ThinkTraffic::Kept& k : tr->kept) {
    lua_checkstack(M, k.n + 8);
    lua_rawgeti(M, LUA_REGISTRYINDEX, k.ref);
    for (int i = 1; i <= k.n; ++i) lua_rawgeti(M, top + 1, i);
    lua_remove(M, top + 1);
    SendTo(space, M, lua_tostring(M, top + 1), lua_tostring(M, top + 2), k.n, false);
    lua_settop(M, top);
  }
}
void ThinkNewsDone(Sim& sim) {
  ThinkTraffic* const tr = TrafficOf(sim.L());
  for (const ThinkTraffic::Kept& k : tr->kept) luaL_unref(tr->main, LUA_REGISTRYINDEX, k.ref);
  tr->kept.clear();
}

// All spaces at the same time, on the pool: nothing of the match may change (docs/parallelism.md), each works in its own state.
template <class F>
void InSpace(ThinkTraffic* tr, size_t i, F&& run) {
  ThinkSpace& space = *(*tr->spaces)[i];
  lua_gpg_task_allow(space.L(), space.peek);
  const int was = simheap::tl_luaHeap;
  if (space.number <= 16) simheap::tl_luaHeap = simheap::kThinkHeap + space.number;
  run(space);
  simheap::tl_luaHeap = was;
  lua_gpg_task_allow(nullptr, nullptr);
}
template <class F>
void Phase(Sim& sim, F&& run) {
  ThinkTraffic* const tr = TrafficOf(sim.L());
  sim.workers().ParallelFor("think", tr->spaces->size(), 1, [&](size_t b, size_t e, int) {
    for (size_t i = b; i < e; ++i) InSpace(tr, i, run);
  });
}

// In the match's state, __thinkSend(module path, function name, ...): every think space runs that function, in a thread
// of its own where the match's script had forked it.
int l_Send(lua_State* L) {
  ThinkTraffic* const tr = TrafficOf(L);
  const char* module = luaL_checkstring(L, 1);
  const char* fn = luaL_checkstring(L, 2);
  const int n = lua_gettop(L);
  if (!tr) return 0;
  // Called from a running script (not as a thread's own function): it runs at once, as it did there, since what it is
  // told of may be gone afterwards (OnUnitDeath, from OnDestroy).
  lua_Debug ar;
  const bool now = lua_getstack(L, 2, &ar);
  if (std::find(tr->still.begin(), tr->still.end(), fn) != tr->still.end()) {  // (no prop, no unit that moves on the ground)
    ScriptObject* o = n >= 3 ? GetObject(L, 3) : nullptr;
    if (o && !(o->typeBits & kTypeUnit)) return 0;
    if (const Unit* u = o ? static_cast<const Unit*>(o) : nullptr; u && u->motion.bp && u->motion.bp->motionType >= kMotionLand && u->motion.bp->motionType < kMotionAmphibiousFloating) return 0;
  }
  if (now && n == 2) {  // (nothing to carry: the map's preparation at the end of loading, a second's work for each)
    const std::string mod = module, name = fn;
    ThinkPrepareAll(*Sim::From(L));
    for (const auto& space : *tr->spaces) lua_checkstack(space->peek, 1000);
    Phase(*Sim::From(L), [&](ThinkSpace& space) { SendTo(space, space.peek, mod.c_str(), name.c_str(), 0, true); });
  } else if (now) {
    for (const auto& space : *tr->spaces) SendTo(*space, L, module, fn, n, true);
  } else {  // kept until the spaces' next run; each takes it over by itself (ThinkNews)
    lua_newtable(L);
    for (int i = 1; i <= n; ++i) {
      lua_pushvalue(L, i);
      lua_rawseti(L, -2, i);
    }
    tr->kept.push_back({luaL_ref(L, LUA_REGISTRYINDEX), n});
  }
  return 0;
}

void Set(lua_State* L, const char* name, lua_CFunction f) {
  lua_pushstring(L, name);
  lua_pushcfunction(L, f);
  lua_rawset(L, LUA_GLOBALSINDEX);
}
// A field of the plan (the module of a think.lua, on top): pushed, without the globals behind it
void PlanField(lua_State* L, const char* name) { lua_gpg_rawgetstr(L, -1, name); }
bool PushPlan(lua_State* L, const std::string& plan) {
  lua_pushstring(L, "import");
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_pushstring(L, plan.c_str());
  if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) return true;
  Logf(LogLevel::Error, "moho64: %s: %s", plan.c_str(), lua_isstring(L, -1) ? lua_tostring(L, -1) : "gives no module");
  lua_pop(L, 1);
  return false;
}

}  // namespace

std::string ThinkPlanFile(lua_State* L, const Vfs& vfs) {
  const int top = lua_gettop(L);
  std::string found;
  lua_gpg_rawgetstr(L, LUA_GLOBALSINDEX, "__active_mods");
  for (int i = 1; lua_istable(L, top + 1) && found.empty(); ++i) {
    lua_rawgeti(L, top + 1, i);
    if (!lua_istable(L, -1)) break;
    lua_gpg_rawgetstr(L, -1, "location");
    if (lua_type(L, -1) == LUA_TSTRING) {
      const std::string file = std::string(lua_tostring(L, -1)) + "/think.lua";
      if (vfs.Exists(file)) found = file;
    }
    lua_settop(L, top + 1);
  }
  lua_settop(L, top);
  return found;
}

std::vector<std::unique_ptr<ThinkSpace>> ThinkSpacesFor(lua_State* L, const std::string& plan, const ReplayHeader& replay, size_t fromTeams) {
  std::vector<std::unique_ptr<ThinkSpace>> spaces;
  const int top = lua_gettop(L);
  if (!PushPlan(L, plan)) return spaces;
  PlanField(L, "Personality");
  const std::string begins = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
  lua_settop(L, top);
  if (begins.empty()) return spaces;
  std::map<int, ThinkSpace*> ofTeam;
  std::vector<std::pair<int, int>> others;  // (army, team) nobody thinks for
  // Each space holds the game's scripts, the blueprints and the mod's picture of the map once more (about 250 MB): not one for
  // every player of a match without teams.
  const char* const asked = getenv("MOHO64_THINK_SPACES");
  const size_t most = asked && std::atoi(asked) > 0 ? static_cast<size_t>(std::atoi(asked)) : 4;
  for (size_t a = 0; a < replay.armies.size(); ++a) {
    int team = 1;
    bool its = false;
    if (PushSerializedLua(L, replay.armies[a].options) && lua_istable(L, -1)) {
      lua_gpg_rawgetstr(L, -1, "AIPersonality");
      its = lua_type(L, -1) == LUA_TSTRING && !std::strncmp(lua_tostring(L, -1), begins.c_str(), begins.size());
      lua_pop(L, 1);
      lua_gpg_rawgetstr(L, -1, "Team");
      if (lua_isnumber(L, -1)) team = static_cast<int>(lua_tonumber(L, -1));
    }
    lua_settop(L, top);
    if (!its) {
      others.push_back({static_cast<int>(a), team});
      continue;
    }
    ThinkSpace*& sp = ofTeam[team > 1 ? team : -1 - static_cast<int>(a)];  // (team 1 is "no team")
    if (!sp && spaces.size() >= most) sp = spaces[(ofTeam.size() - 1) % most].get();  // (several teams in one, in turn)
    if (!sp) {
      spaces.push_back(std::make_unique<ThinkSpace>());
      sp = spaces.back().get();
      sp->number = static_cast<int>(spaces.size());
      // (its own chance, from the match's seed: other luck in every match, the same in its replay)
      std::seed_seq seed{static_cast<uint32_t>(replay.seed), 20261228u, static_cast<uint32_t>(sp->number)};
      sp->rng.seed(seed);
    }
    sp->armies.push_back(static_cast<int>(a));
  }
  // Two teams: what both work out for themselves (the map, its reclaim) costs about what thinking at the same time saves (measured
  // 28 December 2026: 0.96 of the speed; three teams 1.48, four 1.46, eight players 1.37 to 1.52). It pays once the path
  // searches run beside them as well. The word "teams" in a game's option means from three teams on and at most four spaces,
  // "teams2" from two teams on, with the path searches: a replay plays by them, so other numbers need another word.
  const char* const forced = getenv("MOHO64_THINK_APART");
  if (ofTeam.size() < fromTeams && !(forced && *forced == '1')) {
    if (!spaces.empty()) Logf(LogLevel::Info, "moho64: computer players of %zu team(s): they think in the match", ofTeam.size());
    spaces.clear();
  }
  for (const auto& [army, team] : others) {
    if (spaces.empty()) break;
    auto of = team > 1 ? ofTeam.find(team) : ofTeam.end();
    (of != ofTeam.end() ? of->second : spaces[0].get())->minds.push_back(army);
  }
  for (const auto& space : spaces)
    Logf(LogLevel::Info, "moho64: think space %d thinks for %zu computer player(s) (%s)", space->number, space->armies.size(), plan.c_str());
  return spaces;
}

ThinkSpace* ThinkSpaceOf(const std::vector<std::unique_ptr<ThinkSpace>>& spaces, int army) {
  for (const auto& space : spaces)
    if (space->Plays(army)) return space.get();
  return nullptr;
}

bool ThinkRunText(ScriptState& state, const char* text, const std::string& plan) {
  lua_State* L = state.L();
  lua_pushstring(L, "__thinkPlan");
  lua_pushstring(L, plan.c_str());
  lua_rawset(L, LUA_GLOBALSINDEX);
  return state.DoString(text, "@think space");
}

void ThinkTwinsBegin(ThinkSpace& space, lua_State* mainState) {
  space.twins = std::make_unique<ThinkTwins>(space.L(), mainState, [](lua_State* L, ScriptObject* o) {
    // (the new table on top) its class and the fields the game's scripts give the object when they make it
    const int t = lua_gettop(L);
    const uint32_t b = o->typeBits;
    const char* c = b & kTypeUnit ? "Unit" : b & kTypeProp ? "Prop" : b & kTypeProjectile ? "Projectile" : b & kTypeShield ? "Shield"
                    : b & kTypeWeapon ? "UnitWeapon" : b & kTypeBrain ? "CAiBrain" : b & kTypePlatoon ? "CPlatoon"
                    : b & kTypeNavigator ? "CAiNavigatorImpl" : "Entity";
    PushClassTable(L, c);
    lua_setmetatable(L, t);
    lua_pushstring(L, "__thinkMake");
    lua_rawget(L, LUA_GLOBALSINDEX);
    lua_pushvalue(L, t);
    lua_pushstring(L, c);
    PushClassTable(L, c);
    if (lua_pcall(L, 3, 0, 0) != 0) {
      Logf(LogLevel::Warning, "moho64 think space: a stand-in's fields: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
      lua_pop(L, 1);
    }
  });
  space.twins->space = &space;
}

bool ThinkSession(ThinkSpace& space, lua_State* L, const std::vector<std::unique_ptr<Army>>& armies) {
  // (the map's places and the players, then the classes: they read both when they are loaded)
  if (!space.state->DoString(kThinkSession, "@think session") || !space.state->DoString(kThinkMake, "@think space")) return false;
  lua_State* T = space.L();
  for (const auto& a : armies) {
    if (!a->brain) continue;
    lua_pushstring(T, "__thinkBrain");
    lua_rawget(T, LUA_GLOBALSINDEX);
    lua_pushnumber(T, a->index);
    PushObject(T, a->brain);
    int args = 2;
    for (const char* f : {"Name", "Nickname", "Human", "Civilian"}) {  // (as the match's own table has them)
      PushObject(L, a->brain);
      lua_pushstring(L, f);
      lua_rawget(L, -2);
      if (lua_type(L, -1) == LUA_TSTRING) lua_pushstring(T, lua_tostring(L, -1));
      else lua_pushboolean(T, lua_toboolean(L, -1));
      lua_pop(L, 2);
      ++args;
    }
    lua_pushboolean(T, space.Plays(a->index - 1));
    lua_pushboolean(T, space.Minds(a->index - 1));
    args += 2;
    if (lua_pcall(T, args, 0, 0) != 0) {
      Logf(LogLevel::Error, "moho64 think space %d: player %d: %s", space.number, a->index, lua_isstring(T, -1) ? lua_tostring(T, -1) : "?");
      lua_pop(T, 1);
      return false;
    }
  }
  return true;
}

std::unique_ptr<ThinkTraffic> ThinkTrafficBegin(lua_State* mainState, const std::vector<std::unique_ptr<ThinkSpace>>& spaces, const std::string& plan) {
  auto traffic = std::make_unique<ThinkTraffic>();
  traffic->main = mainState;
  traffic->spaces = &spaces;
  ScriptState::From(mainState)->traffic = traffic.get();
  for (const auto& space : spaces) space->state->traffic = traffic.get();
  const int top = lua_gettop(mainState);
  if (PushPlan(mainState, plan)) {
    PlanField(mainState, "Elsewhere");
    traffic->elsewhere = lua_isstring(mainState, -1) ? lua_tostring(mainState, -1) : "";
    lua_pop(mainState, 1);
    PlanField(mainState, "Own");
    traffic->own = lua_isstring(mainState, -1) ? lua_tostring(mainState, -1) : "";
    lua_pop(mainState, 1);
    PlanField(mainState, "Still");
    for (int i = 1; lua_istable(mainState, -1); ++i) {
      lua_rawgeti(mainState, -1, i);
      if (!lua_isstring(mainState, -1)) break;
      traffic->still.push_back(lua_tostring(mainState, -1));
      lua_pop(mainState, 1);
    }
  }
  lua_settop(mainState, top);
  for (const auto& space : spaces) {
    Set(space->L(), "__thinkIndex", l_MakeIndex);
    Set(space->L(), "__thinkCall", l_Call);
    Set(space->L(), "__thinkDo", l_Do);
    Set(space->L(), "__thinkDoThread", l_DoThread);
    Set(space->L(), "__thinkPeek", l_Peek);
    Set(space->L(), "__thinkSame", l_Same);
    Set(space->L(), "__thinkScripted", l_Scripted);
    space->peek = lua_newthread(mainState);  // (kept by the match's registry for good)
    luaL_ref(mainState, LUA_REGISTRYINDEX);
    lua_checkstack(space->peek, 1000);
  }
  Set(mainState, "__thinkSend", l_Send);
  return traffic;
}
void ThinkBeforeScripts(lua_State* L) { Set(L, "__thinkForget", l_Forget); }
// What the asking functions make or bring up to date when first asked, made before the spaces ask at the same time
void ThinkPrepareAll(Sim& sim) {
  ThinkTraffic* const tr = TrafficOf(sim.L());
  lua_State* L = sim.L();
  sim.EnsureUnitGrid();
  if (!tr->ready) {  // (every unit blueprint's data, once a match)
    tr->ready = true;
    for (int i = 0; i < sim.blueprints().EntityCount(); ++i)
      if (const BlueprintInfo* bp = sim.blueprints().ByEntityIndex(i); bp && bp->kind == BpKind::Unit) {
        GetUnitBpData(L, *bp);
        ThinkPrepareThreat(sim, *bp);
      }
  }
  ThinkPrepareNavigators(sim);
  ThinkPrepareSites(sim);
}

void ThinkRun(Sim& sim, unsigned tick, bool paths) {
  ThinkTraffic* const tr = TrafficOf(sim.L());
  const auto p0 = Clock::now();
  ThinkPrepareAll(sim);
  for (const auto& space : *tr->spaces) lua_checkstack(space->peek, 1000);  // (a collection may have cut it)
  for (const auto& space : *tr->spaces) space->twins->Beat(tick);
  const auto w0 = Clock::now();
  const auto think = [&](ThinkSpace& space) {
    const auto t0 = Clock::now();
    if (const auto me = std::this_thread::get_id(); space.lastThread != me) ++space.moves, space.lastThread = me;
    ThinkNews(space);
    const double tNews = Since(t0);
    space.threads->RunTick(tick);
    const double tRun = Since(t0);
    lua_gpg_gcstep(space.L(), (tick + 35) % 70 == 0);  // (its rare longer step not in the beat of the match's own)
    space.thinkMs += Since(t0), space.newsMs += tNews, space.gcMs += Since(t0) - tRun;
  };
  if (paths) {
    StageBeside beside;
    beside.count = tr->spaces->size();
    beside.run = [&](size_t i) { InSpace(tr, i, think); };
    beside.done = [&] { ThinkNewsDone(sim); };
    LandNavStageEnd(sim, &beside);
  } else {
    Phase(sim, think);
    ThinkNewsDone(sim);
  }
  tr->phaseMs += Since(w0);
  tr->prepareMs += Since(p0) - Since(w0);
  for (const auto& space : *tr->spaces) {
    const auto t0 = Clock::now();
    lua_State* T = space->L();
    lua_pushstring(T, "__thinkFlush");
    lua_rawget(T, LUA_GLOBALSINDEX);
    if (lua_pcall(T, 0, 0, 0) != 0) {
      Logf(LogLevel::Warning, "Error running lua script: (orders) %s", lua_isstring(T, -1) ? lua_tostring(T, -1) : "?");
      lua_pop(T, 1);
    }
    space->ordersMs += Since(t0);
  }
}
void ThinkTrafficEnd(ThinkTraffic* t, bool tell) {
  if (!t) return;
  if (tell) {
    for (const auto& space : *t->spaces)
      Logf(LogLevel::Info, "moho64: think space %d: thinking %.0f ms, orders %.0f ms, %zu stand-ins, %d KB, %d moves, news %.0f ms, collector %.0f ms", space->number, space->thinkMs,
           space->ordersMs, space->twins->Count(), lua_getgccount(space->L()), space->moves, space->newsMs, space->gcMs);
    Logf(LogLevel::Info, "moho64: think spaces: all of them together (by the rule teams2 with the path stage beside them) took %.0f ms, what is made ready before them %.0f ms", t->phaseMs, t->prepareMs);
  }
  for (const auto& space : *t->spaces) space->state->traffic = nullptr;
  ScriptState::From(t->main)->traffic = nullptr;
}

}  // namespace moho
