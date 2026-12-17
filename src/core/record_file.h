// A file of a running game written on a thread of its own: the replay proof (sim/fingerprint.h), and for the interface
// the replay and the game's record.
//
// Such a file is written as the game goes, so that a game that ends badly keeps what it had. Written by the thread that
// plays or draws, a drive busy with something else held the game: single writes of up to 4 s were measured while another
// program filled the same drive (2026-12-17). Here Write only puts the bytes in a list; the thread writes and flushes
// them at once, in the order they came.
//
// Whoever READS the file while the game still writes it calls Flush first: it returns when all that was given is in the
// file. The destructor writes what is left, then closes the file.
//
// The list never lies in the game's own block of memory (core/sim_heap.h), whatever the calling thread works in: one
// thread at most works in a heap, and a saved game read back replaces the block.
#pragma once

#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace moho {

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
  std::string name_;
  std::function<void()> beforeWrite_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  std::string waiting_;   // given and not yet taken by the thread
  bool writing_ = false;  // (the thread has some in its hands)
  bool quit_ = false;
  bool failed_ = false;   // (the thread's own: a failed write is said once)
  std::thread thread_;
};

}  // namespace moho
