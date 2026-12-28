// [treads] part_treads, part_tread, part_wheel, part_drive: new treads and wheels on a unit (unit_treads.cpp), the strip of links on them, and their run.
#include <filesystem>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>

#include "../bp_reader.h"
#include "../world.h"
#include "map_commands.h"
#include "picture_file.h"
#include "save_set.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

static std::string Digits(double v) {
  char text[32];
  std::snprintf(text, sizeof text, "%.5g", v);
  return text;
}
static bool Asked(const JsonValue& v, bool other) { return v.kind == JsonValue::Bool ? v.boolean : other; }

static render::BpValue BlueprintOf(const moho::Vfs& vfs, const std::string& file) {
  render::BpValue bp;
  if (const auto text = vfs.ReadFile(file)) render::ReadBlueprintFile(*text, &bp);
  return bp;
}

static std::vector<KitRole> LinkTones(const Kit& kit, const UnitPart& part) {
  std::vector<KitRole> palette = kit.roles;
  std::vector<int> roles(kit.roles.size());
  std::iota(roles.begin(), roles.end(), 0);
  const KitPiece* piece = kit.Piece(part.piece);
  const int own = piece ? piece->role : 0;
  int glow = own;
  for (size_t i = 0; i < kit.roles.size(); ++i)
    if (kit.roles[i].glow > 0) glow = static_cast<int>(i);
  std::string why;
  const TreadShape& s = part.tread;
  const int link = std::max(ToneOf(kit, s.linkTone, own, roles, &palette, &why), 0), pad = s.padTone.empty() ? link : std::max(ToneOf(kit, s.padTone, own, roles, &palette, &why), 0), lit = std::max(ToneOf(kit, s.litTone, glow, roles, &palette, &why), 0);
  return {palette[static_cast<size_t>(link)], palette[static_cast<size_t>(pad)], palette[static_cast<size_t>(lit)]};
}

std::shared_ptr<const render::FigureSheet> MapCommands::BeltSheet(const std::string& unit, const UnitPart& part) {
  constexpr int kWide = 1024, kHigh = 2560, kStrip = kHigh / 20;
  const Kit* kit = KitOf(part.kit);
  Belt& belt = belts_[unit];
  const std::vector<KitRole> tones = kit ? LinkTones(*kit, part) : std::vector<KitRole>(3);
  if (belt.sheet && belt.tones == tones && belt.of.tread.SameLinks(part.tread)) return belt.sheet;
  // (a strip a little less high than its twentieth, as on a unit's texture, so that nothing of the other side's shows at its rims)
  const int own = kStrip - 4;
  belt.of = part, belt.tones = tones, belt.links = StripLinks(part.tread, kWide, own), belt.linkLength = LinkLength(part.tread);
  const Strip strip = DrawStrip(part.tread, tones[0], tones[1], tones[2], kWide, own, belt.links);
  auto sheet = std::make_shared<render::FigureSheet>();
  sheet->width = kWide, sheet->height = kHigh;
  for (auto [to, from] : {std::pair{&sheet->colors, &strip.colors}, std::pair{&sheet->materials, &strip.materials}, std::pair{&sheet->normals, &strip.normals}}) {
    to->assign(static_cast<size_t>(kWide) * kHigh, from->front());
    for (int y = 0; y < kStrip * 2; ++y)
      std::copy_n(from->begin() + static_cast<ptrdiff_t>(std::clamp(y % kStrip - 2, 0, own - 1)) * kWide, kWide, to->begin() + static_cast<ptrdiff_t>(kHigh - kStrip * 2 + y) * kWide);
  }
  return belt.sheet = sheet;
}

