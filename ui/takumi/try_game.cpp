// (try_game.h)
#include "try_game.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <fstream>

namespace takumi {
namespace fs = std::filesystem;
namespace {

std::wstring Wide(const std::string& s) {
  std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
  return w;
}
// One argument as Windows programs take it apart again.
std::wstring Argument(const std::string& s) {
  std::wstring out = L"\"";
  size_t slashes = 0;
  for (const wchar_t c : Wide(s)) {
    if (c == L'"') out.append(slashes + 1, L'\\');
    slashes = c == L'\\' ? slashes + 1 : 0;
    out += c;
  }
  return out.append(slashes, L'\\') + L"\"";
}

}  // namespace

TryGame::~TryGame() {
  if (process_) CloseHandle(process_);
}

void TryGame::Read(const std::string& work) {
  work_ = work;
  wchar_t exe[1024] = {};
  GetModuleFileNameW(nullptr, exe, 1023);
  std::ifstream in(fs::path(exe).parent_path() / "game.txt");
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("prefs = ", 0) == 0) prefs_ = line.substr(8);
    else if (!line.empty()) start_.push_back(line);
  }
  std::error_code no;
  if (!start_.empty() && !fs::exists(Wide(start_[0]), no)) start_.clear();
}

bool TryGame::Running() {
  if (process_ && WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) CloseHandle(process_), process_ = nullptr;
  return process_ != nullptr;
}

bool TryGame::Start(const std::string& map, bool own, const std::vector<std::string>& options, const std::vector<std::string>& game, std::string* why) {
  if (!Has() || Running()) return *why = "The game is running already.", false;
  std::error_code bad;
  // The saved changes, where the game looks for a map's: <a folder of maps>/<map>/overlay. Only this map's, as they are now.
  const fs::path root = fs::absolute(Wide(work_), bad) / "try", maps = root / "maps", to = maps / Wide(map) / "overlay", from = fs::path(Wide(work_)) / "overlays" / Wide(map);
  if (bad) return *why = "Takumi's work folder was not found.", false;
  fs::remove_all(maps, bad);
  fs::create_directories(to, bad);
  if (!own && fs::exists(from)) fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, bad);
  if (bad) return *why = "The changes could not be copied for the game.", false;
  std::wstring line;
  for (const std::string& a : start_) line += (line.empty() ? L"" : L" ") + Argument(a);
  auto path = [&line](const wchar_t* option, const fs::path& p) { line += std::wstring(L" ") + option + L" \"" + p.wstring() + L"\""; };
  path(L"--maps", own ? root.parent_path() / "maps" : maps);
  path(L"--log", root / "game.log");
  if (!prefs_.empty()) {
    fs::copy_file(Wide(prefs_), root / "game.prefs", fs::copy_options::overwrite_existing, bad);
    if (bad) return *why = "The game's preferences could not be read.", false;
    path(L"--prefs", root / "game.prefs");
  }
  for (const std::string& a : options) line += L" " + Argument(a);
  line += L" --";
  for (const std::string& a : game) line += L" " + Argument(a);
  STARTUPINFOW start = {};
  start.cb = sizeof start;
  PROCESS_INFORMATION made = {};
  const std::wstring program = Wide(start_[0]), folder = fs::path(program).parent_path().wstring();
  if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &start, &made)) return *why = "The game could not be started.", false;
  CloseHandle(made.hThread);
  process_ = made.hProcess;
  return true;
}

}  // namespace takumi
