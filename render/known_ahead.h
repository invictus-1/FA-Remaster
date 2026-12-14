// [unitwork] While several looks go through the frame's units at once (unit_work.cpp), nothing may be looked up for the
// first time: a blueprint read, a picture made. The loop does that before. Should one be missed, this says so in the log.
#pragma once

#include <cstdio>
#include <string>

namespace render {

struct KnownAhead {
  inline static thread_local bool now = false;  // (this thread is at such work)
  static void FirstTime(const char* what, const std::string& of) {
    if (now) std::fprintf(stderr, "render: UNITWORK looked up late: %s of %s\n", what, of.c_str());
  }
};

}  // namespace render
