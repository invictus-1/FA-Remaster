#include "user/translation.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>

#include "core/log.h"
#include "core/vfs.h"
#include "maui/font.h"
#include "script/script_state.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

// The character at `at` (moved past it); -1 when the bytes are no UTF-8 (cut short, too long a form, a surrogate).
int32_t NextChar(std::string_view s, size_t* at) {
  const uint8_t b = static_cast<uint8_t>(s[*at]);
  int more = 0;
  int32_t c = b;
  if (b < 0x80) return ++*at, c;
  if (b >= 0xC2 && b <= 0xDF) more = 1, c = b & 0x1F;
  else if (b >= 0xE0 && b <= 0xEF) more = 2, c = b & 0x0F;
  else if (b >= 0xF0 && b <= 0xF4) more = 3, c = b & 0x07;
  else return -1;
  if (s.size() - *at <= static_cast<size_t>(more)) return -1;
  for (int i = 1; i <= more; ++i) {
    const uint8_t n = static_cast<uint8_t>(s[*at + i]);
    if ((n & 0xC0) != 0x80) return -1;
    c = c << 6 | (n & 0x3F);
  }
  if ((more == 2 && c < 0x800) || (more == 3 && c < 0x10000) || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return -1;
  *at += static_cast<size_t>(more) + 1;
  return c;
}

// The places string.format fills in, as they are written ("%d", "%.1f", "%%"), in order; a blank is a flag to it, so
// "50 % of it" has the place "% o". A % that begins none (as in "50 % ab" or at the end) is counted in `loose`.
std::vector<std::string> Places(std::string_view s, int* loose) {
  std::vector<std::string> out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%') continue;
    size_t j = i + 1;
    while (j < s.size() && (s[j] == '-' || s[j] == '+' || s[j] == ' ' || s[j] == '#')) ++j;
    while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '.')) ++j;
    if (j < s.size() && std::string_view("cdiouxXeEfgGqs%").find(s[j]) != std::string_view::npos) {
      out.emplace_back(s.substr(i, j - i + 1));
      i = j;
    } else {
      ++*loose;
    }
  }
  return out;
}

// The game's own directives in a text, "{g PlayerName}" (LocExpand of /lua/system/Localization.lua).
std::vector<std::string> Directives(std::string_view s) {
  std::vector<std::string> out;
  for (size_t i = s.find('{'); i != std::string_view::npos; i = s.find('{', i + 1)) {
    const size_t end = s.find_first_of("{}", i + 1);
    if (end != std::string_view::npos && s[end] == '}') out.emplace_back(s.substr(i, end - i + 1));
  }
  std::sort(out.begin(), out.end());
  return out;
}

// A character that shows nothing: a reader of the file would not see that it is there. The whole class, not a list of known ones:
// Unicode's Default_Ignorable_Code_Point (all that a program may leave undrawn, the places kept free for more of them too), the line
// and paragraph separators, Braille's empty cell and the notes' anchors.
bool Hidden(int32_t c) {
  static constexpr struct { int32_t first, last; } kNothingToSee[] = {
      {0x00AD, 0x00AD}, {0x034F, 0x034F}, {0x061C, 0x061C}, {0x115F, 0x1160}, {0x17B4, 0x17B5}, {0x180B, 0x180F}, {0x200B, 0x200F},
      {0x202A, 0x202E}, {0x2060, 0x206F}, {0x3164, 0x3164}, {0xFE00, 0xFE0F}, {0xFEFF, 0xFEFF}, {0xFFA0, 0xFFA0}, {0xFFF0, 0xFFF8},
      {0x1BCA0, 0x1BCA3}, {0x1D173, 0x1D17A}, {0xE0000, 0xE0FFF},
      {0x2028, 0x2029}, {0x2800, 0x2800}, {0xFFF9, 0xFFFB}};
  for (const auto& r : kNothingToSee)
    if (c >= r.first && c <= r.last) return true;
  return false;
}

// A blank of any width: a text of these alone is an empty place on the screen.
bool Blank(int32_t c) { return c == ' ' || c == '\n' || c == 0x00A0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000; }

// The text with the wide forms of the Latin letters and marks (U+FF01 to U+FF5E, Chinese's) as the plain ones: how a reader takes them.
std::string Narrow(std::string_view s) {
  std::string out;
  for (size_t i = 0; i < s.size();) {
    const size_t from = i;
    const int32_t c = NextChar(s, &i);
    if (c < 0) return out;
    if (c >= 0xFF01 && c <= 0xFF5E) out += static_cast<char>(c - 0xFF01 + '!');
    else out.append(s.substr(from, i - from));
  }
  return out;
}

