// A Lua state as the engine sets it up: GPG-dialect Lua, standard libraries, and the engine
// functions every state has (the original's "core" binding set: logging, doscript, disk access,
// string/vector helpers, blueprint registration).
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "script/lua.hpp"

namespace moho {

class Vfs;

// A Vector ({x, y, z} with the vector metatable): core_bindings.cpp.
void PushVector(lua_State* L, float x, float y, float z);

// The colour parser (func_ParseColor 0x4b2b90): one of the colour table's names (case does not matter), else six or
// eight hex digits (six: alpha 0xff). False for anything else. core_bindings.cpp.
bool DecodeColor(const char* text, uint32_t* argb);

// Which scripts may open files of the disk with io.open, io.lines, loadfile, dofile and list folders with io.dir (reading;
// writing never): the init file's, while an InitFileReads stands on its thread, and every script in a run with a test
// script (AllowScriptFileReads: moho64ui's --lua and --game-lua). A game's scripts read through the game's file system.
void AllowScriptFileReads(bool allowed);
bool ScriptFileReadsAllowed();
struct InitFileReads {
  InitFileReads();
  ~InitFileReads();
  InitFileReads(const InitFileReads&) = delete;
  InitFileReads& operator=(const InitFileReads&) = delete;
};

class ScriptState {
 public:
  class ThinkTwins* twins = nullptr;  // a think state's own tables of the engine's objects (script_handle.h)
  std::vector<class ThinkTwins*> listeners;  // the match's state: its think states, told of each object that ends
  struct ThinkTraffic* traffic = nullptr;    // both kinds: what goes between them (sim/think.h). (Of the match, not of the
                                             // process: two matches may run at once, a watched replay's and its scan's)
  int vectorMetaRef = -2;  // LUA_NOREF until first use (core_bindings.cpp)
  // The FAF game version GetVersion() names (core_bindings.cpp): the sim state's is its session's (Sim::gameVersion,
  // set by Sim::Start); every other state's the build the lab was read from.
  int gameVersion = 3839;
  enum class Kind { Init, Rules, Sim, User };

  ScriptState(Kind kind, Vfs* vfs);
  ~ScriptState();
  ScriptState(const ScriptState&) = delete;
  ScriptState& operator=(const ScriptState&) = delete;

  lua_State* L() const { return L_; }
  Kind kind() const { return kind_; }
  Vfs* vfs() const { return vfs_; }
  void SetVfs(Vfs* vfs) { vfs_ = vfs; }  // (a loaded game: Sim::AfterLoad)

  // Hook directories from the init file's `hook` table (e.g. "/schook").
  void SetHookDirs(std::vector<std::string> dirs) { hookDirs_ = std::move(dirs); }
  const std::vector<std::string>& HookDirs() const { return hookDirs_; }

  // Hook files from outside the game's file system: the engine's own script fixes (Sim::fixes, docs/deviations.md),
  // keyed by the normalized virtual path of the script they hook. Each is joined to its script after the hook
  // folders' files and before the mods' hooks. `where` is the host file, for the log.
  struct ExtraHook {
    std::string where;
    std::string source;
  };
  void SetExtraHooks(std::map<std::string, ExtraHook> hooks) { extraHooks_ = std::move(hooks); }
  const std::map<std::string, ExtraHook>& ExtraHooks() const { return extraHooks_; }
  // More of them (our own AI's, src/ai/scripts.cpp): a script both hook sets touch gets both, these after the ones it
  // has, as one more hook folder after it.
  void AddExtraHooks(const std::map<std::string, ExtraHook>& hooks);

  // Scripts from outside the game's file system that only this state sees: our own AI's (data/ai, src/ai/scripts.cpp),
  // keyed by normalized virtual path. doscript / import and exists() find them where the file system has no file of
  // that path (they never replace a game file); DiskFindFiles does not list them. They live and go with the state,
  // so nothing of them stays in a file system the host shares with its other states or its next game.
  void SetOwnFiles(std::map<std::string, ExtraHook> files) { ownFiles_ = std::move(files); }
  const ExtraHook* OwnFile(std::string_view vpath) const;
  size_t OwnFileCount() const { return ownFiles_.size(); }

  // doscript semantics (with hooks), run protected; errors are logged. Returns success.
  bool DoScript(const std::string& vpath);
  // Run a chunk of source, protected; errors are logged.
  bool DoString(const std::string& source, const std::string& chunkName);

  static ScriptState* From(lua_State* L);

  // What script/fastlib_reclaim.cpp keeps about this state's tables (the reclaim cells' cache, made at its first
  // use). It names tables, strings and handle boxes by address, and a table's serial starts again in every state,
  // so it lives and goes with the state: the next game of the same program run never meets it.
  std::shared_ptr<void> reclaimCells;

  // Called for every Register*Blueprint(bp) with the blueprint table at stack index 1.
  std::function<void(lua_State*, const char* kind)> onRegisterBlueprint;
  std::function<void()> onLoaderProgress;
  // Called by print(...) with the text tostring gave each argument; true = the line is kept (the log gets none of
  // it). Unset or false: print logs as LOG does. It must not touch the Lua state. (Sim: Sim::collectPrints.)
  std::function<bool(const std::vector<std::string>& args)> onPrint;

 private:
  lua_State* L_ = nullptr;
  Kind kind_;
  Vfs* vfs_;
  std::vector<std::string> hookDirs_;
  std::map<std::string, ExtraHook> extraHooks_;
  std::map<std::string, ExtraHook> ownFiles_;
};

// Push the error message plus a traceback (used as the pcall error handler).
int ScriptTraceback(lua_State* L);

// Log a script error the way the original does (WARN with the message and traceback).
void LogScriptError(const std::string& message);

// lua_gettable for host code that may run outside a protected call (the table at idx, the key on top; the key is
// replaced by the value): a class in an imported module's table, a method of an object's table. Without an error it
// is lua_gettable (lua_gpg_pgettable: the same value, nothing made, no collector check). A metamethod that raises
// (an imported module's table falls back to the globals, and FAF's globals raise for an unknown name; a mod's own
// __index) is logged as a script error and the answer is nil: false. It used to end the program (ScriptPanic).
bool GetTableProtected(lua_State* L, int idx);

// Load the concatenation of a script and its hooks as one chunk and push it.
// Returns 0 on success (function on the stack) or a Lua error code (message on the stack).
int LoadScriptWithHooks(lua_State* L, const std::string& vpath);

void RegisterCoreBindings(ScriptState& state);

// A crash lists the Lua frames of the thread being resumed and of the beat's state (core/crash.h; script/crash_lua.cpp).
// Done by every ScriptState's constructor; once is enough for the process.
void InstallCrashLuaReader();

// Set __active_mods from the selected mod uids (in that order), as the mod manager does.
void SetActiveMods(ScriptState& st, const std::vector<std::string>& uids);

}  // namespace moho
