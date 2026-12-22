// [landmaker] (land_runs.h)
#include "land_runs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include "../textures.h"
#include "core/vfs.h"

#include <windows.h>  // (last: its words near and far are names in ours)

namespace maptool {
namespace {

bool Word(const std::string& s, const char* more) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [more](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr(more, c); });
}

// "seed=23 rivers.top=300": the program's --set, one each. Words and plain values only: no quotes, brackets or folders.
bool Changes(const std::string& text, std::vector<std::string>* out, std::string* why) {
  std::string one;
  auto take = [&] {
    if (one.empty()) return true;
    const size_t eq = one.find('=');
    if (eq == std::string::npos || one[0] == '-' || !Word(one.substr(0, eq), "_.") || !Word(one.substr(eq + 1), "_.+-"))
      return *why = "\"" + one + "\" is no change: word=value, such as seed=23 or rivers.top=300, blanks between several", false;
    if (one.rfind("game.name=", 0) == 0) return *why = "the map's name is the value name, not a change", false;
    out->push_back(std::exchange(one, ""));
    return true;
  };
  for (const char c : text)
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r') one += c;
    else if (!take()) return false;
  if (!take()) return false;
  return out->size() <= 64 || (*why = "64 changes at most", false);
}

std::vector<std::string> SettingsIn(const std::string& folder) {
  std::vector<std::string> names;
  std::error_code error;
  for (auto it = std::filesystem::directory_iterator(std::filesystem::path(folder), error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
    if (const std::string name = it->path().stem().string(); it->path().extension() == ".json" && Word(name, "_-")) names.push_back(name);
  std::sort(names.begin(), names.end());
  return names;
}

}  // namespace

struct LandRuns::Run {
  std::string settings, map, folder;
  std::vector<std::string> changes;
  std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
  HANDLE process = nullptr, job = nullptr, lines = nullptr;
  std::thread reader;
  std::atomic<bool> over = false;  // set by the reader last of all: `code`, `seconds` and `last` stand then
  unsigned long code = 1;
  double seconds = 0;
  bool stopped = false, taken = false, there = false;  // the window's thread's: ended by terrain_stop; taken in by Step; its map can be opened
  mutable std::mutex mutex;
  std::deque<std::string> said;  // (the last ones)
  size_t count = 0;

  void Say(std::string line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.size() > 400) line.resize(400);
    for (char& c : line)
      if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = c == '\t' ? ' ' : '?';
    const std::lock_guard<std::mutex> lock(mutex);
    ++count;
    said.push_back(std::move(line));
    if (said.size() > 1000) said.pop_front();
  }
  void Read() {
    char part[4096];
    DWORD n = 0;
    std::string line;
    while (ReadFile(lines, part, sizeof part, &n, nullptr) && n > 0)
      for (DWORD i = 0; i < n; ++i) {
        if (part[i] != '\n') line += part[i];
        if (part[i] == '\n' || line.size() > 4000) Say(std::exchange(line, ""));
      }
    if (!line.empty()) Say(line);
    WaitForSingleObject(process, INFINITE);
    DWORD ended = 1;
    if (GetExitCodeProcess(process, &ended)) code = ended;
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    over = true;
  }
  ~Run() {
    if (job && !over) TerminateJobObject(job, 1);
    if (reader.joinable()) reader.join();
    for (const HANDLE h : {process, job, lines})
      if (h) CloseHandle(h);
  }
};

LandRuns::LandRuns(MapCommands* commands, moho::Vfs* vfs, const std::string& work, const std::string& program, const std::string& settings)
    : commands_(commands), vfs_(vfs), work_(work), program_(program), settings_(settings) {}
LandRuns::~LandRuns() = default;

