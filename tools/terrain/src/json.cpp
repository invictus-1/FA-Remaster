#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace terrain {
namespace {
struct Reader {
  const std::string& s;
  size_t p = 0;
  int deep = 0;
  [[noreturn]] void Fail(const std::string& what) {
    int line = 1;
    for (size_t i = 0; i < p && i < s.size(); i++) line += s[i] == '\n';
    throw std::runtime_error("settings, line " + std::to_string(line) + ": " + what);
  }
  void Skip() {
    for (;;) {
      while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) p++;
      if (p + 1 < s.size() && s[p] == '/' && s[p + 1] == '/') { while (p < s.size() && s[p] != '\n') p++; continue; }
      return;
    }
  }
  char Peek() { Skip(); if (p >= s.size()) Fail("ends too early"); return s[p]; }
  void Take(char c) { if (Peek() != c) Fail(std::string("expected ") + c); p++; }
  std::string Word() {
    Take('"');
    std::string r;
    while (p < s.size() && s[p] != '"') {
      if (s[p] == '\\' && p + 1 < s.size()) { p++; r += s[p] == 'n' ? '\n' : s[p]; }
      else r += s[p];
      p++;
    }
    if (p >= s.size()) Fail("a text without its end");
    p++;
    return r;
  }
  Json Value() {
    if (++deep > 64) Fail("more than 64 lists or parts in each other");
    Json j = Inner();
    deep--;
    return j;
  }
  Json Inner() {
    Json j;
    char c = Peek();
    if (c == '{') {
      j.kind = Json::kObject;
      p++;
      if (Peek() == '}') { p++; return j; }
      for (;;) {
        std::string n = (Skip(), Word());
        for (auto& f : j.fields) if (f.first == n) Fail("\"" + n + "\" twice");
        Take(':');
        Json v = Value();
        j.fields.emplace_back(std::move(n), std::move(v));
        if (Peek() == ',') { p++; continue; }
        Take('}');
        return j;
      }
    }
    if (c == '[') {
      j.kind = Json::kList;
      p++;
      if (Peek() == ']') { p++; return j; }
      for (;;) {
        j.list.push_back(Value());
        if (Peek() == ',') { p++; continue; }
        Take(']');
        return j;
      }
    }
    if (c == '"') { j.kind = Json::kText; j.text = Word(); return j; }
    if (s.compare(p, 4, "true") == 0) { p += 4; j.kind = Json::kBool; j.flag = true; return j; }
    if (s.compare(p, 5, "false") == 0) { p += 5; j.kind = Json::kBool; return j; }
    if (s.compare(p, 4, "null") == 0) { p += 4; return j; }
    size_t to = p;  // (digits, point, sign and exponent only: no nan, no inf, no 0x)
    while (to < s.size() && s[to] && std::strchr("0123456789+-.eE", s[to])) to++;
    const std::string digits = s.substr(p, to - p);
    char* end = nullptr;
    j.number = std::strtod(digits.c_str(), &end);
    if (digits.empty() || *end || !std::isfinite(j.number)) Fail("not a value");
    p = to;
    j.kind = Json::kNumber;
    return j;
  }
};
}  // namespace

Json Json::Parse(const std::string& s) {
  if (s.find('\0') != s.npos) throw std::runtime_error("settings: this is no plain text (saved as UTF-16? it must be UTF-8)");
  Reader r{s};
  if (s.compare(0, 3, "\xef\xbb\xbf") == 0) r.p = 3;  // (the mark some editors put in front of UTF-8)
  Json j = r.Value();
  r.Skip();
  if (r.p != s.size()) r.Fail("something after the end");
  return j;
}
const Json* Json::Find(const char* name) const {
  for (auto& f : fields) if (f.first == name) { f.second.used = true; return &f.second; }
  return nullptr;
}
double Json::Num(const char* name, double otherwise) const {
  const Json* j = Find(name);
  if (!j) return otherwise;
  if (j->kind != kNumber) throw std::runtime_error(std::string("settings: ") + name + " must be a number");
  return j->number;
}
bool Json::Flag(const char* name, bool otherwise) const {
  const Json* j = Find(name);
  if (!j) return otherwise;
  if (j->kind != kBool) throw std::runtime_error(std::string("settings: ") + name + " must be true or false");
  return j->flag;
}
std::string Json::Text(const char* name, const std::string& otherwise) const {
  const Json* j = Find(name);
  if (!j) return otherwise;
  if (j->kind != kText) throw std::runtime_error(std::string("settings: ") + name + " must be a text");
  return j->text;
}
std::string Json::Name(const char* name, const std::string& otherwise) const {
  const std::string t = Text(name, otherwise);
  if (!IsName(t)) throw std::runtime_error(std::string("settings: ") + name + " may hold letters, digits, _ and - only, 64 at most, and is none of Windows' own (con, nul, aux ...): \"" + t + "\"");
  return t;
}
std::string Json::GamePath(const char* name, const std::string& otherwise) const {
  const std::string t = Text(name, otherwise);
  bool good = t.size() > 1 && t.size() <= 200 && t[0] == '/' && t.find("..") == t.npos;
  for (char c : t) good = good && (IsName(std::string(1, c)) || c == '/' || c == '.');
  if (!good) throw std::runtime_error(std::string("settings: ") + name + " is a path of the game: / first, then letters, digits, _ - . and / only: \"" + t + "\"");
  return t;
}
// Windows opens a device, not a file, under these names, whatever stands behind a point.
static bool Device(std::string t) {
  for (char& c : t) if (c >= 'A' && c <= 'Z') c += 32;
  if (t == "con" || t == "prn" || t == "aux" || t == "nul") return true;
  return t.size() == 4 && (t.compare(0, 3, "com") == 0 || t.compare(0, 3, "lpt") == 0) && t[3] >= '0' && t[3] <= '9';
}
bool IsName(const std::string& t) {
  if (Device(t)) return false;
  for (char c : t) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return !t.empty() && t.size() <= 64;
}
std::vector<double> Json::Numbers() const {
  if (kind != kList) throw std::runtime_error("settings: a list of numbers expected");
  std::vector<double> r;
  for (auto& j : list) {
    if (j.kind != kNumber) throw std::runtime_error("settings: a list of numbers expected");
    r.push_back(j.number);
  }
  return r;
}
double Json::In(const char* name, double usual, double lowest, double highest) const {
  const double v = Num(name, usual);
  if (v >= lowest && v <= highest) return v;
  char text[160];
  std::snprintf(text, sizeof text, "settings: \"%s\" is %g; it may be %g to %g", name, v, lowest, highest);
  throw std::runtime_error(text);
}

void Json::Unused(const std::string& path, std::vector<std::string>* out) const {
  for (auto& f : fields) if (f.first == "on" && f.second.used && f.second.kind == kBool && !f.second.flag) return;  // (switched off: nobody read the rest)
  for (auto& f : fields) {
    if (!f.second.used) out->push_back(path + f.first);
    else f.second.Unused(path + f.first + ".", out);
  }
  for (size_t i = 0; i < list.size(); i++) list[i].Unused(path + std::to_string(i) + ".", out);
}

}  // namespace terrain
