#include "core/fpenv.h"
#include "sim/entity_grid.h"
#include "sim/events.h"
#include "sim/prop_motor.h"
#include "sim/landnav.h"
#include "sim/sim.h"
#include "sim/think.h"
#include "sim/think_scripts.h"
#include "sim/steering.h"
#include "sim/enum_arg.h"
#include "sim/script_bits.h"
#include "core/dmath.h"
#include "sim/formation.h"
#include "sim/transport.h"
#include "sim/air.h"
#include "sim/collision.h"
#include "sim/combat.h"
#include "sim/intel.h"
#include "sim/build.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <typeinfo>

#include "core/keyed_rng.h"
#include "sim/write_trap.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <map>
#include <set>
#include <strings.h>

#include "core/backtrace.h"
#include "core/crash.h"
#include "core/hostfs.h"
#include "core/log.h"
#include "core/placement.h"
#include "core/profile.h"
#include "core/speculate.h"
#include "core/trace.h"
#include "core/sim_heap.h"
#include "core/workers.h"
#include "core/vfs.h"
#include "ai/map_analysis.h"
#include "ai/scripts.h"
#include "ai/unit_index.h"
#include "script/fastlib.h"
#include "script/script_state.h"
#include "script/threads.h"
#include "sim/commands.h"
#include "sim/effect_aliases.h"
#include "sim/motion.h"
#include "sim/navigation.h"
#include "sim/ai_brain.h"
#include "sim/ai_personality.h"
#include "sim/ai_platoon.h"
#include "sim/ai_threat.h"
#include "sim/ai_build.h"
#include "sim/session.h"
#include "sim/sim_snapshot.h"
#include "sim/sim_cache.h"
#include "sim/terrain.h"
#include "sim/units.h"
#include "sim/vecmath.h"

namespace moho {
namespace {
// The entity pass's prefetch (e1, 2026-10-31): the pass asks the memory system for the unit d turns ahead (its object's
// hot lines) and for the next unit's pose and aim arrays. A prefetch is only a hint: it reads nothing the program sees
// and writes nothing, so the game is the same bit for bit whatever d is. d = 2 (MOHO64_PREFETCH=<d> overrides; 0: off).
// Measured (quiet machine, same-moment pairs, 8 threads, 3 repeats): entity pass B3-16k -8.3% (tick -3.5%), B1 -3.0%
// (-0.5%), b8 -3.3% (-0.4%); d = 4 the same on b8 and less on B3 (-7.5%).
inline void PrefetchSpan(const void* p, size_t bytes) {
  const char* c = static_cast<const char*>(p);
  for (size_t o = 0; o < bytes; o += 64) __builtin_prefetch(c + o, 1, 3);
}
void PrefetchUnitObject(const Unit* u) {
  PrefetchSpan(u, 128);
  PrefetchSpan(&u->position, 64);
  PrefetchSpan(&u->poseQ, 64);
  PrefetchSpan(&u->motion, std::min<size_t>(sizeof(UnitMotion), 640));
  PrefetchSpan(&u->lastPosition, 64);
  PrefetchSpan(&u->weapons, 64);
  PrefetchSpan(&u->aimControllers, 64);
}
void PrefetchUnitArrays(const Unit* u) {
  if (!u->poseQ.empty()) PrefetchSpan(u->poseQ.data(), std::min<size_t>(u->poseQ.size() * sizeof(Quat), 1024));
  if (!u->poseP.empty()) PrefetchSpan(u->poseP.data(), std::min<size_t>(u->poseP.size() * sizeof(Vec3), 768));
  size_t k = 0;
  for (const AimController* c : u->aimControllers) {
    if (++k > 4) break;
    PrefetchSpan(c, 192);
  }
  if (u->motion.bp) __builtin_prefetch(u->motion.bp, 0, 3);
}
// Parallel order's beat-start snapshot (docs/parallel-mode.md 3.3, step 4.4), before phase A: what one unit's turn
// reads of ANOTHER unit, taken for every unit before any turn, so the reader sees the same whichever turn came first.
// Each unit's collision shape is held where the beat began (Sim::HoldShape; a turn's own hold is then a no-op), which is
// also the transform the others read (SeenPos); its layer, states, velocity, formation and an aircraft's body are copied
// (Unit::snap*). And the guard formation a guarded unit makes in its turn (UpdateGuardFormation: the formation's
// script, Lua) is made here, in the pass's order, from the same beat-start places its turn would have read.
// MOHO64_PAR_ENTITY_PHASES=A1,C1,C2 (debug, a bisection of the pool's phases): only the named ones on the pool
bool PhaseOnPool(const char* name) {
  static const char* v = getenv("MOHO64_PAR_ENTITY_PHASES");
  return !v || strstr(v, name) != nullptr;
}

// (2026-11-13: the per-unit part on the worker pool. A turn of it reads its own unit and writes its own unit only: the
// snapshot's fields and the held shape's own copy (Sim::HoldShape's first half). What is shared stays on the sim's
// thread, in the pass's order, from flags the turns leave: a blueprint's footprint grids still to make (a shared lazy
// cache, made by the first unit of the order that needs it, as before), the held shapes' list, and the guard
// formations (their formation code reads Lua). The game is the same as the one serial loop's: no turn reads what
// another writes; the grids and the list are made by the same units in the same order; the guard formations go as
// the loop went, and from the first call on (its Lua could in principle change another unit's guards) the rest of the
// order is tested as it stands, as the loop did.)
void BeatStartSnapshot(Sim& sim, const std::vector<Unit*>& order) {
  AirTiersReady(sim);  // (shared caches a turn would make at its first read: made here, step 4.6)
  enum : uint8_t { kNeedGrid = 1, kHeld = 2, kGuard = 4 };
  const size_t n = order.size();
  std::vector<uint8_t> flags(n, 0);
  const void* nav = &sim.navigation();
  sim.workers().ParallelFor("beat-start snapshot", n, 256, [&](size_t b, size_t e, int) {
    for (size_t i = b; i < e; ++i) {
      Unit* u = order[i];
      uint8_t f = 0;
      if (const MotionBlueprint* bp = u->motion.bp)
        if (bp->gridOwner != nav || (!bp->altFootprint.name.empty() && bp->altGridOwner != nav)) f |= kNeedGrid;
      if (!u->shapeHeld) {  // (Sim::HoldShape, but the list: below)
        u->shapeHeld = true;
        u->shapePos = u->position;
        u->shapeOri = u->orientation;
        f |= kHeld;
      }
      u->snapLayer = u->layer;
      u->snapStates = u->unitStates.Bits();
      u->snapVelocity = UnitVelocity(u);
      u->snapMotionVel = u->motion.vel;
      u->snapForm = u->form;
      if (u->motion.air) {
        const QuatW& q = u->motion.air->body.q;
        u->snapBodyQ[0] = q.w;
        u->snapBodyQ[1] = q.x;
        u->snapBodyQ[2] = q.y;
        u->snapBodyQ[3] = q.z;
        u->snapBodyL = u->motion.air->body.L;
      }
      if (!u->parentId && !u->guarders.empty() && !u->guardForm) f |= kGuard;
      flags[i] = f;
    }
  });
  for (size_t i = 0; i < n; ++i) {
    if (flags[i] & kNeedGrid) {
      const MotionBlueprint& bp = *order[i]->motion.bp;
      FootprintGrid(sim, bp);
      if (!bp.altFootprint.name.empty()) AltFootprintGrid(sim, bp);
    }
    if (flags[i] & kHeld) sim.heldShapes_.push_back(order[i]);
  }
  bool called = false;  // (a guard formation's code has run: from here on every unit is tested as it stands)
  for (size_t i = 0; i < n; ++i) {
    Unit* u = order[i];
    if (!called && !(flags[i] & kGuard)) continue;
    if (!u->parentId && !u->guarders.empty() && !u->guardForm) {
      UpdateGuardFormation(sim, u);
      called = true;
    }
  }
  sim.EnsureUnitGrid();
}
}  // namespace

namespace {


Sim* S(lua_State* L) { return Sim::From(L); }

// ---- globals -------------------------------------------------------------------------------

int l_ListArmies(lua_State* L) {
  lua_newtable(L);
  int i = 0;
  for (const auto& a : S(L)->armies()) {
    lua_pushstring(L, a->name.c_str());
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

int l_GetArmyBrain(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army %s", lua_tostring(L, 1) ? lua_tostring(L, 1) : "?");
  PushObject(L, a->brain);
  return 1;
}

// The simulation's own SessionIsReplay (score.lua asks it once an army is in focus).
int l_SessionIsReplay(lua_State* L) {
  lua_pushboolean(L, S(L)->isReplay);
  return 1;
}

// sim+0xa88 + 1, -1 stays -1 (0x75ce80). It is the focus of the last Sync: a pending change is not seen before
// the Sync that applies it (Sim::RequestFocusArmy).
int l_GetFocusArmy(lua_State* L) {
  lua_pushnumber(L, S(L)->focusArmy == -1 ? -1 : S(L)->focusArmy + 1);
  return 1;
}

// FAF's sim global SetFocusArmy(index0) (its exe's 0x128ce81, put in the sim's binding list 0xf5a124 by its patch
// at 0xfe4986..0xfe4a08, help "SetFocusArmy(armyIndex or -1)"; simInit.lua's MergeArmyPair calls it with the
// 0-based index of the army the focus army was merged into): lua_tonumber of argument 1, truncated, written to
// the pending focus SimDriver+0xb0. No argument count, no range check: it takes effect at this beat's Sync, as
// the interface's request does (Sim::RequestFocusArmy). Returns nothing.
int l_SetFocusArmy(lua_State* L) {
  S(L)->RequestFocusArmy(static_cast<int>(static_cast<float>(lua_tonumber(L, 1))));
  return 0;
}

int l_ArmyIsCivilian(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  lua_pushboolean(L, a && a->civilian);
  return 1;
}

// The army's damage handicap (army +0x1e0 when its flag +0x1dc is set; 0 otherwise). Nothing in
// the lobby sets one, so it is 0 (sim/damage.cpp applies none).
int l_ArmyGetHandicap(lua_State* L) {
  S(L)->GetArmy(L, 1);
  lua_pushnumber(L, 0);
  return 1;
}

int l_ArmyIsOutOfGame(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  lua_pushboolean(L, a && a->outOfGame);
  return 1;
}

int l_SetArmyOutOfGame(lua_State* L) {
  Sim& sim = *S(L);
  if (Army* a = sim.GetArmy(L, 1)) {
    if (sim.events && !a->outOfGame) sim.events->ArmyOut(*a);  // (sim/events.h: reads only)
    a->outOfGame = true;
  }
  return 0;
}

// SetArmyColor(army, r, g, b) and SetArmyShowScore(army, bool): kept for the interface (sim/sim_view.h)
int l_SetArmyColor(lua_State* L) {
  if (Army* a = S(L)->GetArmy(L, 1))
    for (int i = 0; i < 3; ++i) a->rgb[i] = static_cast<int>(luaL_checknumber(L, 2 + i));
  return 0;
}
int l_SetArmyShowScore(lua_State* L) {
  if (Army* a = S(L)->GetArmy(L, 1)) a->showScore = lua_toboolean(L, 2) != 0;
  return 0;
}

// ---- the campaign's army and map functions (ui REQUESTS 31) -----------------------------------------------------

// "%s\n  expected %d args, but got %d" (0xe0a220): every cfunc's first test, with the binding's help text
void ArgCount(lua_State* L, int n, const char* doc) {
  if (lua_gettop(L) != n) luaL_error(L, "%s\n  expected %d args, but got %d", doc, n, lua_gettop(L));
}
// LuaStackObject "integer" (lua_type must be a number, TypeError 0x4154b0), then _ftol2 0xa89cc0: truncation, out of
// range 0x80000000
int IntArg(lua_State* L, int idx) {
  if (lua_type(L, idx) != LUA_TNUMBER) luaL_typerror(L, idx, "integer");
  const double d = lua_tonumber(L, idx);
  return d > -2147483649.0 && d < 2147483648.0 ? static_cast<int>(d) : static_cast<int>(0x80000000u);
}
// ... and the same number through fistp with the rounding set to chop (SetArmyColorIndex 0x709f7c,
// SetArmyFactionIndex 0x70a0db: a 64-bit integer, its low half kept)
int ChopArg(lua_State* L, int idx) {
  if (lua_type(L, idx) != LUA_TNUMBER) luaL_typerror(L, idx, "integer");
  const double d = std::trunc(lua_tonumber(L, idx));
  return d > -9.2e18 && d < 9.2e18 ? static_cast<int>(static_cast<uint32_t>(static_cast<int64_t>(d)))
                                   : static_cast<int>(0x80000000u);
}
// ARMY_FromLuaState 0x707d60: a 1-based index (LuaObject::GetInteger) or an army's name
Army* ArmyArg(lua_State* L, int idx) {
  Sim* sim = S(L);
  if (lua_type(L, idx) == LUA_TNUMBER) {
    const int i = static_cast<int>(static_cast<float>(lua_tonumber(L, idx))) - 1;
    if (i >= 0 && static_cast<size_t>(i) < sim->armies().size()) return sim->armies()[static_cast<size_t>(i)].get();
    if (i < 0) luaL_error(L, "Invalid army %d. (Use a 1-based index)", i + 1);
    luaL_error(L, "Invalid army %d", i);
  }
  if (lua_type(L, idx) == LUA_TSTRING) {
    if (Army* a = sim->GetArmy(L, idx)) return a;
    luaL_error(L, "Unknown army: %s", lua_tostring(L, idx));
  }
  luaL_error(L, "Unexpected type for army object");
  return nullptr;
}

// SetPlayableRect(minX, minZ, maxX, maxZ) 0x75c830: four integers (truncated); STIMap::SetPlayableMapRect 0x577df0
// clamps each into 0 .. the map's size (heightfield size - 1) and takes the rect only when maxX > minX and
// maxZ > minZ, else the error. What it changes: sim.h playableRect (IsWithin and the rect's other readers).
int l_SetPlayableRect(lua_State* L) {
  ArgCount(L, 4, "SetPlayableRect( minX, minZ, maxX, maxZ )");
  Sim& sim = *S(L);
  const int z1 = IntArg(L, 4);  // (read 4, 3, 2, 1: the first wrong one names itself)
  const int x1 = IntArg(L, 3);
  const int z0 = IntArg(L, 2);
  const int x0 = IntArg(L, 1);
  const int w = sim.map() ? sim.map()->width() : 0, h = sim.map() ? sim.map()->height() : 0;
  auto clamp = [](int v, int hi) { return std::max(0, std::min(v, hi)); };
  const int r[4] = {clamp(x0, w), clamp(z0, h), clamp(x1, w), clamp(z1, h)};
  if (!(r[2] > r[0] && r[3] > r[1])) return luaL_error(L, "Attempted to set an invalid playable rect.");
  std::copy(r, r + 4, sim.playableRect);
  return 0;
}

// SetIgnorePlayableRect(army, flag) 0x709230: the army's flag (army vt+0xb4 = CArmyImpl::SetIgnorePlayableRect
// 0x6fdec0, +0x178), a boolean (GetBoolean: nil is false)
int l_SetIgnorePlayableRect(lua_State* L) {
  ArgCount(L, 2, "army, flag");
  Army* a = ArmyArg(L, 1);
  if (lua_type(L, 2) != LUA_TBOOLEAN && lua_type(L, 2) != LUA_TNIL) luaL_typerror(L, 2, "boolean");
  a->ignorePlayableRect = lua_toboolean(L, 2) != 0;
  return 0;
}

// SetArmyFactionIndex(army, index) 0x70a030: the 0-based faction (+0x174), as the integer given
int l_SetArmyFactionIndex(lua_State* L) {
  ArgCount(L, 2, "SetArmyFactionIndex(army,index)");
  Army* a = ArmyArg(L, 1);
  a->faction = ChopArg(L, 2);
  return 0;
}

// SetArmyColorIndex(army, index) 0x709ed0: GetPlayerColor 0x5068b0 (/lua/gameColors.lua run once in a colour state
// of its own, GameColors.PlayerColors[index + 1], SCR_DecodeColor 0x4b2d20) becomes the army's colour and its
// player colour (+0x150 and +0x154), as SetArmyColor sets both: ours keeps it as the colour set outright (rgb).
int l_SetArmyColorIndex(lua_State* L) {
  ArgCount(L, 2, "SetArmyColorIndex(army,index)");
  Sim& sim = *S(L);
  Army* a = ArmyArg(L, 1);
  const int index = ChopArg(L, 2);
  const int top = lua_gettop(L);
  std::string text;
  bool isString = false;
  if (sim.PushImport(L, "/lua/gameColors.lua")) {
    lua_pushstring(L, "GameColors");
    GetTableProtected(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "PlayerColors");
      lua_gettable(L, -2);
      if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, index + 1);
        isString = lua_type(L, -1) == LUA_TSTRING;
        if (isString) text = lua_tostring(L, -1);
      }
    }
  }
  lua_settop(L, top);
  if (!isString) return luaL_error(L, "Invalid color, must be a string.");
  uint32_t argb = 0;
  if (!DecodeColor(text.c_str(), &argb)) return luaL_error(L, "Unknown color: %s", text.c_str());
  a->rgb[0] = static_cast<int>((argb >> 16) & 0xff);
  a->rgb[1] = static_cast<int>((argb >> 8) & 0xff);
  a->rgb[2] = static_cast<int>(argb & 0xff);
  return 0;
}

// SetArmyAIPersonality(army, personality) 0x70a180: a string (lua_tostring, TypeError "string"); a non-empty one
// replaces the army's personality name (+0x158)
int l_SetArmyAIPersonality(lua_State* L) {
  ArgCount(L, 2, "SetArmyAIPersonality(army,personality)");
  Army* a = ArmyArg(L, 1);
  const char* s = lua_tostring(L, 2);
  if (!s) luaL_typerror(L, 2, "string");
  if (*s) a->personality = s;
  return 0;
}

// SetNavigatorPersonalPosMaxDistance(d) (FAF's exe, setter 0x128cf27): luaL_optnumber(L, 1, 50.0) into the float
// global 0x1292b54; returns nothing
int l_SetNavigatorPersonalPosMaxDistance(lua_State* L) {
  S(L)->navPersonalPosMaxDistance = static_cast<float>(luaL_optnumber(L, 1, 50.0));
  return 0;
}

int l_GetGameTick(lua_State* L) {
  lua_pushnumber(L, S(L)->tick());
  return 1;
}

int l_GetGameTimeSeconds(lua_State* L) {
  lua_pushnumber(L, S(L)->tick() * 0.1f);
  return 1;
}

// The original answers the PC's clock. With Sim::fixes the game time answers instead (docs/deviations.md 6, "The
// profile clock"): FAF's sim scripts only log and profile with it, but its sim-callback timer (SimCallbacks.lua
// DoCallback: a log line, and the first time SimUtils' lazy CommandSourceToArmyMap table, for a callback over 5 ms)
// made the sim's Lua heap and its object serials depend on how fast the PC was. MOHO64_REAL_PROFILE_CLOCK=1 gives
// the PC's clock back, for profiling scripts. MOHO64_PROFILE_CLOCK=game gives the game time with the fixes off too:
// the gate sets it for the original's replays, whose sim state it leaves unchanged (only logs and profiles read the
// clock; checked on the 15 gate replays), so that their Lua objects no longer depend on how busy the PC is.
int l_GetSystemTimeSecondsOnlyForProfileUse(lua_State* L) {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  static const bool real = getenv("MOHO64_REAL_PROFILE_CLOCK") && std::atoi(getenv("MOHO64_REAL_PROFILE_CLOCK")) != 0;
  static const bool game = getenv("MOHO64_PROFILE_CLOCK") && std::strcmp(getenv("MOHO64_PROFILE_CLOCK"), "game") == 0;
  if ((S(L)->fixes || game) && !real) {
    lua_pushnumber(L, S(L)->tick() * 0.1f);  // (GetGameTimeSeconds)
    return 1;
  }
  lua_pushnumber(L, duration<float>(steady_clock::now() - t0).count());
  return 1;
}

int l_GetMapSize(lua_State* L) {
  const TerrainMap* m = S(L)->map();
  lua_pushnumber(L, m ? m->width() : 0);
  lua_pushnumber(L, m ? m->height() : 0);
  return 2;
}

int l_GetTerrainHeight(lua_State* L) {
  const TerrainMap* m = S(L)->map();
  lua_pushnumber(L, m ? m->TerrainHeight(luaL_checknumber(L, 1), luaL_checknumber(L, 2)) : 0);
  return 1;
}

// Terrain types: /lua/TerrainTypes.lua's TerrainTypes list, by TypeCode (loaded on first use).
const char kTerrainKey = 0;
void PushTerrainTypes(lua_State* L) {
  lua_pushlightuserdata(L, const_cast<char*>(&kTerrainKey));
  lua_rawget(L, LUA_REGISTRYINDEX);
  if (lua_istable(L, -1)) return;
  lua_pop(L, 1);
  lua_newtable(L);  // code -> entry
  int byCode = lua_gettop(L);
  lua_newtable(L);  // env with access to globals
  int env = lua_gettop(L);
  lua_newtable(L);
  lua_pushstring(L, "__index");
  lua_pushvalue(L, LUA_GLOBALSINDEX);
  lua_rawset(L, -3);
  lua_setmetatable(L, env);
  lua_getglobal(L, "doscript");
  lua_pushstring(L, "/lua/TerrainTypes.lua");
  lua_pushvalue(L, env);
  if (lua_pcall(L, 2, 0, 0) != 0) {
    LogScriptError(lua_tostring(L, -1));
    lua_pop(L, 1);
  }
  lua_pushstring(L, "TerrainTypes");
  lua_rawget(L, env);
  if (lua_istable(L, -1))
    for (int i = 1;; ++i) {
      lua_rawgeti(L, -1, i);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        break;
      }
      lua_pushstring(L, "TypeCode");
      lua_rawget(L, -2);
      int code = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : -1;
      lua_pop(L, 1);
      lua_pushstring(L, "Name");
      lua_rawget(L, -2);
      bool isDefault = lua_isstring(L, -1) && !std::strcmp(lua_tostring(L, -1), "Default");
      lua_pop(L, 1);
      if (isDefault) {
        lua_pushstring(L, "Default");
        lua_pushvalue(L, -2);
        lua_rawset(L, byCode);
      }
      if (code >= 0) lua_rawseti(L, byCode, code);
      else lua_pop(L, 1);
    }
  lua_settop(L, byCode);
  lua_pushlightuserdata(L, const_cast<char*>(&kTerrainKey));
  lua_pushvalue(L, byCode);
  lua_rawset(L, LUA_REGISTRYINDEX);
}

// Push the terrain type entry at map cell (x, z); (-1, -1) and unknown codes give 'Default'.
void PushTerrainTypeAt(lua_State* L, float x, float z) {
  PushTerrainTypes(L);
  const TerrainMap* m = S(L)->map();
  int code = -1;
  if (m && x >= 0 && z >= 0) code = m->TerrainType(static_cast<int>(x), static_cast<int>(z));
  lua_rawgeti(L, -1, code);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    lua_pushstring(L, "Default");
    lua_rawget(L, -2);
  }
  lua_remove(L, -2);
}

int l_GetTerrainType(lua_State* L) {
  PushTerrainTypeAt(L, static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
  return 1;
}

int l_GetTerrainTypeOffset(lua_State* L) {
  PushTerrainTypeAt(L, static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
  float off = 0;
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "HeightOffset");
    lua_rawget(L, -2);
    if (lua_isnumber(L, -1)) off = static_cast<float>(lua_tonumber(L, -1));
  }
  lua_pushnumber(L, off);
  return 1;
}

int l_GetSurfaceHeight(lua_State* L) {
  const TerrainMap* m = S(L)->map();
  lua_pushnumber(L, m ? m->SurfaceHeight(luaL_checknumber(L, 1), luaL_checknumber(L, 2)) : 0);
  return 1;
}

// Remastered.TerrainHeightWrites() (FA Remastered only, with the fixes: script/fastlib.h): how many height samples
// the map has had written since it was loaded (TerrainMap::changes, FlattenMapRect's SetHeightAt), as two numbers
// (the count mod 2^20, the count / 2^20, both exact as floats), so that a script can tell whether the ground is
// still the one it read. 0, 0 with no map. Ours.
}  // namespace
int l_ReclaimInRect(lua_State* L);  // (entities.cpp)
int l_WorthInRect(lua_State* L);
namespace {
int l_TerrainHeightWrites(lua_State* L) {
  const TerrainMap* m = S(L)->map();
  const uint64_t n = m ? m->changes() : 0;
  lua_pushnumber(L, static_cast<lua_Number>(n & 0xFFFFFu));
  lua_pushnumber(L, static_cast<lua_Number>(n >> 20));
  return 2;
}

// CheatsEnabled() 0x74b6a0: Sim::CheatsEnabled, so the call counts as a cheat test ("Logs the cheat attempt no
// matter what")
int l_CheatsEnabled(lua_State* L) {
  lua_pushboolean(L, S(L)->CheatsEnabled());
  return 1;
}

// GetCurrentCommandSource 0x74b790: the current command source + 1 (nil when none is active)
int l_GetCurrentCommandSource(lua_State* L) {
  Sim* sim = S(L);
  if (sim->commandSource == 0xff) lua_pushnil(L);
  else lua_pushnumber(L, static_cast<float>(sim->commandSource + 1));
  return 1;
}

// OkayToMessWithArmy(army) 0x70a9a0 = Sim::OkayToMessWith(army) 0x747320
int l_OkayToMessWithArmy(lua_State* L) {
  Sim* sim = S(L);
  Army* a = lua_isnil(L, 1) ? nullptr : sim->GetArmy(L, 1);
  lua_pushboolean(L, sim->OkayToMessWith(a));
  return 1;
}

// IsGameOver() 0x74b980: the EndGame order has been taken (sim+0x8dc) or the game stands already (sim+0x8dd).
// The beat after the order still runs, so the scripts' threads see it once: FAF's GameOverListenerThread waits
// on it and sends the final score with that beat's sync table.
int l_IsGameOver(lua_State* L) {
  const Sim* sim = Sim::From(L);
  lua_pushboolean(L, sim && (sim->endGame || sim->frozen));
  return 1;
}

// SetCommandSource(army, source, enabled): which command sources may command an army (Army::sources, army+0x130).
// Not the original's: a function FAF's exe patch adds (its name is in the patch section, 0x1294028), so its
// behaviour is taken from how FAF's scripts use it: both numbers count from 0 (victory.lua:
// SetCommandSource(i - 1, index, false) takes a defeated player's source off every army), true adds the source,
// false takes it away. Nothing else happens (no AbandonedByPlayer: that is the stream's CommandSourceTerminated).
int l_SetCommandSource(lua_State* L) {
  Sim* sim = S(L);
  const int army = static_cast<int>(luaL_checknumber(L, 1));
  const int src = static_cast<int>(luaL_checknumber(L, 2));
  const bool on = lua_toboolean(L, 3) != 0;
  const auto& armies = sim->armies();
  if (army < 0 || static_cast<size_t>(army) >= armies.size()) return 0;
  auto& v = armies[static_cast<size_t>(army)]->sources;
  const auto it = std::find(v.begin(), v.end(), src);
  if (on) {
    if (it == v.end()) v.push_back(src);
  } else if (it != v.end()) {
    v.erase(it);
  }
  return 0;
}

// EndGame() 0x74b8b0: Sim::EndGame (the simulation's vtable +0x5c), what the EndGame order of the command stream
// does: the next beat still runs, then the game stands.
int l_EndGame(lua_State* L) {
  S(L)->endGame = true;
  return 0;
}

// Random() -> [0,1]; Random(max) -> 1..max; Random(min, max) -> min..max (integers; 0x759010, sim_random.md 3)
int32_t RandomArg(lua_State* L, int i) {
  if (lua_type(L, i) != LUA_TNUMBER) luaL_typerror(L, i, "number");
  float f = static_cast<float>(lua_tonumber(L, i));
  if (!(f > -2147483904.0f && f < 2147483648.0f)) return INT32_MIN;  // MSVC cvttss2si: NaN / out of range
  return static_cast<int32_t>(f);
}
int l_Random(lua_State* L) {
  Sim* sim = S(L);
  int n = lua_gettop(L);
  if (n > 2) return luaL_error(L, "%s\n  expected between %d and %d args, but got %d", "Random", 0, 2, n);
  if (sim->rngTrace_) {
    lua_Debug ar;
    if (lua_getstack(L, 1, &ar) && lua_getinfo(L, "Sl", &ar))
      Logf(LogLevel::Info, "rnglua %u %s:%d n%d %g %g", sim->tick(), ar.short_src, ar.currentline, n,
           n >= 1 ? lua_tonumber(L, 1) : 0.0, n >= 2 ? lua_tonumber(L, 2) : 0.0);
    static const bool dbgRngTb = getenv("MOHO64_DEBUG_RNGTB") != nullptr;  // (read once)
    if (dbgRngTb) {
      std::string tb;
      for (int lv = 1; lv < 24 && lua_getstack(L, lv, &ar); ++lv)
        if (lua_getinfo(L, "Sl", &ar)) tb += std::string(" < ") + ar.short_src + ":" + std::to_string(ar.currentline);
      Logf(LogLevel::Info, "rngtb %u%s", sim->tick(), tb.c_str());
    }
  }
  if (std::mt19937* own = sim->ThinkRandom(L)) {  // (a think state never draws from the match's stream)
    const uint32_t u = (*own)();
    if (n == 0) return lua_pushnumber(L, static_cast<float>(u * (1.0 / 4294967296.0))), 1;
    const uint32_t lo = n == 1 ? 1u : static_cast<uint32_t>(RandomArg(L, 1)), hi = static_cast<uint32_t>(RandomArg(L, n));
    lua_pushnumber(L, static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>((static_cast<uint64_t>(u) * (hi + 1u - lo)) >> 32) + lo)));
    return 1;
  }
  if (n == 0) {
    lua_pushnumber(L, sim->U01());
  } else if (n == 1) {
    uint32_t hi = static_cast<uint32_t>(RandomArg(L, 1));
    uint32_t u = sim->NextUInt32();
    lua_pushnumber(L, static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>((static_cast<uint64_t>(u) * hi) >> 32) + 1u)));
  } else {
    uint32_t hp1 = static_cast<uint32_t>(RandomArg(L, 2)) + 1u;
    uint32_t lo = static_cast<uint32_t>(RandomArg(L, 1));
    uint32_t u = sim->NextUInt32();
    lua_pushnumber(L, static_cast<float>(static_cast<int32_t>(
                          static_cast<uint32_t>((static_cast<uint64_t>(u) * (hp1 - lo)) >> 32) + lo)));
  }
  return 1;
}

// Alliances: 0 enemy, 1 neutral, 2 ally.
int Relation(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  Army* b = S(L)->GetArmy(L, 2);
  if (!a || !b) return luaL_error(L, "Invalid army");
  if (a == b) return 2;
  return a->alliance[b->index - 1];
}
int l_IsAlly(lua_State* L) {
  lua_pushboolean(L, Relation(L) == 2);
  return 1;
}
int l_IsEnemy(lua_State* L) {
  lua_pushboolean(L, Relation(L) == 0);
  return 1;
}
int l_IsNeutral(lua_State* L) {
  const int r = Relation(L);
  // (the neutral set itself, 0x707bf0: empty until a script fills it)
  lua_pushboolean(L, r == 1 && S(L)->GetArmy(L, 1)->allianceSet[S(L)->GetArmy(L, 2)->index - 1]);
  return 1;
}
// EAlliance by name (sim/enum_arg.h, SCR_GetEnum 0x4d2550: 0x7096d6 / 0x709866) as our relation numbers (0 enemy,
// 1 neutral, 2 ally). The exe stores any other value as it is, which then equals none of the three: taken as
// neutral here.
int ParseRelation(lua_State* L, int idx) {
  const int v = EnumValue(L, kEnumAlliance, luaL_checkstring(L, idx));
  return v == 1 ? 2 : v == 2 ? 0 : 1;
}
int l_SetAlliance(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  Army* b = S(L)->GetArmy(L, 2);
  int r = ParseRelation(L, 3);
  if (!a || !b) return luaL_error(L, "Invalid army");
  a->alliance[b->index - 1] = r;
  b->alliance[a->index - 1] = r;
  a->allianceSet[b->index - 1] = b->allianceSet[a->index - 1] = 1;
  return 0;
}
int l_SetAllianceOneWay(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  Army* b = S(L)->GetArmy(L, 2);
  int r = ParseRelation(L, 3);
  if (!a || !b) return luaL_error(L, "Invalid army");
  a->alliance[b->index - 1] = r;
  a->allianceSet[b->index - 1] = 1;
  return 0;
}

int l_SetArmyPlans(lua_State* L) {
  if (Army* a = S(L)->GetArmy(L, 1)) a->plans = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
  return 0;
}

// InitializeArmyAI(army): the brain's own set-up (CAiBrain::Initialize in the original) -
// brain:OnCreateHuman(planName) or brain:OnCreateAI(planName). The plan name is the army's plans string as it
// is (0x57a440: "None" stands in only for a null pointer, and the army's accessor returns its string's text), so
// an army whose plans were never set hands over '' - which the brain scripts test for before importing a plan.
// FAF's OnCreateArmyBrain calls this after choosing the brain's class.
int l_InitializeArmyAI(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  lua_pushstring(L, a->plans.c_str());
  S(L)->CallMethod(L, a->brain, a->human ? "OnCreateHuman" : "OnCreateAI", 1);
  return 0;
}

// ArmyInitializePrebuiltUnits(army) 0x7089f0: the army's brain runs its script's OnSpawnPreBuiltUnits (aibrain.lua).
int l_ArmyInitializePrebuiltUnits(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  S(L)->CallMethod(L, a->brain, "OnSpawnPreBuiltUnits", 0);
  return 0;
}

int l_GetArmyUnitCap(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  lua_pushnumber(L, a->unitCap);
  return 1;
}
int l_GetArmyUnitCostTotal(lua_State* L) {  // the army's units counted against the cap (General.CapCost)
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  lua_pushnumber(L, ArmyUnitCost(*a));
  return 1;
}
int l_SetArmyUnitCap(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  a->unitCap = static_cast<float>(luaL_checknumber(L, 2));
  return 0;
}
int l_SetIgnoreArmyUnitCap(lua_State* L) {
  Army* a = S(L)->GetArmy(L, 1);
  if (!a) return luaL_error(L, "Invalid army");
  a->ignoreUnitCap = lua_toboolean(L, 2);
  return 0;
}

int l_ShouldCreateInitialArmyUnits(lua_State* L) {
  lua_pushboolean(L, 1);  // a new session (not a loaded save)
  return 1;
}

// ---- CAiBrain --------------------------------------------------------------------------------

AiBrain* Brain(lua_State* L) { return CheckObject<AiBrain>(L, 1); }

int l_brain_GetPersonality(lua_State* L) {
  PushObject(L, CheckObject<AiBrain>(L, 1)->personality);
  return 1;
}
int l_brain_GetArmyIndex(lua_State* L) {
  lua_pushnumber(L, Brain(L)->army->index);
  return 1;
}
int l_brain_GetFactionIndex(lua_State* L) {
  lua_pushnumber(L, Brain(L)->army->faction + 1);
  return 1;
}
int l_brain_IsDefeated(lua_State* L) {
  lua_pushboolean(L, Brain(L)->army->outOfGame);
  return 1;
}

