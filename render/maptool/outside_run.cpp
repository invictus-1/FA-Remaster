// [landmaker] [plantmaker] (outside_run.h)
#include "outside_run.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "map_commands.h"

#include <windows.h>  // (last: its words near and far are names in ours)

namespace maptool {

void OutsideRun::Say(std::string line) {
  while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
  if (line.size() > 400) line.resize(400);
  for (char& c : line)
    if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = c == '\t' ? ' ' : '?';
  const std::lock_guard<std::mutex> lock(mutex_);
  ++count_;
  said_.push_back(std::move(line));
  if (said_.size() > 1000) said_.pop_front();
}

void OutsideRun::Read() {
  char part[4096];
  DWORD n = 0;
  std::string line;
  while (ReadFile(lines_, part, sizeof part, &n, nullptr) && n > 0)
    for (DWORD i = 0; i < n; ++i) {
      if (part[i] != '\n') line += part[i];
      if (part[i] == '\n' || line.size() > 4000) Say(std::exchange(line, ""));
    }
  if (!line.empty()) Say(line);
  WaitForSingleObject(process_, INFINITE);
  DWORD ended = 1;
  if (GetExitCodeProcess(process_, &ended)) code = ended;
  seconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count();
  over = true;
}

OutsideRun::~OutsideRun() {
  if (job_ && !over) TerminateJobObject(job_, 1);
  if (reader_.joinable()) reader_.join();
  for (void* h : {process_, job_, lines_})
    if (h) CloseHandle(h);
}

void OutsideRun::Stop() {
  stopped = true;
  if (job_) TerminateJobObject(job_, 1);
}

double OutsideRun::Seconds() const { return over ? seconds_ : std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count(); }

std::string OutsideRun::LinesJson(int last) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  std::string out = "\"lines_said\":" + std::to_string(count_) + ",\"lines\":[";
  const size_t from = said_.size() - std::min(said_.size(), static_cast<size_t>(std::max(last, 0)));
  for (size_t i = from; i < said_.size(); ++i) out += (i > from ? "," : "") + Quoted(said_[i]);
  return out + "]";
}

std::string OutsideRun::LastLine() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return said_.empty() ? std::string() : said_.back();
}

bool OutsideRun::Start(std::string line, const char* what, std::string* why) {
  // (it gets the end of the pipe it writes to and nothing else of ours; the job ends it when this program ends, however that is)
  SECURITY_ATTRIBUTES given = {sizeof given, nullptr, TRUE};
  HANDLE write = nullptr;
  if (!CreatePipe(&lines_, &write, &given, 0)) return *why = "no pipe", false;
  SetHandleInformation(lines_, HANDLE_FLAG_INHERIT, 0);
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
  if (!ok) return *why = std::string(what) + " could not be started (" + std::to_string(GetLastError()) + ")", false;
  process_ = process.hProcess;
  job_ = CreateJobObjectA(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
  limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job_ || !SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limit, sizeof limit) || !AssignProcessToJobObject(job_, process_)) {
    TerminateProcess(process_, 1);
    CloseHandle(process.hThread);
    over = true;
    return *why = std::string(what) + " could not be held", false;
  }
  ResumeThread(process.hThread);
  CloseHandle(process.hThread);
  reader_ = std::thread([this] { Read(); });
  return true;
}

}  // namespace maptool
