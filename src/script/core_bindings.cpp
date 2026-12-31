// Engine functions present in every Lua state (the original's "core" set). Behaviour follows
// the original engine; see docs/lua-dialect.md and the binding list for the reference names.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#include "core/dmath.h"
#include "core/hostfs.h"
#include "core/log.h"
#include "core/vfs.h"
#include "script/fastlib.h"
#include "script/script_handle.h"
#include "script/script_state.h"

namespace moho {
void PushVector(lua_State* L, float x, float y, float z);
namespace {

Vfs* GetVfs(lua_State* L) { return ScriptState::From(L)->vfs(); }

// Concatenate all arguments with tostring(), as LOG/WARN/SPEW do. `pieces`: each argument's text as well (C++
// copies only: the Lua calls are the same with or without it).
std::string JoinArgs(lua_State* L, std::vector<std::string>* pieces = nullptr) {
  std::string out;
  int n = lua_gettop(L);
  lua_getglobal(L, "tostring");
  for (int i = 1; i <= n; ++i) {
    lua_pushvalue(L, -1);
    lua_pushvalue(L, i);
    lua_call(L, 1, 1);
    const char* s = lua_tostring(L, -1);
    if (i > 1) out += '\t';  // the original separates arguments with tabs, like print
    if (s) out += s;
    if (pieces) pieces->emplace_back(s ? s : "");
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return out;
}

int l_LOG(lua_State* L) {
  LogWrite(LogLevel::Info, JoinArgs(L));
  return 0;
}
// print(...): the log line LOG writes, unless the state's onPrint keeps the line (the sim state's while its host
// collects them: Sim::collectPrints, ui REQUESTS 41); then the log gets none of it, as the original's sim print
// (0x74b570 -> Sim::Printf 0x7462a0, which only keeps the line). The Lua calls are LOG's either way.
int l_print(lua_State* L) {
  ScriptState* st = ScriptState::From(L);
  if (!st || !st->onPrint) return l_LOG(L);
  std::vector<std::string> pieces;
  std::string line = JoinArgs(L, &pieces);
  if (!st->onPrint(pieces)) LogWrite(LogLevel::Info, line);
  return 0;
}
int l_WARN(lua_State* L) {
  LogWrite(LogLevel::Warning, JoinArgs(L));
  return 0;
}
int l_SPEW(lua_State* L) {
  LogWrite(LogLevel::Debug, JoinArgs(L));
  return 0;
}

int l_doscript(lua_State* L) {
  std::string name = luaL_checkstring(L, 1);
  bool hasEnv = lua_istable(L, 2);
  int rc = LoadScriptWithHooks(L, name);
  if (rc != 0) return lua_error(L);
  if (hasEnv) {
    lua_pushvalue(L, 2);
    lua_setfenv(L, -2);
  }
  lua_call(L, 0, 0);
  return 0;
}

int l_DiskFindFiles(lua_State* L) {
  const char* dir = luaL_checkstring(L, 1);
  const char* pattern = luaL_checkstring(L, 2);
  auto files = GetVfs(L)->FindFiles(dir, pattern);
  lua_newtable(L);
  int i = 1;
  for (const auto& f : files) {
    lua_pushstring(L, f.c_str());
    lua_rawseti(L, -2, i++);
  }
  return 1;
}

int l_DiskGetFileInfo(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  // The lab's comparison probe (a script in the lab's overlay folder, not part of the game) is switched on for
  // the ORIGINAL by flag files there. This engine goes by its own environment instead (MOHO64_PROBE = watch or
  // on), never by those files: a flag set for another run (an oracle run, a watch run) must not switch the probe
  // on in a game somebody starts meanwhile.
  if (std::strncmp(name, "/moho64_probe_", 14) == 0) {
    const char* mode = getenv("MOHO64_PROBE");
    const std::string what = name + 14;
    const bool watch = mode && std::strcmp(mode, "watch") == 0;
    const bool on = mode && (watch || std::strcmp(mode, "on") == 0);
    // "range": the weapons test range (the overlay's wtr_range.lua, started by the score.lua hook), on its own:
    // the probe itself stays off, so the game is the replay plus the range and nothing else.
    const bool range = mode && std::strcmp(mode, "range") == 0;
    if ((what == "on" && on) || (what == "watch" && watch) || (what == "range" && range)) {
      lua_newtable(L);
      lua_pushstring(L, "IsFolder");
      lua_pushboolean(L, 0);
      lua_rawset(L, -3);
    } else {
      lua_pushboolean(L, 0);
    }
    return 1;
  }
  auto info = GetVfs(L)->GetFileInfo(name);
  if (!info) {
    lua_pushboolean(L, 0);
    return 1;
  }
  lua_newtable(L);
  lua_pushstring(L, "IsFolder");
  lua_pushboolean(L, info->isFolder);
  lua_rawset(L, -3);
  lua_pushstring(L, "IsReadOnly");
  lua_pushboolean(L, info->isReadOnly);
  lua_rawset(L, -3);
  lua_pushstring(L, "SizeBytes");
  lua_pushnumber(L, static_cast<lua_Number>(info->size));
  lua_rawset(L, -3);
  lua_pushstring(L, "LastWriteTime");
  lua_pushnumber(L, static_cast<lua_Number>(info->writeTime));
  lua_rawset(L, -3);
  return 1;
}

int l_DiskToLocal(lua_State* L) {
  std::string p = luaL_checkstring(L, 1);
  lua_pushstring(L, GetVfs(L)->ToLocal(p).c_str());
  return 1;
}

int l_Basename(lua_State* L) {
  std::string p = luaL_checkstring(L, 1);
  bool strip = lua_toboolean(L, 2);
  size_t s = p.find_last_of("/\\");
  std::string base = s == std::string::npos ? p : p.substr(s + 1);
  if (strip) {
    size_t dot = base.rfind('.');
    if (dot != std::string::npos) base.erase(dot);
  }
  lua_pushstring(L, base.c_str());
  return 1;
}

int l_Dirname(lua_State* L) {
  std::string p = luaL_checkstring(L, 1);
  size_t s = p.find_last_of("/\\");
  lua_pushstring(L, s == std::string::npos ? "" : p.substr(0, s).c_str());
  return 1;
}

int l_FileCollapsePath(lua_State* L) {
  std::string p = luaL_checkstring(L, 1);
  std::string c = hostfs::CleanPath(p);
  if (!p.empty() && (p[0] == '/' || p[0] == '\\') && (c.empty() || c[0] != '/')) c.insert(c.begin(), '/');
  lua_pushstring(L, c.c_str());
  return 1;
}

int l_exists(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  // (a script of the state's own counts: ScriptState::SetOwnFiles, our own AI's in a session that has it)
  lua_pushboolean(L, GetVfs(L)->Exists(name) || ScriptState::From(L)->OwnFile(name) != nullptr);
  return 1;
}

// ---- GetMovieDuration: a movie's length from its Sofdec (.sfd) header, as CRI's library in the original reads it.
// A .sfd is an MPEG-1 program stream: packs (00 00 01 BA); the Sofdec stream header ("SFH": "SofdecStream" at +0x20
// of a pack, the frame count at +0xc0, a stream table at +0x180); the video's MPEG sequence header (00 00 01 B3)
// holds the frame rate code.
namespace sfd {

constexpr size_t kNone = static_cast<size_t>(-1);
// fps * 1000 by MPEG frame rate code 1..8 (table 0xd7f8d0; the same values in getPicRate's switch 0xadd7a0).
constexpr int kFps1000[9] = {0, 23976, 24000, 25000, 29970, 30000, 50000, 59940, 60000};

// The file's bytes. The original memory-maps the file (DISK_MemoryMapFile 0x459d10) and reads a few header bytes
// without bounds checks (sfcre_AnalyMpv): a byte past the end reads as 0 here, as in the mapping's last page.
struct Bytes {
  const unsigned char* p;
  size_t n;
  unsigned operator[](size_t i) const { return i < n ? p[i] : 0u; }
};

// MPS_SearchDelim 0xada450 for a pack header (class 0x10000 of 0xaecc20: exactly 00 00 01 BA): the first at or
// after `from` with 4 bytes left.
size_t FindPack(const Bytes& b, size_t from) {
  for (size_t i = from; i + 4 <= b.n; ++i)
    if (b.p[i] == 0 && b.p[i + 1] == 0 && b.p[i + 2] == 1 && b.p[i + 3] == 0xBA) return i;
  return kNone;
}

// MPV_SearchDelim 0xaea040 for a sequence header (class 0x40 of 0xae9f10: 00 00 01 B3), its state machine as is:
// 00 -> 1, then 00 -> 2 (else 0), then 01 -> 3 (00 stays at 2, else 0), then the code byte; a code that is not B3
// starts again at state 0 with the NEXT byte (the code byte is not taken as a first zero).
size_t FindSequenceHeader(const Bytes& b, size_t from) {
  int state = 0;
  for (size_t i = from; i < b.n;) {
    const unsigned a = b.p[i++];
    switch (state) {
      case 0: if (a == 0) state = 1; break;
      case 1: state = a == 0 ? 2 : 0; break;
      case 2: if (a == 1) state = 3; else if (a != 0) state = 0; break;
      default:
        if (a == 0xB3) return i - 4;
        state = 0;
    }
  }
  return kNone;
}

// sfcre_AnalyMpv 0xada880 over the whole file: the first sequence header with an aspect ratio code that is not 0
// (byte 7 & 0xf0), a frame rate code 1..8 (byte 7 & 0x0f) and the marker bit (byte 10 & 0x20) gives fps * 1000; a
// header failing that test is skipped and the search goes on from its second byte. 0: none.
int MpvFps1000(const Bytes& b) {
  size_t from = 0;
  while (from < b.n) {
    const size_t at = FindSequenceHeader(b, from);
    if (at == kNone) return 0;
    from = at + 1;
    const unsigned code = b[at + 7] & 0xF;
    if ((b[at + 7] & 0xF0) && code >= 1 && code <= 8 && (b[at + 10] & 0x20)) return kFps1000[code];
  }
  return 0;
}

// SFH_IsSfdHeader 0xadc890: at least 0x800 bytes from `at` and "SofdecStream" + 12 spaces at +0x20 (0xf41a80); the
// version (SFH_AnlyHdrToolVer 0xadcb70) is the larger of the bytes +0x38/+0x39 (major * 100 + minor) and
// "Ver.<major>.<minor>" in the 32 bytes at +0x60 (getToolVer 0xadcd80: strstr, convAsciiToDigit 0xadcdc0); without
// "Ver." there it is no header. -1: no header.
int SfhVersion(const Bytes& b, size_t at) {
  if (at >= b.n || b.n - at < 0x800) return -1;
  const unsigned char* h = b.p + at;
  if (std::memcmp(h + 0x20, "SofdecStream            ", 24) != 0) return -1;
  char text[34] = {};  // 32 bytes and the terminator (0xadcb30); one more 0 for a minor read past "Ver.1"
  std::memcpy(text, h + 0x60, 32);
  const char* c = std::strstr(text, "Ver.");
  if (!c) return -1;
  auto digits = [](const char*& s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
  };
  c += 4;
  const int major = digits(c);
  ++c;  // past the character that ended the major number, whichever it is
  const int minor = digits(c);
  const int text_version = major * 100 + minor;
  const int byte_version = h[0x38] * 100 + h[0x39];
  return byte_version >= text_version ? byte_version : text_version;
}

// The version test of every SFH field read (isEffectiveVer 0xadc980): 107, or 110 and later.
bool SfhVersionOk(int v) { return v == 107 || v >= 110; }

// MWSFFRM_AnalyzeSofdecHeader 0xaca8e0: the header is looked for at +0x800, then at +0x1000 only (a file under
// 0x800 bytes: none); the first found gives the frame count, the int at +0xc0 (SFH_AnlyMaxFrmNum 0xadcfd0) when the
// version passes, else -1. No header: -1.
int32_t SfhFrames(const Bytes& b) {
  if (b.n < 0x800) return -1;
  for (size_t at : {size_t{0x800}, size_t{0x1000}}) {
    const int v = SfhVersion(b, at);
    if (v < 0) continue;
    if (!SfhVersionOk(v)) return -1;
    int32_t frames;
    std::memcpy(&frames, b.p + at + 0xc0, 4);
    return frames;
  }
  return -1;
}

// sfcre_AnalySfh 0xada2b0 (before sfcre_AnalyMpv, which overwrites what it finds): the header at 0, then 1, 2 and 3
// packs further while bytes are left; when its version passes, the first video stream in its table (ids 0xE0..0xEF
// in order, sfhds_AnlyUsedStmid 0xae7640; 26 entries of 0x40 bytes at +0x180, the id at +0x18, searchStmId
// 0xadca60) gives fps * 1000 by the code at +0x1f of its entry (0xadd430 -> getPicRate 0xadd7a0). 0: none.
int SfhFps1000(const Bytes& b, size_t pack) {
  size_t at = 0;
  int v = SfhVersion(b, at);
  for (int tries = 0; v < 0 && tries < 3; ++tries) {
    at += pack;
    if (at >= b.n) return 0;
    v = SfhVersion(b, at);
  }
  if (v < 0 || !SfhVersionOk(v)) return 0;
  const unsigned char* table = b.p + at + 0x180;
  for (unsigned id = 0xE0; id <= 0xEF; ++id)
    for (int k = 0; k < 26; ++k)
      if (table[0x40 * k + 0x18] == id) {
        const unsigned code = table[0x40 * k + 0x1f];
        return code >= 1 && code <= 8 ? kFps1000[code] : 0;
      }
  return 0;
}

// mwPlyGetHdrInf 0xac8df0 -> SFD_AnalyCreInf 0xad9fc0 as MOV_GetDuration needs it: false when the original finds no
// program stream with video. sfcre_AnalyMps 0xada110 / sfcre_AnalyPackSiz 0xada190: three pack headers, equally
// spaced, the first at a multiple of that spacing from the start (fewer than three: not a program stream; unequal:
// not valid). Then the video: the SFH's frame rate, overwritten by the sequence header's (above).
// Not built: the MPEG-2 transport stream branch (sfcre_AnalyM2ts 0xada0c0, tried first: 0x47 sync bytes 188 bytes
// apart in the first 0x758 bytes; none of the game's 1004 movies has three), and the audio analysis
// (sfcre_AnalyAudio 0xada3a0), which decides validity only for a program stream WITHOUT video: there the original
// goes on to divide by a frame rate of 0 when the stream has ADX or MPEG audio. Such a file reads as "not a valid
// SFD file" (0) here; every one of the game's movies has video.
bool Analyze(const Bytes& b, int32_t& frames, int& fps1000) {
  const size_t p1 = FindPack(b, 0);
  const size_t p2 = p1 == kNone ? kNone : FindPack(b, p1 + 1);
  const size_t p3 = p2 == kNone ? kNone : FindPack(b, p2 + 1);
  if (p3 == kNone) return false;
  const size_t pack = p2 - p1;
  if (p3 - p2 != pack || p1 % pack != 0) return false;
  fps1000 = SfhFps1000(b, pack);
  if (const int mpv = MpvFps1000(b)) fps1000 = mpv;
  if (fps1000 == 0) return false;
  frames = SfhFrames(b);  // MWSFFRM_AnalyzeSofdecHeader, called by mwPlyGetHdrInf after SFD_AnalyCreInf
  return true;
}

}  // namespace sfd

// GetMovieDuration(localFileName) (FA exe 0x8753a0 -> 0x875420 -> Moho::MOV_GetDuration 0x874d30), in the core set
// (0xf59680): every state has it. FAF's ScenarioFramework (Dialogue) calls it in the sim and plays AllyCom.sfd
// instead when it returns 0.
// 0x875420: lua_gettop must be 1 ("%s\n  expected %d args, but got %d", 0xe0a220, with the help 0xe49538);
// lua_tostring(1), else TypeError "string"; the float result pushed with lua_pushnumber.
// 0x874d30: no movie manager (made by CScApp::CreateDevice 0x8d0ea7, so always there in a game): 0. The VFS's
// FindFile (CVFSImpl 0x466a20: the path lower-cased, the first search path that has it) finds no file: Warnf
// "Movie file \"%s\" doesn't exist." (0xe49428) and 0. The file is memory-mapped whole; no bytes: 0. The header
// read (mwPlyGetHdrInf 0xac8df0) must give a program stream with video (its type 1 or 3), else Warnf "%s is not a
// valid SFD file." (0xe49244) and 0. Then, in floats (0x874ec4, SSE):
//   frames / (fps1000 * 0.001f)        (cvtsi2ss both, mulss by 0.001f at 0xdff0ac, divss)
// e.g. 210 frames at 30000 -> 6.9999995 (FMV_loading02.sfd), not 7: 30000 * 0.001f rounds to 30.000002. A file
// whose header gives no frame count divides -1.
int l_GetMovieDuration(lua_State* L) {
  const int n = lua_gettop(L);
  if (n != 1) luaL_error(L, "%s\n  expected %d args, but got %d", "GetMovieDuration(localFileName)", 1, n);
  const char* name = lua_tostring(L, 1);
  if (!name) luaL_typerror(L, 1, "string");
  float seconds = 0.0f;
  const std::optional<std::string> data = GetVfs(L)->ReadFile(name);
  if (!data) {
    Logf(LogLevel::Warning, "Movie file \"%s\" doesn't exist.", name);
  } else if (!data->empty()) {
    const sfd::Bytes b{reinterpret_cast<const unsigned char*>(data->data()), data->size()};
    int32_t frames = 0;
    int fps1000 = 0;
    if (sfd::Analyze(b, frames, fps1000))
      seconds = static_cast<float>(frames) / (static_cast<float>(fps1000) * 0.001f);
    else
      Logf(LogLevel::Warning, "%s is not a valid SFD file.", name);
  }
  lua_pushnumber(L, seconds);
  return 1;
}

int l_STR_xtoi(lua_State* L) {
  const char* s = luaL_checkstring(L, 1);
  lua_pushnumber(L, static_cast<lua_Number>(static_cast<int>(lua_gpg_strtoul32(s, nullptr, 16))));
  return 1;
}

int l_STR_itox(lua_State* L) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%x", static_cast<unsigned>(static_cast<int>(luaL_checknumber(L, 1))));
  lua_pushstring(L, buf);
  return 1;
}

size_t Utf8Next(const std::string& s, size_t i) {
  unsigned char c = static_cast<unsigned char>(s[i]);
  size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
  return std::min(s.size(), i + n);
}

int l_STR_Utf8Len(lua_State* L) {
  std::string s = luaL_checkstring(L, 1);
  int n = 0;
  for (size_t i = 0; i < s.size(); i = Utf8Next(s, i)) ++n;
  lua_pushnumber(L, static_cast<lua_Number>(n));
  return 1;
}

int l_STR_Utf8SubString(lua_State* L) {
  std::string s = luaL_checkstring(L, 1);
  int start = static_cast<int>(luaL_checknumber(L, 2));
  int count = static_cast<int>(luaL_checknumber(L, 3));
  size_t i = 0;
  for (int k = 1; k < start && i < s.size(); ++k) i = Utf8Next(s, i);
  size_t j = i;
  for (int k = 0; k < count && j < s.size(); ++k) j = Utf8Next(s, j);
  lua_pushstring(L, s.substr(i, j - i).c_str());
  return 1;
}

int l_STR_GetTokens(lua_State* L) {
  std::string s = luaL_checkstring(L, 1);
  std::string delim = luaL_checkstring(L, 2);
  lua_newtable(L);
  int idx = 1;
  size_t i = 0;
  while (i < s.size()) {
    size_t j = s.find_first_of(delim, i);
    if (j == std::string::npos) j = s.size();
    if (j > i) {
      lua_pushstring(L, s.substr(i, j - i).c_str());
      lua_rawseti(L, -2, idx++);
    }
    i = j + 1;
  }
  return 1;
}

// GetVersion() -> "1.5.<game version>": Moho::GetEngineVersion 0x4d3d30, "%1.1f.%i" of 1.5 (0xe4f820) and the build
// (0xeff in FAF 3839, 0xf00 in 3840, 0xf01 in 3841: 0x4d3d3f). (Was "1.5.3599", the stock game's.)
int l_GetVersion(lua_State* L) {
  const ScriptState* st = ScriptState::From(L);
  char buf[32];
  snprintf(buf, sizeof buf, "1.5.%d", st ? st->gameVersion : 3839);
  lua_pushstring(L, buf);
  return 1;
}

int l_MATH_IRound(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(std::nearbyint(luaL_checknumber(L, 1))));
  return 1;
}

int l_MATH_Lerp(lua_State* L) {
  float s = luaL_checknumber(L, 1);
  if (lua_gettop(L) >= 5) {
    float smin = luaL_checknumber(L, 2), smax = luaL_checknumber(L, 3);
    float a = luaL_checknumber(L, 4), b = luaL_checknumber(L, 5);
    float t = (s - smin) / (smax - smin);
    lua_pushnumber(L, a + (b - a) * t);
  } else {
    float a = luaL_checknumber(L, 2), b = luaL_checknumber(L, 3);
    lua_pushnumber(L, a + (b - a) * s);
  }
  return 1;
}

// --- vectors: tables {x, y, z} sharing a metatable that maps .x/.y/.z to [1]/[2]/[3] ---
const char* kVectorMeta = "moho.Vector";

float VecComp(lua_State* L, int idx, int k) {
  lua_rawgeti(L, idx, k);
  float v = static_cast<float>(lua_tonumber(L, -1));
  lua_pop(L, 1);
  return v;
}

// The original's vector metatable: the table must be a table, the key one of "x", "y", "z"
// (mapped to [1], [2], [3]); anything else is an argument error.
int VectorAxis(lua_State* L) {
  if (!lua_istable(L, 1)) luaL_argerror(L, 1, "Vector expected");
  const char* k = lua_tostring(L, 2);
  if (!k) luaL_argerror(L, 2, "'x', 'y', or 'z' expected");
  int axis = k[0] - 'w';
  if (axis < 1 || axis > 3 || k[1] != 0) luaL_argerror(L, 2, "'x', 'y', or 'z' expected");
  return axis;
}

int l_Vector_index(lua_State* L) {
  lua_rawgeti(L, 1, VectorAxis(L));
  return 1;
}

// The original's metatable holds a __newindex too (0x4cf9c0: the axis test, then lua_rawseti), but it is never run:
// luaV_settable 0x929450 is patched (jmp 0x128c5d6, FAF's exe patch; luaV_execute's three stores 0x92a12e / 0x92a1b3 /
// 0x92a1d9 and lua_settable 0x90d28d all go through it), and the patched settable calls a __newindex only when it is a
// Lua function (0x128c659: tt == 7; a C function is tt 6, "cfunction" in the type names 0xd474d8, which the stock body
// 0x9294dd accepted by `or 1`). Any other __newindex is taken as the next table to store into (0x128c65e), and
// luaT_gettmbyobj 0x928450 hands back a per-type object for a function (G + 0xd4 + tt * 8): no error, and the vector
// keeps its [1], [2], [3]. The slot luaH_set 0x927560 made for the key stays nil, so v.y still reads [2] (luaV_index
// 0x929bf0 runs a C __index). So `v.y = n` changes nothing. Seen (weapons range m_aeoland1, BlackOps bal0401
// BoomWeapon, BAL0401_Script.lua 86-93: pos = GetCurrentTargetPos(); pos.y = pos.y + 200; pos.x / pos.z + Random(-8, 8);
// Warp(shell, pos)): the original's shells land on the target point in the beat after they are made (the 2000 + 800
// rings of GoldLaserBombEffectController01 hit the target every time, two beats after each shell), ours went 200 up
// and fell somewhere near it.
int l_Vector_newindex(lua_State*) { return 0; }

int l_Vector(lua_State* L) {
  PushVector(L, luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3));
  return 1;
}