// GetArmyStat(name, default) 0x586b50 (army_stats.md 2.6) -> { Value = ... }: exactly 3 arguments; a number default
// gets the item with create = 1 (0x594400: a missing one is made, an int 0) and is then read and dropped, so a missing
// stat reads 0 and exists from then on (a SetArmyStatsTrigger on it is kept: scenariotriggers.lua:304 asks first);
// any other default is the error below. (The original's table also carries Name and Type, and a parent node its
// Children, STAT_GetLuaTable 0x41b390: the scripts read Value.)
int l_brain_GetArmyStat(lua_State* L) {
  if (lua_gettop(L) != 3)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "brain:GetArmyStat(StatName,defaultValue)", 3,
                      lua_gettop(L));
  Army* a = Brain(L)->army;
  if (lua_type(L, 3) != LUA_TNUMBER) return luaL_error(L, "Could not deduce default type for stat.");
  std::string name = luaL_checkstring(L, 2);
  float v = 0;  // (asked by a player that thinks apart: read only)
  if (!InParallelTask()) v = a->stats.try_emplace(name, 0.0f).first->second;
  else if (auto it = a->stats.find(name); it != a->stats.end()) v = it->second;
  lua_newtable(L);
  lua_pushstring(L, "Value");
  lua_pushnumber(L, v);
  lua_rawset(L, -3);
  return 1;
}
int l_brain_SetArmyStat(lua_State* L) {
  Brain(L)->army->stats[luaL_checkstring(L, 2)] = static_cast<float>(luaL_checknumber(L, 3));
  return 0;
}
int l_brain_AddArmyStat(lua_State* L) {
  Brain(L)->army->stats[luaL_checkstring(L, 2)] += static_cast<float>(luaL_checknumber(L, 3));
  return 0;
}
bool IEquals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  return true;
}
// ETriggerOperator by name (sim/enum_arg.h, SCR_GetEnum 0x4d2550: 0x587dc3)
int ParseTriggerOp(lua_State* L, const char* s) { return EnumValue(L, kEnumTrigger, s); }
// SetArmyStatsTrigger(statName, triggerName, compareType, value [, category]) 0x587c00
int l_brain_SetArmyStatsTrigger(lua_State* L) {
  int n = lua_gettop(L);
  if (n < 5 || n > 6) return luaL_error(L, "%s\n  expected between %d and %d args, but got %d", "SetArmyStatsTrigger", 5, 6, n);
  Army* a = Brain(L)->army;
  std::string stat = luaL_checkstring(L, 2), name = luaL_checkstring(L, 3);
  int op = ParseTriggerOp(L, luaL_checkstring(L, 4));
  if (lua_type(L, 5) != LUA_TNUMBER) luaL_typerror(L, 5, "number");
  float thr = static_cast<float>(lua_tonumber(L, 5));
  // the 6th argument, when not nil, as an EntityCategory (0x5575e0), copied into the condition
  const uint64_t* cat = n > 5 && !lua_isnil(L, 6) ? ToCategory(L, 6) : nullptr;
  std::shared_ptr<Army::StatTrigger> t;
  for (auto& x : a->statTriggers)
    if (IEquals(x->name, name)) {
      t = x;
      break;
    }
  if (!t) {
    t = std::make_shared<Army::StatTrigger>();
    t->name = name;
    a->statTriggers.push_back(t);
  }
  if (!a->stats.count(stat)) {
    Logf(LogLevel::Warning, "ArmyStatItem %s does not exist.", stat.c_str());
    return 0;
  }
  Army::StatCond c;
  c.stat = stat;
  c.op = op;
  c.thr = thr;
  if (cat) {
    c.category.assign(cat, cat + CategoryWordCount(L));
    c.hasCategory = true;
  }
  t->conds.push_back(std::move(c));
  return 0;
}
// RemoveArmyStatsTrigger(statName, triggerName) 0x588020: the first trigger of that name (the stat is ignored)
int l_brain_RemoveArmyStatsTrigger(lua_State* L) {
  if (lua_gettop(L) != 3) return luaL_error(L, "%s\n  expected %d args, but got %d", "RemoveArmyStatsTrigger", 3, lua_gettop(L));
  Army* a = Brain(L)->army;
  luaL_checkstring(L, 2);
  std::string name = luaL_checkstring(L, 3);
  for (auto it = a->statTriggers.begin(); it != a->statTriggers.end(); ++it)
    if (IEquals((*it)->name, name)) {
      a->statTriggers.erase(it);
      break;
    }
  return 0;
}
// GetBlueprintStat(statName, category) 0x5875a0: exactly 3 arguments; the stat as it is (CArmyStats::GetStat 0x70b860
// creates nothing), its per-blueprint values in the category summed (SumCategory 0x70b580), 0 without the stat.
int l_brain_GetBlueprintStat(lua_State* L) {
  if (lua_gettop(L) != 3)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "Return a blueprint stat filtered by category", 3,
                      lua_gettop(L));
  Army* a = Brain(L)->army;
  const uint64_t* cat = ToCategory(L, 3);
  std::string name = luaL_checkstring(L, 2);
  lua_pushnumber(L, a && cat ? a->SumBpStat(name, cat) : 0.0f);
  return 1;
}

}  // namespace

// CArmyStats 0x70b820: the float item is got or made (0x594720), then its value for the blueprint
// (FindOrCreateBlueprintStatValue 0x70e2b0) += v; the item's own value stays as it is.
void Army::AddBpStat(const char* name, const BlueprintInfo* bp, float v) {
  auto it = stats.try_emplace(name, 0.0f).first;
  if (bp && bp->entityIndex >= 0) bpStats[it->first][bp->entityIndex] += v;
}
// CArmyStatItem::SumCategory 0x70b580: the values of the blueprints in the category, summed in single precision;
// nullptr (no category given) sums them all.
float Army::SumBpStat(const std::string& name, const uint64_t* category) const {
  auto it = bpStats.find(name);
  if (it == bpStats.end()) return 0.0f;
  float s = 0.0f;
  for (const auto& [e, v] : it->second)
    if (!category || CategoryHas(category, e)) s += v;
  return s;
}

// Unit::UpdateTerrainType 0x6a9b50 (declared in sim/motion.h). The cell: Entity::GetFootprint 0x678880, then
// fistp(z - SizeZ * 0.5) and fistp(x - SizeX * 0.5) (0x6a9b8a..0x6a9bd6, kept as int16); it must lie inside the
// heightfield's cells (width - 1, height - 1, unsigned compares 0x6a9bf4 / 0x6a9bfe), else the code is 1. The code
// is stored in unit+0x57c either way (0x6a9c1e); only when it differs from the stored one are the two entries
// fetched from the map's table (STIMap+0x18, 256 LuaObjects by TypeCode, nil where TerrainTypes.lua has none:
// STIMap::LoadTerrainTypes 0x577f60, read by 0x6a4c20) and RunScript_OnTerrainTypeChange 0x6b0c50 called with
// (new, old).
void UpdateTerrainType(Sim& sim, Unit* u, float x, float z) {
  const TerrainMap* m = sim.map();
  if (!m || !u->motion.bp) return;
  int cx, cz;
  GoalCell(UnitFootprint(u), x, z, &cx, &cz);
  const uint8_t code =
      (cx >= 0 && cz >= 0 && cx < m->width() && cz < m->height()) ? m->TerrainType(cx, cz) : uint8_t{1};
  const uint8_t old = u->terrainType;
  u->terrainType = code;
  if (code == old) return;
  // MOHO64_DEBUG_TTYPE=<unit id decimal | -2 for every unit>: each change, with the cell it was read at
  static const long dbg = getenv("MOHO64_DEBUG_TTYPE") ? atol(getenv("MOHO64_DEBUG_TTYPE")) : -1;
  if (dbg == -2 || (dbg >= 0 && dbg == static_cast<long>(u->id)))
    Logf(LogLevel::Info, "ttype %u unit %u (%s) at %.4f %.4f cell %d %d: %d -> %d", sim.tick(), u->id,
         u->blueprint ? u->blueprint->id.c_str() : "?", x, z, cx, cz, old, code);
  if (sim.DeferringScripts())
    return sim.DeferScriptCall(u, "OnTerrainTypeChange", {Sim::ScriptArg::Terrain(code), Sim::ScriptArg::Terrain(old)});
  lua_State* L = sim.L();
  PushTerrainTypes(L);
  lua_rawgeti(L, -1, code);
  lua_rawgeti(L, -2, old);
  lua_remove(L, -3);
  sim.CallMethod(L, u, "OnTerrainTypeChange", 2);
}

void RegisterSimBindings(lua_State* L) {
  SetMethod(L, "CAiBrain", "GetArmyStat", l_brain_GetArmyStat);
  SetMethod(L, "CAiBrain", "SetArmyStat", l_brain_SetArmyStat);
  SetMethod(L, "CAiBrain", "AddArmyStat", l_brain_AddArmyStat);
  SetMethod(L, "CAiBrain", "GetBlueprintStat", l_brain_GetBlueprintStat);
  SetMethod(L, "CAiBrain", "SetArmyStatsTrigger", l_brain_SetArmyStatsTrigger);
  SetMethod(L, "CAiBrain", "RemoveArmyStatsTrigger", l_brain_RemoveArmyStatsTrigger);
  SetGlobal(L, "ListArmies", l_ListArmies);
  SetGlobal(L, "GetArmyBrain", l_GetArmyBrain);
  SetGlobal(L, "GetFocusArmy", l_GetFocusArmy);
  SetGlobal(L, "SetFocusArmy", l_SetFocusArmy);
  SetGlobal(L, "SessionIsReplay", l_SessionIsReplay);
  SetGlobal(L, "ArmyIsCivilian", l_ArmyIsCivilian);
  SetGlobal(L, "ArmyGetHandicap", l_ArmyGetHandicap);
  SetGlobal(L, "ArmyIsOutOfGame", l_ArmyIsOutOfGame);
  SetGlobal(L, "SetArmyOutOfGame", l_SetArmyOutOfGame);
  SetGlobal(L, "SetArmyColor", l_SetArmyColor);
  SetGlobal(L, "SetArmyShowScore", l_SetArmyShowScore);
  SetGlobal(L, "SetPlayableRect", l_SetPlayableRect);
  SetGlobal(L, "SetIgnorePlayableRect", l_SetIgnorePlayableRect);
  SetGlobal(L, "SetArmyFactionIndex", l_SetArmyFactionIndex);
  SetGlobal(L, "SetArmyColorIndex", l_SetArmyColorIndex);
  SetGlobal(L, "SetArmyAIPersonality", l_SetArmyAIPersonality);
  SetGlobal(L, "GetCueBank", l_GetCueBank);
  SetGlobal(L, "GetGameTick", l_GetGameTick);
  SetGlobal(L, "SetNavigatorPersonalPosMaxDistance", l_SetNavigatorPersonalPosMaxDistance);
  SetGlobal(L, "GetGameTimeSeconds", l_GetGameTimeSeconds);
  SetGlobal(L, "GetSystemTimeSecondsOnlyForProfileUse", l_GetSystemTimeSecondsOnlyForProfileUse);
  SetGlobal(L, "GetMapSize", l_GetMapSize);
  SetGlobal(L, "GetTerrainHeight", l_GetTerrainHeight);
  SetGlobal(L, "GetSurfaceHeight", l_GetSurfaceHeight);
  SetGlobal(L, "GetTerrainType", l_GetTerrainType);
  SetGlobal(L, "GetTerrainTypeOffset", l_GetTerrainTypeOffset);
  SetGlobal(L, "CheatsEnabled", l_CheatsEnabled);
  SetGlobal(L, "GetCurrentCommandSource", l_GetCurrentCommandSource);
  SetGlobal(L, "OkayToMessWithArmy", l_OkayToMessWithArmy);
  SetGlobal(L, "IsGameOver", l_IsGameOver);
  SetGlobal(L, "SetCommandSource", l_SetCommandSource);
  SetGlobal(L, "EndGame", l_EndGame);
  SetGlobal(L, "Random", l_Random);
  SetGlobal(L, "IsAlly", l_IsAlly);
  SetGlobal(L, "IsEnemy", l_IsEnemy);
  SetGlobal(L, "IsNeutral", l_IsNeutral);
  SetGlobal(L, "SetAlliance", l_SetAlliance);
  SetGlobal(L, "SetAllianceOneWay", l_SetAllianceOneWay);
  SetGlobal(L, "SetArmyPlans", l_SetArmyPlans);
  SetGlobal(L, "ShouldCreateInitialArmyUnits", l_ShouldCreateInitialArmyUnits);
  SetGlobal(L, "InitializeArmyAI", l_InitializeArmyAI);
  SetGlobal(L, "ArmyInitializePrebuiltUnits", l_ArmyInitializePrebuiltUnits);
  SetGlobal(L, "GetArmyUnitCap", l_GetArmyUnitCap);
  SetGlobal(L, "GetArmyUnitCostTotal", l_GetArmyUnitCostTotal);
  SetGlobal(L, "SetArmyUnitCap", l_SetArmyUnitCap);
  SetGlobal(L, "SetIgnoreArmyUnitCap", l_SetIgnoreArmyUnitCap);
  SetMethod(L, "CAiBrain", "GetArmyIndex", l_brain_GetArmyIndex);
  SetMethod(L, "CAiBrain", "GetPersonality", l_brain_GetPersonality);
  RegisterAiPersonalityBindings(L);
  SetMethod(L, "CAiBrain", "GetFactionIndex", l_brain_GetFactionIndex);
  SetMethod(L, "CAiBrain", "IsDefeated", l_brain_IsDefeated);
}

// ---- the engine's script fixes ---------------------------------------------------------------

namespace {
// The fixes made in the game's Lua (docs/deviations.md): the .lua files of the repository's data/fixes/hook,
// laid out like the game's own paths (data/fixes/hook/lua/simInit.lua hooks /lua/simInit.lua). The folder is
// found beside the program (data/fixes) or one folder up (the repository's, from build-zig/, build-ui/ or the
// viewer's build folder, all in the repository's root); MOHO64_FIXES_DIR names another. The files are read at
// each start and given to the sim state alone (ScriptState::SetExtraHooks): one more hook folder after the init
// file's (FAF's /schook) and before the mods' hooks, as the game takes a hook folder. Nothing is mounted: the
// game's file system stays as the host made it (the interface host's is shared with its other threads).
// The fixes' hook folder, or empty when there is none.
std::string FixesHookFolder(bool plain) {
  std::string folder;
  if (const char* d = getenv("MOHO64_FIXES_DIR"); d && *d) {
    folder = d;
  } else if (const std::string exe = hostfs::ProgramFolder(); !exe.empty()) {
    for (const std::string& c : {exe + "/data/fixes", exe + "/../data/fixes"})
      if (folder.empty() && hostfs::IsDirectory(c + "/hook")) folder = c;
  }
  const std::string root = folder.empty() ? std::string() : hostfs::Resolve(folder + (plain ? "/plain/hook" : "/hook"));
  return !root.empty() && hostfs::IsDirectory(root) ? root : std::string();
}

// data/fixes/hook is for FAF's own scripts. Without FAF (PlainGameFiles) the plain game's scripts are there, which have
// none of those faults, lack the functions the repairs call and never name the emitter of the aliases below; they have
// faults of their own (docs/deviations.md, "Without FAF"): data/fixes/plain/hook is joined instead.
std::map<std::string, ScriptState::ExtraHook> FixesHooks(const Vfs* vfs) {
  std::map<std::string, ScriptState::ExtraHook> hooks;
  if (PlainGameFiles(*vfs) && !OriginalScripts(*vfs)) {
    Logf(LogLevel::Info, "moho64: the scripts are neither the original game's nor FAF's: the engine's script fixes are left out");
    return hooks;
  }
  const std::string root = FixesHookFolder(PlainGameFiles(*vfs));
  if (root.empty()) return hooks;  // (Sim::Start refuses a game with the fixes on and no folder)
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path base = fs::u8path(root);
  for (auto it = fs::recursive_directory_iterator(base, ec); !ec && it != fs::recursive_directory_iterator();
       it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const std::u8string ext = it->path().extension().generic_u8string();
    if (hostfs::ToLower(std::string(ext.begin(), ext.end())) != ".lua") continue;
    const std::u8string rel = fs::relative(it->path(), base, ec).generic_u8string();
    const std::u8string host = it->path().generic_u8string();
    std::ifstream f(it->path(), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    hooks[Vfs::Normalize("/" + std::string(rel.begin(), rel.end()))] =
        ScriptState::ExtraHook{hostfs::DisplayPath(std::string(host.begin(), host.end())), std::move(text)};
  }
  Logf(LogLevel::Info, "moho64: the engine's script fixes are on: %zu hook files from %s", hooks.size(),
       hostfs::DisplayPath(root).c_str());
  return hooks;
}
}  // namespace

namespace {
// CreatePrefetchSet: the plain game's simInit.lua makes one as it loads and hands it the models and effects to read ahead
// of their first use (FAF's does not). The files are read when they are first needed here, so it only takes the lists.
int l_PrefetchNothing(lua_State*) { return 0; }
int l_CreatePrefetchSet(lua_State* L) {
  lua_newtable(L);
  for (const char* name : {"Update", "Reset"}) {
    lua_pushstring(L, name);
    lua_pushcfunction(L, l_PrefetchNothing);
    lua_rawset(L, -3);
  }
  return 1;
}
}  // namespace

void Sim::JoinFixesHooks(ScriptState& st) { st.SetExtraHooks(FixesHooks(st.vfs())); }

namespace {
// The remaster aliases of emitter files (sim/effect_aliases.h, docs/deviations.md 12), with the fixes only: each
// alias becomes another id of its stock emitter's blueprint (the same kind and Lifetime; the sim reads nothing else
// of one), so the scripts' alias paths make the effects the stock paths made.
void RegisterEffectAliases(SimBlueprints& bps) {
  size_t n = 0;
  for (const auto& [alias, stock] : EffectAliases()) {
    if (bps.AddEffectAlias(alias, stock)) ++n;
    else Logf(LogLevel::Warning, "moho64: the remaster alias %s has no stock emitter %s", alias.c_str(), stock.c_str());
  }
  Logf(LogLevel::Info, "moho64: %zu remaster aliases of emitter files registered", n);
}

// The scripts' side of the aliases (data/fixes/hook/lua/effecttemplates.lua) names the same paths, which Lua cannot
// read from the table above: every path under /effects/emitters/remaster/ in EffectTemplates.lua's tables must be a
// registered effect blueprint, else one warning names those that are not. Reads only (no Lua allocation).
void CheckEffectAliases(lua_State* L, const SimBlueprints& bps) {
  const int top = lua_gettop(L);
  lua_pushstring(L, "__modules");
  lua_rawget(L, LUA_GLOBALSINDEX);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "/lua/effecttemplates.lua");
    lua_rawget(L, -2);
  }
  std::string missing;
  std::set<std::string> found;  // (distinct paths: a table can be held under two names)
  if (lua_istable(L, -1)) {
    const int mod = lua_gettop(L);
    lua_pushnil(L);
    while (lua_next(L, mod)) {
      if (lua_istable(L, -1)) {
        const int list = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, list)) {
          if (lua_type(L, -1) == LUA_TSTRING) {
            const char* s = lua_tostring(L, -1);
            if (strncasecmp(s, "/effects/emitters/remaster/", 27) == 0) {
              if (found.insert(s).second && !bps.FindEffect(s)) missing += std::string(missing.empty() ? "" : ", ") + s;
            }
          }
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 1);
    }
  }
  lua_settop(L, top);
  if (!missing.empty())
    Logf(LogLevel::Warning, "moho64: EffectTemplates.lua names remaster aliases that are not registered (sim/effect_aliases.cpp): %s",
         missing.c_str());
  else if (!found.empty())
    Logf(LogLevel::Info, "moho64: EffectTemplates.lua names %zu remaster aliases, all registered", found.size());
}
}  // namespace

// ---- Sim -----------------------------------------------------------------------------------

Sim::Sim(Vfs* vfs, std::vector<std::string> hookDirs, std::vector<std::string> modUids)
    : vfs_(vfs), hookDirs_(std::move(hookDirs)), modUids_(std::move(modUids)),
      skeletons_(std::make_unique<SkeletonCache>(vfs)),
      workers_(std::make_unique<WorkerPool>(ThreadsFromEnvironment(), ParCheckFromEnvironment())),
      surfaceSpec_(std::make_unique<Speculation<SurfaceContacts>>("MOTION")),
      aimAhead_(std::make_unique<AimAhead>()),
      navSpec_(std::make_unique<Speculation<NavAhead>>("NAV")),
      commandIds(std::make_shared<CommandIdPool>()) {
  snapshots_ = simheap::Outside([] { return std::make_unique<SyncSnapshots>(); });  // (sim/sim_snapshot.h: the host's)
  prof::InstallLuaTimer();  // MOHO64_PROFILE only (core/profile.h): the Lua timer on the sim's thread
  // (MOHO64_PAR_MOTION / AIM / NAV: read here as given; Start(SessionDescription) settles their default, ParDefault)
  if (workers_->Threads() > 1 || workers_->Check().mode != ParCheck::kOff)
    Logf(LogLevel::Info, "moho64: the sim's worker pool: %d thread(s)%s", workers_->Threads(),
         workers_->Check().mode == ParCheck::kShuffle   ? ", order check: shuffle (tasks on this thread)"
         : workers_->Check().mode == ParCheck::kReverse ? ", order check: reverse (tasks on this thread)"
                                                        : "");
}

std::unique_ptr<ScriptState> Sim::TakeRules() { return std::move(rules_); }

void Sim::BeforeSave() {
  for (size_t i = 0; i < kSimCacheSlots; ++i) cacheSites[i] = caches[i] ? detail::g_cacheSites[i].load() : nullptr;
  savedCommandSeq = CommandCreateSeq();
  savedFiles[0] = stdin, savedFiles[1] = stdout, savedFiles[2] = stderr;
}

void Sim::AfterLoad(Vfs* vfs) {
  vfs_ = vfs;
  (void)rules_.release();  // (outside the block, as the snapshots and the pool's threads: the saving process's)
  (void)snapshots_.release();
  snapshots_ = simheap::Outside([] { return std::make_unique<SyncSnapshots>(); });
  bps_.fileExists = [vfs](const std::string& path) { return vfs->Exists(path); };
  if (state_) state_->SetVfs(vfs);
  skeletons_->SetVfs(vfs);
  rec_ = nullptr;
  events = nullptr;
  CommandCreateSeqAtLeast(savedCommandSeq);
  if (map_) map_->AfterLoad();
  lua_gpg_refiles(L(), savedFiles);
  if (threads_) threads_->AfterLoad();
  for (const auto& space : think_) {
    space->state->SetVfs(vfs);
    space->bps->fileExists = bps_.fileExists;
    lua_gpg_refiles(space->L(), savedFiles);
    space->threads->AfterLoad();
  }
  // The pool's threads belong to the process that saved. A new pool where the old one lies (the collector and the path
  // grids hold its address), with as many threads (the stages' lists are made for them).
  WorkerPool* const pool = workers_.get();
  new (pool) WorkerPool(pool->Threads(), ParCheckFromEnvironment());
  std::shared_ptr<void> was[kSimCacheSlots];
  for (size_t i = 0; i < kSimCacheSlots; ++i) was[i] = std::move(caches[i]);
  for (size_t i = 0; i < kSimCacheSlots; ++i)
    if (was[i]) caches[detail::SlotOfSite(cacheSites[i])] = std::move(was[i]);
}

// What a loaded game's interface needs beside the scripts' OnPostLoad. Both run in a copy of the game that is thrown away.
namespace {
// What the scripts wait for the interface to finish: a portrait's video (ScenarioFramework.lua, waitForDialogue) and a
// camera's move (SimCamera.lua). The interface that loads runs neither, and a mission would stand still for good. Before
// OnPostLoad, which calls every video finished.
constexpr char kLoadedWaits[] = R"(
  local movies, cameras = {}, {}
  for name, finished in ScenarioInfo.DialogueFinished or {} do
    if not finished then table.insert(movies, name) end
  end
  for name, camera in (__modules['/lua/simcamera.lua'] or {}).Cameras or {} do
    if camera._EventFun and not camera._EventSet then table.insert(cameras, name) end
  end
  Sync.RemasterLoaded = {movies = movies, cameras = cameras}
)";
// What OnPostLoad leaves to threads (the ping markers, the missions' ping groups), and the units' data, which it loses: FAF
// imports simsync.lua a second time there, and that copy has a Sync of its own. (The plain game's simping.lua and
// simpinggroup.lua have neither RenewAllPingsTo nor OnPostLoadThread: there the markers' own list and OnPostLoad serve.)
constexpr char kLoadedRest[] = R"(
  local function Local(f, wanted)
    for i = 1, 9 do
      local name, value = debug.getupvalue(f, i)
      if name == wanted then return value end
    end
  end
  local focus = GetFocusArmy()
  for id, unit in UnitData do
    if unit and (unit.OwnerArmy == focus or focus == -1) then Sync.UnitData[id] = unit.Data end
  end
  local pings, groups = import('/lua/simping.lua'), import('/lua/simpinggroup.lua')
  if focus ~= -1 and rawget(pings, 'RenewAllPingsTo') then
    pings.RenewAllPingsTo(focus)
  elseif focus ~= -1 then
    for _, markers in Local(pings.UpdateMarker, 'PingMarkers') or {} do
      for _, marker in markers do
        marker.Renew = true
        pings.SendData(marker)
      end
    end
  end
  groups = Local(rawget(groups, 'OnPostLoadThread') or groups.OnPostLoad, 'PingGroups')
  if groups then
    Sync.AddPingGroups = {}
    for _, g in groups do
      table.insert(Sync.AddPingGroups, {ID = g._id, Name = g.Name, BlueprintID = g.BlueprintID, description = g.Description, Type = g.Type})
    end
  end
)";
}  // namespace

std::vector<std::string> Sim::PostLoadSync() {
  const simheap::InGame inGame(this);
  SimFpScope fp;
  pendingSync_.clear();
  RunString(kLoadedWaits, "=loaded game, waits");
  CallGlobal("OnPostLoad", 0);
  RunString(kLoadedRest, "=loaded game, the rest");
  SyncStep(true);
  return simheap::Outside([&] { return std::vector<std::string>(pendingSync_); });
}

void Sim::LeaveBlock() {
  workers_.reset();
  snapshots_.reset();
}

std::unique_ptr<ScriptState> Sim::MakeRules() {
  if (!LoadRulesState(fixes && RulesFixesWanted())) return nullptr;
  return std::move(rules_);
}

