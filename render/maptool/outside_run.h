// [landmaker] [plantmaker] A program of its own started from the map tool (the terrain generator, the plant maker): what it says is kept
// line by line, and it ends when the tool ends, however that is.
#pragma once
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace maptool {

class OutsideRun {
 public:
  OutsideRun() = default;
  OutsideRun(const OutsideRun&) = delete;
  OutsideRun& operator=(const OutsideRun&) = delete;
  ~OutsideRun();  // (one at work is ended)
  // `line`: the whole command line, each path in quotes; `what`: the program's name in `why`.
  bool Start(std::string line, const char* what, std::string* why);
  void Stop();  // ends it, and what it started
  double Seconds() const;  // since it began, or that it took
  std::string LinesJson(int last) const;  // "lines_said":n,"lines":[...]: the last ones it said
  std::string LastLine() const;

  std::atomic<bool> over = false;  // set by the reader last of all: `code` and Seconds stand then
  unsigned long code = 1;
  bool stopped = false;  // the window's thread's: Stop was called

 private:
  void Say(std::string line);
  void Read();
  std::chrono::steady_clock::time_point began_ = std::chrono::steady_clock::now();
  double seconds_ = 0;
  void *process_ = nullptr, *job_ = nullptr, *lines_ = nullptr;  // (HANDLEs)
  std::thread reader_;
  mutable std::mutex mutex_;
  std::deque<std::string> said_;  // (the last ones)
  size_t count_ = 0;
};

}  // namespace maptool
