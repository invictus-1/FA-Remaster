#include "beside.h"

#include <utility>

#include "core/fpenv.h"
#include "cpu_times.h"

namespace render {

Beside::~Beside() {
  Wait();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void Beside::Start(std::function<void()> work) {
  Wait();
  const moho::FpState fp = moho::GetFpState();
  work_ = [fp, work = std::move(work)] {
    struct Here {  // (put back whatever happens)
      moho::FpState was = moho::GetFpState();
      explicit Here(const moho::FpState& to) { moho::SetFpState(to); }
      ~Here() { moho::SetFpState(was); }
    } here(fp);
    work();
  };
  if (!thread_.joinable()) thread_ = std::thread([this] { Work(); });
  {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.store(kAsked, std::memory_order_release);
  }
  wake_.notify_one();
}

bool Beside::Wait() {
  if (state_.load(std::memory_order_acquire) == kNothing) return false;
  int asked = kAsked;
  const bool mine = state_.compare_exchange_strong(asked, kTaken);
  if (mine) {
    work_();
  } else {
    std::unique_lock<std::mutex> lock(mutex_);
    done_.wait(lock, [this] { return state_.load(std::memory_order_acquire) == kDone; });
  }
  work_ = nullptr;
  state_.store(kNothing, std::memory_order_release);
  return mine;
}

void Beside::Work() {
  CpuTimes::elsewhere = true;  // (the parts' times are the frames' thread's alone)
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || state_.load(std::memory_order_acquire) == kAsked; });
      if (stopping_) return;
    }
    int asked = kAsked;
    if (!state_.compare_exchange_strong(asked, kTaken)) continue;  // (the frames' thread has taken it itself)
    work_();
    {
      std::lock_guard<std::mutex> lock(mutex_);
      state_.store(kDone, std::memory_order_release);
    }
    done_.notify_one();
  }
}

}  // namespace render
