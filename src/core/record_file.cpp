#include "core/record_file.h"

#include "core/log.h"
#include "core/sim_heap.h"

namespace moho {

RecordFile::RecordFile(std::FILE* file, std::string name, std::function<void()> beforeWrite)
    : file_(file) {
  const simheap::Scope outside(-1);
  name_ = std::string(name.data(), name.size());
  beforeWrite_ = std::move(beforeWrite);
  thread_ = std::thread([this] { Run(); });
}

RecordFile::~RecordFile() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    quit_ = true;
  }
  wake_.notify_one();
  thread_.join();
  std::fclose(file_);
}

void RecordFile::Write(const std::string& bytes) {
  if (bytes.empty()) return;
  {
    const simheap::Scope outside(-1);
    std::lock_guard<std::mutex> lock(mutex_);
    waiting_ += bytes;
  }
  wake_.notify_one();
}

void RecordFile::Flush() {
  std::unique_lock<std::mutex> lock(mutex_);
  done_.wait(lock, [this] { return waiting_.empty() && !writing_; });
}

void RecordFile::Run() {
  std::string bytes;
  std::unique_lock<std::mutex> lock(mutex_);
  for (;;) {
    wake_.wait(lock, [this] { return quit_ || !waiting_.empty(); });
    if (waiting_.empty()) return;  // (the end asked for, and all of it written)
    bytes.clear();
    bytes.swap(waiting_);
    writing_ = true;
    lock.unlock();
    if (beforeWrite_) beforeWrite_();
    const bool whole = std::fwrite(bytes.data(), 1, bytes.size(), file_) == bytes.size();
    if ((std::fflush(file_) != 0 || !whole) && !failed_) {
      failed_ = true;
      Logf(LogLevel::Warning, "%s could not be written to the end (is the drive full?)", name_.c_str());
    }
    lock.lock();
    writing_ = false;
    if (waiting_.empty()) done_.notify_all();
  }
}

}  // namespace moho
