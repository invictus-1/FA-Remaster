// A game's record written on a thread of its own (GameSession::Record: the replay file, the stream).
//
// Every beat's orders are written as the game goes, so that a game that ends badly keeps what it had. Written by the
// thread that draws, a drive that was busy with something else held the picture: up to 4.3 s a write while another
// program filled the same drive (measured 2026-12-17). Here Write only puts the bytes in a list; the thread writes and
// flushes them at once, in the order they came.
//
// Whoever READS the file while the game still writes it calls Flush first: it returns when all that was given is in the
// file. The destructor writes what is left, then closes the file.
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
  // All the bytes given so far are in the file (waits for the drive).
  void Flush();

 private:
  void Run();
  std::FILE* file_;
  const std::string name_;
  const std::function<void()> beforeWrite_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  std::string waiting_;   // given and not yet taken by the thread
  bool writing_ = false;  // (the thread has some in its hands)
  bool quit_ = false;
  bool failed_ = false;   // (the thread's own: a failed write is said once)
  std::thread thread_;    // (the last: it starts when the rest is there)
};

}  // namespace moho::ui
