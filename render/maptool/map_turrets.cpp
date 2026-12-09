// [turrets] part_turrets, part_turret, part_fitting: a new turret in place of a unit's old one (part_turrets.h), and what of it can be dragged.
#include <algorithm>
#include <cmath>

#include "../bp_reader.h"
#include "../world.h"
#include "map_commands.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

static std::string Small(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
static std::string Digits(float v) {
  char text[32];
  std::snprintf(text, sizeof text, "%.4g", static_cast<double>(v));
  return text;
}
static bool Asked(const JsonValue& v, bool other) { return v.kind == JsonValue::Bool ? v.boolean : other; }

static int Bone(const render::Model& model, const std::string& name) {
  for (size_t i = 0; i < model.bones.size() && !name.empty(); ++i)
    if (Small(model.bones[i].name) == name) return static_cast<int>(i);
  return -1;
}

bool MapCommands::OldTurret::Like(const OldTurret& o) const {
  const Vec3 a = high - low, b = o.high - o.low;
  auto near_ = [](float x, float y) { return std::fabs(x - y) <= std::max(std::fabs(x), std::fabs(y)) * 0.1f; };
  return place.size() == o.place.size() && down == o.down && near_(a.x, b.x) && near_(a.y, b.y) && near_(a.z, b.z) && (place.size() < 3 || near_(thick, o.thick));
}

std::vector<MapCommands::OldTurret> MapCommands::OldTurretsOf(const std::string& unit) {
  std::vector<OldTurret> out;
  const render::Model* model = picture_->world()->models.Unit(unit);
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
  const std::vector<WeaponBarrels> barrels = BarrelsOf(unit);
  const PartMaker& maker = PartMakerOf(unit);
  bool flies = false;
  for (const render::BpValue& c : bp["Categories"].items) flies = flies || c.StringOr("") == "AIR";
  auto under = [&](int bone, int root) {
    for (int k = 0; bone >= 0 && k < 300; bone = model->bones[static_cast<size_t>(bone)].parent, ++k)
      if (bone == root) return true;
    return false;
  };
  for (size_t both = 0; both < bp["Weapon"].items.size() * 2; ++both) {  // (a weapon may have two that turn together)
    const size_t i = both / 2;
    const bool second = both % 2 == 1;
    const render::BpValue& w = bp["Weapon"].items[i];
    OldTurret t;
    t.yaw = Small(w[second ? "TurretBoneDualYaw" : "TurretBoneYaw"].StringOr("")), t.pitch = Small(w[second ? "TurretBoneDualPitch" : "TurretBonePitch"].StringOr(""));
    const auto own = std::find_if(barrels.begin(), barrels.end(), [&](const WeaponBarrels& b) { return b.number == static_cast<int>(i) + 1; });
    const int first = Bone(*model, Small(w["TurretBoneYaw"].StringOr("")));
    if (second && t.yaw.empty() && own != barrels.end() && first >= 0 && std::any_of(own->barrels.begin(), own->barrels.end(), [&](const OldBarrel& b) { return under(b.base.bone, first); }))
      for (const OldBarrel& b : own->barrels) {  // (one the script turns with it: beside the first, with muzzles of the same weapon)
        if (!t.yaw.empty() || under(b.base.bone, first)) continue;
        for (int at = b.base.bone, k = 0; at >= 0 && k < 300; at = model->bones[static_cast<size_t>(at)].parent, ++k)
          if (model->bones[static_cast<size_t>(at)].parent == model->bones[static_cast<size_t>(first)].parent) t.yaw = Small(model->bones[static_cast<size_t>(at)].name), t.pitch = Small(model->bones[static_cast<size_t>(b.base.bone)].name);
      }
    const int yaw = Bone(*model, t.yaw), pitch = Bone(*model, t.pitch);
    if (yaw < 0) continue;
    const int number = static_cast<int>(i) + 1;
    if (const auto had = std::find_if(out.begin(), out.end(), [&](const OldTurret& o) { return o.yaw == t.yaw; }); had != out.end()) {
      if (!second) had->weapons.push_back(number);
      continue;
    }
    t.weapons = {number}, t.name = w["DisplayName"].StringOr(w["Label"].StringOr(""));
    for (const Turret& k : maker.turrets)
      if (second ? k.yaw == Small(w["TurretBoneYaw"].StringOr("")) : k.yaw == t.yaw && k.pitch == t.pitch) t.pitchFrom = k.pitchFrom, t.pitchTo = k.pitchTo, t.steep = k.steep;
    Vec3 ahead = own != barrels.end() ? own->barrels[0].end.normal : Vec3{0, 0, 1};
    if (std::hypot(ahead.x, ahead.z) < 0.05f) ahead = {0, 0, 1};
    const render::ModelBone &joint = model->bones[static_cast<size_t>(yaw)], &tilts = model->bones[static_cast<size_t>(pitch >= 0 ? pitch : yaw)];
    t.place = {{yaw, joint.position, ahead, true}, {pitch >= 0 ? pitch : yaw, tilts.position, ahead, false}};
    if (own != barrels.end())
      for (const OldBarrel& b : own->barrels) {
        if (const bool here = under(b.base.bone, yaw); !here && (second || std::any_of(own->barrels.begin(), own->barrels.end(), [&](const OldBarrel& o) { return under(o.base.bone, yaw); }))) continue;
        PaintPoint base = b.base, end = b.end;
        base.starts = end.starts = false;
        t.place.push_back(base), t.place.push_back(end), t.thick = b.thick, t.reach = std::max(t.reach, b.reach);
      }
    const std::string kind = Small(w["WeaponCategory"].StringOr("") + " " + w["RangeCategory"].StringOr("") + " " + t.name + " " + w["Label"].StringOr(""));
    t.air = kind.find("antiair") != std::string::npos || kind.find("anti air") != std::string::npos;
    t.missiles = (kind.find("missile") != std::string::npos && kind.find("anti missile") == std::string::npos) || kind.find("sam ") != std::string::npos || kind.find("rocket") != std::string::npos || kind.find("torpedo") != std::string::npos;
    if (own == barrels.end() && !t.missiles) {  // (no round barrel found: from the joint to each muzzle)
      float apart = 1e9f;
      std::vector<int> muzzles;
      for (const render::BpValue& rack : w["RackBones"].items)
        for (const render::BpValue& m : rack["MuzzleBones"].items)
          if (const int bone = Bone(*model, Small(m.StringOr(""))); bone >= 0 && (under(bone, yaw) || (!second && w["TurretBoneDualYaw"].StringOr("").empty()))) {
            const Vec3 at = model->bones[static_cast<size_t>(bone)].position;
            bool same = false;
            for (int o : muzzles) {
              const float d = Length(model->bones[static_cast<size_t>(o)].position - at) * model->scale;
              if (d < 0.01f) same = true;
              else apart = std::min(apart, d);
            }
            if (!same) muzzles.push_back(bone);
          }
      for (int bone : muzzles) {
        const render::ModelBone& m = model->bones[static_cast<size_t>(bone)];
        const Vec3 way = Rotate(m.rotation, Vec3{0, 0, 1});
        const float length = Dot(m.position - tilts.position, way);
        if (length * model->scale < 0.02f) continue;
        if (t.place.size() == 2 && std::hypot(way.x, way.z) > 0.05f) t.place[0].normal = t.place[1].normal = way;
        t.place.push_back({t.place[1].bone, m.position - way * length, way, false}), t.place.push_back({t.place[1].bone, m.position, way, false});
        t.thick = std::min(apart * 0.7f, length * model->scale * 0.12f);
      }
    }
    const bool there = maker.MeasureTurret(t.place, t.reach, false, &t.low, &t.high);
    if (there && flies && (t.high.y < (t.high.y - t.low.y) * 0.3f || t.pitchFrom + t.pitchTo < -10)) t.down = maker.MeasureTurret(t.place, t.reach, true, &t.low, &t.high);
    if (!there) {  // (a gun with nothing round it: as large as its barrels ask for)
      if (own == barrels.end() || t.place.size() < 3) continue;
      const float l = own->barrels[0].length;
      t.low = {-l * 0.25f, 0, -l * 0.4f}, t.high = {l * 0.25f, l * 0.3f, l * 0.3f};
    }
    t.share = maker.TurretShare(t.place, t.reach);
    out.push_back(std::move(t));
  }
  return out;
}

// The kit's turret that fits: by what the unit is and how far the guns tilt.
std::string MapCommands::TurretPreset(const std::string& unit, const Kit& kit, const OldTurret& t) const {
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
  auto is = [&bp](const char* what) { return std::any_of(bp["Categories"].items.begin(), bp["Categories"].items.end(), [what](const render::BpValue& c) { return c.StringOr("") == what; }); };
  const bool high = t.steep && t.pitchTo >= 35;
  std::vector<std::string> wanted;
  if (is("AIR")) wanted = {"turret_air"};
  else if (t.missiles || t.place.size() < 3) wanted = {"turret_missile"};
  else if (high) wanted = {t.air ? "turret_aa" : "turret_artillery"};
  else if (is("NAVAL")) wanted = {t.place.size() >= 8 ? "turret_navy" : "turret_navy_small"};
  else if (is("STRUCTURE")) wanted = {"turret_defence"};
  else if (t.place.size() >= 8) wanted = {"turret_heavy"};
  wanted.push_back("turret_land");
  for (const std::string& n : wanted)
    if (const KitPiece* p = kit.Piece(n); p && p->kind == "turret") return n;
  for (const KitPiece& p : kit.pieces)
    if (p.kind == "turret") return p.name;
  return "";
}

bool MapCommands::DoTurret(const std::string& name, const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  const bool again = Asked(v["again"], false), last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  if (name == "part_turrets") {
    const std::vector<OldTurret> all = OldTurretsOf(unit);
    const Kit* kit = KitOf(FactionOf(unit));
    std::string out, presets;
    for (size_t i = 0; i < all.size(); ++i) {
      const OldTurret& t = all[i];
      std::string weapons, like;
      for (int w : t.weapons) weapons += (weapons.empty() ? "" : ",") + std::to_string(w);
      for (size_t k = 0; k < all.size(); ++k)
        if (k != i && t.Like(all[k])) like += (like.empty() ? "" : ",") + std::to_string(k + 1);
      const Vec3 size = t.high - t.low;
      out += (i ? ",{\"turret\":" : "{\"turret\":") + std::to_string(i + 1) + ",\"name\":" + Quoted(t.name) + ",\"weapons\":[" + weapons + "],\"turns\":" + Quoted(t.yaw) + ",\"tilts\":" + Quoted(t.pitch) + ",\"tilt\":[" + Digits(t.pitchFrom) + "," + Digits(t.pitchTo) + "],\"barrels\":" + std::to_string((t.place.size() - 2) / 2) +
             ",\"thick\":" + Digits(t.thick) + ",\"width\":" + Digits(size.x) + ",\"height\":" + Digits(size.y) + ",\"length\":" + Digits(size.z) + (t.down ? ",\"hangs\":true" : "") + ",\"share\":" + Digits(t.share) + ",\"like\":[" + like + "]" + (kit ? ",\"fits\":" + Quoted(TurretPreset(unit, *kit, t)) : "") + "}";
    }
    if (kit)
      for (const KitPiece& p : kit->pieces)
        if (p.kind == "turret") presets += (presets.empty() ? "{\"preset\":" : ",{\"preset\":") + Quoted(p.name) + ",\"title\":" + Quoted(p.title) + "}";
    return *json = "{\"unit\":" + Quoted(unit) + ",\"turrets\":[" + out + "],\"presets\":[" + presets + "]}", true;
  }
  const size_t number = static_cast<size_t>(v["turret"].NumberOr(0));
  UnitParts parts = again && last && number ? *undo_.back().unitPartsBefore : *PartsOf(unit);
  auto find = [&parts](uint32_t which) { return std::find_if(parts.parts.begin(), parts.parts.end(), [which](const UnitPart& k) { return k.id == which; }); };
  auto p = find(id);
  const bool fresh = name == "part_turret" && number;
  if (!fresh && (p == parts.parts.end() || p->turret.length <= 0)) return *why = id ? "part " + std::to_string(id) + " is no turret; part_list gives them" : "turret (a new one in place of that old one) or id is needed", false;

  if (name == "part_fitting") {
    std::vector<TurretFitting>& all = p->turret.fittings;
    size_t which = static_cast<size_t>(v["fitting"].NumberOr(0));
    if (which > all.size()) return *why = "it has " + std::to_string(all.size()) + " fittings", false;
    if (Asked(v["drop"], false)) {
      if (!which) return *why = "fitting says which", false;
      all.erase(all.begin() + static_cast<ptrdiff_t>(which - 1));
    } else {
      if (!which) {
        if (all.size() >= 40) return *why = "a turret has 40 fittings at most", false;
        all.emplace_back(), which = all.size();
      }
      if (!ReadFitting(v, &all[which - 1], why)) return false;
    }
    const UnitPart now = *p;
    return ChangeParts(unit, std::move(parts), again, why) && (*json = PartJson(unit, now, false), true);
  }

  const std::vector<OldTurret> olds = fresh || v["length"].NumberOr(1) == 0 || v["width"].NumberOr(1) == 0 || v["height"].NumberOr(1) == 0 ? OldTurretsOf(unit) : std::vector<OldTurret>();
  UnitPart t = fresh ? UnitPart() : *p;
  const UnitPart before = t;
  const OldTurret* old = nullptr;
  if (fresh) {
    if (number > olds.size()) return *why = olds.empty() ? "the unit has no turret" : "it has turrets 1 to " + std::to_string(olds.size()) + "; part_turrets gives them", false;
    old = &olds[number - 1];
    render::BpValue bp;
    if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
    if (old->share > 0.33f && !Asked(v["whole"], false) && std::none_of(bp["Categories"].items.begin(), bp["Categories"].items.end(), [](const render::BpValue& c) { return c.StringOr("") == "STRUCTURE"; }))
      return *why = "that is " + std::to_string(std::lround(old->share * 100)) + " % of the unit: its body (a robot's) turns with the gun. whole yes puts a turret in place of all of it", false;
    t.kit = Small(v["kit"].StringOr(FactionOf(unit)));
  } else
    for (const OldTurret& o : olds)
      if (!t.points.empty() && o.place[0].bone == t.points[0].bone) old = &o;
  auto shaped = [&t](const TurretShape& from) {  // (a preset's shape; its size stays the turret's)
    const TurretShape was = t.turret;
    t.turret = from, t.turret.length = was.length, t.turret.width = was.width, t.turret.height = was.height, t.turret.ahead = was.ahead, t.turret.lift = was.lift;
  };
  std::string preset = v["preset"].StringOr("");
  if (const std::string style = v["style"].StringOr(""); !style.empty()) {
    const auto at = PartStyles().find(style);
    if (at == PartStyles().end() || at->second.turret.length <= 0) return *why = "there is no turret kept as \"" + style + "\"; part_kits gives the styles", false;
    t.kit = at->second.kit, t.piece = at->second.piece, t.tone = at->second.tone, t.glow = at->second.glow, t.strength = at->second.strength;
    shaped(at->second.turret);
  }
  const Kit* kit = KitOf(t.kit);
  if (!kit) return *why = "there is no kit \"" + t.kit + "\"; part_kits gives them", false;
  if (preset.empty() && t.piece.empty()) preset = TurretPreset(unit, *kit, *old);
  if (!preset.empty()) {
    const KitPiece* piece = kit->Piece(preset);
    if (!piece || piece->kind != "turret") return *why = "the kit " + kit->name + " has no turret \"" + preset + "\"; part_turrets gives them", false;
    t.piece = piece->name, shaped(piece->turret);
  }
  if (t.piece.empty()) return *why = "the kit " + kit->name + " has no turrets", false;
  if (!ReadTurret(v, &t.turret, why)) return false;
  if (const std::string grip = v["grip"].StringOr(""); !grip.empty()) {  // dragged on a picture
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    const auto value = std::find_if(kTurretValues.begin(), kTurretValues.end(), [&](const TurretValue& k) { return grip == k.name; });
    const std::vector<TurretGrip> grips = PartGrips(unit, id);
    if (fresh || std::none_of(grips.begin(), grips.end(), [&](const TurretGrip& g) { return g.name == grip; })) return *why = "grip is one of length, width, height, front, rear, cheek, rear_cheek, waist, roof, slope, rear_slope, tilt, foot, ahead, of a turret that is there (id)", false;
    if (v["pixels"].items.size() != 2) return *why = "a grip is dragged from one pixel to another: pixels [[x, y], [x, y]]", false;
    if (which >= shots_.size() || shotMap_ != ground_.map) return *why = "there is no such picture of this map: view_shot first", false;
    auto pixel = [&](size_t i) { return std::pair<float, float>(static_cast<float>(v["pixels"].items[i].items[0].number), static_cast<float>(v["pixels"].items[i].items[1].number)); };
    t.turret.*value->value = GripValue(shots_[which].camera, unit, id, grip, t.turret.*value->value, pixel(0), pixel(1), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_));
  }
  if (t.turret.barrel == "none") t.turret.barrel.clear();
  if (const KitPiece* b = kit->Piece(t.turret.barrel); !t.turret.barrel.empty() && t.turret.barrel != "old" && (!b || b->kind != "barrel")) return *why = "the kit " + kit->name + " has no barrel \"" + t.turret.barrel + "\"", false;
  t.keepOld = Asked(v["keep_old"], t.keepOld), t.detail = static_cast<float>(v["detail"].NumberOr(t.detail));
  if (old) {  // as large as the old one, its ring in the lowest part of that
    Vec3 size = old->high - old->low;
    TurretShape& s = t.turret;
    if (s.form == "ball") {  // (as long as wide, and its guns inside)
      const float scale = picture_->world()->models.Unit(unit)->scale;
      float row = 0;
      for (size_t i = 2; i < old->place.size(); i += 2) row = std::max(row, Length(old->place[i].at - old->place[2].at) * scale);
      size.x = size.z = std::max({size.x, size.y, row * 1.3f + old->thick * 2.6f}), size.y = size.x * 0.85f;
    }
    if (s.length <= 0) s.length = size.z;
    if (s.width <= 0) s.width = size.x;
    if (s.height <= 0) {
      s.height = size.y / (1 + (s.ring > 0 ? s.ringHeight : 0));
      if (const float most = s.width * (s.form == "open" ? 1.0f : 0.72f); s.height > most && s.ring > 0 && v["ring_height"].kind != JsonValue::Number) s.height = std::max(most, size.y * 0.3f), s.ringHeight = size.y / s.height - 1;  // (a tower: the rest of it is its foot)
    }
    if (fresh && v["ahead"].kind != JsonValue::Number) {
      s.ahead = s.form == "ball" ? 0 : (old->low.z + old->high.z) * 0.5f;
      if (old->place.size() > 3 && v["length"].kind != JsonValue::Number) {  // (half of its barrels stays to be seen)
        const float scale = picture_->world()->models.Unit(unit)->scale, from = Dot(old->place[2].at - old->place[0].at, old->place[0].normal) * scale, to = Dot(old->place[3].at - old->place[0].at, old->place[0].normal) * scale;
        if (const float over = s.ahead + s.length * 0.5f - (from + (to - from) * 0.5f); over > 0 && to > from) {
          const float less = std::min(over, s.length * 0.35f);
          s.length -= less, s.ahead -= less * 0.5f;
        }
      }
    }
    if (fresh && v["lift"].kind != JsonValue::Number) s.lift = old->low.y + (s.ring > 0 ? s.ringHeight * s.height : 0);
  }
  if (fresh && t.turret.form == "closed" && t.turret.housing != "launcher" && old->place.size() > 2 && v["height"].kind != JsonValue::Number) {  // (its roof goes over its guns)
    const float scale = picture_->world()->models.Unit(unit)->scale;
    float top = -1e9f;
    for (size_t i = 2; i < old->place.size(); i += 2) top = std::max(top, (old->place[i].at.y - old->place[0].at.y) * (old->down ? -scale : scale) - t.turret.lift);
    const float needs = (top + old->thick * t.turret.housingSize * 0.75f) / std::max(1 - t.turret.tilt, 0.4f);
    t.turret.height = std::clamp(needs, t.turret.height, t.turret.height * 1.6f);
  }
  int weapon = 1;
  if (fresh) {
    t.thickness = old->thick, t.clear = old->reach, t.aim = old->down ? "down" : "", weapon = old->weapons[0];
    for (const OldTurret& o : olds)
      if (&o == old || (Asked(v["alike"], true) && o.Like(*old))) {
        const bool taken = std::any_of(parts.parts.begin(), parts.parts.end(), [&](const UnitPart& k) { return k.turret.length > 0 && std::any_of(k.points.begin(), k.points.end(), [&](const PaintPoint& q) { return q.starts && q.bone == o.place[0].bone; }); });
        if (taken && &o == old) return *why = "there is a new one on that turret already: id changes it, part_remove takes it off", false;
        if (!taken) t.points.insert(t.points.end(), o.place.begin(), o.place.end());
      }
    if (parts.parts.size() >= 499) return *why = "a unit has 500 parts at most", false;
    t.id = parts.next++;
    parts.parts.push_back(t);
  }
  // its barrels, a part of their own
  const auto gun = std::find_if(parts.parts.begin(), parts.parts.end(), [&](const UnitPart& k) { return k.inTurret == t.id; });
  const float grows = static_cast<float>(v["barrel_size"].NumberOr(0));
  if (grows > 0) {
    const std::vector<OldTurret> now = olds.empty() ? OldTurretsOf(unit) : olds;
    for (const OldTurret& o : now)
      if (o.place[0].bone == t.points[0].bone && o.thick > 0) t.thickness = o.thick * grows;
  }
  const bool wants = !t.turret.barrel.empty() && t.turret.barrel != "old" && t.points.size() > 2;
  UnitPart barrel = gun != parts.parts.end() ? *gun : UnitPart();
  if (gun != parts.parts.end()) weapon = gun->weapon;
  if (wants && (gun == parts.parts.end() || t.turret.barrel != before.turret.barrel)) {
    barrel.kit = t.kit, barrel.piece = t.turret.barrel, barrel.sections.clear(), barrel.weapon = weapon, barrel.inTurret = t.id, barrel.clear = t.clear, barrel.points.clear();
    for (size_t i = 0; i < t.points.size();) {  // (each place's, without its two joints)
      size_t end = i + 1;
      while (end < t.points.size() && !t.points[end].starts) ++end;
      for (size_t k = i + 2; k < end; ++k) barrel.points.push_back(t.points[k]), barrel.points.back().starts = barrel.points.size() % 2 == 1;
      i = end;
    }
  }
  barrel.thickness = t.thickness;
  if (wants && gun != parts.parts.end()) *gun = barrel;
  else if (wants) barrel.id = parts.next++, parts.parts.push_back(barrel);
  else if (gun != parts.parts.end()) parts.parts.erase(gun);
  *find(t.id) = t;
  if (!ChangeParts(unit, std::move(parts), again, why)) return false;
  *json = PartJson(unit, t, false);
  if (wants) json->insert(json->size() - 1, ",\"barrels_part\":" + std::to_string(barrel.id));
  return true;
}