int l_Vector2(lua_State* L) {
  float x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2);
  lua_newtable(L);
  lua_pushnumber(L, x);
  lua_rawseti(L, -2, 1);
  lua_pushnumber(L, y);
  lua_rawseti(L, -2, 2);
  lua_pushstring(L, kVectorMeta);
  lua_rawget(L, LUA_REGISTRYINDEX);
  lua_setmetatable(L, -2);
  return 1;
}

int l_Rect(lua_State* L) {
  static const char* keys[] = {"x0", "y0", "x1", "y1"};
  lua_newtable(L);
  for (int i = 0; i < 4; ++i) {
    lua_pushstring(L, keys[i]);
    lua_pushnumber(L, luaL_checknumber(L, i + 1));
    lua_rawset(L, -3);
  }
  return 1;
}

int l_VDist2(lua_State* L) {
  const lua_Number x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2);
  const lua_Number x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
  lua_pushnumber(L, VDist2Of(x1, y1, x2, y2));
  return 1;
}
int l_VDist2Sq(lua_State* L) {
  float dx = luaL_checknumber(L, 1) - luaL_checknumber(L, 3);
  float dy = luaL_checknumber(L, 2) - luaL_checknumber(L, 4);
  lua_pushnumber(L, dx * dx + dy * dy);
  return 1;
}
int l_VDist3Sq(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  float dx = VecComp(L, 1, 1) - VecComp(L, 2, 1), dy = VecComp(L, 1, 2) - VecComp(L, 2, 2),
        dz = VecComp(L, 1, 3) - VecComp(L, 2, 3);
  lua_pushnumber(L, dx * dx + dy * dy + dz * dz);
  return 1;
}
int l_VDist3(lua_State* L) {
  l_VDist3Sq(L);
  lua_pushnumber(L, std::sqrt(lua_tonumber(L, -1)));
  return 1;
}
int l_VDot(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  // (0x4d1776: summed z, y, then x; each product and sum rounded to float)
  const float zz = VecComp(L, 1, 3) * VecComp(L, 2, 3), yy = VecComp(L, 1, 2) * VecComp(L, 2, 2),
              xx = VecComp(L, 1, 1) * VecComp(L, 2, 1);
  lua_pushnumber(L, (zz + yy) + xx);
  return 1;
}
int l_VAdd(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  PushVector(L, VecComp(L, 1, 1) + VecComp(L, 2, 1), VecComp(L, 1, 2) + VecComp(L, 2, 2),
             VecComp(L, 1, 3) + VecComp(L, 2, 3));
  return 1;
}
int l_VDiff(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  PushVector(L, VecComp(L, 1, 1) - VecComp(L, 2, 1), VecComp(L, 1, 2) - VecComp(L, 2, 2),
             VecComp(L, 1, 3) - VecComp(L, 2, 3));
  return 1;
}
int l_VMult(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  float s = luaL_checknumber(L, 2);
  PushVector(L, VecComp(L, 1, 1) * s, VecComp(L, 1, 2) * s, VecComp(L, 1, 3) * s);
  return 1;
}
int l_VPerpDot(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  lua_pushnumber(L, VecComp(L, 1, 1) * VecComp(L, 2, 3) - VecComp(L, 1, 3) * VecComp(L, 2, 1));
  return 1;
}