// The strip for the unit's own texture, and what its <ID>_treads.bp needs.
bool MapCommands::SaveStrip(const std::string& unit, const UnitPart& part, SaveSet* set, std::string* json, std::string* why) {
  constexpr int kWide = 4096, kHigh = 192;
  const Kit* kit = KitOf(part.kit);
  if (!kit) return *why = "there is no kit \"" + part.kit + "\"", false;
  const std::vector<KitRole> tones = LinkTones(*kit, part);
  const int links = StripLinks(part.tread, kWide, kHigh);
  Strip strip = DrawStrip(part.tread, tones[0], tones[1], tones[2], kWide, kHigh, links);
  const render::Model* wearer = picture_->world()->models.Unit(unit);
  const bool deep = wearer->lods.empty() || wearer->lods[0].faction != 3;  // (a Seraphim's alpha is its army colour's place)
  if (!deep)
    for (uint32_t& c : strip.colors) c &= 0xffffff;
  std::string files;
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(PiecesFile(unit, "_tread_color.png")).parent_path(), error);
  for (const auto& [name, from] : {std::pair{"color", &strip.colors}, std::pair{"material", &strip.materials}, std::pair{"normal", &strip.normals}}) {
    const std::string file = PiecesFile(unit, (std::string("_tread_") + name + ".png").c_str());
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(from->data());
    set->Added(file);
    if (!WritePngAlpha(file + ".new", std::vector<uint8_t>(bytes, bytes + from->size() * 4), kWide, kHigh, why)) return false;
    files += ",\"" + std::string(name) + "\":" + Quoted(file);
  }
  const render::BpValue bp = BlueprintOf(*vfs_, picture_->world()->models.UnitBlueprintPath(unit));
  const double moves = bp["Display"]["MovementEffects"]["Land"]["Treads"]["ScrollMultiplier"].NumberOr(0.2), length = static_cast<double>(LinkLength(part.tread)) * links;
  *json = "{\"links\":" + std::to_string(links) + ",\"link_length\":" + Digits(LinkLength(part.tread)) + ",\"scrolls\":true,\"height\":" + (deep ? "true" : "false") + ",\"pace\":" + Digits(1 / std::max(moves * length, 1e-6)) + files + "}";
  return true;
}

bool MapCommands::TreadsRun(const std::string& unit) const {  // (the blueprint's word: the game's own meshes all say yes)
  return BlueprintOf(*vfs_, picture_->world()->models.UnitBlueprintPath(unit))["Display"]["MovementEffects"]["Land"]["Treads"]["ScrollTreads"].boolean && !picture_->world()->models.Unit(unit)->lods.empty() && picture_->world()->models.Unit(unit)->lods[0].scrolling;
}

void MapCommands::DriveOn() {
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), past = std::clamp(now - driveSeen_, 0.0, 0.1);
  driveSeen_ = now;
  if (driveSpeed_ == 0 && driveTurn_ == 0) return;
  const double side = static_cast<double>(driveTurn_) * 3.14159265 / 180 * static_cast<double>(driveApart_) * 0.5;
  drivenAlong_ += static_cast<double>(driveSpeed_) * past;
  driven_[0] += (static_cast<double>(driveSpeed_) - side) * past, driven_[1] += (static_cast<double>(driveSpeed_) + side) * past;  // (+: to its right, the +x side the slower)
}

// The kit's of that kind that fits the unit: by a name that ends with engineer, or light, tank, heavy by its tech level; else the first.
std::string MapCommands::TreadPreset(const std::string& unit, const Kit& kit, const char* kind) const {
  const render::BpValue bp = BlueprintOf(*vfs_, picture_->world()->models.UnitBlueprintPath(unit));
  auto is = [&bp](const char* what) { return std::any_of(bp["Categories"].items.begin(), bp["Categories"].items.end(), [what](const render::BpValue& c) { return c.StringOr("") == what; }); };
  for (const char* wanted : {is("ENGINEER") ? "_engineer" : "", is("EXPERIMENTAL") || is("TECH3") ? "_heavy" : is("TECH1") ? "_light" : "_tank", "_tank", "_light"})
    if (const KitPiece* p = kit.Piece(kind + std::string(wanted)); p && p->kind == kind) return p->name;
  for (const KitPiece& p : kit.pieces)
    if (p.kind == kind) return p.name;
  return "";
}

