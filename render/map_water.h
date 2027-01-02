// [mapwater] A map's own water colours: "water" in its overlay's materials.json. The modern water has one set of depth colours,
// chosen for Seton's turquoise sea; a map whose water is another (a yellow-green swamp, rust, slate) names its own here:
//   "water": {"shallow": [r, g, b], "deep": [r, g, b], "fall": u, "hidden": u, "kept": [r, g, b]}
//   shallow, deep  the water's own colour over the shallows and where it is deep (linear light, 0 to 4)
//   fall           over how much water the first goes over into the second (world units, 0.05 to 1000, as the next two)
//   hidden         how soon it hides the bed: as much water leaves about a third of it to be seen
//   kept           how far red, green and blue come through it: as much water takes two thirds of each
// A key that is missing, or not as expected, has Seton's number (meant to be given all together: with the clear water, clear_water.h,
// Seton's five do not give quite Seton's water). A map without "water" keeps the very shaders it
// had: the block goes into the modern water's text only where a map has one (Water::ModernPipeline), its values in constants.
// [ownlight] Values for the light the map was made with alone (World::timeOfDay under 0), in the same file:
//   "own_light": {"water": {as above}, "ground": [r, g, b]}
//   water   in place of "water" in that light (only where the map has a "water": its shaders are made by it)
//   ground  a factor on the tint of every ground layer in that light (0 to 4; layer_looks.h)
// Not the classic look's water (that one reads the map's own colour table) and not the streams'.
#pragma once

#include <string>

#include "json.h"

namespace render {

struct WaterColours {
  bool given = false;
  float shallow[3] = {0.027f, 0.672f, 0.604f}, deep[3] = {0.001f, 0.019f, 0.058f}, kept[3] = {3, 8, 10};
  float fall = 5, hidden = 7.5f;
  bool operator==(const WaterColours&) const = default;
  // Whether deep water of it (30 units) is about as dark as the far sea seen from above (view.h, BeyondSea: one dark blue on
  // every map) and not red beside it: that sea goes on with it better than the pale haze of the horizon does.
  bool NearSeaBlue() const;
};
WaterColours ReadWaterColours(const JsonValue& json);
// The JSON object ReadWaterColours reads.
std::string WriteWaterColours(const WaterColours& water);

// Puts the colours' constants in the place of the numbers in the modern water's assembled source (after clear_water.h's pieces, which
// `clear`, their bits, names). All of it or nothing: false, with a line on stderr and the source as it was, when a place is not
// there exactly once.
bool ApplyWaterColours(std::string* source, int clear);

}  // namespace render
