// A file of a running game written on a thread of its own: the replay proof (sim/fingerprint.h); the interface writes a
// game's replay and record the same way.
//
// Such a file is written as the game goes, so that a game that ends badly keeps what it had. Written by the thread that
// plays or draws, a drive busy with something else held the game: single calls of up to 4 s were measured while another
// program filled the same drive (2026-12-17). Here Write only puts the bytes in a list; the thread writes and flushes
// them at once, in the order they came.
//
// Whoever READS the file while the game still writes it calls Flush first: it returns when all that was given until then
// has been written. The destructor writes what is left, then closes the file. A host's crash hook can wait for the
// writers, for a limited time (WaitForAll). A program ended from outside (the task manager, Windows going down) loses
// what its writer had not written yet: normally nothing or the last piece; while the drive stands, what came since then.
//
// A write that fails (a full drive) is said once in the log; its bytes are dropped and nothing waits for them.
//
// Its lists never lie in the game's own block of memory (core/sim_heap.h), whatever the calling thread works in: one
// thread at most works in a heap, and a saved game read back replaces the block. The object itself lies where it is
// made: make it outside the block too (simheap::Scope outside(-1), as GameFingerprint::Write).
#pragma once

#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace moho {

class RecordFile {
 public:
  // `file`: open for writing, this object's from here on. `name`: for the log, when a write fails.
  // `beforeWrite` (a test's): called before each write, on the thread that writes.
  RecordFile(std::FILE* file, const std::string& name, const std::function<void()>& beforeWrite = nullptr);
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
  void Out(const std::string& bytes);
  std::FILE* file_;
  std::string name_;
  std::function<void()> beforeWrite_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  std::string waiting_;                // given and not yet taken by the thread
  uint64_t given_ = 0, written_ = 0;   // bytes since the start
  bool quit_ = false;
  bool failed_ = false;   // (the writing thread's own: a failed write is said once)
  std::thread thread_;    // (none where the system gave none: Write then writes itself, as before there was one)
};

}  // namespace moho