static bool CmdOrderCheck();  // (MOHO64_CMDORDER_CHECK: Sim::CommandOrder)
Sim::~Sim() {
  const simheap::InGame inGame(this);
  ThinkTrafficEnd(thinkTraffic_.get(), true);
  if (simheap::Contains(this)) simheap::SetRoot(0, nullptr);  // (the block is free for the next game: sim/saved_game.h)
  if (surfaceSpec_ && surfaceSpec_->active()) {
    const std::string line = surfaceSpec_->counts().Line("MOTION (surface contacts)");
    fprintf(stderr, "%s\n", line.c_str());
    Logf(LogLevel::Info, "%s", line.c_str());
  }
  if (aimAhead_ && aimAhead_->active()) {
    const std::string line = aimAhead_->counts.Line("AIM (muzzles)");
    fprintf(stderr, "%s\n", line.c_str());
    Logf(LogLevel::Info, "%s", line.c_str());
  }
  if (navSpec_ && navSpec_->active()) {
    const std::string line = navSpec_->counts().Line("NAV (navigators' unit tests)");
    fprintf(stderr, "%s\n", line.c_str());
    Logf(LogLevel::Info, "%s", line.c_str());
  }
  wtrap::Report();  // (MOHO64_PAR_WRITETRAP's lines)
  if (getenv("MOHO64_SWEEP_CHECK") && strcmp(getenv("MOHO64_SWEEP_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_SWEEP_CHECK: %llu sweeps freed all %llu tasks the skipped drains had found freeable; at most %zu waited unswept\n",
            static_cast<unsigned long long>(sweepChecks), static_cast<unsigned long long>(sweepCheckedTasks), sweepWaitingPeak);
  if (CmdOrderCheck())
    fprintf(stderr, "moho64 MOHO64_CMDORDER_CHECK: %llu command orders and re-link lists compared with the sort / scan: all equal\n",
            static_cast<unsigned long long>(cmdOrderChecks));
  if (getenv("MOHO64_CATCACHE_CHECK") && strcmp(getenv("MOHO64_CATCACHE_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_CATCACHE_CHECK: %llu kept category answers compared with BpInCategory: all equal\n",
            static_cast<unsigned long long>(catCacheChecks));
  if (getenv("MOHO64_UNITGRID_CHECK") && strcmp(getenv("MOHO64_UNITGRID_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_UNITGRID_CHECK: %llu unit grids compared with the one loop's: all equal\n",
            static_cast<unsigned long long>(unitGridChecks));
  if (getenv("MOHO64_ECONSUM_CHECK") && strcmp(getenv("MOHO64_ECONSUM_CHECK"), "0"))
    fprintf(stderr,
            "moho64 MOHO64_ECONSUM_CHECK: %llu joins of phase D's adders compared with the worker lists': all equal; "
            "%llu sums sorted\n",
            static_cast<unsigned long long>(econSumChecks), static_cast<unsigned long long>(econSumSorts));
  if (getenv("MOHO64_CBWALK_CHECK") && strcmp(getenv("MOHO64_CBWALK_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_CBWALK_CHECK: %llu walks compared with the walk of every unit: all equal\n",
            static_cast<unsigned long long>(cbWalkChecks));
  if (getenv("MOHO64_ORDERKEEP_CHECK") && strcmp(getenv("MOHO64_ORDERKEEP_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_ORDERKEEP_CHECK: %llu kept motion / army / dirty orders compared with the sort: all "
            "equal; %llu made by a full sort\n",
            static_cast<unsigned long long>(orderKeepChecks), static_cast<unsigned long long>(orderKeepSorts));
  if (getenv("MOHO64_CARGO_CHECK") && strcmp(getenv("MOHO64_CARGO_CHECK"), "0"))
    fprintf(stderr, "moho64 MOHO64_CARGO_CHECK: %llu loaded-unit lists compared with the walk of every unit: all equal\n",
            static_cast<unsigned long long>(cargoChecks));
  for (const auto& [m, n] : immediateInPhase_)
    Logf(LogLevel::Info, "moho64: parallel order: %s called at once inside the entity pass's phases x%llu (not deferred)",
         m.c_str(), static_cast<unsigned long long>(n));
  if (getenv("MOHO64_DEBUG_OWNED")) ReportOwned("at the end");
  if (rec_) fclose(rec_);
  owned_.clear();  // unbind every engine object while the Lua state still exists
  deadtrap::Report();
  ReleaseEffectObjects(*this);
  ReleaseAnimators(*this);
  armies_.clear();
  threads_.reset();
  if (state_ && g_crashPlace.luaMain == state_->L()) g_crashPlace.luaMain = nullptr;  // (core/crash.h)
  think_.clear();  // (before the match's state, whose objects they stand for)
  state_.reset();
  // per-sim tables kept by address: last, as the teardown above may still use them
  LandNavForget(*this);
  AirForget(*this);
  FormationsForget(*this);
  MotorsForget(*this);
  for (auto& c : caches) c.reset();  // what was read from this sim's blueprints and map (sim/sim_cache.h)
}

lua_State* Sim::L() const { return state_ ? state_->L() : nullptr; }

Sim* Sim::From(lua_State* L) { return static_cast<Sim*>(lua_getextra(L, 1)); }

// MOHO64_DEBUG_RNG: one line per draw (tick, value, caller address relative to the image, for addr2line /
// llvm-symbolizer)
__attribute__((noinline)) void Sim::RngTrace(uint32_t r) {
  const uintptr_t where = ImageOffset(__builtin_return_address(0));
  if (rec_) {
    RecorderDraw(where);
    if (!rngTrace_) return;
  }
  Logf(LogLevel::Info, "rngdbg %u %08x %llx", tick_, r, static_cast<unsigned long long>(where));
  static const char* bt = getenv("MOHO64_DEBUG_RNGBT");
  if (bt && tick_ == static_cast<uint32_t>(atoi(bt))) {
    void* fr[12];
    int n = CaptureFrames(fr, 12);
    std::string s;
    for (int i = 1; i < n; ++i) {
      char b[32];
      snprintf(b, sizeof b, " %llx", static_cast<unsigned long long>(ImageOffset(fr[i])));
      s += b;
    }
    Logf(LogLevel::Info, "rngbt%s", s.c_str());
  }
}

// The sim random helpers run on the x87 at precision control 24 (core/dmath.h): every op rounds to float.
float Sim::U01() { return static_cast<float>(NextUInt32()) * 0x1p-32f; }
double Sim::FRand(float lo, float hi) {
  uint32_t u = NextUInt32();
  return dmath::MulU32(u, hi - lo) * 0x1p-32f + lo;
}
float Sim::BpUniform(float base, float range) {
  float lo = -0.0f - range;
  uint32_t u = NextUInt32();
  return (dmath::MulU32(u, range - lo) * 0x1p-32f + lo) + base;
}
namespace {
thread_local Sim::DeferSink* tl_deferSink = nullptr;  // (the worker's own list while a phase's turn runs on the pool)
thread_local std::vector<std::pair<uint64_t, Unit*>>* tl_econAdders = nullptr;  // (phase D on the pool: the worker's own adders)
thread_local std::pair<uint64_t, Unit*>* tl_econSlot = nullptr;  // (phase D on the pool: the turn's own place)
thread_local std::vector<std::pair<uint64_t, Unit*>>* tl_econCheck = nullptr;  // (MOHO64_ECONSUM_CHECK)
bool EconSumCheck() {
  static const bool on = getenv("MOHO64_ECONSUM_CHECK") && strcmp(getenv("MOHO64_ECONSUM_CHECK"), "0");
  return on;
}
}

void Sim::NoteEconAdder(Unit* u) {
  if (std::vector<std::pair<uint64_t, Unit*>>* v = tl_econAdders) {
    // (2026-11-20, phase D on the pool: the turn's first note into its place, so that the join is in the turns' order,
    // which is the order of creation but for the units sent to the pass's end; a further note in the same turn into
    // the worker's list, joined after them. The sum sorts by creation serial when the list is not in order, as before:
    // the keys are unique, so its order is the one order of the keys whatever order the join gives.)
    if (std::pair<uint64_t, Unit*>* s = tl_econSlot; s && !s->second) *s = {u->entSeq, u};
    else v->emplace_back(u->entSeq, u);
    if (tl_econCheck) tl_econCheck->emplace_back(u->entSeq, u);
    return;
  }
  econAdders_.emplace_back(u->entSeq, u);
}

void Sim::RunTurns(const char* stage, size_t n, const std::function<void(size_t)>& turn, const std::vector<uint32_t>* alone) {
  const auto isAlone = [alone](size_t k) { return alone && !alone->empty() && std::binary_search(alone->begin(), alone->end(), static_cast<uint32_t>(k)); };
  static const bool parStages = !(getenv("MOHO64_PAR_STAGES") && !strcmp(getenv("MOHO64_PAR_STAGES"), "0"));
  const bool checked = workers().Check().mode != ParCheck::kOff;
  const bool onPool = checked || (parStages && workers().Threads() > 1 && !wtrap::On());
  deferring_ = true;
  if (onPool) {
    if (deferSinks_.size() < static_cast<size_t>(workers().Threads())) deferSinks_.resize(workers().Threads());
    navigation().ApplyTerrainChanges();
    workers().ParallelFor(stage, n, checked ? 1 : 16, [&](size_t b, size_t e, int w) {
      DeferSink& sink = deferSinks_[static_cast<size_t>(w)];
      tl_deferSink = &sink;
      for (size_t k = b; k < e; ++k) {
        if (isAlone(k)) continue;
        sink.key = static_cast<uint32_t>(k);
        sink.seq = 0;
        turn(k);
      }
      tl_deferSink = nullptr;
    });
    MergeDeferSinks();
  } else {
    for (size_t k = 0; k < n; ++k) {
      if (isAlone(k)) continue;
      DeferTurn(static_cast<uint32_t>(k));
      turn(k);
    }
  }
  if (alone)
    for (uint32_t k : *alone) {
      DeferTurn(k);
      turn(k);
    }
  deferring_ = false;
}

void Sim::MergeDeferSinks() {
  for (DeferSink& s : deferSinks_) {
    for (DeferredCall& c : s.calls) deferred_.push_back(std::move(c));
    s.calls.clear();
    deferredImpulses_.insert(deferredImpulses_.end(), s.impulses.begin(), s.impulses.end());
    s.impulses.clear();
  }
}

void Sim::DeferScriptCall(ScriptObject* obj, const char* method, std::vector<ScriptArg> args) {
  DeferredCall c;
  if (DeferSink* s = tl_deferSink) {
    c.key = (static_cast<uint64_t>(s->key) << 32) | s->seq++;
    c.object = obj;
    c.method = method;
    c.args = std::move(args);
    s->calls.push_back(std::move(c));
    return;
  }
  c.key = (static_cast<uint64_t>(deferKey_) << 32) | deferSeq_++;
  c.object = obj;
  c.method = method;
  c.args = std::move(args);
  deferred_.push_back(std::move(c));
}

void Sim::DeferAction(std::function<void()> action) {
  DeferredCall c;
  if (DeferSink* s = tl_deferSink) {
    c.key = (static_cast<uint64_t>(s->key) << 32) | s->seq++;
    c.action = std::move(action);
    s->calls.push_back(std::move(c));
    return;
  }
  c.key = (static_cast<uint64_t>(deferKey_) << 32) | deferSeq_++;
  c.action = std::move(action);
  deferred_.push_back(std::move(c));
}

void Sim::DeferImpulse(Unit* u, const Vec3& impulse) {
  if (DeferSink* s = tl_deferSink) {
    s->impulses.push_back({(static_cast<uint64_t>(s->key) << 32) | s->seq++, u, impulse});
    return;
  }
  deferredImpulses_.push_back({(static_cast<uint64_t>(deferKey_) << 32) | deferSeq_++, u, impulse});
}

void Sim::SumUnitEconomy() {
  if (econAdders_.empty()) return;
  // (By the creation serials kept beside the units: phase D's turns come in the pass's order, which is creation order
  // but for the units sent to the pass's end and the ones made in it, so the list is mostly sorted already and is
  // sorted only when it is not. A unit is noted once a beat, so the keys are unique: the order is that of the earlier
  // sort of every unit by entSeq, exactly; the sort no longer reads the units, 2026-11-13.)
  auto byKey = [](const std::pair<uint64_t, Unit*>& a, const std::pair<uint64_t, Unit*>& b) { return a.first < b.first; };
  if (!std::is_sorted(econAdders_.begin(), econAdders_.end(), byKey)) {
    std::sort(econAdders_.begin(), econAdders_.end(), byKey);
    ++econSumSorts;
  }
  for (const auto& [seq, u] : econAdders_) {
    if (!u->army || u->econAddTick != tick_) continue;
    ArmyEconomy& e = u->army->econ;
    for (int i = 0; i < 2; ++i) {
      e.income[i] += u->econAdd[i];
      e.incomeTrend[i] += u->econAdd[i];
      e.maxStorage[i] += u->econStorageAdd[i];
    }
  }
  econAdders_.clear();
}

void Sim::RunDeferredScriptCalls() {
  if (deferred_.empty() && deferredImpulses_.empty()) return;
  std::vector<DeferredCall> calls;
  calls.swap(deferred_);
  // (the pushes, in the order of their keys; each is run before the first call with a later key. A turn counts its calls
  // and its pushes with one count, so no two keys are the same.)
  std::vector<DeferredImpulse> impulses;
  impulses.swap(deferredImpulses_);
  auto byKey = [](const DeferredImpulse& a, const DeferredImpulse& b) { return a.key < b.key; };
  if (!std::is_sorted(impulses.begin(), impulses.end(), byKey)) std::sort(impulses.begin(), impulses.end(), byKey);
  size_t pushed = 0;
  auto pushUntil = [&](uint64_t key) {
    for (; pushed < impulses.size() && impulses[pushed].key < key; ++pushed) AddImpulse(impulses[pushed].unit, impulses[pushed].impulse);
  };
  // (2026-11-13: the order is had from (key, place) pairs, not by moving the calls themselves, and only when the
  // list is not in order already: the workers' lists, each in its turns' order, mostly join in order. The place
  // breaks ties as the stable sort did, so the order is that sort's, exactly.)
  std::vector<std::pair<uint64_t, uint32_t>> order(calls.size());
  for (size_t i = 0; i < calls.size(); ++i) order[i] = {calls[i].key, static_cast<uint32_t>(i)};
  if (!std::is_sorted(order.begin(), order.end())) std::sort(order.begin(), order.end());
  lua_State* L = this->L();
  for (const auto& [key, at] : order) {
    DeferredCall& c = calls[at];
    pushUntil(key);
    if (c.action) {
      c.action();
      continue;
    }
    if (!c.object || !c.object->HasLuaObject()) continue;
    int n = 0;
    for (const ScriptArg& a : c.args) {
      switch (a.kind) {
        case ScriptArg::kString: lua_pushstring(L, a.string.c_str()); break;
        case ScriptArg::kNumber: lua_pushnumber(L, static_cast<lua_Number>(a.number)); break;
        case ScriptArg::kObject: PushObject(L, a.object); break;
        case ScriptArg::kTerrainType:  // (as OnTerrainTypeChange's site pushes it: the entry of TerrainTypes)
          PushTerrainTypes(L);
          lua_rawgeti(L, -1, static_cast<int>(a.number));
          lua_remove(L, -2);
          break;
      }
      ++n;
    }
    CallMethod(L, c.object, c.method, n);
  }
  pushUntil(~0ull);
  impulses.clear();
  if (deferredImpulses_.empty()) deferredImpulses_.swap(impulses);  // (its room kept for the next beat)
}

uint32_t Sim::ERand(Entity* e, RandPurpose p) {
  if (order != SimOrder::kParallel) return NextUInt32();
  if (e->randTick != tick_) {
    e->randTick = tick_;
    e->randN = 0;
  }
  return KeyedRand32(sessionSeed_, e->handle, tick_, static_cast<uint32_t>(p), e->randN++);
}
double Sim::EFRand(Entity* e, RandPurpose p, float lo, float hi) {
  if (order != SimOrder::kParallel) return FRand(lo, hi);
  uint32_t u = ERand(e, p);
  return dmath::MulU32(u, hi - lo) * 0x1p-32f + lo;
}
double Sim::Gauss() {
  if (hasGauss_) {
    hasGauss_ = false;
    return gauss_;
  }
  float x, y, q;
  do {
    x = static_cast<float>(NextUInt32()) * 0x1p-31f - 1.0f;
    y = static_cast<float>(NextUInt32()) * 0x1p-31f - 1.0f;
    q = y * y + x * x;
  } while (!(q < 1.0f));
  float t = static_cast<float>(-2.0 * dmath::Logd(static_cast<double>(q))) / q;  // fyl2x stays wide
  float f = std::sqrt(t);
  gauss_ = y * f;
  hasGauss_ = true;
  return x * f;
}

Army* Sim::GetArmy(lua_State* L, int idx) {
  if (lua_type(L, idx) == LUA_TNUMBER) {
    int i = static_cast<int>(lua_tonumber(L, idx));
    return i >= 1 && i <= static_cast<int>(armies_.size()) ? armies_[i - 1].get() : nullptr;
  }
  if (lua_isstring(L, idx)) {
    const char* n = lua_tostring(L, idx);
    for (auto& a : armies_)
      if (a->name == n) return a.get();
  }
  return nullptr;
}

bool Sim::LoadRules() { return LoadRulesState(false); }

bool Sim::LoadRulesState(bool withFixes) {
  const simheap::InGame inGame(this);
  SimFpScope fp;  // (core/fpenv.h: the blueprints' scripts compute values the sim keeps)
  MOHO_ZONE("load: rules and blueprints");
  // (outside the game's block: a host that keeps the rules state uses it on its own thread while the game runs)
  rules_ = simheap::Outside([&] { return std::make_unique<ScriptState>(ScriptState::Kind::Rules, vfs_); });
  rules_->SetHookDirs(hookDirs_);
  if (withFixes) rules_->SetExtraHooks(FixesHooks(vfs_));
  SimBlueprints::StartRecording(*rules_);
  SetModsGlobal(*rules_);
  return rules_->DoScript("/lua/ruleinit.lua");
}

namespace {
// The stock game's campaign mod, "Supreme Commander Campaign Branch" (mods.scd, /mods/CampaignBranch): FAF's
// SinglePlayerLaunch.lua starts a campaign operation with it (SetupCampaignSession line 124, mods.lua
// GetCampaignMods). The engine's fix to its blueprints is made in the rules state (docs/deviations.md 4).
constexpr char kCampaignBranchUid[] = "6aafe20a-e851-11db-b8be-ecc755d89593";
}  // namespace

bool Sim::RulesFixesWanted() const {
  // (without FAF: the stock loader leaves a map's own blueprints out, docs/deviations.md "Without FAF")
  if (PlainGameFiles(*vfs_)) {
    const std::string folder = MapFolderOf(mapFile);
    return !folder.empty() && !vfs_->FindFiles(folder, "*.bp").empty();
  }
  for (const std::string& uid : modUids_)
    if (hostfs::ToLower(uid) == kCampaignBranchUid) return true;
  return false;
}

bool Sim::RunString(const std::string& code, const std::string& chunkName) {
  const simheap::InGame inGame(this);
  SimFpScope fp;
  return state_->DoString(code, chunkName);
}

void Sim::SetModsGlobal(ScriptState& st) {
  lua_State* L = st.L();
  int top = lua_gettop(L);
  if (sessionMods.empty() || !PushSerializedLua(L, sessionMods) || !lua_istable(L, -1)) {
    lua_settop(L, top);
    SetActiveMods(st, modUids_);
    return;
  }
  // The mounted mods (hook folders) come from the uid list: say so if it differs from the session.
  std::vector<std::string> uids;
  for (int i = 1;; ++i) {
    lua_rawgeti(L, -1, i);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      break;
    }
    lua_pushstring(L, "uid");
    lua_rawget(L, -2);
    uids.push_back(lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
    lua_pop(L, 2);
  }
  if (uids != modUids_)
    Logf(LogLevel::Warning, "moho64: the session's %zu mods differ from the %zu mounted mods", uids.size(),
         modUids_.size());
  lua_setglobal(L, "__active_mods");
}

bool Sim::CallGlobal(const char* fn, int nargs) {
  lua_State* L = state_->L();
  int base = lua_gettop(L) - nargs;
  lua_pushcfunction(L, ScriptTraceback);
  lua_insert(L, base + 1);
  lua_pushstring(L, fn);
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_insert(L, base + 2);
  bool ok = lua_pcall(L, nargs, 0, base + 1) == 0;
  if (!ok) LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
  lua_settop(L, base);
  return ok;
}

bool Sim::Start(const ReplayHeader& replay) {
  const simheap::InGame inGame(this);
  SimFpScope fp;  // (core/fpenv.h: the sim runs in one floating-point state, whatever thread a host starts it on)
  MOHO_ZONE("load: session start");
  trace::Lap load(trace::Layer::Load);  // (the start-up's steps: the profiler's zones and the overlay's load times)
  // The sim's focus and the driver's pending one both start as the launch's (Sim::Sim 0x743a63 and the
  // CSimDriver ctor 0x73b7dc both read +0x68 of the launch info they are given): no change at the first Sync.
  requestedFocus_.store(focusArmy);
  rng_.seed(replay.seed);
  sessionSeed_ = replay.seed;
  hasGauss_ = false;
  rngTrace_ = getenv("MOHO64_DEBUG_RNG") != nullptr;
  RecorderOpen();
  cheats = replay.cheats;
  sessionScenario = replay.scenario;
  cmdSources.clear();
  for (const auto& src : replay.sources) cmdSources.push_back({src.name, src.pausesAllowed});

  // Map
  {
    MOHO_ZONE("load: map");
    std::string mapPath = replay.map;
    mapFile = mapPath;
    auto data = vfs_->ReadFile(mapPath);
    map_ = std::make_unique<TerrainMap>();
    std::string err;
    if (!data || !map_->Load(*data, &err)) {
      Logf(LogLevel::Error, "moho64: cannot load map %s: %s", mapPath.c_str(), data ? err.c_str() : "file not found");
      return false;
    }
    Logf(LogLevel::Info, "Background task \"Map loader %s\" finished.", Vfs::Normalize(mapPath).c_str());
    // the STIMap ctor 0x5779c0: the playable rect is the whole map until a script sets one
    playableRect[0] = 0;
    playableRect[1] = 0;
    playableRect[2] = map_->width();
    playableRect[3] = map_->height();
  }

  // Sim Lua state
  MOHO_LAP(load, "load: sim Lua state and bindings");
  state_ = std::make_unique<ScriptState>(ScriptState::Kind::Sim, vfs_);
  state_->gameVersion = gameVersion;  // (GetVersion: the session's, Start(SessionDescription))
  lua_State* L = state_->L();
  g_crashPlace.luaMain = L;  // a crash on this thread lists this state's Lua frames (core/crash.h); also each beat's
  // The collector (third_party/lua/lgcinc.c, gc_design.md). With the fixes the incremental one: stepped only at the
  // beat's end, by object counts, so its moments are the same on every machine and a collection never stops a beat
  // for long. Without them Lua 5.0's classic one, exactly the collector the original's replays were compared with.
  // MOHO64_GC=classic / incremental overrides.
  {
    bool incremental = fixes;
    if (const char* m = getenv("MOHO64_GC")) incremental = !std::strcmp(m, "incremental");
    lua_gpg_setgcmode(L, incremental ? 1 : 0);
    // The atomic step's weak tables on the pool (lgcinc.c lua_gpg_setparfor): the mode check reads only, and each
    // table's clearing writes only its own slots and the strings it keeps (marked black with atomic byte operations),
    // so the result is the one of the single thread at any thread count. Chris's big-test game at 40-48 min: ~106,000
    // weak tables (FAF's trash bags, ~15 a unit), their clearing 9-20 ms and the mode check 3-5 ms of an atomic step of
    // 28-32 ms (1 thread, MOHO64_GC_PHASES). From MOHO64_GC_PARMIN weak tables (default 4096); MOHO64_GC_PAR=0: never.
    static const bool gcPar = !getenv("MOHO64_GC_PAR") || std::strcmp(getenv("MOHO64_GC_PAR"), "0") != 0;
    if (incremental && gcPar && workers_->Threads() > 1) {
      const char* m = getenv("MOHO64_GC_PARMIN");
      const size_t parMin = m && *m ? static_cast<size_t>(std::strtoull(m, nullptr, 10)) : 4096;
      lua_gpg_setparfor(
          L,
          [](void* host, const char* stage, size_t n, size_t grain, lua_GpgTask task, void* ctx) {
            static_cast<WorkerPool*>(host)->ParallelFor(stage, n, grain, [task, ctx](size_t b, size_t e, int) { task(ctx, b, e); });
          },
          workers_.get(), parMin);
    }
  }
  state_->SetHookDirs(hookDirs_);
  if (fixes) state_->SetExtraHooks(FixesHooks(vfs_));
  prof::InstallLuaHooks(L);  // (MOHO64_PROFILE_HITCH only: the collector's timer, and the debug hooks if asked)
  lua_pushstring(L, "moho64.sim");  // (a fixed string, not &kSimKey: an address key hashes differently each run)
  lua_pushlightuserdata(L, this);
  lua_rawset(L, LUA_REGISTRYINDEX);
  lua_setextra(L, 1, this);
  // print(...): its lines kept for the host while collectPrints is set (sim.h; KeepPrint below)
  state_->onPrint = [this](const std::vector<std::string>& args) {
    if (!collectPrints) return false;
    KeepPrint(args);
    return true;
  };
  threads_ = std::make_unique<ThreadScheduler>(L);
  const bool plain = PlainGameFiles(*vfs_);
  // every engine function a script of a simulation state sees (also a think state's, below)
  auto registerAll = [this, plain](lua_State* L, ThreadScheduler* sched) {
  RegisterSimClasses(L);
  RegisterThreadBindings(L, sched);
  RegisterSimBindings(L);
  RegisterEntityBindings(L);
  RegisterPlatoonBindings(L);
  RegisterCommandBindings(L);
  RegisterEffectBindings(L);
  RegisterEconomyBindings(L);
  RegisterBuildBindings(L);
  RegisterCollisionBindings(L);
  RegisterMotorBindings(L);
  RegisterCombatBindings(L);
  RegisterAnimBindings(L);
  RegisterScriptBitBindings(L);
  RegisterAirBindings(L);
  RegisterTransportBindings(L);
  RegisterIntelBindings(L);
  RegisterThreatBindings(L);
  RegisterBrainBindings(L);
  RegisterAiBuildBindings(L);
  if (plain) {
    SetGlobal(L, "CreatePrefetchSet", l_CreatePrefetchSet);
    RegisterPlainGameBindings(L);
  }
  // The engine's own generic helpers (script/fastlib.h), only with the fixes: a playback of the original's replays
  // keeps the original's globals.
  if (fixes) {
    RegisterRemasteredLib(L);
    lua_pushstring(L, "Remastered");
    lua_rawget(L, LUA_GLOBALSINDEX);
    if (lua_istable(L, -1)) {  // (absent with MOHO64_NO_REMASTERED=1)
      lua_pushstring(L, "TerrainHeightWrites");
      lua_pushcfunction(L, l_TerrainHeightWrites);
      lua_rawset(L, -3);
      lua_pushstring(L, "OrderVersion");  // (the game's: what our scripts do differently since 1.3 asks for 3, sim.h)
      lua_pushnumber(L, orderVersion);
      lua_rawset(L, -3);
      // (M28's sums and lists make fewer tables than its own loops, and a table's number decides the order of a walk over keys
      // that are tables: a replay of before would drift, late and seldom. So they are there for new games only)
      if (orderVersion >= 3) {
        lua_pushstring(L, "ReclaimInRect");
        lua_pushcfunction(L, l_ReclaimInRect);
        lua_rawset(L, -3);
        lua_pushstring(L, "WorthInRect");
        lua_pushcfunction(L, l_WorthInRect);
        lua_rawset(L, -3);
        PushSumCells(L);
        PushCellValue(L);
      }
    }
    lua_pop(L, 1);
  }
  };
  registerAll(L, threads_.get());
  SetModsGlobal(*state_);
  // The user layer's language (prefs 'options_overrides.language', default '') - set by the engine.
  lua_pushstring(L, "");
  lua_setglobal(L, "__language");
  bps_.fileExists = [vfs = vfs_](const std::string& path) { return vfs->Exists(path); };
  bps_.CopyToSim(rules_->L(), L);
  if (!keepRules && !thinkApart) rules_.reset();  // the rules state is done (a host that asked keeps it: TakeRules; the think spaces copy from it below)
  if (fixes && !plain) RegisterEffectAliases(bps_);
  RegisterCategoryBindings(L, &bps_);

  MOHO_LAP(load, "load: simInit.lua");
  if (thinkApart) ThinkBeforeScripts(L);
  if (!state_->DoScript("/lua/simInit.lua")) return false;
  // Computer players that think apart (sim/think.h; docs/deviations.md 36): one script state for each team of them, with the
  // match's functions, blueprints and scripts.
  if (thinkApart) {
    MOHO_LAP(load, "load: think spaces");
    const std::string plan = ThinkPlanFile(L, *vfs_);
    if (!plan.empty()) think_ = ThinkSpacesFor(L, plan, replay, thinkApart == 2 ? 2 : 3);
    for (auto& space : think_) {
      space->state = std::make_unique<ScriptState>(ScriptState::Kind::Sim, vfs_);
      // (the collector the match has: a step a beat, ThinkRun, not the whole state at once in the middle of a thought)
      if (const char* m = getenv("MOHO64_GC"); m ? !std::strcmp(m, "incremental") : fixes) lua_gpg_setgcmode(space->state->L(), 1);
      space->state->gameVersion = gameVersion;
      space->state->SetHookDirs(hookDirs_);
      if (fixes) space->state->SetExtraHooks(FixesHooks(vfs_));
      lua_State* T = space->L();
      lua_pushstring(T, "moho64.sim");
      lua_pushlightuserdata(T, this);
      lua_rawset(T, LUA_REGISTRYINDEX);
      lua_setextra(T, 1, this);
      space->threads = std::make_unique<ThreadScheduler>(T);
      registerAll(T, space->threads.get());
      SetModsGlobal(*space->state);
      lua_pushstring(T, "");
      lua_setglobal(T, "__language");
      space->bps = std::make_unique<SimBlueprints>();
      space->bps->fileExists = bps_.fileExists;
      space->bps->CopyToSim(rules_->L(), T);
      RegisterCategoryBindings(T, space->bps.get());
      if (!space->state->DoScript("/lua/simInit.lua")) return false;
      ThinkTwinsBegin(*space, L);
    }
    if (!think_.empty()) {
      thinkTraffic_ = ThinkTrafficBegin(L, think_, plan);
      bool ready = true;
      for (auto& space : think_) ready = ready && ThinkRunText(*space->state, kThinkLoad, plan);
      ready = ready && ThinkRunText(*state_, kThinkForward, plan);
      if (!ready) {  // (nothing of the match has been changed yet)
        Logf(LogLevel::Error, "moho64: %s has a fault: its players think in the match as always", plan.c_str());
        ThinkTrafficEnd(thinkTraffic_.get(), false);
        think_.clear();
        thinkTraffic_.reset();
      }
    }
  }
  if (!keepRules) rules_.reset();  // the rules state is done (a host that asked keeps it: TakeRules)
  MOHO_LAP(load, "load: scenario info");

  // ScenarioInfo from the session; ArmySetup from the armies' player options.
  auto setScenario = [&](lua_State* L, const ThinkSpace* space) {
  if (!PushSerializedLua(L, replay.scenario) || !lua_istable(L, -1)) {
    Logf(LogLevel::Error, "moho64: bad scenario info in replay");
    return false;
  }
  lua_pushstring(L, "ArmySetup");
  lua_newtable(L);
  for (const auto& a : replay.armies) {
    if (!PushSerializedLua(L, a.options) || !lua_istable(L, -1)) {
      Logf(LogLevel::Error, "moho64: bad army options in replay");
      return false;
    }
    if (space && ThinkSpaceOf(think_, static_cast<int>(&a - replay.armies.data())) && !space->Plays(static_cast<int>(&a - replay.armies.data()))) {
      lua_pushstring(L, "AIPersonality");  // (another space's player: to this one a computer player like any other)
      lua_pushstring(L, thinkTraffic_->elsewhere.c_str());
      lua_rawset(L, -3);
    }
    lua_pushstring(L, "ArmyName");
    lua_rawget(L, -2);
    lua_insert(L, -2);
    lua_rawset(L, -3);
  }
  lua_rawset(L, -3);
  lua_setglobal(L, "ScenarioInfo");
  return true;
  };
  if (!setScenario(L, nullptr)) return false;
  for (auto& space : think_)
    if (!setScenario(space->L(), space.get())) return false;

  using clk = std::chrono::steady_clock;
  auto t0 = clk::now();
  auto lap = [&](const char* what) {
    auto t1 = clk::now();
    Logf(LogLevel::Debug, "moho64: %s %.2f s", what, std::chrono::duration<double>(t1 - t0).count());
    t0 = t1;
  };
  MOHO_LAP(load, "load: SetupSession");
  // (The original logs an error in it and goes on, 0x744422; ours refuses the start: without the map's scripts, which it
  // reads, no army would get anything.)
  if (!CallGlobal("SetupSession", 0)) return false;
  lap("SetupSession");
  MOHO_LAP(load, "load: CreateArmies");
  if (!CreateArmies(replay)) return false;
  lap("CreateArmies");
  for (auto& space : think_)
    if (!ThinkSession(*space, L, armies_)) return false;
  MOHO_LAP(load, "load: map props");
  CreateMapProps();  // Prop::PROP_Create in the original, then the count is logged
  Logf(LogLevel::Warning, " NUM PROPS = %zu", map_->props.size());
  lap("map props");
  MOHO_LAP(load, "load: BeginSession");
  // An error in it (a map's OnPopulate or OnStart that fails) is logged and the game goes on with what it did until then
  // (0x7448aa -> 0x7448d7, "BeginSession() failed: %s").
  if (!CallGlobal("BeginSession", 0)) Logf(LogLevel::Warning, "BeginSession() failed: the game goes on without the rest of it");
  lap("BeginSession");
  // Sim::PostInitialize 0x7464d0, right after BeginSession (0x7448e7): with the lobby's option PrebuiltUnits "On" (exactly,
  // 0x746590) the script's InitializePrebuiltUnits for every army that is not civilian (army+0x44, 0x7465d1), in their
  // order; an error in one is logged and the next goes on (0x746670).
  {
    const int top = lua_gettop(L);
    lua_getglobal(L, "ScenarioInfo");
    bool on = false;
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, "Options");
      if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "PrebuiltUnits");
        on = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), "On");
      }
    }
    lua_settop(L, top);
    if (on) {
      for (const auto& a : armies_) {
        if (a->civilian) continue;
        lua_pushstring(L, a->name.c_str());
        CallGlobal("InitializePrebuiltUnits", 1);
      }
      lap("InitializePrebuiltUnits");
    }
  }
  if (fixes) CheckEffectAliases(L, bps_);
  MOHO_LAP(load, "load: AI analysis and first sync");
  ai::AfterSessionStart(*this);  // our own AI's map analysis, in a session with our AI (or MOHO64_AI_MAPDUMP)
  ai::IndexAfterSessionStart(*this);  // ... its unit ratings and index (or MOHO64_AI_RATINGS)
  SetupSync();  // the original's "beat 0" Sync, before any beat
  return true;
}

bool Sim::IsWithin(float x, float z, float m, bool wholeMap) const {
  if (wholeMap) {  // (0x62ca6e: the heightfield's size - 1, x87 sums at single precision)
    const float W = map_ ? static_cast<float>(map_->width()) : 0.0f, H = map_ ? static_cast<float>(map_->height()) : 0.0f;
    // (the two upper tests are x87 compares that branch away on "x + m >= W" (jae 0x62cac8) and on to true on
    // "z + m < H" (jb 0x62caec): an unordered (NaN) compare sets CF, so a NaN place passes both, as it passes the
    // SSE "ja" tests of both branches. Same results for every other value.)
    return !(0.0f > x - m) && !(0.0f > z - m) && !(x + m >= W) && !(z + m >= H);
  }
  return !(static_cast<float>(playableRect[0]) > x - m) && !(static_cast<float>(playableRect[1]) > z - m) &&
         !(x + m > static_cast<float>(playableRect[2])) && !(z + m > static_cast<float>(playableRect[3]));
}

bool Sim::FixesFor(const SessionDescription& session) {
  bool on = session.fixes >= 0 ? session.fixes != 0 : !session.replay;
  // The replay of a game this engine played with the fixes carries their mark (Options.RemasterFixes = "on" in its
  // scenario): it plays back with them, as it was played. The original's replays have no mark and keep them off.
  if (session.fixes < 0 && session.replay && ScenarioMarksFixes(session.header.scenario)) on = true;
  if (const char* f = getenv("MOHO64_FIXES")) on = f[0] == '1';
  return on;
}

bool Sim::ParDefault() const { return fixes && workers_->Threads() > 1; }

namespace {
// The multicore stages' minimum items (Sim::Start; MOHO64_PAR_<NAME>=on:N overrides): units in the entity pass a beat
// for MOTION and AIM; for NAV, navigators that test in one army's navigator stage (the stages run army by army).
// NAV's was 110, measured on two-army B3-16k; with many armies each stage holds fewer. Measured in one run by beat
// parity (7 threads; the navigators' execute, the minimum against 110): Chris's 10-army game of 2026-11-01 at 35-50 min
// (7 AIs, 6,400-7,350 units) 24: -28%, 48: -15%; B1S (4 AIs, 36000 beats) 8: +27%, 24: +20%, 48: +1% (noise). 48
// takes most of the many-army gain without slowing the 4-army game.
constexpr size_t kParMotionMin = 1024, kParAimMin = 1024, kParNavMin = 48;
}  // namespace

bool Sim::Start(const SessionDescription& session) {
  const simheap::InGame inGame(this);
  SimFpScope fp;
  focusArmy = session.focusArmy;
  isReplay = session.replay;
  fixes = FixesFor(session);
  // A game with the fixes on and no fix files is a broken install, not a game to play unfixed (Chris, 2026-11-09):
  // it does not start, and says why. MOHO64_FIXES=0 plays without them on purpose.
  if (fixes && FixesHookFolder(PlainGameFiles(*vfs_)).empty()) {
    Logf(LogLevel::Error, "moho64: the engine's script fixes are on, but their folder (data/fixes%s/hook) is not beside the "
                          "program or one folder up (MOHO64_FIXES_DIR names it). The install is incomplete: the game "
                          "does not start. (MOHO64_FIXES=0 plays without the fixes.)", PlainGameFiles(*vfs_) ? "/plain" : "");
    return false;
  }
  // The beat's order (docs/parallel-mode.md 5)
  {
    int version = 0;
    int want = session.simOrder >= 0 ? session.simOrder : ScenarioSimOrder(session.header.scenario, &version);
    // (asked by the host itself, or a session written by hand for a test, which names none: this engine's. Every game a
    // player made has the number)
    if (session.simOrder >= 0 || !version) version = kSimOrderVersion;
    if (const char* o = getenv("MOHO64_SIM_ORDER"); o && *o) {
      want = !std::strcmp(o, "parallel") ? 1 : 0;
      version = kSimOrderVersion;
    }
    if (want && !fixes) {
      Logf(LogLevel::Error, "moho64: parallel order needs the engine's script fixes, and this session has them off: not started "
                            "(docs/parallel-mode.md 5)");
      return false;
    }
    if (want && version > kSimOrderVersion) {
      Logf(LogLevel::Error, "moho64: this game was made with parallel order version %d; this engine plays version %d: not "
                            "started (a newer engine is needed)", version, kSimOrderVersion);
      return false;
    }
    if (want && version < kSimOrderSame)
      Logf(LogLevel::Warning, "moho64: this game was made with parallel order version %d; this engine plays version %d: it "
                              "may play differently from how it was played", version, kSimOrderVersion);
    order = want ? SimOrder::kParallel : SimOrder::kOriginal;
    if (egrid_) egrid_->SetCanonical(order == SimOrder::kParallel), egrid_->SetCapped(fixes);  // (before any entity is placed: Start(header))
    orderVersion = want ? version : 0;
    ordersAfterDefeat = ScenarioOrdersAfterDefeat(session.header.scenario);
    if (const char* o = getenv("MOHO64_ORDERS_AFTER_DEFEAT"); o && *o) ordersAfterDefeat = *o != '0';
    thinkApart = want ? ScenarioThinkApart(session.header.scenario) : 0;
    if (const char* o = getenv("MOHO64_THINK_APART"); o && *o) thinkApart = !want || *o == '0' ? 0 : *o == '2' ? 2 : 1;
    fastPaths = ScenarioFastPaths(session.header.scenario);
    if (const char* o = getenv("MOHO64_FAST_PATHS"); o && *o) fastPaths = *o != '0';
    freeCap = ScenarioFreeCap(session.header.scenario);
    if (const char* o = getenv("MOHO64_FREE_CAP"); o && *o) freeCap = *o != '0';
    if (freeCap) Logf(LogLevel::Info, "moho64: walls and storages do not count toward the unit cap (the lobby's choice)");
    if (fastPaths) Logf(LogLevel::Info, "moho64: big groups get their paths sooner (the game's rule)");
    if (ordersAfterDefeat) Logf(LogLevel::Info, "moho64: a defeated army's units take orders while cheats are on (the game option)");
    Logf(LogLevel::Info, "moho64: the beat's order: %s", want ? "parallel (docs/parallel-mode.md)" : "the original's");
  }
  // (what is deleted during the game: Sim::FreeDeadLevel)
  if (FreeDeadLevel() == 0)
    Logf(LogLevel::Info, "moho64: MOHO64_KEEP_DEAD: no dead object is deleted before the game ends");
  else
    Logf(LogLevel::Info, "moho64: dead shells and ended tasks%s are deleted during the game (level %d; MOHO64_KEEP_DEAD=1 "
                         "keeps every object to the game's end)%s",
         FreeDeadLevel() >= 3 ? ", props, motors and every other entity that is no unit"
                              : FreeDeadLevel() >= 2 ? ", props and their motors" : "",
         FreeDeadLevel(),
         deadtrap::On() ? "; MOHO64_DEAD_TRAP: a deleted object's pages are taken away" : "");
  // The game version's rules (replay.h; engine-ref/specs/faf3840.md): the header's, as the original's replay player
  // accepts only its own (VCR_SetupReplaySession 0x876665 compares the file's version with the exe's)
  {
    const int asked = HeaderGameVersion(session.header.version);
    const bool plain = PlainGameFiles(*vfs_);  // (3599 is known only with the scripts it belongs to)
    const auto rules = [&](int n) { return n >= kGameVersion3841 ? kGameVersion3841 : n >= kGameVersion3840 ? kGameVersion3840 : plain && n == kGameVersion3599 ? n : kGameVersion3839; };
    int v = rules(asked);
    if (const char* o = getenv("MOHO64_GAME_VERSION"); o && *o) v = rules(std::atoi(o));
    else if (asked != v)
      Logf(LogLevel::Warning, "moho64: the game version %d (\"%s\") is not one this engine knows: it plays by %d's rules",
           asked, session.header.version.c_str(), v);
    gameVersion = v;
    Logf(LogLevel::Info, "moho64: the game version's rules: %d", gameVersion);
  }
  // The multicore switches' default, now that the fixes are known (ParDefault); one given in the environment stays as
  // it was read. (The intel stages' switches are settled at their first use in a beat, per sim: sim/intel.cpp.)
  {
    const bool on = ParDefault();
    if (!SpecModeGiven("MOTION")) surfaceSpec_->SetMode(on ? SpecMode::kOn : SpecMode::kOff);
    if (!SpecModeGiven("AIM")) aimAhead_->mode = on ? SpecMode::kOn : SpecMode::kOff;
    if (!SpecModeGiven("NAV")) navSpec_->SetMode(on ? SpecMode::kOn : SpecMode::kOff);
    // The minimum a beat for each (on:N overrides; verify / redo: none). Measured (e1, 2026-10-31, quiet machine, same-
    // moment pairs): the entity pass's stages (MOTION + AIM) cost more than they save below about 1,000 units in the
    // pass (b8, B1's first 8000 beats: +0.01..+0.05 ms a beat) and pay above it (B1 at 2,000-2,700 units -0.1..-0.3 ms,
    // B3-2000 entity pass -6%); the navigators' (NAV, per army's stage since the stages run army by army) cost at 63
    // and 88 navigators testing in an army's stage (B3-2000 / B3-8000: +5% / +2% of the navigators' phase) and pay at
    // 138 (B3-16k: -3.5%); the line between them crosses near 106.
    surfaceSpec_->SetMinItems(SpecMinFromEnvironment("MOTION", kParMotionMin));
    aimAhead_->minItems = SpecMinFromEnvironment("AIM", kParAimMin);
    navSpec_->SetMinItems(SpecMinFromEnvironment("NAV", kParNavMin));
    const char* why = on ? " (the default: a game with the fixes, more than one thread)" : "";
    if (surfaceSpec_->active())
      Logf(LogLevel::Info, "moho64: MOHO64_PAR_MOTION=%s%s: the entity pass's contact searches are made ahead (beats of %zu units or more)",
           SpecModeName(surfaceSpec_->mode()), SpecModeGiven("MOTION") ? "" : why, surfaceSpec_->minItems());
    if (aimAhead_->active())
      Logf(LogLevel::Info, "moho64: MOHO64_PAR_AIM=%s%s: the aim controllers' muzzles are made ahead (beats of %zu units or more)",
           SpecModeName(aimAhead_->mode), SpecModeGiven("AIM") ? "" : why, aimAhead_->minItems);
    if (navSpec_->active())
      Logf(LogLevel::Info, "moho64: MOHO64_PAR_NAV=%s%s: the navigators' unit tests are played ahead (an army's stage of %zu navigators or more)",
           SpecModeName(navSpec_->mode()), SpecModeGiven("NAV") ? "" : why, navSpec_->minItems());
  }
  // A fix made in the blueprints needs the rules state: the hosts load the rules (LoadRules) before the session
  // says whether the fixes are on, so the rules are the original's. With the fixes, and only in a game that has
  // what such a fix is for (the stock campaign mod's blueprints, deviations.md 4; without FAF a map with blueprints of
  // its own), they are loaded again, now with the fix files joined as in the sim state. Nothing else changes: any other
  // game, and every playback of the original's replays, keeps the rules as LoadRules made them.
  mapFile = session.header.map;
  if (fixes && rules_ && RulesFixesWanted()) {
    Logf(LogLevel::Info, "moho64: the rules are loaded again with the engine's script fixes (%s)",
         PlainGameFiles(*vfs_) ? "the map's own blueprints" : "the stock campaign mod");
    if (!LoadRulesState(true)) {
      // (without FAF a map's broken blueprint stops the stock loader's later steps: such a map plays as it did there,
      // without its own blueprints)
      if (!PlainGameFiles(*vfs_)) return false;
      Logf(LogLevel::Warning, "moho64: the map's own blueprints stop the game's rules from loading: played without them");
      if (!LoadRulesState(false)) return false;
    }
  }
  return Start(session.header);
}

bool Sim::CreateArmies(const ReplayHeader& replay) {
  lua_State* L = state_->L();
  if (replay.armies.size() > static_cast<size_t>(kReconArmies)) {  // (what each army sees of a unit is kept for so many)
    Logf(LogLevel::Error, "sim: %zu armies in this session, at most %d can play", replay.armies.size(), kReconArmies);
    return false;
  }
  // Armies of the session, in session order.
  int saveArmies = lua_gettop(L) + 1;
  lua_pushnil(L);
  lua_getglobal(L, "ScenarioInfo");
  lua_pushstring(L, "ArmySetup");
  lua_gettable(L, -2);
  int setup = lua_gettop(L);
  for (const auto& ra : replay.armies) {
    if (!PushSerializedLua(L, ra.options)) continue;
    int opts = lua_gettop(L);
    lua_pushstring(L, "ArmyName");
    lua_rawget(L, opts);
    std::string name = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    lua_pop(L, 1);  // every army of the session exists, also those the map's save lacks (probe: ARMY_9)
    auto army = std::make_unique<Army>();
    army->index = static_cast<int>(armies_.size()) + 1;
    army->name = name;
    lua_pushstring(L, name.c_str());
    lua_gettable(L, setup);  // the ArmySetup entry (shared with Lua)
    int entry = lua_gettop(L);
    lua_pushstring(L, "ArmyIndex");
    lua_pushnumber(L, army->index);
    lua_rawset(L, entry);
    auto field = [&](const char* k) {
      lua_pushstring(L, k);
      lua_rawget(L, entry);
    };
    field("PlayerName");
    army->nickname = lua_isstring(L, -1) ? lua_tostring(L, -1) : name;
    field("Faction");
    army->faction = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) - 1 : 0;
    field("Civilian");
    army->civilian = lua_toboolean(L, -1);
    field("Human");
    army->human = lua_toboolean(L, -1);
    field("AIPersonality");  // (CArmyImpl ctor 0x6fe94f: "Human" for a human, else the option)
    army->personality = army->human ? "Human" : (lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
    field("ArmyColor");
    army->armyColor = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : 0;
    field("PlayerColor");
    army->playerColor = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : 0;
    army->sources = ra.sources;
    lua_settop(L, setup);
    armies_.push_back(std::move(army));
  }
  lua_settop(L, saveArmies - 1);
  // Our own AI, only when an army plays it (docs/ai-architecture.md 4.1): its scripts from data/ai into this state
  // alone (src/ai/scripts.h; nothing is mounted, so the host's file system and its next game never see them) and its
  // Lua functions (src/ai/map_analysis.h, Remastered.AI*). Every other session's Lua state stays exactly as it was
  // (no extra objects for the collector to count). Before the brains: OnCreateArmyBrain imports
  // /lua/aibrains/index.lua, which data/ai hooks with our lobby keys.
  if (fixes && ai::SessionHasOurAi(*this)) {
    ai::JoinOurAiScripts(*state_);
    ai::RegisterMapBindings(L);
    ai::RegisterIndexBindings(L);
  }
  // The lobby's unit cap: the CArmyImpl ctor (0x6ff2ed) takes Options.UnitCap only when it is a string
  // (LuaObject::IsString 0x907370: the type itself, not a number), as atol; 500 when it is none or atol gives 0.
  // (A campaign's options have none: its armies start at 500.)
  float cap = 500;
  lua_getglobal(L, "ScenarioInfo");
  lua_pushstring(L, "Options");
  lua_gettable(L, -2);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "UnitCap");
    lua_gettable(L, -2);
    if (lua_type(L, -1) == LUA_TSTRING) {
      const long long v = std::clamp(std::strtoll(lua_tostring(L, -1), nullptr, 10), -2147483648LL, 2147483647LL);  // (atol as Windows has it)
      if (v) cap = static_cast<float>(v);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 2);
  for (auto& a : armies_) {
    // Neutral towards every other army until a script says otherwise: the army's base ctor (0x6fd520) makes the three
    // alliance sets empty, the CArmyImpl ctor puts only the army itself into its allies' (0x6fead8), CreateArmies
    // 0x746310 adds nothing, and GetAllianceWith 0x579430 gives 0 (Neutral) for an army in none of them. (A skirmish's
    // scripts set every pair; a campaign's save lists only some: X1CA_001's UEF and Civilians are such a pair.)
    a->alliance.assign(armies_.size(), 1);
    a->alliance[a->index - 1] = 0;  // (its own place: never asked, every reader compares the armies first)
    a->allianceSet.assign(armies_.size(), 0);
    a->unitCap = cap;
  }

  InitIntelGrids(*this, L);  // each army's recon DB (CArmyImpl ctor)
  InitThreatMaps(*this);     // and its threat map (CArmyImpl ctor 0x6feb94)
  InitBrainState(*this);     // and its no-rush timer and brain state (sim/ai_brain.cpp)

  // Brains: an instance of /lua/aibrain.lua's AIBrain bound to the engine brain.
  for (auto& a : armies_) {
    int top = lua_gettop(L);
    lua_pushcfunction(L, ScriptTraceback);
    lua_getglobal(L, "import");
    lua_pushstring(L, "/lua/aibrain.lua");
    if (lua_pcall(L, 1, 1, top + 1) != 0) {
      LogScriptError(lua_tostring(L, -1));
      lua_settop(L, top);
      return false;
    }
    lua_pushstring(L, "AIBrain");
    GetTableProtected(L, -2);
    int cls = lua_gettop(L);
    GenerateArmyStart(a.get());  // the army ctor's two draws (0x6fe842), before its OnCreateArmyBrain
    auto* brain = new AiBrain;
    brain->army = a.get();
    a->brain = brain;
    brain->personality = CreateAiPersonality(*this, L);  // the brain ctor makes it (0x57a08c) and reads its data
    owned_.emplace_back(brain->personality);
    lua_newtable(L);
    lua_pushvalue(L, cls);
    lua_setmetatable(L, -2);
    BindObject(L, -1, brain);
    owned_.emplace_back(brain);
    lua_settop(L, top);
    a->pool = CreateArmyPool(*this, L, a.get());  // CArmyImpl ctor 0x6ff179 (sim/ai_platoon.cpp)
    lua_pushnumber(L, a->index);
    PushObject(L, brain);
    lua_pushstring(L, a->name.c_str());
    lua_pushstring(L, a->nickname.c_str());
    CallGlobal("OnCreateArmyBrain", 4);  // (an error is logged and the next army's turn comes, 0x746480)
    lua_settop(L, top);
  }
  return true;
}

// CArmyImpl::GenerateArmyStart 0x6ffcb0 (sim_random.md 4.2): a provisional start from two draws.
void Sim::GenerateArmyStart(Army* a) {
  uint32_t cb = 0x2f4ccccc;
  float c;
  std::memcpy(&c, &cb, 4);
  float fx = dmath::MulU32(NextUInt32(), c) + 0.1f;  // x87 at PC_24: every op rounds to float
  float fz = dmath::MulU32(NextUInt32(), c) + 0.1f;
  uint32_t w = map_ ? static_cast<uint32_t>(map_->width()) : 0, h = map_ ? static_cast<uint32_t>(map_->height()) : 0;
  a->startX = dmath::MulU32(w, fx);
  a->startZ = dmath::MulU32(h, fz);
}

// The map's own props (trees, rocks, wrecks placed in the editor).
void Sim::CreateMapProps() {
  int missing = 0;
  int mapIndex = -1;
  for (const auto& mp : map_->props) {
    ++mapIndex;  // its place in the map file's list, counted with the ones that have no blueprint here
    const BlueprintInfo* bp = bps_.Find(mp.blueprint);
    if (!bp) {
      if (++missing <= 5) Logf(LogLevel::Debug, "moho64: map prop blueprint not found: %s", mp.blueprint.c_str());
      continue;
    }
    // CWldProps::Load 0x8918e0 (the sim's map props are made from its list, 0x7447cc): the nine floats as read are
    // the rows A (the prop's x, y, z axes), turned into a quaternion by MatrixToQuat 0x4eb3f0 (0x891b2c) and then
    // normalised (0x891b31..0x891be8: length of ((z^2 + y^2) + x^2) + w^2, fsqrt, above 1e-6 each part times
    // 1.0f / length, else zero), in the exe's operations. A generic conversion gave other last bits, and a prop box
    // tilted by them picks another SAT axis on a near tie (Skirmish 2158: tree group 804259698 against unit 0x21,
    // face axis 0 against edge axis 11: the original's edge wins, no OnCollision; ours split the group 5 beats early).
    const float* m = mp.rotation;
    const float A[3][3] = {{m[0], m[1], m[2]}, {m[3], m[4], m[5]}, {m[6], m[7], m[8]}};
    float qw, qv[3];
    {
      const float tr = (A[0][0] + A[1][1]) + A[2][2];
      if (tr > 0.0f) {
        const double r = std::sqrt(static_cast<double>(tr + 1.0f));  // 0x40eaf0 (fsqrt)
        const float rf = static_cast<float>(r);
        qw = static_cast<float>(r * 0.5);
        const float inv = 0.5f / rf;
        qv[0] = (A[1][2] - A[2][1]) * inv;
        qv[1] = (A[2][0] - A[0][2]) * inv;
        qv[2] = (A[0][1] - A[1][0]) * inv;
      } else {
        static const int next[3] = {1, 2, 0};  // 0xf61f1c
        int i = A[1][1] > A[0][0] ? 1 : 0;
        if (A[2][2] > A[i][i]) i = 2;
        const int j = next[i], k = next[j];
        const double r = std::sqrt(static_cast<double>((A[i][i] - (A[k][k] + A[j][j])) + 1.0f));
        const float rf = static_cast<float>(r);
        qv[i] = static_cast<float>(r * 0.5);
        const float inv = 0.5f / rf;
        qw = (A[j][k] - A[k][j]) * inv;
        qv[j] = (A[j][i] + A[i][j]) * inv;
        qv[k] = (A[i][k] + A[k][i]) * inv;
      }
    }
    Quat q{};
    {
      const float l2 = ((qv[2] * qv[2] + qv[1] * qv[1]) + qv[0] * qv[0]) + qw * qw;
      const float len = static_cast<float>(std::sqrt(static_cast<double>(l2)));  // 0x452fc0 (fsqrt), fst
      if (len > 9.99999997e-07f) {
        const float inv = 1.0f / len;
        q = {qv[0] * inv, qv[1] * inv, qv[2] * inv, qw * inv};
      }
    }
    if (Prop* p = CreateProp(state_->L(), *bp, mp.position, q, mp.scale)) {
      // (for PropEvents: a host has this one from the map file, as the file has it)
      p->mapIndex = mapIndex;
      p->viewSent = true;
      p->viewPos = mp.position;
      p->viewOri = q;
      p->viewScale[0] = mp.scale.x;
      p->viewScale[1] = mp.scale.y;
      p->viewScale[2] = mp.scale.z;
      p->viewScale[3] = 1;
    }
  }
  if (missing) Logf(LogLevel::Debug, "moho64: %d map props have no blueprint", missing);
}

// The collector's work at the beat's end (lgcinc.c): the classic collector's full collection on every 70th tick,
// the incremental collector's step otherwise. MOHO64_STATS: its wall time per beat (measuring only).
namespace {
struct GcTimes {
  double max600 = 0, maxAll = 0, sum = 0;
  uint64_t n = 0, over[5] = {};  // beats over 2, 5, 10, 20, 50 ms
};
GcTimes g_gcTimes;
}  // namespace

void Sim::CollectorStep() {
  MOHO_LAYER_ZONE(Sim, "Lua collector: the beat's step");
  static const bool stats = getenv("MOHO64_STATS") != nullptr;
  if (!stats) {
    lua_gpg_gcstep(state_->L(), tick_ % 70 == 0);
    return;
  }
  const double t0 = prof::NowMs();
  lua_gpg_gcstep(state_->L(), tick_ % 70 == 0);
  const double ms = prof::NowMs() - t0;
  GcTimes& g = g_gcTimes;
  g.max600 = std::max(g.max600, ms);
  g.maxAll = std::max(g.maxAll, ms);
  g.sum += ms;
  ++g.n;
  const double lim[5] = {2, 5, 10, 20, 50};
  for (int i = 0; i < 5; ++i)
    if (ms > lim[i]) ++g.over[i];
}

void Sim::KillEventWaiters(const ScriptObject* o) {
  if (threads_) threads_->KillWaitersOn(o);
}

void Sim::SignalEvent(const ScriptObject* o) {
  // (parallel order's phases: the threads that wait on it are woken in the phase's commit, in key order; the run
  // list they go to is the Lua threads' own, docs/parallel-mode.md 3.6)
  if (deferring_) return DeferAction([this, o] {
    if (threads_) threads_->Signal(o);
  });
  if (threads_) threads_->Signal(o);
}

void Sim::QueueDestroy(Entity* e) {
  if (e->destroyQueued) return;
  e->destroyQueued = true;
  NotePropTouched(e);  // (the sync point's reclaim copy)
  ++destroysQueued_;
  destroyQueue_.push_back(e);
}

// EntityDB::AddBoundedProp 0x684c30: a heap with the least mass first, then the oldest (0x686740 up, 0x6875f0 down: a parent
// that is not less than its child changes places with it, so of two equal ones the newer goes first).
void Sim::AddBoundedProp(Prop* p, int32_t mass) {
  while (boundedProps_.size() >= kMostBoundedProps) {
    Prop* least = boundedProps_.front().prop;
    DropBoundedProp(least);
    QueueDestroy(least);
  }
  boundedProps_.push_back({mass, tick(), p});
  BoundedPropUp(boundedProps_.size() - 1);
}

void Sim::BoundedPropUp(size_t i) {
  for (auto& h = boundedProps_; i > 0;) {
    const size_t parent = (i - 1) / 2;
    if (h[parent].Before(h[i])) return;
    std::swap(h[parent], h[i]);
    i = parent;
  }
}

bool Sim::DropBoundedProp(const Prop* p) {
  auto& h = boundedProps_;
  size_t i = 0;
  while (i < h.size() && h[i].prop != p) ++i;
  if (i == h.size()) return false;
  std::swap(h[i], h.back());  // 0x6867f0: the last one takes its place and goes down, never up
  h.pop_back();
  for (;;) {
    size_t least = i;
    for (size_t child : {2 * i + 1, 2 * i + 2})
      if (child < h.size() && h[child].Before(h[least])) least = child;
    if (least == i) return true;
    std::swap(h[i], h[least]);
    i = least;
  }
}

void Sim::QueueDestroyAfterBeat(Entity* e) { lateDestroy_.push_back(EntityRef(e)); }

void Sim::QueueLateDestroys() {
  MOHO_ZONE("destroy: late");
  for (uint32_t ref : lateDestroy_)
    if (Entity* e = FindEntity(ref)) QueueDestroy(e);
  lateDestroy_.clear();
}

// Entities destroyed by script: OnDestroy, then they leave the world (FA exe Entity::Destroy queues,
// Entity::OnDestroy runs the script callback later).
// The original (Sim::AdvanceBeat) drains the queue calling each entity's OnDestroy; the engine
// objects are deleted only afterwards, so an OnDestroy can still use an entity destroyed earlier in
// the same pass (a shield's OnDestroy calls Owner:SetShieldRatio after its unit's OnDestroy).
void Sim::ProcessDestroyQueue() {
  MOHO_ZONE("destroy: queue");
  lua_State* L = state_->L();
  std::vector<Entity*> done;
  for (size_t i = 0; i < destroyQueue_.size(); ++i) {  // OnDestroy may destroy more
    Entity* e = destroyQueue_[i];
    // Unit::OnDestroy 0x6a88d0, all before the script's OnDestroy (Entity::OnDestroy 0x679b80, called last): the o-grid
    // reservation is freed for a unit that occupies ground (unit+0x560, 0x6a8905); then a unit that was not killed
    // (unit+0xa1) loses its adjacency (0x6a894f; a killed one lost it in Unit::Kill) and is marked dead (SetDead and
    // the flag, 0x6a8a1b / 0x6a8a31)
    if (e->kind == Entity::Kind::Unit) {
      Unit* u = static_cast<Unit*>(e);
      if (u->occupiesGround) GroundFreeRect(*this, u);
      if (!u->dead) {
        if (events) events->UnitLost(*u, nullptr, false);  // (sim/events.h: reads only; a given unit's old body: none)
        AdjacencyLost(*this, L, u);
        CallMethod(L, u, "SetDead", 0);
        u->dead = true;
        TransportOnDestroyCarried(*this, u);  // 0x6a8a2b..0x6a8a76: its carrier lets it go (OnTransportDetach)
      }
    }
    CallMethod(L, e, "OnDestroy", 0);
    others_.erase(e->handle);
    if (e->handle < byHandle_.size()) byHandle_[e->handle] = nullptr;
    purgedHandles_.push_back(e->handle);  // (TakePurgedHandles: EffectsEndOfBeat)
    byId_.erase(e->id);
    if (e->kind != Entity::Kind::Projectile) goneIds_[e->handle] = e->id;
    ReleaseEntityIntel(*this, e);
    GridRemove(*this, e);
    if (e->kind == Entity::Kind::Projectile) {
      auto& v = projectiles;
      v.erase(std::remove(v.begin(), v.end(), static_cast<Projectile*>(e)), v.end());
    } else if (e->kind == Entity::Kind::Shield) {
      shields.erase(std::remove(shields.begin(), shields.end(), static_cast<ShieldEntity*>(e)), shields.end());
    } else if (e->kind == Entity::Kind::Beam) {
      beams.erase(std::remove(beams.begin(), beams.end(), static_cast<CollisionBeam*>(e)), beams.end());
    } else if (e->kind == Entity::Kind::Prop) {
      if (static_cast<Prop*>(e)->occupies) PropOccupancy(*this, static_cast<Prop*>(e), e->position, false);  // ~Prop 0x6fa05a
      if (collectProps) propsGone.emplace_back(e->id, static_cast<Prop*>(e)->mapIndex);
      if (static_cast<Prop*>(e)->mapIndex >= 0) mapPropsGone.emplace_back(e->id, static_cast<Prop*>(e)->mapIndex);
      if (static_cast<Prop*>(e)->snapIn) snapPropsGone.emplace_back(e->id, static_cast<Prop*>(e)->snapCell);
      if (collectPropsSeen) propsSeen.armies.erase(e->id);  // (view-side: a wreck's seen set goes with it)
      props.erase(std::remove(props.begin(), props.end(), static_cast<Prop*>(e)), props.end());
      propGridDirty_ = true;
    }
    if (e->kind == Entity::Kind::Shield || e->kind == Entity::Kind::Entity)
      scriptEntities.erase(std::remove(scriptEntities.begin(), scriptEntities.end(), e), scriptEntities.end());
    if (e->kind == Entity::Kind::Unit) {
      Unit* u = static_cast<Unit*>(e);
      if (collectUpgrades && u->upgradedToId != 0xffffffffu) upgradesGone.emplace_back(u->id, u->upgradedToId);
      ReleaseUnitCombat(*this, u);
      UnitEconomyRelease(*this, u);
      RemoveUnitFromLists(u);
    }
    // the squads' EntitySets drop a purged unit (sim/ai_platoon.cpp)
    if (e->kind == Entity::Kind::Unit) PlatoonsForgetUnit(*this, static_cast<Unit*>(e));
    done.push_back(e);
  }
  destroyQueue_.clear();
  // A destroyed unit's command queue goes with the unit object: Unit::OnDestroy 0x6a88d0 (above) leaves it alone, and
  // only ~Unit 0x6a6bf0 clears it (0x6a6c66), when EntityDb::Purge 0x684560 deletes the entity in Sim::Sync, after
  // this drain. So what the tasks' dtors destroy (an unfinished upgrade, CUnitUpgradeTask dtor 0x5f84c0) is queued
  // for the NEXT beat's drain. (A killed unit's queue was cleared before, by Unit::KillCleanup in step 12.) Seen:
  // Economy 3952, T2 mex 0x3a reclaimed while upgrading: the original's T3 0x57 is still listed after that beat and
  // gone after the next; ours took it in the same drain.
  // (EntityDb::Purge deletes them in this order; until its ~Unit has run an entity is still what weak pointers hold:
  // PurgePending)
  purging_ = &done;
  for (size_t di = 0; di < done.size(); ++di) {
    Entity* e = done[di];
    purgeAt_ = di;
    if (e->kind == Entity::Kind::Unit) {
      Unit* u = static_cast<Unit*>(e);
      ForgetUnitCommands(u);
      // ... then the attacker and its weapons (0x6a6c6b), kept for the queue's tasks (their Stop, combat.cpp EndAttack)
      ReleaseUnitWeapons(*this, u);
      // ~Unit deletes the builder (0x6a6d29..0x6a6d3f, unit+0x554) when no kill did (Unit::KillCleanup 0x6a8834): its
      // dtor 0x59f9c0 clears the rally queue (BuilderClearFactoryCommandQueue 0x59f5a0: RemoveUnit 0x6e8c20 from the
      // back), so the factory lets go of its rally orders, and one no unit holds is deleted at this Sync
      // (CCommandDb::PublishSyncData 0x6e0f50, after EntityDb::Purge). Seen: MP1, army 7's land factory 0x700013
      // (xsb0101) set three rally Moves at beats 2071-2075 (0x0700000a, 0x07000000, 0x0700000b) and was destroyed
      // without a kill at 3826; the player's interface reused the three ids at 3953, 3960 and 3964 (it reuses an id
      // only after the sync has said its order is gone), while ours still held them on the destroyed factory.
      ClearFactoryCommandQueue(u);
      // ~Unit deletes its animation actor (0x6a714c): the manipulators on it go
      EndUnitManipulators(u);
      // ~Unit deletes the navigator (unit+0x54c, 0x6a6cdb) when no kill did (Unit::KillCleanup 0x6a8804)
      EndNavigatorObject(u);
      // ~Unit's ReleaseOccupyGround 0x6a7ab0 (0x6a6de3) comes after its queue is cleared (0x6a6c66): a failed upgrade's
      // dtor re-occupies the builder's cells first (sim/build.cpp), and a builder that still counts as occupying ground
      // then frees them
      ReleaseStructure(*this, u);
      // ~Unit's army statistics (0x6a6de8): a finished unit of a blueprint with CapCost > 0 leaves "Units_Active" (its
      // blueprint's value - 1, the item - 1 as an int, 0x6a6e13), a construction leaves "Units_BeingBuilt" (its
      // blueprint's value - 1, 0x6a6e84)
      if (u->army) {
        if (!u->beingBuilt) {
          if (u->capCost > 0.0f) {
            u->army->AddBpStat("Units_Active", u->blueprint, -1.0f);
            u->army->stats["Units_Active"] -= 1.0f;
          }
        } else {
          u->army->AddBpStat("Units_BeingBuilt", u->blueprint, -1.0f);
        }
      }
    }
  }
  purging_ = nullptr;
  // ~Entity in EntityDb::Purge: every kind gives its id back, recon blips too (the player's orders name blips
  // by id, and a new unit's blip takes the lowest free serial of its army's blip pool)
  for (Entity* e : done) ReleaseId(e->id);
  for (Entity* e : done) MotorsEntityPurged(*this, e);  // ~Entity deletes the entity's motor (0x678620)
  for (Entity* e : done) DropObjectValues(L, e);  // the values scripts set on it (entities.cpp kAttrs, stats) go with it
  // ... and then the LuaObject GetPosition keeps (entity+0x258, 0x678635): the one vector table every GetPosition()
  // returned is no longer held by the engine (a script that kept it still has it)
  for (Entity* e : done) e->ReleaseScriptPosition();
  static const bool dbg = getenv("MOHO64_DEBUG_DESTROY") != nullptr;
  for (Entity* e : done) {
    if (dbg && e->kind == Entity::Kind::Unit && e->HasLuaObject()) {
      Unit* u = static_cast<Unit*>(e);
      char buf[160];
      std::snprintf(buf, sizeof buf, "%s of army %d, destroyed tick %u, dead %d, complete %.2f, built tick %u",
                    e->blueprint ? e->blueprint->id.c_str() : "?", e->army ? e->army->index : 0, tick_, e->dead ? 1 : 0,
                    e->fractionComplete, u->lastMaterializeTick);
      PushObject(L, e);
      lua_pushstring(L, "_moho64_destroyed");
      lua_pushstring(L, buf);
      lua_rawset(L, -3);
      lua_pop(L, 1);
    }
    e->UnbindLua();
  }
  // The purged shells are deleted here, as EntityDb::Purge 0x684560 deletes every purged entity at this point.
  // MOHO64_KEEP_DEAD=1 keeps every engine object allocated to the Sim's end, as it was until 2026-11-11 (the
  // owner list was only ever added to), so a long game's memory grew with every shell fired (MOHO64_DEBUG_OWNED
  // measures it). Shells are the first class: the most numerous of the dead objects in a battle, and by reading
  // nothing of the engine keeps a pointer to a purged one (it has left the shell list, the handle and id tables,
  // the grid and the intel; its Lua table has lost its object; a shell a shell threw keeps the first one's
  // launcher, not the shell). The proof is the trap, MOHO64_DEAD_TRAP=1 (sim/write_trap.h): with it a deleted
  // shell's pages are gone, and any later read is an access violation. THE DEFAULT since 2026-11-11, on these
  // proofs: the 16 replays of the gate at one thread and at 16, with the trap and without, equal to the game with
  // nothing deleted in every beat; a 60-minute AI game (four M28 on Seton's, parallel order, 16 threads) the same,
  // with the trap; the full gate with the deleting on; the renderer's and the interface's own suites with the trap.
  // The owner list keeps the empty place (8 bytes), so its order and every other object's place stay as they were.
  // ... and, at level 2 (class 3, 2026-11-11), the purged props: a purged prop has left sim.props, the handle and id
  // tables, the entity grid and the occupancy grid; the prop grid is rebuilt before its next use (propGridDirty_);
  // the fingerprint's list goes by handles; its motor's slot went in MotorsEntityPurged, with its place in the
  // motors' moved list. Its motor object is deleted by MotorsSweep.
  // ... and, at level 3 (class 4, 2026-11-11), every other purged entity that is no unit: script entities, shields,
  // collision beams, recon blips. Each has left its list above (scriptEntities, shields, beams, others_), the
  // handle and id tables, the grid and the intel sources; what attaches to an entity or targets one holds its
  // handle. A blip leaves the recon lists first (IntelBlipFreed). Units stay: shells, blips and manipulators point
  // at them.
  const bool freeProps = FreeDeadLevel() >= 2, freeOthers = FreeDeadLevel() >= 3;
  // A shell's launcher is a weak pointer in the original (projectile+0x278), empty from here on. A unit's stays: units are
  // not deleted, and GetLauncher asks for its script object. Any other launcher (a script entity that throws debris) is
  // deleted below; until 2026-12-22 its shells kept the pointer and read freed memory.
  for (Entity* e : done) {
    if (e->firedShells)
      for (Projectile* p : projectiles)
        if (p->launcher == e) p->launcher = nullptr;
    if (e->shapeHeld) heldShapes_.erase(std::remove(heldShapes_.begin(), heldShapes_.end(), e), heldShapes_.end());
  }
  if (!boundedProps_.empty())  // ~Prop 0x6fa035: at the purge, when every OnDestroy has run (while: a script may add one twice)
    for (const Entity* e : done)
      if (e->kind == Entity::Kind::Prop) while (DropBoundedProp(static_cast<const Prop*>(e))) {}
  if (FreeDead() && !done.empty()) AnimatorsDropPurged(*this);  // (an animator on a purged entity lets go)
  if (FreeDead())
    for (Entity* e : done) {
      const Entity::Kind kind = e->kind;
      if (kind == Entity::Kind::Unit) continue;
      if (kind == Entity::Kind::Prop ? !freeProps : kind != Entity::Kind::Projectile && !freeOthers) continue;
      const uint32_t slot = e->ownedSlot;
      if (slot < owned_.size() && owned_[slot].get() == e) {
        IntelBlipFreed(*this, e);
        owned_[slot].reset();
        ++(kind == Entity::Kind::Projectile ? shellsFreed : kind == Entity::Kind::Prop ? propsFreed : entitiesFreed);
      }
    }
  if (FreeDead()) {
    // The task sweep every N drains (MOHO64_SWEEP_EVERY=N, default 10; 1: every beat, as before 2026-11-18). Its frees
    // have no effect on the game: a swept task is reached by no holder and has no Lua object, and deleting it calls
    // no script, gives back no id, changes no run list and draws nothing (~BuildTask: UnbindLua with nothing bound,
    // its shared data structs, plain data). A task once unreached stays unreached (nothing reads a freed task: the
    // dead trap's proofs), so the sweep N beats later frees the same tasks, later. In 50k the every-beat sweep was
    // 66% of the destroy + sync stage (3.3 ms a beat: the walk of every unit's task tree and every task).
    // MOHO64_SWEEP_CHECK=1: on each skipped drain the mark alone is made and the tasks a sweep would free are kept;
    // the next sweep must free every one of them (else it stops, naming the task, its type and who reaches it).
    static const uint32_t every = [] {
      const char* v = getenv("MOHO64_SWEEP_EVERY");
      const int n = v ? atoi(v) : 10;
      return static_cast<uint32_t>(n >= 1 ? n : 1);
    }();
    static const bool check = getenv("MOHO64_SWEEP_CHECK") && strcmp(getenv("MOHO64_SWEEP_CHECK"), "0");
    if (++sweepSkips_ >= every) {
      sweepSkips_ = 0;
      SweepTasks();
    } else if (check && !tasks_.empty()) {
      const uint32_t sweep = MarkReachedTasks();
      for (BuildTask* t : tasks_)
        if (Freeable(t, sweep)) sweepWaiting_.push_back(t);
      std::sort(sweepWaiting_.begin(), sweepWaiting_.end());
      sweepWaiting_.erase(std::unique(sweepWaiting_.begin(), sweepWaiting_.end()), sweepWaiting_.end());
      sweepWaitingPeak = std::max(sweepWaitingPeak, sweepWaiting_.size());
    }
  }
  if (freeProps) MotorsSweep(*this);
}

int Sim::FreeDeadLevel() {
  static const int level = [] {
    const char* keep = getenv("MOHO64_KEEP_DEAD");
    if (keep && *keep && strcmp(keep, "0")) return 0;
    // (level 3 is the default since 2026-11-11, batch 152; MOHO64_FREE_DEAD=1 or 2 asks for a lower level)
    const char* more = getenv("MOHO64_FREE_DEAD");
    const int n = more ? atoi(more) : 0;
    return n >= 1 ? n : 3;
  }();
  return level;
}

void Sim::NoteOwned(ScriptObject* o) {
  if (BuildTask* t = dynamic_cast<BuildTask*>(o)) {
    t->ownedSlot = static_cast<uint32_t>(owned_.size() - 1);
    tasks_.push_back(t);
  }
}

// The second class of dead objects that is deleted during the game (FreeDead(); shells are the first,
// above): tasks. The original deletes a task when it is popped off its unit's command thread; ours let go of it
// in many places (the dispatcher, a guard's, a patrol's, a transport task's child, a build's reclaim) and kept the
// object to the Sim's end: 214,331 dead tasks after an hour of a four-AI game (2026-11-10). Instead of a call at
// every such place there is this one point, at the end of the beat's destroy drain, when no task code runs: a
// task is alive while a holder reaches it. The holders are a registered unit's Unit::task and, from a task, what
// TaskChildren gives (sub, the guard's child, the patrol's child, the transport task's child and work): every
// member of the engine that holds a task. A task that went through Own, is reached by none and has no Lua object
// (a script task's is unbound when it ends; one that still has it is left alone, so the Lua side never changes)
// is deleted. The proof is the trap, MOHO64_DEAD_TRAP=1: a deleted task's pages are gone.
uint32_t Sim::MarkReachedTasks() {
  const uint32_t sweep = ++taskSweep_;
  static thread_local simheap::Kept<std::vector<BuildTask*>> stackKept;
  std::vector<BuildTask*>& stack = stackKept.Get();
  stack.clear();
  auto reach = [&](BuildTask* t) {
    if (t && t->reachedSweep != sweep) {
      t->reachedSweep = sweep;
      stack.push_back(t);
    }
  };
  for (Unit* u : units_) reach(u->task);
  while (!stack.empty()) {
    BuildTask* t = stack.back();
    stack.pop_back();
    BuildTask* kids[8];
    const int n = TaskChildren(*t, kids);
    for (int i = 0; i < n; ++i) reach(kids[i]);
  }
  return sweep;
}
bool Sim::Freeable(const BuildTask* t, uint32_t sweep) const {
  return !(t->reachedSweep == sweep || t->HasLuaObject() || t->ownedSlot >= owned_.size() || owned_[t->ownedSlot].get() != t);
}
void Sim::SweepTasks() {
  if (tasks_.empty()) {
    sweepWaiting_.clear();
    return;
  }
  const uint32_t sweep = MarkReachedTasks();
  if (!sweepWaiting_.empty()) {  // (MOHO64_SWEEP_CHECK: every task a skipped drain's mark found freeable is freed now)
    for (BuildTask* t : sweepWaiting_) {
      if (Freeable(t, sweep)) continue;
      const char* why = t->reachedSweep == sweep ? "reached again" : t->HasLuaObject() ? "has a Lua object again" : "lost its slot";
      uint32_t holder = 0;
      if (t->reachedSweep == sweep)
        for (Unit* u : units_) {  // (who reaches it: the unit whose task tree holds it)
          std::vector<BuildTask*> st;
          if (u->task) st.push_back(u->task);
          while (!st.empty() && !holder) {
            BuildTask* x = st.back();
            st.pop_back();
            if (x == t) holder = u->id;
            BuildTask* kids[8];
            const int n = TaskChildren(*x, kids);
            for (int i = 0; i < n; ++i) st.push_back(kids[i]);
          }
          if (holder) break;
        }
      Logf(LogLevel::Error, "moho64 MOHO64_SWEEP_CHECK: a task unreached at an earlier drain is not freeable at beat %u: %s (type %d, order %s, unit %u; reached from unit 0x%x)",
           tick_, why, static_cast<int>(t->type), t->order.c_str(), t->unitId, holder);
      fprintf(stderr, "moho64 MOHO64_SWEEP_CHECK: a task unreached at an earlier drain is not freeable at beat %u: %s (type %d, order %s; reached from unit 0x%x)\n",
              tick_, why, static_cast<int>(t->type), t->order.c_str(), holder);
      abort();
    }
    ++sweepChecks;
    sweepCheckedTasks += sweepWaiting_.size();
    sweepWaiting_.clear();
  }
  size_t keep = 0;
  for (BuildTask* t : tasks_) {
    if (!Freeable(t, sweep)) {
      tasks_[keep++] = t;
      continue;
    }
    owned_[t->ownedSlot].reset();
    ++tasksFreed;
  }
  tasks_.resize(keep);
}

// MOHO64_DEBUG_OWNED=<n> (measuring only; audit of 2026-11-09, B6): every n beats and at the Sim's end, what the
// owner list holds, by class: the objects, how many of them are dead (an entity no longer registered; any other
// object: one that has lost its Lua object or never had one), and the bytes of the objects themselves where the
// class's size is known here (0 otherwise; what an object holds on the heap is never counted). A line for each
// class with a dead object or 500 objects, then the totals with the process's private memory and the Lua heap.
void Sim::ReportOwned(const char* when) const {
  struct Row {
    size_t owned = 0, dead = 0, size = 0;
  };
  std::map<std::string, Row> rows;
  size_t owned = 0, dead = 0, empty = 0, bytes = 0, deadBytes = 0;
  for (const auto& o : owned_) {
    const ScriptObject* p = o.get();
    if (!p) {
      ++empty;
      continue;
    }
    const std::type_info& ti = typeid(*p);
    Row& r = rows[ti.name()];
    if (!r.owned)
      r.size = ti == typeid(Unit) ? sizeof(Unit) : ti == typeid(Projectile) ? sizeof(Projectile) : ti == typeid(Prop) ? sizeof(Prop)
             : ti == typeid(Entity) ? sizeof(Entity) : ti == typeid(UnitWeapon) ? sizeof(UnitWeapon)
             : ti == typeid(BuildTask) ? sizeof(BuildTask) : ti == typeid(ShieldEntity) ? sizeof(ShieldEntity)
             : ti == typeid(CollisionBeam) ? sizeof(CollisionBeam) : 0;
    const Entity* e = dynamic_cast<const Entity*>(p);
    const bool isDead = e ? FindEntity(e->handle) != e : !p->HasLuaObject();
    ++r.owned;
    ++owned;
    bytes += r.size;
    if (isDead) {
      ++r.dead;
      ++dead;
      deadBytes += r.size;
    }
  }
  for (const auto& [name, r] : rows)
    if (r.dead || r.owned >= 500)
      Logf(LogLevel::Info, "moho64 owned %s, beat %u: class %s: %zu owned, %zu dead, %zu bytes each (%zu KB, dead %zu KB)",
           when, tick_, name.c_str(), r.owned, r.dead, r.size, r.owned * r.size >> 10, r.dead * r.size >> 10);
  size_t heap = 0, threshold = 0;
  lua_gpg_gcbytes(state_->L(), &heap, &threshold);
  Logf(LogLevel::Info, "moho64 owned %s, beat %u: total %zu owned, %zu dead, %zu places emptied (%llu shells freed); known "
       "object bytes %zu KB, of dead objects %zu KB; process private memory %.0f MB, lua heap %zu KB; units %zu, shells %zu, props %zu; "
       "tasks freed %llu, props freed %llu, motors freed %llu, other entities freed %llu",
       when, tick_, owned, dead, empty, static_cast<unsigned long long>(shellsFreed), bytes >> 10, deadBytes >> 10,
       prof::CommittedMB(), heap >> 10, units_.size(), projectiles.size(), props.size(),
       static_cast<unsigned long long>(tasksFreed), static_cast<unsigned long long>(propsFreed),
       static_cast<unsigned long long>(motorsFreed), static_cast<unsigned long long>(entitiesFreed));
}

// One beat: the tick counter advances, then the script threads due at that tick run.
namespace {
void InsertById(std::vector<Unit*>& v, Unit* u) {
  auto it = std::lower_bound(v.begin(), v.end(), u, [](const Unit* a, const Unit* b) { return a->id < b->id; });
  v.insert(it, u);
}
void EraseById(std::vector<Unit*>& v, Unit* u) {
  auto it = std::lower_bound(v.begin(), v.end(), u, [](const Unit* a, const Unit* b) { return a->id < b->id; });
  if (it != v.end() && *it == u) v.erase(it);
}
}  // namespace

namespace {
struct UnitGridCounts {
  std::atomic<uint64_t> entries{0}, entryMismatches{0}, lists{0}, listMismatches{0};
  ~UnitGridCounts() {
    if (Sim::kVerifyUnitGrid)
      std::fprintf(stderr, "moho64 verify unitgrid: entries %llu, mismatches %llu; lists %llu, mismatches %llu\n",
                   static_cast<unsigned long long>(entries.load()), static_cast<unsigned long long>(entryMismatches.load()),
                   static_cast<unsigned long long>(lists.load()), static_cast<unsigned long long>(listMismatches.load()));
  }
} g_unitGridCounts;
}  // namespace
void Sim::VerifyUnitGridEntry(const UnitGridEntry& e) {
  g_unitGridCounts.entries.fetch_add(1, std::memory_order_relaxed);
  if (e.army != e.u->army) g_unitGridCounts.entryMismatches.fetch_add(1, std::memory_order_relaxed);
}
void Sim::VerifyUnitGridList(bool same) {
  g_unitGridCounts.lists.fetch_add(1, std::memory_order_relaxed);
  if (!same) g_unitGridCounts.listMismatches.fetch_add(1, std::memory_order_relaxed);
}
void Sim::RebuildUnitGrid() {
  const simheap::InGame inGame(this);
  int w = map_ ? (map_->width() + 15) / 16 + 1 : 64, h = map_ ? (map_->height() + 15) / 16 + 1 : 64;
  if (w != gridW_ || h != gridH_) {
    gridW_ = w;
    gridH_ = h;
    grid_.assign(static_cast<size_t>(w) * h, {});
  } else {
    for (auto& c : grid_) c.clear();
  }
  auto cellOf = [this](const Unit* u) {
    int cx = std::clamp(static_cast<int>(u->position.x) >> 4, 0, gridW_ - 1);
    int cz = std::clamp(static_cast<int>(u->position.z) >> 4, 0, gridH_ - 1);
    return static_cast<uint32_t>(cz) * static_cast<uint32_t>(gridW_) + static_cast<uint32_t>(cx);
  };
  // (2026-11-20: with the worker pool, each unit's cell and army are read on the pool into gridCellOf_ / gridArmyOf_
  // by its place in units_, and the lists are filled from them on this thread in units_ order: the same entries in the
  // same order as the one loop's, which read every unit here (50k: 1.5 ms a beat, the navigators' first EnsureUnitGrid
  // every beat). A turn reads its own unit only and writes its own two slots. Not from inside a pool task (a lazy
  // rebuild there) and not for a few units: the one loop. MOHO64_UNITGRID_CHECK=1 makes the one loop's grid beside
  // and compares every cell.)
  static const bool parGrid = !(getenv("MOHO64_PAR_UNITGRID") && !strcmp(getenv("MOHO64_PAR_UNITGRID"), "0"));
  const size_t n = units_.size();
  if (parGrid && n >= 4096 && (workers_->Threads() > 1 || workers_->Check().mode != ParCheck::kOff) &&
      !InParallelTask()) {
    gridCellOf_.resize(n);
    gridArmyOf_.resize(n);
    workers_->ParallelFor("unit grid", n, 1024, [&](size_t b, size_t e, int) {
      for (size_t i = b; i < e; ++i) {
        const Unit* u = units_[i];
        gridCellOf_[i] = u->destroyQueued ? ~0u : cellOf(u);
        gridArmyOf_[i] = u->army;
      }
    });
    for (size_t i = 0; i < n; ++i)
      if (gridCellOf_[i] != ~0u) grid_[gridCellOf_[i]].push_back(UnitGridEntry{units_[i], gridArmyOf_[i], 0});
  } else {
    for (Unit* u : units_) {
      if (u->destroyQueued) continue;
      grid_[cellOf(u)].push_back(UnitGridEntry{u, u->army, 0});
    }
  }
  for (auto& c : grid_)  // each entry's run of one army (UnitGridEntry::runEnd)
    for (size_t i = c.size(); i-- > 0;)
      c[i].runEnd = i + 1 < c.size() && c[i + 1].army == c[i].army ? c[i + 1].runEnd : static_cast<uint32_t>(i + 1);
  gridDirty_ = false;
  static const bool check = getenv("MOHO64_UNITGRID_CHECK") && strcmp(getenv("MOHO64_UNITGRID_CHECK"), "0");
  if (check) {  // (the one loop's grid, made beside, cell by cell, entry by entry)
    std::vector<std::vector<UnitGridEntry>> ref(grid_.size());
    for (Unit* u : units_) {
      if (u->destroyQueued) continue;
      int cx = std::clamp(static_cast<int>(u->position.x) >> 4, 0, gridW_ - 1);
      int cz = std::clamp(static_cast<int>(u->position.z) >> 4, 0, gridH_ - 1);
      ref[static_cast<size_t>(cz) * gridW_ + cx].push_back(UnitGridEntry{u, u->army, 0});
    }
    for (auto& c : ref)
      for (size_t i = c.size(); i-- > 0;)
        c[i].runEnd = i + 1 < c.size() && c[i + 1].army == c[i].army ? c[i + 1].runEnd : static_cast<uint32_t>(i + 1);
    for (size_t k = 0; k < grid_.size(); ++k) {
      bool same = ref[k].size() == grid_[k].size();
      for (size_t i = 0; same && i < ref[k].size(); ++i)
        same = ref[k][i].u == grid_[k][i].u && ref[k][i].army == grid_[k][i].army &&
               ref[k][i].runEnd == grid_[k][i].runEnd;
      if (!same) {
        Logf(LogLevel::Error, "moho64 MOHO64_UNITGRID_CHECK: cell %zu differs from the one loop's at beat %u "
             "(%zu / %zu)",
             k, tick_, grid_[k].size(), ref[k].size());
        fprintf(stderr, "moho64 MOHO64_UNITGRID_CHECK: cell %zu differs from the one loop's at beat %u\n", k, tick_);
        abort();
      }
    }
    ++unitGridChecks;
  }
}
namespace combat {
int Relation(const Army* a, const Army* b);  // (combat.cpp)
}
int Sim::ArmyRelation(const Army* a, const Army* b) { return combat::Relation(a, b); }

// MOHO64_CMDORDER_CHECK=1 (a test switch; reads only): every order CommandOrder keeps and every list
// CommandLinkedSince gives is compared with the full sort / the scan of every unit they replace; a difference stops
// the program with the beat and the place.
static bool CmdOrderCheck() {
  static const bool on = getenv("MOHO64_CMDORDER_CHECK") && strcmp(getenv("MOHO64_CMDORDER_CHECK"), "0");
  return on;
}
bool Sim::UnitListed(const Unit* u) const {
  auto it = std::lower_bound(units_.begin(), units_.end(), u, [](const Unit* a, const Unit* b) { return a->id < b->id; });
  return it != units_.end() && *it == u;
}
// The units ordered by cmdSeq (ascending; each cmdSeq is given once, so the order is the one order of the keys). It
// is no longer sorted afresh whenever a unit was re-linked (in 50k, 0.6 of the beats, ~2.8 ms a sort of 50,000
// units by a key read from each unit): every cmdSeq given since the order was made is above every cmdSeq it holds
// (cmdSeqNext_ only grows), so the new order is the old one without the units that changed (re-linked: the place of
// their old cmdSeq, found by binary search in cmdOrderSeq_; taken off the lists), followed by the units given a new
// cmdSeq that are still in units_, in cmdSeq order. The same vector as the sort's, bit for bit
// (MOHO64_CMDORDER_CHECK compares them).
const std::vector<Unit*>& Sim::CommandOrder() {
  if (cmdOrderDirty_) {
    const size_t n = cmdOrder_.size();
    if (!cmdOrderKept_ || cmdChanges_.size() > n / 2) {
      cmdOrder_ = units_;
      std::sort(cmdOrder_.begin(), cmdOrder_.end(), [](const Unit* a, const Unit* b) { return a->cmdSeq < b->cmdSeq; });
      cmdOrderSeq_.resize(cmdOrder_.size());
      for (size_t i = 0; i < cmdOrder_.size(); ++i) cmdOrderSeq_[i] = cmdOrder_[i]->cmdSeq;
    } else {
      for (const CmdChange& c : cmdChanges_) {
        if (!c.oldSeq) continue;
        auto it = std::lower_bound(cmdOrderSeq_.begin(), cmdOrderSeq_.end(), c.oldSeq);
        if (it != cmdOrderSeq_.end() && *it == c.oldSeq) {
          const size_t i = static_cast<size_t>(it - cmdOrderSeq_.begin());
          if (cmdOrder_[i] == c.u) cmdOrder_[i] = nullptr;
        }
      }
      size_t k = 0;
      for (size_t i = 0; i < n; ++i)
        if (cmdOrder_[i]) {
          cmdOrder_[k] = cmdOrder_[i];
          cmdOrderSeq_[k] = cmdOrderSeq_[i];
          ++k;
        }
      cmdOrder_.resize(k);
      cmdOrderSeq_.resize(k);
      std::vector<Unit*> add;
      add.reserve(cmdChanges_.size());
      for (const CmdChange& c : cmdChanges_)
        if (!c.removed) add.push_back(c.u);
      std::sort(add.begin(), add.end(), [](const Unit* a, const Unit* b) { return a->cmdSeq < b->cmdSeq; });
      add.erase(std::unique(add.begin(), add.end()), add.end());
      for (Unit* u : add)
        if (UnitListed(u)) {
          cmdOrder_.push_back(u);
          cmdOrderSeq_.push_back(u->cmdSeq);
        }
    }
    cmdChanges_.clear();
    cmdOrderKept_ = true;
    cmdOrderDirty_ = false;
    if (CmdOrderCheck()) {
      std::vector<Unit*> ref = units_;
      std::sort(ref.begin(), ref.end(), [](const Unit* a, const Unit* b) { return a->cmdSeq < b->cmdSeq; });
      if (ref != cmdOrder_) {
        size_t i = 0;
        while (i < ref.size() && i < cmdOrder_.size() && ref[i] == cmdOrder_[i]) ++i;
        Logf(LogLevel::Error, "moho64 MOHO64_CMDORDER_CHECK: the kept command order differs from the sort at beat %u, place %zu (%zu / %zu units)",
             tick_, i, cmdOrder_.size(), ref.size());
        fprintf(stderr, "moho64 MOHO64_CMDORDER_CHECK: the kept command order differs from the sort at beat %u, place %zu\n", tick_, i);
        abort();
      }
      ++cmdOrderChecks;
    }
  }
  return cmdOrder_;
}
void Sim::CommandLinkedSince(size_t mark, uint64_t hi, std::vector<Unit*>* out) {
  out->clear();
  for (size_t i = mark; i < cmdLinked_.size(); ++i) out->push_back(cmdLinked_[i]);
  std::sort(out->begin(), out->end(), [](const Unit* a, const Unit* b) { return a->cmdSeq < b->cmdSeq; });
  out->erase(std::unique(out->begin(), out->end()), out->end());
  out->erase(std::remove_if(out->begin(), out->end(), [this](const Unit* u) { return !UnitListed(u); }), out->end());
  if (CmdOrderCheck()) {
    std::vector<Unit*> ref;
    for (Unit* u : units_)
      if (u->cmdSeq > hi) ref.push_back(u);
    std::sort(ref.begin(), ref.end(), [](const Unit* x, const Unit* y) { return x->cmdSeq < y->cmdSeq; });
    if (ref != *out) {
      Logf(LogLevel::Error, "moho64 MOHO64_CMDORDER_CHECK: the re-linked threads differ from the scan at beat %u (%zu / %zu)",
           tick_, out->size(), ref.size());
      fprintf(stderr, "moho64 MOHO64_CMDORDER_CHECK: the re-linked threads differ from the scan at beat %u\n", tick_);
      abort();
    }
    ++cmdOrderChecks;
  }
}
namespace {
bool OrderKeepCheck() {
  static const bool on = getenv("MOHO64_ORDERKEEP_CHECK") && strcmp(getenv("MOHO64_ORDERKEEP_CHECK"), "0");
  return on;
}
// The motion, army-stage and dirty orders (2026-11-21). Each was made by copying units_ and sorting it whenever a unit
// was made, taken off the lists or given a new key (in a real game nearly every beat: in the four-AI game B1 late,
// the motion and army sorts were 0.4 % of a 16-thread beat's samples; the dirty order's, which the original's order
// sorts after any health change, 1.4 % of a pro 6v6's beat in that order). Each key is unique and drawn from one
// counter that only grows (motSeq and entSeq from entSeqNext_, dirtySeq from dirtySeqNext_: AddUnitToLists, the pass's
// end's re-key, MarkDirty), and the army order's other part (the army in the id's top bits) is set once, at the
// unit's making. So every key given since the order was last made is above every key it holds (`high`, the counter
// then), and the sorted order is the old one without the units taken off the lists or given a new key, merged with
// the units of units_ whose key is above `high`, sorted: keys unique, one sorted order of them, the same vector as the
// sort's (MOHO64_ORDERKEEP_CHECK compares them). A unit taken off the lists is not read (it may be freed by then): it
// is found in the list of those taken off since (RemoveUnitFromLists), by its pointer, before its key is read.
template <class Key, class Less>
void KeepOrder(std::vector<Unit*>& order, Sim::KeptOrder& k, const std::vector<Unit*>& units, uint64_t counter,
               Key key, Less less, uint64_t* sorts) {
  if (!k.kept || k.removed.size() > order.size() / 2) {
    order = units;
    std::sort(order.begin(), order.end(), less);
    ++*sorts;
  } else {
    std::sort(k.removed.begin(), k.removed.end());
    size_t n = 0;
    for (size_t i = 0; i < order.size(); ++i) {
      Unit* u = order[i];
      if (std::binary_search(k.removed.begin(), k.removed.end(), u)) continue;  // (off the lists: not read)
      if (key(u) != k.keys[i]) continue;  // (a new key since: it comes back with the units above `high`)
      order[n++] = u;
    }
    order.resize(n);
    static thread_local simheap::Kept<std::vector<Unit*>> freshKept;
    std::vector<Unit*>& fresh = freshKept.Get();
    static thread_local simheap::Kept<std::vector<Unit*>> mergedKept;
    std::vector<Unit*>& merged = mergedKept.Get();
    fresh.clear();
    for (Unit* u : units)
      if (key(u) > k.high) fresh.push_back(u);
    std::sort(fresh.begin(), fresh.end(), less);
    merged.resize(order.size() + fresh.size());
    std::merge(order.begin(), order.end(), fresh.begin(), fresh.end(), merged.begin(), less);
    order.swap(merged);
  }
  k.keys.resize(order.size());
  for (size_t i = 0; i < order.size(); ++i) k.keys[i] = key(order[i]);
  k.removed.clear();
  k.high = counter;
  k.kept = true;
}
}  // namespace
void Sim::CheckKeptOrder(const char* what, const std::vector<Unit*>& order, bool (*less)(const Unit*, const Unit*)) {
  std::vector<Unit*> ref = units_;
  std::sort(ref.begin(), ref.end(), less);
  if (ref != order) {
    size_t i = 0;
    while (i < ref.size() && i < order.size() && ref[i] == order[i]) ++i;
    Logf(LogLevel::Error, "moho64 MOHO64_ORDERKEEP_CHECK: the kept %s order differs from the sort at beat %u, place %zu (%zu / %zu units)",
         what, tick_, i, order.size(), ref.size());
    fprintf(stderr, "moho64 MOHO64_ORDERKEEP_CHECK: the kept %s order differs from the sort at beat %u, place %zu\n", what, tick_, i);
    abort();
  }
  ++orderKeepChecks;
}
const std::vector<Unit*>& Sim::MotionOrder() {
  if (motionOrderDirty_) {
    auto less = [](const Unit* a, const Unit* b) { return a->motSeq < b->motSeq; };
    KeepOrder(motionOrder_, motionKept_, units_, entSeqNext_, [](const Unit* u) { return u->motSeq; }, less, &orderKeepSorts);
    motionOrderDirty_ = false;
    if (OrderKeepCheck()) CheckKeptOrder("motion", motionOrder_, less);
  }
  return motionOrder_;
}
const std::vector<Unit*>& Sim::DirtyOrder() {
  if (dirtyOrderDirty_) {
    MOHO_ZONE("advancecoords: dirty order sort");
    auto less = [](const Unit* a, const Unit* b) { return a->dirtySeq < b->dirtySeq; };
    KeepOrder(dirtyOrder_, dirtyKept_, units_, dirtySeqNext_, [](const Unit* u) { return u->dirtySeq; }, less, &orderKeepSorts);
    dirtyOrderDirty_ = false;
    if (OrderKeepCheck()) CheckKeptOrder("dirty", dirtyOrder_, less);
  }
  return dirtyOrder_;
}
void Sim::MarkDirty(Unit* u) {
  u->dirtySeq = ++dirtySeqNext_;
  dirtyOrderDirty_ = true;
}
void Sim::LinkThird(Entity* e, bool always) {
  if (order == SimOrder::kParallel || !e || e->kind == Entity::Kind::Unit) return;
  // (a shell, +0x1b8 set by Projectile::Projectile 0x69b50e, stays linked from its making on)
  if (!always && e->thirdLinkSeq && (e->kind == Entity::Kind::Projectile || e->thirdLinkTick == tick_)) return;
  e->thirdLinkSeq = ++thirdSeqNext_;
  e->thirdLinkTick = tick_;
}
const std::vector<Unit*>& Sim::ArmyStageOrder() {
  if (armyOrderDirty_) {
    // (an entity id holds its army above bit 20, so id order already goes army by army; kept as MotionOrder is: the
    // key that changes is entSeq, given once; a unit's id is set at its making)
    auto less = [](const Unit* a, const Unit* b) {
      const uint32_t aa = a->id >> 20, ab = b->id >> 20;
      return aa != ab ? aa < ab : a->entSeq < b->entSeq;
    };
    KeepOrder(armyOrder_, armyKept_, units_, entSeqNext_, [](const Unit* u) { return u->entSeq; }, less, &orderKeepSorts);
    armyOrderDirty_ = false;
    if (OrderKeepCheck()) CheckKeptOrder("army", armyOrder_, less);
  }
  return armyOrder_;
}
void Sim::ResumeCommandThread(Unit* u) {
  u->formMoveAsleep = false;  // (a resumed thread is no longer suspended in a form-and-move task)
  if (u == resumeHeld) return;  // (re-linked already by its queue's clear event: see resumeHeld)
  cmdChanges_.push_back({u->cmdSeq, u, false});
  u->cmdSeq = ++cmdSeqNext_;
  cmdLinked_.push_back(u);
  cmdOrderDirty_ = true;
  // MOHO64_DEBUG_RESUME=<unit id> (or -2: every unit): a command thread re-linked at the end, and who did it
  static const long dbg = getenv("MOHO64_DEBUG_RESUME") ? atol(getenv("MOHO64_DEBUG_RESUME")) : -1;
  if (dbg == -2 || dbg == static_cast<long>(u->id)) {
    void* fr[6];
    const int n = CaptureFrames(fr, 6);
    std::string s;
    for (int i = 1; i < n; ++i) {
      char b[32];
      snprintf(b, sizeof b, " %llx", static_cast<unsigned long long>(ImageOffset(fr[i])));
      s += b;
    }
    Logf(LogLevel::Info, "resume %u unit %u seq %llu from%s", tick_, u->id, static_cast<unsigned long long>(u->cmdSeq),
         s.c_str());
  }
}
void Sim::AddUnitToLists(Unit* u) {
  ++unitsCreated;
  if (keepSnapshots) snapUnitsMade.push_back(u->handle);  // (the sync point's placement copy, sim/sim_snapshot.h)
  gridDirty_ = true;
  u->cmdSeq = ++cmdSeqNext_;
  cmdChanges_.push_back({0, u, false});
  cmdLinked_.push_back(u);
  cmdOrderDirty_ = true;
  u->entSeq = ++entSeqNext_;
  u->motSeq = u->entSeq;
  motionOrderDirty_ = true;
  armyOrderDirty_ = true;
  u->dirtySeq = ++dirtySeqNext_;
  dirtyOrderDirty_ = true;
  InsertById(units_, u);
  u->inUnitLists = true;
  if (u->parentId && !u->inAttached) AttachedAdd(u);
  if (u->army) InsertById(u->army->units, u);
  if (entityPassOpen_) madeInEntityPass_.push_back(u);
  if (order == SimOrder::kParallel) combatPending_.push_back(u);  // (the next combat data prefill)
  combatPendingW_.push_back(u);  // (the next weapons stage's walk: combat.cpp WeaponsTickParallel)
}
// The listed units that hang on something (AttachedUnits, 2026-11-21): a unit is in attached_ exactly while it is
// in units_ and its parentId is not 0. The three places that change either (AddUnitToLists, RemoveUnitFromLists,
// SetParentId) keep it so; the order inside is not used (LoadedUnits sorts what it takes by id, units_'s order). A
// removal finds the unit in the list (a few hundred at most) and writes no other unit: SetParentId runs in the entity
// pass's A2 (AttachParentGone), under the write trap.
void Sim::AttachedAdd(Unit* u) {
  u->inAttached = true;
  attached_.push_back(u);
}
void Sim::AttachedErase(Unit* u) {
  attached_.erase(std::find(attached_.begin(), attached_.end(), u));
  u->inAttached = false;
}
void Sim::SetParentId(Unit* u, uint32_t ref) {
  const uint32_t old = u->parentId.v_;
  u->parentId.v_ = ref;
  if (!u->inUnitLists || !old == !ref) return;
  if (ref) AttachedAdd(u);
  else AttachedErase(u);
}
void Sim::RemoveUnitFromLists(Unit* u) {
  if (order == SimOrder::kParallel && !combatPending_.empty()) {
    auto it = std::find(combatPending_.begin(), combatPending_.end(), u);
    if (it != combatPending_.end()) combatPending_.erase(it);
  }
  if (!combatPendingW_.empty()) {
    auto it = std::find(combatPendingW_.begin(), combatPendingW_.end(), u);
    if (it != combatPendingW_.end()) combatPendingW_.erase(it);
  }
  gridDirty_ = true;
  dirtyOrderDirty_ = true;
  cmdChanges_.push_back({u->cmdSeq, u, true});
  cmdOrderDirty_ = true;
  motionOrderDirty_ = true;
  armyOrderDirty_ = true;
  // (the kept orders drop it at their next making without reading it; a list longer than the units makes the next one
  // sort afresh instead, so that an order rarely asked for holds no long list)
  for (KeptOrder* k : {&motionKept_, &armyKept_, &dirtyKept_}) {
    if (!k->kept) continue;
    if (k->removed.size() > units_.size()) {
      k->kept = false;
      k->removed.clear();
    } else {
      k->removed.push_back(u);
    }
  }
  EraseById(units_, u);
  u->inUnitLists = false;
  if (u->inAttached) AttachedErase(u);
  if (u->army) EraseById(u->army->units, u);
}

// MOHO64_PROFILE=1: time spent per phase of the tick, logged every 1000 ticks (ms per tick, and the outermost Lua time
// inside each phase, core/profile.h), and a summary on stderr when the sim goes: the distribution of the tick's time
// (mean, p50, p95, p99), ticks per second, the Lua share per phase and per source, the peak working set. Measuring
// only: reads the clock and nothing of the simulation. (Sim::phaseTimer; multicore step 1: it was process-wide,
// g_prof, and summed every sim of the process.)
struct PhaseTimer {
  enum Phase {
    kEconomy, kNavigators, kSteering, kWeapons, kCommands, kThreads, kEntityPass, kAnim, kProjectiles, kRecon,
    kFormations, kKillCleanup, kAdvanceCoords, kDestroySync, kN
  };
  const char* names[kN] = {"economy",     "navigators+paths", "steering", "weapons",      "commands",
                           "threads",     "entitypass",       "anim",     "projectiles", "recon",
                           "formations",  "killcleanup",      "advancecoords", "destroy+sync"};
  double total[kN] = {}, lua[kN] = {};        // since the last report
  double beatMs[kN] = {}, beatLua[kN] = {};  // this beat's (MOHO64_PROFILE_HITCH)
  double lastBeatMs[kN] = {};                // the beat before's, kept for the host (Sim::LastBeatStages)
  bool light = false;  // without MOHO64_PROFILE: only the stages' clock times of each beat, for the events' long_beat
                       // (set per beat while a GameEvents list is attached: fourteen clock reads a beat, no Lua timer)
  double runTotal[kN] = {}, runLua[kN] = {};  // the whole run
  double luaBetween = 0;                      // Lua between the ticks (the command stream, the host)
  std::vector<float> tickMs;
  std::chrono::steady_clock::time_point t, tickStart;
  bool on = getenv("MOHO64_PROFILE") != nullptr;
  std::shared_ptr<ParallelStats> parallel;  // the sim's worker pool's parallel view (core/workers.h)
  void Start() {
    if (!on) {
      if (light) t = tickStart = std::chrono::steady_clock::now();
      return;
    }
    if (tickMs.empty()) prof::ResetLuaTotals();  // (before the first tick: the start-up's Lua, not counted)
    luaBetween += prof::TakeLuaMs();
    t = tickStart = std::chrono::steady_clock::now();
  }
  void Lap(int i) {
    if (!on) {
      if (light) {
        const auto n = std::chrono::steady_clock::now();
        beatMs[i] += std::chrono::duration<double, std::milli>(n - t).count();
        t = n;
      }
      return;
    }
    auto n = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(n - t).count(), l = prof::TakeLuaMs();
    total[i] += ms;
    runTotal[i] += ms;
    beatMs[i] += ms;
    beatLua[i] += l;
    lua[i] += l;
    runLua[i] += l;
    t = n;
  }
  void EndTick(uint32_t tick) {
    if (!on) {
      if (light)
        for (int i = 0; i < kN; ++i) lastBeatMs[i] = beatMs[i], beatMs[i] = 0;
      return;
    }
    const float ms = std::chrono::duration<float, std::milli>(t - tickStart).count();
    tickMs.push_back(ms);
    if (tickMs.size() % 3000 == 0) prof::DumpLuaTotals();  // (MOHO64_PROFILE_LUATOTAL only)
    if (prof::Hitch()) {  // MOHO64_PROFILE_HITCH: the beat's breakdown when it took long enough (core/profile.h)
      bool hitch = false;
      const std::string rest = prof::TakeBeatReport(tick, ms, &hitch);
      if (hitch) {
        std::string s;
        char buf[96];
        for (int i = 0; i < kN; ++i)
          if (beatMs[i] >= 0.3) {
            std::snprintf(buf, sizeof buf, " %s %.2f (lua %.2f)", names[i], beatMs[i], beatLua[i]);
            s += buf;
          }
        Logf(LogLevel::Info, "profile hitch tick %u: %.2f ms; phases:%s\n%s%s", tick, ms, s.c_str(), rest.c_str(),
             parallel ? parallel->BeatLines(tick, ms).c_str() : "");
      }
    }
    if (parallel) parallel->EndBeat();  // (the beat's parallel stages: listed by the hitch report above, now cleared)
    for (int i = 0; i < kN; ++i) lastBeatMs[i] = beatMs[i], beatMs[i] = beatLua[i] = 0;
  }
  void Report(uint32_t tick) {
    if (!on || tick % 1000 != 0) return;
    std::string s, sl;
    char buf[64];
    for (int i = 0; i < kN; ++i) {
      std::snprintf(buf, sizeof buf, " %s %.2f", names[i], total[i] / 1000.0);
      s += buf;
      std::snprintf(buf, sizeof buf, " %s %.2f", names[i], lua[i] / 1000.0);
      sl += buf;
      total[i] = lua[i] = 0;
    }
    Logf(LogLevel::Info, "moho64 profile tick %u (ms/tick):%s", tick, s.c_str());
    Logf(LogLevel::Info, "moho64 profile tick %u lua (ms/tick):%s", tick, sl.c_str());
  }
  ~PhaseTimer() {
    if (!on || tickMs.empty()) return;
    std::vector<float> v = tickMs;
    std::sort(v.begin(), v.end());
    double sum = 0, luaSum = 0;
    for (float x : v) sum += x;
    for (int i = 0; i < kN; ++i) luaSum += runLua[i];
    auto pct = [&](double p) { return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))]; };
    fprintf(stderr, "profile: %zu ticks, tick time %.1f s: mean %.3f ms, p50 %.3f, p95 %.3f, p99 %.3f, max %.3f; %.1f ticks/s "
                    "(%.1f x game speed); Lua %.1f s = %.1f%% of the tick time (and %.2f s between ticks); peak working set %.0f MB\n",
            v.size(), sum / 1000.0, sum / static_cast<double>(v.size()), pct(0.50), pct(0.95), pct(0.99), v.back(),
            1000.0 * static_cast<double>(v.size()) / sum, 100.0 * static_cast<double>(v.size()) / sum, luaSum / 1000.0,
            100.0 * luaSum / sum, luaBetween / 1000.0, prof::PeakWorkingSetMB());
    for (int i = 0; i < kN; ++i)
      fprintf(stderr, "profile: phase %-16s %8.2f s (%5.1f%%), Lua %8.2f s (%5.1f%% of the phase)\n", names[i],
              runTotal[i] / 1000.0, 100.0 * runTotal[i] / sum, runLua[i] / 1000.0,
              runTotal[i] > 0 ? 100.0 * runLua[i] / runTotal[i] : 0.0);
    for (int s = 0; s < prof::kSources; ++s)
      fprintf(stderr, "profile: Lua source %-16s %8.2f s\n", prof::SourceName(s), prof::LuaMsTotal(s) / 1000.0);
    prof::DumpLuaTotals();
    if (parallel) fputs(parallel->Summary(sum).c_str(), stderr);  // (the parallel stages, core/workers.h; empty when none ran)
  }
};

