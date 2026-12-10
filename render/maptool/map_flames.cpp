// [flames] part_flame: the flames at a unit's engines' nozzles, shown in the tool (the renderer's own plumes, exhausts.h) and kept
// with each engine.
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
  std::snprintf(text, sizeof text, "%.5g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string Hex(const float c[3]) {
  char text[16];
  std::snprintf(text, sizeof text, "#%02x%02x%02x", static_cast<int>(std::lround(std::clamp(c[0], 0.0f, 1.0f) * 255)), static_cast<int>(std::lround(std::clamp(c[1], 0.0f, 1.0f) * 255)), static_cast<int>(std::lround(std::clamp(c[2], 0.0f, 1.0f) * 255)));
  return text;
}
Vec3 AsLight(const float c[3]) { return {std::pow(c[0], 2.2f), std::pow(c[1], 2.2f), std::pow(c[2], 2.2f)}; }
void AsSeen(Vec3 light, float c[3]) { c[0] = std::pow(std::clamp(light.x, 0.0f, 1.0f), 1 / 2.2f), c[1] = std::pow(std::clamp(light.y, 0.0f, 1.0f), 1 / 2.2f), c[2] = std::pow(std::clamp(light.z, 0.0f, 1.0f), 1 / 2.2f); }
Vec3 Strongest(Vec3 c) { return c * (1 / std::max({c.x, c.y, c.z, 1e-4f})); }

}  // namespace

// An engine's flame with every value said: its preset's (own: the colours of the unit's own exhaust beam as the real exhausts
// read them; where the unit has none, its kit's), then what the engine sets itself.
std::string MapCommands::FlameOf(const std::string& unit, const UnitPart& engine, FlameLook* look) {
  const ThrusterFlame& f = engine.thruster.flame;
  const bool lift = engine.aim == "down" || engine.aim == "up";
  const std::string kit = engine.kit == "cybran" || engine.kit == "aeon" || engine.kit == "seraphim" ? engine.kit : "uef";
  const std::string plain = kit + (lift && (kit == "uef" || kit == "cybran") ? "_lift" : "_jet");
  std::string name = f.preset.empty() ? "own" : f.preset;
  if (name == "own") {
    render::BpValue bp;
    const render::Exhausts::Look* beam = nullptr;
    if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit)); text && render::ReadBlueprintFile(*text, &bp)) {
      const render::BpValue& beams = bp["Display"]["MovementEffects"]["BeamExhaust"];
      std::string path = beams["Cruise"].StringOr("");
      if (path.empty() && beams.IsTable()) {
        // (the blueprint says only that it has one: the beam is its script's BeamExhaustCruise, or the game's own for aircraft)
        path = "/effects/emitters/air_move_trail_beam_03_emit.bp";
        std::string script = picture_->world()->models.UnitBlueprintPath(unit);
        if (const size_t end = script.rfind("_unit.bp"); end != std::string::npos) script = script.substr(0, end) + "_script.lua";
        if (const auto lua = vfs_->ReadFile(script))
          if (const size_t at = lua->find("BeamExhaustCruise"); at != std::string::npos) {
            const size_t line = lua->find(char(10), at), open = lua->find_first_of("'\"", at);
            const size_t close = open == std::string::npos ? open : lua->find((*lua)[open], open + 1);
            if (close != std::string::npos && close < line) path = lua->substr(open + 1, close - open - 1);
          }
      }
      if (!path.empty()) beam = picture_->world()->exhausts.BeamLook(path, FactionOf(unit), true);
    }
    if (!beam) name = plain;
    else {
      FlamePreset(plain, look);  // (its size and manner; the colours are the beam's, made as the real exhausts make them)
      const Vec3 sheath = beam->sheath;
      AsSeen(sheath, look->edge);
      AsSeen(beam->core.x >= 0 ? beam->core : sheath * 0.15f + Vec3{1, 1, 1} * 0.85f, look->core);
      AsSeen(beam->fringe.x >= 0 ? beam->fringe : Strongest(Vec3{sheath.x * sheath.x, sheath.y * sheath.y * 0.8f, sheath.z * sheath.z}), look->tip);
    }
  }
  if (name != "own") FlamePreset(name, look);
  FlameColour(f.core, look->core), FlameColour(f.edge, look->edge), FlameColour(f.tip, look->tip);
  if (f.length > 0) look->length = f.length;
  if (f.width > 0) look->width = f.width;
  for (const auto& [own, to] : {std::pair{f.shock, &look->shock}, std::pair{f.flicker, &look->flicker}, std::pair{f.haze, &look->haze}, std::pair{f.light, &look->light}, std::pair{f.idle, &look->idle}, std::pair{f.bright, &look->bright}})
    if (own >= 0) *to = own;
  return name;
}

