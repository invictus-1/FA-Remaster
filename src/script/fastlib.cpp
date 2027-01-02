// The engine's own generic Lua helpers, the global table `Remastered` (script/fastlib.h).
//
// Each function does what a few lines of plain Lua would do, with the same answers: it reads tables raw or through
// lua_gettable exactly where the Lua would, does float arithmetic in the VM's own type and order (lua_Number is
// float; the build has -ffp-contract=off), makes no Lua object, calls no script and no Random. They exist only
// because a Lua function call costs ~90 ns in this VM and a C call ~30 ns.
#include "script/fastlib.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

extern "C" {
#include "lobject.h"
#include "lstate.h"
}

namespace moho {
namespace {

// What a script function does, as 16 hex digits: its instructions, its constants, its upvalues' names and the functions
// made inside it, not its file or its lines. A script that stands in for another's function (data/fixes/hook) asks with
// it whether that function is still the one it was written for, so that one changed by a game update or a mod is left
// to run as it is.
struct CodeSum {
  uint64_t h = 1469598103934665603ull;  // (FNV-1a)
  void Bytes(const void* p, size_t n) {
    const unsigned char* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
  void Int(uint32_t v) { Bytes(&v, sizeof v); }
  void String(const TString* t) {
    Int(static_cast<uint32_t>(t->tsv.len));
    Bytes(getstr(t), t->tsv.len);
  }
  void Function(const Proto* p) {
    Int(p->numparams), Int(p->is_vararg), Int(p->nups);
    Int(static_cast<uint32_t>(p->sizecode));
    for (int i = 0; i < p->sizecode; ++i) Int(static_cast<uint32_t>(p->code[i]));
    Int(static_cast<uint32_t>(p->sizek));
    for (int i = 0; i < p->sizek; ++i) {
      const TObject* o = &p->k[i];
      Int(static_cast<uint32_t>(ttype(o)));
      if (ttisstring(o)) String(tsvalue(o));
      else if (ttisnumber(o)) {
        const lua_Number n = nvalue(o);
        Bytes(&n, sizeof n);
      }
    }
    Int(static_cast<uint32_t>(p->sizeupvalues));
    for (int i = 0; i < p->sizeupvalues; ++i) String(p->upvalues[i]);
    Int(static_cast<uint32_t>(p->sizep));
    for (int i = 0; i < p->sizep; ++i) Function(p->p[i]);
  }
};

// Remastered.CodeOf(f): that text; nil for anything that is not a function written in Lua.
int l_CodeOf(lua_State* L) {
  if (lua_type(L, 1) != LUA_TFUNCTION || lua_iscfunction(L, 1)) {
    lua_pushnil(L);
    return 1;
  }
  CodeSum sum;
  sum.Function(static_cast<const Closure*>(lua_topointer(L, 1))->l.p);
  char text[20];
  std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(sum.h));
  lua_pushstring(L, text);
  return 1;
}

// Is the table at `t` deep-empty: no entry, or every value a table that is deep-empty one level further down; a
// table that is not empty at `level` >= `maxLevel` counts as not empty. (`level` is checked only for a table with an
// entry, after that test.) Values in lua_next order; the answer is the AND over them, so the order cannot change it.
bool TableDeepEmpty(lua_State* L, int t, bool haveLevel, lua_Number level, lua_Number maxLevel) {
  luaL_checkstack(L, 4, "too many arguments");
  lua_pushnil(L);
  if (!lua_next(L, t)) return true;  // (lua_next popped the key and pushed nothing)
  if (haveLevel && maxLevel <= level) {  // (the VM's `level >= maxLevel` for numbers: OP_LE maxLevel <= level)
    lua_pop(L, 2);
    return false;
  }
  const lua_Number next = (haveLevel ? level : 0) + 1;  // (`(level or 0) + 1`, a float add as the VM's)
  for (;;) {
    if (lua_type(L, -1) != LUA_TTABLE || !TableDeepEmpty(L, lua_gettop(L), true, next, maxLevel)) {
      lua_pop(L, 2);
      return false;
    }
    lua_pop(L, 1);  // the value; the key stays for lua_next
    if (!lua_next(L, t)) return true;
  }
}

// The closure MakeDeepEmptyCheck returns: f(value, nonTableResult, level).
//   value a table: TableDeepEmpty, level nil / false meaning none (any other value that is not a number is compared
//   with maxLevel as the VM compares, which raises its error);
//   value nil (or none): true; any other value: nonTableResult itself when it is not nil, else true.
int l_DeepEmpty(lua_State* L) {
  if (lua_type(L, 1) != LUA_TTABLE) {
    // (an argument the caller did not pass counts as nil, as for the Lua function: lua_isnoneornil. lua_isnil is
    // false for one not passed, and IsTableEmpty(IsTableEmpty(t)) then gave nil, not true: b8 beat 3798)
    if (lua_isnoneornil(L, 1) || lua_isnoneornil(L, 2)) lua_pushboolean(L, 1);
    else lua_pushvalue(L, 2);
    return 1;
  }
  const lua_Number maxLevel = lua_tonumber(L, lua_upvalueindex(1));
  bool haveLevel = lua_toboolean(L, 3) != 0;
  lua_Number level = 0;
  if (haveLevel) {
    if (lua_type(L, 3) == LUA_TNUMBER) {
      level = lua_tonumber(L, 3);
    } else {
      // Not reached by any caller known: the VM's `level >= maxLevel` on a non-number errors ("attempt to compare
      // ..."), but only once the table is known to have an entry.
      lua_pushnil(L);
      if (lua_next(L, 1)) {
        lua_pop(L, 2);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushvalue(L, 3);
        lua_lessthan(L, -2, -1);  // raises for a string / table / ... as the comparison would
        lua_pop(L, 2);
      }
      haveLevel = false;  // (an empty table: true, the level never looked at)
    }
  }
  lua_pushboolean(L, TableDeepEmpty(L, 1, haveLevel, level, maxLevel));
  return 1;
}

// Remastered.MakeDeepEmptyCheck(maxLevel): the deep-empty check above as a C closure over maxLevel.
int l_MakeDeepEmptyCheck(lua_State* L) {
  lua_pushnumber(L, luaL_checknumber(L, 1));
  lua_pushcclosure(L, l_DeepEmpty, 1);
  return 1;
}

// Remastered.Noop(...): does nothing and returns nothing (for a script function that, as things stand, would do
// nothing: a C call costs a third of a Lua one).
int l_Noop(lua_State*) { return 0; }

// Remastered.VDist2Pos(a, b): VDist2(a[1], a[3], b[1], b[3]). The four reads in that order through lua_gettable
// (metamethods and the error for indexing a non-table as the VM's), each value taken as VDist2 takes it
// (luaL_checknumber: a numeric string converts, anything else is VDist2's argument error), VDist2's own arithmetic.
int l_VDist2Pos(lua_State* L) {
  lua_settop(L, 2);
  lua_pushnumber(L, 1);
  lua_gettable(L, 1);
  lua_pushnumber(L, 3);
  lua_gettable(L, 1);
  lua_pushnumber(L, 1);
  lua_gettable(L, 2);
  lua_pushnumber(L, 3);
  lua_gettable(L, 2);
  const lua_Number x1 = luaL_checknumber(L, 3), y1 = luaL_checknumber(L, 4);
  const lua_Number x2 = luaL_checknumber(L, 5), y2 = luaL_checknumber(L, 6);
  lua_pushnumber(L, VDist2Of(x1, y1, x2, y2));
  return 1;
}

// --- From FAF's /lua/sim/NavGenerator.lua (gamedata lua.nx2), whose header says, and which applies to the two
// --- functions l_NavGridLeafXZ follows:
//
// Copyright (c) 2022  Willem 'Jip' Wijnia
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// The leaf of a navigational grid at a point: FAF's navigational mesh (Jip's /lua/sim/navgenerator.lua, MIT), its
// NavGrid.FindLeafXZ(self, x, z) and the CompressedLabelTree.FindLeafXZ(self, bx, bz, size, x, z) it ends in, as
// those two Lua functions do it:
//   grid:  if x > 0 and z > 0 then size = self.TreeSize; trees = self.Trees; bx = floor(x / size); bz = floor(z /
//          size); labelTree = trees[bz][bx]; if labelTree then return labelTree:FindLeafXZ(bx * size, bz * size, size,
//          x, z) end end; return nil
//   tree:  if x < bx or bx + size < x or z < bz or bz + size < z then return nil end; a descent from instance =
//          self[1] while type(instance) ~= 'table': hc = 0.5 * hc; hx = iox + hc; hz = ioz + hc; then self[instance],
//          self[instance + 1] (iox = hx), self[instance + 2] (ioz = hz) or self[instance + 3] (both) by lz < hz and
//          lx < hx; the leaf (or whatever non-number ends the walk) is the answer.
// Every read goes through lua_gettable where the Lua indexes (metamethods, and the GPG default metatables of nil and
// numbers, as the VM's); float arithmetic in the VM's type and order. Wherever the Lua would do something else (a
// coordinate, TreeSize or tree slot that is not a number, a tree whose FindLeafXZ is not the one given, a `type'
// that is not the base library's in the tree function's environment), the Lua function itself is called with the
// same arguments, so its answer and its error are the Lua's own (the reads have no side effects to repeat).
// Upvalues: 1 the Lua NavGrid.FindLeafXZ, 2 the Lua CompressedLabelTree.FindLeafXZ, 3 the base library's `type'.
int l_NavGridLeafXZ(lua_State* L) {
  lua_settop(L, 3);
  const auto callLua = [L](int fn, int first, int n) {  // fn(args first..first+n-1): its results (one) are the answer
    lua_pushvalue(L, lua_upvalueindex(fn));
    for (int i = 0; i < n; ++i) lua_pushvalue(L, first + i);
    lua_call(L, n, 1);
    return 1;
  };
  if (lua_type(L, 2) != LUA_TNUMBER || lua_type(L, 3) != LUA_TNUMBER) return callLua(1, 1, 3);
  const lua_Number x = lua_tonumber(L, 2), z = lua_tonumber(L, 3);
  if (!(0 < x) || !(0 < z)) {  // (`x > 0 and z > 0': OP_LT 0 < x, then 0 < z)
    lua_pushnil(L);
    return 1;
  }
  lua_pushstring(L, "TreeSize");
  lua_gettable(L, 1);  // 4: size
  lua_pushstring(L, "Trees");
  lua_gettable(L, 1);  // 5: trees
  if (lua_type(L, 4) != LUA_TNUMBER) {
    lua_settop(L, 3);
    return callLua(1, 1, 3);
  }
  const lua_Number size = lua_tonumber(L, 4);
  const lua_Number bx = static_cast<lua_Number>(std::floor(x / size));  // (MathFloor = math.floor: floor of the float)
  const lua_Number bz = static_cast<lua_Number>(std::floor(z / size));
  lua_pushnumber(L, bz);
  lua_gettable(L, 5);  // 6: trees[bz]
  lua_pushnumber(L, bx);
  lua_gettable(L, 6);  // 7: labelTree
  if (!lua_toboolean(L, 7)) {
    lua_pushnil(L);
    return 1;
  }
  const lua_Number tbx = bx * size, tbz = bz * size;
  lua_pushnumber(L, tbx);  // 8..12: the tree call's arguments after self (bx * size, bz * size, size, x, z)
  lua_pushnumber(L, tbz);
  lua_pushnumber(L, size);
  lua_pushnumber(L, x);
  lua_pushnumber(L, z);
  lua_pushstring(L, "FindLeafXZ");
  lua_gettable(L, 7);  // 13: labelTree.FindLeafXZ (the `:' call's method)
  const bool ownTree = lua_rawequal(L, 13, lua_upvalueindex(2)) && lua_type(L, 7) == LUA_TTABLE;
  if (ownTree) {  // the tree function's own `type' (its environment's global, read at each call)
    lua_getfenv(L, lua_upvalueindex(2));
    lua_pushstring(L, "type");
    lua_gettable(L, -2);
    const bool baseType = lua_rawequal(L, -1, lua_upvalueindex(3)) != 0;
    lua_pop(L, 2);
    if (baseType) {
      if (x < tbx || tbx + size < x || z < tbz || tbz + size < z) {
        lua_pushnil(L);
        return 1;
      }
      lua_Number iox = 0, ioz = 0, hc = size;
      const lua_Number lx = x - tbx, lz = z - tbz;
      lua_pushnumber(L, 1);
      lua_gettable(L, 7);  // 14: instance = self[1]
      while (lua_type(L, 14) != LUA_TTABLE) {
        if (lua_type(L, 14) != LUA_TNUMBER) {  // (not a number: the Lua's own walk, from the start, decides)
          lua_pushvalue(L, lua_upvalueindex(2));
          for (int i = 7; i <= 12; ++i) lua_pushvalue(L, i);  // labelTree, bx * size, bz * size, size, x, z
          lua_call(L, 6, 1);
          return 1;
        }
        const lua_Number instance = lua_tonumber(L, 14);
        hc = static_cast<lua_Number>(0.5f) * hc;
        const lua_Number hx = iox + hc, hz = ioz + hc;
        lua_Number key;
        if (lz < hz) {
          if (lx < hx) {
            key = instance;
          } else {
            key = instance + 1;
            iox = hx;
          }
        } else {
          if (lx < hx) {
            key = instance + 2;
            ioz = hz;
          } else {
            key = instance + 3;
            iox = hx;
            ioz = hz;
          }
        }
        lua_pushnumber(L, key);
        lua_gettable(L, 7);
        lua_replace(L, 14);
      }
      return 1;  // the leaf (stack top)
    }
  }
  // labelTree:FindLeafXZ(...) through whatever FindLeafXZ it has: `return' passes its results on
  lua_settop(L, 13);
  lua_insert(L, 7);  // 7: the method, 8: labelTree, 9..13: arguments
  lua_call(L, 6, 1);
  return 1;
}

// Remastered.MakeNavGridLeafXZ(gridFindLeafXZ, treeFindLeafXZ): l_NavGridLeafXZ over FAF's two Lua functions (and the
// base library's `type' as it is now), for a script to put in NavGrid's place.
int l_MakeNavGridLeafXZ(lua_State* L) {
  luaL_checktype(L, 1, LUA_TFUNCTION);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  lua_settop(L, 2);
  lua_pushstring(L, "type");
  lua_rawget(L, LUA_GLOBALSINDEX);
  lua_pushcclosure(L, l_NavGridLeafXZ, 3);
  return 1;
}

// The closure MakeCategoryChain returns: f(site, verify, ops, a, b, c, d, e, f, g, h), a category expression kept per
// call site: the value a ops[1] b ops[2] c ... folded from the left (each step fOp(op, left, right), fOp the script's
// own operator function, upvalue 2), kept under `site` with its operands (upvalue 1: site -> {[1..n] operands,
// [9] value, [10] n}); while the same operands come again (the VM's `==`, lua_equal, for the first n of them, n as kept)
// the kept value is handed back. What a script's
//   local t = cache[site]; if not t then t = {}; cache[site] = t end
//   if t.n and t[1] == a and ... then return t.r end; r = a; for each op: r = fOp(op, r, next operand); keep; return r
// gives, with the same operands and the same answers (`verify`, the script's own test function, is not called here).
int l_CategoryChain(lua_State* L) {
  lua_settop(L, 11);
  size_t len = 0;
  const char* ops = luaL_checklstring(L, 3, &len);
  if (len > 7) return luaL_error(L, "CategoryChain: at most 7 operators");
  lua_pushvalue(L, 1);
  lua_rawget(L, lua_upvalueindex(1));  // 12: the site's table
  if (!lua_istable(L, 12)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, 1);
    lua_pushvalue(L, 12);
    lua_rawset(L, lua_upvalueindex(1));
  }
  lua_rawgeti(L, 12, 10);  // 13: n as kept
  if (lua_type(L, 13) == LUA_TNUMBER) {
    const int n = static_cast<int>(lua_tonumber(L, 13));
    bool same = true;
    for (int i = 1; i <= n && same; ++i) {
      lua_rawgeti(L, 12, i);
      same = lua_equal(L, -1, 3 + i) != 0;
      lua_pop(L, 1);
    }
    if (same) {
      lua_rawgeti(L, 12, 9);
      return 1;
    }
  }
  lua_settop(L, 12);
  const int n = static_cast<int>(len) + 1;
  lua_pushvalue(L, 4);  // 13: r = a
  for (int i = 0; i < static_cast<int>(len); ++i) {
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_pushlstring(L, ops + i, 1);
    lua_pushvalue(L, 13);
    lua_pushvalue(L, 5 + i);
    lua_call(L, 3, 1);
    lua_replace(L, 13);
  }
  for (int i = 1; i <= n; ++i) {
    lua_pushvalue(L, 3 + i);
    lua_rawseti(L, 12, i);
  }
  lua_pushnumber(L, n);
  lua_rawseti(L, 12, 10);
  lua_pushvalue(L, 13);
  lua_rawseti(L, 12, 9);
  lua_settop(L, 13);
  return 1;
}

// Remastered.MakeCategoryChain(fOp): l_CategoryChain over a cache of its own and the script's operator function.
int l_MakeCategoryChain(lua_State* L) {
  luaL_checktype(L, 1, LUA_TFUNCTION);
  lua_newtable(L);
  lua_pushvalue(L, 1);
  lua_pushcclosure(L, l_CategoryChain, 2);
  return 1;
}

// The closure MakeFieldTest returns: f(v), the value of the Lua expression `v and v.f1 and not v.f2 and ...` as a
// boolean (spec "+f1 -f2 ...": + the field must be true, - it must be false or nil), for the script function
// `if v and v.f1 and not(v.f2) ... then return true end return false`. The fields are read in the spec's order through
// lua_gettable (the VM's own indexing: metamethods as `v.f`), stopping at the first that fails, as `and` stops. A v
// that is neither false / nil nor a table goes to the script's own function (upvalue 1), so whatever the VM does
// there (an indexing error, a string's fields) is what that function does.
int l_FieldTest(lua_State* L) {
  lua_settop(L, 1);
  if (!lua_toboolean(L, 1)) {
    lua_pushboolean(L, 0);
    return 1;
  }
  if (!lua_istable(L, 1)) {
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    return 1;
  }
  const char* signs = lua_tostring(L, lua_upvalueindex(2));
  for (int i = 0; signs[i]; ++i) {
    lua_pushvalue(L, lua_upvalueindex(3 + i));
    lua_gettable(L, 1);
    const bool truthy = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    if (truthy != (signs[i] == '+')) {
      lua_pushboolean(L, 0);
      return 1;
    }
  }
  lua_pushboolean(L, 1);
  return 1;
}

// Remastered.MakeFieldTest(spec, fallback): l_FieldTest over the spec's fields (at most 16) and the script's function.
int l_MakeFieldTest(lua_State* L) {
  const char* spec = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  std::string signs;
  std::vector<std::string> names;
  for (const char* p = spec; *p;) {
    while (*p == ' ') ++p;
    if (!*p) break;
    if (*p != '+' && *p != '-') return luaL_error(L, "MakeFieldTest: each field starts with + or -");
    signs += *p++;
    const char* s = p;
    while (*p && *p != ' ') ++p;
    if (p == s) return luaL_error(L, "MakeFieldTest: a field without a name");
    names.emplace_back(s, p);
  }
  if (names.empty() || names.size() > 16) return luaL_error(L, "MakeFieldTest: 1 to 16 fields");
  lua_settop(L, 2);
  lua_pushstring(L, signs.c_str());
  for (const std::string& n : names) lua_pushstring(L, n.c_str());
  lua_pushcclosure(L, l_FieldTest, 2 + static_cast<int>(names.size()));
  return 1;
}

// Remastered.SumCells(grid, cells, f1, f2, f3, most): over the list `cells` of {x, z}, the cells grid[x][z]: the sums of their
// fields f1, f2, f3 (no value: 0) and the largest of their field `most` (0 at least), added in the list's order, as a loop
// in the scripts adds them. Read raw: plain tables of a script's own. nil when something else than that is found: the
// script's own loop then does what it does.
int l_SumCells(lua_State* L) {
  if (!lua_istable(L, 1) || !lua_istable(L, 2)) return 0;
  lua_settop(L, 6);
  lua_Number sum[3] = {0, 0, 0}, most = 0;
  for (int i = 1;; ++i) {
    lua_settop(L, 6);
    lua_rawgeti(L, 2, i);
    if (lua_isnil(L, 7)) {  // (a list without gaps: nothing after its end)
      if (luaL_getn(L, 2) >= i) return 0;
      break;
    }
    if (!lua_istable(L, 7)) return 0;
    lua_rawgeti(L, 7, 1);
    lua_rawget(L, 1);
    if (!lua_istable(L, 8)) return 0;
    lua_rawgeti(L, 7, 2);
    lua_rawget(L, 8);
    if (!lua_istable(L, 9)) return 0;
    for (int f = 0; f < 4; ++f) {
      lua_pushvalue(L, 3 + f);
      lua_rawget(L, 9);
      const int t = lua_type(L, -1);
      if (t != LUA_TNUMBER && (f == 3 || t != LUA_TNIL)) return 0;
      const lua_Number v = t == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
      if (f < 3) sum[f] = sum[f] + v;
      else if (v > most) most = v;
      lua_pop(L, 1);
    }
  }
  for (lua_Number s : sum) lua_pushnumber(L, s);
  lua_pushnumber(L, most);
  return 4;
}

// Remastered.CellValue(pos, kept): the cell of a grid of squares the place `pos` ({x, y, z}) lies in, and what is kept for it.
// kept = {columns, x0, z0, size, table, key, value, table, key, value, ...}: the cell is {floor((x - x0) / size) + 1,
// floor((z - z0) / size) + 1}, its value columns[ix][iz]; each table, key, value is a condition the kept values hold under: that
// table has that value there. Answers ix, iz and the value, or nothing at all when a condition does not hold, no value is
// kept for the cell, or something is no number or no table: the script's own code then does what it does. All is read raw.
int l_CellValue(lua_State* L) {
  if (!lua_istable(L, 1) || !lua_istable(L, 2)) return 0;
  lua_settop(L, 2);
  for (int i = 5;; i += 3) {
    lua_rawgeti(L, 2, i);
    if (lua_isnil(L, 3)) break;
    if (!lua_istable(L, 3)) return 0;
    lua_rawgeti(L, 2, i + 1);
    lua_rawget(L, 3);
    lua_rawgeti(L, 2, i + 2);
    if (!lua_rawequal(L, 4, 5)) return 0;
    lua_settop(L, 2);
  }
  lua_settop(L, 2);
  lua_rawgeti(L, 1, 1);
  lua_rawgeti(L, 1, 3);
  for (int i = 2; i <= 4; ++i) lua_rawgeti(L, 2, i);
  for (int i = 3; i <= 7; ++i)
    if (lua_type(L, i) != LUA_TNUMBER) return 0;
  const lua_Number size = lua_tonumber(L, 7);
  lua_Number cell[2];
  for (int i = 0; i < 2; ++i) {  // (step by step as the script's numbers go)
    lua_Number v = lua_tonumber(L, 3 + i) - lua_tonumber(L, 5 + i);
    v = v / size;
    v = static_cast<lua_Number>(std::floor(v));
    cell[i] = v + 1;
    if (!(cell[i] > -1e6f && cell[i] < 1e6f)) return 0;
  }
  lua_settop(L, 2);
  lua_rawgeti(L, 2, 1);
  if (!lua_istable(L, 3)) return 0;
  lua_rawgeti(L, 3, static_cast<int>(cell[0]));
  if (!lua_istable(L, 4)) return 0;
  lua_rawgeti(L, 4, static_cast<int>(cell[1]));
  if (lua_isnil(L, 5)) return 0;
  lua_pushnumber(L, cell[0]);
  lua_pushnumber(L, cell[1]);
  lua_pushvalue(L, 5);
  return 3;
}

}  // namespace