// MOHO64_PROFILE: one order's latency (Sim::ProfileTrackOrder; Sim::orderLatency, multicore step 1: it was
// process-wide, g_latency): for each unit, the first beat its navigator has a path
// (its search delivered, or a formation slot to follow) and the first beat it moved,
// counted from the first beat after the order, with the wall time since the order (the beats' own compute: headless
// runs as fast as it can; a game adds its 100 ms a beat).
struct OrderLatency {
  struct One {
    uint32_t id = 0;
    int pathBeat = -1, moveBeat = -1;
    double pathMs = 0, moveMs = 0;
  };
  std::vector<One> units;
  std::string what;
  uint32_t fromTick = 0;
  double t0 = 0;
  bool active = false;

  void Start(uint32_t tick, const std::vector<uint32_t>& ids, const std::string& w) {
    units.clear();
    for (uint32_t id : ids) units.push_back(One{id});
    what = w;
    fromTick = tick + 1;
    t0 = prof::NowMs();
    active = !units.empty();
  }
  static std::string Spread(std::vector<int> v) {
    if (v.empty()) return "-";
    std::sort(v.begin(), v.end());
    auto at = [&](double p) { return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))]; };
    char b[64];
    std::snprintf(b, sizeof b, "%d / %d / %d", at(0.5), at(0.95), v.back());
    return b;
  }
  void Beat(Sim& sim) {
    if (!active) return;
    const double now = prof::NowMs();
    const int beat = static_cast<int>(sim.tick() - fromTick) + 1;  // 1: the first beat after the order
    size_t settled = 0, alive = 0;
    for (One& o : units) {
      Entity* e = sim.FindEntityById(o.id);
      const Unit* u = e && e->kind == Entity::Kind::Unit ? static_cast<const Unit*>(e) : nullptr;
      if (!u || u->dead || u->destroyQueued) {
        ++settled;  // (gone: not waited for)
        continue;
      }
      ++alive;
      const LandNav* n = u->motion.nav.get();
      // (a path: the search delivered and followed (states 4 and 5, landnav.cpp OnPath), or a formation slot to follow
      // (state 6); state 3 is a search still waiting in the army's queue)
      const bool path = n && !n->path.empty() && n->state >= 4;
      const Vec3& d = u->motion.lastMove;
      const bool moving = d.x * d.x + d.z * d.z > 1e-6f;
      if (path && o.pathBeat < 0) o.pathBeat = beat, o.pathMs = now - t0;
      if (moving && o.moveBeat < 0) o.moveBeat = beat, o.moveMs = now - t0;
      if (o.pathBeat >= 0 && o.moveBeat >= 0) ++settled;
    }
    if (settled < units.size() && beat < 600) return;
    std::vector<int> pb, mb;
    int noPath = 0, noMove = 0, lastPath = 0, lastMove = 0;
    double lastPathMs = 0, lastMoveMs = 0;
    for (const One& o : units) {
      if (o.pathBeat >= 0) pb.push_back(o.pathBeat), lastPath = std::max(lastPath, o.pathBeat), lastPathMs = std::max(lastPathMs, o.pathMs);
      else ++noPath;
      if (o.moveBeat >= 0) mb.push_back(o.moveBeat), lastMove = std::max(lastMove, o.moveBeat), lastMoveMs = std::max(lastMoveMs, o.moveMs);
      else ++noMove;
    }
    Logf(LogLevel::Info,
         "profile latency %s: %zu units (%zu alive at the end): every one with a path by beat %d (%.1f ms), every one "
         "moving by beat %d (%.1f ms); per unit, the beat of its path p50 / p95 / last %s, of its first move %s; "
         "without a path %d, never moved %d (beat 1 = the first after the order; ms = the beats' compute since the order)",
         what.c_str(), units.size(), alive, lastPath, lastPathMs, lastMove, lastMoveMs, Spread(pb).c_str(),
         Spread(mb).c_str(), noPath, noMove);
    active = false;
  }
};

