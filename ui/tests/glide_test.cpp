// The picture's clock while the beats come late (app/glide.h): a game played by numbers, its beats begun as
// GameSession::RunDueBeats begins them, each taking the time the case gives it.
//   zig c++ -std=c++20 -I ui ui/tests/glide_test.cpp
#include "app/glide.h"

#include <cstdio>
#include <functional>

using moho::ui::Glide;

static int failed = 0;
static void Check(bool ok, const char* what, double got) {
  std::printf("%s %s (%.3f)\n", ok ? "ok  " : "FAIL", what, got);
  if (!ok) ++failed;
}

struct Seen {
  double back = 0, most = 0;  // the furthest back, and the furthest on, that the picture went in one frame (beats)
  int stood = 0, frames = 0, glided = 0, past = 0, unlike = 0;
  double lag = 0;             // how far behind the newest beat it was, on average
  double end = 0;
};

// `took(beat)`: seconds that beat takes; frames of `frame` seconds; counted from `from` seconds on, to `to`.
static Seen Play(const std::function<double(uint32_t)>& took, double frame, double from, double to) {
  Glide g;
  Seen s;
  uint32_t tick = 0;
  double due = 0, lead = 0, left = -1, last = -1;  // (left: of the running beat; < 0: none runs)
  for (double t = 0; t < to; t += frame) {
    if (left >= 0) left -= frame;
    if (left >= 0) {
      due = std::min(1.0, due + frame);
    } else {
      if (tick || last >= 0) lead = std::min(0.1, took(tick) * 1.3 + frame);
      due = std::min(1.0, due + frame);
    }
    // (tick: the newest beat there is; a running one is beatFrom_ = tick)
    static bool ran = false;
    if (t == 0) ran = false;
    if (left < 0 && ran) ++tick, ran = false;
    if (left < 0 && due >= 0.1 - lead) due -= 0.1, left = took(tick + 1), ran = true;
    const double asked = static_cast<double>(tick) + (ran ? 1.0 : 0.0) + due / 0.1;
    g.Move(tick, asked, frame);
    const double moment = g.on ? g.shown : asked;
    if (t >= from) {
      const double step = moment - last;
      ++s.frames;
      s.back = std::min(s.back, step), s.most = std::max(s.most, step);
      s.stood += step < 1e-9, s.glided += g.on;
      s.past += moment > static_cast<double>(tick) + 1.0 + 1e-6;
      s.unlike += moment != asked;
      s.lag += static_cast<double>(tick) + 1.0 - moment;
    }
    last = moment;
  }
  s.lag /= std::max(1, s.frames);
  s.end = last;
  return s;
}