// (a run writes run.json last of all: a folder without it was not finished)
void LandRuns::MountMade(moho::Vfs* vfs, const std::string& work) {
  std::vector<std::string> folders;
  std::error_code error, no;
  for (auto it = std::filesystem::directory_iterator(std::filesystem::path(work + "/generated"), error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
    if (std::filesystem::is_regular_file(it->path() / "run.json", no) && std::filesystem::is_directory(it->path() / "maps", no)) folders.push_back(it->path().generic_string());
  std::sort(folders.begin(), folders.end());
  for (const std::string& f : folders) vfs->Mount(f + "/maps", "/maps");
}

bool LandRuns::Begin(const std::string& settings, const std::string& wanted, const std::string& changes, std::string* why) {
  std::error_code error;
  if (program_.empty() || settings_.empty()) return *why = "no generator: the tool was started without --generator and --generator-settings", false;
  if (!std::filesystem::is_regular_file(std::filesystem::path(program_), error)) return *why = "the generator is not there: " + program_, false;
  if (run_ && !run_->taken) return *why = "a run is at work; terrain_status shows it, terrain_stop ends it", false;
  const std::vector<std::string> there = SettingsIn(settings_);
  if (std::find(there.begin(), there.end(), settings) == there.end()) {
    std::string list;
    for (const std::string& n : there) list += (list.empty() ? "" : ", ") + n;
    return *why = "there are no settings \"" + settings + "\"; there are: " + list, false;
  }
  std::string name = wanted.empty() ? "TX_" + settings : wanted;
  for (char& c : name) c = c == '-' ? '_' : static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
  if (name.size() > 40) name.resize(40);
  if (!Word(name, "_")) return *why = "a name has letters, digits and _", false;
  const auto run = std::make_shared<Run>();
  if (!Changes(changes, &run->changes, why)) return false;
  run->settings = settings;
  // (a number no folder and no map has yet: the new folder is made here, and is this run's alone)
  std::filesystem::create_directories(std::filesystem::path(work_ + "/generated"), error);
  for (int n = 1; n < 10000 && run->folder.empty(); ++n) {
    const std::string map = name + "_" + std::to_string(n), folder = work_ + "/generated/" + map;
    if (!commands_->HasMap(map) && std::filesystem::create_directory(std::filesystem::path(folder), error)) run->map = map, run->folder = folder;
  }
  if (run->folder.empty()) return *why = "no new folder could be made in " + work_ + "/generated", false;

  std::string line = "\"" + program_ + "\" run \"" + settings_ + "/" + settings + ".json\" --out \"" + run->folder + "\"";
  for (const std::string& c : run->changes) line += " --set " + c;
  line += " --set \"game.name=\\\"" + run->map + "\\\"\"";
  // (it gets the end of the pipe it writes to and nothing else of ours; the job ends it when this program ends, however that is)
  SECURITY_ATTRIBUTES given = {sizeof given, nullptr, TRUE};
  HANDLE write = nullptr;
  if (!CreatePipe(&run->lines, &write, &given, 0)) return *why = "no pipe", false;
  SetHandleInformation(run->lines, HANDLE_FLAG_INHERIT, 0);
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<char> room(size);
  STARTUPINFOEXA start = {};
  start.StartupInfo.cb = sizeof start;
  start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = write;
  start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
  PROCESS_INFORMATION process = {};
  bool ok = InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size);
  if (ok) {
    ok = UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &write, sizeof write, nullptr, nullptr) &&
         CreateProcessA(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                        &start.StartupInfo, &process);
    DeleteProcThreadAttributeList(start.lpAttributeList);
  }
  CloseHandle(write);
  if (!ok) return *why = "the generator could not be started (" + std::to_string(GetLastError()) + ")", false;
  run->process = process.hProcess;
  run->job = CreateJobObjectA(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
  limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!run->job || !SetInformationJobObject(run->job, JobObjectExtendedLimitInformation, &limit, sizeof limit) || !AssignProcessToJobObject(run->job, run->process)) {
    TerminateProcess(run->process, 1);
    CloseHandle(process.hThread);
    run->over = true;
    return *why = "the generator could not be held", false;
  }
  ResumeThread(process.hThread);
  CloseHandle(process.hThread);
  run->reader = std::thread([r = run.get()] { r->Read(); });
  run_ = run;
  std::printf("moho64map: generator: %s into %s\n", settings.c_str(), run->folder.c_str());
  return true;
}