// Order (Sim::AdvanceBeat 0x749f40, engine-ref beat_order.md): the tick count, then per army the
// economy, navigators and path queues and weapons; then the three task stages: command threads
// (0x958, in thread order), Lua threads (0x944), entities (0x930: unit motion with each unit's
// aim controllers and own beat, then projectiles and beams, so a shot moves in the beat it is
// fired and an impact found in beat N reaches OnImpact in beat N+1's move); then recon, killed
// units' clean-up, intel coordinates and the destroy queue. Lua at tick N sees the positions of
// beat N-1's motion; callbacks raised during motion are labelled N.
// CArmyStats::Update 0x70bea0 (army_stats.md 2.3): after the army's economy pass, from tick 11 on
void EvaluateStatTriggers(Sim& sim, Army& a) {
  std::vector<std::shared_ptr<Army::StatTrigger>> fired;
  for (auto it = a.statTriggers.begin(); it != a.statTriggers.end();) {
    const Army::StatTrigger& t = **it;
    bool ok = !t.conds.empty();
    for (const Army::StatCond& c : t.conds) {
      float v = 0;
      if (c.hasCategory) {
        v = a.SumBpStat(c.stat, c.category.data());  // SumCategory 0x70b580 (0x70bf57)
      } else {
        auto f = a.stats.find(c.stat);
        v = f != a.stats.end() ? f->second : 0.0f;
      }
      switch (c.op) {
        case 0: ok = v > c.thr; break;
        case 1: ok = v >= c.thr; break;
        case 2: ok = c.thr > v; break;
        case 3: ok = c.thr >= v; break;
        default: break;
      }
      if (!ok) break;
    }
    if (ok) {
      fired.push_back(*it);
      it = a.statTriggers.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& t : fired) {
    if (!a.brain || !a.brain->HasLuaObject()) continue;
    lua_State* L = sim.L();
    lua_pushstring(L, t->name.c_str());
    sim.CallMethod(L, a.brain, "OnStatsTrigger", 1);
  }
}

bool Sim::OkayToMessWith(const Army* a) const {
  if (!a) return cheats;
  // army+0x1c0, even with cheats (ours with the game option: a cheat, as an army the source does not command)
  if (a->outOfGame) return DefeatedArmyTakesOrders() && CheatsEnabled();
  if (commandSource != 0xff && std::find(a->sources.begin(), a->sources.end(), commandSource) != a->sources.end())
    return true;
  return CheatsEnabled();  // 0x747355 (also feeds the beat checksum in the original)
}

bool Sim::CheatsEnabled() const {
  const bool known = commandSource != 0xff && commandSource < static_cast<int>(cmdSources.size());
  if (!cheats)
    Logf(LogLevel::Warning, "%s is trying to cheat!", known ? cmdSources[commandSource].name.c_str() : "???");
  if (commandSource != 0xff && std::find(cheaters_.begin(), cheaters_.end(), commandSource) == cheaters_.end())
    cheaters_.push_back(commandSource);
  return cheats;
}

void Sim::Print(const std::string& line) {
  if (collectPrints) prints_.push_back(line);
  else Logf(LogLevel::Info, "%s", line.c_str());
}

namespace {

// The sim's console commands (the table 0x10a63dc of CSimConCommand, ctor 0x734630: name, help, `safe` flag at
// desc+8, handler vt+0). Built: the one the interface's keys send, and those a player types to try things out; the
// developers' own (paths, influence maps, statistics, test variables) are not.
struct SimConCommand {
  const char* name;
  bool safe;  // false: it needs CheatsEnabled
  void (*run)(Sim& sim, lua_State* L, const std::vector<std::string>& args, Vec3 mouse, Army* army,
              const std::vector<Unit*>& units);
};

// "BlingBling" ("Cash money yo"; Ctrl-Alt-B is the console alias "DoSimCommand BlingBling", 0xbd3900; its
// CSimConCommand is made with safe = 0, 0xbd3936): Moho::Sim::BlingBling 0x64bbe0. No army: "No focus army." Else
// the army's own storage (army vt+0x24 -> +0x50, the one CAiBrain:GiveStorage sets, 0x588599: ours brainStorage)
// grows by 10000 energy and 10000 mass (0xe4f78c), taken out of and put back into the maximum (CEconStorage::Chng
// 0x7732c0, -1 then +1: whole numbers), and then each stored amount grows by the whole new maximum (0x64ba60, the
// 64-bit sums as floats; 0x64bc79..0x64bc96). Nothing caps it here: the next share-out keeps what fits.
void SimConBlingBling(Sim& sim, lua_State*, const std::vector<std::string>&, Vec3, Army* army,
                      const std::vector<Unit*>&) {
  if (!army) {
    sim.Print("No focus army.");
    return;
  }
  ArmyEconomy& e = army->econ;
  e.ChangeStorage(-1, e.brainStorage);
  for (int i = 0; i < 2; ++i) e.brainStorage[i] += 10000.0f;
  e.ChangeStorage(1, e.brainStorage);
  for (int i = 0; i < 2; ++i) e.stored[i] += static_cast<float>(e.maxStorage[i]);
}

// "ZeroExtraStorage" 0x64bca0: BlingBling's storage taken away again (the army's own storage set to 0).
void SimConZeroExtraStorage(Sim& sim, lua_State*, const std::vector<std::string>&, Vec3, Army* army,
                            const std::vector<Unit*>&) {
  if (!army) {
    sim.Print("No focus army.");
    return;
  }
  ArmyEconomy& e = army->econ;
  e.ChangeStorage(-1, e.brainStorage);
  for (int i = 0; i < 2; ++i) e.brainStorage[i] = 0;
  e.ChangeStorage(1, e.brainStorage);
}

// "SallyShears" 0x64bb80 ("Reveal entire map."): each army's recon gets the opposite of its fog of war, so a second
// one brings the fog back.
void SimConSallyShears(Sim& sim, lua_State*, const std::vector<std::string>&, Vec3, Army*, const std::vector<Unit*>&) {
  ToggleFogOfWar(sim);
}

// A bool of the simulation's console variables ("NoDamage" 0x10b43f8, "ai_InstaBuild" 0x10b0c74): the word after it, or
// without one the other way round. INFERRED (the original's class for them was not read): the words it takes.
void SetSimConBool(Sim& sim, const std::vector<std::string>& args, bool* v) {
  if (args.size() < 2) *v = !*v;
  else *v = !(args[1] == "0" || !strcasecmp(args[1].c_str(), "false") || !strcasecmp(args[1].c_str(), "off"));
  sim.Print(args[0] + (*v ? " is on" : " is off"));
}
void SimConNoDamage(Sim& sim, lua_State*, const std::vector<std::string>& args, Vec3, Army*, const std::vector<Unit*>&) {
  SetSimConBool(sim, args, &sim.noDamage);
}
void SimConInstaBuild(Sim& sim, lua_State*, const std::vector<std::string>& args, Vec3, Army*, const std::vector<Unit*>&) {
  SetSimConBool(sim, args, &sim.instaBuild);
}

// "KillAll" 0x6b6b40 and "DestroyAll" 0x6b6dc0: every unit, or those of the armies named by index (from 0). KillAll
// gathers them first and then kills each (Kill(nil, "", 0), 0x6b6d2b..0x6b6d4a); DestroyAll queues Entity::Destroy
// 0x679af0 for each. Copied before the first dies here too: a death's script may make or take units.
std::vector<uint32_t> SimConUnits(Sim& sim, const std::vector<std::string>& args) {
  std::vector<uint32_t> out;
  auto add = [&](const Army& a) {
    for (const Unit* u : a.units) out.push_back(u->id);
  };
  const auto& armies = sim.armies();
  if (args.size() < 2) {
    for (const auto& a : armies) add(*a);
  } else {
    for (size_t i = 1; i < args.size(); ++i) {
      char* end = nullptr;
      const long k = std::strtol(args[i].c_str(), &end, 10);
      if (end == args[i].c_str() || *end) continue;  // (a word is no army: not army 0, as atoi would have it)
      if (k >= 0 && static_cast<size_t>(k) < armies.size()) add(*armies[static_cast<size_t>(k)]);
    }
  }
  return out;
}
void SimConKillAll(Sim& sim, lua_State* L, const std::vector<std::string>& args, Vec3, Army*, const std::vector<Unit*>&) {
  for (uint32_t id : SimConUnits(sim, args)) {
    Entity* e = sim.FindEntityById(id);
    if (e && e->kind == Entity::Kind::Unit && !e->dead && !e->destroyQueued) KillUnit(sim, L, static_cast<Unit*>(e), nullptr, "", 0);
  }
}
void SimConDestroyAll(Sim& sim, lua_State*, const std::vector<std::string>& args, Vec3, Army*, const std::vector<Unit*>&) {
  for (uint32_t id : SimConUnits(sim, args)) {
    Entity* e = sim.FindEntityById(id);
    if (e && !e->destroyQueued) sim.QueueDestroy(e);
  }
}

// "DamageUnit <amount>" 0x64bd20 ("Damage the selected unit (negative values heal)"): each selected unit takes that
// much of the type "Debug", from nobody (SIM_Damage 0x737e60, one target).
void SimConDamageUnit(Sim& sim, lua_State* L, const std::vector<std::string>& args, Vec3, Army*,
                      const std::vector<Unit*>& units) {
  if (args.size() < 2) {
    sim.Print("Syntax: DamageUnit <amount>");
    return;
  }
  const float amount = static_cast<float>(std::atof(args[1].c_str()));
  if (!std::isfinite(amount)) return;
  std::vector<uint32_t> ids;
  for (const Unit* u : units) ids.push_back(u->id);
  for (uint32_t id : ids) {
    Entity* e = sim.FindEntityById(id);
    if (!e || e->kind != Entity::Kind::Unit || e->dead || e->destroyQueued) continue;
    if (amount < 0) EntityAdjustHealth(L, e, nullptr, -amount);
    else DamageOne(sim, L, e, amount, "Debug");
  }
}

const SimConCommand kSimConCommands[] = {
    {"BlingBling", false, SimConBlingBling},
    {"ZeroExtraStorage", false, SimConZeroExtraStorage},
    {"SallyShears", false, SimConSallyShears},
    {"NoDamage", false, SimConNoDamage},
    {"ai_InstaBuild", false, SimConInstaBuild},
    {"KillAll", false, SimConKillAll},
    {"DestroyAll", false, SimConDestroyAll},
    {"DamageUnit", false, SimConDamageUnit},
};

// One command off the front of `text` (moho::CON_ParseCommand 0x41bff0): words split at spaces and tabs, a
// double-quoted word kept whole, ';' ends the command, '#' or "//" ends the text. Returns false when no text is
// left. (Simplified: the original's backslash-quote inside a quoted word is not built.)
bool ParseConCommand(std::string& text, std::vector<std::string>& words) {
  words.clear();
  if (text.empty()) return false;
  std::string word;
  bool quoted = false, any = false;
  size_t i = 0;
  auto flush = [&]() {
    if (any) words.push_back(word);
    word.clear();
    any = false;
  };
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (quoted) {
      if (c == '"') {
        quoted = false;
        flush();
      } else {
        word.push_back(c);
      }
      continue;
    }
    if (c == '#' || (c == '/' && i + 1 < text.size() && text[i + 1] == '/')) {
      i = text.size();
      break;
    }
    if (c == ';') {
      ++i;
      break;
    }
    if (c == ' ' || c == '\t') {
      flush();
    } else if (c == '"' && !any) {
      quoted = true;
      any = true;
    } else {
      word.push_back(c);
      any = true;
    }
  }
  flush();
  text.erase(0, i);
  return true;
}

}  // namespace