bool MapCommands::DoTread(const std::string& name, const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  if (!BenchOf(unit)) return *why = "nothing can be put on the model of " + unit, false;
  const PartMaker& maker = PartMakerOf(unit);
  const float scale = model->scale;
  const std::vector<OldWheel>& wheels = maker.OldWheels();  // (first: they put what is a tread's own with it)
  const std::vector<OldTread>& treads = maker.OldTreads();
  auto near_ = [](float a, float b) { return std::fabs(a - b) <= std::max(std::fabs(a), std::fabs(b)) * 0.08f + 1e-6f; };
  auto treadsLike = [&](const OldTread& a, const OldTread& b) { const Vec3 p = a.high - a.low, q = b.high - b.low; return near_(p.x, q.x) && near_(p.y, q.y) && near_(p.z, q.z) && near_(a.low.y - model->boundsMin.y + p.y, b.low.y - model->boundsMin.y + q.y); };
  auto wheelsLike = [&](const OldWheel& a, const OldWheel& b) { return near_(a.radius, b.radius) && near_(a.width, b.width); };
  if (name == "part_treads") {
    const Kit* kit = KitOf(FactionOf(unit));
    std::string belts, round, presets;
    for (size_t i = 0; i < treads.size(); ++i) {
      std::string like;
      for (size_t k = 0; k < treads.size(); ++k)
        if (k != i && treadsLike(treads[i], treads[k])) like += (like.empty() ? "" : ",") + std::to_string(k + 1);
      const Vec3 size = (treads[i].high - treads[i].low) * scale, at = treads[i].place.at;
      belts += (i ? ",{\"tread\":" : "{\"tread\":") + std::to_string(i + 1) + ",\"on\":" + Quoted(model->bones[static_cast<size_t>(treads[i].place.bone)].name) + ",\"length\":" + Digits(size.z) + ",\"width\":" + Digits(size.x) + ",\"height\":" + Digits(size.y) + ",\"place\":[" + Digits(at.x) + "," + Digits(at.y) +
               "," + Digits(at.z) + "],\"faces\":" + std::to_string(treads[i].faces.size()) + ",\"like\":[" + like + "]}";
    }
    for (size_t i = 0; i < wheels.size(); ++i) {
      std::string like;
      for (size_t k = 0; k < wheels.size(); ++k)
        if (k != i && wheelsLike(wheels[i], wheels[k])) like += (like.empty() ? "" : ",") + std::to_string(k + 1);
      const Vec3 at = wheels[i].place.at;
      round += (i ? ",{\"wheel\":" : "{\"wheel\":") + std::to_string(i + 1) + ",\"on\":" + Quoted(model->bones[static_cast<size_t>(wheels[i].place.bone)].name) + ",\"radius\":" + Digits(wheels[i].radius * scale) + ",\"width\":" + Digits(wheels[i].width * scale) + ",\"place\":[" + Digits(at.x) + "," + Digits(at.y) + "," +
               Digits(at.z) + "],\"like\":[" + like + "]}";
    }
    for (size_t i = 0; kit && i < kit->pieces.size(); ++i)
      if (const KitPiece& p = kit->pieces[i]; p.kind == "tread" || p.kind == "wheel") presets += (presets.empty() ? "{\"preset\":" : ",{\"preset\":") + Quoted(p.name) + ",\"kind\":" + Quoted(p.kind) + ",\"title\":" + Quoted(p.title) + "}";
    return *json = "{\"unit\":" + Quoted(unit) + ",\"treads\":[" + belts + "],\"wheels\":[" + round + "],\"fits\":{\"tread\":" + Quoted(kit ? TreadPreset(unit, *kit, "tread") : "") + ",\"wheel\":" + Quoted(kit ? TreadPreset(unit, *kit, "wheel") : "") + "},\"presets\":[" + presets + "]}", true;
  }
  if (name == "part_drive") {
    float low = 1e9f, high = -1e9f;
    for (const UnitPart& p : PartsOf(unit)->parts)
      for (const PaintPoint& at : p.points)
        if (p.tread.length > 0) low = std::min(low, at.at.x * scale), high = std::max(high, at.at.x * scale);
    driveApart_ = high > low ? high - low : (model->boundsMax.x - model->boundsMin.x) * scale * 0.7f;
    driveSpeed_ = static_cast<float>(v["speed"].NumberOr(v["far"].kind == JsonValue::Number ? 0 : driveSpeed_)), driveTurn_ = static_cast<float>(v["turn"].NumberOr(v["far"].kind == JsonValue::Number ? 0 : driveTurn_));
    if (v["far"].kind == JsonValue::Number) drivenAlong_ = driven_[0] = driven_[1] = v["far"].number;
    return *json = "{\"speed\":" + Digits(driveSpeed_) + ",\"turn\":" + Digits(driveTurn_) + ",\"far\":" + Digits(drivenAlong_) + "}", true;
  }

  const bool tread = name == "part_tread", again = Asked(v["again"], false), last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
  const char* kind = tread ? "tread" : "wheel";
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  const size_t number = static_cast<size_t>(v[kind].NumberOr(0));
  const bool placed = !v["places"].items.empty() && !id, fresh = number || placed;
  UnitParts parts = again && last && fresh ? *undo_.back().unitPartsBefore : *PartsOf(unit);
  const auto p = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
  if (!fresh && (p == parts.parts.end() || (tread ? p->tread.length : p->wheel.radius) <= 0)) return *why = id ? "part " + std::to_string(id) + " is no " + kind + "; part_list gives them" : std::string(kind) + " (in place of that old one), places or id is needed", false;
  if (number > (tread ? treads.size() : wheels.size())) return *why = std::string("it has ") + std::to_string(tread ? treads.size() : wheels.size()) + " " + kind + "s; part_treads gives them, and places puts one anywhere", false;
  UnitPart t = fresh ? UnitPart() : *p;
  if (fresh) t.kit = v["kit"].StringOr(FactionOf(unit));
  // a preset's look; its size, and a tread's loop, stay
  auto shaped = [&](const TreadShape& look, const WheelShape& round) {
    const TreadShape was = t.tread;
    t.tread = look, t.tread.length = was.length, t.tread.width = was.width, t.tread.height = was.height, t.tread.ahead = was.ahead, t.tread.lift = was.lift, t.tread.out = was.out;
    if (was.length > 0)
      for (float TreadShape::*k : {&TreadShape::front, &TreadShape::frontLift, &TreadShape::rear, &TreadShape::rearLift, &TreadShape::roadFront, &TreadShape::roadRear, &TreadShape::top}) t.tread.*k = was.*k;
    const float radius = t.wheel.radius, width = t.wheel.width;
    t.wheel = round, t.wheel.radius = radius, t.wheel.width = width;
  };
  std::string preset = v["preset"].StringOr("");
  if (const std::string style = v["style"].StringOr(""); !style.empty()) {
    const auto at = PartStyles().find(style);
    if (at == PartStyles().end() || (tread ? at->second.tread.length : at->second.wheel.radius) <= 0) return *why = std::string("there is no ") + kind + " kept as \"" + style + "\"; part_kits gives the styles", false;
    t.kit = at->second.kit, t.piece = at->second.piece, t.glow = at->second.glow, t.strength = at->second.strength;
    shaped(at->second.tread, at->second.wheel);
  }
  const Kit* kit = KitOf(t.kit);
  if (!kit) return *why = "there is no kit \"" + t.kit + "\"; part_kits gives them", false;
  if (preset.empty() && t.piece.empty()) preset = TreadPreset(unit, *kit, kind);
  if (!preset.empty()) {
    const KitPiece* piece = kit->Piece(preset);
    if (!piece || piece->kind != kind) return *why = "the kit " + kit->name + " has no " + kind + " \"" + preset + "\"; part_treads gives them", false;
    t.piece = piece->name, shaped(piece->tread, piece->wheel);
  }
  if (t.piece.empty()) return *why = "the kit " + kit->name + " has no " + kind + "s", false;

  float off = 0;
  if (fresh) {
    if (number && tread) {
      const OldTread& old = treads[number - 1];
      std::vector<std::array<float, 2>> outline;
      for (const auto& q : old.outline) outline.push_back({q[0] * scale, q[1] * scale});
      off = FitLoop(outline, &t.tread);
      t.tread.width = (old.high.x - old.low.x) * scale;
      t.tread.skirtPlates = std::clamp(std::round(t.tread.length / t.tread.height / 0.9f), 1.0f, 10.0f);
      for (const OldTread& o : treads)
        if (&o == &old || (Asked(v["alike"], true) && treadsLike(o, old))) t.points.push_back(o.place);
    } else if (number) {
      const OldWheel& old = wheels[number - 1];
      t.wheel.radius = old.radius * scale, t.wheel.width = old.width * scale;
      for (const OldWheel& o : wheels)
        if (&o == &old || (Asked(v["alike"], true) && wheelsLike(o, old))) t.points.push_back(o.place);
    }
  }
  if (placed || (!fresh && !v["places"].items.empty())) {
    int bone = 0;
    if (const std::string on = v["bone"].StringOr(""); !on.empty()) {
      const auto at = std::find_if(model->bones.begin(), model->bones.end(), [&](const render::ModelBone& b) { return b.name == on; });
      if (at == model->bones.end()) return *why = "it has no bone \"" + on + "\"", false;
      bone = static_cast<int>(at - model->bones.begin());
    }
    t.points.clear();
    for (const JsonValue& at : v["places"].items) {
      if (at.items.size() < 3) return *why = "places are [[x, y, z], ...] in the model's own units", false;
      const Vec3 q{static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number), static_cast<float>(at.items[2].number)};
      t.points.push_back({bone, q, {q.x < 0 ? -1.0f : 1.0f, 0, 0}, true});
      if (Asked(v["mirror"], true) && std::fabs(q.x) > 1e-4f) t.points.push_back({bone, {-q.x, q.y, q.z}, {q.x < 0 ? 1.0f : -1.0f, 0, 0}, true});
    }
  }
  auto there = [&](const UnitPart& k, const PaintPoint& q) { return (tread ? k.tread.length : k.wheel.radius) > 0 && std::any_of(k.points.begin(), k.points.end(), [&](const PaintPoint& o) { return Length(o.at - q.at) * scale < 1e-3f; }); };
  if (fresh && number) {  // (of those like it only the ones that still stand)
    const Vec3 asked = tread ? treads[number - 1].place.at : wheels[number - 1].place.at;
    std::erase_if(t.points, [&](const PaintPoint& q) { return Length(q.at - asked) * scale > 1e-3f && std::any_of(parts.parts.begin(), parts.parts.end(), [&](const UnitPart& k) { return there(k, q); }); });
  }
  for (const PaintPoint& q : t.points)
    for (const UnitPart& k : parts.parts)
      if (fresh && there(k, q))
        return *why = "there is a new one there already (part " + std::to_string(k.id) + "): id changes it, part_remove takes it off", false;
  if (tread ? !ReadTread(v, &t.tread, why) : !ReadWheel(v, &t.wheel, why)) return false;
  if (t.tread.skirt == "none") t.tread.skirt.clear();
  for (std::string* w : {&t.tread.drive, &t.tread.idler, &t.tread.road, &t.tread.roller})
    if (*w == "none") w->clear();
  t.keepOld = Asked(v["keep_old"], t.keepOld), t.detail = static_cast<float>(v["detail"].NumberOr(t.detail)), t.lift = tread ? 0 : static_cast<float>(v["lift"].NumberOr(t.lift));
  if (const std::string grip = v["grip"].StringOr(""); !grip.empty() && tread) {  // dragged on a picture
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    const auto value = std::find_if(kTreadValues.begin(), kTreadValues.end(), [&](const auto& k) { return grip == k.name; });
    const std::vector<TurretGrip> grips = PartGrips(unit, id);
    if (fresh || value == kTreadValues.end() || std::none_of(grips.begin(), grips.end(), [&](const TurretGrip& g) { return g.name == grip; })) return *why = "grip is one of length, width, height, front, rear, front_lift, rear_lift, road_front, road_rear, skirt_high, of a tread that is there (id)", false;
    if (v["pixels"].items.size() != 2) return *why = "a grip is dragged from one pixel to another: pixels [[x, y], [x, y]]", false;
    if (which >= shots_.size() || shotMap_ != ground_.map) return *why = "there is no such picture of this map: view_shot first", false;
    auto pixel = [&](size_t i) { return std::pair<float, float>(static_cast<float>(v["pixels"].items[i].items[0].number), static_cast<float>(v["pixels"].items[i].items[1].number)); };
    t.tread.*value->value = GripValue(shots_[which].camera, unit, id, grip, t.tread.*value->value, pixel(0), pixel(1), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_));
  }
  if (fresh) {
    if (parts.parts.size() >= 500) return *why = "a unit has 500 parts at most", false;
    t.id = parts.next++, parts.parts.push_back(t);
  } else *std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; }) = t;
  if (tread)  // (a unit's texture has room for one kind of link: all its treads have the same)
    for (UnitPart& k : parts.parts) {
      if (k.tread.length <= 0 || k.id == t.id) continue;
      const TreadShape& s = t.tread;
      TreadShape& o = k.tread;
      if (k.kit != t.kit) return *why = "the unit's other treads are of the kit " + k.kit + ": all have the same links", false;
      o.pattern = s.pattern, o.forms = s.forms, o.stagger = s.stagger, o.points = s.points, o.runs = s.runs, o.linkTone = s.linkTone, o.padTone = s.padTone, o.litTone = s.litTone, o.linkGap = s.linkGap, o.bar = s.bar, o.relief = s.relief, o.wear = s.wear, o.lit = s.lit, o.bolts = s.bolts, o.link = std::clamp(s.link * s.width / o.width, 0.05f, 2.0f);
      o.columns = std::clamp(std::round(o.width / (s.width / s.columns)), 1.0f, 6.0f);
    }
  if (!ChangeParts(unit, std::move(parts), again, why)) return false;
  *json = PartJson(unit, t, false);
  if (fresh && number && tread) json->insert(json->size() - 1, ",\"off\":" + Digits(off));
  return true;
}

}  // namespace maptool
