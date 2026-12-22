// What the processor's and the card's version of a step share: the words of the settings, the beds' hardness as a table,
// and the end of the moving water.
#pragma once
#include "land.h"

namespace terrain {

struct WaterSettings {  // "moving_water"
  int steps;
  float dt, rain, dry, carry, takeRock, takeSoil, lay, thin, deepest;
  float flat, least, gather, level;
  bool noPits;
  WaterSettings(const Json& w, const Area& a)
      : steps(int(w.Num("steps", 400))), dt(float(w.Num("step", 0.03) * std::sqrt(a.cell))),
        rain(float(w.Num("rain", 0.012))), dry(float(w.Num("dry", 0.02))),
        carry(float(w.Num("carry", 0.9))), takeRock(float(w.Num("take_rock", 0.12))), takeSoil(float(w.Num("take_soil", 0.6))), lay(float(w.Num("lay", 0.7))),
        thin(float(w.Num("thin", 0.04))),        // a film of water hardly carves; it has to gather first
        deepest(float(w.Num("deepest", 0.35))),
        // For the look; as they stand here they change nothing:
        flat(float(w.Num("flat", 0.06))),       // what level ground counts as, as a slope: low, and water lays down at a mountain's foot what it brought (fans)
        least(float(w.Num("least", 0))),        // power (slope x water passing x carry) that moves nothing yet: ribs stay sharp, no streaks on gentle ground
        gather(float(w.Num("gather", 1))),      // over 1: much water in one place carves more than the same water spread out (gullies branch)
        level(float(w.Num("level", 0))),        // wet loose ground creeps downhill by itself, square units a second: fans and floors lie smooth
        noPits(w.Flag("no_pits", false)) {}     // a point is never cut deeper than half way to its lowest neighbour in one step
  // Of the height between two points, what goes over in a step; and the water that lets all of it go.
  float Creep(double cell) const { return std::min(0.2f, float(level * dt / (cell * cell))); }
  static constexpr float kWet = 0.02f;
  bool Shaped() const { return least > 0 || gather != 1; }
  // (0.1 square units a second: a small stream, the same with every `gather`)
  float Shape(float can, float passing) const { return std::max(0.0f, can * std::pow(passing * 10, gather - 1) - least); }
};

struct SlideSettings {  // "gravity", "gravity_after"
  int rounds;
  float rest, steepSoft, steepHard, crumble, lost;
  explicit SlideSettings(const Json& g)
      : rounds(int(g.Num("rounds", 60))), rest(float(g.Num("rest", 0.66))), steepSoft(float(g.Num("steep_soft", 0.75))),
        steepHard(float(g.Num("steep_hard", 2.6))), crumble(float(g.Num("crumble", 0.25))), lost(float(g.Num("lost", 0.35))) {}
};

// The beds for the card and the processor alike: how high in the stack height 0 lies at each point, and a value of the
// hardness over the stack (some 1/300 of a unit apart, straight lines between).
struct BedTable {
  Field at;                   // 0 .. total
  std::vector<float> value;   // one more than kSteps: the last is the first again
  static constexpr int kSteps = 16384;  // (written out in the card's programs too)
  float total = 0, scale = 0;
  bool on = false;
  template <class F>
  BedTable(const Beds& b, const Area& a, const F& of) : on(b.on) {
    value.assign(kSteps + 1, of(0.5f));
    if (!on) { total = 1; scale = 0; at = Field(a); return; }
    total = b.total; scale = float(kSteps / double(total));
    for (int i = 0; i <= kSteps; i++) value[i] = of(b.HardAt(b.total * double(i % kSteps) / kSteps));
    at = Field(a);
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) at.at(i, j) = float(b.Stack(a.X(i), a.Z(j), 0));
    });
  }
  float Read(size_t q, float height) const {
    float s = at.v[q] + height;
    s -= total * std::floor(s / total);
    s *= scale;
    const int k = std::clamp(int(s), 0, kSteps - 1);
    return value[k] + (value[k + 1] - value[k]) * (s - float(k));
  }
};

// The water itself: where RunWater begins from (empty: dry land) and how it ends.
struct WaterState { Field depth, carried; };
void RunWater(const Json& settings, uint32_t seed, Land* land, WaterState* state);
// The end of the moving water: what it still carries settles where it is; what the step moved is noted for the maps.
void SettleWater(const Field& start, const Field& carried, Land* land);

}  // namespace terrain
