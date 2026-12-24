#pragma once
// The menu film's clock where frames come about as quick as the film's pictures: 60 a second, on a 60 Hz screen and, as the menu
// draws no more than 60 frames a second under the film (GameSession::MenuFramePeriod), on quicker ones too. The clock takes each
// frame's own time, and those times waver by a millisecond or two; with the clock close to the moment a picture falls due, one
// frame then has no new picture and the next has two, and one of them is never seen (measured 2026-12-23: 20 to 70 of 300 in
// five seconds, as uneven steps in a slow flight). Follow draws the clock toward the middle between two pictures, by an
// eighth of the way a frame, so a wavering frame still falls on its own picture. At most a sixteenth of a picture a frame, and
// only while the frames' mean time is within a twentieth of the film's step; any other pace keeps the plain clock.
#include <algorithm>

namespace moho::ui {

struct FilmClock {
  long long now = 0;   // (100 ns, like the pictures' times)
  double frame = 0;    // (the frames' mean time; 0: none yet)

  // Once a frame, after its picture was chosen: `shown` the time of the picture on the screen, `step` one picture's length.
  void Follow(long long shown, long long step, long long dt) {
    if (dt <= 0 || step <= 0) return;
    // (one long frame, a hitch, counts as two at the most, so that it does not end the following for a second)
    const double t = static_cast<double>(std::min(dt, 2 * step));
    frame = frame > 0 ? frame + (t - frame) / 32 : t;
    if (frame < 0.95 * step || frame > 1.05 * step) return;
    now += std::clamp((shown + step / 2 - now) / 8, -step / 16, step / 16);
  }
};

}  // namespace moho::ui