// Quaternions are {x, y, z, w} tables sharing the vector metatable (FAF's utils.lua adds the
// arithmetic on it).
void PushQuat4(lua_State* L, float x, float y, float z, float w) {
  lua_newtable(L);
  float v[4] = {x, y, z, w};
  for (int i = 0; i < 4; ++i) {
    lua_pushnumber(L, v[i]);
    lua_rawseti(L, -2, i + 1);
  }
  lua_pushstring(L, kVectorMeta);
  lua_rawget(L, LUA_REGISTRYINDEX);
  lua_setmetatable(L, -2);
}

// EulerToQuaternion(roll, pitch, yaw) = qYaw(Y) * qPitch(X) * qRoll(Z); matches the original to
// the last bit (oracle probe 2026-10-08).
int l_EulerToQuaternion(lua_State* L) {
  float roll = luaL_checknumber(L, 1), pitch = luaL_checknumber(L, 2), yaw = luaL_checknumber(L, 3);
  float cy = dmath::Cos(yaw * 0.5f), sy = dmath::Sin(yaw * 0.5f);
  float cp = dmath::Cos(pitch * 0.5f), sp = dmath::Sin(pitch * 0.5f);
  float cr = dmath::Cos(roll * 0.5f), sr = dmath::Sin(roll * 0.5f);
  // qy * qp * qr with qy=(0,sy,0,cy), qp=(sp,0,0,cp), qr=(0,0,sr,cr)
  float x = cy * sp * cr + sy * cp * sr;
  float y = sy * cp * cr - cy * sp * sr;
  float z = cy * cp * sr - sy * sp * cr;
  float w = cy * cp * cr + sy * sp * sr;
  PushQuat4(L, x, y, z, w);
  return 1;
}

