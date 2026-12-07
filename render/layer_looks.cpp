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
                         {"repeat", &LayerLook::repeat, 0, 4096},       {"relief", &LayerLook::relief, 0, 4},     {"roughness", &LayerLook::roughness, -1, 1},
                         // [texedit]
                         {"hue", &LayerLook::hue, -180, 180},           {"reach", &LayerLook::reach, 0, 1},       {"to_strength", &LayerLook::toStrength, 0, 1},
                         {"to_brightness", &LayerLook::toBrightness, 0, 4}, {"share", &LayerLook::share, 0, 1},   {"patches", &LayerLook::patches, 4, 64},
                         {"mix_repeat", &LayerLook::mixRepeat, 1, 8}};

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

std::string Colour(const float c[3]) { return "[" + Number(c[0]) + ", " + Number(c[1]) + ", " + Number(c[2]) + "]"; }

void ReadColour(const JsonValue& v, float out[3]) {
  if (v.items.size() == 3)
    for (size_t k = 0; k < 3; ++k) out[k] = Within(v.items[k], 0, 1, 1);
}

}  // namespace

std::string WriteLayerLook(const LayerLook& l) {
  const LayerLook plain;
  std::string in;
  auto add = [&in](const std::string& text) { in += (in.empty() ? "" : ", ") + text; };
  if (!l.material.empty()) add("\"material\": \"" + Name(l.material) + "\"");
  if (l.tint[0] != 1 || l.tint[1] != 1 || l.tint[2] != 1) add("\"tint\": " + Colour(l.tint));
  for (const Field& f : kFields)
    if (l.*f.value != plain.*f.value) add("\"" + std::string(f.name) + "\": " + Number(l.*f.value));
  if (l.pick[0] >= 0) add("\"pick\": " + Colour(l.pick));
  if (l.to[0] >= 0) add("\"to\": " + Colour(l.to));
  if (!l.mix.empty()) add("\"mix\": \"" + Name(l.mix) + "\"");
  if (!l.where.empty()) add("\"where\": \"" + Name(l.where) + "\"");
  return "{" + in + "}";
}

LayerLook ReadLayerLook(const JsonValue& v) {
  LayerLook l;
  l.material = Name(v["material"].StringOr(""));
  if (v["tint"].items.size() == 3)
    for (size_t k = 0; k < 3; ++k) l.tint[k] = Within(v["tint"].items[k], 0, 4, 1);
  for (const Field& f : kFields) l.*f.value = Within(v[f.name], f.low, f.high, l.*f.value);
  ReadColour(v["pick"], l.pick);
  ReadColour(v["to"], l.to);
  l.mix = Name(v["mix"].StringOr(""));
  if (const std::string where = v["where"].StringOr(""); where == "hollows" || where == "tops") l.where = where;
  return l;
}

std::string WriteLayerLooks(const LayerLooks& looks, const std::string& more) {
  std::string out = "{\n  \"version\": 1" + more;
  if (!looks.blend.empty()) out += ",\n  \"blend\": \"" + Name(looks.blend) + "\"";
  out += ",\n  \"layers\": {";
  bool first = true;
  const LayerLook plain;
  for (size_t i = 0; i < looks.layers.size(); ++i) {
    const LayerLook& l = looks.layers[i];
    if (l == plain) continue;
    out += std::string(first ? "" : ",") + "\n    \"" + std::to_string(i) + "\": " + WriteLayerLook(l);
    first = false;
  }
  return out + (first ? "}\n}\n" : "\n  }\n}\n");
}

LayerLooks ReadLayerLooks(const JsonValue& json) {
  LayerLooks looks;
  const std::string blend = json["blend"].StringOr("");
  if (blend == "soft" || blend == "height") looks.blend = blend;
  for (size_t i = 0; i < looks.layers.size(); ++i) looks.layers[i] = ReadLayerLook(json["layers"][std::to_string(i)]);
  return looks;
}

}  // namespace render