// Sim::ExecuteDebugCommand 0x749da0 -> func_TryParseSimCommand 0x734870: command after command, the first word is
// looked up (case-insensitive, FindSimConExactOrEnd 0x735300 / _stricmp); unknown: "Unknown sim command '%s'
// [invoked by %s]". A command that is not safe asks CheatsEnabled; refused, the rest of the text is dropped
// (0x734972..0x7349ce); allowed, the sim prints "%s: %s" (the source's name and the command's words) before it
// runs (0x7349cf..0x734a06).
void Sim::ExecuteDebugCommand(lua_State* L, const std::string& text, Vec3 mouse, int army,
                              const std::vector<Unit*>& units) {
  Army* a = army >= 0 && army < static_cast<int>(armies_.size()) ? armies_[army].get() : nullptr;
  const char* who = commandSource != 0xff && commandSource < static_cast<int>(cmdSources.size())
                        ? cmdSources[commandSource].name.c_str()
                        : "???";
  std::string rest = text;
  std::vector<std::string> words;
  while (ParseConCommand(rest, words)) {
    if (words.empty()) continue;
    const SimConCommand* cmd = nullptr;
    for (const SimConCommand& c : kSimConCommands)
      if (!strcasecmp(c.name, words[0].c_str())) cmd = &c;
    if (!cmd) {
      Print("Unknown sim command '" + words[0] + "' [invoked by " + who + "]");
      continue;
    }
    if (!cmd->safe) {
      if (!CheatsEnabled()) return;
      std::string line;
      for (const std::string& w : words) line += (line.empty() ? "" : " ") + w;
      Print(std::string(who) + ": " + line);
    }
    cmd->run(*this, L, words, mouse, a, units);
  }
}

// The script part of Sim::Sync (0x747b11): the engine's own fields go into the scripts' global Sync (who paused
// and how many pauses that source has left, the focus army's statistics), the table is handed over as bytes, and
// the scripts' ResetSyncTable() empties it for the next beat. (Not built: the statistics' Children: only the debug
// window /lua/debug/ArmyStats.lua reads them.)
// keep: the bytes go to pendingSync_ for TakeSync (collectSync for a beat, always for the setup's Sync).
void Sim::RequestRefreshUI(Entity* e) {
  if (e->refreshUI) return;
  e->refreshUI = true;
  refreshPending_.push_back(EntityRef(e));  // (the handle FindEntity takes, not the game id)
}

void Sim::SyncStep(bool keep) {
  MOHO_ZONE("sync: step");
  // The entities' refresh-UI flag (entity.h): last beat's copy is cleared, and this beat's pending flags become this
  // beat's copy (Entity::Sync's writer 0x67a290 copies +0x9a into the sync and clears it, 0x67a10b).
  for (uint32_t id : refreshSynced_)
    if (Entity* e = FindEntity(id)) e->refreshUISynced = false;
  refreshSynced_.clear();
  for (uint32_t id : refreshPending_)
    if (Entity* e = FindEntity(id)) {
      e->refreshUI = false;
      e->refreshUISynced = true;
      refreshSynced_.push_back(id);
    }
  refreshPending_.clear();
  lua_State* L = state_->L();
  const int top = lua_gettop(L);
  lua_pushstring(L, "Sync");
  lua_rawget(L, LUA_GLOBALSINDEX);
  if (lua_istable(L, -1)) {
    const int sync = lua_gettop(L);
    const bool paused = pauseOwner >= 0 && pauseOwner < static_cast<int>(cmdSources.size());
    lua_pushstring(L, "PausedBy");
    if (paused) lua_pushnumber(L, pauseOwner + 1);
    else lua_pushnil(L);
    lua_rawset(L, sync);
    lua_pushstring(L, "TimeoutsRemaining");
    if (paused) lua_pushnumber(L, cmdSources[pauseOwner].pausesLeft);
    else lua_pushnil(L);
    lua_rawset(L, sync);
    if (focusArmy >= 0 && focusArmy < static_cast<int>(armies_.size())) {
      lua_pushstring(L, "__ArmyStats");
      lua_newtable(L);
      lua_pushstring(L, "Tick");
      lua_pushnumber(L, tick_);
      lua_rawset(L, -3);
      lua_rawset(L, sync);
    }
    // Sync.Cheaters (0x747d5c..0x747e39): the sources that met CheatsEnabled since the last Sync, 1-based, and
    // CheatsEnabled = the flag; the list is emptied. FAF's UserSync.lua prints "<names> is cheating!" (or "is trying
    // to cheat!") from it.
    if (!cheaters_.empty()) {
      lua_pushstring(L, "Cheaters");
      lua_newtable(L);
      for (size_t i = 0; i < cheaters_.size(); ++i) {
        lua_pushnumber(L, static_cast<float>(cheaters_[i] + 1));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
      }
      lua_pushstring(L, "CheatsEnabled");
      lua_pushboolean(L, cheats);
      lua_rawset(L, -3);
      lua_rawset(L, sync);
      cheaters_.clear();
    }
    if (keep) {
      pendingSync_.emplace_back();
      SerializeLua(L, sync, &pendingSync_.back());
    }
  }
  lua_settop(L, top);
  lua_pushstring(L, "ResetSyncTable");
  lua_rawget(L, LUA_GLOBALSINDEX);
  if (lua_isfunction(L, -1)) {
    lua_pushcfunction(L, ScriptTraceback);
    lua_insert(L, -2);
    if (lua_pcall(L, 0, 0, top + 1) != 0) LogScriptError(lua_tostring(L, -1) ? lua_tostring(L, -1) : "ResetSyncTable");
  }
  lua_settop(L, top);
}

