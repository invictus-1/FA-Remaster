// The menu film's clock (ui/draw/film_clock.h) with made-up frames: how many pictures are shown and passed over.
//   zig c++ -std=c++20 -I ui ui/tests/film_clock_test.cpp -o film_clock_test && ./film_clock_test
#include <cmath>
#include <cstdio>
#include <random>

#include "draw/film_clock.h"

static int failed = 0;
static void Check(bool ok, const char* what, double value) {
  std::printf("%s %s (%.3f)\n", ok ? "ok    " : "FAILED", what, value);
  if (!ok) ++failed;
}

struct Counts {
  int shown = 0, passed = 0, none = 0;
  double speed = 0;  // (the film's time over the screen's)
};

// A film of 60 pictures a second on a screen of `hz`, each frame's time wavering by `waver` ms (normal), for `frames` frames; the
// choice of the picture as FilmPlayer::Advance makes it (pictures always ready). `capped`: no more than 60 frames a second, each at
// the screen's next refresh: harder than the menu under the film, whose frames begin on a steady beat of 60.
static Counts Play(double hz, double waver, bool follow, int frames = 20000, int hitchEvery = 0, bool capped = false) {
  const long long step = 166667;
  std::mt19937 rng(7);
  std::normal_distribution<double> noise(0, waver);
  moho::ui::FilmClock clock;
  Counts c;
  long long picture = 0, total = 0;
  double late = 0;
  for (int i = 0; i < frames; ++i) {
    // (a frame that ends late is followed by one that much shorter: the screen's own beat stays)
    const double l = noise(rng);
    const auto refresh = [&](int n) { return std::ceil(n * hz / 60 - 1e-6) * 1000 / hz; };
    double ms = (capped ? refresh(i + 1) - refresh(i) : 1000 / hz) + l - late;
    late = l;
    if (hitchEvery && i % hitchEvery == 0) ms += 50;
    const long long dt = static_cast<long long>(ms * 1e4);
    total += dt;
    clock.now += dt;
    int due = 0;
    while ((picture + 1) * step <= clock.now) ++picture, ++due;
    if (due) ++c.shown, c.passed += due - 1;
    else ++c.none;
    if (follow) clock.Follow(picture * step, step, dt);
  }
  c.speed = static_cast<double>(picture * step) / total;
  return c;
}

int main() {
  const Counts was = Play(60, 1.5, false), now = Play(60, 1.5, true);
  Check(was.passed > 0, "60 Hz, wavering by 1.5 ms, the plain clock: pictures passed over", was.passed);
  // (a few in the first second, before the clock has come to the middle)
  Check(now.passed <= 10 && now.none <= 10, "with Follow: next to none", now.passed);
  // (the plain clock at its worst: it starts, and on an exact 60 Hz stays, right where a picture falls due)
  Check(was.passed > 20 * (now.passed + 1), "far fewer than before", was.passed);
  const Counts ntsc = Play(59.94, 1.5, true);
  Check(ntsc.passed <= 10, "59.94 Hz: next to none passed over", ntsc.passed);
  Check(ntsc.speed > 0.998 && ntsc.speed < 1.0005, "the film a thousandth slower, with the screen", ntsc.speed);
  const Counts rough = Play(60, 4, true), roughWas = Play(60, 4, false);
  Check(rough.passed < roughWas.passed / 2, "wavering by 4 ms: less than half as many", rough.passed);
  const Counts hitch = Play(60, 1.5, true, 20000, 600);
  Check(hitch.passed <= 34 * 4, "a hitch of 50 ms every ten seconds: only its own pictures", hitch.passed);
  Check(hitch.speed > 0.995 && hitch.speed < 1.005, "the film's speed stays", hitch.speed);
  for (double hz : {75.0, 120.0, 144.0, 240.0}) {
    const Counts plain = Play(hz, 1, false, 20000, 0, true), with = Play(hz, 1, true, 20000, 0, true);
    char what[80];
    std::snprintf(what, sizeof(what), "%.0f Hz, 60 frames a second: a quarter of %d at the most", hz, plain.passed);
    Check(with.passed < plain.passed / 4 && with.speed > 0.99 && with.speed < 1.01, what, with.passed);
  }
  for (double hz : {30.0, 50.0, 75.0, 120.0, 144.0, 240.0}) {
    const Counts plain = Play(hz, 1, false), with = Play(hz, 1, true);
    char what[80];
    std::snprintf(what, sizeof(what), "%.0f frames a second: exactly as before", hz);
    Check(plain.shown == with.shown && plain.passed == with.passed && plain.speed == with.speed, what, with.speed);
  }
  std::printf("%d failed\n", failed);
  return failed ? 1 : 0;
}