// The names with a dot in a text ("discord.gg", "game.prefs"; at least two letters after the dot, so not "z.B."), in small letters.
std::set<std::string> DottedNames(std::string_view s) {
  std::set<std::string> out;
  auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
  auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; };
  for (size_t i = 1; i + 2 < s.size(); ++i) {
    if (s[i] != '.' || !part(s[i - 1]) || !letter(s[i + 1]) || !letter(s[i + 2])) continue;
    size_t from = i, to = i + 1;
    while (from > 0 && part(s[from - 1])) --from;
    while (to < s.size() && part(s[to])) ++to;
    std::string name(s.substr(from, to - from));
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    out.insert(name);
  }
  return out;
}

// A web address in a text ("https://...", "WWW. ..."): translations come from strangers and send nobody anywhere.
bool HasAddress(std::string_view s) {
  if (s.find("://") != std::string_view::npos) return true;
  for (size_t i = 0; i + 4 <= s.size(); ++i) {
    if ((s[i] | 0x20) == 'w' && (s[i + 1] | 0x20) == 'w' && (s[i + 2] | 0x20) == 'w' && s[i + 3] == '.') return true;
  }
  return false;
}

// A text as the file writes it (\n, \\) -> as it is; false when a backslash stands before anything else.
bool Unescape(std::string_view s, std::string* out) {
  out->clear();
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\') {
      *out += s[i];
    } else {
      if (++i == s.size() || (s[i] != 'n' && s[i] != '\\')) return false;
      *out += s[i] == 'n' ? '\n' : '\\';
    }
  }
  return true;
}

int Push(lua_State* L, const Translation& t) {
  lua_newtable(L);
  for (const auto& [en, tr] : t.texts) {
    lua_pushlstring(L, en.data(), en.size());
    lua_pushlstring(L, tr.data(), tr.size());
    lua_rawset(L, -3);
  }
  lua_pushnumber(L, static_cast<lua_Number>(t.texts.size()));
  lua_pushnumber(L, t.refusedCount);
  return 3;
}

std::mutex g_loadedLock;
std::map<std::string, std::string> g_loaded;  // InLoadedLanguage's

void KeepLoaded(std::map<std::string, std::string> texts) {
  std::lock_guard<std::mutex> hold(g_loadedLock);
  g_loaded.swap(texts);
}

int l_Translation(lua_State* L) {
  std::string language = luaL_checkstring(L, 1);
  if (language.empty() || language.size() > 8) return 0;
  for (char& c : language) {
    if (!std::isalnum(static_cast<unsigned char>(c))) return 0;
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  SetTextLanguage(language);
  const Vfs* vfs = ScriptState::From(L)->vfs();
  const std::string path = "/moho64ui/loc/" + language + ".txt";
  if (!vfs) return 0;
  const auto info = vfs->GetFileInfo(path);
  if (!info) return KeepLoaded({}), 0;  // (English, or a language we have no texts for)
  if (info->size > kTranslationMostBytes) {
    Logf(LogLevel::Warning, "moho64ui: %s: too large to be a translation", path.c_str());
    return 0;
  }
  const auto file = vfs->ReadFile(path);
  if (!file) return 0;
  const Translation t = ParseTranslation(*file);
  Logf(LogLevel::Info, "moho64ui: %s: %zu texts translated, %d not yet, %d refused", path.c_str(), t.texts.size(), t.untranslated, t.refusedCount);
  for (const std::string& r : t.refused) Logf(LogLevel::Warning, "moho64ui: %s: %s", path.c_str(), r.c_str());
  KeepLoaded({t.texts.begin(), t.texts.end()});
  return Push(L, t);
}

int l_TranslationOfText(lua_State* L) {
  if (!TestFileWritesAllowed()) return 0;
  size_t n = 0;
  const char* text = luaL_checklstring(L, 1, &n);
  const Translation t = ParseTranslation(std::string_view(text, n));
  const int pushed = Push(L, t);
  std::string why;
  for (const std::string& r : t.refused) why += r + "\n";
  lua_pushlstring(L, why.data(), why.size());
  return pushed + 1;
}

}  // namespace

std::string InLoadedLanguage(const std::string& en) {
  std::lock_guard<std::mutex> hold(g_loadedLock);
  const auto found = g_loaded.find(en);
  return found == g_loaded.end() ? en : found->second;
}

