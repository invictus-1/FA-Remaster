// Where a finished map goes. It is made beside its place (out/.making/<name>) and changes places with the old one when all of it is there, a whole folder
// at a time, so that a run that is stopped or fails leaves the old map whole (out/.before/<name> for the moment between the two moves). With the map lies a list of its files (terrain_files.txt): when they are no longer what this tool wrote,
// somebody worked on them, and the old map is put aside instead of written over.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <share.h>
#include <windows.h>
#endif

#include "land.h"

namespace terrain {
namespace fs = std::filesystem;
namespace {

const char* const kList = "terrain_files.txt";

std::string Whole(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot read " + p.string());
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
std::string Mark(const std::string& b) {  // a number for a file's bytes, eight at a time
  uint64_t h = 1469598103934665603ull ^ b.size();
  size_t i = 0;
  for (; i + 8 <= b.size(); i += 8) { uint64_t w; std::memcpy(&w, b.data() + i, 8); h = (h ^ w) * 1099511628211ull; h ^= h >> 29; }
  for (; i < b.size(); i++) h = (h ^ uint8_t(b[i])) * 1099511628211ull;
  char t[20];
  std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(h));
  return t;
}
std::map<std::string, std::string> Files(const fs::path& folder) {  // every file under it (but the list) and its mark
  std::map<std::string, std::string> r;
  for (auto& e : fs::recursive_directory_iterator(folder))
    if (e.is_regular_file()) if (const std::string n = e.path().lexically_relative(folder).generic_string(); n != kList) r[n] = Mark(Whole(e.path()));
  return r;
}
struct Listed { bool there = false; int faults = 0; std::map<std::string, std::string> files; };
Listed Read(const fs::path& folder) {
  Listed l;
  std::ifstream f(folder / kList);
  std::string word, mark, name;
  if (!(f >> word >> l.faults) || word != "faults") return l;
  while (f >> mark && std::getline(f >> std::ws, name)) l.files[name] = mark;
  l.there = true;
  return l;
}
fs::path At(const std::string& out, const std::string& name) { return fs::path(out) / "maps" / name; }
fs::path Making(const std::string& out) { return fs::path(out) / ".making"; }
fs::path Before(const std::string& out, const std::string& name) { return fs::path(out) / ".before" / name; }
bool Holds(const fs::path& p) { return fs::exists(p) && !fs::is_empty(p); }
fs::path Free(const std::string& out, const char* kind, const std::string& name) {  // out/<kind>/<name>_1, _2 ...: the first that is not there
  for (int k = 1;; k++) if (const fs::path p = fs::path(out) / kind / (name + "_" + std::to_string(k)); !fs::exists(p)) return p;
}
std::string Move(const fs::path& from, const fs::path& to) {  // a whole folder, in one step; what went wrong, or nothing
  std::error_code no;
  fs::create_directories(to.parent_path(), no);
  for (int k = 0; !no && k < 10; k++) {  // (Windows moves no folder while a file in it is open, and a virus scanner reads what is new)
    fs::rename(from, to, no);
    if (!no) return "";
    if (k < 9) { no.clear(); std::this_thread::sleep_for(std::chrono::milliseconds(300)); }
  }
  return no.message();
}
bool Elsewhere(const fs::path& p) {  // a link or a junction: what lies behind it is not this map's
#ifdef _WIN32
  const DWORD a = GetFileAttributesW(p.c_str());
  return a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  return fs::is_symlink(p);
#endif
}
bool Links(const fs::path& folder) {  // (nothing is deleted through one)
  if (Elsewhere(folder)) return true;
  for (auto& e : fs::recursive_directory_iterator(folder)) if (Elsewhere(e.path())) return true;
  return false;
}
// A map exactly as this tool wrote it: every file as its list says, none more, none less, no links. Only such a one is ever deleted.
bool AsWritten(const fs::path& folder) {
  try {
    if (Links(folder)) return false;
    const Listed l = Read(folder);
    return l.there && l.files == Files(folder);
  } catch (const std::exception&) { return false; }  // (a file that cannot be read)
}
void Aside(const std::string& out, const std::string& name, const fs::path& from, const char* why) {
  const fs::path to = Free(out, "changed", name);
  const std::string no = Move(from, to);
  std::printf("%s: it lies in %s\n", why, (no.empty() ? to : from).generic_string().c_str());
}
// Deletes a map as this tool wrote it; anything else, and what cannot be deleted, is moved aside.
void Drop(const std::string& out, const std::string& name, const fs::path& folder) {
  if (!AsWritten(folder)) return Aside(out, name, folder, "an older map with changes of somebody's");
  std::error_code no;
  bool all = true;
  std::vector<fs::path> folders{folder};
  for (auto& e : fs::recursive_directory_iterator(folder)) if (e.is_directory()) folders.push_back(e.path());
  for (auto& [n, mark] : Read(folder).files) { fs::remove(folder / n, no); all = all && !fs::exists(folder / n); }
  if (all) fs::remove(folder / kList, no);
  std::sort(folders.begin(), folders.end(), [](auto& a, auto& b) { return a.native().size() > b.native().size(); });
  for (auto& f : folders) fs::remove(f, no);
  if (fs::exists(folder)) Aside(out, name, folder, "what could not be deleted of the older map");
}

FILE* g_lock = nullptr;  // held open while a map is made: a second run in the same folder is refused, and a killed one lets go by itself
void Lock(const std::string& out) {
  fs::create_directories(Making(out));
#ifdef _WIN32
  g_lock = _fsopen((Making(out) / "lock").string().c_str(), "w", _SH_DENYRW);
#else
  g_lock = std::fopen((Making(out) / "lock").string().c_str(), "w");
#endif
  if (!g_lock) throw std::runtime_error("another run makes a map in this folder: " + out);
}
void Unlock(const std::string& out) {
  if (g_lock) std::fclose(g_lock);
  g_lock = nullptr;
  std::error_code no;
  fs::remove(Making(out) / "lock", no);
  fs::remove(Making(out), no);
  fs::remove(fs::path(out) / ".before", no);  // (these two only when they are empty)
}

}  // namespace

std::string BeginMap(const std::string& out, const std::string& name) {
  Lock(out);
  const fs::path at = At(out, name);
  if (fs::exists(at.parent_path())) {
    auto low = [](std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; };
    for (auto& e : fs::directory_iterator(at.parent_path()))  // (the same folder to Windows, but not the same map)
      if (const std::string n = e.path().filename().string(); n != name && low(n) == low(name)) throw std::runtime_error("the map: another map has this name, written " + n);
  }
  if (const fs::path was = Before(out, name); fs::exists(was)) {  // a run was stopped while it changed the maps over
    if (!Holds(at)) {
      if (fs::exists(at)) fs::remove(at);  // (empty)
      if (const std::string why = Move(was, at); !why.empty()) throw std::runtime_error("the map of before cannot go back to its place: " + why + "; it lies in " + was.generic_string());
    } else if (AsWritten(at)) {
      Drop(out, name, was);
    } else {
      Aside(out, name, was, "the map of before a run that was stopped");
    }
  }
  if (Holds(at)) {  // (the engine's map writer begins its files so; anything else is not this tool's, nor Takumi's)
    std::ifstream f(at / (name + "_scenario.lua"));
    std::string first;
    if (!std::getline(f, first) || first.find("Made with Takumi") == first.npos) throw std::runtime_error("the map: another map has this name: " + at.generic_string());
  }
  if (const fs::path left = Making(out) / name; fs::exists(left)) {  // what a run left that was stopped: a whole map (it has its list) is kept, a half one is not
    if (Read(left).there) { if (const std::string why = Move(left, Free(out, "faulty", name)); !why.empty()) throw std::runtime_error("a map of an earlier run cannot be moved: " + why + "; it lies in " + left.generic_string()); }
    else if (Links(left)) { if (const std::string why = Move(left, Free(out, "changed", name)); !why.empty()) throw std::runtime_error("a half made map with links in it cannot be moved: " + why + "; it lies in " + left.generic_string()); }
    else fs::remove_all(left);
  }
  return Making(out).generic_string();
}

std::string PutMap(const std::string& out, const std::string& name, int faults) {
  const fs::path from = Making(out) / name, at = At(out, name), was = Before(out, name);
  std::string list = "faults " + std::to_string(faults) + "\n";
  for (auto& [n, mark] : Files(from)) list += mark + " " + n + "\n";
  WriteWhole((from / kList).string(), list.data(), list.size());
  auto aside = [&](const std::string& why) {  // the new map, when it cannot have the place
    const fs::path to = Free(out, "faulty", name);
    const std::string no = Move(from, to), lies = (no.empty() ? to : from).generic_string();
    std::printf("%s; the new map lies in %s\n", why.c_str(), lies.c_str());
    Unlock(out);
    return lies;
  };
  bool own = false;
  if (Holds(at)) {
    const Listed old = Read(at);
    own = AsWritten(at);
    if (faults && !own) return aside("the map has faults, and the one that is there was changed by hand: that one stays");
    if (faults && !old.faults) return aside("the map has faults and does not replace the good one");
    const fs::path to = own ? was : Free(out, "changed", name);
    if (const std::string why = Move(at, to); !why.empty()) throw std::runtime_error(aside("the map that is there cannot be moved (" + why + "): is it open in another program?") + " waits for its place");
    if (!own) std::printf("the map that was there had been changed by hand%s: it lies in %s now\n", old.there ? "" : " or made by an older version", to.generic_string().c_str());
  } else if (fs::exists(at)) {
    fs::remove(at);  // (empty)
  }
  if (const std::string why = Move(from, at); !why.empty()) {
    std::string back = own ? Move(was, at) : "";
    if (!back.empty()) back = "; the map of before could not go back either (" + back + ") and lies in " + was.generic_string();
    throw std::runtime_error(aside("the map cannot be put in its place (" + why + ")") + " waits for its place" + back);
  }
  if (own) Drop(out, name, was);
  Unlock(out);
  return at.generic_string();
}

}  // namespace terrain
