// The global __EngineStats: the original's statistics as scripts read them, a tree of tables {Name, Type, Value,
// Children}. The original fills some 150; here are the ones that a script of the game, of FAF or of a mod is known to
// look for. A value is worked out when a script reads it, so a frame in which nobody asks costs nothing.
//
//   Camera / Cursor / Elevation  the ground's height under the pointer, the sea bed's under water (FA exe 0x86f16c:
//     GetElevation at the cursor's x and z). FAF tells land from water by it (GetMouseTerrainElevation: the build
//     templates by context, the depth marks under the pointer).
//   Frame / Time, FPS            the frame's milliseconds, nine tenths the last value and one tenth this frame's, and
//     the frames a second of it (0x7fa2c0).
//   Heap / ...                   the program's private memory as "373.7M". The original's heap has six numbers; ours has
//     this one, given under each of their names.
//   EntityCount / Unit           the units there are; also Instance Counts / class Moho::Unit.
#include <cstdio>
#include <cstring>

#include "core/profile.h"
#include "script/script_state.h"
#include "user/user_state.h"
#ifdef __linux__
#include <unistd.h>
#endif

namespace moho::ui {
namespace {

enum Stat { kElevation = 1, kFrameTime, kFps, kMemory, kUnits };

double MemoryMB() {
#ifdef __linux__
  unsigned long long pages = 0, resident = 0;
  if (std::FILE* f = std::fopen("/proc/self/statm", "r")) {
    if (std::fscanf(f, "%llu %llu", &pages, &resident) != 2) resident = 0;
    std::fclose(f);
  }
  return static_cast<double>(resident) * static_cast<double>(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
#else
  return prof::CommittedMB();
#endif
}

// __index of a statistic's table (upvalue 1: which one): its Value, now.
int l_StatValue(lua_State* L) {
  if (lua_type(L, 2) != LUA_TSTRING || std::strcmp(lua_tostring(L, 2), "Value") != 0) return 0;
  const UserState* user = UserState::From(L);
  switch (static_cast<int>(lua_tonumber(L, lua_upvalueindex(1)))) {
    case kElevation: {
      float at[3] = {0, 0, 0};
      const auto& ground = user->config().groundHeight;
      lua_pushnumber(L, ground && MouseWorldPlace(L, at) ? ground(at[0], at[2]) : 0.0f);
      return 1;
    }
    case kFrameTime: lua_pushnumber(L, static_cast<lua_Number>(user->smoothFrame * 1000.0)); return 1;
    case kFps: lua_pushnumber(L, static_cast<lua_Number>(user->smoothFrame > 0 ? 1.0 / user->smoothFrame : 0.0)); return 1;
    case kMemory: {
      char text[32];
      std::snprintf(text, sizeof text, "%.1fM", MemoryMB());
      lua_pushstring(L, text);
      return 1;
    }
    case kUnits: lua_pushnumber(L, static_cast<lua_Number>(UserUnitCount(L))); return 1;
    default: return 0;
  }
}

void SetText(lua_State* L, const char* key, const char* text) {
  lua_pushstring(L, key);
  lua_pushstring(L, text);
  lua_rawset(L, -3);
}

// A group's table on the stack, its Children above it (EndGroup puts them in and the group into the list below).
void BeginGroup(lua_State* L, const char* name) {
  lua_newtable(L);
  SetText(L, "Name", name);
  lua_newtable(L);
}
void EndGroup(lua_State* L, int place) {
  lua_pushstring(L, "Children");
  lua_insert(L, -2);
  lua_rawset(L, -3);
  if (place > 0) lua_rawseti(L, -2, place);
}

void AddStat(lua_State* L, int place, const char* name, const char* type, Stat which) {
  lua_newtable(L);
  SetText(L, "Name", name);
  SetText(L, "Type", type);
  lua_newtable(L);
  lua_pushstring(L, "__index");
  lua_pushnumber(L, static_cast<lua_Number>(which));
  lua_pushcclosure(L, l_StatValue, 1);
  lua_rawset(L, -3);
  lua_setmetatable(L, -2);
  lua_rawseti(L, -2, place);
}

}  // namespace

void SetEngineStats(lua_State* L) {
  BeginGroup(L, "Root");
  BeginGroup(L, "Camera");
  BeginGroup(L, "Cursor");
  AddStat(L, 1, "Elevation", "Float", kElevation);
  EndGroup(L, 1);
  EndGroup(L, 1);
  BeginGroup(L, "Frame");
  AddStat(L, 1, "Time", "Float", kFrameTime);
  AddStat(L, 2, "FPS", "Float", kFps);
  EndGroup(L, 2);
  BeginGroup(L, "Heap");
  int place = 0;
  for (const char* name : {"Reserved", "Committed", "Total", "InUse", "TotalCheck"}) AddStat(L, ++place, name, "String", kMemory);
  EndGroup(L, 3);
  BeginGroup(L, "EntityCount");
  AddStat(L, 1, "Unit", "Integer", kUnits);
  EndGroup(L, 4);
  BeginGroup(L, "Instance Counts");
  AddStat(L, 1, "class Moho::Unit", "Integer", kUnits);
  EndGroup(L, 5);
  EndGroup(L, 0);
  lua_setglobal(L, "__EngineStats");
}

}  // namespace moho::ui