std::vector<TurretGrip> MapCommands::PartGrips(const std::string& unit, uint32_t id) const {
  std::vector<TurretGrip> out;
  const auto made = there_ ? MadeOf(unit, id) : nullptr;
  if (!made || made->grips.empty()) return out;
  for (const render::World::Figure& f : picture_->world()->figures) {
    if (f.original || f.unit != unit) continue;
    const render::Model& model = *picture_->world()->models.Unit(unit);
    const size_t b = static_cast<size_t>(made->of.points[0].bone);
    const render::Quat heading{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)};
    for (TurretGrip g : made->grips) {
      if (b < f.pose.size()) {  // (as it is turned now)
        const render::FrameBone& n = f.pose[b];
        const render::Quat turn{n.orientation[0], n.orientation[1], n.orientation[2], n.orientation[3]}, back = Conjugate(model.bones[b].rotation);
        g.at = Vec3{n.position[0], n.position[1], n.position[2]} + Rotate(turn, Rotate(back, g.at - model.bones[b].position * model.scale)), g.along = Rotate(turn, Rotate(back, g.along));
      }
      g.at = f.position + Rotate(heading, g.at), g.along = Rotate(heading, g.along);
      out.push_back(g);
    }
    break;
  }
  return out;
}

float MapCommands::GripValue(const render::Camera& seen, const std::string& unit, uint32_t id, const std::string& grip, float start, std::pair<float, float> from, std::pair<float, float> to, float width, float height) const {
  for (const TurretGrip& g : PartGrips(unit, id)) {
    if (g.name != grip) continue;
    // where each pixel's ray comes nearest to the line it is dragged along
    auto along = [&](std::pair<float, float> pixel) {
      const render::Ray ray = seen.PixelRay(pixel.first, pixel.second, width, height);
      const Vec3 d = Normalize(ray.direction), w = ray.origin - g.at;
      const float k = Dot(d, g.along), under = 1 - k * k;
      return under < 0.01f ? 0.0f : (Dot(w, g.along) - k * Dot(w, d)) / under;
    };
    float v = start + (along(to) - along(from)) * g.per;
    const auto made = MadeOf(unit, id);
    if (made && made->of.tread.length > 0) {  // [treads]
      for (const auto& t : kTreadValues)
        if (grip == t.name) v = std::clamp(v, t.name == grip && t.low <= 0 && (grip == "length" || grip == "width" || grip == "height") ? 0.01f : t.low, t.high);
      return v;
    }
    for (const TurretValue& t : kTurretValues)
      if (grip == t.name) v = std::clamp(v, grip == "length" || grip == "width" || grip == "height" ? 0.01f : t.low, t.high);
    return v;
  }
  return start;
}

}  // namespace maptool
