// The frame cap's pace (ui/app/frame_pace.h), with made-up clocks: built and run by hand, in no suite job.
//   zig c++ -std=c++20 -I ui ui/tests/frame_pace_test.cpp -o frame_pace_test && ./frame_pace_test
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/frame_pace.h"

using moho::ui::FramePace;
using moho::ui::SpareTime;
using namespace std::chrono;

static int failed = 0;
static void Check(bool ok, const char* what, double value) {
  std::printf("%s %s (%.3f)\n", ok ? "ok    " : "FAILED", what, value);
  if (!ok) ++failed;
}

// Frames that work `work` ms, each sleep ending `late(i)` ms late: the frames a second over 10,000 frames.
template <class Late>
static double Rate(double periodMs, double workMs, Late late, double* shortest = nullptr) {
  auto ns = [](double ms) { return duration_cast<FramePace::Clock::duration>(duration<double, std::milli>(ms)); };
  FramePace pace;
  FramePace::Clock::time_point t{hours(5)}, first = t, begun = t;
  if (shortest) *shortest = 1e9;
  const int n = 10000;
  for (int i = 0; i < n; ++i) {
    t += ns(workMs);
    const auto due = pace.Next(t, periodMs / 1000);
    if (due > t) t = due + ns(late(i));
    if (shortest && i > 1) *shortest = std::min(*shortest, duration<double, std::milli>(t - begun).count());
    begun = t;
  }
  return n / duration<double>(t - first).count();
}

// Frames shown on a screen of `periodMs`, the wait for its next picture somebody else's: one begins at the first refresh
// after the last was handed over, works `workMs(i)`, and with `use` all the time to spare goes to something else between.
// (`over(i)`: ms that this runs past the time it was given.) Returns the ms all of them took.
template <class Work, class Over>
double Screen(double periodMs, Work workMs, bool use, int n, double* used, Over over) {
  SpareTime spare;
  double t = 0, handed = 0, all = 0;
  for (int i = 0; i < n; ++i) {
    const double free = (std::floor(handed / periodMs) + 1) * periodMs;
    const double wait = std::max(0.0, free - t);
    t += wait;
    spare.Waited(wait);
    t += workMs(i), handed = t;
    if (const double given = use ? spare.Ms() : 0; given > 0) {
      const double took = given + over(i);
      all += took, t += took, spare.Used(took);
    }
  }
  if (used) *used = all / n;
  return t;
}
template <class Work>
double Screen(double periodMs, Work workMs, bool use, int n = 4000, double* used = nullptr) {
  return Screen(periodMs, workMs, use, n, used, [](int) { return 0.0; });
}

int main() {
  auto late1 = [](int) { return 1.0; };
  auto mixed = [](int i) { return (i * 37 % 100) / 100.0; };
  double shortest = 0;
  double r = Rate(1000.0 / 60, 5, late1);
  Check(r > 59.9 && r < 60.1, "cap 60, every sleep 1 ms late: 60 a second", r);
  r = Rate(1000.0 / 60, 5, mixed, &shortest);
  Check(r > 59.9 && r < 60.1, "cap 60, sleeps 0 to 1 ms late: 60 a second", r);
  Check(shortest > 15.6, "  the shortest frame is at most the lateness shorter", shortest);
  r = Rate(1000.0 / 120, 3, mixed);
  Check(r > 119.8 && r < 120.2, "cap 120: 120 a second", r);
  r = Rate(1000.0 / 60, 25, mixed);
  Check(r > 39.9 && r < 40.1, "frames of 25 ms under a cap of 60: 40 a second, no wait", r);
  r = Rate(0, 2, mixed);
  Check(r > 499 && r < 501, "no cap: no wait", r);
  {  // one frame of 200 ms: the next ones are at most one period made up, no row of hurried frames
    FramePace pace;
    FramePace::Clock::time_point t{hours(5)};
    pace.Next(t, 0.010);
    const auto slow = t + milliseconds(200);
    const auto a = pace.Next(slow, 0.010);
    const auto b = pace.Next(slow + milliseconds(1), 0.010);
    Check(a == slow, "after a slow frame: the next begins at once", duration<double, std::milli>(a - slow).count());
    Check(b - a == milliseconds(10), "  and the one after a whole period later", duration<double, std::milli>(b - a).count());
    const auto c = pace.Next(b, 0.002);
    Check(c - b == milliseconds(2), "a cap changed counts at once", duration<double, std::milli>(c - b).count());
  }
  for (const double period : {1000.0 / 60, 1000.0 / 144, 1000.0 / 240}) {  // the time to spare used (SpareTime): no frame lost by it
    const double part = period / 16.7;
    auto even = [&](int) { return 8 * part; };
    auto hitches = [&](int i) { return i % 200 == 150 ? 18 * part : 8 * part; };
    auto wild = [&](int i) { return (4 + i * 37 % 100 / 12.0) * part; };
    auto pause = [&](int i) { return i == 1000 ? 400.0 : 8 * part; };
    auto full = [&](int) { return 16.6 * part; };
    double used = 0;
    double more = Screen(period, even, true, 4000, &used) - Screen(period, even, false);
    Check(more < period + 1, "even frames: none later for the time used", more);
    if (period > 4.5) Check(used > (period - 8 * part) * 0.4, "  and much of the time to spare is used, ms a frame", used);
    more = Screen(period, hitches, true) / Screen(period, hitches, false);
    Check(more < 1.01, "a slow frame now and then: as many frames as without", more);
    more = Screen(period, wild, true) / Screen(period, wild, false);
    Check(more < 1.03, "frames of very different work: nearly as many", more);
    more = Screen(period, pause, true) - Screen(period, pause, false);
    Check(more < 2 * period, "after one long pause: as before", more);
    // (every fiftieth time it takes 1.5 ms more than given, half a millisecond past the one kept back)
    more = Screen(period, even, true, 4000, nullptr, [](int i) { return i % 50 == 7 ? 1.5 : 0.0; }) / Screen(period, even, false);
    Check(more < 1.025, "the time given run past now and then: one frame lost each time, no more", more);
    more = Screen(period, full, true) - Screen(period, full, false);
    Check(more < period, "nothing to spare: nothing used", more);
  }
  std::printf("TEST done: %d failed\n", failed);
  return failed != 0;
}
