// The player's own files, as the game's scripts see them: replays and saved games ("special
// files" in the original, FA exe USER_GetSpecialFiles 0x8ca650 and the bindings at 0x844120..
// 0x846280), starting a replay (LaunchReplaySession 0x876e50) and a saved game (LoadSavedGame
// 0x880cc0).
//
// Where they are: in the original, <documents>/My Games/Gas Powered Games/Supreme Commander Forged
// Alliance/replays/<profile>/<name>.SCFAReplay (savegames/ and .SCFASaveGame for saved games). Here the
// same layout under the player's folder the host names (UserState::Config::userDir: the folder of
// the preferences file), so a lab's files stay in the lab.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "core/hostfs.h"
#include "core/log.h"
#include "script/lua.hpp"
#include "sim/replay.h"
#include "sim/session.h"
#include "user/bindings.h"
#include "user/notices.h"
#include "user/replay_timeline.h"
#include "user/user_state.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

namespace moho::ui {
namespace {

namespace fs = std::filesystem;

// (UTF-8 text and paths both ways; std::filesystem's own u8 forms are char8_t under C++20)
fs::path PathOf(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string TextOf(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

// The folder and the extension of a kind of special file (the original's three: Replay,
// SaveGame, CampaignSave). READ 2026-10-18: an extension is "SCFA" (0xe4ddac, kept at 0xf5b9f8)
// and the kind's name, made at start-up: USER_GetReplayExt 0x8ca450 "Replay" (0xe164f4),
// USER_GetSaveGameExt 0x8ca380 "SaveGame" (0xe4e1ac), USER_GetCampaignSaveExt 0x8ca470
// "CampaignSave" (0xe4e1cc); USER_GetSpecialFiles 0x8ca650 puts a campaign save in the saved
// games' folder (USER_GetSaveGameDir 0x8ca2d0, "savegames" 0xe4e1a0). (The player's own saves of
// the original are so named: 1.SCFASaveGame, First expansion.SCFACampaignSave.)
bool KindOf(const std::string& type, const char** folder, const char** extension) {
  if (type == "Replay") return *folder = "replays", *extension = "SCFAReplay", true;
  if (type == "SaveGame") return *folder = "savegames", *extension = "SCFASaveGame", true;
  if (type == "CampaignSave") return *folder = "savegames", *extension = "SCFACampaignSave", true;
  return false;
}
// The kind's folder, with a slash at its end (the scripts add "<profile>/<name>.<ext>" to it);
// raises the original's error for an unknown kind.
std::string FolderOf(lua_State* L, const std::string& type, const char** extension) {
  const char* folder = nullptr;
  if (!KindOf(type, &folder, extension)) luaL_error(L, "Invalid special file type %s", type.c_str());
  std::string base = UserState::From(L)->config().userDir;
  if (base.empty()) base = ".";
  std::string dir = hostfs::CleanPath(base + "/" + folder);
  std::error_code ec;
  fs::create_directories(PathOf(dir), ec);
  return dir + "/";
}
// Where Windows does not mind the case of a name, Linux does: the file as it is written on the disk, where one of that
// name is there in any case; a new file goes into the folder that is there in any case; else the path as it is. The
// path as it is comes first when it is there (two profiles' folders may differ in case only). (The game's file dialog
// asks for the player's own files under string.lower of the profile's name, filepicker.lua: the first game saved on a
// Linux laptop could not be loaded, 2026-12-22.)
std::string AsOnDisk(const std::string& path) {
#ifndef _WIN32
  std::error_code ec;
  if (fs::exists(PathOf(path), ec)) return path;
  if (std::string there = hostfs::Resolve(path); !there.empty()) return there;
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return path;
  if (fs::exists(PathOf(path.substr(0, slash)), ec)) return path;
  if (const std::string folder = hostfs::Resolve(path.substr(0, slash)); !folder.empty()) return folder + path.substr(slash);
#endif
  return path;
}
std::string FileOf(lua_State* L, int first) {
  const std::string profile = luaL_checkstring(L, first), name = luaL_checkstring(L, first + 1), type = luaL_checkstring(L, first + 2);
  const char* extension = nullptr;
  const std::string dir = FolderOf(L, type, &extension);
  return AsOnDisk(dir + profile + "/" + name + "." + extension);
}
bool PlainNames(lua_State* L, int first, const char* who) {
  const std::string profile = luaL_checkstring(L, first), name = luaL_checkstring(L, first + 1);
  if (PlainFileName(profile) && PlainFileName(name)) return true;
  Logf(LogLevel::Warning, "moho64ui: %s: \"%s\" / \"%s\" are not the names of a profile and a file", who, profile.c_str(), name.c_str());
  return false;
}
// The file of the player's that a script's path means: <the kind's folder>/<profile>/<name>.<extension> for one of the
// `types`; "" for any other path.
std::string OwnFile(lua_State* L, const std::string& path, std::initializer_list<const char*> types) {
  const std::string clean = hostfs::CleanPath(path);
  for (const char* type : types) {
    const char* extension = nullptr;
    const std::string dir = FolderOf(L, type, &extension), end = hostfs::ToLower(std::string(".") + extension);
    if (clean.size() <= dir.size() || hostfs::ToLower(clean.substr(0, dir.size())) != hostfs::ToLower(dir)) continue;
    const std::string rest = clean.substr(dir.size());
    const size_t slash = rest.find('/');
    if (slash == std::string::npos || rest.size() - slash - 1 <= end.size() || hostfs::ToLower(rest.substr(rest.size() - end.size())) != end) continue;
    if (!PlainFileName(rest.substr(0, slash)) || !PlainFileName(rest.substr(slash + 1, rest.size() - slash - 1 - end.size()))) continue;
    return dir + rest;
  }
  return "";
}
// The file, when the program's command line names it (a double click on it, FAF's client): the player's own word.
std::string NamedAtStart(lua_State* L, const std::string& path) {
  for (const std::string& arg : UserState::From(L)->config().gameArgs)
    if (arg == path) return AsOnDisk(path);
  return "";
}
void SetField(lua_State* L, const char* key, lua_Number v) {
  lua_pushstring(L, key);
  lua_pushnumber(L, v);
  lua_rawset(L, -3);
}

// GetSpecialFolder(type) (FA exe 0x844cb0, read 2026-10-16): the folder of a kind of the player's
// files, a slash at its end: "SaveGame" and "CampaignSave" the saved games' (savegames/), "Replay"
// the replays' (replays/); "SFT_" before the name may be left out and the case does not count, or
// the kind's number is given; 2, by its number only, the screenshots' (screenshots/, made when it
// is not there). Under the player's folder (as FolderOf). Another kind: the original's error.
int l_GetSpecialFolder(lua_State* L) {
  if (lua_gettop(L) != 1)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "string GetSpecialFolder(string type)", 1, lua_gettop(L));
  const std::string type = luaL_checkstring(L, 1);
  std::string name = type;
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (name.rfind("sft_", 0) == 0) name = name.substr(4);
  int kind = -1;
  if (name == "savegame") kind = 0;
  else if (name == "replay") kind = 1;
  else if (name == "campaignsave") kind = 3;
  else if (!name.empty() && name.find_first_not_of("0123456789") == std::string::npos && name.size() < 4) kind = std::stoi(name);
  if (kind < 0 || kind > 3) return luaL_error(L, "Invalid special file type %s", type.c_str());
  std::string base = UserState::From(L)->config().userDir;
  if (base.empty()) base = ".";
  const char* folder = kind == 1 ? "replays" : kind == 2 ? "screenshots" : "savegames";
  const std::string dir = hostfs::CleanPath(base + "/" + folder);
  if (kind == 2) {
    std::error_code ec;
    fs::create_directories(PathOf(dir), ec);
    if (ec) return luaL_error(L, "Unable to create directory %s", dir.c_str());
  }
  lua_pushstring(L, (dir + "/").c_str());
  return 1;
}

// GetSpecialFiles(type) -> {directory = "<folder>/", extension = "<ext>", files = {[profile] =
// {name, ...}}}: every profile's folder and the files of the kind in it, names without the
// extension.
int l_GetSpecialFiles(lua_State* L) {
  const char* extension = nullptr;
  const std::string dir = FolderOf(L, luaL_checkstring(L, 1), &extension);
  const std::string suffix = hostfs::ToLower(std::string(".") + extension);
  lua_newtable(L);
  lua_pushstring(L, "files");
  lua_newtable(L);
  for (const std::string& profile : hostfs::ListDirectory(dir)) {
    if (!hostfs::IsDirectory(dir + profile)) continue;
    lua_pushstring(L, profile.c_str());
    lua_newtable(L);
    int n = 0;
    for (const std::string& name : hostfs::ListDirectory(dir + profile)) {
      if (name.size() <= suffix.size() || hostfs::ToLower(name.substr(name.size() - suffix.size())) != suffix) continue;
      lua_pushstring(L, name.substr(0, name.size() - suffix.size()).c_str());
      lua_rawseti(L, -2, ++n);
    }
    lua_rawset(L, -3);
  }
  lua_rawset(L, -3);
  lua_pushstring(L, "directory");
  lua_pushstring(L, dir.c_str());
  lua_rawset(L, -3);
  lua_pushstring(L, "extension");
  lua_pushstring(L, extension);
  lua_rawset(L, -3);
  return 1;
}

// GetSpecialFilePath(profile, name, type) -> the file's path.
int l_GetSpecialFilePath(lua_State* L) {
  lua_pushstring(L, FileOf(L, 1).c_str());
  return 1;
}

// GetSpecialFileInfo(profile, name, type) -> {IsFolder, ReadOnly, SizeBytes, TimeStamp (the
// file's write time as 16 hex digits of Windows' 100 ns count, so that it sorts as text),
// WriteTime = {year, month, mday, wday, hour, minute, second}} (FA exe 0x8455c0), or false when
// there is no such file. (The time's fields are local time: INFERRED.)
int l_GetSpecialFileInfo(lua_State* L) {
  const std::string file = FileOf(L, 1);
  const auto stat = PlainNames(L, 1, "GetSpecialFileInfo") ? hostfs::Stat(file) : std::nullopt;
  if (!stat) {
    lua_pushboolean(L, 0);
    return 1;
  }
  lua_newtable(L);
  lua_pushstring(L, "IsFolder");
  lua_pushboolean(L, stat->isFolder);
  lua_rawset(L, -3);
  lua_pushstring(L, "ReadOnly");
  lua_pushboolean(L, stat->isReadOnly);
  lua_rawset(L, -3);
  SetField(L, "SizeBytes", static_cast<lua_Number>(stat->size));
  char stamp[32];
  const unsigned long long ticks = (static_cast<unsigned long long>(stat->writeTime) + 11644473600ULL) * 10000000ULL;
  std::snprintf(stamp, sizeof stamp, "%016llx", ticks);
  lua_pushstring(L, "TimeStamp");
  lua_pushstring(L, stamp);
  lua_rawset(L, -3);
  const std::time_t t = static_cast<std::time_t>(stat->writeTime);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  lua_pushstring(L, "WriteTime");
  lua_newtable(L);
  SetField(L, "year", local.tm_year + 1900);
  SetField(L, "month", local.tm_mon + 1);
  SetField(L, "mday", local.tm_mday);
  SetField(L, "wday", local.tm_wday);
  SetField(L, "hour", local.tm_hour);
  SetField(L, "minute", local.tm_min);
  SetField(L, "second", local.tm_sec);
  lua_rawset(L, -3);
  return 1;
}

// A file or folder of the player's to the recycle bin (Windows' own, where it can be put back: the
// original's DISK_Recycle 0x45a7a0, SHFileOperationW FO_DELETE with flags 0x454; elsewhere into
// `recycled`, a folder beside the kinds' folders, under the same name, a number added if taken).
void Recycle(const std::string& path, const char* who) {
#ifdef _WIN32
  std::wstring from = PathOf(path).wstring();
  std::replace(from.begin(), from.end(), L'/', L'\\');
  from.push_back(L'\0');  // (the list of names ends in two zeros)
  SHFILEOPSTRUCTW op{};
  op.wFunc = FO_DELETE;
  op.pFrom = from.c_str();
  op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
  if (SHFileOperationW(&op) != 0) Logf(LogLevel::Warning, "moho64ui: %s: %s could not go to the recycle bin", who, path.c_str());
#else
  std::error_code ec;
  const fs::path p = PathOf(path);
  const fs::path to = p.parent_path().parent_path().parent_path() / "recycled";
  fs::create_directories(to, ec);
  fs::path target = to / p.filename();
  for (int i = 2; fs::exists(target, ec); ++i) target = to / (TextOf(p.filename()) + " " + std::to_string(i));
  fs::rename(p, target, ec);
  if (ec) Logf(LogLevel::Warning, "moho64ui: %s: %s could not go to %s", who, path.c_str(), TextOf(to).c_str());
#endif
}

// RemoveSpecialFile(profile, name, type): the player deleted it in the game's file dialog, which
// asks "Are you sure you want to move this file to the recycle bin?": so it goes to the recycle
// bin.
int l_RemoveSpecialFile(lua_State* L) {
  const std::string file = FileOf(L, 1);
  if (!PlainNames(L, 1, "RemoveSpecialFile") || !hostfs::IsFile(file)) return 0;
  Recycle(file, "RemoveSpecialFile");
  // (ours: a replay's bookmarks beside it go with it, user/replay_timeline.h ReplayBookmarksFile)
  const std::string bookmarks = ReplayBookmarksFile(file);
  if (hostfs::IsFile(bookmarks)) Recycle(bookmarks, "RemoveSpecialFile");
  // (and its replay proof, app/game_session.h ReplayProof: <replay>.gfp)
  if (hostfs::IsFile(file + ".gfp")) Recycle(file + ".gfp", "RemoveSpecialFile");
  return 0;
}

// RemoveProfileDirectories(profile) (FA exe 0x845e70, read 2026-10-28): the profile dialog's "move all the save game
// and replay files associated with this profile to the recycle bin?": replays/<profile> and savegames/<profile> go
// there (the original makes each path twice and recycles all four, the second of each finding nothing). Ours: a name
// that is no plain one (PlainFileName) recycles nothing, so that no other folder can go.
int l_RemoveProfileDirectories(lua_State* L) {
  if (lua_gettop(L) != 1)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "RemoveProfileDirectories(string profile)", 1, lua_gettop(L));
  const std::string profile = luaL_checkstring(L, 1);
  if (!PlainFileName(profile) || profile.back() == '.' || profile.back() == ' ') {  // (Windows drops those: another profile's)
    Logf(LogLevel::Warning, "moho64ui: RemoveProfileDirectories: \"%s\" is not a profile's folder name; nothing removed", profile.c_str());
    return 0;
  }
  const char* extension = nullptr;
  for (const char* type : {"Replay", "SaveGame"}) {
    const std::string dir = FolderOf(L, type, &extension) + profile;
    if (hostfs::IsDirectory(dir)) Recycle(dir, "RemoveProfileDirectories");
  }
  return 0;
}

// CopyCurrentReplay(profile, name): the replay of the game running or last played is kept under a
// name (the game's "Save Replay" dialog).
int l_CopyCurrentReplay(lua_State* L) {
  const std::string profile = luaL_checkstring(L, 1), name = luaL_checkstring(L, 2);
  lua_settop(L, 2);
  lua_pushstring(L, "Replay");
  const std::string to = FileOf(L, 1);
  if (!PlainNames(L, 1, "CopyCurrentReplay")) return 0;
  const auto& current = UserState::From(L)->config().currentReplay;
  const std::string from = current ? current() : std::string();
  auto data = from.empty() ? std::nullopt : hostfs::ReadFile(from);
  if (!data) {
    Logf(LogLevel::Warning, "moho64ui: CopyCurrentReplay: there is no replay of a game to keep");
    AddMenuNotice("The replay could not be saved: this game has none.");
    return 0;
  }
  std::error_code ec;
  fs::create_directories(PathOf(to).parent_path(), ec);
  // (beside it and then in its place: a full drive leaves the replay kept under that name before)
  if (!hostfs::WriteFile(to + ".new", *data, true) || !hostfs::RenameOver(to + ".new", to)) {
    fs::remove(PathOf(to + ".new"), ec);
    Logf(LogLevel::Warning, "moho64ui: CopyCurrentReplay: cannot write %s", to.c_str());
    AddMenuNotice("The replay could not be saved: its file could not be written.");
    return 0;
  }
  Logf(LogLevel::Info, "moho64ui: the replay is kept as %s", to.c_str());
  if (const auto& copied = UserState::From(L)->config().replayCopied) copied(*data);  // (its moments: user/replay_moments.h)
  // (ours: the player's bookmarks of that replay go with it, when the file beside it is that replay's:
  // user/replay_timeline.h ReplayBookmarksFile)
  const std::string digest = ReplayDigest(*data);
  std::vector<ReplayBookmark> bookmarks;
  std::string why;
  if (LoadReplayBookmarks(from, digest, &bookmarks, &why) && !bookmarks.empty() && !SaveReplayBookmarks(to, digest, bookmarks, &why))
    Logf(LogLevel::Warning, "moho64ui: CopyCurrentReplay: the bookmarks: %s", why.c_str());
  // (ours: its replay proof goes with it, <replay>.gfp, as far as it is written: app/game_session.h ReplayProof; a
  // .gfp of the replay written over goes when this one has none)
  if (auto proof = hostfs::ReadFile(from + ".gfp"); proof && !proof->empty()) {
    if (!hostfs::WriteFile(to + ".gfp", *proof, true)) Logf(LogLevel::Warning, "moho64ui: CopyCurrentReplay: cannot write %s.gfp", to.c_str());
  } else if (hostfs::IsFile(to + ".gfp")) {
    std::error_code gone;
    fs::remove(PathOf(to + ".gfp"), gone);
  }
  return 0;
}

// LaunchReplaySession(file) -> true when the replay's session starts (the dialog then closes
// the front end as for a launched game), false otherwise. Ours: a replay in the player's replays folder, one out of a
// report (<the player's folder>/reports/opened), or the one the command line names (a double click, FAF's client).
int l_LaunchReplaySession(lua_State* L) {
  const std::string asked = luaL_checkstring(L, 1);
  const UserState::Config& config = UserState::From(L)->config();
  std::string file = NamedAtStart(L, asked);
  if (file.empty()) file = OwnFile(L, AsOnDisk(asked), {"Replay"});
  if (file.empty()) {
    const std::string opened = hostfs::CleanPath((config.prefsFile.empty() ? std::string(".") : TextOf(PathOf(config.prefsFile).parent_path())) + "/reports/opened") + "/";
    const std::string clean = hostfs::CleanPath(asked);
    if (clean.size() > opened.size() && hostfs::ToLower(clean.substr(0, opened.size())) == hostfs::ToLower(opened) && PlainFileName(clean.substr(opened.size()))) file = clean;
  }
  if (file.empty() && TestFileWritesAllowed()) file = AsOnDisk(asked);  // (a test run: the replays the tests know)
  std::string why = file.empty() ? "it is not one of the player's replays" : "this host cannot start a replay here";
  const bool ok = !file.empty() && config.launchReplay && config.launchReplay(L, file, &why);
  if (!ok) Logf(LogLevel::Warning, "moho64ui: LaunchReplaySession %s: %s", asked.c_str(), why.c_str());
  lua_pushboolean(L, ok);
  return 1;
}

// moho64ui_WriteFileForTests(file, bytes) -> true: the bytes written as that host file, in a test run only
// (TestFileWritesAllowed: a run with --lua or --game-lua; elsewhere nothing is written and nil comes back). The host's
// own function for tests, not the original's: a script's own io.open cannot write (the engine blocks every write of a
// script, script/script_state.cpp), and replay_play.lua makes damaged copies of a replay to see them refused.
int l_WriteFileForTests(lua_State* L) {
  const std::string file = luaL_checkstring(L, 1);
  size_t n = 0;
  const char* bytes = luaL_checklstring(L, 2, &n);
  if (!TestFileWritesAllowed()) {
    Logf(LogLevel::Warning, "moho64ui_WriteFileForTests: a file is written only in a run with --lua or --game-lua");
    return 0;
  }
  if (!hostfs::WriteFile(file, std::string(bytes, n))) return 0;
  lua_pushboolean(L, 1);
  return 1;
}

// LoadSavedGame(filename) -> true, or false and why (FA exe 0x880cc0, read 2026-10-18): the game's
// load dialog (/lua/ui/dialogs/saveload.lua DoLoad) shows the why from its SaveErrors. The
// original makes a CSavedGame of the file (0x880330): it opens it (_wfopen "rb" of the name made
// wide), reads its fixed header of 0x2028 bytes in one piece and wants "RGMH" (0x484d4752), the
// number 1 and at +0x18 the game's GUID (0x10a647c, copied at start-up from 0xf8d68c; the
// original's own saves carry it, with the header's size 0x2028 at +8); then it reads the archive
// behind it, whose header's version must be 20 (0x8804fa), and starts the session from it
// (CreateSinglePlayerSessionInfo 0x8807f0, WLD_BeginSession 0x88d060). A SaveLoadError (0x87fdc0, its text "Save/Load error <code>") gives
// false and the code: "CantOpen" (not opened), "InvalidFormat" (a short or wrong header),
// "WrongVersion"; another exception false, "InternalError" and its text; both are logged as
// "Loading save game "<file>" failed: <text>".
// Ours stops after the fixed header: the engine cannot restore a simulation from a saved game
// yet, so a save that passes it gives false, "InternalError" and that reason (OURS, until saved
// games are built: docs/ui-roadmap.md); the archive's version is not read.
int l_LoadSavedGame(lua_State* L) {
  if (lua_gettop(L) != 1)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "bool LoadSavedGame(filename)", 1, lua_gettop(L));
  const std::string asked = luaL_checkstring(L, 1), named = NamedAtStart(L, asked);
  const std::string file = named.empty() ? OwnFile(L, AsOnDisk(asked), {"SaveGame", "CampaignSave"}) : named;
  if (file.empty()) {  // (ours: a saved game lies in the player's saved games' folder)
    Logf(LogLevel::Info, "Loading save game \"%s\" failed: it is not one of the player's saved games", asked.c_str());
    lua_pushboolean(L, 0);
    lua_pushstring(L, "CantOpen");
    return 2;
  }
  if (const auto& load = UserState::From(L)->config().loadSavedGame) {  // (ours: sim/saved_game.h)
    std::string code, why;
    if (load(L, file, &code, &why)) {
      lua_pushboolean(L, 1);
      return 1;
    }
    Logf(LogLevel::Info, "Loading save game \"%s\" failed: %s (%s)", hostfs::DisplayPath(file).c_str(), code.c_str(), why.c_str());
    lua_pushboolean(L, 0);
    lua_pushstring(L, code.c_str());
    lua_pushstring(L, why.c_str());
    return 3;
  }
  const auto failed = [&](const char* code, const char* text) {
    Logf(LogLevel::Info, "Loading save game \"%s\" failed: %s", file.c_str(), text);
    lua_pushboolean(L, 0);
    lua_pushstring(L, code);
    if (std::strcmp(code, "InternalError") != 0) return 2;
    lua_pushstring(L, text);
    return 3;
  };
#ifdef _WIN32
  std::FILE* f = _wfopen(PathOf(file).wstring().c_str(), L"rb");
#else
  std::FILE* f = std::fopen(file.c_str(), "rb");
#endif
  if (!f) return failed("CantOpen", "Save/Load error CantOpen");
  std::vector<unsigned char> header(0x2028);
  const bool whole = std::fread(header.data(), header.size(), 1, f) == 1;
  std::fclose(f);
  static const unsigned char kGuid[16] = {0x3a, 0xb4, 0x42, 0xfa, 0x15, 0x1f, 0x70, 0x4f,
                                          0xb0, 0x8f, 0x3e, 0x7c, 0x02, 0x5b, 0xbc, 0x68};
  static const unsigned char kMagic[8] = {'R', 'G', 'M', 'H', 1, 0, 0, 0};  // "RGMH", then 1
  if (!whole || std::memcmp(header.data(), kMagic, sizeof kMagic) != 0 ||
      std::memcmp(header.data() + 0x18, kGuid, sizeof kGuid) != 0)
    return failed("InvalidFormat", "Save/Load error InvalidFormat");
  return failed("InternalError", "this engine cannot load a saved game yet");
}

// savedgame.lua's function `name` on the stack; false (nothing pushed) without it.
bool PushSavedGameFunction(lua_State* L, const char* name) {
  const int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/moho64ui/lua/savedgame.lua");
  if (lua_isfunction(L, -2) && lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_getfield(L, -1, name);
    if (lua_isfunction(L, -1)) {
      lua_insert(L, top + 1);
      lua_settop(L, top + 1);
      return true;
    }
  }
  Logf(LogLevel::Warning, "moho64ui: savedgame.lua has no %s", name);
  lua_settop(L, top);
  return false;
}

// What the interface's scripts keep of the running game (savedgame.lua, Collect), as bytes.
void CollectSaved(lua_State* L, std::string* sync, std::string* state) {
  const int top = lua_gettop(L);
  if (PushSavedGameFunction(L, "Collect")) {
    if (lua_pcall(L, 0, 2, 0) == 0) {
      SerializeLua(L, top + 1, sync);
      SerializeLua(L, top + 2, state);
    } else {
      Logf(LogLevel::Warning, "moho64ui: savedgame.lua: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "an error");
    }
  }
  lua_settop(L, top);
}

// InternalSaveGame(file, friendlyName, done): the game goes into the file, then done(worked, error) (FAF's save dialog
// and quick save: "Saving game..." shows until then). The friendly name is not kept: the file's own name is shown. Ours:
// a game is saved in the player's saved games' folder only.
int l_InternalSaveGame(lua_State* L) {
  const std::string file = OwnFile(L, AsOnDisk(luaL_checkstring(L, 1)), {"SaveGame", "CampaignSave"});
  luaL_checktype(L, 3, LUA_TFUNCTION);
  lua_settop(L, 3);
  std::string sync, state, why = "Saving is switched off for this start (MOHO64UI_SAVES).";
  const auto& save = UserState::From(L)->config().saveGame;
  if (file.empty()) why = "A game can be saved in the folder of the saved games only.";
  if (save && !file.empty()) {
    CollectSaved(L, &sync, &state);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_State* main = UserState::From(L)->L();  // (the script's own thread may be gone by then)
    auto done = [main, ref](bool worked, const std::string& error) {
      lua_rawgeti(main, LUA_REGISTRYINDEX, ref);
      luaL_unref(main, LUA_REGISTRYINDEX, ref);
      lua_pushboolean(main, worked);
      lua_pushstring(main, error.c_str());
      if (lua_pcall(main, 2, 0, 0) != 0) {
        Logf(LogLevel::Warning, "moho64ui: InternalSaveGame's callback: %s", lua_isstring(main, -1) ? lua_tostring(main, -1) : "an error");
        lua_pop(main, 1);
      }
    };
    if (save(file, std::move(sync), std::move(state), done, &why)) return 0;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    luaL_unref(L, LUA_REGISTRYINDEX, ref);
  }
  Logf(LogLevel::Info, "moho64ui: InternalSaveGame: %s", why.c_str());
  lua_pushboolean(L, 0);
  lua_pushstring(L, why.c_str());
  lua_call(L, 2, 0);
  return 0;
}

// moho64ui_SaveBlocked() -> why the running game cannot be saved, or nil (ours: the Esc menu's Save row, hook tabs.lua).
int l_SaveBlocked(lua_State* L) {
  const auto& blocked = UserState::From(L)->config().saveBlocked;
  const std::string why = blocked ? blocked() : std::string();
  if (why.empty()) return 0;
  lua_pushstring(L, why.c_str());
  return 1;
}

// moho64ui_OtherFiles() -> "faf" / "plain" / "original" when the replay or saved game just refused was made with other game
// files than the ones played now, "newer" when it is of a later version of this program, "map:<name>" / "mods:<names>" when its map or mods are not here as they were, once; else
// nil (ours: ui/data/lua/otherfiles.lua).
int l_OtherFiles(lua_State* L) {
  const auto& other = UserState::From(L)->config().otherFiles;
  const std::string whose = other ? other() : std::string();
  if (whose.empty()) return 0;
  lua_pushstring(L, whose.c_str());
  return 1;
}

// moho64ui_ReplayFaf() -> the version of FAF the running replay was recorded with ("3839"), once; else nil (ours:
// ui/data/hook/lua/ui/game/gamemain.lua compares it with the version that is here).
int l_ReplayFaf(lua_State* L) {
  const auto& recorded = UserState::From(L)->config().replayFaf;
  const std::string version = recorded ? recorded() : std::string();
  if (version.empty()) return 0;
  lua_pushstring(L, version.c_str());
  return 1;
}

// moho64ui_ReplayMapChanged() -> true once when the replay that runs was recorded before its map was changed (ours:
// ui/data/hook/lua/ui/game/gamemain.lua says so).
int l_ReplayMapChanged(lua_State* L) {
  const auto& changed = UserState::From(L)->config().replayMapChanged;
  lua_pushboolean(L, changed && changed() ? 1 : 0);
  return 1;
}

}  // namespace

namespace {
// Text in UTF-8 that can become a name on every system (std::filesystem::path throws on Windows for any other): no bytes
// that begin or go on nothing, none written longer than need be, no half of a surrogate pair, nothing above U+10FFFF.
bool IsUtf8(const std::string& text) {
  for (size_t i = 0; i < text.size();) {
    const unsigned char first = static_cast<unsigned char>(text[i++]);
    if (first < 0x80) continue;
    const int more = first >= 0xC2 && first <= 0xDF ? 1 : (first & 0xF0) == 0xE0 ? 2 : first >= 0xF0 && first <= 0xF4 ? 3 : 0;
    if (more == 0 || text.size() - i < static_cast<size_t>(more)) return false;
    uint32_t code = first & (0x3F >> more);
    for (int k = 0; k < more; ++k, ++i) {
      const unsigned char next = static_cast<unsigned char>(text[i]);
      if ((next & 0xC0) != 0x80) return false;
      code = code << 6 | (next & 0x3F);
    }
    if ((more == 2 && code < 0x800) || (more == 3 && code < 0x10000) || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
  }
  return true;
}
// Windows' names of devices (NUL, CON, COM1 and the rest), with any extension too: no file there on older systems.
bool IsDeviceName(const std::string& name) {
  std::string word = hostfs::ToLower(name.substr(0, name.find('.')));
  word.erase(word.find_last_not_of(' ') + 1);
  for (const char* device : {"con", "prn", "aux", "nul", "conin$", "conout$"})
    if (word == device) return true;
  if (word.compare(0, 3, "com") != 0 && word.compare(0, 3, "lpt") != 0) return false;
  const std::string number = word.substr(3);
  return (number.size() == 1 && number[0] >= '1' && number[0] <= '9') || number == "\xC2\xB9" || number == "\xC2\xB2" || number == "\xC2\xB3";
}
}  // namespace

bool PlainFileName(const std::string& name) {
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 32 || std::strchr("/\\:*?\"<>|", c)) return false;
  if (!IsUtf8(name) || IsDeviceName(name)) return false;
  return name.find_last_not_of(". ") != std::string::npos;  // (dots and spaces alone: this folder, or the one above)
}

void RestoreSavedInterface(lua_State* L, const std::string& state) {
  const int top = lua_gettop(L);
  if (PushSavedGameFunction(L, "Restore") && PushSerializedLua(L, state) && lua_pcall(L, 1, 0, 0) != 0)
    Logf(LogLevel::Warning, "moho64ui: savedgame.lua: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "an error");
  lua_settop(L, top);
}

std::string RescueGame(lua_State* L, const std::function<void()>& writeNow) {
  const auto& save = UserState::From(L)->config().saveGame;
  if (!save) return {};
  const int top = lua_gettop(L);
  std::string file;
  if (PushSavedGameFunction(L, "RescueFile")) {
    if (lua_pcall(L, 0, 1, 0) != 0)
      Logf(LogLevel::Warning, "moho64ui: savedgame.lua: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "an error");
    else if (lua_isstring(L, -1))
      file = OwnFile(L, AsOnDisk(lua_tostring(L, -1)), {"SaveGame", "CampaignSave"});
  }
  lua_settop(L, top);
  if (file.empty()) return {};
  writeNow();  // (a save the player asked for a moment ago goes first: one is written at a time)
  std::string sync, state, why;
  CollectSaved(L, &sync, &state);
  const auto worked = std::make_shared<bool>(false);
  if (!save(file, std::move(sync), std::move(state), [worked](bool ok, const std::string&) { *worked = ok; }, &why)) {
    Logf(LogLevel::Info, "moho64ui: the running game is not saved before the program closes: %s", why.c_str());
    return {};
  }
  writeNow();
  return *worked ? TextOf(PathOf(file).stem()) : std::string();
}

void RegisterSpecialFileBindings(lua_State* L) {
  SetGlobal(L, "InternalSaveGame", l_InternalSaveGame);
  SetGlobal(L, "GetSpecialFiles", l_GetSpecialFiles);
  SetGlobal(L, "GetSpecialFolder", l_GetSpecialFolder);
  SetGlobal(L, "GetSpecialFilePath", l_GetSpecialFilePath);
  SetGlobal(L, "GetSpecialFileInfo", l_GetSpecialFileInfo);
  SetGlobal(L, "RemoveSpecialFile", l_RemoveSpecialFile);
  SetGlobal(L, "RemoveProfileDirectories", l_RemoveProfileDirectories);
  SetGlobal(L, "CopyCurrentReplay", l_CopyCurrentReplay);
  SetGlobal(L, "LaunchReplaySession", l_LaunchReplaySession);
  SetGlobal(L, "LoadSavedGame", l_LoadSavedGame);
  lua_register(L, "moho64ui_SaveBlocked", l_SaveBlocked);
  lua_register(L, "moho64ui_OtherFiles", l_OtherFiles);
  lua_register(L, "moho64ui_ReplayFaf", l_ReplayFaf);
  lua_register(L, "moho64ui_ReplayMapChanged", l_ReplayMapChanged);
  lua_register(L, "moho64ui_WriteFileForTests", l_WriteFileForTests);
}

}  // namespace moho::ui
