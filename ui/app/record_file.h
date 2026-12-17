// A game's record written on a thread of its own (GameSession::Record: the replay file, the stream).
//
// Every beat's orders are written as the game goes, so that a game that ends badly keeps what it had. Written by the
// thread that draws, a drive that was busy with something else held the picture: up to 4.3 s a write while another
// program filled the same drive (measured 2026-12-17). Here Write only puts the bytes in a list; the thread writes and
// flushes them at once, in the order they came.
//
// Whoever READS the file while the game still writes it calls Flush first: it returns when all that was given has been
// written. The destructor writes what is left, then closes the file. A crash waits for the writers, at most 2 s
// (WaitForAll, the crash's hook in main.cpp). A program ended from outside (the task manager, Windows going down) loses
// what its writer had not written yet: normally nothing or the last beat; while the drive stands, the beats since then.
//
// A write that fails (a full drive) is said once in the log; its bytes are dropped and nothing waits for them.
#pragma once

#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace moho::ui {

class RecordFile {
 public:
  // `file`: open for writing, this object's from here on. `name`: for the log, when a write fails.
  // `beforeWrite` (the test's): called on the thread before each write.
  RecordFile(std::FILE* file, std::string name, std::function<void()> beforeWrite = nullptr);
  ~RecordFile();
  RecordFile(const RecordFile&) = delete;
  RecordFile& operator=(const RecordFile&) = delete;

  void Write(const std::string& bytes);
  // Waits until all the bytes given so far have been written (or their write has failed).
  void Flush();

  // Waits until no RecordFile has bytes to write, at most so long; false: some still has. Takes no lock: for a crash.
  static bool WaitForAll(int milliseconds);

 private:
  void Run();
  std::FILE* file_;
  const std::string name_;
  const std::function<void()> beforeWrite_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  std::string waiting_;   // given and not yet taken by the thread
  bool writing_ = false;  // (the thread has some in its hands)
  bool counted_ = false;  // (counted among those with bytes to write: WaitForAll)
  bool quit_ = false;
  bool failed_ = false;   // (the thread's own: a failed write is said once)
  std::thread thread_;    // (the last: it starts when the rest is there)
};

}  // namespace moho::ui
