#include "sim/replay.h"

#include <atomic>
#include <cstdlib>
#include <cstring>

#include "core/vfs.h"

namespace moho {
namespace {

struct Reader {
  const std::string& d;
  size_t p = 0;
  bool ok = true;

  bool Need(size_t n) {
    if (p + n > d.size()) ok = false;
    return ok;
  }
  std::string CStr() {
    size_t e = d.find('\0', p);
    if (e == std::string::npos) {
      ok = false;
      return {};
    }
    std::string s = d.substr(p, e - p);
    p = e + 1;
    return s;
  }
  uint32_t U32() {
    if (!Need(4)) return 0;
    uint32_t v;
    std::memcpy(&v, d.data() + p, 4);
    p += 4;
    return v;
  }
  uint8_t U8() {
    if (!Need(1)) return 0;
    return static_cast<uint8_t>(d[p++]);
  }
  std::string Bytes(size_t n) {
    if (!Need(n)) return {};
    std::string s = d.substr(p, n);
    p += n;
    return s;
  }
};

bool PushValue(lua_State* L, Reader& r, int depth) {
  if (depth > 64) return false;
  uint8_t t = r.U8();
  if (!r.ok) return false;
  switch (t) {
    case 0: {
      if (!r.Need(4)) return false;
      float f;
      std::memcpy(&f, r.d.data() + r.p, 4);
      r.p += 4;
      lua_pushnumber(L, f);
      return true;
    }
    case 1: {
      std::string s = r.CStr();
      lua_pushlstring(L, s.data(), s.size());
      return r.ok;
    }
    case 2: lua_pushnil(L); return true;
    case 3: lua_pushboolean(L, r.U8() != 0); return r.ok;
    case 4: {
      // Each open level keeps its table and the key being read on the stack (two slots a level, one more for the
      // innermost value), and the stream allows 64 levels: about 9 nested tables already fill the LUA_MINSTACK (20)
      // slots the caller is given. Without room made here a deep table in a player's SimCallback or order data wrote
      // past the stack (as the ui's GetPreference copy did, 2026-10-27). lua_checkstack only moves ci->top while the
      // stack has room; it fails only past LUA_MAXCSTACK (2048), which 64 levels cannot reach.
      if (!lua_checkstack(L, 3)) return false;
      lua_newtable(L);
      while (r.ok && r.p < r.d.size() && r.d[r.p] != 5) {
        if (!PushValue(L, r, depth + 1)) return false;
        if (!PushValue(L, r, depth + 1)) return false;
        if (lua_isnil(L, -2)) lua_pop(L, 2);
        else if (lua_type(L, -2) == LUA_TNUMBER && lua_tonumber(L, -2) != lua_tonumber(L, -2)) return false;  // (NaN is no key)
        else lua_rawset(L, -3);
      }
      if (!r.Need(1)) return false;
      ++r.p;  // table end
      return true;
    }
    default: return false;
  }
}

}  // namespace

bool PushSerializedLua(lua_State* L, const std::string& blob) {
  Reader r{blob};
  int top = lua_gettop(L);
  if (!PushValue(L, r, 0)) {
    lua_settop(L, top);
    return false;
  }
  return true;
}

bool ScenarioMarksFixes(const std::string& scenario) {
  lua_State* L = lua_open();
  if (!L) return false;
  bool marked = false;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterFixes");
      lua_rawget(L, -2);
      marked = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "on");
    }
  }
  lua_close(L);
  return marked;
}

int ScenarioSimOrder(const std::string& scenario, int* version) {
  if (version) *version = 0;
  lua_State* L = lua_open();
  if (!L) return 0;
  int order = 0;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterSimOrder");
      lua_rawget(L, -2);
      order = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "parallel") ? 1 : 0;
      lua_pop(L, 1);
      lua_pushstring(L, "RemasterSimOrderVersion");
      lua_rawget(L, -2);
      if (version && lua_type(L, -1) == LUA_TNUMBER) *version = static_cast<int>(lua_tonumber(L, -1));
    }
  }
  lua_close(L);
  return order;
}

bool ScenarioOrdersAfterDefeat(const std::string& scenario) {
  lua_State* L = lua_open();
  if (!L) return false;
  bool on = false;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterOrdersAfterDefeat");
      lua_rawget(L, -2);
      on = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "on");
    }
  }
  lua_close(L);
  return on;
}

bool ScenarioFreeCap(const std::string& scenario) {
  lua_State* L = lua_open();
  if (!L) return false;
  bool on = false;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterFreeCap");
      lua_rawget(L, -2);
      on = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "walls_storage");
    }
  }
  lua_close(L);
  return on;
}

// (The field's value names the rule's numbers, hpath.h kArmyWork / kAllWork: other numbers need another word, or the
// replays made with "fast" play differently.)
bool ScenarioFastPaths(const std::string& scenario) {
  lua_State* L = lua_open();
  if (!L) return false;
  bool on = false;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterPathWork");
      lua_rawget(L, -2);
      on = lua_type(L, -1) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -1), "fast");
    }
  }
  lua_close(L);
  return on;
}

