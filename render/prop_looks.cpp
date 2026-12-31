// (prop_looks.h)
#include "prop_looks.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>

namespace render {

namespace {

bool Has(std::string_view text, std::initializer_list<const char*> any) {
  return std::any_of(any.begin(), any.end(), [&](const char* part) { return text.find(part) != std::string_view::npos; });
}

float Within(const JsonValue& v, float low, float high, float fallback) {
  return v.kind == JsonValue::Number && v.number >= low && v.number <= high ? static_cast<float>(v.number) : fallback;
}

std::string Number(float v) {
  char text[32];
  snprintf(text, sizeof text, "%.4g", static_cast<double>(v));
  return text;
}

}  // namespace

std::string PropKindOf(const std::string& path) {
  if (Has(path, {"wreck"})) return "wreck";
  if (Has(path, {"/takumi_props/"}) && Has(path.substr(path.rfind('/')), {"/tree_"})) return "tree";  // [plantmaker] (a player's own: plant_runs.h)
  if (Has(path, {"bush", "fern", "plant", "grass", "shrub", "flower", "reed", "cactus", "kelp"})) return "bush";
  if (Has(path, {"/trees/", "tree0", "pine", "palm", "/oak"})) return "tree";
  if (Has(path, {"/rocks/", "/takumi_props/"}) || Has(path.substr(path.rfind('/')), {"rock", "stone", "boulder", "iceberg", "crystal"})) return "rock";
  return "other";
}

void PropLook::AlsoShader(float out[4]) const {
  out[0] = out[1] = out[2] = out[3] = 0;
  if (!Changes() || alsoShare <= 0) return;
  PropLook second = *this;
  std::copy(also, also + 3, second.color);
  second.alsoShare = 0;
  second.Shader(out);
  if (out[3] == 0) out[0] = -1;  // (its own colour as it is)
  out[3] = alsoShare;
}

void PropLook::Shader(float out[4]) const {
  out[0] = out[1] = out[2] = out[3] = 0;
  if (!Changes()) return;
  if (color[0] < 0) {
    out[0] = -std::max(brightness, 1e-4f);
  } else {
    // (half by what the eye sees, half by the strongest part: a red as bright to the eye as the green was would glow)
    const float eye = std::max(0.5f * (0.299f * color[0] + 0.587f * color[1] + 0.114f * color[2]) + 0.5f * std::max({color[0], color[1], color[2]}), 0.02f);
    for (int k = 0; k < 3; ++k) out[k] = color[k] / eye * brightness;
  }
  out[3] = (all ? 3.0f : 2.0f) + 0.99f * std::clamp(strength, 0.0f, 1.0f);
}

PropLook PropLooks::Of(std::string_view blueprint) const {
  if (by.empty()) return {};
  size_t end = blueprint.find("_prop.bp");
  if (end == std::string_view::npos) end = blueprint.find("_mesh.bp");  // (a tree of a group once the game has broken the group up)
  if (end == std::string_view::npos || blueprint[0] != '/' || (blueprint.find("/env/") == std::string_view::npos && blueprint.find("/takumi_props/") == std::string_view::npos)) return {};
  const std::string path(blueprint.substr(0, end));
  auto it = by.find(path);
  if (it == by.end()) it = by.find(PropKindOf(path));
  return it == by.end() ? PropLook() : it->second;
}

std::string WritePropLooks(const PropLooks& looks) {
  std::string out;
  for (const auto& [name, l] : looks.by) {
    out += (out.empty() ? "" : ", ") + std::string("\"") + name + "\": {";
    if (l.color[0] >= 0) out += "\"color\": [" + Number(l.color[0]) + ", " + Number(l.color[1]) + ", " + Number(l.color[2]) + "], ";
    out += "\"strength\": " + Number(l.strength) + ", \"brightness\": " + Number(l.brightness) + ", \"part\": \"" + (l.all ? "all" : "green") + "\"";
    if (l.also[0] >= 0) out += ", \"also\": [" + Number(l.also[0]) + ", " + Number(l.also[1]) + ", " + Number(l.also[2]) + "]";
    if (l.alsoShare > 0) out += ", \"also_share\": " + Number(l.alsoShare);
    if (!l.finish.empty()) out += ", \"finish\": \"" + l.finish + "\", \"finish_variant\": " + std::to_string(l.finishVariant);  // [m1finish]
    if (!l.finish.empty() && l.finishTone != 1) out += ", \"finish_tone\": " + Number(l.finishTone);  // [finishtone]
    out += "}";
  }
  return "{" + out + "}";
}

PropLooks ReadPropLooks(const JsonValue& json) {
  PropLooks looks;
  for (const auto& [name, v] : json.members) {
    // (a path, or a kind's name: letters, digits and / _ - . only)
    if (looks.by.size() >= 1000 || name.empty() || name.size() > 200 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_/-. ") != std::string::npos) continue;
    if (name[0] != '/' && name != "tree" && name != "bush" && name != "rock" && name != "grass") continue;
    PropLook l;
    if (v["color"].items.size() == 3)
      for (size_t k = 0; k < 3; ++k) l.color[k] = Within(v["color"].items[k], 0, 1, 1);
    l.strength = Within(v["strength"], 0, 1, 1);
    l.brightness = Within(v["brightness"], 0, 4, 1);
    l.all = v["part"].StringOr("") == "all";
    if (v["also"].items.size() == 3)
      for (size_t k = 0; k < 3; ++k) l.also[k] = Within(v["also"].items[k], 0, 1, 1);
    l.alsoShare = Within(v["also_share"], 0, 1, 0);
    // [m1finish] (kept as written when it is a plain name, so that a save keeps it; what it does: PropFinishes)
    const std::string finish = v["finish"].StringOr("");
    if (!finish.empty() && finish.size() <= 40 && finish.find_first_not_of("abcdefghijklmnopqrstuvwxyz_") == std::string::npos) {
      l.finish = finish;
      l.finishVariant = v["finish_variant"].NumberOr(0) == 1 ? 1 : 0;  // (as PropFinishes reads it: 1, else 0)
      l.finishTone = Within(v["finish_tone"], 0.0499f, 4, 1);               // (as PropFinishes)
    }
    looks.by.emplace(name, l);
  }
  return looks;
}

}  // namespace render
