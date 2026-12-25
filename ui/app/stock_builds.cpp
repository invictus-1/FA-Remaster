// stock_builds.cpp - see stock_builds.h.
#include "app/stock_builds.h"

#include <cctype>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <thread>
#include <utility>

#include "core/log.h"

namespace moho::ui {
namespace {

// ---- the recipe: a small JSON reader of its own, as numbers are handed on exactly as they are written ----

struct Json {
  enum Type { Null, Bool, Number, String, Array, Object } type = Null;
  std::string text;  // a string's bytes, a number's or a truth value's own letters
  std::vector<Json> items;
  std::vector<std::pair<std::string, Json>> fields;

  const Json* Find(std::string_view key) const {
    for (const auto& f : fields)
      if (f.first == key) return &f.second;
    return nullptr;
  }
};

struct JsonReader {
  std::string_view s;
  size_t p = 0;

  void Space() {
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
  }
  bool Take(char c) {
    Space();
    if (p >= s.size() || s[p] != c) return false;
    ++p;
    return true;
  }
  bool Hex4(uint32_t* v) {
    *v = 0;
    for (int i = 0; i < 4; ++i, ++p) {
      if (p >= s.size() || !std::isxdigit(static_cast<unsigned char>(s[p]))) return false;
      const char c = s[p];
      *v = *v * 16 + static_cast<uint32_t>(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return true;
  }
  bool Text(std::string* out) {
    if (!Take('"')) return false;
    while (p < s.size()) {
      const char c = s[p++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c != '\\') {
        *out += c;
        continue;
      }
      if (p >= s.size()) return false;
      const char e = s[p++];
      switch (e) {
        case '"': case '\\': case '/': *out += e; break;
        case 'n': *out += '\n'; break;
        case 'r': *out += '\r'; break;
        case 't': *out += '\t'; break;
        case 'b': *out += '\b'; break;
        case 'f': *out += '\f'; break;
        case 'u': {
          uint32_t v = 0, low = 0;
          if (!Hex4(&v)) return false;
          if (v >= 0xD800 && v < 0xDC00) {
            if (p + 1 >= s.size() || s[p] != '\\' || s[p + 1] != 'u') return false;
            p += 2;
            if (!Hex4(&low) || low < 0xDC00 || low >= 0xE000) return false;
            v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
          } else if (v >= 0xDC00 && v < 0xE000) {
            return false;
          }
          if (v < 0x80) {
            *out += static_cast<char>(v);
          } else if (v < 0x800) {
            *out += static_cast<char>(0xC0 | (v >> 6));
            *out += static_cast<char>(0x80 | (v & 63));
          } else if (v < 0x10000) {
            *out += static_cast<char>(0xE0 | (v >> 12));
            *out += static_cast<char>(0x80 | ((v >> 6) & 63));
            *out += static_cast<char>(0x80 | (v & 63));
          } else {
            *out += static_cast<char>(0xF0 | (v >> 18));
            *out += static_cast<char>(0x80 | ((v >> 12) & 63));
            *out += static_cast<char>(0x80 | ((v >> 6) & 63));
            *out += static_cast<char>(0x80 | (v & 63));
          }
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool Digits() {
    const size_t b = p;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
    return p > b;
  }
  bool Value(Json* v, int depth) {
    Space();
    if (depth > 32 || p >= s.size()) return false;
    const char c = s[p];
    if (c == '{') {
      v->type = Json::Object;
      ++p;
      if (Take('}')) return true;
      do {
        std::string key;
        Space();
        if (!Text(&key) || !Take(':') || v->Find(key)) return false;  // (a name twice: which one is meant?)
        Json item;
        if (!Value(&item, depth + 1)) return false;
        v->fields.emplace_back(std::move(key), std::move(item));
      } while (Take(','));
      return Take('}');
    }
    if (c == '[') {
      v->type = Json::Array;
      ++p;
      if (Take(']')) return true;
      do {
        Json item;
        if (!Value(&item, depth + 1)) return false;
        v->items.push_back(std::move(item));
      } while (Take(','));
      return Take(']');
    }
    if (c == '"') {
      v->type = Json::String;
      return Text(&v->text);
    }
    for (const char* word : {"true", "false", "null"}) {
      if (s.compare(p, std::string_view(word).size(), word) != 0) continue;
      v->type = word[0] == 'n' ? Json::Null : Json::Bool;
      v->text = word;
      p += v->text.size();
      return true;
    }
    const size_t b = p;
    if (s[p] == '-') ++p;
    if (!Digits()) return false;
    if (p < s.size() && s[p] == '.' && (++p, !Digits())) return false;
    if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
      ++p;
      if (p < s.size() && (s[p] == '+' || s[p] == '-')) ++p;
      if (!Digits()) return false;
    }
    v->type = Json::Number;
    v->text = std::string(s.substr(b, p - b));
    return true;
  }
};

bool ParseJson(std::string_view text, Json* out) {
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
  JsonReader r{text};
  if (!r.Value(out, 0)) return false;
  r.Space();
  return r.p == text.size();
}

// ---- values as the game's Lua (and the renderer's blueprint reader, render/bp_reader.cpp) reads them ----

bool NameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

bool IsName(std::string_view s) {
  if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
  for (const char c : s)
    if (!NameChar(c)) return false;
  for (const char* word : {"and", "break", "continue", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil",
                           "not", "or", "repeat", "return", "then", "true", "until", "while"})
    if (s == word) return false;
  return true;
}

bool LuaText(std::string_view s, std::string* out) {
  *out += '"';
  for (const char c : s) {
    if (c == '"' || c == '\\') *out += '\\', *out += c;
    else if (c == '\n') *out += "\\n";
    else if (c == '\t') *out += "\\t";
    else if (static_cast<unsigned char>(c) < 0x20) return false;  // (the two readers do not agree on the others)
    else *out += c;
  }
  *out += '"';
  return true;
}

bool LuaValue(const Json& v, std::string* out) {
  switch (v.type) {
    case Json::Null: return false;  // ("unset" is for that)
    case Json::Bool: case Json::Number: *out += v.text; return true;
    case Json::String: return LuaText(v.text, out);
    case Json::Array:
      *out += "{ ";
      for (const Json& item : v.items) {
        if (!LuaValue(item, out)) return false;
        *out += ", ";
      }
      *out += "}";
      return true;
    case Json::Object:
      *out += "{ ";
      for (const auto& [key, item] : v.fields) {
        if (IsName(key)) {
          *out += key;
        } else {
          *out += '[';
          if (!LuaText(key, out)) return false;
          *out += ']';
        }
        *out += " = ";
        if (!LuaValue(item, out)) return false;
        *out += ", ";
      }
      *out += "}";
      return true;
  }
  return false;
}

// ---- a blueprint's text: where its fields stand ----

struct Field {
  std::string name;     // empty: a value without a name, or under a key that is no text
  size_t begin = 0;     // the name's first letter (or the value's)
  size_t value = 0;     // the value's first letter
  size_t valueEnd = 0;  // behind the value's last
  size_t end = 0;       // behind the separator, if one follows; else valueEnd
  bool separated = false;
  bool table = false;   // the value is a table's literal and nothing more
};

struct Table {
  size_t open = 0, close = 0;  // its two braces
  std::vector<Field> fields;
};

struct Scanner {
  std::string_view s;
  size_t p = 0;
  bool bad = false;

  // Over blanks and comments: "--" and the game's "#" to the line's end, "--[[ ]]".
  void Space() {
    while (p < s.size()) {
      if (std::isspace(static_cast<unsigned char>(s[p]))) {
        ++p;
      } else if (s.compare(p, 4, "--[[") == 0) {
        LongText(p + 2);
      } else if (s[p] == '#' || s.compare(p, 2, "--") == 0) {
        while (p < s.size() && s[p] != '\n') ++p;
      } else {
        return;
      }
    }
  }
  // [[ ... ]], which may hold further pairs in this Lua (llex.c read_long_string).
  void LongText(size_t at) {
    int nest = 0;
    for (p = at; p + 1 < s.size();) {
      if (s[p] == '[' && s[p + 1] == '[') {
        ++nest, p += 2;
      } else if (s[p] == ']' && s[p + 1] == ']') {
        p += 2;
        if (--nest == 0) return;
      } else {
        ++p;
      }
    }
    bad = true;
    p = s.size();
  }
  // One word of the text: a text, a name or number, or a single sign.
  void Word() {
    const char c = s[p];
    if (c == '"' || c == '\'') {
      for (++p; p < s.size() && s[p] != c; ++p) {
        if (s[p] == '\n') break;
        if (s[p] == '\\') ++p;
      }
      if (p >= s.size() || s[p] != c) bad = true, p = s.size();
      else ++p;
    } else if (c == '[' && p + 1 < s.size() && s[p + 1] == '[') {
      LongText(p);
    } else if (NameChar(c)) {
      while (p < s.size() && NameChar(s[p])) ++p;
    } else {
      ++p;
    }
  }
  // A value to the separator or the brace that ends it; its last letter's place (without the blanks and comments behind).
  // Bad, as its end is not sure: an "=" in it (the comma before the next field is missing) and a function's code.
  size_t Value() {
    size_t end = p;
    int nest = 0;
    while (!bad) {
      Space();
      if (p >= s.size()) {
        bad = true;
        break;
      }
      const char c = s[p];
      if (nest == 0 && (c == ',' || c == ';' || c == '}')) break;
      if (c == '{' || c == '(' || (c == '[' && !(p + 1 < s.size() && s[p + 1] == '['))) ++nest;
      if ((c == '}' || c == ')' || c == ']') && --nest < 0) {
        bad = true;
        break;
      }
      if (nest == 0 && (c == '=' || c == '~' || c == '<' || c == '>') && p + 1 < s.size() && s[p + 1] == '=') {
        end = p += 2;  // (a comparison)
        continue;
      }
      const size_t b = p;
      Word();
      end = p;
      if ((nest == 0 && c == '=') || s.substr(b, p - b) == "function") {
        bad = true;
        break;
      }
    }
    return end;
  }
  // The place behind the bracket that closes the one at `at`.
  size_t Behind(size_t at) {
    Scanner in{s, at};
    int nest = 0;
    while (!in.bad) {
      in.Space();
      if (in.p >= s.size()) break;
      const char c = s[in.p];
      const bool text = c == '[' && in.p + 1 < s.size() && s[in.p + 1] == '[';
      in.Word();
      if (c == '{' || c == '(' || (c == '[' && !text)) ++nest;
      if ((c == '}' || c == ')' || c == ']') && --nest == 0) return in.p;
    }
    return std::string_view::npos;
  }
  // The table whose brace is at `at`.
  bool Read(size_t at, Table* t) {
    t->open = at;
    p = at + 1;
    for (;;) {
      Space();
      if (bad || p >= s.size()) return false;
      if (s[p] == '}') {
        t->close = p;
        return true;
      }
      Field f;
      f.begin = p;
      if (s[p] == '[' && !(p + 1 < s.size() && s[p + 1] == '[')) {  // ["name"] = value, [3] = value
        const size_t behind = Behind(p);
        if (behind == std::string_view::npos) return false;
        Scanner key{s, p + 1};
        key.Space();
        if (key.p < s.size() && (s[key.p] == '"' || s[key.p] == '\'')) {
          const size_t b = key.p;
          key.Word();
          const std::string_view text = s.substr(b + 1, key.p - b - 2);
          key.Space();
          if (!key.bad && key.p + 1 == behind && text.find('\\') == std::string_view::npos) f.name = std::string(text);
        }
        p = behind;
        Space();
        if (p >= s.size() || s[p] != '=') return false;
        ++p;
        Space();
      } else if (NameChar(s[p]) && !std::isdigit(static_cast<unsigned char>(s[p]))) {
        const size_t b = p;
        Word();
        const std::string_view name = s.substr(b, p - b);
        Space();
        if (p < s.size() && s[p] == '=' && !(p + 1 < s.size() && s[p + 1] == '=')) {
          f.name = std::string(name);
          ++p;
          Space();
        } else {
          p = b;
        }
      }
      f.value = p;
      f.valueEnd = Value();
      if (bad || f.valueEnd == f.value) return false;
      f.table = s[f.value] == '{' && Behind(f.value) == f.valueEnd;
      f.end = f.valueEnd;
      if (s[p] == ',' || s[p] == ';') {
        f.separated = true;
        f.end = ++p;
      }
      t->fields.push_back(std::move(f));
    }
  }
};

// The blueprint's table: the text's first statement is "PropBlueprint {" (any ...Blueprint), as all the game's are.
bool FindBlueprint(std::string_view text, size_t* brace) {
  Scanner in{text};
  if (text.substr(0, 3) == "\xEF\xBB\xBF") in.p = 3;
  in.Space();
  const size_t b = in.p;
  if (in.p >= text.size() || !NameChar(text[in.p])) return false;
  in.Word();
  const std::string_view name = text.substr(b, in.p - b);
  in.Space();
  if (in.bad || name.size() < 10 || name.substr(name.size() - 9) != "Blueprint" || in.p >= text.size() || text[in.p] != '{') return false;
  *brace = in.p;
  return true;
}

// One field changed: `value` its new text, null: taken out. The text is read anew each time: these files are small.
bool Change(std::string* text, std::string_view path, const std::string* value, std::string* why) {
  size_t brace = 0;
  if (!FindBlueprint(*text, &brace)) return *why = "the game's file is no plain blueprint", false;
  for (;;) {
    const size_t dot = path.find('.');
    const std::string_view name = path.substr(0, dot);
    const bool place = !name.empty() && name.size() < 6 && name.find_first_not_of("0123456789") == std::string_view::npos;
    if (!place && !IsName(name)) return *why = "\"" + std::string(name) + "\" is no field's name", false;
    Table t;
    Scanner in{*text};
    if (!in.Read(brace, &t)) return *why = "the game's file cannot be read", false;
    if (place) {  // (a list's item, from 1)
      const Field* item = nullptr;
      int left = std::atoi(std::string(name).c_str());
      for (const Field& f : t.fields)
        if (f.name.empty() && --left == 0) item = &f;
      if (!item || !value) return *why = "no item " + std::string(name) + " in the game's file", false;
      if (dot == std::string_view::npos) {
        text->replace(item->value, item->valueEnd - item->value, *value);
        return true;
      }
      if (!item->table) return *why = "item " + std::string(name) + " is no plain table in the game's file", false;
      brace = item->value;
      path.remove_prefix(dot + 1);
      continue;
    }
    const Field* found = nullptr;  // (a name given twice: the last counts, as in Lua)
    int times = 0;
    for (const Field& f : t.fields)
      if (f.name == name) found = &f, ++times;
    if (dot != std::string_view::npos && times > 1)  // (the renderer's reader takes the first)
      return *why = "\"" + std::string(name) + "\" is there more than once in the game's file", false;
    if (dot != std::string_view::npos && found) {
      if (!found->table) return *why = "\"" + std::string(name) + "\" is no plain table in the game's file", false;
      brace = found->value;
      path.remove_prefix(dot + 1);
      continue;
    }
    if (!found) {
      if (!value) return true;  // (nothing to take out)
      std::string add(name);
      add += " = ";
      size_t opened = 0;
      for (size_t at = dot; at != std::string_view::npos; ++opened) {  // (the tables above it, when they are missing too)
        const size_t next = path.find('.', at + 1);
        const std::string_view step = path.substr(at + 1, next == std::string_view::npos ? next : next - at - 1);
        if (!IsName(step)) return *why = "\"" + std::string(step) + "\" is no field's name", false;
        add += "{ " + std::string(step) + " = ";
        at = next;
      }
      add += *value;
      for (; opened; --opened) add += " }";
      text->insert(t.close, add + ", ");
      if (!t.fields.empty() && !t.fields.back().separated) text->insert(t.fields.back().valueEnd, ",");
      return true;
    }
    // (from the back, so the places in front stay right; every one of the name, so that no reader finds an old one)
    for (auto f = t.fields.rbegin(); f != t.fields.rend(); ++f) {
      if (f->name != name) continue;
      if (value) text->replace(f->value, f->valueEnd - f->value, *value);
      else text->erase(f->begin, f->end - f->begin);
    }
    return true;
  }
}

// `skipped`: a field that does not fit is left as the game's file has it, whole, and counted; null: it is an error.
bool Build(std::string_view base, const Json& recipe, std::string* out, std::string* why, int* skipped = nullptr) {
  const Json* set = recipe.Find("set");
  const Json* unset = recipe.Find("unset");
  if (recipe.type != Json::Object || !set || set->type != Json::Object || (unset && unset->type != Json::Array))
    return *why = "its entry has no \"set\" with fields, or an \"unset\" that is no list", false;
  *out = std::string(base);
  size_t brace = 0;
  Table whole;
  Scanner in{base};
  if (!FindBlueprint(base, &brace) || !in.Read(brace, &whole)) return *why = "the game's file is no plain blueprint", false;
  const auto top = [](const std::string& path) { return path.substr(0, path.find('.')); };
  for (size_t n = 0; n < set->fields.size();) {  // (the paths into one field stand together, and count together)
    const std::string field = top(set->fields[n].first), before = *out;
    size_t end = n;
    while (end < set->fields.size() && top(set->fields[end].first) == field) ++end;
    for (; n < end; ++n) {
      const auto& [path, v] = set->fields[n];
      std::string value;
      if (!LuaValue(v, &value)) return *why = "the value for " + path + " cannot be written", false;
      if (Change(out, path, &value, why)) continue;
      if (!skipped) return *why = path + ": " + *why, false;
      ++*skipped, *out = before, n = end - 1;
    }
  }
  if (unset)
    for (const Json& path : unset->items) {
      if (path.type != Json::String) return *why = "\"unset\" holds something that is no name", false;
      if (!Change(out, path.text, nullptr, why)) return *why = path.text + ": " + *why, false;
    }
  return true;
}

bool EndsWith(std::string_view s, std::string_view end) { return s.size() >= end.size() && s.substr(s.size() - end.size()) == end; }

}  // namespace

bool BuildStockBlueprint(std::string_view base, std::string_view recipe, std::string* out, std::string* why) {
  Json v;
  if (!ParseJson(recipe, &v)) return *why = "the recipe is no JSON", false;
  return Build(base, v, out, why);
}

std::vector<StockBuild> MakeStockBuilds(const Vfs& vfs, bool all, int* failed, StockKind kind) {
  const bool effects = kind != StockKind::Maps;
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<StockBuild> builds;
  int bad = 0;
  std::vector<std::string> lists;
  if (!effects) lists = vfs.FindFiles("/maps", "stock_builds.json");
  else if (vfs.Exists("/remastered/stock_builds.json")) lists = {"/remastered/stock_builds.json"};
  for (const std::string& list : lists) {
    const std::string folder = list.substr(0, list.rfind('/') + 1);  // "/maps/setons_r/"
    if (!effects && folder.find('/', 6) != folder.size() - 1) continue;  // (a map's own folder only, not one below it)
    const auto text = vfs.ReadFile(list);
    Json v;
    const Json* files = nullptr;
    if (!text || !ParseJson(*text, &v) || !(files = v.Find("files")) || files->type != Json::Object) {
      Logf(LogLevel::Error, "moho64ui: %s cannot be read: the blueprints it names are not made", list.c_str());
      ++bad;
      continue;
    }
    size_t made = 0, there = 0, without = 0, skipped = 0, others = 0;
    // (the effects are 2,400 files: made by up to eight threads, each file by itself; the maps' few by this one)
    struct Made {
      StockBuild build;
      std::string why;
      int skipped = 0;  // fields that do not fit the player's file
      enum { Whole, There, Without, Bad } how = Bad;
    };
    std::vector<Made> results(files->fields.size());
    const auto one = [&](size_t n) {
      const auto& [name, recipe] = files->fields[n];
      const std::string path = Vfs::Normalize(folder + name);
      const Json* base = recipe.Find("base");
      std::string& why = results[n].why;
      StockBuild& b = results[n].build;
      auto& how = results[n].how;
      b.path = path;
      if (path.compare(0, folder.size(), folder) != 0 || !EndsWith(path, ".bp")) {
        why = "it is no blueprint of that folder";
      } else if (!all && vfs.Exists(path)) {
        how = Made::There;
      } else if (!base || base->type != Json::String || !EndsWith(Vfs::Normalize(base->text), ".bp")) {
        why = "its entry names no \"base\"";
      } else if (const Json* faf = recipe.Find("faf"); (effects && !vfs.Exists(base->text)) || (kind == StockKind::EffectsPlain && faf && faf->type == Json::Bool && faf->text == "true")) {
        how = Made::Without;  // (an effect FAF alone has, in a game without it)
      } else if (const auto own = vfs.ReadFile(base->text); !own) {
        why = "the game's files have no " + base->text;
      } else if (Build(*own, recipe, &b.text, &why, effects ? &results[n].skipped : nullptr)) {
        how = Made::Whole;
      }
    };
    std::atomic<size_t> next{0};
    const auto work = [&] {
      for (size_t n; (n = next++) < results.size();) {
        try {
          one(n);
        } catch (const std::exception& e) {  // (memory: that file is not made, the start goes on)
          results[n].how = Made::Bad;
        }
      }
    };
    std::vector<std::thread> threads;
    if (results.size() > 200)
      for (unsigned t = std::min(8u, std::max(1u, std::thread::hardware_concurrency() / 2)); t > 1; --t) {
        try {
          threads.emplace_back(work);
        } catch (const std::exception&) {  // (no more threads to be had: the ones there do it)
          break;
        }
      }
    work();
    for (std::thread& t : threads) t.join();
    for (Made& r : results) {
      skipped += r.skipped, others += r.skipped > 0;
      made += r.how == Made::Whole, there += r.how == Made::There, without += r.how == Made::Without;
      if (r.how == Made::Whole) builds.push_back(std::move(r.build));
      if (r.how != Made::Bad) continue;
      ++bad;
      Logf(LogLevel::Error, "moho64ui: the blueprint %s could not be made: %s", r.build.path.c_str(), r.why.c_str());
    }
    Logf(LogLevel::Info, "moho64ui: %s: %zu blueprints made from the game's own files, %zu are there as files, %zu not in this game; %.0f ms", list.c_str(),
         made, there, without, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (skipped)
      Logf(LogLevel::Warning, "moho64ui: %s: the game's files are not the ones these were made for: %zu fields in %zu blueprints stay as the game has them",
           list.c_str(), skipped, others);
  }
  if (failed) *failed = bad;
  return builds;
}

void MountStockBuilds(const std::vector<StockBuild>& builds, Vfs* vfs) {
  for (const StockBuild& b : builds)
    if (!vfs->MountMemoryFile(b.path, b.text, true)) Logf(LogLevel::Info, "moho64ui: %s is there as a file: that one is used", b.path.c_str());
}

}  // namespace moho::ui