// OrientFromDir(v): the orientation whose forward (+Z) axis points along v: cfunc 0x50d4bd calls COORDS_Orient
// 0x50b480 (dmath::LookQuat). (Ours took atan2 / asin half angles: within one unit in the last place.)
int l_OrientFromDir(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  float q[4];
  dmath::LookQuat(VecComp(L, 1, 1), VecComp(L, 1, 2), VecComp(L, 1, 3), q);
  PushQuat4(L, q[0], q[1], q[2], q[3]);
  return 1;
}

// --- MinLerp / MinSlerp (FA exe cfuncs 0x50d7b0 / 0x50d9d0, core set 0xf59680: every state) ---
// Both cfuncs are the same frame around a different blend routine:
// - lua_gettop must be 3, else LuaState::Error 0x90c1d0 "%s\n  expected %d args, but got %d" (0xe0a220) with the
//   binding's help: lua_pushvfstring 0x90ce50 + lua_error 0x90d6c0, so no "chunk(line):" in front (luaL_error adds one);
// - alpha: lua_type(1) must be a number (a string is not taken), else LuaStackObject::TypeError 0x4154b0 "number";
//   lua_tonumber 0x90c9f0, stored as a float;
// - every type error here goes through the exe's luaG_typeerror 0x9133a0 on a copied value (not on the stack), whose
//   message is "%s expected but got %s" (0xd459b0: the op, the type name), from a C function: no position either.
//   (Our ldebug.c says "attempt to %s a %s value" there, as stock Lua 5.0 does.)
// - L (arg 2), then R (arg 3), each read whole by SCR_FromLuaCopy<Wm3::Quaternion<float>> 0x4cfbd0 (below);
// - the blend (L in ecx, R in eax, the result in ebx, alpha on the stack): func_QuatLERP 0x4eba80 / Moho::SLERP
//   0x4ebc00, pushed by SCR_ToLua<Wm3::Quaternion<float>> 0x4cfb00 = PushQuat4 (t[1..4] = x, y, z, w with the vector
//   metatable).
// Quaternions are kept here as the exe keeps Wm3::Quaternion: w, x, y, z. No game Lua calls either (FAF's
// lua/system/Blueprints.lua only copies both into its safe environment); the land-transport task that also calls
// 0x4ebc00 (CUnitCallLandTransport::TaskTick 0x600d87) is not built in ours.