// The plumes of the unit whose flames are shown, where its engines' nozzles end at rest.
void MapCommands::LayFlames() {
  render::World& world = *picture_->world();
  world.toolFlames.clear();
  if (flamesShown_.empty()) return;
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == flamesShown_; });
  if (f == world.figures.end() || unitShown_ != flamesShown_) {
    flamesShown_.clear();
    return;
  }
  const render::Model* model = world.models.Unit(flamesShown_);
  const render::Quat turn{0, std::sin(f->heading * 0.5f), 0, std::cos(f->heading * 0.5f)};  // (as World::FigurePlace turns it)
  const std::shared_ptr<const UnitParts> parts = PartsOf(flamesShown_);
  for (const UnitPart& p : parts->parts) {
    const Kit* kit = KitOf(p.kit);
    const KitPiece* piece = kit ? kit->Piece(p.piece) : nullptr;
    const std::shared_ptr<const MadePart> made = piece && piece->kind == "thruster" ? MadeOf(flamesShown_, p.id) : nullptr;
    if (!made) continue;
    FlameLook look;
    FlameOf(flamesShown_, p, &look);
    const ThrusterShape& shape = p.thruster.sections.empty() ? piece->thruster : p.thruster;
    const float mouth = NozzleWide(shape) * made->thick;  // world units across
    render::World::ToolFlame flame;
    flame.look.sheath = Strongest(AsLight(look.edge)), flame.look.core = AsLight(look.core), flame.look.fringe = AsLight(look.tip);
    flame.look.length = std::max(look.length * mouth, 1e-3f), flame.look.halfWidth = std::max(look.width * mouth * 0.5f, 1e-3f);
    flame.look.brightness = look.bright, flame.look.diamonds = look.shock, flame.look.light = look.light, flame.look.haze = look.haze, flame.look.flicker = look.flicker;
    flame.throttle = look.idle + (1 - look.idle) * flamePower_;
    flame.origin = f->position;
    for (size_t i = 0; i < made->lines.size() && i < 250; ++i) {
      if (made->lines[i].size() < 2) continue;
      const PaintPoint& end = made->lines[i][1];
      flame.forward = Rotate(turn, Normalize(end.normal));
      flame.start = f->position + Rotate(turn, end.at * model->scale) - flame.forward * (mouth * 0.08f);  // (from a little inside the lip)
      flame.key = 0xF1A3E00000000000ull | (static_cast<uint64_t>(p.id & 0xffffffu) << 8) | i;
      world.toolFlames.push_back(flame);
    }
  }
}

bool MapCommands::DoFlame(const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  auto engine = [this](const UnitPart& k) {
    const Kit* kit = KitOf(k.kit);
    const KitPiece* piece = kit ? kit->Piece(k.piece) : nullptr;
    return piece && piece->kind == "thruster";
  };
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  JsonValue values;
  values.kind = JsonValue::Object;
  for (const auto& m : v.members)
    if (m.first != "id" && m.first != "unit" && m.first != "show" && m.first != "power" && m.first != "again") values.members.push_back(m);
  if (!id && !values.members.empty()) return *why = "id says whose flame; part_list gives the engines", false;
  if (id) {
    const bool again = v["again"].kind == JsonValue::Bool && v["again"].boolean, last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
    UnitParts parts = again && last ? *undo_.back().unitPartsBefore : *PartsOf(unit);
    const auto was = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
    if (was == parts.parts.end() || !engine(*was)) return *why = "part " + std::to_string(id) + " is no engine; part_list gives them", false;
    if (!values.members.empty()) {
      const Kit* kit = KitOf(was->kit);
      if (was->thruster.sections.empty()) was->thruster = kit->Piece(was->piece)->thruster;  // (its own from now on)
      ThrusterFlame flame = values["preset"].kind == JsonValue::String ? ThrusterFlame() : was->thruster.flame;  // (a preset takes the place of all)
      if (!ReadFlame(values, &flame, why)) return false;
      was->thruster.flame = flame;
      if (!ChangeParts(unit, std::move(parts), again, why)) return false;
    }
  }
  if (v["show"].kind == JsonValue::Bool) flamesShown_ = v["show"].boolean ? unit : (flamesShown_ == unit ? "" : flamesShown_);
  if (v["power"].kind == JsonValue::Number) flamePower_ = std::clamp(static_cast<float>(v["power"].number), 0.0f, 1.0f);
  std::string all, presets;
  const std::shared_ptr<const UnitParts> parts = PartsOf(unit);
  for (const UnitPart& p : parts->parts) {
    if (!engine(p)) continue;
    FlameLook look;
    const std::string from = FlameOf(unit, p, &look);
    const std::shared_ptr<const MadePart> made = MadeOf(unit, p.id);
    const ThrusterShape& shape = p.thruster.sections.empty() ? KitOf(p.kit)->Piece(p.piece)->thruster : p.thruster;
    const float mouth = made ? NozzleWide(shape) * made->thick : 0;
    all += (all.empty() ? "" : ",") + ("{\"id\":" + std::to_string(p.id)) + ",\"piece\":" + Quoted(p.piece) + ",\"preset\":" + Quoted(from) + ",\"core\":" + Quoted(Hex(look.core)) + ",\"edge\":" + Quoted(Hex(look.edge)) + ",\"tip\":" + Quoted(Hex(look.tip)) +
           ",\"length\":" + Number(look.length) + ",\"width\":" + Number(look.width) + ",\"shock\":" + Number(look.shock) + ",\"flicker\":" + Number(look.flicker) + ",\"haze\":" + Number(look.haze) + ",\"light\":" + Number(look.light) + ",\"idle\":" + Number(look.idle) +
           ",\"bright\":" + Number(look.bright) + ",\"nozzles\":" + std::to_string(made ? made->lines.size() : 0) + ",\"nozzle_wide\":" + Number(mouth) + ",\"long\":" + Number(look.length * mouth) + ",\"own\":" + FlameJson(p.thruster.flame) + "}";
  }
  for (const std::string& n : FlamePresets()) presets += (presets.empty() ? "" : ",") + Quoted(n);
  return *json = "{\"unit\":" + Quoted(unit) + ",\"shown\":" + (flamesShown_ == unit ? "true" : "false") + ",\"power\":" + Number(flamePower_) + ",\"flames\":[" + all + "],\"presets\":[" + presets + "]}", true;
}

}  // namespace maptool