int main() {
  const double frame = 1.0 / 120;
  {  // in time: the asked moment, untouched
    const Seen s = Play([](uint32_t) { return 0.04; }, frame, 2, 30);
    Check(s.glided == 0 && s.unlike == 0, "beats in time: never a glide", s.glided);
    Check(s.stood == 0, "beats in time: never standing", s.stood);
  }
  {  // each beat 180 ms: the world moves in every frame, evenly
    const Seen s = Play([](uint32_t) { return 0.18; }, frame, 3, 60);
    Check(s.glided == s.frames, "late beats: gliding", s.glided);
    Check(s.stood * 20 < s.frames, "late beats: standing in under 5 % of the frames", 100.0 * s.stood / s.frames);
    Check(s.past == 0, "late beats: never past the newest beat", s.past);
    Check(s.back >= 0, "late beats: never back", s.back);
    Check(s.most < 1.6 * frame / 0.18, "late beats: no frame much faster than the beats' pace", s.most / (frame / 0.18));
    Check(s.lag < 1.2, "late beats: about one beat behind the newest", s.lag);
  }
  {  // uneven: 120 to 240 ms
    const Seen s = Play([](uint32_t n) { return 0.12 + 0.12 * ((n * 7919u) % 10) / 9.0; }, frame, 3, 60);
    Check(s.stood * 6 < s.frames, "uneven beats: standing in under a sixth of the frames", 100.0 * s.stood / s.frames);
    Check(s.back >= 0, "uneven beats: never back", s.back);
    Check(s.lag < 1.6, "uneven beats: at most about a beat and a half behind", s.lag);
  }
  {  // the highest speed: beats much shorter than their tenth of a second are late too when more are asked for
    const Seen s = Play([](uint32_t) { return 0.105; }, 0.009, 5, 60);
    Check(s.back >= 0 && s.stood * 5 < s.frames, "beats a little late: hardly standing, never back", 100.0 * s.stood / s.frames);
  }
  {  // late for 10 s, then in time again: it catches up and is the asked moment again
    const Seen all = Play([](uint32_t n) { return n < 60 ? 0.18 : 0.03; }, frame, 0.5, 60);
    Check(all.back >= 0, "late, then in time: never back", all.back);
    const Seen s = Play([](uint32_t n) { return n < 60 ? 0.18 : 0.03; }, frame, 30, 60);
    Check(s.glided == 0 && s.unlike == 0, "in time again: the glide is over", s.glided);
  }
  {  // late, then paused: the beats' clock is put back, the picture stands and does not go back; then on again
    Glide g;
    uint32_t n = 100;
    double last = 0, back = 0;
    int i = 0;
    for (; i < 400; ++i) {
      if (i % 20 == 0) ++n;
      g.Move(n, n + 9.0, frame);
      if (g.on) last = g.shown;
    }
    for (; i < 800; ++i) {  // (paused: no beat, the asked moment between a beat before and the newest)
      g.Move(n, n + 0.05 * (i % 10), frame);
      if (i == 799) Check(g.on, "paused while late: the picture's moment is held", g.shown);
      back = std::min(back, g.shown - last), last = g.shown;
    }
    double asked = n;
    for (; i < 1200; ++i) {  // (on, in time)
      asked += frame / 0.1;
      n = static_cast<uint32_t>(asked);
      g.Move(n, asked, frame);
      const double moment = g.on ? g.shown : asked;
      back = std::min(back, moment - last), last = moment;
    }
    Check(back >= 0, "paused while late, then on: never back", back);
    Check(!g.on, "on in time after the pause: the glide is over", g.shown);
  }
  {  // a long pause before the second beat is no pace: afterwards, late, the world moves on without a leap
    Glide g;
    g.Move(100, 100.5, frame), g.Move(101, 101.5, frame);  // (the first arrival)
    for (int i = 0; i < 7200; ++i) g.Move(101, 101.5, frame);
    uint32_t n = 101;
    double last = 0, most = 0;
    for (int i = 0; i < 1200; ++i) {  // (each beat 150 ms)
      if (i % 18 == 0) ++n;
      g.Move(n, n + 9.0, frame);
      if (last > 0) most = std::max(most, g.shown - last);
      last = g.shown;
    }
    Check(most < 0.5, "a minute's pause, then late: no leap", most);
  }
  {  // every tenth beat quick among slow ones: no jump to the newest beat, no standing after it
    const Seen s = Play([](uint32_t n) { return n % 10 ? 0.18 : 0.045; }, 1.0 / 60, 3, 120);
    Check(s.most < 0.35, "a quick beat among slow ones: no jump", s.most);
    Check(s.stood * 10 < s.frames, "a quick beat among slow ones: standing in under a tenth of the frames", 100.0 * s.stood / s.frames);
    Check(s.back >= 0, "a quick beat among slow ones: never back", s.back);
  }
  {  // one late beat in a game that keeps up: caught up within a second, nothing left of it
    const auto took = [](uint32_t n) { return n == 200 ? 0.35 : 0.04; };
    const Seen all = Play(took, 1.0 / 60, 3, 60), s = Play(took, 1.0 / 60, 24, 60);
    Check(all.back >= 0 && all.most < 1.0, "one late beat: never back, no leap", all.most);
    Check(s.glided == 0 && s.unlike == 0, "one late beat: soon as if it had not been", s.glided);
  }
  for (const double each : {0.01, 0.02, 0.04})  // one late beat, short or long, in a quick game: the beats owed then come one a frame
    for (const double late : {0.2, 0.35, 0.8})
      for (const double fps : {20.0, 60.0, 144.0}) {
        const Seen s = Play([=](uint32_t n) { return n == 60 ? late : each; }, 1 / fps, 2, 30);
        if (s.most <= 1.5 && s.back >= -1e-9) continue;  // (the asked moment's own rounding)
        std::printf("(%.0f ms, one of %.0f, %.0f a second, back %g) ", each * 1000, late * 1000, fps, s.back);
        Check(false, "the beats owed: hardly more than a beat a frame, never back", s.most);
      }
  Check(true, "one late beat in a quick game: 27 cases seen", 27);
  {  // five quick beats among slow ones, and slow ones again: soon their pace
    const Seen s = Play([](uint32_t n) { return n % 40 > 4 ? 0.18 : 0.045; }, 1.0 / 60, 3, 120);
    Check(s.most <= 1.0 + 1e-6 && s.back >= 0, "five quick beats among slow ones: no leap", s.most);
    Check(s.stood * 25 < s.frames, "five quick beats among slow ones: standing in under 4 % of the frames", 100.0 * s.stood / s.frames);
  }
  {  // from slow beats to quick ones: the world runs to the newest beat and does not jump there
    Glide g;
    uint32_t n = 100;
    double last = 0, most = 0, back = 0;
    for (int i = 0; i < 600; ++i) {
      if (i < 300 ? i % 20 == 0 : i % 4 == 0) ++n;  // (166 ms, then 33 ms)
      g.Move(n, n + 9.0, frame);
      if (i > 60) most = std::max(most, g.shown - last), back = std::min(back, g.shown - last);
      last = g.shown;
    }
    Check(back >= 0 && most <= 1.0 + 1e-9, "slow beats, then quick ones: no step of more than a beat", most);
    Check(g.shown == n + 1.0, "slow beats, then quick ones: at the newest beat", g.shown);
  }
  for (const uint32_t each : {1u, 2u, 5u}) {  // sped up so far that beats come in every frame: soon at the newest one, and there it stays
    Glide g;
    uint32_t n = 100;
    int i = 0, last = 0;
    for (; i < 300; ++i) n += i % 20 == 0, g.Move(n, n + 9.0, frame);  // (166 ms)
    for (i = 1; i <= 300; ++i) {
      n += each, g.Move(n, n + 9.0, frame);
      if (g.shown != n + 1.0) last = i;
    }
    Check(last <= 30, "beats in every frame after slow ones: frames until it is at the newest", last);
  }
  {  // a game sped up, a beat each 33 ms and more asked for: the world stands at the newest beat, nothing drawn between
    Glide g;
    uint32_t n = 100;
    int off = 0, moved = 0, turns = 0;
    double last = 0;
    bool stood = true;
    auto run = [&](int frames, int each) {
      off = moved = turns = 0;
      for (int i = 0; i < frames; ++i) {
        const bool came = i % each == 0;
        if (came) ++n;
        g.Move(n, n + 9.0, frame);
        off += g.on && g.shown != n + 1.0, moved += !came && g.shown != last;
        turns += g.stands != stood, stood = g.stands, last = g.shown;
      }
    };
    run(1200, 4);
    Check(g.on && off == 0 && moved == 0, "quick beats, more asked for: at the newest beat, still between two", off);
    run(1200, 12);  // (100 ms each)
    Check(moved > 900 && turns == 1, "the beats grow long: gliding, begun once", moved);
    run(1200, 4);
    Check(turns == 1 && !(g.shown < n + 1.0), "quick again: at the newest beat, ended once", turns);
    int flips = 0;
    for (int i = 0; i < 100; ++i) run(7 + i % 2 * 6, 7 - i % 2), flips += turns;  // (50 to 58 ms, by turns)
    Check(flips <= 1, "beats about the limit: no turning on and off", flips);
  }
  {  // another game: begun afresh
    Glide g;
    for (int i = 0; i < 50; ++i) g.Move(100 + i / 10, 200, frame);
    Check(g.on, "asked far ahead: gliding", g.shown);
    g.Move(0, 0.5, frame);
    Check(!g.on, "a new game: not gliding", g.shown);
  }
  std::printf("%d failed\n", failed);
  return failed != 0;
}
