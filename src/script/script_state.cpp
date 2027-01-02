#include "script/script_state.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/backtrace.h"
#include "core/hostfs.h"
#include "core/log.h"
#include "core/vfs.h"

extern "C" {
extern FILE* (*lua_gpg_fopen_hook)(const char* filename, const char* mode);
extern int (*lua_gpg_remove_hook)(const char* filename);
extern int (*lua_gpg_rename_hook)(const char* from, const char* to);
}

namespace moho {
namespace {

std::atomic<bool> g_fileReads{false};     // (AllowScriptFileReads)
thread_local int t_initFileReads = 0;     // (InitFileReads)

// Scripts name files the Windows way; reads go through the host mapping. Scripts may not
// modify files outside the engine's own data folder (none is configured yet), so the
// original game's files (shader cache, preferences) are never touched by our engine.
FILE* ScriptFopen(const char* filename, const char* mode) {
  bool write = std::strpbrk(mode, "wa+") != nullptr;
  if (write) {
    Logf(LogLevel::Debug, "script file write blocked: %s", filename);
    errno = EACCES;  // (the script gets its text: never one left over from something else)
    return nullptr;
  }
  // (reading only, by the three ways to say it: the C library's own further letters are none of a script's)
  const std::string_view how = mode;
  if (how != "r" && how != "rb" && how != "rt") {
    errno = EINVAL;
    return nullptr;
  }
  if (!ScriptFileReadsAllowed()) {
    Logf(LogLevel::Debug, "script file read blocked: %s", filename);
    errno = EACCES;
    return nullptr;
  }
  std::string host = hostfs::Resolve(filename);
  return host.empty() ? nullptr : std::fopen(host.c_str(), how == "rb" ? "rb" : "r");
}
int ScriptRemove(const char* filename) {
  Logf(LogLevel::Debug, "script file remove blocked: %s", filename);
  errno = EACCES;
  return -1;
}
int ScriptRename(const char* from, const char*) {
  Logf(LogLevel::Debug, "script file rename blocked: %s", from);
  errno = EACCES;
  return -1;
}
// A Lua error with no pcall around it (a host call into the state outside a protected call) ends the program in
// luaD_throw right after this; without it the exit said nothing (ui 2026-11-09: a lua_getglobal of a scenario global
// tripping FAF's unknown-global guard gave exit code 1 and an empty log). Only writes the message; changes nothing
// in a run that has no such error.
int ScriptPanic(lua_State* L) {
  const char* msg = lua_tostring(L, -1);
  Logf(LogLevel::Error, "unprotected script error (the program ends): %s", msg ? msg : "(error object is not a string)");
  void* fr[24];
  const int n = CaptureFrames(fr, 24);
  char where[640] = "";  // (no memory asked for: it may have run out)
  for (int i = 0, at = 0; i < n && at < 600; ++i)
    at += std::snprintf(where + at, sizeof where - at, " +0x%llx", static_cast<unsigned long long>(ImageOffset(fr[i])));
  Logf(LogLevel::Error, "unprotected script error: engine frames%s", where);
  return 0;
}
}  // namespace

void AllowScriptFileReads(bool allowed) { g_fileReads = allowed; }
bool ScriptFileReadsAllowed() { return t_initFileReads > 0 || g_fileReads; }
InitFileReads::InitFileReads() { ++t_initFileReads; }
InitFileReads::~InitFileReads() { --t_initFileReads; }

ScriptState::ScriptState(Kind kind, Vfs* vfs) : kind_(kind), vfs_(vfs) {
  // set once for the process (states are made on more than one thread)
  static const bool hooked = [] {
    lua_gpg_fopen_hook = ScriptFopen;
    lua_gpg_remove_hook = ScriptRemove;
    lua_gpg_rename_hook = ScriptRename;
    InstallCrashLuaReader();
    return true;
  }();
  (void)hooked;
  L_ = lua_open();
  lua_atpanic(L_, ScriptPanic);
  luaopen_base(L_);
  luaopen_table(L_);
  luaopen_io(L_);
  luaopen_string(L_);
  luaopen_math(L_);
  luaopen_debug(L_);
  lua_settop(L_, 0);
  lua_pushstring(L_, "moho64.state");  // (a fixed string, not &kStateKey: an address key hashes differently each run)
  lua_pushlightuserdata(L_, this);
  lua_rawset(L_, LUA_REGISTRYINDEX);
  lua_setextra(L_, 0, this);
  RegisterCoreBindings(*this);
}

ScriptState::~ScriptState() {
  if (L_) lua_close(L_);
}

ScriptState* ScriptState::From(lua_State* L) { return static_cast<ScriptState*>(lua_getextra(L, 0)); }

int ScriptTraceback(lua_State* L) {
  // msg -> msg .. "\n" .. debug.traceback()
  const char* msg = lua_tostring(L, 1);
  lua_getglobal(L, "debug");
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    return 1;
  }
  lua_pushstring(L, "traceback");
  lua_rawget(L, -2);
  if (!lua_isfunction(L, -1)) {
    lua_pop(L, 2);
    return 1;
  }
  lua_pushstring(L, msg ? msg : "(error object is not a string)");
  lua_call(L, 1, 1);
  return 1;
}

void LogScriptError(const std::string& message) { LogWrite(LogLevel::Warning, message); }