void LandRuns::Step() {
  if (!run_ || run_->taken || !run_->over || commands_->Busy()) return;
  run_->taken = true;
  std::error_code error;
  const std::string file = "/maps/" + run_->map + "/" + run_->map + ".scmap";
  if (run_->code == 0 && !run_->stopped && std::filesystem::is_regular_file(std::filesystem::path(run_->folder + file), error)) {
    {
      const std::unique_lock<std::shared_mutex> files(render::FilesLock());
      vfs_->Mount(run_->folder + "/maps", "/maps");
    }
    run_->there = commands_->TakeMap(file);
  }
  std::printf("moho64map: generator: %s ended with %lu after %.0f s%s\n", run_->map.c_str(), run_->code, run_->seconds, run_->there ? "; its map can be opened" : "; no map");
}

std::string LandRuns::Status(int lines) const {
  std::string out = "{\"settings\":[";
  if (!settings_.empty())
    for (const std::string& n : SettingsIn(settings_)) out += (out.back() == '[' ? "" : ",") + Quoted(n);
  out += "],\"run\":";
  if (!run_) return out + "null}";
  const Run& r = *run_;
  const char* state = !r.taken ? "working" : r.there ? "done" : r.stopped ? "stopped" : "failed";
  const double seconds = r.over ? r.seconds : std::chrono::duration<double>(std::chrono::steady_clock::now() - r.began).count();
  char number[32];
  std::snprintf(number, sizeof number, "%.1f", seconds);
  out += "{\"state\":" + Quoted(state) + ",\"settings\":" + Quoted(r.settings) + ",\"map\":" + Quoted(r.map) + ",\"seconds\":" + number + ",\"exit_code\":" + (r.over ? std::to_string(r.code) : "null") +
         ",\"folder\":" + Quoted(r.folder) + ",\"changes\":[";
  for (size_t i = 0; i < r.changes.size(); ++i) out += (i ? "," : "") + Quoted(r.changes[i]);
  const std::lock_guard<std::mutex> lock(r.mutex);
  out += "],\"lines_said\":" + std::to_string(r.count) + ",\"lines\":[";
  const size_t from = r.said.size() - std::min(r.said.size(), static_cast<size_t>(std::max(lines, 0)));
  for (size_t i = from; i < r.said.size(); ++i) out += (i > from ? "," : "") + Quoted(r.said[i]);
  return out + "]}}";
}

void LandRuns::AddCommands() {
  const Value lines{"lines", "number", false, 0, 1000, "so many of the last lines it said (20)"};
  std::vector<OutsideCommand> all;
  all.push_back({"terrain_run",
                 "Makes a whole new map with the generator, a program of its own, from settings by name. Answers at once; terrain_status shows how far it is, and when its state is done, map_open opens "
                 "the map it names. Every run has a folder and a map name of its own; the map shown stays as it is.",
                 {{"settings", "text", true, 0, 0, "which settings, as terrain_status lists them"},
                  {"name", "text", false, 0, 0, "the map's name, letters, digits and _; a number is put behind it (TX_ and the settings' name)"},
                  {"changes", "text", false, 0, 0, "values of the settings changed for this run: word=value, blanks between several, such as: seed=23 rivers.top=300"}},
                 [this](const render::JsonValue& v, std::string* json, std::string* why) {
                   if (!Begin(v["settings"].StringOr(""), v["name"].StringOr(""), v["changes"].StringOr(""), why)) return false;
                   *json = Status(0);
                   return true;
                 }});
  all.push_back({"terrain_status", "The settings there are, and the generator's last run: working, done (its map can be opened), failed or stopped; its exit code (0: no fault), and the lines it said.",
                 {lines},
                 [this](const render::JsonValue& v, std::string* json, std::string*) {
                   *json = Status(static_cast<int>(v["lines"].NumberOr(20)));
                   return true;
                 }});
  all.push_back({"terrain_stop", "Ends the generator's run. What it has written so far stays in its folder; it is no map.", {},
                 [this](const render::JsonValue&, std::string* json, std::string* why) {
                   if (!run_ || run_->over) return *why = "no run is at work", false;
                   run_->stopped = true;
                   TerminateJobObject(run_->job, 1);
                   *json = "{\"stopping\":" + Quoted(run_->map) + "}";
                   return true;
                 }});
  commands_->Add(std::move(all));
}

}  // namespace maptool
