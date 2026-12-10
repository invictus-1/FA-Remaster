// [thrusters] part_thrusters, part_thruster, part_thruster_section: a unit's exhaust bones, and engines put on it (unit_thrusters.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../bp_reader.h"
#include "../world.h"
#include "core/vfs.h"
#include "map_commands.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

namespace {

std::string Number(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string Triple(Vec3 v) { return "[" + Number(v.x) + "," + Number(v.y) + "," + Number(v.z) + "]"; }
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
int BoneOf(const render::Model& model, const std::string& name) {
  const std::string wanted = Lower(name);
  for (size_t i = 0; i < model.bones.size(); ++i)
    if (Lower(model.bones[i].name) == wanted) return static_cast<int>(i);
  return -1;
}
Vec3 Points(const render::ModelBone& b) { return Normalize(Rotate(b.rotation, Vec3{0, 0, 1})); }

}  // namespace

// The bones a unit's exhausts come from: those its blueprint hangs its exhaust beams on, and those whose names say so.
std::vector<MapCommands::Exhaust> MapCommands::ExhaustsOf(const std::string& unit) {
  std::vector<Exhaust> out;
  const render::Model* model = picture_->world()->models.Unit(unit);
  auto add = [&out](int bone, const char* from) {
    if (bone >= 0 && std::none_of(out.begin(), out.end(), [bone](const Exhaust& e) { return e.bone == bone; })) out.push_back({bone, from});
  };
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit)); text && render::ReadBlueprintFile(*text, &bp))
    for (const render::BpValue& b : bp["Display"]["MovementEffects"]["BeamExhaust"]["Bones"].items) add(BoneOf(*model, b.StringOr("")), "beam");
  for (size_t i = 0; i < model->bones.size(); ++i) {
    const std::string name = Lower(model->bones[i].name);
    for (const char* word : {"exhaust", "thrust", "engine", "afterburn", "nozzle"})
      if (name.find(word) != std::string::npos) add(static_cast<int>(i), "name");
  }
  return out;
}

// Which way the unit flies, as an arrow over it, and each exhaust bone as a cross with the way it points.
void MapCommands::LayExhausts() {
  if (exhaustsShown_.empty()) return;
  render::World& world = *picture_->world();
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == exhaustsShown_; });
  if (f == world.figures.end() || unitShown_ != exhaustsShown_) {
    exhaustsShown_.clear();
    return;
  }
  const render::Model* model = world.models.Unit(exhaustsShown_);
  const float size = Length(exhaustHigh_ - exhaustLow_);
  const render::Quat turn{0, std::sin(f->heading * 0.5f), 0, std::cos(f->heading * 0.5f)};  // (as World::FigurePlace turns it)
  auto line = [&](Vec3 a, Vec3 b, uint32_t color) { world.toolLines.push_back({f->position + Rotate(turn, a), f->position + Rotate(turn, b), color, 2.0f}); };
  const float top = exhaustHigh_.y + size * 0.012f, back = exhaustLow_.z * 0.5f, nose = exhaustHigh_.z * 0.9f, head = size * 0.05f;
  line({0, top, back}, {0, top, nose}, 0xff30d0ffu), line({0, top, nose}, {head * 0.6f, top, nose - head}, 0xff30d0ffu), line({0, top, nose}, {-head * 0.6f, top, nose - head}, 0xff30d0ffu);
  for (const Exhaust& e : ExhaustsOf(exhaustsShown_)) {
    const render::ModelBone& b = model->bones[static_cast<size_t>(e.bone)];
    const Vec3 p = b.position * model->scale, way = Points(b);
    const float s = size * 0.02f;
    line(p - Vec3{s, 0, 0}, p + Vec3{s, 0, 0}, 0xffff7a20u), line(p - Vec3{0, s, 0}, p + Vec3{0, s, 0}, 0xffff7a20u), line(p - Vec3{0, 0, s}, p + Vec3{0, 0, s}, 0xffff7a20u);
    line(p, p + way * (size * 0.08f), 0xffff7a20u);
  }
  world.toolPull = size * 1.2f + 1;
}

