// The values of a tread, a wheel or a row of lights: read from JSON and written as it.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../json.h"

namespace maptool {

std::string Quoted(const std::string& text);  // (map_commands.h)

template <class T>
struct ShapeValue {
  const char* name;
  float T::*value;
  float low, high;
};
template <class T>
struct ShapeWord {
  const char* name;
  std::string T::*value;
};

template <class T>
void ReadShape(const render::JsonValue& v, const std::vector<ShapeValue<T>>& values, const std::vector<ShapeWord<T>>& words, T* s) {
  for (const auto& w : words) s->*w.value = v[w.name].kind == render::JsonValue::Null ? s->*w.value : v[w.name].StringOr("");
  for (const auto& t : values) s->*t.value = std::clamp(static_cast<float>(v[t.name].NumberOr(s->*t.value)), t.low, t.high);
}
template <class T>
std::string ShapeJson(const T& s, const std::vector<ShapeValue<T>>& values, const std::vector<ShapeWord<T>>& words) {
  std::string out = "{";
  for (const auto& w : words) out += (out.size() > 1 ? "," : "") + Quoted(w.name) + ":" + Quoted(s.*w.value);
  for (const auto& t : values) {
    char text[32];
    std::snprintf(text, sizeof text, "%.5g", static_cast<double>(s.*t.value));
    out += "," + Quoted(t.name) + ":" + text;
  }
  return out + "}";
}

}  // namespace maptool
