// The pace of a window's frames under a frame cap (run_window.cpp): when may the next frame begin?
#pragma once
#include <chrono>

namespace moho::ui {

// The moments the frames are due lie one period apart, whatever each frame did: a sleep that ends late (Windows wakes a
// thread up to a millisecond late) is made up by the next frame, so a cap of 60 gives 60 frames a second. (Until
// 2026-12-21 the next frame was due one period after the start of the one before: every late wake was added, and a cap
// of 60 gave 56 frames a second, one of 120 gave 106.)
struct FramePace {
  using Clock = std::chrono::steady_clock;
  Clock::time_point due{};

  // `here`: now, the frame done. `period`: the shortest frame in seconds, 0 for none. Returns the moment to wait for.
  Clock::time_point Next(Clock::time_point here, double period) {
    if (period <= 0) return due = here;
    const auto step = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(period));
    due += step;
    if (due + step < here) due = here;         // (more than a whole frame behind: no row of hurried frames after a slow one)
    if (due > here + step) due = here + step;  // (never longer than a period: a cap just changed)
    return due;
  }
};

}  // namespace moho::ui
