// [beside] One piece of a frame's work done on a thread of its own while the frames' thread goes on with what does not need
// it: Start hands it over, Wait is where its result is needed. Should that thread not have begun it by then, the frames'
// thread does it itself: never later than without. It is not the pool (jobs.h), which the frames' thread goes on using: the
// piece must not hand the pool anything, or the frames' thread would find it taken.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace render {

class Beside {
 public:
  ~Beside();
  // `work` run once, beside the caller, with the caller's rounding and denormals. One at a time: one under way is waited for.
  void Start(std::function<void()> work);
  // Returns when what Start was given is done (at once when nothing was). True: the caller did it itself just now.
  bool Wait();
  bool Busy() const { return state_.load(std::memory_order_acquire) != kNothing; }

 private:
  enum State : int { kNothing, kAsked, kTaken, kDone };
  void Work();
  std::atomic<int> state_{kNothing};
  std::function<void()> work_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  bool stopping_ = false;
  std::thread thread_;
};

}  // namespace render
