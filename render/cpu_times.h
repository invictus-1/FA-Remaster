// The processor's time in named parts of a frame, for the viewer's --timings: a part runs from
// CpuTimes::Part(name) to the next Part call (or Part(nullptr)), and each part's time is added up
// over the frame. The viewer takes the list once a frame. Off (the default): nothing is measured.
// The main thread's alone. ([tracy] In the profiler build every part is also a zone "render: <part>", render_trace.h.)
#pragma once

#include <chrono>
#include <cstring>
#include <utility>
#include <vector>

#include "hitch_log.h"
#include "render_trace.h"

namespace render {

struct CpuTimes {
  inline static bool on = false;
  inline static std::vector<std::pair<const char*, double>> parts;  // name (a string literal), ms
  // [warmtarget] A thread other than the main one that runs a frame's code (a warm frame recorded on a world's loading
  // thread, WorldPicture::BeginMap) sets this on itself: its parts are not measured (the lists are the main thread's).
  inline static thread_local bool elsewhere = false;

  static const char* Current() { return on ? current_ : HitchLog::PartNow(); }  // (to go back to it after parts of one's own)
  static void Part(const char* name) {
    trace::Stage(name);  // [tracy] (each part a zone in the profiler, on any thread, --timings or not)
    if (elsewhere) return;
    HitchLog::Part(name);  // [waitnames] (a long one named in the game's log of long frames)
    if (!on) return;
    const auto now = std::chrono::steady_clock::now();
    if (current_) Add(current_, std::chrono::duration<double, std::milli>(now - since_).count());
    current_ = name;
    since_ = now;
  }

 private:
  static void Add(const char* name, double ms) {
    for (auto& p : parts)
      if (p.first == name || std::strcmp(p.first, name) == 0) {
        p.second += ms;
        return;
      }
    parts.emplace_back(name, ms);
  }
  inline static const char* current_ = nullptr;
  inline static std::chrono::steady_clock::time_point since_;
};

}  // namespace render
