// The settings worth a slider, for a program that shows them (`terrain words`): JSON, one entry a word. A switch takes true or false.
#include <cstdio>

#include "land.h"

namespace terrain {

struct Word { const char* name; const char* group; bool first; double lowest, highest, usual; bool whole; const char* says; };
static const Word kWords[] = {
    {"seed", "land", true, 1, 999999, 1, true, "Another number, another land on the same plan."},
    {"rivers.top", "land", true, 60, 500, 0, false, "How high the highest summit rises, in world units. 0: as the plan draws it."},
    {"shape.rough", "land", true, 0, 1, 0.35, false, "How much the hills and mountains differ from the drawn plan."},
    {"shape.contrast", "land", false, 0, 1.5, 0, false, "The high rises faster and the low slower than drawn."},
    {"shape.edge.higher", "land", false, 0, 1.5, 0, false, "Mountains grow toward the edge of the map."},
    {"shape.edge.steeper", "land", false, 0, 0.6, 0, false, "Mountains get steeper toward the edge of the map."},
    {"shape.shore", "land", false, 0, 50, 20, false, "How ragged the shore is."},
    {"rivers.alpine", "mountains", true, 0, 1, 0, false, "Sharp ridges and deep valleys (1) or soft ones (0)."},
    {"rivers.steep_soft", "mountains", false, 0.3, 1.5, 0.62, false, "How steep soft rock may stand, rise over run."},
    {"rivers.steep_hard", "mountains", false, 0.8, 3, 1.5, false, "How steep hard rock may stand, rise over run."},
    {"crags.ledges", "mountains", false, 0, 1.5, 0.75, false, "Ledges and steps where hard beds stand out."},
    {"moving_water.on", "water", false, 0, 0, 1, true, "Rain that carves and lays down ground. Off: much faster, smoother slopes."},
    {"moving_water.storms", "water", false, 1, 8, 1, true, "How many times the rain comes back after the slopes have settled."},
    {"streams.from", "water", true, 3000, 80000, 9000, false, "How much land has to drain into a stream before it is one: small numbers, many streams."},
    {"streams.wide", "water", false, 0.005, 0.03, 0.014, false, "How wide rivers grow with the land they drain."},
    {"streams.wander", "water", false, 0, 2, 1, false, "How much rivers wind on level ground."},
    {"streams.bars", "water", false, 0, 2, 1, false, "Gravel on the inside of the rivers' bends."},
    {"coast.beach", "water", false, 0, 30, 9, false, "How wide the beaches are."},
    {"ground.dry", "ground", true, 0, 1, 0.5, false, "How much of the grass is dry."},
    {"ground.snow_from", "ground", true, 0, 400, 0, false, "Snow from this height over the sea on. 0: none."},
    {"ground.bands", "ground", false, 0, 1, 0, false, "The softer beds of the rock in the second rock's colour."},
    {"ground.arms", "ground", false, 0, 1, 0, false, "Traces of old river arms on level ground."},
    {"scenery.woods.cover", "scenery", true, 0, 0.9, 0.42, false, "How much of the ground where trees can live is wood."},
    {"scenery.woods.singles", "scenery", false, 0, 0.15, 0.03, false, "Single trees out in the open."},
    {"streams.bends", "water", false, 0, 80, 30, false, "How far streams swing to and fro on level land."},
    {"scenery.woods.thickets", "scenery", false, 0, 1.5, 0.5, false, "Bushes in groups out in the open. 0: none."},
    {"ground.meadows", "ground", false, 0, 0.8, 0.35, false, "How much green and dry grass change over the meadows."},
    {"coast.cliffs", "water", false, 0, 1, 0, false, "Cliffs with ledges, clefts and stacks where high land meets the open sea."},
    {"ground.patches", "ground", false, 0, 1.5, 0, false, "Dry swathes, dark herbs and stony places on the meadows, in groups. 0: none."},
    {"scenery.woods.by_streams", "scenery", false, 0, 1.5, 0.8, false, "Trees along the streams. 0: none on their account."},
    {"scenery.woods.tree_line", "scenery", false, 20, 200, 62, false, "No trees higher than this over the sea."},
};

int PrintWords() {
  std::puts("{ \"version\": 1, \"words\": [");
  const size_t n = sizeof kWords / sizeof kWords[0];
  for (size_t i = 0; i < n; i++) {
    const Word& w = kWords[i];
    std::printf("  {\"name\": \"%s\", \"group\": \"%s\", \"first\": %s, \"kind\": \"%s\", \"lowest\": %g, \"highest\": %g, \"default\": %g, \"says\": \"%s\"}%s\n", w.name, w.group, w.first ? "true" : "false",
                w.lowest == w.highest ? "switch" : w.whole ? "whole" : "number", w.lowest, w.highest, w.usual, w.says, i + 1 < n ? "," : "");
  }
  std::puts("] }");
  return 0;
}

}  // namespace terrain
