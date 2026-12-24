// host_call.h - table reads of the program's own where no protected call stands above them (a frame, the mouse, a beat's end).
#pragma once
#include <set>
#include <string>

#include "script/script_state.h"

namespace moho::ui {

// lua_gettable for the name of a function or a table in a module the program has imported (the table at idx, the key on
// top; the key is replaced by the value). A module's table falls back to the globals, and FAF's globals raise an error for
// a name nobody has set: a mod that replaces a module and leaves out a function the program calls ended the program here
// (the deep bug check, 2026-12-24). Now the value is nil, as for the original's own files, and the error is said once: some of
// these reads come with every move of the mouse. (The interface's own thread only.)
inline bool GetHostTable(lua_State* L, int idx) {
  if (lua_gpg_pgettable(L, idx) == 0) return true;
  static std::set<std::string> said;
  const std::string what = lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)";
  if (said.size() < 100 && said.insert(what).second)
    LogScriptError("Error running lua script: " + what + " (a name the program looks for in a module; it counts as nil, said once)");
  lua_pop(L, 1);
  lua_pushnil(L);
  return false;
}

}  // namespace moho::ui
