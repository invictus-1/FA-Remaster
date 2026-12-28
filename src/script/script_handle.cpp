#include "script/script_handle.h"

#include <atomic>
#include <cstdlib>
#include <vector>

#include "script/script_state.h"
#include "sim/script_object.h"

namespace moho {
namespace {

const char* kBoxMeta = "moho64.cobject";

}  // namespace

void RegisterObjectHandle(lua_State* L) {
  luaL_newmetatable(L, kBoxMeta);
  // (the registry keeps the table for the state's life, so its address stays good; host pointer 3 is free: 0 the
  // ScriptState, 1 the Sim, 2 the SimBlueprints)
  lua_setextra(L, 3, const_cast<void*>(lua_topointer(L, -1)));
  lua_pop(L, 1);
}

bool IsObjectHandleMeta(lua_State* L, int idx) {
  const void* meta = lua_getextra(L, 3);
  if (meta) return lua_type(L, idx) == LUA_TTABLE && lua_topointer(L, idx) == meta;
  // a state whose host made the metatable by hand (luaL_newmetatable, no RegisterObjectHandle): looked up by name,
  // as before 5397f39 (the interface's states had every destroyed control answer IsDestroyed false, ui 2026-10-25)
  if (idx < 0 && idx > LUA_REGISTRYINDEX) idx = lua_gettop(L) + idx + 1;
  luaL_getmetatable(L, kBoxMeta);
  const bool same = lua_rawequal(L, idx, -1) != 0;
  lua_pop(L, 1);
  return same;
}

ScriptObject::~ScriptObject() { UnbindLua(); }

namespace {
// (Changed by the match's own thread only. No vector: it would lie in the memory of the game that made it first.)
struct ThinkStates {
  ThinkTwins* at[20];
  int n = 0;
  bool empty() const { return !n; }
  ThinkTwins** begin() { return at; }
  ThinkTwins** end() { return at + n; }
} g_thinkStates;
std::atomic<lua_State*> g_thinkMatch{nullptr};  // (compared by the interface's thread too: UnbindLua)
}  // namespace

ThinkTwins::ThinkTwins(lua_State* L, lua_State* match, Make make) : L_(L), match_(match), make_(make) {
  Listen();
  ScriptState::From(L)->twins = this;
}
ThinkTwins::~ThinkTwins() {
  for (auto& [o, t] : twins_)
    if (t.box) *t.box = nullptr;
  g_thinkStates.n = static_cast<int>(std::remove(g_thinkStates.begin(), g_thinkStates.end(), this) - g_thinkStates.begin());
  if (g_thinkStates.empty()) g_thinkMatch.store(nullptr, std::memory_order_relaxed);
  ScriptState::From(L_)->twins = nullptr;
}
void ThinkTwins::Listen() {
  if (std::find(g_thinkStates.begin(), g_thinkStates.end(), this) != g_thinkStates.end()) return;
  if (g_thinkStates.n == static_cast<int>(std::size(g_thinkStates.at))) abort();  // (a player has one at most, and there are 16)
  g_thinkStates.at[g_thinkStates.n++] = this;
  g_thinkMatch.store(match_, std::memory_order_relaxed);
}
void ThinkTwins::Forget() { g_thinkStates.n = 0, g_thinkMatch.store(nullptr, std::memory_order_relaxed); }
ThinkTwins* ThinkTwins::Of(lua_State* L) { return g_thinkStates.empty() ? nullptr : ScriptState::From(L)->twins; }
ThinkTwins::Twin& ThinkTwins::Get(lua_State* L, ScriptObject* obj) {
  auto it = twins_.find(obj);
  if (it != twins_.end()) return it->second;
  lua_newtable(L);
  const int t = lua_gettop(L);
  void** box = static_cast<void**>(lua_newuserdata(L, sizeof(void*)));
  *box = obj;
  lua_gpg_checkgc(L);
  lua_gpg_rawgetstr(L, LUA_REGISTRYINDEX, "moho64.cobject");
  lua_setmetatable(L, -2);
  lua_pushcobjectkey(L);
  lua_insert(L, -2);
  lua_rawset(L, t);
  lua_pushvalue(L, t);
  Twin tw;
  tw.ref = luaL_ref(L, LUA_REGISTRYINDEX);
  tw.box = box;
  Twin& kept = twins_.emplace(obj, tw).first->second;  // (before make: its fields may ask for the object again)
  make_(L, obj);  // the table on top: class and fields
  lua_settop(L, t - 1);
  return kept;
}
void ThinkTwins::Push(lua_State* L, ScriptObject* obj) { lua_rawgeti(L, LUA_REGISTRYINDEX, Get(L, obj).ref); }
bool ThinkTwins::PushGone(lua_State* L, const void* table) {
  auto it = gone_.find(table);
  if (it == gone_.end()) return false;
  lua_rawgeti(L, LUA_REGISTRYINDEX, it->second.ref);
  return true;
}
void ThinkTwins::Beat(unsigned tick) {
  tick_ = tick;
  for (; !goneInOrder_.empty() && goneInOrder_.front().second <= tick; goneInOrder_.pop_front()) {
    auto it = gone_.find(goneInOrder_.front().first);
    if (it == gone_.end()) continue;
    luaL_unref(L_, LUA_REGISTRYINDEX, it->second.ref);
    luaL_unref(match_, LUA_REGISTRYINDEX, it->second.match);
    gone_.erase(it);
  }
}
void ThinkTwins::Drop(ScriptObject* obj, const void* table, int matchRef) {
  auto it = twins_.find(obj);
  if (it != twins_.end() && !gone_.count(table)) {
    lua_rawgeti(L_, LUA_REGISTRYINDEX, it->second.ref);
    const int ref = luaL_ref(L_, LUA_REGISTRYINDEX);
    lua_rawgeti(match_, LUA_REGISTRYINDEX, matchRef);
    gone_[table] = {ref, luaL_ref(match_, LUA_REGISTRYINDEX), tick_ + kGoneBeats};
    goneInOrder_.emplace_back(table, tick_ + kGoneBeats);
  }
  if (it == twins_.end()) return;
  if (obj->typeBits & kTypeUnit) {  // (as the match's own table says from then on)
    lua_rawgeti(L_, LUA_REGISTRYINDEX, it->second.ref);
    lua_pushstring(L_, "Dead");
    lua_pushboolean(L_, 1);
    lua_rawset(L_, -3);
    lua_pop(L_, 1);
  }
  if (obj->typeBits & kTypeProp) {  // (what it was worth and where it lay: the match's own table still says so afterwards)
    lua_rawgeti(L_, LUA_REGISTRYINDEX, it->second.ref);
    for (const char* k : {"MaxMassReclaim", "MaxEnergyReclaim", "CachePosition"}) {
      lua_pushstring(L_, k);
      lua_pushstring(L_, k);
      lua_gettable(L_, -3);
      lua_rawset(L_, -3);
    }
    lua_pop(L_, 1);
  }
  *it->second.box = nullptr;
  luaL_unref(L_, LUA_REGISTRYINDEX, it->second.ref);
  if (it->second.positionRef != LUA_NOREF) luaL_unref(L_, LUA_REGISTRYINDEX, it->second.positionRef);
  twins_.erase(it);
}

void ScriptObject::UnbindLua() {
  if (!g_thinkStates.empty() && L_ && ref_ != LUA_NOREF && L_ == g_thinkMatch.load(std::memory_order_relaxed)) {  // (not the interface's own)
    lua_rawgeti(L_, LUA_REGISTRYINDEX, ref_);
    const void* table = lua_topointer(L_, -1);
    lua_pop(L_, 1);
    for (ThinkTwins* t : g_thinkStates) t->Drop(this, table, ref_);
  }
  if (box_) *box_ = nullptr;
  box_ = nullptr;
  if (L_ && ref_ != LUA_NOREF) luaL_unref(L_, LUA_REGISTRYINDEX, ref_);
  ref_ = LUA_NOREF;
}

namespace {
std::atomic<uint32_t> g_rebinds{0};  // (ObjectRebinds; the simulation's and the interface's states count here)
}  // namespace
uint32_t ObjectRebinds() { return g_rebinds.load(std::memory_order_relaxed); }

void BindObject(lua_State* L, int idx, ScriptObject* obj) {
  if (idx < 0) idx = lua_gettop(L) + idx + 1;
  obj->UnbindLua();
  lua_rawgetcobject(L, idx);  // (a table that already has a box: the scheduler's kept boxes are looked up again)
  if (!lua_isnil(L, -1)) {
    g_rebinds.fetch_add(1, std::memory_order_relaxed);
    // The object whose own table this was lets go of its box: the collector frees it, and the object's end would write
    // there (a script that calls two base classes' __init on one table). Not where the table is a script's copy of
    // another object's: that box belongs to the other table still.
    void** old = static_cast<void**>(lua_touserdata(L, -1));
    ScriptObject* before = static_cast<ScriptObject*>(*old);
    if (before && before->box_ == old && before->ref_ != LUA_NOREF) {
      lua_rawgeti(L, LUA_REGISTRYINDEX, before->ref_);
      if (lua_rawequal(L, -1, idx)) *old = nullptr, before->box_ = nullptr;
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  void** box = static_cast<void**>(lua_newuserdata(L, sizeof(void*)));
  *box = obj;
  lua_gpg_checkgc(L);  // luaL_getmetatable(L, kBoxMeta): the name's push (its collector check), then the raw get
  lua_gpg_rawgetstr(L, LUA_REGISTRYINDEX, kBoxMeta);
  lua_setmetatable(L, -2);
  lua_pushcobjectkey(L);
  lua_insert(L, -2);
  lua_rawset(L, idx);
  lua_pushvalue(L, idx);
  // Keep the reference with the main state (L may be a coroutine that goes away).
  obj->L_ = ScriptState::From(L)->L();
  obj->ref_ = luaL_ref(L, LUA_REGISTRYINDEX);
  obj->box_ = box;
}

void SetEndedHandle(lua_State* L, int t) {
  void** box = static_cast<void**>(lua_newuserdata(L, sizeof(void*)));
  *box = nullptr;
  lua_gpg_checkgc(L);
  lua_gpg_rawgetstr(L, LUA_REGISTRYINDEX, kBoxMeta);
  lua_setmetatable(L, -2);
  lua_pushcobjectkey(L);
  lua_insert(L, -2);
  lua_rawset(L, t);
}

void PushObject(lua_State* L, ScriptObject* obj) {
  if (!obj || obj->ref_ == LUA_NOREF) {
    lua_pushnil(L);
    return;
  }
  if (ThinkTwins* t = ThinkTwins::Of(L)) return t->Push(L, obj);
  lua_rawgeti(L, LUA_REGISTRYINDEX, obj->ref_);
}

ScriptObject* GetObject(lua_State* L, int idx) {
  if (!lua_istable(L, idx)) return nullptr;
  lua_rawgetcobject(L, idx);
  void** box = static_cast<void**>(lua_touserdata(L, -1));
  lua_pop(L, 1);
  return box ? static_cast<ScriptObject*>(*box) : nullptr;
}

ScriptObject* OptAnyObject(lua_State* L, int idx) {
  if (!lua_istable(L, idx)) luaL_error(L, "Expected a game object. (Did you call with '.' instead of ':'?)");
  lua_rawgetcobject(L, idx);
  void** box = static_cast<void**>(lua_touserdata(L, -1));
  lua_pop(L, 1);
  if (!box) luaL_error(L, "Expected a game object. (Did you call with '.' instead of ':'?)");
  return static_cast<ScriptObject*>(*box);
}

ScriptObject* CheckAnyObject(lua_State* L, int idx) {
  if (!lua_istable(L, idx)) luaL_error(L, "Expected a game object. (Did you call with '.' instead of ':'?)");
  lua_rawgetcobject(L, idx);
  void** box = static_cast<void**>(lua_touserdata(L, -1));
  lua_pop(L, 1);
  if (!box) luaL_error(L, "Expected a game object. (Did you call with '.' instead of ':'?)");
  if (!*box) {
    static const bool dbg = getenv("MOHO64_DEBUG_DESTROY") != nullptr;
    if (dbg) {  // which object (sim.cpp tags destroyed units)
      lua_pushstring(L, "_moho64_destroyed");
      lua_rawget(L, idx);
      const char* why = lua_tostring(L, -1);
      if (why) luaL_error(L, "Game object has been destroyed (%s)", why);
      lua_pop(L, 1);
    }
    luaL_error(L, "Game object has been destroyed");
  }
  return static_cast<ScriptObject*>(*box);
}

}  // namespace moho
