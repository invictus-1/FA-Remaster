// The main menu's notices: see notices.h.
#include "user/notices.h"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include "script/script_state.h"
#include "user/bindings.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

std::mutex g_lock;
struct Notice {
  std::string text;                // as it is read in English
  std::string format;              // the same with %s for each part
  std::vector<std::string> parts;
};
std::vector<Notice> g_notices;  // in the order they came
std::string g_log;

// (the name as it was given, with the system's own slashes)
std::string Shown(std::string path) {
#ifdef _WIN32
  for (char& c : path)
    if (c == '/') c = '\\';
#endif
  return path;
}

int l_Notices(lua_State* L) {
  std::lock_guard<std::mutex> hold(g_lock);
  if (g_notices.empty()) return lua_pushnil(L), 1;
  lua_newtable(L);
  for (size_t i = 0; i < g_notices.size(); ++i) {
    lua_pushstring(L, g_notices[i].text.c_str());
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  lua_pushstring(L, "formats");
  lua_newtable(L);
  for (size_t i = 0; i < g_notices.size(); ++i) {
    lua_newtable(L);
    lua_pushstring(L, g_notices[i].format.c_str());
    lua_rawseti(L, -2, 1);
    for (size_t p = 0; p < g_notices[i].parts.size(); ++p) {
      lua_pushstring(L, g_notices[i].parts[p].c_str());
      lua_rawseti(L, -2, static_cast<int>(p) + 2);
    }
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  lua_rawset(L, -3);
  if (!g_log.empty()) {
    lua_pushstring(L, "log");
    lua_pushstring(L, Shown(g_log).c_str());
    lua_rawset(L, -3);
  }
  return 1;
}

int l_NoticesSeen(lua_State*) {
  std::lock_guard<std::mutex> hold(g_lock);
  g_notices.clear();
  return 0;
}

int l_AddNoticeForTests(lua_State* L) {
  if (!TestFileWritesAllowed()) return luaL_error(L, "moho64ui_AddNoticeForTests: only in a run with a test script");
  std::vector<std::string> parts;
  for (int i = 2; i <= lua_gettop(L); ++i) parts.push_back(luaL_checkstring(L, i));
  AddMenuNotice(luaL_checkstring(L, 1), std::move(parts));
  return 0;
}

}  // namespace

std::string FilledNotice(const std::string& text, const std::vector<std::string>& parts) {
  std::string out;
  size_t at = 0;
  for (const std::string& part : parts) {
    const size_t place = text.find("%s", at);
    if (place == std::string::npos) break;
    out.append(text, at, place - at).append(part);
    at = place + 2;
  }
  return out.append(text, at, std::string::npos);
}

void AddMenuNotice(const std::string& text, std::vector<std::string> parts) {
  if (text.empty()) return;
  Notice made{FilledNotice(text, parts), text, std::move(parts)};
  std::lock_guard<std::mutex> hold(g_lock);
  if (std::none_of(g_notices.begin(), g_notices.end(), [&](const Notice& n) { return n.text == made.text; })) g_notices.push_back(std::move(made));
}

void SetMenuNoticeLog(const std::string& file) {
  std::lock_guard<std::mutex> hold(g_lock);
  g_log = file;
}

std::string RunLogFile() {
  std::lock_guard<std::mutex> hold(g_lock);
  return g_log;
}

void RegisterNoticeBindings(lua_State* L) {
  SetGlobal(L, "moho64ui_Notices", l_Notices);
  SetGlobal(L, "moho64ui_NoticesSeen", l_NoticesSeen);
  SetGlobal(L, "moho64ui_AddNoticeForTests", l_AddNoticeForTests);
}

}  // namespace moho::ui
