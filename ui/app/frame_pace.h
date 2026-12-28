// The pace of a window's frames under a frame cap (run_window.cpp): when may the next frame begin?
#pragma once
#include <algorithm>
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

// How long the program may do something else between two frames whose pace somebody else keeps (the renderer's wait for
// the screen's next picture, at the start of each frame): only what every one of the last frames had to spare, less a
// millisecond, so that no frame begins later than it would. A frame that found nothing left of its wait says that the
// time given was too long, or just right, which cannot be told apart: none is given for the next frames, and their
// waits show the truth again. (One long wait, after a slow frame or with the window hidden, therefore changes nothing.)
struct SpareTime {
  static constexpr int kFrames = 8;
  double last[kFrames] = {};
  int at = 0;
  double given = 0;

  // At a frame's start: `wait` ms were waited for its time.
  void Waited(double wait) {
    last[at++ % kFrames] = given > 0 && wait < 0.5 ? 0 : given + wait;
    given = 0;
  }
  // The ms that may be used now, 0 for none; what of them was used is given to Used.
  double Ms() const { return std::clamp(*std::min_element(last, last + kFrames) - 1.0, 0.0, 16.0); }
  void Used(double ms) { given = ms; }
};

}  // namespace moho::ui