bool GetTableProtected(lua_State* L, int idx) {
  if (lua_gpg_pgettable(L, idx) == 0) return true;
  LogScriptError(std::string("Error running lua script: ") +
                 (lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)") +
                 " (in a table read of the engine's; the value counts as nil)");
  lua_pop(L, 1);
  lua_pushnil(L);
  return false;
}

void ScriptState::AddExtraHooks(const std::map<std::string, ExtraHook>& hooks) {
  for (const auto& [path, h] : hooks) {
    auto it = extraHooks_.find(path);
    if (it == extraHooks_.end()) {
      extraHooks_.emplace(path, h);
      continue;
    }
    ExtraHook& e = it->second;
    if (!e.source.empty() && e.source.back() != '\n') e.source += '\n';
    e.source += h.source;
    e.where += " + " + h.where;
  }
}

const ScriptState::ExtraHook* ScriptState::OwnFile(std::string_view vpath) const {
  const std::string path = Vfs::Normalize(vpath);
  if (!ownFiles_.empty())
    if (auto it = ownFiles_.find(path); it != ownFiles_.end()) return &it->second;
  // A script of the engine's fixes that joins none of the game's (data/fixes/hook/lua/fixes/: imported by one that does).
  if (path.rfind("/lua/fixes/", 0) == 0)
    if (auto it = extraHooks_.find(path); it != extraHooks_.end()) return &it->second;
  return nullptr;
}

int LoadScriptWithHooks(lua_State* L, const std::string& name) {
  ScriptState* st = ScriptState::From(L);
  Vfs* vfs = st->vfs();
  // A script of the state's own (SetOwnFiles) where the file system has none of that path.
  const ScriptState::ExtraHook* own = vfs->Exists(name) ? nullptr : st->OwnFile(name);
  if (!own && (!vfs->Exists(name) || vfs->IsFolder(name))) {
    lua_pushfstring(L, "Unable to find file %s", name.c_str());
    return LUA_ERRFILE;
  }
  std::vector<std::string> parts{name};
  // Engine-wide hook folders (the init file's `hook` table, e.g. /schook).
  for (const auto& dir : st->HookDirs()) {
    std::string h = dir + name;
    if (vfs->Exists(h)) {
      Logf(LogLevel::Info, "Hooked %s with %s", name.c_str(), h.c_str());
      parts.push_back(h);
    }
  }
  // The engine's own script fixes, when the state has them (ScriptState::SetExtraHooks): after those folders.
  const std::string* extra = nullptr;
  if (!st->ExtraHooks().empty()) {
    auto it = st->ExtraHooks().find(Vfs::Normalize(name));
    if (it != st->ExtraHooks().end() && &it->second != own) {
      Logf(LogLevel::Info, "Hooked %s with %s", name.c_str(), it->second.where.c_str());
      extra = &it->second.source;
    }
  }
  const size_t extraAt = parts.size();
  // Each active mod's /hook folder, in __active_mods order.
  lua_pushstring(L, "__active_mods");
  lua_rawget(L, LUA_GLOBALSINDEX);
  if (lua_istable(L, -1)) {
    for (int i = 1;; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        break;
      }
      if (lua_istable(L, -1)) {
        lua_pushstring(L, "location");
        lua_gettable(L, -2);
        if (lua_isstring(L, -1)) {
          std::string h = std::string(lua_tostring(L, -1)) + "/hook" + name;
          if (vfs->Exists(h)) {
            Logf(LogLevel::Info, "Hooked %s with %s", name.c_str(), h.c_str());
            parts.push_back(h);
          }
        }
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  // The original concatenates the script and its hooks into one chunk, so hooks see the
  // script's file-level locals.
  std::string source;
  // Parts are joined as they are; a newline is added only where a file lacks one (so line
  // numbers in the hooked chunk match the original's).
  auto join = [&](const std::string& data) {
    source += data;
    if (!data.empty() && data.back() != '\n') source += '\n';
  };
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i == extraAt && extra) join(*extra);
    if (i == 0 && own) {
      join(own->source);
      continue;
    }
    auto data = vfs->ReadFile(parts[i]);
    if (!data) {
      lua_pushfstring(L, "Unable to read file %s", parts[i].c_str());
      return LUA_ERRFILE;
    }
    join(*data);
  }
  if (extraAt == parts.size() && extra) join(*extra);
  std::string chunk = own ? "@" + own->where : vfs->ChunkName(name);
  return luaL_loadbuffer(L, source.data(), source.size(), chunk.c_str());
}

bool ScriptState::DoScript(const std::string& vpath) {
  int top = lua_gettop(L_);
  lua_pushcfunction(L_, ScriptTraceback);
  int rc = LoadScriptWithHooks(L_, vpath);
  if (rc == 0) rc = lua_pcall(L_, 0, 0, top + 1);
  bool ok = rc == 0;
  if (!ok) LogScriptError(lua_isstring(L_, -1) ? lua_tostring(L_, -1) : "(error object is not a string)");
  lua_settop(L_, top);
  return ok;
}

bool ScriptState::DoString(const std::string& source, const std::string& chunkName) {
  int top = lua_gettop(L_);
  lua_pushcfunction(L_, ScriptTraceback);
  int rc = luaL_loadbuffer(L_, source.data(), source.size(), chunkName.c_str());
  if (rc == 0) rc = lua_pcall(L_, 0, 0, top + 1);
  bool ok = rc == 0;
  if (!ok) LogScriptError(lua_isstring(L_, -1) ? lua_tostring(L_, -1) : "(error object is not a string)");
  lua_settop(L_, top);
  return ok;
}

}  // namespace moho