// SCR_FromLuaCopy<Wm3::Quaternion<float>> 0x4cfbd0: t[1] -> x (+4), t[2] -> y (+8), t[3] -> z (+0xc), t[4] -> w (+0),
// in that order, each through LuaObject::operator[](int) 0x9091e0 (no table: luaG_typeerror "index" 0x909224; else
// the raw luaH_getnum 0x927450, no metamethods) and LuaObject::GetNumber 0x907a30 (anything but a number, a string
// or nil too: luaG_typeerror "get as number" 0x907a72).
[[noreturn]] void BlendTypeError(lua_State* L, const char* op, int idx) {  // luaG_typeerror 0x9133a0, 0xd459b0
  lua_pushfstring(L, "%s expected but got %s", op, lua_typename(L, lua_type(L, idx)));
  lua_error(L);
  std::abort();  // (lua_error does not return)
}
void QuatArgW(lua_State* L, int idx, float q[4]) {
  static const int kSlot[4] = {1, 2, 3, 0};  // t[i + 1] -> q[kSlot[i]]
  for (int i = 0; i < 4; ++i) {
    if (!lua_istable(L, idx)) BlendTypeError(L, "index", idx);
    lua_rawgeti(L, idx, i + 1);
    if (lua_type(L, -1) != LUA_TNUMBER) BlendTypeError(L, "get as number", -1);
    q[kSlot[i]] = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
  }
}

// func_QuatsNearEqual 0x4eded0: every part (w, x, y, z) within 1e-6 (0xdffbe8) of the other's: fabs (0x40dab0) of the
// float difference, fcomi then jb, so a NaN difference is "not near".
bool QuatsNearEqualW(const float a[4], const float b[4]) {
  for (int i = 0; i < 4; ++i)
    if (!(std::fabs(a[i] - b[i]) <= 9.99999997e-07f)) return false;
  return true;
}

// func_NormalizeQuatInPlace 0x4edaa0: ((w*w + x*x) + y*y) + z*z (SSE), the root by fsqrt 0x452fc0 (x87 at PC_24: a
// float), above 1e-6 (0xd71bfc) each part times 1 / length (w, x first, then 1 / length times y, z), else all zero
// (a NaN length too: jbe). (The same routine as vm::NormalizeQuatExe in sim/vecmath.h.)
void NormalizeQuatW(float q[4]) {
  const float len = std::sqrt(((q[0] * q[0] + q[1] * q[1]) + q[2] * q[2]) + q[3] * q[3]);
  if (!(len > 9.99999997e-07f)) {
    q[0] = q[1] = q[2] = q[3] = 0.0f;
    return;
  }
  const float inv = 1.0f / len;
  q[0] *= inv;
  q[1] *= inv;
  q[2] = inv * q[2];
  q[3] = inv * q[3];
}

// The common start of 0x4eba80 (0x4ebab0..0x4ebb5b) and 0x4ebc00 (0x4ebc36..0x4ebd2e): alpha clamped to [0, 1]
// (comiss 1 > t, else 1, NaN included; then 0 > t gives 0), the dot product ((Lw*Rw + Lx*Rx) + Ly*Ry) + Lz*Rz in
// floats, and when 0 > dot every part of R AND the dot replaced by -0.0 - x (0xe4f748): the shorter arc. Returns the
// clamped alpha.
float BlendStartW(const float l[4], float r[4], float t, float* dot) {
  if (!(1.0f > t)) t = 1.0f;
  if (0.0f > t) t = 0.0f;
  float d = ((l[0] * r[0] + l[1] * r[1]) + l[2] * r[2]) + l[3] * r[3];
  if (0.0f > d) {
    for (int i = 0; i < 4; ++i) r[i] = -0.0f - r[i];
    d = -0.0f - d;
  }
  *dot = d;
  return t;
}

// The lerp of 0x4eba80 (0x4ebb5e..0x4ebbc0, also 0x4ebc00's fallback 0x4ebe1b..0x4ebe7f): each part
// L * (1 - t) + t * R (SSE floats), then normalised by 0x4edaa0.
void LerpNormW(const float l[4], const float r[4], float t, float out[4]) {
  const float s = 1.0f - t;
  for (int i = 0; i < 4; ++i) out[i] = l[i] * s + t * r[i];
  NormalizeQuatW(out);
}

// func_QuatLERP 0x4eba80 (vm::NlerpExe in sim/vecmath.h is the same routine): L itself when the two are near equal
// (0x4eded0), else the start above and the normalised lerp.
void QuatLerpW(const float l[4], const float rIn[4], float t, float out[4]) {
  if (QuatsNearEqualW(l, rIn)) {
    for (int i = 0; i < 4; ++i) out[i] = l[i];
    return;
  }
  float r[4] = {rIn[0], rIn[1], rIn[2], rIn[3]};
  float d;
  t = BlendStartW(l, r, t, &d);
  LerpNormW(l, r, t, out);
}

