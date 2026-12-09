// [smalllights] part_light: rows of windows and small lights on a unit (unit_lights.cpp).
#include <algorithm>

#include "../world.h"
#include "map_commands.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;

bool MapCommands::DoLight(const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  auto yes = [&v](const char* what, bool fallback) { return v[what].kind == JsonValue::Bool ? v[what].boolean : fallback; };
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  if (v["second"].kind == JsonValue::Number) lightsAt_ = v["second"].number;
  const bool again = yes("again", false), last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit, placed = !v["pixels"].items.empty() || !v["places"].items.empty();
  if (!id && !placed && v["second"].kind == JsonValue::Number) return *json = "{\"second\":" + std::to_string(lightsAt_) + "}", true;
  UnitParts parts = again && last && !id ? *undo_.back().unitPartsBefore : *PartsOf(unit);
  const auto was = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
  if (id && (was == parts.parts.end() || was->light.height < 0)) return *why = "part " + std::to_string(id) + " is no row of lights; part_list gives them", false;
  // (what part_add and part_set have under the same names means something else there)
  JsonValue values;
  values.kind = JsonValue::Object;
  for (const auto& m : v.members)
    for (const char* n : {"kit", "style", "size", "turn", "lift", "tone", "glow", "strength", "mirror", "bone"})
      if (m.first == n) values.members.push_back(m);
  const std::string preset = v["preset"].StringOr("");
  UnitPart p;
  if (!id) {
    const Kit* kit = KitOf(v["kit"].StringOr(FactionOf(unit)));
    std::string piece = preset;
    for (size_t i = 0; kit && piece.empty() && v["style"].StringOr("").empty() && i < kit->pieces.size(); ++i)
      if (kit->pieces[i].kind == "light") piece = kit->pieces[i].name;
    if (!piece.empty()) {
      JsonValue name;
      name.kind = JsonValue::String, name.text = piece, values.members.emplace_back("piece", name);
    } else if (v["style"].StringOr("").empty()) return *why = "that kit has no lights", false;
    bool wire = false;
    if (!NewPart(values, unit, &p, &wire, why)) return false;
    if (p.light.height < 0) return *why = "\"" + p.piece + "\" is no row of lights; part_kits gives those, of kind light", false;
  } else {
    p = *was;
    if (!preset.empty()) {
      const Kit* kit = KitOf(p.kit);
      const KitPiece* piece = kit ? kit->Piece(preset) : nullptr;
      if (!piece || piece->kind != "light") return *why = "the kit " + p.kit + " has no lights \"" + preset + "\"; part_kits gives them", false;
      p.piece = piece->name, p.light = piece->light;
    }
    if (!EditPart(values, unit, &p, why)) return false;
  }
  if (!ReadLight(v, &p.light, why)) return false;
  if (placed && !PartPlaces(v, unit, false, &p.points, why)) return false;
  if (!id && !placed) return *why = "pixels or places say where: one place, or a line", false;
  if (id) *was = p;
  else {
    if (parts.parts.size() >= 500) return *why = "a unit has 500 parts at most", false;
    p.id = parts.next++, parts.parts.push_back(p);
  }
  if (!ChangeParts(unit, std::move(parts), again, why)) return false;
  return *json = PartJson(unit, p, false), true;
}

}  // namespace maptool
