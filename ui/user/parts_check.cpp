// parts_check.cpp - see parts_check.h.
#include "user/parts_check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <thread>

#include "core/hostfs.h"
#include "core/log.h"
#include "render/json.h"

namespace moho::ui {
namespace {

std::mutex g_mutex;
PartsFault g_found, g_damaged;
std::thread g_thread;
std::atomic<bool> g_stop{false};

// A key given twice: the last one counts, as the setup and package.py read it (the setup writes the pack's own fields first,
// and those can hold an empty "files", then the list of what it put in).
const render::JsonValue& Last(const render::JsonValue& object, const char* key) {
  static const render::JsonValue kNone;
  for (auto it = object.members.rbegin(); it != object.members.rend(); ++it)
    if (it->first == key) return it->second;
  return kNone;
}

PartsFault Look(const std::string& folder, const std::atomic<bool>& stop, int* looked) {
  PartsFault out;
  std::vector<std::pair<int, std::string>> bad;
  int records = 0;
  for (const std::string& name : hostfs::ListDirectory(folder + "/packs")) {
    if (name.size() < 6 || hostfs::ToLower(name.substr(name.size() - 5)) != ".json") continue;
    ++records;
    if (stop) return {};
    const auto text = hostfs::ReadFile(folder + "/packs/" + name);
    render::JsonValue pack;
    std::string error = "it cannot be opened";
    if (!text || !render::ReadJson(*text, &pack, &error)) {
      Logf(LogLevel::Warning, "moho64ui: the record packs/%s of an installed part is passed over: %s", name.c_str(), error.c_str());
      continue;
    }
    int gone = 0;
    for (const render::JsonValue& f : Last(pack, "files").items) {
      if (stop) return {};
      const std::string path = f["path"].StringOr("");
      if (path.empty()) continue;
      ++*looked;
      std::error_code ec;
      const std::string file = folder + "/" + path;
      const auto size = std::filesystem::file_size(std::filesystem::path(std::u8string(file.begin(), file.end())), ec);
      // (gone is what the system says is not there; a file it will not speak about is no fault)
      if (ec ? ec == std::errc::no_such_file_or_directory || ec == std::errc::not_a_directory : (size == 0 && f["bytes"].NumberOr(0) > 0)) ++gone;
    }
    if (gone) bad.emplace_back(gone, Last(pack, "title").StringOr(Last(pack, "name").StringOr(name.substr(0, name.size() - 5))));
  }
  std::stable_sort(bad.begin(), bad.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (const auto& [gone, title] : bad) out.files += gone, out.parts.push_back(title);
  // (folders without records: taken over by hand from another copy; the game shows them, so nothing is missing)
  bool folders = false;
  for (const char* of : {"/maps", "/units", "/units-faf", "/units-mods"}) folders = folders || hostfs::IsDirectory(folder + of);
  out.kind = !bad.empty() ? 2 : records == 0 && !folders ? 1 : 0;
  return out;
}

}  // namespace

PartsFault LookAtParts(const std::string& folder) {
  int looked = 0;
  const std::atomic<bool> go{false};
  return Look(folder, go, &looked);
}

void StartPartsCheck(const std::string& folder) {
  EndPartsCheck();
  g_stop = false;
  g_thread = std::thread([folder] {
    try {
      const auto began = std::chrono::steady_clock::now();
      int looked = 0;
      PartsFault found = Look(folder, g_stop, &looked);
      if (g_stop) return;
      std::string names;
      for (const std::string& part : found.parts) names += (names.empty() ? "" : ", ") + part;
      Logf(found.kind ? LogLevel::Warning : LogLevel::Info, "moho64ui: the installed parts: %d files looked for in %.0f ms: %s%s", looked,
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(),
           found.kind == 0 ? "all there" : found.kind == 1 ? "no part is installed" : (std::to_string(found.files) + " are gone, of ").c_str(), names.c_str());
      const std::lock_guard<std::mutex> lock(g_mutex);
      g_found = std::move(found);
    } catch (const std::exception& e) {  // (a name that is no text, no memory: nothing to say then)
      Logf(LogLevel::Warning, "moho64ui: the installed parts could not be looked at: %s", e.what());
    }
  });
}

PartsFault CheckedParts(bool gameOnly) {
  const std::lock_guard<std::mutex> lock(g_mutex);
  return g_found.kind && !gameOnly ? g_found : g_damaged;
}

void NoteDamagedGameFile(const std::string& name, int pictures) {
  const std::lock_guard<std::mutex> lock(g_mutex);
  g_damaged = {name.empty() ? 0 : 3, {name}, pictures};
}

void EndPartsCheck() {
  g_stop = true;
  if (g_thread.joinable()) g_thread.join();
}

}  // namespace moho::ui