// Moho::SLERP 0x4ebc00: L itself when near equal (0x4eded0); else the same start as 0x4eba80. Then:
// - 1 - dot (SSE) above 0.001 (0xdff0ac), else the normalised lerp (0x4ebd47 jbe, a NaN too);
// - theta = acos(dot) by _CIacos 0xa8dcd0 (dmath::Acos), stored as a float (0x4ebd56 fst). The lerp also when
//   theta < 0.001 (0x4ebd62, on the wide x87 value), when pi (0xdff088, a float) - theta (float) < 0.001
//   (0x4ebd7a) or when theta is not finite (_finite 0xa83eee). With the dot made >= 0 and below 0.999 here, theta is
//   in (0.0447, pi/2], so none of the three is ever taken; they are kept as the exe has them.
// - else (0x4ebd95..0x4ebdf2, x87 at PC_24: fmul / fdiv / fadd round to float, fsin stays wide):
//     inv = 1 / fsin(theta)              (fld1, fdivrp: one rounding)
//     a   = fsin(theta * (1 - t)) * inv  (theta * (1 - t) rounded, the product rounded once)
//     b   = fsin(theta * t) * inv
//     out = L * a + R * b                (each product and the sum rounded to float), NOT normalised.
//   The wide fsin is taken as dmath::SinCos in double, each product with it rounded once to float (as motion.cpp's
//   dive step): a different float only where the wide and the double sine round apart, about 1 in 2^28 values.
void QuatSlerpW(const float l[4], const float rIn[4], float t, float out[4]) {
  if (QuatsNearEqualW(l, rIn)) {
    for (int i = 0; i < 4; ++i) out[i] = l[i];
    return;
  }
  float r[4] = {rIn[0], rIn[1], rIn[2], rIn[3]};
  float d;
  t = BlendStartW(l, r, t, &d);
  const float oneMinusT = 1.0f - t;
  if (1.0f - d > 0.00100000005f) {
    const float theta = dmath::Acos(d);
    if (!(theta < 0.00100000005f) && !(3.14159274f - theta < 0.00100000005f) && std::isfinite(theta)) {
      double s, c;
      dmath::SinCos(static_cast<double>(theta), &s, &c);
      const float inv = static_cast<float>(1.0 / s);
      dmath::SinCos(static_cast<double>(theta * oneMinusT), &s, &c);
      const float a = static_cast<float>(s * static_cast<double>(inv));
      dmath::SinCos(static_cast<double>(theta * t), &s, &c);
      const float b = static_cast<float>(s * static_cast<double>(inv));
      for (int i = 0; i < 4; ++i) out[i] = l[i] * a + r[i] * b;
      return;
    }
  }
  LerpNormW(l, r, t, out);
}

template <void (*Blend)(const float*, const float*, float, float*)>
int MinBlend(lua_State* L, const char* help) {
  const int n = lua_gettop(L);
  if (n != 3) {
    lua_pushfstring(L, "%s\n  expected %d args, but got %d", help, 3, n);
    lua_error(L);
  }
  if (lua_type(L, 1) != LUA_TNUMBER) BlendTypeError(L, "number", 1);
  const float alpha = static_cast<float>(lua_tonumber(L, 1));
  float ql[4], qr[4], q[4];
  QuatArgW(L, 2, ql);
  QuatArgW(L, 3, qr);
  Blend(ql, qr, alpha, q);
  PushQuat4(L, q[1], q[2], q[3], q[0]);
  return 1;
}

int l_MinLerp(lua_State* L) {
  return MinBlend<QuatLerpW>(
      L, "quaternion MinLerp(float alpha, quaternion L, quaternion R) - returns minimal lerp between L and R");
}
int l_MinSlerp(lua_State* L) {
  return MinBlend<QuatSlerpW>(
      L, "quaternion MinSlerp(float alpha, quaternion L, quaternion R) - returns minimal slerp between L and R");
}

int l_SecondsPerTick(lua_State* L) {
  lua_pushnumber(L, 0.1f);
  return 1;
}

int l_Noop(lua_State*) { return 0; }

int l_ReturnFirstArg(lua_State* L) {
  lua_settop(L, 1);
  return 1;
}

// Sound { Bank =, Cue =, LodCutoff = }: a sound parameters object. Blueprints are read in the rules
// state as plain tables; the table is remembered (registry "moho64.sounds", weak keys) so the copy
// of the blueprints in the sim becomes a sound object there (see sim/blueprints.cpp).
int l_Sound(lua_State* L) {
  lua_settop(L, 1);
  if (lua_istable(L, 1)) {
    lua_pushstring(L, "moho64.sounds");
    lua_rawget(L, LUA_REGISTRYINDEX);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      lua_newtable(L);
      lua_newtable(L);  // metatable: weak keys
      lua_pushstring(L, "__mode");
      lua_pushstring(L, "k");
      lua_rawset(L, -3);
      lua_setmetatable(L, -2);
      lua_pushstring(L, "moho64.sounds");
      lua_pushvalue(L, -2);
      lua_rawset(L, LUA_REGISTRYINDEX);
    }
    lua_pushvalue(L, 1);
    lua_pushboolean(L, 1);
    lua_rawset(L, -3);
    lua_pop(L, 1);
  }
  return 1;
}

// The original's colour table (FA exe 0xdff690), in its order: see color_names.inc.
struct ColorName {
  const char* name;
  uint32_t argb;  // 0xAARRGGBB
};
constexpr ColorName kColorNames[] = {
#include "script/color_names.inc"
};
static_assert(sizeof(kColorNames) / sizeof(kColorNames[0]) == 141);

// EnumColorNames() (FA exe 0x4b2f60, core set: every state, also the rules and the session-load one): with any
// argument the usual "expected 0 args" error (lua_gettop 0x90c590, LuaState::Error 0x90c1d0 with 0xe0a220 and the
// binding's help); else a new table (0 array / 0 hash slots, 0x909940) that gets, for each entry of the colour
// table until the null name, t[i] = name with i counted from 1 (LuaObject::SetString(int, const char*) 0x9084e0,
// a number key and a string value). So {"AliceBlue", ..., "transparent"}, 141 strings; the colours are not in it.
int l_EnumColorNames(lua_State* L) {
  if (lua_gettop(L) != 0)
    luaL_error(L, "%s\n  expected %d args, but got %d",
               "table EnumColorNames() - returns a table containing strings of all the color names", 0, lua_gettop(L));
  lua_newtable(L);
  int i = 1;
  for (const ColorName& c : kColorNames) {
    lua_pushstring(L, c.name);
    lua_rawseti(L, -2, i++);
  }
  return 1;
}

}  // namespace

// func_ParseColor 0x4b2b90: the names first (the table lower-cased into a map once, the text lower-cased), then the
// text's length must be 6 or 8 and every character a hex digit (0-9, a-f, A-F), shifted in; six get alpha 0xff
// (0x4b2d03).
bool DecodeColor(const char* text, uint32_t* argb) {
  if (!text) return false;
  for (const ColorName& c : kColorNames) {
    const char* a = c.name;
    const char* b = text;
    while (*a && *b && std::tolower(static_cast<unsigned char>(*a)) == std::tolower(static_cast<unsigned char>(*b))) {
      ++a;
      ++b;
    }
    if (!*a && !*b) {
      *argb = c.argb;
      return true;
    }
  }
  const size_t n = std::strlen(text);
  if (n != 6 && n != 8) return false;
  uint32_t v = 0;
  for (size_t i = 0; i < n; ++i) {
    const char ch = text[i];
    int d;
    if (ch >= '0' && ch <= '9') d = ch - '0';
    else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
    else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
    else return false;
    v = (v << 4) | static_cast<uint32_t>(d);
  }
  if (n == 6) v |= 0xff000000u;
  *argb = v;
  return true;
}

