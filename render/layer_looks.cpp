// (layer_looks.h)
#include "layer_looks.h"

#include <cstdio>

namespace render {

namespace {

struct Field {
  const char* name;
  float LayerLook::*value;
  float low, high;
};
const Field kFields[] = {{"brightness", &LayerLook::brightness, 0, 4},  {"contrast", &LayerLook::contrast, 0, 4}, {"saturation", &LayerLook::saturation, 0, 4},
                         {"repeat", &LayerLook::repeat, 0, 4096},       {"relief", &LayerLook::relief, 0, 4},     {"roughness", &LayerLook::roughness, -1, 1}};

std::string Number(float v) {
  char text[32];
  snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
  return text;
}

float Within(const JsonValue& v, float low, float high, float fallback) {
  return v.kind == JsonValue::Number && v.number >= low && v.number <= high ? static_cast<float>(v.number) : fallback;
}

// (a material's name becomes part of a path: letters, digits and _ only)
std::string Name(const std::string& s) { return s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos ? s : std::string(); }

}  // namespace

std::string WriteLayerLooks(const LayerLooks& looks, const std::string& more) {
  std::string out = "{\n  \"version\": 1" + more;
  if (!looks.blend.empty()) out += ",\n  \"blend\": \"" + Name(looks.blend) + "\"";
  out += ",\n  \"layers\": {";
  bool first = true;
  const LayerLook plain;
  for (size_t i = 0; i < looks.layers.size(); ++i) {
    const LayerLook& l = looks.layers[i];
    if (l == plain) continue;
    std::string in;
    auto add = [&in](const std::string& text) { in += (in.empty() ? "" : ", ") + text; };
    if (!l.material.empty()) add("\"material\": \"" + Name(l.material) + "\"");
    if (l.tint[0] != 1 || l.tint[1] != 1 || l.tint[2] != 1) add("\"tint\": [" + Number(l.tint[0]) + ", " + Number(l.tint[1]) + ", " + Number(l.tint[2]) + "]");
    for (const Field& f : kFields)
      if (l.*f.value != plain.*f.value) add("\"" + std::string(f.name) + "\": " + Number(l.*f.value));
    out += std::string(first ? "" : ",") + "\n    \"" + std::to_string(i) + "\": {" + in + "}";
    first = false;
  }
  return out + (first ? "}\n}\n" : "\n  }\n}\n");
}

LayerLooks ReadLayerLooks(const JsonValue& json) {
  LayerLooks looks;
  const std::string blend = json["blend"].StringOr("");
  if (blend == "soft" || blend == "height") looks.blend = blend;
  for (size_t i = 0; i < looks.layers.size(); ++i) {
    const JsonValue& v = json["layers"][std::to_string(i)];
    LayerLook& l = looks.layers[i];
    l.material = Name(v["material"].StringOr(""));
    if (v["tint"].items.size() == 3)
      for (size_t k = 0; k < 3; ++k) l.tint[k] = Within(v["tint"].items[k], 0, 4, 1);
    for (const Field& f : kFields) l.*f.value = Within(v[f.name], f.low, f.high, l.*f.value);
  }
  return looks;
}

}  // namespace render
