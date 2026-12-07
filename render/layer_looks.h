// [layerlooks] A map's ground layers drawn with other values than the map's own: colour, repeat, relief, roughness, another of
// our materials. The map tool sets them live (render/maptool) and keeps them in an overlay's materials.json, which holds our
// values only, nothing of the game's files. As made, all of it is "as the map has it".
#pragma once
#include <array>
#include <string>

#include "json.h"

namespace render {

struct LayerLook {
  std::string material;           // one of remap.json's materials in the layer's place; empty: the map's own (taken when a map opens)
  float tint[3] = {1, 1, 1};      // the texture's red, green and blue times this
  float brightness = 1;           // all three times this
  float contrast = 1;             // about the texture's mean colour: 0 one flat colour, 2 twice the difference
  float saturation = 1;           // 0 grey
  float repeat = 0;               // world units one repeat of the texture is wide; 0: as it is
  float relief = 1;               // how strongly its bumps stand out: 0 flat
  float roughness = 0;            // added to its own (0 a mirror, 1 matt): -0.3 shinier, 0.3 duller
  bool operator==(const LayerLook&) const = default;
  bool Coloured() const { return tint[0] != 1 || tint[1] != 1 || tint[2] != 1 || brightness != 1 || contrast != 1 || saturation != 1; }
};

struct LayerLooks {
  std::array<LayerLook, 10> layers;  // (as the map's: 0 the ground under all, 1 to 8 by the masks, 9 the wide tint over all)
  std::string blend;                 // how layers of ours meet: "soft", "height"; empty: as the map's entry says
  bool operator==(const LayerLooks&) const = default;
  bool Materials() const {
    for (const LayerLook& l : layers)
      if (!l.material.empty()) return true;
    return false;
  }
};

// materials.json's text, what differs from "as the map has it" only, and back (what is missing or out of its range: as made).
// `more`: further members of the file, each with its comma ahead.
std::string WriteLayerLooks(const LayerLooks& looks, const std::string& more = "");
LayerLooks ReadLayerLooks(const JsonValue& json);

}  // namespace render