bool IsDestroyedValue(lua_State* L, int idx, bool checkGc) {
  bool destroyed = true;
  if (lua_istable(L, idx)) lua_rawgetcobject(L, idx);
  else lua_pushvalue(L, idx);
  if (lua_type(L, -1) == LUA_TUSERDATA && lua_getmetatable(L, -1)) {
    // Is it the handle's metatable (script_handle.cpp)? This was lua_rawequal with luaL_getmetatable(L,
    // "moho64.cobject"), a string pushed (looked up) at every call; now the table's address. lua_gpg_checkgc keeps
    // the collector's check that the string's push made, so a collection still falls at the same call.
    if (checkGc) lua_gpg_checkgc(L);
    if (IsObjectHandleMeta(L, -1)) {
      void** box = static_cast<void**>(lua_touserdata(L, -2));
      destroyed = !box || !*box;
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return destroyed;
}

namespace {

// IsDestroyed(obj) (FA exe 0x4c7b10): true unless obj (or its _c_object) is the handle of a live
// engine object. Nil, plain tables and other values count as destroyed.
int l_IsDestroyed(lua_State* L) {
  lua_pushboolean(L, IsDestroyedValue(L, 1, true));
  return 1;
}

int l_BlueprintLoaderUpdateProgress(lua_State* L) {
  ScriptState* st = ScriptState::From(L);
  if (st->onLoaderProgress) st->onLoaderProgress();
  return 0;
}

template <const char* Kind>
int l_RegisterBlueprint(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  ScriptState* st = ScriptState::From(L);
  if (st->onRegisterBlueprint) st->onRegisterBlueprint(L, Kind);
  return 0;
}

constexpr char kUnit[] = "Unit";
constexpr char kProp[] = "Prop";
constexpr char kProjectile[] = "Projectile";
constexpr char kMesh[] = "Mesh";
constexpr char kTrailEmitter[] = "TrailEmitter";
constexpr char kEmitter[] = "Emitter";
constexpr char kBeam[] = "Beam";
constexpr char kFootprints[] = "Footprints";

// io.dir(pattern) -- LuaPlus extension: names matching a Win32 wildcard pattern.
int l_io_dir(lua_State* L) {
  const char* pattern = luaL_checkstring(L, 1);
  std::vector<std::string> names;
  if (ScriptFileReadsAllowed()) names = hostfs::Glob(pattern);  // (else none: script_state.h)
  lua_newtable(L);
  int i = 1;
  for (const auto& n : names) {
    lua_pushstring(L, n.c_str());
    lua_rawseti(L, -2, i++);
  }
  return 1;
}

void Reg(lua_State* L, const char* name, lua_CFunction f) {
  lua_pushstring(L, name);
  lua_pushcfunction(L, f);
  lua_rawset(L, LUA_GLOBALSINDEX);
}

}  // namespace

// The vector metatable as a registry reference (an array slot: no string hashing per vector).
static int VectorMetaRef(lua_State* L) {
  ScriptState* st = ScriptState::From(L);
  if (st && st->vectorMetaRef != LUA_NOREF) return st->vectorMetaRef;
  lua_pushstring(L, kVectorMeta);
  lua_rawget(L, LUA_REGISTRYINDEX);
  int ref = luaL_ref(L, LUA_REGISTRYINDEX);
  if (st) st->vectorMetaRef = ref;
  return ref;
}

void PushVector(lua_State* L, float x, float y, float z) {
  lua_newtablesized(L, 3, 0);
  lua_pushnumber(L, x);
  lua_rawseti(L, -2, 1);
  lua_pushnumber(L, y);
  lua_rawseti(L, -2, 2);
  lua_pushnumber(L, z);
  lua_rawseti(L, -2, 3);
  lua_rawgeti(L, LUA_REGISTRYINDEX, VectorMetaRef(L));
  lua_setmetatable(L, -2);
}


void RegisterCoreBindings(ScriptState& state) {
  lua_State* L = state.L();
  // Vector metatable
  lua_pushstring(L, kVectorMeta);
  lua_newtable(L);
  lua_pushstring(L, "__index");
  lua_pushcfunction(L, l_Vector_index);
  lua_rawset(L, -3);
  lua_pushstring(L, "__newindex");
  lua_pushcfunction(L, l_Vector_newindex);
  lua_rawset(L, -3);
  lua_rawset(L, LUA_REGISTRYINDEX);

  Reg(L, "LOG", l_LOG);
  Reg(L, "WARN", l_WARN);
  Reg(L, "SPEW", l_SPEW);
  Reg(L, "_ALERT", l_LOG);
  Reg(L, "print", l_print);
  Reg(L, "doscript", l_doscript);
  Reg(L, "DiskFindFiles", l_DiskFindFiles);
  Reg(L, "DiskGetFileInfo", l_DiskGetFileInfo);
  Reg(L, "DiskToLocal", l_DiskToLocal);
  Reg(L, "Basename", l_Basename);
  Reg(L, "Dirname", l_Dirname);
  Reg(L, "FileCollapsePath", l_FileCollapsePath);
  Reg(L, "exists", l_exists);
  Reg(L, "GetMovieDuration", l_GetMovieDuration);
  Reg(L, "STR_xtoi", l_STR_xtoi);
  Reg(L, "STR_itox", l_STR_itox);
  Reg(L, "STR_Utf8Len", l_STR_Utf8Len);
  Reg(L, "STR_Utf8SubString", l_STR_Utf8SubString);
  Reg(L, "STR_GetTokens", l_STR_GetTokens);
  Reg(L, "GetVersion", l_GetVersion);
  Reg(L, "MATH_IRound", l_MATH_IRound);
  Reg(L, "MATH_Lerp", l_MATH_Lerp);
  Reg(L, "Vector", l_Vector);
  Reg(L, "Vector2", l_Vector2);
  Reg(L, "Rect", l_Rect);
  Reg(L, "VDist2", l_VDist2);
  Reg(L, "VDist2Sq", l_VDist2Sq);
  Reg(L, "VDist3", l_VDist3);
  Reg(L, "VDist3Sq", l_VDist3Sq);
  Reg(L, "VDot", l_VDot);
  Reg(L, "VAdd", l_VAdd);
  Reg(L, "VDiff", l_VDiff);
  Reg(L, "VMult", l_VMult);
  Reg(L, "VPerpDot", l_VPerpDot);
  Reg(L, "SecondsPerTick", l_SecondsPerTick);
  Reg(L, "EulerToQuaternion", l_EulerToQuaternion);
  Reg(L, "OrientFromDir", l_OrientFromDir);
  Reg(L, "MinLerp", l_MinLerp);
  Reg(L, "MinSlerp", l_MinSlerp);
  Reg(L, "Trace", l_Noop);
  Reg(L, "BeginLoggingStats", l_Noop);
  Reg(L, "EndLoggingStats", l_Noop);
  Reg(L, "IsDestroyed", l_IsDestroyed);
  Reg(L, "EnumColorNames", l_EnumColorNames);
  Reg(L, "Sound", l_Sound);
  Reg(L, "RPCSound", l_ReturnFirstArg);
  Reg(L, "BlueprintLoaderUpdateProgress", l_BlueprintLoaderUpdateProgress);
  Reg(L, "RegisterUnitBlueprint", l_RegisterBlueprint<kUnit>);
  Reg(L, "RegisterPropBlueprint", l_RegisterBlueprint<kProp>);
  Reg(L, "RegisterProjectileBlueprint", l_RegisterBlueprint<kProjectile>);
  Reg(L, "RegisterMeshBlueprint", l_RegisterBlueprint<kMesh>);
  Reg(L, "RegisterTrailEmitterBlueprint", l_RegisterBlueprint<kTrailEmitter>);
  Reg(L, "RegisterEmitterBlueprint", l_RegisterBlueprint<kEmitter>);
  Reg(L, "RegisterBeamBlueprint", l_RegisterBlueprint<kBeam>);
  Reg(L, "SpecFootprints", l_RegisterBlueprint<kFootprints>);

  // io.dir
  lua_getglobal(L, "io");
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "dir");
    lua_pushcfunction(L, l_io_dir);
    lua_rawset(L, -3);
  }
  lua_pop(L, 1);
}

}  // namespace moho