// The start of Sim::Sync (0x7474b0): SimDriver::FinalizeSyncDispatchLocked (0x73dad0) has copied the driver's
// sync filter, whose first field is the pending focus (SimDriver+0xb0: SetArmyIndex 0x73b1b0, FAF's sim
// SetFocusArmy 0x128ce81), and Sim::Sync copies it into the sim's own at once (sim+0xa88, 0x7474ef). Only then,
// when the old focus differs, the scripts' global NoteFocusArmyChanged(new, old) is called (0x747504..0x747562,
// LuaFunction::Call_Int2: each 1-based, -1 stays -1), so GetFocusArmy answers the new army inside it (FAF's
// SimPing.lua and Recall.lua OnArmyChange ask it); an error there is only logged, "NoteFocusArmyChanged()
// puked:\n%s" (Warnf, 0x74757f). After it the sync packet takes the focus (+4, 0x74762c) and the script Sync
// table is handed over (0x747b11: SyncStep). (Also on a change, not built: every entity's sync data and every
// command's are sent in full, not only the changed ones (0x7478aa, CCommandDb::PublishSyncData 0x6e0f50): our
// hosts copy the whole state every beat. And each army's "seen by the focus army" flag, army+0x128, is set from
// it in CArmyImpl::OnTick 0x6ffdaa (SetCanSee 0x6fdee0): read by nothing of ours.)
void Sim::ApplyFocusArmy() {
  const int next = requestedFocus_.load();
  const int old = focusArmy;
  focusArmy = next;
  if (next == old) return;
  lua_State* L = state_->L();
  const int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_pushstring(L, "NoteFocusArmyChanged");
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_pushnumber(L, next == -1 ? -1 : next + 1);
  lua_pushnumber(L, old == -1 ? -1 : old + 1);
  if (lua_pcall(L, 2, 0, top + 1) != 0)
    Logf(LogLevel::Warning, "NoteFocusArmyChanged() puked:\n%s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
  lua_settop(L, top);
}

std::vector<std::string> Sim::TakeSync() {
  return simheap::HandOver(pendingSync_);
}

// The lines of one print(...) call (ui REQUESTS 41), as the original's sim print makes them: 0x74b570 calls
// SCR_ConcatArgsAndCall (0x4cd740) with the separator 9 and the sink 0x74b550, which hands each line to
// Sim::Printf(sim, "%s", line) (0x7462a0: STR_Va, then a push on sim+0xa18; no log). SCR_ConcatArgsAndCall: the
// arguments in order (lua_gettop 0x90c590), before each but the first the separator through the character step;
// an argument for which lua_isstring holds (a string or a number) is read with lua_tostring (0x90ca90), any other
// through the global tostring (looked up once per call, 0x4d42c0 "tostring"; LuaFunction::Call_Object_Str
// 0x4d4ba0); each character up to the text's NUL through the character step (0x4cd680, unsigned: movzx); at the
// end a line that is not empty goes to the sink. The character step (0x4cd680): '\n' gives the line to the sink,
// empty or not, and clears it (0x4cd688..0x4cd6b7); '\t' appends ((length - 1) & 7) + 1 spaces (0x4cd6c1); 0x20 and
// up is appended (0x4cd6e1); any other is formatted with 0xe09aec, which is "\t" (09 00), and appended as it is.
// Here the arguments come as tostring's texts (core_bindings.cpp's print: the text of a string or number is the
// same; it keeps the Lua calls of today's print), and the lines are built in C++ alone.
void Sim::KeepPrint(const std::vector<std::string>& args) {
  std::string line;
  auto put = [&](unsigned char c) {
    if (c == '\n') {
      prints_.push_back(line);
      line.clear();
    } else if (c == '\t') {
      line.append(((line.size() - 1) & 7) + 1, ' ');
    } else {
      line.push_back(c >= 0x20 ? static_cast<char>(c) : '\t');
    }
  };
  for (size_t i = 0; i < args.size(); ++i) {
    if (i > 0) put('\t');
    for (const char* p = args[i].c_str(); *p; ++p) put(static_cast<unsigned char>(*p));
  }
  if (!line.empty()) prints_.push_back(line);
}

std::vector<std::string> Sim::TakePrints() {
  return simheap::HandOver(prints_);
}

// The setup's own Sync, the original's "beat 0" (ui REQUESTS 33). The sim thread, CSimDriver::ThreadCreateSim
// 0x73d260, makes the sim (0x73d4a0: FAF 0x129142c -> Sim::Create 0x7433b0; simInit.lua, SetupSession, the armies,
// BeginSession with the map's OnPopulate and OnStart) and then, before its beat loop and before any command, runs
// one whole Sync: FinalizeSyncDispatchLocked at 0x73d68d (0x73dad0 -> Sim::Sync 0x7474b0). Its packet carries beat
// number 0 (+0 from sim+0x8f8, 0x74760a), the focus (+4, 0x74762c) and game tick 0 (+8 from sim+0x900, 0x747616: no
// beat has run), every army's constant data (only in this first Sync: the flag sim+0xa6c, 0x747788..0x747815) and
// variable data, the entities and commands the setup made, and the script Sync table with what the setup wrote
// (LuaObject::ToByteStream 0x747e95, then SCR_LuaDoString "ResetSyncTable()" 0x747eae); then sim+0x8f8 becomes 1
// (0x748318), the beat number beat 1 runs with, and sim+0x8dd takes sim+0x8dc. The user side runs it as its beat 0:
// CWldSession::DoInitializing 0x88c3f0 -> DoBeat 0x88c507 (the scripts' OnSync), before the game's screen is made.
// Of what this Sync does, the simulation reads back only a focus the setup's scripts changed (FAF's sim
// SetFocusArmy in simInit.lua's MergeArmyPair: NoteFocusArmyChanged runs here, before beat 1, as in the original)
// and the id quarantine's turn (EntityDb::Purge 0x747af9), which changes no id's wait: no id is released before
// the first beat, and a released id waits the same number of turns whatever the ring's start.
void Sim::SetupSync() {
  ApplyFocusArmy();
  UpdateIdPools();
  SyncStep(true);  // kept whatever collectSync says (sim.h, TakeSync)
  frozen = endGame;
  if (keepSnapshots) snapshots_->Update(*this);  // (sim/sim_snapshot.h: the sync point's copies, reads only)
}

void Sim::PausedBeat() {
  const simheap::InGame inGame(this);
  SimFpScope fp;
  MOHO_ZONE_C("paused beat", 0x4b6ea8);
  // AdvanceBeat steps 15-19 run on paused beats too (beat_order.md 1), then Sim::Sync (EntityDB purge)
  if (rec_) RecorderBeat();
  ProcessDestroyQueue();
  EffectsEndOfBeat(*this);  // steps 16-17: the destroyed effects and the expired decals are deleted
  // AdvanceBeat step 19 (0x74a5cc..0x74a5f2), the beat's last work, before Sim::Sync: on every game tick that is a
  // multiple of 70, lua_setgcthreshold(L, 0) (0x90d670), so a full collection (luaC_collectgarbage 0x915d90) unless
  // the GC lock G+0x28 is held (only debug commands and save loading take it). It runs on paused beats too, whose tick
  // does not move. Nearly all of the original's collections are these (FINDINGS 2026-10-08: the threshold is twice
  // the heap afterwards, and 70 ticks never double it). The incremental collector (lgcinc.c) steps here instead.
  CollectorStep();
  QueueLateDestroys();
  ApplyFocusArmy();  // Sim::Sync's start
  UpdateIdPools();
  SyncStep(collectSync);
  frozen = endGame;  // Sync copies sim+0x8dc to sim+0x8dd
  if (collectPropsSeen) PropsSeenBeat();  // (view-side, reads only: the wrecks' seen sets, sim/sim_view.h PropsSeen)
  if (keepSnapshots) snapshots_->Update(*this);  // (sim/sim_snapshot.h: the sync point's copies, reads only)
}

// MOHO64_CRASH_TEST_AT=<beat>: the crash report's own test (core/crash.h): from that beat the first Lua function
// the sim's state calls with at least two Lua frames under it faults on purpose (a call hook), so the report shows a
// stage, an entity, its callback and Lua frames with their lines. Nothing else reads it.
static void CrashTestHook(lua_State* L, lua_Debug*) {
  lua_Debug below;
  if (!lua_getstack(L, 2, &below)) return;
  volatile uintptr_t nowhere = 16;
  *reinterpret_cast<volatile int*>(nowhere) = 1;
}

std::mt19937* Sim::ThinkRandom(lua_State* L) {
  ThinkSpace* t = ThinkSpace::Of(L);
  return t ? &t->rng : nullptr;
}

void Sim::Tick() {
  const simheap::InGame inGame(this);
  // (for the log's count of warnings by kind: the game tick a kind first and last came at, core/log.h; with two sims
  // in one process the later beat's tick: a report is of one game, and a host's other sim says none, LogTallyChannel)
  LogSetGameTick(static_cast<int>(tick_));
  // The beat in the sim's floating-point state (core/fpenv.h), whatever thread the host runs it on. Seen
  // 2026-10-20: a played game run with MXCSR FTZ + DAZ (as a library could leave a thread) differs from beat 6496
  // (a T1 artillery's orientation x and z decaying to 8.3e-40 / -2.9e-39 become 0) and plays differently after.
  SimFpScope fp;
  // The profiler build (core/trace.h, docs/profiling.md): the beat is a frame "beat" and a zone, and its stages are
  // zones named as PhaseTimer's phases (each MOHO_LAP opens the phase the next phases.Lap closes). Frames do not
  // overlap: with two sims in one process (--together) a beat that starts while the other's runs is no frame.
#if defined(TRACY_ENABLE)
  static std::atomic<int> beatsRunning{0};
  struct BeatFrame {
    bool mine = beatsRunning.fetch_add(1) == 0;
    BeatFrame() {
      if (mine) MOHO_FRAME_START(trace::kBeatFrame);
    }
    ~BeatFrame() {
      if (mine) MOHO_FRAME_END(trace::kBeatFrame);
      beatsRunning.fetch_sub(1);
    }
  } beatFrame;
#endif
  MOHO_ZONE_C("beat", 0x4b6ea8);
  MOHO_LAYER_SCOPE(Sim, "beat");  // (the overlay's beat: docs/profiling.md 7)
  trace::Lap lap;
  // The thread that runs the beats on the big-cache processors (core/placement.h; MOHO64_PLACE): once per thread, the
  // first beat it runs or runs after a place::ReleaseThread (the headless host's main thread, moho64ui's beats' thread). Only placement: no state changes.
  if (!place::SimThreadAsked()) {
    CrashGuardThread();
    const bool pinned = place::PinSimThread();
    static std::atomic<bool> told{false};
    if (!told.exchange(true)) Logf(LogLevel::Info, "moho64: %s%s", place::Describe().c_str(), pinned ? "" : " (the sim's thread not pinned)");
  }
  if (rec_) RecorderBeat();  // labhook's AdvanceBeat entry: the state after the previous tick
  beatStarted_ = true;
  ++tick_;
  if (LogTallyChannelNow() == 0) g_crashTick = tick_;  // (named by a crash's log line, core/crash.h; not a second sim's beside the game)
  g_crashPlace.luaMain = L();  // (and its Lua frames: the thread that runs the beats, core/crash.h)
  {
    static const long crashAt = getenv("MOHO64_CRASH_TEST_AT") ? std::atol(getenv("MOHO64_CRASH_TEST_AT")) : -1;
    if (crashAt >= 0 && tick_ == static_cast<uint32_t>(crashAt)) {
      Logf(LogLevel::Info, "moho64: MOHO64_CRASH_TEST_AT: faulting on purpose in the first Lua call of beat %u", tick_);
      lua_sethook(L(), CrashTestHook, LUA_MASKCALL, 0);
    }
  }
  if (!phaseTimer) {
    phaseTimer = std::make_shared<PhaseTimer>();
    phaseTimer->parallel = workers_->Stats();  // (shared: the timer reports when it goes, after the pool)
    MOHO_THREAD_NAME("sim");
  }
  PhaseTimer& phases = *phaseTimer;
  phases.light = events != nullptr;
  phases.Start();
  MOHO_LAP(lap, "economy");
  {  // debug: MOHO64_DEBUG_RNGSHIFT=<tick>:<n> discards n raw draws at the start of that tick. When the Lua
     // stream's counts match the oracle but its values do not from tick T on, the n that makes the probe's
     // rngl hash at T match is how many engine draws we miss before T.
    static const char* sh = getenv("MOHO64_DEBUG_RNGSHIFT");
    if (sh) {
      unsigned t = 0;
      int n = 0;
      if (sscanf(sh, "%u:%d", &t, &n) == 2 && t == tick_)
        for (int i = 0; i < n; ++i) NextUInt32();
    }
  }
  LandNavBackground(*this);  // AdvanceBeat step 3: path tables' background build
  // the armies' stage: economy, navigators and path queues, weapons (acquire, fire)
  EconomyBeginBeat(*this);
  // CArmyImpl::OnTick 0x6ffe11, after the army's economy and stats: the army whose slot it is (tick % 30) sums its
  // threat map. It reads only the blips (changed at the beat's end) and writes only the map, so doing it here for
  // that army rather than between the armies' other stages changes nothing (inferred from what it reads).
  ThreatMapBeat(*this);
  threads_->WakeSignalled();  // (a thread whose event a stage signalled goes to the run order's end at that moment)
  phases.Lap(PhaseTimer::kEconomy);
  MOHO_LAP(lap, "navigators+paths");
  LandNavStageBegin(*this);
  WeaponsStageDebug(*this);
  phases.Lap(PhaseTimer::kNavigators);
  // CArmyImpl::OnTick 0x6ffd70: the brain's stages in this order: navigators (brain+0xa8), steering (brain+0xac,
  // CAiSteeringImpl::OnTick 0x5d32b0), attackers and weapons (brain+0xb0); only then the sim's command stage. So
  // a waypoint the navigator set this beat already has its spline when a command task stops the unit in the same
  // beat, and the stop turns it into a brake spline (the unit slows down along its hull) instead of a coast.
  // The three run ARMY BY ARMY (0x6ffe83..0x6ffe9f, inside one army's OnTick): an army's steering predicts against
  // the splines of the armies after it as their navigators left them LAST beat. Seen (oracle probe mp1_16748): MP1
  // 16748, army 1's Aeon engineer 0x100013 gets a new waypoint and predicts a meeting with army 7's Seraphim engineer
  // 0x7000e3, still on its spline, and brakes hard (Update mode 4, 0.19 then 0.114 a beat); 0x7000e3's navigator
  // stops it at its pickup cell only afterwards, in army 7's turn. Ours ran every navigator first: 0x7000e3 had no
  // spline left by then, no meeting, and 0x100013 turned onto its new course.
  // Parallel order (docs/parallel-mode.md 3.1, step 5.1): no interleave. Every army's navigators, then every army's
  // steering, then every army's weapons, each stage over all the units in the armies' order (by army, then creation),
  // taken afresh for each stage. So no army's steering predicts against another army's splines of last beat: every
  // navigator of the beat has run before any steering. (Still on the sim's thread; the write trap covers each stage.)
  if (order == SimOrder::kParallel) {
    auto stageUnits = [this] { return std::vector<Unit*>(ArmyStageOrder()); };
    {
      MOHO_LAP(lap, "navigators+paths");
      LandNavTickUnits(*this, stageUnits());  // (its write trap phase: the turns, LandNavTickParallel)
      phases.Lap(PhaseTimer::kNavigators);
    }
    {
      MOHO_LAP(lap, "steering");
      SteeringTickUnits(*this, stageUnits());  // (its write trap phase: the turns, SteeringTickUnits)
      phases.Lap(PhaseTimer::kSteering);
    }
    {
      MOHO_LAP(lap, "weapons");
      WeaponsTickUnits(*this, stageUnits());  // (its write trap phase: the acquire turns, combat.cpp)
      phases.Lap(PhaseTimer::kWeapons);
    }
  }
  for (uint32_t a = 0; order != SimOrder::kParallel; ++a) {
    // the army's units in creation order (ArmyStageOrder: by army, then creation), taken afresh for each stage: a
    // script run by a stage may create units
    auto armyUnits = [this](uint32_t army) {
      const std::vector<Unit*>& all = ArmyStageOrder();
      auto lo = std::lower_bound(all.begin(), all.end(), army, [](const Unit* u, uint32_t v) { return (u->id >> 20) < v; });
      auto hi = std::upper_bound(lo, all.end(), army, [](uint32_t v, const Unit* u) { return v < (u->id >> 20); });
      return std::vector<Unit*>(lo, hi);
    };
    {
      const std::vector<Unit*>& all = ArmyStageOrder();
      auto next = std::lower_bound(all.begin(), all.end(), a, [](const Unit* u, uint32_t v) { return (u->id >> 20) < v; });
      if (next == all.end()) break;
      a = (*next)->id >> 20;  // (the next army that has units)
    }
    MOHO_LAP(lap, "navigators+paths");
    LandNavTickUnits(*this, armyUnits(a));
    phases.Lap(PhaseTimer::kNavigators);
    MOHO_LAP(lap, "steering");
    SteeringTickUnits(*this, armyUnits(a));  // the steering stage (spline points, predicted collisions)
    phases.Lap(PhaseTimer::kSteering);
    MOHO_LAP(lap, "weapons");
    WeaponsTickUnits(*this, armyUnits(a));
    phases.Lap(PhaseTimer::kWeapons);
  }
  MOHO_LAP(lap, "navigators+paths");
  // The path queues' work and what it delivered. By the rule "teams2" it is done beside the computer players' thinking, below
  // (docs/deviations.md 36): they read nothing of it, and what the match's own scripts do first is done by then.
  const bool pathsLater = thinkApart == 2 && !think_.empty();
  if (!pathsLater) LandNavStageEnd(*this);
  AirFormationFollowDeferred(*this);  // (the air followers of leaders whose army's path queue ran before theirs)
  phases.Lap(PhaseTimer::kNavigators);
  MOHO_LAP(lap, "weapons");
  threads_->WakeSignalled();
  phases.Lap(PhaseTimer::kWeapons);
  MOHO_LAP(lap, "commands");
  CommandStage(*this);  // stage 0x958 (arrivals from last beat's motion end their commands here)
  phases.Lap(PhaseTimer::kCommands);
  MOHO_LAP(lap, "threads");
  // Our own AI's unit / threat index (src/ai/unit_index.h), before the script threads that read it: rebuilt every few
  // beats for the armies that play it; nothing at all in a session without it. It reads the units and blips only.
  ai::IndexBeat(*this);
  threads_->RunTick(tick_);  // stage 0x944: Lua threads
  if (!think_.empty()) ThinkRun(*this, tick_, pathsLater);
  phases.Lap(PhaseTimer::kThreads);
  MOHO_LAP(lap, "entitypass");
  std::vector<Unit*> motionOrder = MotionOrder();  // (a copy: a unit sent to the pass's end is appended to it)
  combatCutoff_ = entSeqNext_;  // (every unit of that order has entSeq <= this; one made from here on is not in it)
  entityPassOpen_ = true;  // (the units made from here on take their first turn at the pass's end: see the shells)
  madeInEntityPass_.clear();
  coordsPending = true;
  // MOHO64_PAR_MOTION: the units' contact searches of this pass made ahead on the worker pool, each taken at its
  // unit's turn only if nothing it read has changed by then (core/speculate.h)
  // (parallel order with its phases on the pool, step 4.6: the phases are the work made ahead, and the speculation's
  // bookkeeping at the turns is one thread's: none of it)
  static const bool parEntityAhead = !(getenv("MOHO64_PAR_ENTITY") && !strcmp(getenv("MOHO64_PAR_ENTITY"), "0"));
  const bool phasesOnPool = order == SimOrder::kParallel &&
                            (workers().Check().mode != ParCheck::kOff || (parEntityAhead && workers().Threads() > 1 && !wtrap::On()));
  if (!phasesOnPool) {
    SurfaceContactsAhead(*this, motionOrder);
    AimMuzzlesAhead(*this, motionOrder);  // MOHO64_PAR_AIM: the aim controllers' muzzles, the same way
  }
  // The entity stage runs its tasks in creation order, units and collision beams alike, and a unit's task is its
  // whole beat (Unit::MotionTick 0x6a9010: motion, manipulators, regeneration, its economy). A collision beam is
  // made with its weapon, so it comes after its owner and before every unit made later: such a unit, killed by the
  // beam, is dead BEFORE its own beat - it does not move or turn in it and takes no resources; a unit older than
  // the beam has had its beat. So the beams take their turn here, between the units, by creation handle. (Seen: a
  // destroyer whose target a beam of an older ship kills stops turning in that very beat; and an experimental
  // that earns a rank with its own beam regenerates at the old rate that beat.)
  const std::vector<CollisionBeam*> entityBeams = beams;
  size_t entityBeamAt = 0;
  auto beamsBefore = [&](uint32_t handle) {
    while (entityBeamAt < entityBeams.size() && entityBeams[entityBeamAt]->handle < handle) {
      CollisionBeam* b = entityBeams[entityBeamAt++];
      wtrap::Turn turn(b);  // (MOHO64_PAR_WRITETRAP)
      BeamTick(*this, b);
    }
  };
  // The projectiles take their turn in the same pass, by creation handle (beat_order.md 2.3 (f): Projectile::
  // MotionTick 0x69bdd0 is an entity task of stage sim+0x930 like a unit's): a shell made before a unit steps before
  // it; the ones made after every unit of the pass, and those made during it, step at its end (ProjectilesTick).
  // Seen: MP2 2215, a tank's debris (made at 2174) lands between two Cybran build drones' turns (made before and
  // after it): its OnImpact's four Random draws come between the drones' circling draws in the original; ours drew
  // them after both drones, and the second drone circled the other way.
  size_t entityProjAt = 0;
  size_t plainTurnAt = 0;
  std::vector<Entity*>& plainTurns = plainTurnScratch_;
  auto plainBefore = [&](uint32_t handle) {  // (the plain entities' turns: below)
    while (plainTurnAt < plainTurns.size() && plainTurns[plainTurnAt]->handle < handle)
      LinkThird(plainTurns[plainTurnAt++], false);
  };
  auto projectilesBefore = [&](uint32_t handle) {
    while (entityProjAt < projectiles.size() && projectiles[entityProjAt]->handle < handle) {
      plainBefore(projectiles[entityProjAt]->handle);
      ProjectileStep(*this, projectiles[entityProjAt++]);
    }
    plainBefore(handle);
  };
  // A plain entity attached to something (a shield, FAF's torpedo-decoy sphere) has its turn in the same pass, by
  // creation handle: Entity::TaskTick 0x679c40 (task +0x34, stage sim+0x930, linked by Entity::StandardInit
  // 0x678466..0x678477) takes its attached transform (CalculateAttachedTransform 0x67a020) into SetPendingTransform
  // 0x678e90 (0x679ca7), which links it on the dirty-entity list sim+0xa5c if it is not (0x678ed9). It is not: the
  // last sync took it off (Entity::Sync 0x67a104..0x67a12a unlinks an entity whose +0x1b8 is 0; only a shell's and a
  // blip's are 1). So its AdvanceCoords comes after everything linked earlier in the beat, a sphere made this beat
  // included (GridAdvanceCoords). Ours moves these entities after the pass (below); only their link takes its place
  // here. Seen (oracle watch PE5, FAF 3840 pro replay 4v4_5 eonnacia): at 9986 the decoy shell 268435514 is launched
  // and its DepthCharge sphere made (linked) before the turn of the older decoy 268435468's sphere (handle 41364), so
  // 468's sphere, moved into new cells that beat, is re-registered after 514's and heads the cells they share; the
  // torpedo 273678588 asks 468's sphere first at 9996, 514's last, keeps 514 as its target and strikes it at 10003
  // (its impact's Lua Random). Ours re-registered by handle (514's last, in front), the torpedo was turned to 468.
  plainTurns.clear();
  if (order != SimOrder::kParallel)
    for (uint32_t r : attachedEntities)
      if (Entity* e = FindEntity(r); e && !e->destroyQueued && e->attachParent) plainTurns.push_back(e);
  std::sort(plainTurns.begin(), plainTurns.end(), [](const Entity* a, const Entity* b) { return a->handle < b->handle; });
  static const size_t prefetchAhead = getenv("MOHO64_PREFETCH") ? static_cast<size_t>(std::max(0, atoi(getenv("MOHO64_PREFETCH")))) : 2;
  // A unit's turn (Unit::MotionTick 0x6a9010) in three parts, one code path for both orders: its motion
  // (turnMotion: the scroller, the attach, the held shape, fuel, the info cache, the motion itself), its pose and aim
  // (turnPose) and its own economy (turnEconomy). The original's order runs the three one unit after another; parallel
  // order runs each part for every unit in turn (phases A, C and D of docs/parallel-mode.md 3.3) with the callbacks
  // each part raises run after it (phase B: Sim::DeferScriptCall).
  enum : int { kTurnReordered, kTurnCargo, kTurnMoved };
  auto turnMotion = [&](size_t i, Quat* prevOriOut) -> int {
    Unit* u = motionOrder[i];
    // Entity::TaskTick 0x679c40, step 1 (0x679c51): the texture scroller, before the attached test below, so a
    // unit sent to the pass's end takes that step twice in that beat. It reads the committed transform and the
    // one before it: here the unit's transform before this turn's motion and lastPosition / lastOrientation, which
    // this turn has not taken yet (on a unit's first beat the two are the same: the unit ctor advances its coords
    // twice, 0x6a5c59 / 0x6a5c5f).
    if (u->scroller) {
      const bool had = u->lastPosTick != 0;
      TextureScrollerTick(u, u->position, u->orientation, had ? u->lastPosition : u->position,
                          had ? u->lastOrientation : u->orientation);
      // MOHO64_DEBUG_SCROLL=<unit id decimal | -2 all>: the offsets after each step
      static const long dbgScroll = getenv("MOHO64_DEBUG_SCROLL") ? atol(getenv("MOHO64_DEBUG_SCROLL")) : -1;
      if (dbgScroll == -2 || dbgScroll == static_cast<long>(u->id))
        Logf(LogLevel::Info, "scroll %u unit %u type %d: %.9g %.9g -> %.9g %.9g", tick_, u->id,
             static_cast<int>(u->scroller->type), u->scrollPrev[0], u->scrollPrev[1], u->scroll[0], u->scroll[1]);
    }
    // (A unit whose Destroy is queued still has its turn: the entity is only taken away at the beat's end. Seen: a
    // dead aircraft that the flight code had just taken back starts its crash, three draws, in the beat its script
    // destroys it.)
    // Entity::TaskTick 0x679c40, step 2: attached to a parent that has not had its turn in this pass, the task
    // answers -4: the thread is linked at the run list's new end, runs later in this pass, and keeps that place.
    if (u->parentId && u->orderedParent != u->parentId) {
      u->orderedParent = u->parentId;
      if (const Entity* p = FindEntity(u->parentId)) {
        const bool parentLater = p->kind == Entity::Kind::Unit
                                     ? static_cast<const Unit*>(p)->lastPosTick != tick_
                                     : p->handle > (u->orderHandle ? u->orderHandle : u->handle);
        if (parentLater) {
          u->motSeq = ++entSeqNext_;
          u->orderHandle = nextHandle_;
          motionOrderDirty_ = true;
          motionOrder.push_back(u);
          return kTurnReordered;
        }
      }
    }
    // (lastPosition = the entity's coords before this beat's motion. On a unit's first beat that is where it was
    // CREATED: an attach in the same beat, a factory putting its new unit on the build bone, only writes the
    // pending transform, so the entity "moved" in its first AdvanceCoords and position != previous position for
    // one beat. CUnitRepairTask 0x5f946f ends on that: an assist begun in the unit's first beat is started again
    // a beat later. Transports replay, tick 364.)
    if (u->lastPosTick) {
      u->prevLastPosition = u->lastPosition;
      u->lastPosition = u->position;
    } else {
      u->prevLastPosition = u->lastPosition;
    }
    u->prevLastOrientation = u->lastPosTick ? u->lastOrientation : u->orientation;
    u->lastOrientation = u->orientation;
    u->lastPosTick = tick_;
    PurgeShooters(*this, u);
    HoldShape(u);
    // Unit::MotionTick 0x6a906e: the stun's countdown (u+0x29c, while > 0), every unit, after UpdateInfoCache and
    // before CUnitMotion::MotionTick (neither the guard formation nor the info cache reads it): a unit stunned in a
    // beat after its own turn (a Loyalist's death stun) is held for (int)(seconds * 10) of its turns, and its weapons,
    // which run before the entity stage, fire again in the beat after the count reached 0.
    if (u->stunned > 0) --u->stunned;
    // CUnitMotion::MotionTick 0x6b9e88..0x6ba10c, motion state 1 (attached, NotifyAttached 0x6b94bf): the velocity
    // (m+0x38) and the acceleration (m+0x44) are zeroed and the motion's last position (m+0x2c) becomes the unit's
    // committed position (vt+0x14: where the beat began), every beat while it hangs. NotifyDetached 0x6b9570 leaves
    // m+0x2c alone, so a unit let go keeps the place of the beat before its last attached one, and its first spline
    // point after the fall is measured from there (vel = point - m+0x2c). Seen: MP1 10646, army 1's engineers
    // 0x100010 / 0x100043 / 0x100095 / 0x1000bd, dropped by their transport at 10634 into the sea: the original's
    // first point gives (0.1743, -3.216, -0.038) from the 10632 place (357.6565, 20.716, 500.2433); ours measured it from
    // a place far away (152.63, 23.95, 591.72, where it last walked) and got (205.2, -6.45, -91.5), which tilted
    // the hull.
    if (u->parentId && u->motion.bp && u->motion.bp->mobile() && !u->beingBuilt) {
      u->motion.vel = {};
      u->motion.accel = {};
      u->motion.prevPos = u->lastPosition;
      u->motion.prevPosSet = true;
    }
    if (u->parentId && u->attachFull) {  // transport cargo: after every unit moved
      // Unit::MotionTick calls UpdateInfoCache 0x6a9810 (0x6a9069) for every unit, attached or not, before the motion's
      // fuel step: a unit hanging on a parent takes its top speed (u+0x594) too. Seen: FAF 3840 pro replay 6v6_1, army
      // 7's 0x70002d (out of fuel, speed mult 0.35: 5.25) docks on a staging platform at 7783; its script's OnGotFuel
      // sets the mult back to 1 and the original's top speed is 15 from 7784 while it still hangs there; ours kept 5.25.
      UpdateInfoCache(*this, u);
      if (!u->beingBuilt) FuelTick(*this, u);  // CUnitMotion::ProcessFuelLevels (attached units too)
      return kTurnCargo;  // (its economy: turnEconomy's cargo case)
    }
    if (!u->guarders.empty() && !u->guardForm) UpdateGuardFormation(*this, u);  // MotionTick order
    UpdateInfoCache(*this, u);  // formation fields and the speed cap
    // CUnitMotion::ProcessFuelLevels 0x6b9940 runs inside CUnitMotion::MotionTick (0x6b9e83), which Unit::MotionTick
    // calls (0x6a908c) after UpdateInfoCache 0x6a9810 (0x6a9069): the unit+0x594 top speed of this beat is taken
    // before a script's OnRunOutOfFuel / OnGotFuel (0x6b9a31 / 0x6b9cd9) changes the speed multiplier, and shows it
    // a beat later. Seen: MP3 5356, army 1's interceptor 0x100023 (ura0102) runs dry while landing; FAF's
    // AirUnit.OnRunOutOfFuel sets SetSpeedMult(0.35); the original's top speed is 15 in that beat, 5.25 from the
    // next; ours took 5.25 at once.
    if (!u->beingBuilt) FuelTick(*this, u);
    const Quat prevOri = u->orientation;
    *prevOriOut = prevOri;  // (the builder arms of the pose part read it)
    // A parent that no longer exists holds nothing (AttachParentGone): the unit goes back to its own motion on the
    // Air layer, although it still shows state Attached. Seen: a dead aircraft sinking on FAF's sinker projectile;
    // when the projectile is gone at the sea floor the wreck is in the Air layer for a beat, and the beat after
    // it starts a crash (three draws) before the script's Destroy comes through.
    Entity* const attachParent = u->parentId ? FindEntity(u->parentId) : nullptr;
    {
      // MOHO64_DEBUG_ATTACHED=<unit id>: what holds an attached unit each beat
      static const long dbgAtt = getenv("MOHO64_DEBUG_ATTACHED") ? atol(getenv("MOHO64_DEBUG_ATTACHED")) : -1;
      if (dbgAtt >= 0 && static_cast<long>(u->id) == dbgAtt)
        Logf(LogLevel::Info, "attached %u unit %u (made %llu%s) parent ref %u: %s%s, full %d, layer %s, dead %d, pos %.9g %.9g %.9g",
             tick_, u->id, static_cast<unsigned long long>(u->entSeq), u->destroyQueued ? ", destroy queued" : "",
             static_cast<uint32_t>(u->parentId), !u->parentId ? "none" : attachParent ? "there" : "gone",
             attachParent && attachParent->destroyQueued ? " (destroy queued)" : "", u->attachFull ? 1 : 0,
             u->layer.c_str(), u->dead ? 1 : 0, u->position.x, u->position.y, u->position.z);
    }
    if (u->parentId && attachParent) {  // attached (a factory's product): held at the parent's bone
      Entity* p = attachParent;
      // (a parent shell whose own step of this pass queued its Destroy still holds the child in this beat: the
      // shells step between the units now, and a sinking wreck took the shell's last place when every shell
      // stepped after every unit, as the gate's sinking wrecks show)
      // ... and so does a shell that a SCRIPT destroyed earlier in the beat: Entity::TaskTick 0x679c40 places a child
      // by its parent while the weak pointer entity+0x18c holds an object that has had its turn (0x679c56..0x679ca7,
      // CalculateAttachedTransform 0x67a020), with no test of the parent's Destroy() flag (+0x1b9), and the shell
      // still takes its step in that beat (ProjectilesTick). Seen (weapons range, scene cybnav, cell 4, 186): the
      // HARMS xrb2309 rides its sinker shell down; its script destroys the shell after 35 beats and the original's
      // unit sinks one beat more (y 12.9062481 at 187), ours stopped at 13.1649981.
      const bool shell = p && p->kind == Entity::Kind::Projectile;
      if (p && (!p->destroyQueued || shell)) {  // the child takes the bone's transform (Entity attach)
        Vec3 bp;
        Quat bq;
        BoneWorld(p, u->parentBone, &bp, &bq);
        // bone -1 of a unit is half its SizeY straight above its origin, in the world's axes, not the unit's
        // (Unit::GetBoneWorldTransform 0x6aa637 composes the offset as the outer transform): a drone's guard dummy,
        // AttachTo(drone, -1), rides there. (Seen: a UEF construction drone banking 0.004; the original's dummy
        // keeps the drone's x to the last digit, ours, turning the offset, slid 0.001 aside.)
        if (u->parentBone == -1 && p->kind == Entity::Kind::Unit) bp = UnitBoneMinus1(*static_cast<const Unit*>(p), bp);
        Vec3 np = bp;
        Quat nq = bq;
        // The unit hangs by its OWN bone (Entity::CalculateAttachedTransform 0x67a020: the parent bone's transform
        // times the inverse of the child's own bone's, Unit::GetBoneLocalTransform 0x6aa440): AttachBoneTo's first
        // argument, 0 for AttachTo; a bone of its skeleton is taken from its pose, -1 is half its SizeY above its
        // origin, anything else (FAF's factories attach their product with -2) is the unit's origin itself
        // (0x6aa440: a bone outside the skeleton other than -1 gives the identity). The transform is still made for
        // -2: 0x67a020 ends with the normalising 0x4edaa0 whatever the bone, so a factory's product has the build
        // bone's quaternion brought to unit length. (Seen: bench, a Seraphim factory's engineer 0x200002, all four
        // components one float step below the original's from its first beat, 256, and normalised = equal.)
        // So a wreck taken at bone 0 by FAF's sinker stays where it was, and an aircraft a carrier builds sits
        // with its root bone on the carrier's attach bone. On something that is no unit it also takes the
        // parent's layer (CUnitMotion::MotionTick 0x6ba1ad: SetLayer(parent's), every beat; a parent UNIT's only
        // when the child is not what that unit works on, 0x6ba1a2, which is left to the transport code here).
        const bool onProjectile = p->kind == Entity::Kind::Projectile;
        {
          Vec3 cp;
          Quat cq;
          AttachedTransform(u, bp, bq, &np, &nq, &cp, &cq);
          u->attachCp = cp;  // (for AttachedUnitsTick's second placing of a child of cargo in this beat)
          u->attachCq = cq;
          u->attachCTick = tick_;
          static const long dbgAtt2 = getenv("MOHO64_DEBUG_ATTACHED") ? atol(getenv("MOHO64_DEBUG_ATTACHED")) : -1;
          if (dbgAtt2 >= 0 && static_cast<long>(u->id) == dbgAtt2)
            Logf(LogLevel::Info,
                 "attached %u   on shell %u bone %d (skeleton %d) own bone %d: P %.9g %.9g %.9g q %.9g %.9g %.9g %.9g | C %.9g %.9g "
                 "%.9g q %.9g %.9g %.9g %.9g | out %.9g %.9g %.9g q %.9g %.9g %.9g %.9g | posed %d base %.9g %.9g %.9g",
                 tick_, p->id, u->parentBone, p->skeleton ? p->skeleton->Count() : -1, u->ownBone, bp.x, bp.y, bp.z, bq.x,
                 bq.y, bq.z, bq.w, cp.x, cp.y, cp.z, cq.x, cq.y, cq.z, cq.w, np.x, np.y, np.z, nq.x, nq.y, nq.z, nq.w,
                 u->poseSet ? 1 : 0, u->poseBasePos.x, u->poseBasePos.y, u->poseBasePos.z);
        }
        u->position = np;
        u->orientation = nq;
        // A unit without a motion (MotionType None: the Unit ctor 0x6a5da8 makes no CUnitMotion, u+0x4b0 stays null)
        // answers GetVelocity 0x6a9c90 with its entity's displacement, (committed - previous) x the pending
        // transform's scale (0x678dc0 via 0x6a9cbb); the attach stage writes that pending transform with scale 1.0
        // (Entity::TaskTick 0x679c9d..0x679ca7). So a dummy hung on a moving unit reports the step it made in the
        // last AdvanceCoords, and COORDS_CanMoveAt 0x720f70 takes it for a moving unit (0x721231..0x721292: no box
        // test). Seen (probe mp1_18258c): MP1 18258, army 6's Tempest 0x600119 sails with FAF's external-factory
        // anchor 0x60011a (ZXA0003, AttachTo an anchor entity on its bone) at (747.30, 787.58); army 5's battlecruiser
        // 0x5000d1 gets a formation spot in the box around it: the original takes the spot, cell (741, 782); ours
        // took the anchor for a standing unit and searched the rings out to (736, 777), and two more ships' spots
        // followed through the reservations.
        if (!u->motion.bp || !u->motion.bp->mobile())
          u->motion.lastMove = {(np.x - u->lastPosition.x) * 1.0f, (np.y - u->lastPosition.y) * 1.0f,
                                (np.z - u->lastPosition.z) * 1.0f};
      }
      u->motion.vel = {};
    } else if (u->parentId) {
      AttachParentGone(*this, u);  // (the transform stays for this beat; the motion takes the unit from the next)
      u->motion.vel = {};
      // ... but the motion's MoveTo of this beat still brings the quaternion back to unit length (0x4edaa0): with the
      // link gone the unit is no longer held as attached, so its motion tick runs and ends in MoveTo, from where it
      // stands (inferred from the data below; 0x6b9d26's vt+0x34 is IsBeingBuilt, u+0xa0, not an attach test). Seen: Naval 448 and 553, wrecks 0x1b and 0x4e on
      // FAF's sinker when the shell is gone at the sea floor: the original's four parts one float step smaller,
      // exactly ours normalised, the place the same. Aircraft too (their motion's MoveTo, AirMotionTick's, does the
      // same): AIR 406 and 437, dead aircraft 0x17 and 0x100010 on the sinker shell, the same one step.
      if (u->motion.bp && u->motion.bp->mobile() && !u->beingBuilt) {
        Quat& q = u->orientation;
        const float len = std::sqrt(((q.w * q.w + q.x * q.x) + q.y * q.y) + q.z * q.z);
        if (len > 9.99999997e-07f) {
          const float inv = 1.0f / len;
          q.w *= inv;
          q.x *= inv;
          q.y *= inv;
          q.z *= inv;
        } else {
          q = Quat{0.0f, 0.0f, 0.0f, 0.0f};
        }
      }
    } else {
      MotionTick(*this, u);
      // CUnitMotion::MoveTo 0x6b92e0 (after every CalcMove*) first brings the transform's quaternion back to unit
      // length (0x4edaa0). Without it a hovering unit's orientation, re-tilted from itself every beat, creeps off.
      // (Not for aircraft: AirMotionTick has done its own MoveTo; a third normalising after the rotation step's and
      // that one moves the last bits back: Transports replay, tick 63.)
      // (Not where the motion tick ended without MoveTo: a unit held immobile or stunned, 0x6ba00d..0x6ba055, or at
      // rest, 0x6ba1ca. Seen: LAND 1642, 1646, 1653, three units standing held (0x25, 0x21, 0x8): the original's
      // quaternion stays as it was; ours, normalised every beat, went back and forth between two last bits.)
      if (u->motion.bp && u->motion.bp->mobile() && !u->beingBuilt && u->motion.bp->motionType != kMotionAir &&
          !u->motion.noMoveTo) {
        Quat& q = u->orientation;
        const float len = std::sqrt(((q.w * q.w + q.x * q.x) + q.y * q.y) + q.z * q.z);
        if (len > 9.99999997e-07f) {
          const float inv = 1.0f / len;
          q.w *= inv;
          q.x *= inv;
          q.y *= inv;
          q.z *= inv;
        } else {
          q = Quat{0.0f, 0.0f, 0.0f, 0.0f};  // (0x4edb40: a length of 1e-6 or less gives zero)
        }
      }
    }
    if (u->position.x != u->lastPosition.x || u->position.y != u->lastPosition.y ||
        u->position.z != u->lastPosition.z)
      u->lastMoveTick = tick_;
    return kTurnMoved;
  };
  auto turnPose = [&](Unit* u, const Quat& prevOri) {
    // CAniActor::UpdateManipulators 0x63aa80, after CUnitMotion::MotionTick (0x6a908c before 0x6a90d5): the pose
    // is built on the pending transform this motion just wrote; the aim bone is read from last beat's pose
    PoseAdvance(u);
    if (!u->builderArms.empty()) {
      AimReadLastPose(*this, u);  // (the arms' step writes the bones a gun may share with them)
      BuilderArmsTick(*this, u, u->lastPosition, prevOri);
    }
    UnitAimTick(*this, u);
  };
  auto turnEconomy = [&](Unit* u, int how) {
    if (how == kTurnCargo) {  // transport cargo: its economy, nothing of the pose
      UnitEconomyTick(*this, u);
      return;
    }
    // the unit's own beat: economy events, regeneration or decay, consumption and production (health regen /
    // decay and HandleResourceManagement 0x6aaac0, after the manipulators)
    UnitEconomyTick(*this, u);
    // ... and a pod with an empty queue orders itself to assist (0x6a921a; pod_assist.md 1). Nothing there asks for a
    // Destroy (0x6a9214 -> 0x6a921a -> IssueToUnits 0x6a92b0): a pod a script destroyed in this beat's thread stage
    // still makes its order, which goes again in the Sync's purge (an id of the command database's pool taken and
    // given back). Seen: MP3 2606, a Cybran build drone that FAF's ReturnBotsThread destroys on its way home: the
    // original's command database makes an AssistCommander for it in that beat (probe mp3_cmdid, caller 0x6a92b5);
    // ours did not, and every engine command id after it was one higher.
    if (u->isPod && u->commands.empty() && !u->dead) IssuePodAssist(*this, u);
    if (u->destroyQueued) return;
    if (u->isFactoryBuilder) ValidateFactoryCommandQueue(*this, u);  // end of Unit::MotionTick
  };
  auto prefetchFor = [&](size_t i) {
    if (prefetchAhead) {  // (MOHO64_PREFETCH: hints only)
      if (i + prefetchAhead < motionOrder.size()) PrefetchUnitObject(motionOrder[i + prefetchAhead]);
      if (i + 1 < motionOrder.size()) PrefetchUnitArrays(motionOrder[i + 1]);
    }
  };
  // MOHO64_PAR_WRITETRAP (sim/write_trap.h): every unit and shell read-only for the pass but in its own turn
  std::optional<wtrap::Phase> trapPhase;
  if (order != SimOrder::kParallel) {
    if (wtrap::On()) trapPhase.emplace(tick_, "entity pass");
    for (size_t i = 0; i < motionOrder.size(); ++i) {
      Unit* u = motionOrder[i];
      prefetchFor(i);
      // (the run list's place: a unit sent to the list's end (orderHandle, see turnMotion) comes after every beam made
      // before that, as it does after the shells. Ours compared the beams with the unit's creation handle. Seen
      // (oracle probe P21, FAF 3840 pro replay setons_1): the HiroCannon beams of army 4's 0x40014f (handles 67296..)
      // are older than the place the hovers 0x600045, 0x6000b9 (orderHandle 67347) and 0x6000bf (67402) were sent to,
      // and younger than 0x3000f5 (67248); at 13555 a beam hits army 3's 0x3000af, whose OnHealthChanged draws two Lua
      // Randoms between 0x3000f5's and 0x600045's wobble pairs in the original; ours ran the beams after 0x6000bf, and
      // the three hovers' wobble took the next pairs.)
      beamsBefore(u->orderHandle ? u->orderHandle : u->handle);
      projectilesBefore(u->orderHandle ? u->orderHandle : u->handle);
      wtrap::Turn trapTurn(u);  // (MOHO64_PAR_WRITETRAP: the unit's own pages writable for its turn)
      Quat prevOri;
      const int how = turnMotion(i, &prevOri);
      if (how == kTurnReordered) continue;
      if (how == kTurnMoved) turnPose(u, prevOri);
      turnEconomy(u, how);
    }
    beamsBefore(0xffffffffu);  // the beams younger than every unit
    trapPhase.reset();
  } else {
    // Parallel order (docs/parallel-mode.md 3.3, steps 4.1 and 4.4): first the beams and the shells made before the
    // pass, in creation order (their hits and the scripts they run are immediate, as in a serial stage); then the
    // snapshot of what one unit's turn reads of another (BeatStartSnapshot); then the units' phases A1 (the motion of
    // every unit that hangs on nothing), A2 (the attached units, after their parents: they take the parent's NEW
    // transform), C (pose and aim) and D (economy), each followed by its commit (B): the script calls the phase
    // deferred, in the order of their keys (the turn's place in the pass, then the call in it). A1 and C read other
    // units only through the snapshot and what no turn of theirs changes (the write trap's reads mode lists the
    // rest: MOHO64_PAR_WRITETRAP=reads), so their turns may run in any order: with the pool's order check on
    // (MOHO64_PAR_CHECK=shuffle / reverse) they run through it, shuffled or reversed.
    beamsBefore(0xffffffffu);
    projectilesBefore(0xffffffffu);
    BeatStartSnapshot(*this, motionOrder);
    // (what the turns read of a unit's blueprint through Lua, made here, at every thread count alike: a unit made since
    // the weapons stage has had no first read yet, and a turn on the pool may not make it). Only the units made since the
    // last prefill can lack it (combatPending_), and of them the ones in this pass's order, read in that order (by
    // motSeq, the order's key, unchanged since it was taken): the same first reads, in the same order, as a walk of
    // every unit of the pass (2026-11-13). Units removed from the lists left the pending list with them; nothing
    // leaves the lists between the order's copy and here (ProcessDestroyQueue runs at the beat's end).
    {
      std::vector<Unit*> fill;
      size_t keep = 0;
      for (Unit* u : combatPending_) {
        if (u->entSeq <= combatCutoff_) fill.push_back(u);
        else combatPending_[keep++] = u;  // (made after the order was taken: the next pass's)
      }
      combatPending_.resize(keep);
      std::sort(fill.begin(), fill.end(), [](const Unit* a, const Unit* b) { return a->motSeq < b->motSeq; });
      MakeCombatData(fill);
    }
    std::vector<Quat> prevOris(motionOrder.size());
    std::vector<uint8_t> hows(motionOrder.size(), static_cast<uint8_t>(kTurnReordered));
    std::vector<uint32_t> a1, a2;  // (indices into motionOrder)
    for (size_t i = 0; i < motionOrder.size(); ++i) (motionOrder[i]->parentId ? a2 : a1).push_back(static_cast<uint32_t>(i));
    const bool checked = workers().Check().mode != ParCheck::kOff;
    // (step 4.6: A1, C1 and C on the worker pool with more than one thread; MOHO64_PAR_ENTITY=0 keeps them on the sim's
    // thread, for a comparison. The write trap's bookkeeping is one turn at a time: with it on they stay there too.)
    static const bool parEntity = !(getenv("MOHO64_PAR_ENTITY") && !strcmp(getenv("MOHO64_PAR_ENTITY"), "0"));
    const bool onPool = checked || (parEntity && workers().Threads() > 1 && !wtrap::On());
    if (onPool && deferSinks_.size() < static_cast<size_t>(workers().Threads())) deferSinks_.resize(workers().Threads());
    auto runPhase = [&](const char* name, const std::vector<uint32_t>& items, bool pool, auto&& item) {
      if (wtrap::On()) trapPhase.emplace(tick_, name);
      deferring_ = true;
      if (pool && onPool) {
        // (the path grids' pending terrain changes, a factory's flattened skirt, are taken by a grid's first reader:
        // in phase A a unit's StandableAt, on any worker, several at once. So they are taken here first, as the
        // navigators' stage does: step 4.6, B1's 16-thread race)
        navigation().ApplyTerrainChanges();
        // chunks of turns per task; each worker's deferred calls in its own list with the turn's key (DeferSink)
        const size_t grain = checked ? 1 : 16;
        workers().ParallelFor(name, items.size(), grain, [&](size_t b, size_t e, int w) {
          DeferSink& sink = deferSinks_[static_cast<size_t>(w)];
          tl_deferSink = &sink;
          for (size_t k = b; k < e; ++k) {
            const uint32_t i = items[k];
            if (!checked && k + 1 < e) PrefetchUnitObject(motionOrder[items[k + 1]]);
            wtrap::Turn trapTurn(motionOrder[i]);
            sink.key = i;
            sink.seq = 0;
            item(i);
          }
          tl_deferSink = nullptr;
        });
        MergeDeferSinks();
      } else {
        for (size_t k = 0; k < items.size(); ++k) {
          const uint32_t i = items[k];
          wtrap::Turn trapTurn(motionOrder[i]);
          DeferTurn(i);
          item(i);
        }
      }
      deferring_ = false;
      trapPhase.reset();
      RunDeferredScriptCalls();
    };
    runPhase("entity pass A", a1, PhaseOnPool("A1"), [&](size_t i) {
      if (!onPool) prefetchFor(i);
      tl_phaseATurn = motionOrder[i];
      hows[i] = static_cast<uint8_t>(turnMotion(i, &prevOris[i]));
      tl_phaseATurn = nullptr;
    });
    // A2: one after another in the pass's order; a unit whose parent is itself attached and comes later goes to the
    // pass's end (as in the original's order: turnMotion's reorder), so a chain steps parent first
    if (!a2.empty()) {
      if (wtrap::On()) trapPhase.emplace(tick_, "entity pass A2");
      deferring_ = true;
      for (size_t k = 0; k < a2.size(); ++k) {
        const uint32_t i = a2[k];
        wtrap::Turn trapTurn(motionOrder[i]);
        DeferTurn(i);
        Quat prevOri;
        const int how = turnMotion(i, &prevOri);
        if (motionOrder.size() > prevOris.size()) {  // (sent to the pass's end: its turn again there)
          prevOris.resize(motionOrder.size());
          hows.resize(motionOrder.size(), static_cast<uint8_t>(kTurnReordered));
          a2.push_back(static_cast<uint32_t>(motionOrder.size() - 1));
        }
        prevOris[i] = prevOri;
        hows[i] = static_cast<uint8_t>(how);
      }
      deferring_ = false;
      trapPhase.reset();
      RunDeferredScriptCalls();
    }
    std::vector<uint32_t> all(motionOrder.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = static_cast<uint32_t>(i);
    // C1: what the aims of C2 read of their targets, read while every pose is still last beat's (AimTargetsAhead);
    // C2: each unit's pose and aim (turnPose), which then reads no other unit's pose
    runPhase("entity pass C1", all, PhaseOnPool("C1"), [&](size_t i) {
      if (hows[i] == kTurnMoved && !motionOrder[i]->aimControllers.empty()) AimTargetsAhead(*this, motionOrder[i]);
    });
    runPhase("entity pass C", all, PhaseOnPool("C2"), [&](size_t i) {
      if (hows[i] == kTurnMoved) turnPose(motionOrder[i], prevOris[i]);
    });
    // D (2026-11-13: on the worker pool). A turn of D is turnEconomy's own part, the unit's economy step
    // (UnitEconomyTick): it writes its own unit, its requests and economy events (the write trap), its script calls
    // and silo step are deferred (phase B), its addition to the army is kept on the unit and its note goes to the
    // worker's own list (NoteEconAdder). turnEconomy's two shared writes come after every turn, on the sim's thread, in
    // the turns' order, before the commit, as each turn made them at its end before: a pod's assist order (an engine
    // command id) and a factory's queue check (its initial rally: a command id). No economy step reads what they write
    // (a unit's commands, the command ids) nor they what a later unit's economy step writes (that unit), so the result
    // is the one of the turns one after another; their deferred calls take the turn's key after its own (seq 2^31 on).
    {
      const bool dPool = onPool && PhaseOnPool("D");
      if (wtrap::On()) trapPhase.emplace(tick_, "entity pass D");
      deferring_ = true;
      auto econTurn = [&](uint32_t i) {
        if (hows[i] != kTurnReordered) UnitEconomyTick(*this, motionOrder[i]);
      };
      if (dPool) {
        const size_t nw = static_cast<size_t>(workers().Threads());
        if (econAddersW_.size() < nw) econAddersW_.resize(nw);
        const bool econCheck = EconSumCheck();
        if (econCheck && econAddersCheckW_.size() < nw) econAddersCheckW_.resize(nw);
        econAddSlot_.assign(all.size(), std::pair<uint64_t, Unit*>{0, nullptr});
        workers().ParallelFor("entity pass D", all.size(), checked ? 1 : 16, [&](size_t b, size_t e, int w) {
          DeferSink& sink = deferSinks_[static_cast<size_t>(w)];
          tl_deferSink = &sink;
          tl_econAdders = &econAddersW_[static_cast<size_t>(w)];
          tl_econCheck = econCheck ? &econAddersCheckW_[static_cast<size_t>(w)] : nullptr;
          for (size_t k = b; k < e; ++k) {
            const uint32_t i = all[k];
            wtrap::Turn trapTurn(motionOrder[i]);
            sink.key = i;
            sink.seq = 0;
            tl_econSlot = &econAddSlot_[k];
            econTurn(i);
          }
          tl_deferSink = nullptr;
          tl_econAdders = nullptr;
          tl_econSlot = nullptr;
          tl_econCheck = nullptr;
        });
        MergeDeferSinks();
        // (2026-11-20: the turns' notes in the turns' order, then what a turn noted beyond its first. Before, the
        // worker lists one after another: out of order at more than one thread, so the sum sorted ~50,000 pairs every
        // beat in 50k, 0.7 ms)
        const size_t from = econAdders_.size();
        for (const std::pair<uint64_t, Unit*>& s : econAddSlot_)
          if (s.second) econAdders_.push_back(s);
        for (std::vector<std::pair<uint64_t, Unit*>>& v : econAddersW_) {
          econAdders_.insert(econAdders_.end(), v.begin(), v.end());
          v.clear();
        }
        if (econCheck) {  // (the same notes as the worker lists of every note, the old way's join)
          std::vector<std::pair<uint64_t, Unit*>> got(econAdders_.begin() + static_cast<std::ptrdiff_t>(from),
                                                      econAdders_.end());
          std::vector<std::pair<uint64_t, Unit*>> ref;
          for (std::vector<std::pair<uint64_t, Unit*>>& v : econAddersCheckW_) {
            ref.insert(ref.end(), v.begin(), v.end());
            v.clear();
          }
          std::sort(got.begin(), got.end());
          std::sort(ref.begin(), ref.end());
          if (got != ref) {
            Logf(LogLevel::Error, "moho64 MOHO64_ECONSUM_CHECK: phase D's adders differ from the worker lists' "
                 "at beat %u "
                 "(%zu / %zu)", tick_, got.size(), ref.size());
            fprintf(stderr, "moho64 MOHO64_ECONSUM_CHECK: phase D's adders differ at beat %u\n", tick_);
            abort();
          }
          ++econSumChecks;
        }
      } else {
        for (size_t k = 0; k < all.size(); ++k) {
          const uint32_t i = all[k];
          wtrap::Turn trapTurn(motionOrder[i]);
          DeferTurn(i);
          econTurn(i);
        }
      }
      trapPhase.reset();
      for (size_t k = 0; k < all.size(); ++k) {  // (turnEconomy's end: the shared writes, in the turns' order)
        const uint32_t i = all[k];
        if (hows[i] == kTurnReordered || hows[i] == kTurnCargo) continue;
        deferKey_ = i;
        deferSeq_ = 0x80000000u;
        Unit* u = motionOrder[i];
        if (u->isPod && u->commands.empty() && !u->dead) IssuePodAssist(*this, u);
        if (u->destroyQueued) continue;
        if (u->isFactoryBuilder) ValidateFactoryCommandQueue(*this, u);
      }
      deferring_ = false;
      RunDeferredScriptCalls();
    }
    // (the units' additions to their armies, unit by unit in creation order, after the phase's commit: step 4.5)
    SumUnitEconomy();
  }
  threads_->WakeSignalled();
  // transport cargo follows its attach bone (Entity::TaskTick: after the parents moved)
  cargoFollowTick = tick_;
  if (anyAttached) {
    AttachedUnitsTick(*this);
    anyAttached = false;
    for (size_t i = 0; i < units_.size(); ++i) {
      Unit* u = units_[i];
      if (u->destroyQueued || !u->transportedBy) continue;
      anyAttached = true;
      if (u->parentId && u->attachFull) {
        PoseAdvance(u);
        UnitAimTick(*this, u);
      }
    }
  }
  // plain entities attached to a bone (Entity:AttachTo / AttachBoneTo) take its transform now, after the units
  // moved; a unit hanging on one read it before this, so it is a tick behind
  if (!attachedEntities.empty()) {
    size_t keep = 0;
    for (size_t i = 0; i < attachedEntities.size(); ++i) {
      Entity* e = FindEntity(attachedEntities[i]);
      if (!e || e->destroyQueued || !e->attachParent) continue;
      Entity* p = FindEntity(e->attachParent);
      if (!p || p->destroyQueued) continue;
      HoldShape(e);
      BoneWorld(p, e->attachBone, &e->position, &e->orientation);
      NotePropTouched(e);  // (the sync point's reclaim copy: a prop that hangs on something moves with it)
      if (p->kind == Entity::Kind::Projectile) {
        // On a shell (FAF's torpedo decoy and missile flare ride on one): the shell's transform as the beat began
        // (what is committed; its step of this beat is not), and bone -1 is its centre, half its SizeY above its
        // origin. Seen in the original's shell lines: two torpedoes turn onto their decoys in the beat they come
        // within the decoy's radius of where its shell was two beats before, measured from that centre.
        e->position = p->shapeHeld ? p->shapePos : p->position;
        e->orientation = p->shapeHeld ? p->shapeOri : p->orientation;
        if (e->attachBone == -1 && p->blueprint) e->position = vm::Add(e->position, vm::RotateM(e->orientation, p->bpCenter));
      }
      // bone -1 of a unit is half its SizeY straight above its origin, in the world's axes (Unit::GetBoneWorldTransform
      // 0x6aa637): a shield bubble hangs on that (seen in the original: a Fatboy's shield centre is 1.5 above its
      // origin before the ShieldVerticalOffset)
      if (e->attachBone == -1 && p->kind == Entity::Kind::Unit)
        e->position = UnitBoneMinus1(*static_cast<const Unit*>(p), e->position);
      // Entity:SetParentOffset 0x68c330: its transform relative to the bone (entity+0x19c: no rotation, the vector)
      if (e->attachOffset.x != 0 || e->attachOffset.y != 0 || e->attachOffset.z != 0)
        e->position = vm::Add(e->position, vm::RotateM(e->orientation, e->attachOffset));
      // Entity::TaskTick 0x679c40 takes it through CalculateAttachedTransform 0x67a020, whose last step is the
      // quaternion's normalise 0x4edaa0 (0x67a08f; the position was turned with the quaternion before it), as for an
      // attached unit (AttachedTransform) and a beam. Seen: Naval 169, FAF's external factory chain on the Cybran
      // carrier 0x32 (defaultcomponents.lua 891-903: a plain Entity on the carrier's bone, the anchor unit ZXA0003
      // 0x33 on it at -1, the factory urs0303ef 0x34 on that): the carrier turns and both units' orientation was one
      // float step off the original's from then on (y 0.15643461 for 0.156434625), the plain entity having taken the
      // bone's quaternion unnormalised.
      e->orientation = vm::NormalizeQuatExe(e->orientation);
      attachedEntities[keep++] = attachedEntities[i];
    }
    attachedEntities.resize(keep);
  }
  MotorsTick(*this);  // the entity stage: props with a motor (falling trees, sinking)
  phases.Lap(PhaseTimer::kEntityPass);
  MOHO_LAP(lap, "anim");
  AnimTick(*this);
  threads_->WakeSignalled();
  gridDirty_ = true;
  phases.Lap(PhaseTimer::kAnim);
  MOHO_LAP(lap, "projectiles");
  // Projectiles move after every task stage (Sim::AdvanceBeat runs the three task stages first), so a shot
  // moves in the beat it was fired, and Lua sees the move next beat.
  {
    std::optional<wtrap::Phase> trapShells;  // (MOHO64_PAR_WRITETRAP: the shells' steps after the pass)
    if (wtrap::On()) trapShells.emplace(tick_, "shells");
    // A unit made while the entity stage runs (a shell's OnImpact, CreateUnitHPR from a death) gets its entity task
    // thread in stage sim+0x930 (Entity::StandardInit 0x678466..0x678477), linked at the run list's end, and the stage
    // runs its run list until it is empty (CTaskStage 0x409ac0: 0x409af8 takes the head, 0x409b2b runs it, 0x409b78
    // ends only on an empty list): the unit takes its first turn in that same pass, after everything made before it,
    // shells included. Ours took it a beat later. Seen: m_sernav1 (weapons range) 1445, a BlackOps SeraDreadCannon01
    // shell's OnImpact makes the energy being BSL0404 (SeraDreadCannon01_script.lua 33); the original's recording has
    // it hovering in that beat (ms 0.1, y 18, moved 0.009) with its two wobble draws (CalcMoveHover 0x6c2d07 /
    // 0x6c2d5c) right after the shell's Lua Random; ours stood it still until 1446 and the streams parted there.
    size_t madeAt = 0;
    auto unitsMadeBefore = [&](uint32_t handle) {
      while (madeAt < madeInEntityPass_.size() && madeInEntityPass_[madeAt]->handle < handle) {
        Unit* u = madeInEntityPass_[madeAt++];
        if (u->lastPosTick == tick_) continue;  // (had its turn: a unit of the pass sent to its end)
        motionOrder.push_back(u);
        Quat prevOri;
        int how = turnMotion(motionOrder.size() - 1, &prevOri);
        if (how == kTurnReordered) how = turnMotion(motionOrder.size() - 1, &prevOri);  // (its turn at the new end)
        if (how == kTurnReordered) continue;
        if (how == kTurnMoved) {
          if (order == SimOrder::kParallel && !u->aimControllers.empty()) AimTargetsAhead(*this, u);
          turnPose(u, prevOri);
        }
        turnEconomy(u, how);
      }
    };
    // (ProjectilesTick, with the units made in the pass; a shell such a unit makes in its turn steps after it)
    for (size_t i = 0;;) {
      if (i < projectiles.size()) {
        unitsMadeBefore(projectiles[i]->handle);
        plainBefore(projectiles[i]->handle);
        ProjectileStep(*this, projectiles[i++]);
        continue;
      }
      plainBefore(0xffffffffu);
      unitsMadeBefore(0xffffffffu);
      if (i == projectiles.size()) break;
    }
    entityPassOpen_ = false;
    if (order == SimOrder::kParallel) SumUnitEconomy();  // (their additions, as after phase D)
  }
  // A unit that hangs on a shell (a wreck on FAF's sinker) takes the shell's layer (0x6ba1ad), and it does so
  // after the shell's step of this beat: a unit attached to a parent that has not had its turn takes its own turn
  // behind the parent's (Entity::TaskTick 0x679c40), and a layer is no committed value. The layer is read from
  // where the shell is: above the water Air, else Water. (Ours keeps a projectile's own layer from where it was
  // made until it crosses the surface in flight; the sinker is made beats before it is warped under the wreck.
  // Seen: a ship's wreck taken 0.022 above the water goes to Air in the beat it is attached and back to Water in
  // the beat the sinker goes under; an aircraft's wreck lying on the surface stays in Water.)
  if (map_ && map_->hasWater)
    for (size_t i = 0; i < units_.size(); ++i) {
      Unit* u = units_[i];
      // The copy is the motion's (state Attached), and a unit still being built has no motion step: MotionTick
      // 0x6b9d10 asks IsBeingBuilt (vt+0x34, 0x6b9d21..0x6b9d2c) first and returns (0x6ba1ca; only a Sub-layer one
      // gets its motion state set to 1 there). Seen: MP1 12626, army 4's engineer 0x40012e (xsl0105), killed at 91 %
      // in its naval factory at 12614, is taken by FAF's sinker (made 0.07 above the water, so in Air) and stays in
      // Water in the original; ours put it in Air until the sinker went under at 12632.
      if (u->destroyQueued || !u->parentId || u->beingBuilt) continue;
      // ... and a unit of MotionType None has no motion at all: Unit::Unit makes a CUnitMotion only for bp+0x290 in
      // 1..8 (0x6a5d9f..0x6a5dab), so nothing copies the shell's layer to it. Seen (weapons range, scene cybnav, cell
      // 4): the HARMS xrb2309 (a structure, BuildOnLayerCaps Sub only) hangs itself on a sinker shell made at the
      // water's surface and rides it down; the original's stays in Sub from its creation on, ours went to Water in
      // its first beat, and its one weapon (FireTargetLayerCapsTable: the row Sub only) never fired.
      if (!u->motion.bp || !u->motion.bp->mobile()) continue;
      const Entity* p = FindEntity(u->parentId);
      if (!p || p->destroyQueued || p->kind != Entity::Kind::Projectile) continue;
      const char* pl = p->position.y > map_->waterElevation ? "Air" : "Water";
      if (u->layer != pl) SetAttachedUnitLayer(*this, u, pl);
    }
  phases.Lap(PhaseTimer::kProjectiles);
  MOHO_LAP(lap, "recon");
  ReconBeat(*this);  // army (tick % armies) updates its blips
  phases.Lap(PhaseTimer::kRecon);
  MOHO_LAP(lap, "formations");  // (the effects, then the formation DB: PhaseTimer's "formations")
  EffectsTick(*this);  // step 11: the effect manager (sim+0x8c0 vt+0x34, 0x74a1ab), before the formation DB
  if (order == SimOrder::kParallel) {
    FormationsTickParallel(*this);  // (the block below with the formations' updates on the pool: formation.cpp)
  } else {
    // Step 11 (the formation DB) runs before step 13 (Entity::AdvanceCoords): motion only wrote each entity's
    // PENDING transform, so the formation update still sees every unit where it stood before this beat's
    // motion (the oracle recorder: the original's slot point at tick t = ours at t-1 with post-motion positions).
    std::vector<std::pair<Vec3, Quat>> moved;
    std::vector<Unit*> who;
    for (Unit* u : units_)
      if (u->lastPosTick == tick_ && !u->destroyQueued) {
        who.push_back(u);
        moved.emplace_back(u->position, u->orientation);
        u->position = u->lastPosition;
        u->orientation = u->lastOrientation;
      }
    FormationsTick(*this);  // step 11: the formation DB
    for (size_t i = 0; i < who.size(); ++i) {
      who[i]->position = moved[i].first;
      who[i]->orientation = moved[i].second;
    }
  }
  phases.Lap(PhaseTimer::kFormations);
  MOHO_LAP(lap, "killcleanup");
  KillCleanupTick(*this);
  phases.Lap(PhaseTimer::kKillCleanup);
  MOHO_LAP(lap, "advancecoords");
  {
    MOHO_ZONE("advancecoords: commit loops");
    // step 13: previous = committed = pending. (Parallel order, step 5.6: each unit's and shell's own fields, on the
    // worker pool from kParCommitMin items; the same values in any order.)
    constexpr size_t kParCommitMin = 4096;
    const uint32_t now = tick();
    auto unitsPart = [this](size_t b, size_t e, int) {
      for (size_t i = b; i < e; ++i) units_[i]->motion.velCommitted = units_[i]->motion.lastMove;
    };
    // (the same for a shell that did not move in this beat, its impact beat for one: its velocity, committed -
    // previous, is zero from here on; seen in the original's per-beat shell log)
    auto shellsPart = [this, now](size_t b, size_t e, int) {
      for (size_t i = b; i < e; ++i)
        if (projectiles[i]->lastMoveTick != now) projectiles[i]->prevPos = projectiles[i]->position;
    };
    // (vt+0x84: the collision shapes follow; an entity is on the held list once)
    auto heldPart = [this](size_t b, size_t e, int) {
      for (size_t i = b; i < e; ++i) heldShapes_[i]->shapeHeld = false;
    };
    if (order == SimOrder::kParallel && units_.size() + projectiles.size() >= kParCommitMin) {
      // (units and held shapes in one call: the held list's entities are units, shells and others, each its own flag)
      const size_t nu = units_.size(), nh = heldShapes_.size();
      workers_->ParallelFor("advancecoords: commit", nu + nh, 1024, [&](size_t b, size_t e, int w) {
        if (b < nu) unitsPart(b, std::min(e, nu), w);
        if (e > nu) heldPart(std::max(b, nu) - nu, e - nu, w);
      });
      shellsPart(0, projectiles.size(), 0);
    } else {
      unitsPart(0, units_.size(), 0);
      shellsPart(0, projectiles.size(), 0);
      heldPart(0, heldShapes_.size(), 0);
    }
    coordsPending = false;
    heldShapes_.clear();
  }
  GridAdvanceCoords(*this);    // step 13: moved units take their (widened) cells in the entity grid
  MotorsAdvanceCoords(*this);  // and moved props theirs
  AdvanceIntelCoords(*this);  // moved intel sources move their circles
  phases.Lap(PhaseTimer::kAdvanceCoords);
  MOHO_LAP(lap, "destroy+sync");
  ProcessDestroyQueue();
  EffectsEndOfBeat(*this);  // steps 16-17: the destroyed effects and the expired decals are deleted
  // AdvanceBeat step 19 (0x74a5cc..0x74a5f2), the beat's last work, before Sim::Sync: on every game tick that is a
  // multiple of 70, lua_setgcthreshold(L, 0) (0x90d670), so a full collection (luaC_collectgarbage 0x915d90) unless
  // the GC lock G+0x28 is held (only debug commands and save loading take it). It runs on paused beats too, whose tick
  // does not move. Nearly all of the original's collections are these (FINDINGS 2026-10-08: the threshold is twice
  // the heap afterwards, and 70 ticks never double it). The incremental collector (lgcinc.c) steps here instead.
  // Seen (oracle probe e1_mp2_10645, 2026-10-24): in MP2 the order of the energy manager's weak-table walk at 10505
  // follows when the collector last ran; at 10645 two shields' meshes take their entity ids in that order. The
  // original attaches 0x50100053 to 0x100170 and 0x50100054 to 0x100196; without this step ours had them the other
  // way round, with it ours matches.
  CollectorStep();
  QueueLateDestroys();
  ApplyFocusArmy();  // Sim::Sync's start: a requested focus army, NoteFocusArmyChanged
  UpdateIdPools();  // EntityDb::Purge (Sim::Sync)
  SyncStep(collectSync);
  singleStep = false;  // step 14 (sim+0x8e4 = 0)
  frozen = endGame;    // Sync copies sim+0x8dc to sim+0x8dd
  if (collectPropsSeen) {  // (view-side, reads only: the wrecks' seen sets, sim/sim_view.h PropsSeen)
    MOHO_ZONE("props seen");
    PropsSeenBeat();
  }
  if (keepSnapshots) {  // (sim/sim_snapshot.h: the sync point's copies, reads only)
    MOHO_ZONE("sync snapshots");
    snapshots_->Update(*this);
  }
  phases.Lap(PhaseTimer::kDestroySync);
  lap.End();
  if (trace::Connected()) {  // the profiler build, while a viewer is connected: the counts over time (reads only)
    size_t heap = 0, threshold = 0;
    lua_gpg_gcbytes(state_->L(), &heap, &threshold);
    MOHO_PLOT_F("Lua heap MB", static_cast<double>(heap) / (1024.0 * 1024.0));
    MOHO_PLOT("units", units_.size());
    MOHO_PLOT("projectiles", projectiles.size());
    MOHO_PLOT("props", props.size());
    MOHO_PLOT("entities", units_.size() + projectiles.size() + props.size() + shields.size() + beams.size() + scriptEntities.size());
    MOHO_PLOT("script threads", threads_->Count());
  }
  {  // MOHO64_VERIFY_LAYER (units.h LayerString): the counts at exit
    static struct LayerVerifyReport {
      ~LayerVerifyReport() {
        if (g_verifyLayer)
          std::fprintf(stderr, "moho64 verify layer: checked %llu, mismatches %llu\n",
                       static_cast<unsigned long long>(g_layerChecked.load()),
                       static_cast<unsigned long long>(g_layerMismatches.load()));
      }
    } report;
  }
  {  // MOHO64_VERIFY_STATES=1: every unit's state bits against its set of names (units.h UnitStateSet::BitsAgree);
     // a difference stops the program. The count of checks goes to stderr at exit.
    static const bool verify = getenv("MOHO64_VERIFY_STATES") != nullptr;
    if (verify) {
      static struct Count {
        uint64_t n = 0;
        ~Count() { std::fprintf(stderr, "moho64 verify states: %llu units checked, all agree\n", static_cast<unsigned long long>(n)); }
      } count;
      for (const Unit* u : units()) {
        ++count.n;
        if (!u->unitStates.BitsAgree()) {
          std::fprintf(stderr, "moho64 verify states: tick %u unit 0x%x: the bits differ from the set\n", tick_, u->id);
          std::abort();
        }
      }
    }
  }
  phases.EndTick(tick_);
  if (orderLatency) orderLatency->Beat(*this);  // (MOHO64_PROFILE only: made by ProfileTrackOrder)
  phases.Report(tick_);
  static const int ownedEvery = getenv("MOHO64_DEBUG_OWNED") ? std::max(1, atoi(getenv("MOHO64_DEBUG_OWNED"))) : 0;
  if (ownedEvery && tick_ % static_cast<uint32_t>(ownedEvery) == 0) ReportOwned("now");  // (measuring only)
  static const bool stats = getenv("MOHO64_STATS") != nullptr;
  if (stats && tick_ % 600 == 0) {  // a quick health line per game minute
    int n = 0, air = 0, flying = 0, dead = 0;
    for (Unit* u : units_) {
      if (u->destroyQueued) continue;
      ++n;
      if (u->dead) ++dead;
      if (u->motion.bp && u->motion.bp->motionType == kMotionAir) {
        ++air;
        if (u->layer == "Air") ++flying;
      }
    }
    size_t things = 0, fxLive = 0, decals = 0, heap = 0, threshold = 0;
    EffectObjectCounts(*this, &things, &fxLive, &decals);
    lua_gpg_gcbytes(state_->L(), &heap, &threshold);
    Logf(LogLevel::Info, "moho64 stats tick %u: units %d (aircraft %d, flying %d, dying %d), created %d, projectiles %zu; "
         "lua heap %zu KB (collector threshold %zu KB), effect/decal/manipulator objects %zu (effects %zu, decals to expire %zu)",
         tick_, n, air, flying, dead, unitsCreated, projectiles.size(), heap >> 10, threshold >> 10, things, fxLive, decals);
    {
      GcTimes& g = g_gcTimes;
      Logf(LogLevel::Info, "moho64 stats tick %u: collector at the beat's end: longest %.2f ms (last 600 beats) / %.2f ms (all), "
           "mean %.3f ms, beats over 2/5/10/20/50 ms: %llu/%llu/%llu/%llu/%llu", tick_, g.max600, g.maxAll,
           g.n ? g.sum / static_cast<double>(g.n) : 0.0, (unsigned long long)g.over[0], (unsigned long long)g.over[1],
           (unsigned long long)g.over[2], (unsigned long long)g.over[3], (unsigned long long)g.over[4]);
      g.max600 = 0;
    }
    lua_GCStats gs;
    lua_gpg_gcstats(state_->L(), &gs);
    if (gs.incremental)
      Logf(LogLevel::Info, "moho64 stats tick %u: incremental collector: objects %zu (alive after the last cycle %zu), "
           "cycles %zu, last step %zu units (largest %zu), last atomic %zu units (largest %zu; of it re-graying %zu units "
           "for %zu written tables, largest %zu / %zu), verify failures %zu",
           tick_, gs.objects, gs.estimate, gs.cycles, gs.lastunits, gs.maxunits, gs.lastatomic, gs.maxatomic,
           gs.lastregray, gs.lastrebacks, gs.maxregray, gs.maxrebacks, gs.verifyfails);
  }
  // (the log's count again, with the tick the game has now: what comes between this beat and the next, an order the
  // host applies there, is counted at the coming beat's tick, not at this beat's start's)
  LogSetGameTick(static_cast<int>(tick_));
}

std::vector<std::pair<const char*, double>> Sim::LastBeatStages() const {
  std::vector<std::pair<const char*, double>> v;
  if (!phaseTimer || !(phaseTimer->on || phaseTimer->light)) return v;
  for (int i = 0; i < PhaseTimer::kN; ++i)
    if (phaseTimer->lastBeatMs[i] > 0) v.emplace_back(phaseTimer->names[i], phaseTimer->lastBeatMs[i]);
  std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  return v;
}

void Sim::ProfileTrackOrder(const std::vector<uint32_t>& ids, const std::string& what) {
  if (!prof::On()) return;
  if (!orderLatency) orderLatency = std::make_shared<OrderLatency>();
  orderLatency->Start(tick_, ids, what);
}

// EntityDB::DoReserveId 0x684480: the lowest free serial, else a new one
uint32_t Sim::ReserveId(Army* army, uint32_t family) {
  uint32_t a = army ? static_cast<uint32_t>(army->index - 1) : 0xffu;
  uint32_t key = ((family << 8) | a) << 20;
  IdPool& p = idPools_[key];
  uint32_t s;
  if (!p.free.empty()) {
    s = *p.free.begin();
    p.free.erase(p.free.begin());
  } else {
    s = p.next++;
  }
  return key | s;
}
// EntityDB::ReleaseId 0x684690: into the newest quarantine slot
void Sim::ReleaseId(uint32_t id) {
  auto it = idPools_.find(id & 0xFFF00000u);
  if (it == idPools_.end()) return;
  IdPool& p = it->second;
  p.ring[(p.tail + 99) % 100].push_back(id & 0xFFFFFu);
}
// IdPool::Update 0x403a30, once per beat (EntityDb::Purge), and then the command database's (CCommandDb::
// PublishSyncData 0x6e0f50, called by Sim::Sync at 0x747b0c after the purge 0x747af9; commands.h CommandIdPool)
void Sim::UpdateIdPools() {
  MOHO_ZONE("sync: id pools");
  // the emptied commands go first (RefreshPublishedCommandEvent's deletions, 0x6e0fa9, come before IdPool::Update
  // 0x6e0fff): an engine id's release lands in the same ring slot as before
  commandsEmptied.clear();
  commandIds->Update();
  // (an order that is gone leaves its entry, and with it the order's memory: taken out now and then)
  if (tick_ % 600 == 0) {
    for (auto it = commandsById.begin(); it != commandsById.end();) it = it->second.expired() ? commandsById.erase(it) : std::next(it);
    // (the players' orders the same; their entries stay, empty: the fingerprint counts them)
    for (auto& [id, order] : streamCommands)
      if (order.expired()) order.reset();
  }
  for (auto& [key, p] : idPools_) {
    if ((p.tail + 1) % 100 == p.head) {
      for (uint32_t s : p.ring[p.head]) p.free.insert(s);
      p.ring[p.head].clear();
      while (p.next > 0 && p.free.count(p.next - 1)) {
        p.free.erase(p.next - 1);
        --p.next;
      }
      p.head = (p.head + 1) % 100;
    }
    p.ring[p.tail].clear();
    p.tail = (p.tail + 1) % 100;
  }
}

void Sim::RebuildPropGrid() {
  const simheap::InGame inGame(this);  // (a host's question may be the first: a saved game holds this grid)
  if (gridW_ == 0) RebuildUnitGrid();
  propGrid_.assign(static_cast<size_t>(gridW_) * gridH_, {});
  for (Prop* p : props) {
    if (p->destroyQueued) continue;
    int cx = std::clamp(static_cast<int>(p->position.x) >> 4, 0, gridW_ - 1);
    int cz = std::clamp(static_cast<int>(p->position.z) >> 4, 0, gridH_ - 1);
    propGrid_[static_cast<size_t>(cz) * gridW_ + cx].push_back(p);
  }
  propGridDirty_ = false;
}

EntityGrid& Sim::entityGrid() {
  if (!egrid_) {
    const simheap::InGame inGame(this);  // (as RebuildPropGrid)
    egrid_ = std::make_unique<EntityGrid>();
    egrid_->SetCanonical(order == SimOrder::kParallel);
    egrid_->SetCapped(fixes);
  }
  if (!egrid_->ready() && map_) {
    const simheap::InGame inGame(this);
    egrid_->Init(map_->width(), map_->height());
  }
  return *egrid_;
}

Navigation& Sim::navigation() {
  if (!nav_) {
    const simheap::InGame inGame(this);  // (as RebuildPropGrid)
    nav_ = std::make_unique<Navigation>(map_.get());
    nav_->SetWorkers(workers_.get());  // (a new path grid builds in bands on the pool)
    // blocking terrain types (TerrainTypes.lua: Blocking = true)
    lua_State* L = state_->L();
    int top = lua_gettop(L);
    PushTerrainTypes(L);
    if (lua_istable(L, -1)) {
      lua_pushnil(L);
      while (lua_next(L, -2) != 0) {
        if (lua_isnumber(L, -2) && lua_istable(L, -1)) {
          lua_pushstring(L, "Blocking");
          lua_rawget(L, -2);
          if (lua_toboolean(L, -1)) nav_->SetBlockingTerrainType(static_cast<int>(lua_tonumber(L, -3)), true);
          lua_pop(L, 1);
        }
        lua_pop(L, 1);
      }
    }
    lua_settop(L, top);
  }
  return *nav_;
}

}  // namespace moho