int ScenarioThinkApart(const std::string& scenario) {
  lua_State* L = lua_open();
  if (!L) return 0;
  int on = 0;
  if (PushSerializedLua(L, scenario) && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "RemasterThinkApart");
      lua_rawget(L, -2);
      if (lua_type(L, -1) == LUA_TSTRING) on = !std::strcmp(lua_tostring(L, -1), "teams2") ? 2 : !std::strcmp(lua_tostring(L, -1), "teams") ? 1 : 0;
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    // (not in a mission: such players reach into its script's own objects there)
    lua_pushstring(L, "type");
    lua_rawget(L, -2);
    if (lua_type(L, -1) == LUA_TSTRING && !std::strncmp(lua_tostring(L, -1), "campaign", 8)) on = 0;
  }
  lua_close(L);
  return on;
}

int HeaderGameVersion(const std::string& versionLine) {
  size_t e = versionLine.size();
  while (e > 0 && (versionLine[e - 1] == ' ' || versionLine[e - 1] == '\r' || versionLine[e - 1] == '\n')) --e;
  size_t b = e;
  while (b > 0 && versionLine[b - 1] >= '0' && versionLine[b - 1] <= '9') --b;
  if (b == e || e - b > 6) return 0;
  return std::atoi(versionLine.substr(b, e - b).c_str());
}

std::string GameVersionLine(int version) { return "Supreme Commander v1.50." + std::to_string(version); }

static bool KnownGameVersion(int n) { return n == kGameVersion3599 || n == kGameVersion3839 || n == kGameVersion3840 || n == kGameVersion3841; }
static std::atomic<int> g_newGameVersion{kNewGameVersion};

int NewGameVersion() {
  if (const char* v = getenv("MOHO64_GAME_VERSION"); v && *v)
    if (const int n = std::atoi(v); KnownGameVersion(n)) return n;
  return g_newGameVersion;
}

void SetNewGameVersion(int version) {
  if (KnownGameVersion(version)) g_newGameVersion = version;
}

bool PlainGameFiles(const Vfs& vfs) { return !vfs.Exists("/lua/version.lua"); }

// A mod that brings a whole set of scripts of its own in the place of the game's (issue 33) has no /lua/version.lua either,
// but none of the functions the plain repairs wrap need be there: they are joined to the original's scripts alone. Known
// by the length of six of its large files (Steam's copy), a tenth more or less: another shop's copy or a file edited by
// hand is still the original, so four of the six are enough. (LOUD's are a third shorter to seven times as long.)
bool OriginalScripts(const Vfs& vfs) {
  static constexpr std::pair<const char*, size_t> kFiles[] = {
      {"/lua/ai/aiutilities.lua", 68275}, {"/lua/aibrain.lua", 169471}, {"/lua/defaultunits.lua", 65968},
      {"/lua/platoon.lua", 130780}, {"/lua/scenarioframework.lua", 68018}, {"/lua/ai/aibehaviors.lua", 52562}};
  int same = 0;
  for (const auto& [path, size] : kFiles)
    if (const auto text = vfs.ReadFile(path); text && text->size() > size - size / 10 && text->size() < size + size / 10) ++same;
  return same >= 4;
}

// The note of the map's sum taken out of a scenario info's text: its key and value, strings that stand one behind the
// other (a table's text holds no count). Not there just so, or more than once: "", and the text stays as it is.
static std::string TakeMapSum(std::string* scenario) {
  static const std::string key("\1RemasterMapSum\0\1", 17);
  const size_t at = scenario->find(key);
  if (at == std::string::npos || scenario->find(key, at + 1) != std::string::npos) return {};
  const size_t from = at + key.size(), end = scenario->find('\0', from);
  if (end == std::string::npos) return {};
  std::string sum = scenario->substr(from, end - from);
  scenario->erase(at, end + 1 - at);
  return sum;
}

std::optional<ReplayHeader> ReadReplayHeader(const std::string& data, std::string* error) {
  Reader r{data};
  ReplayHeader h;
  auto fail = [&](const char* what) -> std::optional<ReplayHeader> {
    if (error) *error = std::string("replay header: ") + what + " at byte " + std::to_string(r.p);
    return std::nullopt;
  };
  h.version = r.CStr();
  if (!r.ok || h.version.rfind("Supreme Commander", 0) != 0) return fail("not a replay");
  r.CStr();  // "\r\n"
  std::string vm = r.CStr();  // "Replay v1.9\r\n/maps/x/x.scmap"
  size_t nl = vm.find("\r\n");
  if (nl == std::string::npos) return fail("bad version line");
  h.replayVersion = vm.substr(0, nl);
  h.map = vm.substr(nl + 2);
  r.CStr();  // "\r\n\x1a"
  uint32_t n = r.U32();
  h.mods = r.Bytes(n);
  n = r.U32();
  h.scenario = r.Bytes(n);
  h.mapSum = TakeMapSum(&h.scenario);
  int ns = r.U8();
  for (int i = 0; i < ns && r.ok; ++i) {
    ReplayHeader::Source s;
    s.name = r.CStr();
    s.pausesAllowed = static_cast<int32_t>(r.U32());
    h.sources.push_back(s);
  }
  h.cheats = r.U8() != 0;
  int na = r.U8();
  for (int i = 0; i < na && r.ok; ++i) {
    ReplayHeader::Army a;
    n = r.U32();
    a.options = r.Bytes(n);
    for (int b = r.U8(); r.ok && b != 255; b = r.U8()) a.sources.push_back(b);  // header writer 0x8764aa
    a.source = a.sources.empty() ? 255 : a.sources.front();
    h.armies.push_back(a);
  }
  h.seed = r.U32();
  if (!r.ok) return fail("truncated");
  h.streamOffset = r.p;
  return h;
}

}  // namespace moho