// For the Lua math library (third_party/lua/lmathlib.c): the functions whose results the original's are not the
// correctly rounded ones. Its library (0x919a80...) is compiled to x87 instructions and runs with the precision
// control at 24 bits, where +, -, * and the square root round to float and only the transcendental instructions stay
// wide:
// - asin, acos (0x919b10, 0x919b40 -> _CIasin 0xa8de20, _CIacos 0xa8dcd0): the x87 branch, see dmath.h.
// - exp (0x919d50): x * log2(e) rounded to float, split at the nearest integer, f2xm1, then 1 + that rounded to
//   float again, fscale.
// sin, cos, tan, atan, atan2, log and log10 are one wide instruction each, stored as a float: the correctly
// rounded value. pow (0x919cb0 -> 0xa8e0e0) takes the x87 branch like acos (the same dispatcher; see moho_lua_pow),
// sqrt is fsqrt, mod is fprem, deg and rad multiply by a float constant.
extern "C" {
// acos / asin (the CRT's x87 cores _CIacos 0xa8dd28 / _CIasin 0xa8de78): a NaN stays as it is, outside [-1, 1]
// (and +-inf) the x87 indefinite -QNaN (0xa8ddaa: fld [0xf3f200]), +-1 exactly as dmath's ends
static float LuaIndefinite() {
  const uint32_t b = 0xffc00000u;
  float f;
  std::memcpy(&f, &b, sizeof f);
  return f;
}
float moho_lua_acos(float x) {
  if (x != x) return x;
  if (x > 1.0f || x < -1.0f) return LuaIndefinite();
  return moho::dmath::Acos(x);
}
float moho_lua_asin(float x) {
  if (x != x) return x;
  if (x > 1.0f || x < -1.0f) return LuaIndefinite();
  return moho::dmath::Asin(x);
}
// pow (math_pow 0x919cb0 -> 0xa8e0e0): the same dispatcher as acos (0xa8dcd0), so the x87 branch 0xa8e11b ->
// 0xa8e13d, with the control word through 0xaa7bd5 (the precision bits kept: 24 on the sim thread). For a finite
// x > 0: fyl2x (z = y log2 x, wide), then 2^z by 0xaa7bc0: n = frndint(z), f = n - z rounded to 24 bits (fsubr) and
// negated, f2xm1 (wide), 1 + that rounded to 24 bits (fld1 faddp), fscale by n. So the result is 2^n times a
// 24-bit 2^f, often a unit in the last place away from the correctly rounded power: a square is off in about 4 of
// 100 (Naval, tick 436: a Seraphim tactical missile's glide turn rate, FAF's AverageSpeedOverDistance squares its
// speed 14.764708 to 217.9966, not 217.99658, and SetTurnRate gets 88.6820068 where ours had 88.6819992).
// x < 0: an integer y (0xa8e302: y == frndint(y); odd when y/2 is not) takes |x| and negates for odd y, any other y
// gives the indefinite -QNaN (0xa8e2f2: fld [0xf3f200]). x = +-0 (0xa8e273): y = 0 gives 1; y < 0 gives inf
// (0xf3f3a0), y > 0 gives 0, negative when x is -0 and y odd. A NaN in either (0xa8e1d4 / 0xa8e1f0: faddp) gives a
// NaN. The infinities go to a helper (0xaaa18b) not ported: the C library's pow stands in for it.
// Ours takes z = y log2 x as a double-double (fma), close enough to the wide fyl2x that the two 24-bit roundings
// come out the same (20000 random arguments against an 80-bit model: no difference).
float moho_lua_pow(float x, float y) {
  if (x != x || y != y) return x + y;
  if (std::isinf(x) || std::isinf(y)) return static_cast<float>(std::pow(static_cast<double>(x), static_cast<double>(y)));
  const double yd = y;
  auto parity = [](double v) {  // 0xa8e302: 0 not an integer, 1 odd, 2 even
    if (std::nearbyint(v) != v) return 0;
    const double h = v * 0.5;
    return std::nearbyint(h) != h ? 1 : 2;
  };
  bool negate = false;
  if (x == 0.0f) {
    if (y == 0.0f) return 1.0f;
    const bool neg = std::signbit(x) && parity(yd) == 1;
    const float r = y < 0.0f ? HUGE_VALF : 0.0f;
    return neg ? -r : r;
  }
  if (x < 0.0f) {
    const int k = parity(yd);
    if (k == 0) return LuaIndefinite();
    negate = (k == 1);
  }
  // (dmath's log2 and 2^f, here and in exp below: the C library's are not the same in every library and version)
  const double L = moho::dmath::Log2d(std::fabs(static_cast<double>(x)));
  const double hi = yd * L;
  const double lo = std::fma(yd, L, -hi);
  double n = std::nearbyint(hi);  // frndint of the wide z = hi + lo
  if (hi - n == 0.5 && lo > 0.0) n += 1.0;  // (a tie in hi only: the wide z lies past it)
  else if (hi - n == -0.5 && lo < 0.0) n -= 1.0;
  const float f = static_cast<float>((hi - n) + lo);              // fsubr at PC_24 (and fchs)
  const float one = static_cast<float>(moho::dmath::Exp2d(static_cast<double>(f)));  // f2xm1, fld1 faddp at PC_24
  const double e = n > 4096.0 ? 4096.0 : (n < -4096.0 ? -4096.0 : n);
  const float r = static_cast<float>(std::ldexp(static_cast<double>(one), static_cast<int>(e)));  // fscale, fstp
  return negate ? -r : r;
}
float moho_lua_exp(float x) {
  if (!(x == x)) return x;
  const float t = static_cast<float>(static_cast<double>(x) * 1.4426950408889634074);
  if (t > 200.0f) return HUGE_VALF;
  if (t < -200.0f) return 0.0f;
  const float n = std::nearbyint(t);
  const float f = t - n;
  const float g = static_cast<float>(1.0 + (moho::dmath::Exp2d(static_cast<double>(f)) - 1.0));
  return std::ldexp(g, static_cast<int>(n));
}
}
