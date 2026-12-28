// The picture's clock while a game's beats come late (game_session.cpp): which moment does the next frame show?
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace moho::ui {

// Moments are in beats, as GameSession::AskedTick: the picture shows the moment less one, so the newest beat stands on
// the screen at newest + 1. The asked moment runs with the time. A game whose beats are in time is never asked for one
// past its newest beat, and this clock is off: the asked moment is shown, unchanged. When the beats are late it is, and
// the world stood at the newest beat and jumped as the next came (stop and go, until 2026-12-27).
// Now it goes on at the pace the beats really come (Chris: "Yes, glide slower"), reaching the newest about when the next
// is expected. The asked moment does not jump when a beat comes, so the glide begins where the picture stands and ends
// where it has caught up with the asked moment, without a step at either end, and it never goes back. Only what the
// picture shows: the simulation and its beats' times know nothing of it.
// While the beats come quicker than kQuick apart (a game or a replay sped up) the world stands at the newest beat as it
// did: twenty steps a second and more look like motion, and a world moved in every frame takes time from the beats
// beside it (2 to 4 % of them late in a long replay, measured 2026-12-28).
struct Glide {
  static constexpr double kQuick = 0.05, kSlow = 0.06;  // (seconds from beat to beat: it stops moving, it moves again)
  bool on = false;                // (late: `shown` is the picture's moment)
  double shown = 0;
  double pace = 0;                // beats a second, set anew at each beat's arrival
  uint32_t newest = 0;            // the newest beat seen
  double clock = 0, arrived = 0;  // the frames' time, and when that beat was first seen (0: not yet)
  bool stands = true;             // (at the newest beat: the beats come quickly)
  bool there = true;              // (standing: it has reached the newest beat)
  double every = 0, spread = 0;   // the time from one beat to the next lately, and how far it strays (seconds)
  int times = 0, quick = 0, slow = 0;  // (the times taken into `every`; those in a row far under it, and far over it)

  // A frame `seconds` after the last: the newest beat there is, and the moment asked for.
  void Move(uint32_t newestNow, double asked, double seconds) {
    clock += seconds;
    const double limit = static_cast<double>(newestNow) + 1.0;
    // (The most that one frame may move on: what the world standing at the newest beat would, a beat or all that came, and
    // a tenth of a beat and of what it was behind before them, or it would never be there with a beat in every frame.)
    const double came = newestNow > newest ? static_cast<double>(newestNow - newest) : 0.0;
    const double most = std::max(1.0, came) + 0.1 + 0.1 * std::max(0.0, limit - shown - std::max(1.0, came));
    if (newestNow < newest || newestNow > newest + 5) {  // (another game, a jump, the load's beats: begun afresh)
      *this = Glide{};
      newest = newestNow;
    } else if (newestNow != newest) {
      if (arrived > 0) Came(std::min(2.0, (clock - arrived) / static_cast<double>(newestNow - newest)));  // (longer: a pause or a hold)
      newest = newestNow, arrived = clock;  // (the first arrival tells no time between two)
      if (const bool now = every < (stands ? kSlow : kQuick); now != stands) stands = now, there = !on;
      // (what is left to the newest beat, over the time to the next one's arrival; a little long, by how far the arrivals
      // stray, as a world that stands shows more than a tenth of a beat's lag)
      pace = every > 0 ? std::min(limit - shown, kNear) / std::min(every + spread, every * 1.5) : 10.0;
    }
    if (!on) {
      if (asked <= limit + 1e-6) return;
      on = true, there = true, shown = limit, pace = 0;  // (where the picture stands now, until the next beat is in)
      return;
    }
    // Further behind than usual (beats that were owed came one after the other) it runs the faster, back in some 0.3 s.
    const double run = (stands ? 1.5 / std::max(every, 0.001) + 5.0 : pace) + std::max(0.0, limit - shown - kNear) * 10.0;
    double next = std::min(limit, shown + std::min(run * seconds, most));
    if (stands && there) next = std::max(shown, limit);
    there = next >= limit;
    if (asked > next) shown = next;
    else if (asked >= shown) on = false;
    // (else a pause or a held replay put the beats' clock back: the world stands where it is until that has caught up)
  }

 private:
  static constexpr double kNear = 1.5;  // (beats behind the newest: the usual, with beats that come unevenly)

  // A beat came `each` seconds after the one before. One far off the average is only averaged in (a quick one among slow
  // ones, a pause); three quick ones or two slow ones in a row are a new pace, and so is one after a first that was a pause.
  void Came(double each) {
    quick = each < 0.4 * every ? quick + 1 : 0;
    slow = each > 2.5 * every ? slow + 1 : 0;
    if (++times == 1 || quick >= 3 || slow >= 2 || (quick && times == 2)) {
      every = each, spread = 0, quick = slow = 0;
      return;
    }
    each = std::min(each, every * 3.0);
    spread += 0.2 * (std::fabs(each - every) - spread), every += 0.2 * (each - every);
  }
};

}  // namespace moho::ui