std::string WhyRefused(std::string_view en, std::string_view tr) {
  if (tr.size() > std::min(kTranslationMostText, en.size() * 8 + 200)) return "too long";
  if (std::count(tr.begin(), tr.end(), '\n') > std::count(en.begin(), en.end(), '\n') + 2) return "too many line breaks";
  bool something = false;
  for (size_t i = 0; i < tr.size();) {
    const int32_t c = NextChar(tr, &i);
    if (c < 0) return "not UTF-8 text";
    something = something || !Blank(c);
    if ((c < 0x20 && c != '\n') || (c >= 0x7F && c < 0xA0)) return "a control character";
    if ((c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069)) return "a character that turns the writing direction around";
    if (Hidden(c)) return "a hidden character";
  }
  if (!something) return "nothing to read in it";
  if (tr.find("<LOC") != std::string_view::npos) return "a <LOC tag";
  const std::string plain = Narrow(tr);
  if (HasAddress(plain) && !HasAddress(en)) return "a web address";
  if (plain.find('@') != std::string::npos && en.find('@') == std::string_view::npos) return "an @ (a mail address or a name to write to)";
  const auto enNames = DottedNames(en);
  for (const std::string& name : DottedNames(plain))
    if (!enNames.count(name)) return "\"" + name + "\": an address or a file the English text does not name (or a blank is missing after a full stop)";
  int enLoose = 0, trLoose = 0;
  const auto enPlaces = Places(en, &enLoose), trPlaces = Places(tr, &trLoose);
  if (enPlaces != trPlaces) return "its places (%s, %d and the like) are not the English text's, in the same order";
  // (whatever the English has: the game gives texts without a place to string.format too, as the lobby's list of options does)
  if (trLoose > enLoose) return "a % on its own (write the word for it, or the wide form U+FF05)";
  if (Directives(en) != Directives(tr)) return "its {words} are not the English text's";
  return "";
}

Translation ParseTranslation(std::string_view file) {
  Translation out;
  auto refuse = [&](int line, const std::string& why) {
    if (++out.refusedCount <= kTranslationMostRefusedShown) out.refused.push_back("line " + std::to_string(line) + ": " + why);
  };
  if (file.size() > kTranslationMostBytes) return refuse(0, "the file is too large"), out;
  if (file.substr(0, 3) == "\xEF\xBB\xBF") file.remove_prefix(3);
  std::set<std::string> seen;
  std::string en;
  bool haveEn = false;
  int line = 0;
  for (size_t at = 0; at < file.size();) {
    size_t end = file.find('\n', at);
    if (end == std::string_view::npos) end = file.size();
    std::string_view s = file.substr(at, end - at);
    at = end + 1;
    ++line;
    if (!s.empty() && s.back() == '\r') s.remove_suffix(1);
    if (s.empty() || s[0] == '#') continue;
    const std::string_view word = s.substr(0, 3);
    std::string_view rest = s.size() > 3 ? s.substr(3) : std::string_view();
    if (!rest.empty() && rest[0] == ' ') rest.remove_prefix(1);
    std::string text;
    if (word == "en:") {
      haveEn = Unescape(rest, &en) && !en.empty();
      if (!haveEn) {
        refuse(line, "no English text, or a backslash that is not \\n or \\\\");
      } else if (en.compare(0, 4, "<LOC") == 0) {  // (the game's own texts have such keys, ours never: "<LOC _Yes>Yes" stays the game's)
        refuse(line, "an English text with a <LOC tag: that is one of the game's own");
        haveEn = false;
      }
    } else if (word == "tr:") {
      if (!haveEn) {
        refuse(line, "a translation without its English line before it");
      } else if (rest.empty()) {
        ++out.untranslated;
      } else if (!Unescape(rest, &text)) {
        refuse(line, "a backslash that is not \\n or \\\\");
      } else if (const std::string why = WhyRefused(en, text); !why.empty()) {
        refuse(line, why);
      } else if (!seen.insert(en).second) {
        refuse(line, "this English text has a translation above");
      } else {
        out.texts.emplace_back(en, text);
      }
      haveEn = false;
    } else {
      refuse(line, "the line begins with neither en: nor tr: nor #");
      haveEn = false;
    }
  }
  return out;
}

void RegisterTranslationBindings(lua_State* L) {
  lua_register(L, "moho64ui_Translation", l_Translation);
  lua_register(L, "moho64ui_TranslationOfText", l_TranslationOfText);
}

}  // namespace moho::ui
