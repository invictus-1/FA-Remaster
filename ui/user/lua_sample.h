// Where the interface's scripts spend their time, by Lua function (MOHO64UI_LUA_SAMPLE, a "look" switch).
//
// The binding profile names the engine functions the scripts call; time spent in the scripts' own Lua (a sort, a
// loop over every blueprint) was nameless: a long frame said "scripts 330 ms" or "input 880 ms" and nothing more.
// With the switch set, every interface state (and each script thread it makes by ForkThread: Lua 5.0 gives a new
// thread no hook, so ForkThread is wrapped to give it one; a coroutine.create's thread has none, and its time counts
// under the Lua function that resumed it) gets a call and
// return hook: the time between two events of one thread goes to the Lua function that ran then, with the C it
// called (lua_sample.cpp Hook), keyed by its file and first line and by the outermost Lua function under it (the
// handler or thread that started the work). Not counted: C++'s own time between calls into Lua.
// The hook costs at every call, so the scripts run several times slower with it (2026-12-11: selecting the ACU 9-11
// ms without, up to 105 ms with): the places' shares say where the time goes, not how long a thing takes alone.
// Ours: the original has no such thing. It only measures: the hook reads the clock and the function's place; what a
// script sees changes only in an error's text and a traceback (ForkThread's arguments checked under a C wrapper: "bad
// argument #1 to `?'"), and with MOHO64_PROFILE_LUASAMPLE also set, a thread's hook is this one (Lua 5.0 grows a state's stack for a hook's call, so the collector's steps may come
// at other moments; the interface's state only, never the simulation's).
#pragma once

#include "script/lua.hpp"

namespace moho::ui {

// Whether the switch is set (read once).
bool LuaSampleOn();
// Start sampling the state (a new interface state, after its ForkThread is registered); nothing without the switch.
void LuaSampleAttach(lua_State* L);
// The window's frame loop: a frame begins (this frame's places are cleared).
void LuaSampleFrameStart();
// A long frame's line is made: this frame's heaviest places go into its notes (LongFrames().Note): as many as the
// switch's number (MOHO64UI_LUA_SAMPLE=8), three when it is not a number.
void LuaSampleNoteFrame();
// At the run's end: the 30 heaviest places of the whole run, to the log.
void LuaSampleReport();

}  // namespace moho::ui
