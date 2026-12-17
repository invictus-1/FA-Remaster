#include "core/record_file.h"

#include <atomic>
#include <chrono>
#include <system_error>
#include <utility>

#include "core/log.h"
#include "core/sim_heap.h"

namespace moho {
namespace {
std::atomic<int> g_withBytes{0};  // the RecordFiles that have bytes not written yet
}

RecordFile::RecordFile(std::FILE* file, const std::string& name, const std::function<void()>& beforeWrite) : file_(file) {
  const simheap::Scope outside(-1);  // (copies: what the caller made may lie in the block)
  name_ = name;
  beforeWrite_ = beforeWrite;
  try {
    thread_ = std::thread([this] { Run(); });
  } catch (const std::system_error&) {
    Logf(LogLevel::Warning, "%s is written without a thread of its own (the system gave none)", name_.c_str());
  }
}

RecordFile::~RecordFile() {
  if (thread_.joinable()) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      quit_ = true;
    }
    wake_.notify_one();
    thread_.join();
  }
  std::fclose(file_);
}

void RecordFile::Write(const std::string& bytes) {
  if (bytes.empty()) return;
  const simheap::Scope outside(-1);
  if (!thread_.joinable()) {
    g_withBytes.fetch_add(1);
    Out(bytes);
    g_withBytes.fetch_sub(1);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    waiting_ += bytes;
    if (given_ == written_) g_withBytes.fetch_add(1);
    given_ += bytes.size();
  }
  wake_.notify_one();
}

void RecordFile::Flush() {
  std::unique_lock<std::mutex> lock(mutex_);
  const uint64_t until = given_;
  done_.wait(lock, [this, until] { return written_ >= until; });
}

void RecordFile::Out(const std::string& bytes) {
  if (beforeWrite_) beforeWrite_();
  const bool whole = std::fwrite(bytes.data(), 1, bytes.size(), file_) == bytes.size();
  if ((std::fflush(file_) != 0 || !whole) && !failed_) {
    failed_ = true;
    Logf(LogLevel::Warning, "%s could not be written to the end (is the drive full?)", name_.c_str());
  }
}

void RecordFile::Run() {
  std::string bytes;
  std::unique_lock<std::mutex> lock(mutex_);
  for (;;) {
    wake_.wait(lock, [this] { return quit_ || !waiting_.empty(); });
    if (waiting_.empty()) return;  // (the end asked for, and all of it written)
    bytes.clear();
    bytes.swap(waiting_);
    lock.unlock();
    Out(bytes);
    lock.lock();
    written_ += bytes.size();
    if (written_ == given_) g_withBytes.fetch_sub(1);
    done_.notify_all();
  }
}

bool RecordFile::WaitForAll(int milliseconds) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
  while (g_withBytes.load() > 0) {
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return true;
}

}  // namespace moho