void RegisterRemasteredLib(lua_State* L) {
  if (const char* e = std::getenv("MOHO64_NO_REMASTERED"); e && e[0] == '1') return;
  lua_pushstring(L, "Remastered");
  lua_newtable(L);
  lua_pushstring(L, "version");
  lua_pushnumber(L, 1);
  lua_rawset(L, -3);
  lua_pushstring(L, "MakeDeepEmptyCheck");
  lua_pushcfunction(L, l_MakeDeepEmptyCheck);
  lua_rawset(L, -3);
  lua_pushstring(L, "CodeOf");
  lua_pushcfunction(L, l_CodeOf);
  lua_rawset(L, -3);
  lua_pushstring(L, "Noop");
  lua_pushcfunction(L, l_Noop);
  lua_rawset(L, -3);
  lua_pushstring(L, "VDist2Pos");
  lua_pushcfunction(L, l_VDist2Pos);
  lua_rawset(L, -3);
  lua_pushstring(L, "MakeNavGridLeafXZ");
  lua_pushcfunction(L, l_MakeNavGridLeafXZ);
  lua_rawset(L, -3);
  lua_pushstring(L, "MakeCategoryChain");
  lua_pushcfunction(L, l_MakeCategoryChain);
  lua_rawset(L, -3);
  lua_pushstring(L, "MakeFieldTest");
  lua_pushcfunction(L, l_MakeFieldTest);
  lua_rawset(L, -3);
  RegisterRemasteredReclaim(L);
  lua_rawset(L, LUA_GLOBALSINDEX);
}

void PushSumCells(lua_State* L) {
  lua_pushstring(L, "SumCells");
  lua_pushcfunction(L, l_SumCells);
  lua_rawset(L, -3);
}
void PushCellValue(lua_State* L) {
  lua_pushstring(L, "CellValue");
  lua_pushcfunction(L, l_CellValue);
  lua_rawset(L, -3);
}

}  // namespace moho