bool MapCommands::DoThruster(const std::string& name, const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  auto yes = [&v](const char* what, bool fallback) { return v[what].kind == JsonValue::Bool ? v[what].boolean : fallback; };
  const render::Model* model = picture_->world()->models.Unit(unit);
  auto engine = [this](const UnitPart& k) {
    const Kit* kit = KitOf(k.kit);
    const KitPiece* piece = kit ? kit->Piece(k.piece) : nullptr;
    return piece && piece->kind == "thruster";
  };
  if (name == "part_thrusters") {
    if (v["show"].kind == JsonValue::Bool) exhaustsShown_ = v["show"].boolean ? unit : "";
    Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
    if (const auto surface = picture_->world()->models.Surface(unit))
      for (const Vec3& q : surface->points) {
        const Vec3 at = q * model->scale;
        low = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)}, high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
      }
    if (low.x > high.x) low = model->boundsMin * model->scale, high = model->boundsMax * model->scale;
    if (exhaustsShown_ == unit) exhaustLow_ = low, exhaustHigh_ = high;
    const std::shared_ptr<const UnitParts> parts = PartsOf(unit);
    std::string all, presets;
    for (const Exhaust& e : ExhaustsOf(unit)) {
      const render::ModelBone& b = model->bones[static_cast<size_t>(e.bone)];
      uint32_t on = 0;
      for (const UnitPart& p : parts->parts)
        if (engine(p) && std::any_of(p.points.begin(), p.points.end(), [&](const PaintPoint& at) { return at.bone == e.bone; })) on = p.id;
      const Vec3 way = Points(b);
      all += (all.empty() ? "" : ",") + ("{\"bone\":" + Quoted(b.name)) + ",\"at\":" + Triple(b.position * model->scale) + ",\"points\":" + Triple(way) + ",\"points_ahead\":" + (way.z > 0.3f ? "true" : "false") + ",\"from\":" + Quoted(e.from) + ",\"thruster\":" + std::to_string(on) + "}";
    }
    if (const Kit* kit = KitOf(v["kit"].StringOr(FactionOf(unit))))
      for (const KitPiece& k : kit->pieces)
        if (k.kind == "thruster") presets += (presets.empty() ? "" : ",") + Quoted(k.name);
    return *json = "{\"unit\":" + Quoted(unit) + ",\"ahead\":[0,0,1],\"low\":" + Triple(low) + ",\"high\":" + Triple(high) + ",\"exhausts\":[" + all + "],\"presets\":[" + presets + "],\"shown\":" + (exhaustsShown_ == unit ? "true" : "false") + "}", true;
  }
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  const bool again = yes("again", false), last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
  UnitParts parts = again && last && (!id || name == "part_thruster_section") ? *undo_.back().unitPartsBefore : *PartsOf(unit);
  const auto was = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
  if (id && (was == parts.parts.end() || !engine(*was))) return *why = "part " + std::to_string(id) + " is no engine; part_list gives them", false;
  if (name == "part_thruster_section") {
    UnitPart p = *was;
    std::vector<ThrusterSection>& all = p.thruster.sections;
    const int at = static_cast<int>(v["section"].NumberOr(1));
    const bool insert = yes("insert", false);
    if (at < 1 || at > static_cast<int>(all.size()) + (insert ? 1 : 0)) return *why = "it has sections 1 to " + std::to_string(all.size()), false;
    if (yes("remove", false)) {
      if (insert) return *why = "insert or remove, not both", false;
      if (all.size() < 2) return *why = "its last section stays", false;
      all.erase(all.begin() + (at - 1));
    } else {
      // (the command's other values are not a section's)
      JsonValue values;
      values.kind = JsonValue::Object;
      for (const auto& m : v.members)
        if (m.first != "id" && m.first != "unit" && m.first != "section" && m.first != "insert" && m.first != "remove" && m.first != "again") values.members.push_back(m);
      ThrusterSection s = insert ? ThrusterSection() : all[static_cast<size_t>(at - 1)];
      if (!ReadThrusterSection(values, &s, why)) return false;
      if (insert && all.size() >= 24) return *why = "an engine has 24 sections at most", false;
      if (insert) all.insert(all.begin() + (at - 1), s);
      else all[static_cast<size_t>(at - 1)] = s;
    }
    *was = p;
    if (!ChangeParts(unit, std::move(parts), again, why)) return false;
    return *json = PartJson(unit, p, false), true;
  }
  // part_thruster
  const JsonValue& exhaust = v["exhaust"];
  const bool byBone = exhaust.kind == JsonValue::String || !exhaust.items.empty(), placed = byBone || !v["pixels"].items.empty() || !v["places"].items.empty();
  // (what part_add and part_set have under the same names means something else there)
  JsonValue values;
  values.kind = JsonValue::Object;
  for (const auto& m : v.members)
    for (const char* n : {"kit", "style", "size", "thickness", "length", "turn", "lift", "mirror", "bone", "aim", "count", "spacing", "layout", "detail"})
      if (m.first == n) values.members.push_back(m);
  const std::string preset = v["preset"].StringOr("");
  UnitPart p;
  if (!id) {
    const Kit* kit = KitOf(v["kit"].StringOr(FactionOf(unit)));
    std::string piece = preset;
    for (size_t i = 0; kit && piece.empty() && v["style"].StringOr("").empty() && i < kit->pieces.size(); ++i)
      if (kit->pieces[i].kind == "thruster") piece = kit->pieces[i].name;
    if (!piece.empty()) {
      JsonValue word;
      word.kind = JsonValue::String, word.text = piece, values.members.emplace_back("piece", word);
    } else if (v["style"].StringOr("").empty()) return *why = "that kit has no engines", false;
    bool wire = false;
    if (!NewPart(values, unit, &p, &wire, why)) return false;
    if (!engine(p)) return *why = "\"" + p.piece + "\" is no engine; part_thrusters gives the presets", false;
    if (!byBone && v["anchor"].kind == JsonValue::Null) p.thruster.anchor = "middle";  // (put on the hull: its middle there)
  } else {
    p = *was;
    if (!preset.empty()) {
      const Kit* kit = KitOf(p.kit);
      const KitPiece* piece = kit ? kit->Piece(preset) : nullptr;
      if (!piece || piece->kind != "thruster") return *why = "the kit " + p.kit + " has no engine \"" + preset + "\"; part_thrusters gives them", false;
      const std::string anchor = p.thruster.anchor;
      p.piece = piece->name, p.thruster = piece->thruster, p.thruster.anchor = anchor;
    }
    if (!EditPart(values, unit, &p, why)) return false;
  }
  if (!ReadThruster(v, &p.thruster, why)) return false;
  if (byBone) {
    const std::vector<Exhaust> known = ExhaustsOf(unit);
    std::vector<int> bones;
    const bool beams = std::any_of(known.begin(), known.end(), [](const Exhaust& e) { return e.from == "beam"; });
    if (exhaust.kind == JsonValue::String && Lower(exhaust.text) == "all") {
      for (const Exhaust& e : known)
        if (!beams || e.from == "beam") bones.push_back(e.bone);  // (those its flames come from, where the blueprint says which)
    }
    else
      for (const JsonValue& one : exhaust.kind == JsonValue::String ? std::vector<JsonValue>{exhaust} : exhaust.items) {
        const int bone = BoneOf(*model, one.StringOr(""));
        if (bone < 0) return *why = "it has no bone \"" + one.StringOr("") + "\"; part_thrusters lists its exhaust bones", false;
        bones.push_back(bone);
      }
    if (bones.empty()) return *why = unit + " has no exhaust bones: pixels or places say where", false;
    p.points.clear();
    for (int bone : bones) p.points.push_back({bone, model->bones[static_cast<size_t>(bone)].position, Vec3{0, 1, 0}, true});
    // as wide as the room between two of them, where nothing else is said
    float room = 1e9f;
    for (size_t i = 0; i < p.points.size(); ++i)
      for (size_t k = i + 1; k < p.points.size(); ++k) room = std::min(room, Length(p.points[i].at - p.points[k].at) * model->scale);
    if (!id && v["thickness"].kind != JsonValue::Number && room < 1e8f && room > 1e-4f) p.thickness = std::min(room * 0.94f / ThrusterWidest(p.thruster), std::clamp(Length(model->boundsMax - model->boundsMin) * model->scale * 0.045f, 0.03f, 0.8f));
  } else if (placed && !PartPlaces(v, unit, true, &p.points, why)) return false;
  if (!id && !placed) return *why = "exhaust, pixels or places say where; part_thrusters lists the unit's exhaust bones", false;
  if (id) *was = p;
  else {
    if (parts.parts.size() >= 500) return *why = "a unit has 500 parts at most", false;
    p.id = parts.next++, parts.parts.push_back(p);
  }
  if (!ChangeParts(unit, std::move(parts), again, why)) return false;
  return *json = PartJson(unit, p, false), true;
}

}  // namespace maptool
