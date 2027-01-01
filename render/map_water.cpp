// [mapwater] (map_water.h)
#include "map_water.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "log_print.h"  // [logsink]

namespace render {

namespace {

struct Edit {
  const char* anchor;
  const char* with;
};

// (the modern water reads none of these four of the map's numbers: Water::DrawWith gives the colours in their places)
constexpr char kNames[] = R"hlsl(// [mapwater] the map's own colours
#define OWN_SHALLOW lerpAndFresnel.rgb
#define OWN_FALL lerpAndFresnel.w
#define OWN_DEEP reflection.rgb
#define OWN_HIDDEN reflection.w
#define OWN_KEPT waterSunColor.rgb
)hlsl";

bool Number(const JsonValue& v, double low, double high, float* to) {
  if (v.kind != JsonValue::Number || !(v.number >= low && v.number <= high)) return false;
  *to = static_cast<float>(v.number);
  return true;
}

bool Three(const JsonValue& v, double low, double high, float (&to)[3]) {
  float read[3];
  if (v.kind != JsonValue::Array || v.items.size() != 3) return false;
  for (size_t k = 0; k < 3; ++k)
    if (!Number(v.items[k], low, high, &read[k])) return false;
  for (size_t k = 0; k < 3; ++k) to[k] = read[k];
  return true;
}

std::string Text(float v) {
  char text[32];
  snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
  return text;
}

std::string Text(const float (&v)[3]) { return "[" + Text(v[0]) + ", " + Text(v[1]) + ", " + Text(v[2]) + "]"; }

}  // namespace

bool WaterColours::NearSeaBlue() const {
  const float far = 1 - std::exp(-30 / std::max(fall, 0.05f));
  float c[3];
  for (int k = 0; k < 3; ++k) c[k] = shallow[k] + (deep[k] - shallow[k]) * far;
  return c[0] * 0.3f + c[1] * 0.6f + c[2] * 0.1f < 0.05f && c[0] <= 1.6f * std::max(c[1], c[2]);
}

WaterColours ReadWaterColours(const JsonValue& json) {
  WaterColours w;
  // (each read by itself: | , not ||)
  for (const bool read : {Three(json["shallow"], 0, 4, w.shallow), Three(json["deep"], 0, 4, w.deep), Three(json["kept"], 0.05, 1000, w.kept),
                          Number(json["fall"], 0.05, 1000, &w.fall), Number(json["hidden"], 0.05, 1000, &w.hidden)})
    w.given = w.given || read;
  return w;
}

std::string WriteWaterColours(const WaterColours& w) {
  return "{\"shallow\": " + Text(w.shallow) + ", \"deep\": " + Text(w.deep) + ", \"fall\": " + Text(w.fall) + ", \"hidden\": " + Text(w.hidden) +
         ", \"kept\": " + Text(w.kept) + "}";
}

bool ApplyWaterColours(std::string* source, int clear) {
  std::string s = *source;
  auto put = [&](const Edit& e, bool before = false) {
    const std::string anchor = e.anchor;
    const size_t at = s.find(anchor);
    if (at == std::string::npos || s.find(anchor, at + 1) != std::string::npos) {
      fprintf(stderr, "render: the map's own water colours: the shader's source is not as expected (at \"%.60s\"): left as it is\n", e.anchor);
      return false;
    }
    s.replace(at, before ? 0 : anchor.size(), e.with);
    return true;
  };
  if (!put({"cbuffer WaterConstants : register(b1) {", kNames}, true)) return false;
  std::vector<Edit> edits;
  if (clear & 1) {
    // (clear_water.cpp's: its two ways of the light kept, their mean the length of water; what it lays over the bed by the three plain
    // formulas the colours are fitted to. Its own divides by what is not hidden, for a pair of numbers that go together: a murky
    // map's would leave the bed bare, and under snow, which changes each by itself, brighter than it is)
    edits.push_back({"  float3 lost = kTake * (wayDown + wayUp) * waterOver;\n  float3 kept = exp(-lost);",
                     "  float way = 0.5 * (wayDown + wayUp) * waterOver;\n  float3 kept = exp(-way / OWN_KEPT);"});
    edits.push_back({"  float3 scattered = lerp(float3(0.020, 0.560, 0.560), float3(0.001, 0.019, 0.058), 1 - exp(-waterOver / 3.0)) * (1 - exp(-waterOver / 5.5));\n"
                     "  float hidden = 1 - exp(-waterOver / 5.0);\n  kept /= max(1 - hidden, 1e-4);\n  float3 own = scattered / max(hidden, 1e-4);",
                     "  float hidden = 1 - exp(-way / OWN_HIDDEN);\n  float3 own = lerp(OWN_SHALLOW, OWN_DEEP, 1 - exp(-way / OWN_FALL));"});
  } else {
    edits.push_back({"exp(-through * float3(1 / 3.0, 1 / 8.0, 1 / 10.0))", "exp(-through / OWN_KEPT)"});
    edits.push_back({"1 - exp(-through / 7.5)", "1 - exp(-through / OWN_HIDDEN)"});
    edits.push_back({"lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), saturate(1 - exp(-through / 5.0)))",
                     "lerp(OWN_SHALLOW, OWN_DEEP, saturate(1 - exp(-through / OWN_FALL)))"});
  }
  // (snow: as far toward the winter's grey-green as leaves the map its colour)
  edits.push_back({"  WinterColours(through, under, kept, hidden, own);",
                   "  float3 keptHere = kept, ownHere = own;\n  float hiddenHere = hidden;\n  WinterColours(through, under, kept, hidden, own);\n"
                   "  kept = lerp(keptHere, kept, 0.55), hidden = lerp(hiddenHere, hidden, 0.55), own = lerp(ownHere, own, 0.55);"});
  // a riding hull's strip; the light through a crest and the milky water under foam, both made of the shallows' colour
  edits.push_back({"lerp(float3(0.027, 0.672, 0.604), float3(0.001, 0.019, 0.058), 0.97)", "lerp(OWN_SHALLOW, OWN_DEEP, 0.97)"});
  edits.push_back({"float3(0.012, 0.30, 0.30)", "OWN_SHALLOW * 0.45"});
  edits.push_back({"float3(0.07, 0.42, 0.40)", "(OWN_SHALLOW * 0.6 + 0.03)"});
  edits.push_back({"color += float3(0.027, 0.672, 0.604) *", "color += OWN_SHALLOW *"});
  for (const Edit& e : edits)
    if (!put(e)) return false;
  *source = s;
  return true;
}

}  // namespace render
