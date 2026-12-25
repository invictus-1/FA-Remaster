// [unitparts] The part_ commands: plates, ready-made pieces and wires put on a unit (unit_parts.h), shown on it as one more mesh
// (World::figureParts), and kept for whoever builds its model: <work>/units/<ID>/<ID>_pieces.json and _pieces_mesh.json.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "../bp_reader.h"
#include "../machinery.h"
#include "../world.h"
#include "map_commands.h"
#include "picture_file.h"
#include "save_set.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

struct MapCommands::PartBench {
  std::shared_ptr<PartMaker> maker;
  std::map<uint32_t, std::shared_ptr<const MadePart>> made;
  std::shared_ptr<const void> now = std::make_shared<int>(0);  // (another one after every change)
  BoneTurns posed;
  float rolled = 0;  // [treads]
  std::vector<uint32_t> hides;  // [barrels] the unit's own triangles its parts are in place of (in order)
  std::vector<std::pair<size_t, MadePart::Wheel>> glows;  // [smalllights] bones of its parts whose lights shine by themselves
};

// [barrels] A model drawn without some of its triangles.
struct MapCommands::HiddenFaces {
  const render::Model* model = nullptr;
  std::shared_ptr<const PartMaker> maker;
  std::vector<uint32_t> hides;
  render::gfx::Buffer mine;
  std::vector<render::ModelLod> was;
};

namespace {

constexpr size_t kMostBones = 250;

std::string Number(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string Triple(Vec3 v) { return "[" + Number(v.x) + "," + Number(v.y) + "," + Number(v.z) + "]"; }
std::string YesNo(bool b) { return b ? "true" : "false"; }
bool Yes(const JsonValue& v, bool other) { return v.kind == JsonValue::Bool ? v.boolean : other; }
bool NullGiven(const JsonValue& v, const char* name) {
  return std::any_of(v.members.begin(), v.members.end(), [&](const auto& m) { return m.first == name && m.second.kind == JsonValue::Null; });
}
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Listed(const std::vector<std::string>& all, bool quoted = true) {
  std::string out;
  for (const std::string& s : all) out += (out.empty() ? "" : ",") + (quoted ? Quoted(s) : s);
  return "[" + out + "]";
}
int BoneOf(const render::Model& model, const std::string& name) {
  const std::string wanted = Lower(name);
  for (size_t i = 0; i < model.bones.size(); ++i)
    if (Lower(model.bones[i].name) == wanted) return static_cast<int>(i);
  return -1;
}
std::string BoneName(const render::Model& model, int bone) { return bone >= 0 && static_cast<size_t>(bone) < model.bones.size() ? model.bones[static_cast<size_t>(bone)].name : std::string(); }

// The values given, into a part; what is not given stays, null is the kit's own again.
bool Edit(const JsonValue& v, const render::Model* model, UnitPart* p, std::string* why) {
  auto text = [&v](const char* what, std::string* value) { *value = NullGiven(v, what) ? "" : v[what].StringOr(*value); };
  auto take = [&v](const char* what, float* value, float none) { *value = NullGiven(v, what) ? none : static_cast<float>(v[what].NumberOr(*value)); };
  take("size", &p->size, 1), take("width", &p->width, 0), take("height", &p->height, 0), take("thickness", &p->thickness, 0), take("turn", &p->turn, 0), take("lift", &p->lift, 0);
  take("gap", &p->gap, -1), take("slack", &p->slack, -1), take("stiff", &p->stiff, -1), take("sag", &p->sag, -1);
  p->columns = NullGiven(v, "columns") ? 1 : static_cast<int>(v["columns"].NumberOr(p->columns)), p->rows = NullGiven(v, "rows") ? 1 : static_cast<int>(v["rows"].NumberOr(p->rows));
  text("fill", &p->fill);
  p->count = NullGiven(v, "count") ? 0 : static_cast<int>(v["count"].NumberOr(p->count));
  p->mirror = Yes(v["mirror"], p->mirror);
  take("strength", &p->strength, -1), take("twist", &p->twist, 0), take("socket_size", &p->socketSize, 1), take("armor_size", &p->armorSize, 1), take("armor_length", &p->armorLength, 1);
  take("armor_turn", &p->armorTurn, 0), take("armor_gap", &p->armorGap, -9);
  p->strands = NullGiven(v, "strands") ? 1 : static_cast<int>(v["strands"].NumberOr(p->strands));
  take("detail", &p->detail, 0), take("length", &p->length, 0), take("spacing", &p->spacing, 0), take("bore", &p->bore, -1), take("clear", &p->clear, 0);
  text("layout", &p->layout), text("aim", &p->aim), text("bore_tone", &p->boreTone);
  p->keepOld = Yes(v["keep_old"], p->keepOld);
  p->alike = Yes(v["alike"], p->alike), p->with = Yes(v["with"], p->with);
  if (v["turret_shape"].kind == JsonValue::Object && !ReadTurret(v["turret_shape"], &p->turret, why)) return false;
  if (v["tread_shape"].kind == JsonValue::Object && !ReadTread(v["tread_shape"], &p->tread, why)) return false;
  if (v["wheel_shape"].kind == JsonValue::Object && !ReadWheel(v["wheel_shape"], &p->wheel, why)) return false;
  if (v["light_shape"].kind == JsonValue::Object && !ReadLight(v["light_shape"], &p->light, why)) return false;
  if (v["thruster_shape"].kind == JsonValue::Object && !ReadThruster(v["thruster_shape"], &p->thruster, why)) return false;  // [thrusters]
  if (v["wing_shape"].kind == JsonValue::Object && !ReadWing(v["wing_shape"], &p->wing, why)) return false;  // [wings]
  if (NullGiven(v, "sections")) p->sections.clear();
  else if (v["sections"].kind == JsonValue::Array && !ReadSections(v["sections"], &p->sections, why)) return false;
  text("tone", &p->tone), text("glow", &p->glow), text("socket", &p->socket), text("armor", &p->armor), text("armor_tone", &p->armorTone);
  if (!model) return true;
  if (NullGiven(v, "bone")) p->bone = -1;
  if (const std::string bone = v["bone"].StringOr(""); !bone.empty() && (p->bone = BoneOf(*model, bone)) < 0) return *why = "it has no bone \"" + bone + "\"", false;
  return true;
}

// What a file says, within what part_add takes: a file may say anything, and so many would be made.
void Within(UnitPart* p) { p->count = std::clamp(p->count, 0, 400), p->columns = std::clamp(p->columns, 1, 60), p->rows = std::clamp(p->rows, 1, 60), p->strands = std::clamp(p->strands, 1, 7); }

std::string ValuesJson(const UnitPart& p, const render::Model* model) {
  std::string out = "\"id\":" + std::to_string(p.id) + ",\"kit\":" + Quoted(p.kit) + ",\"piece\":" + Quoted(p.piece) + ",\"size\":" + Number(p.size);
  auto put = [&out](const char* name, float v, bool there) { out += there ? ",\"" + std::string(name) + "\":" + Number(v) : ""; };
  put("width", p.width, p.width > 0), put("height", p.height, p.height > 0), put("thickness", p.thickness, p.thickness > 0), put("turn", p.turn, p.turn != 0), put("lift", p.lift, p.lift != 0);
  put("count", static_cast<float>(p.count), p.count > 0), put("gap", p.gap, p.gap >= 0), put("slack", p.slack, p.slack >= 0), put("stiff", p.stiff, p.stiff >= 0), put("sag", p.sag, p.sag >= 0);
  put("strength", p.strength, p.strength >= 0), put("strands", static_cast<float>(p.strands), p.strands > 1), put("twist", p.twist, p.twist != 0), put("socket_size", p.socketSize, p.socketSize != 1);
  put("armor_size", p.armorSize, p.armorSize != 1), put("armor_length", p.armorLength, p.armorLength != 1), put("armor_turn", p.armorTurn, p.armorTurn != 0), put("armor_gap", p.armorGap, p.armorGap > -8);
  put("columns", static_cast<float>(p.columns), p.columns > 1), put("rows", static_cast<float>(p.rows), p.rows > 1);
  for (const auto& [name, value] : {std::pair{"fill", &p.fill}, std::pair{"tone", &p.tone}, std::pair{"glow", &p.glow}, std::pair{"socket", &p.socket}, std::pair{"armor", &p.armor}, std::pair{"armor_tone", &p.armorTone}})
    if (!value->empty()) out += ",\"" + std::string(name) + "\":" + Quoted(*value);
  put("detail", p.detail, p.detail > 0), put("length", p.length, p.length > 0), put("spacing", p.spacing, p.spacing > 0), put("bore", p.bore, p.bore >= 0), put("clear", p.clear, p.clear > 0), put("weapon", static_cast<float>(p.weapon), p.weapon > 0);
  for (const auto& [name, value] : {std::pair{"layout", &p.layout}, std::pair{"aim", &p.aim}, std::pair{"bore_tone", &p.boreTone}})
    if (!value->empty()) out += ",\"" + std::string(name) + "\":" + Quoted(*value);
  if (p.old) out += ",\"old\":true,\"alike\":" + YesNo(p.alike) + ",\"with\":" + YesNo(p.with);
  if (p.keepOld) out += ",\"keep_old\":true";
  if (p.turret.length > 0) out += ",\"turret_shape\":" + TurretJson(p.turret);
  if (p.tread.length > 0) out += ",\"tread_shape\":" + TreadJson(p.tread);
  if (p.wheel.radius > 0) out += ",\"wheel_shape\":" + WheelJson(p.wheel);
  if (p.light.height >= 0) out += ",\"light_shape\":" + LightJson(p.light);
  if (!p.thruster.sections.empty()) out += ",\"thruster_shape\":" + ThrusterJson(p.thruster);
  if (!p.wing.plan.empty()) out += ",\"wing_shape\":" + WingJson(p.wing);
  if (p.inTurret) out += ",\"in_turret\":" + std::to_string(p.inTurret);
  if (!p.sections.empty()) out += ",\"sections\":" + SectionsJson(p.sections);
  if (model && p.bone >= 0) out += ",\"bone\":" + Quoted(BoneName(*model, p.bone));
  return out + ",\"mirror\":" + YesNo(p.mirror);
}

bool WriteFile(const std::string& file, const std::string& text, std::string* why) {
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(file).parent_path(), error);
  {
    std::ofstream out(std::filesystem::path(file + ".new"), std::ios::binary);
    out << text;
    out.close();
    if (!out) return *why = file + " could not be written", false;
  }
  std::filesystem::rename(file + ".new", file, error);
  return error ? (*why = file + " could not be written", false) : true;
}

// A place of the model at rest (world units) where it is now: on a figure, as it is posed.
Vec3 Now(const render::World::Figure& f, const render::Model& model, int bone, Vec3 at) {
  const size_t b = static_cast<size_t>(bone);
  if (b < f.pose.size() && b < model.bones.size()) {
    const render::FrameBone& n = f.pose[b];
    const render::ModelBone& rest = model.bones[b];
    at = Vec3{n.position[0], n.position[1], n.position[2]} + Rotate(render::Quat{n.orientation[0], n.orientation[1], n.orientation[2], n.orientation[3]}, Rotate(Conjugate(rest.rotation), at - rest.position * model.scale));
  }
  return f.position + Rotate(render::Quat{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}, at);
}

const render::World::Figure* Standing(const render::World& world, const std::string& unit) {
  for (const render::World::Figure& f : world.figures)
    if (!f.original && f.unit == unit) return &f;
  return nullptr;
}

std::vector<std::vector<Vec3>> LinesOf(const MadePart& made, const render::World::Figure& f, const render::Model& model) {
  std::vector<std::vector<Vec3>> out;
  size_t wire = 0;
  for (const std::vector<PaintPoint>& line : made.lines) {
    out.emplace_back();
    if (!line.empty() && line.front().bone != line.back().bone && wire < made.wires.size()) {  // (one that moves)
      for (Vec3 p : PosedWire(made.wires[wire++], model, f.pose, 49, nullptr)) out.back().push_back(f.position + Rotate(render::Quat{0, std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}, p));
      continue;
    }
    for (const PaintPoint& p : line) out.back().push_back(Now(f, model, p.bone, p.at * model.scale));
  }
  return out;
}

}  // namespace

const std::vector<Kit>& MapCommands::Kits() {
  if (!kits_) {
    kitsWrong_.clear();
    kits_ = std::make_shared<const std::vector<Kit>>(ReadKits(*vfs_, &kitsWrong_));
    for (const std::string& w : kitsWrong_) std::fprintf(stderr, "moho64map: parts: %s\n", w.c_str());
  }
  return *kits_;
}

const Kit* MapCommands::KitOf(const std::string& name) {
  for (const Kit& k : Kits())
    if (k.name == Lower(name)) return &k;
  return nullptr;
}

std::string MapCommands::FactionOf(const std::string& unit) const {
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
  return Lower(bp["General"]["FactionName"].StringOr(""));
}

std::vector<Turret> MapCommands::TurretsOf(const std::string& unit) const {
  const render::Model* model = picture_->world()->models.Unit(unit);
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
  std::vector<Turret> out;
  for (const render::BpValue& w : bp["Weapon"].items) {
    Turret t;
    t.yaw = Lower(w["TurretBoneYaw"].StringOr("")), t.pitch = Lower(w["TurretBonePitch"].StringOr(""));
    if (BoneOf(*model, t.yaw) < 0) t.yaw.clear();
    if (BoneOf(*model, t.pitch) < 0) t.pitch.clear();
    if (t.yaw.empty() && t.pitch.empty()) continue;
    // (a turret's bone rests where the middle of its range is)
    const float yaw = std::min(static_cast<float>(w["TurretYawRange"].NumberOr(0)), 180.0f), pitch = static_cast<float>(w["TurretPitch"].NumberOr(0)), by = static_cast<float>(w["TurretPitchRange"].NumberOr(0));
    if (!t.yaw.empty()) t.yawFrom = -yaw, t.yawTo = yaw;
    if (!t.pitch.empty()) t.pitchFrom = std::max(pitch - by, -90.0f), t.pitchTo = std::min(pitch + by, 90.0f);
    t.steep = w["RangeCategory"].StringOr("") == "UWRC_AntiAir" || w["BallisticArc"].StringOr("") == "RULEUBA_HighArc" || w["WeaponCategory"].StringOr("") == "Anti Air";
    const auto same = std::find_if(out.begin(), out.end(), [&](const Turret& o) { return o.yaw == t.yaw && o.pitch == t.pitch; });
    if (same == out.end()) out.push_back(t);
    else same->steep = same->steep || t.steep, same->yawFrom = std::min(same->yawFrom, t.yawFrom), same->yawTo = std::max(same->yawTo, t.yawTo), same->pitchFrom = std::min(same->pitchFrom, t.pitchFrom), same->pitchTo = std::max(same->pitchTo, t.pitchTo);
  }
  return out;
}

// [barrels] The weapons' old barrels, as the unit has them: each weapon with a muzzle that something round lies behind.
std::vector<MapCommands::WeaponBarrels> MapCommands::BarrelsOf(const std::string& unit) {
  std::vector<WeaponBarrels> out;
  const render::Model* model = picture_->world()->models.Unit(unit);
  PartBench* bench = BenchOf(unit);
  render::BpValue bp;
  if (const auto text = vfs_->ReadFile(picture_->world()->models.UnitBlueprintPath(unit))) render::ReadBlueprintFile(*text, &bp);
  if (!bench) return out;
  auto under = [&](int bone, int root) {
    for (int at = bone, k = 0; at >= 0 && k < 300; at = model->bones[static_cast<size_t>(at)].parent, ++k)
      if (at == root) return true;
    return false;
  };
  struct Muzzle {
    int bone, moving, fixed;
  };
  std::vector<std::vector<Muzzle>> all;
  std::vector<Vec3> places;
  const float near = Length(model->boundsMax - model->boundsMin) * 0.004f;
  for (const render::BpValue& w : bp["Weapon"].items) {
    all.emplace_back();
    const int pitch = BoneOf(*model, w["TurretBonePitch"].StringOr(""));
    for (const render::BpValue& rack : w["RackBones"].items) {
      const int held = BoneOf(*model, rack["RackBone"].StringOr(""));
      for (const render::BpValue& m : rack["MuzzleBones"].items) {
        const int bone = BoneOf(*model, m.StringOr(""));
        if (bone < 0) continue;
        const Vec3 at = model->bones[static_cast<size_t>(bone)].position;
        if (std::any_of(all.back().begin(), all.back().end(), [&](const Muzzle& o) { return Length(model->bones[static_cast<size_t>(o.bone)].position - at) < near; })) continue;
        const int moving = held >= 0 && w["RackRecoilDistance"].NumberOr(0) != 0 ? held : pitch >= 0 && under(bone, pitch) ? pitch : pitch >= 0 && model->bones[static_cast<size_t>(bone)].parent >= 0 ? model->bones[static_cast<size_t>(bone)].parent : held >= 0 ? held : bone;  // (a second gun its script turns: what holds its muzzle)
        all.back().push_back({bone, moving, pitch >= 0 && under(moving, pitch) ? pitch : moving});
        places.push_back(at);
      }
    }
  }
  for (size_t i = 0; i < all.size(); ++i) {
    WeaponBarrels b;
    const render::BpValue& w = bp["Weapon"].items[i];
    b.number = static_cast<int>(i) + 1, b.name = w["DisplayName"].StringOr(w["Label"].StringOr(""));
    for (const Muzzle& m : all[i]) {
      const render::ModelBone& bone = model->bones[static_cast<size_t>(m.bone)];
      const Vec3 along = Rotate(bone.rotation, Vec3{0, 0, 1});
      float room = 1e9f;
      for (Vec3 p : places) {
        const Vec3 to = p - bone.position, off = to - along * Dot(to, along);
        if (Length(to) > near && Length(off) > near) room = std::min(room, Length(off) * model->scale * 0.5f);
      }
      const OldBarrel old = bench->maker->Old(m.bone, m.fixed, m.moving, room);
      if (old.found) b.barrels.push_back(old), b.muzzles.push_back(bone.name);
    }
    if (b.barrels.empty()) continue;
    // (a weapon's are alike: the middle one's size for all, so that one with something in its way comes out right too)
    std::vector<float> longs, thicks;
    for (const OldBarrel& o : b.barrels) longs.push_back(o.length), thicks.push_back(o.thick);
    std::sort(longs.begin(), longs.end()), std::sort(thicks.begin(), thicks.end());
    for (OldBarrel& o : b.barrels) o.length = longs[longs.size() / 2], o.thick = thicks[thicks.size() / 2], o.base.at = o.end.at - o.end.normal * (o.length / model->scale);
    out.push_back(std::move(b));
  }
  return out;
}

// Before a frame's passes: the units that stand there drawn without what their parts are in place of. Levels with the same textures are drawn as the finest.
void MapCommands::HideFaces(render::gfx::Device& device) {
  render::World& world = *picture_->world();
  for (const auto& [unit, bench] : benches_) {
    const render::Model* model = world.models.Unit(unit);
    if (!bench || !bench->maker || !model->ok) continue;
    const std::vector<uint32_t> hides = partsHidden_ || !Standing(world, unit) ? std::vector<uint32_t>() : bench->hides;
    std::shared_ptr<HiddenFaces>& now = hiddenFaces_[unit];
    if (!now || now->model != model || now->maker != bench->maker) now = std::make_shared<HiddenFaces>(), now->model = model, now->maker = bench->maker;
    if (hides == now->hides) continue;
    std::vector<render::ModelLod>& lods = const_cast<render::Model*>(model)->lods;
    if (!lods.empty() && lods[0].fine && !lods[0].vertices) {  // ([meshstream] its finest level first: what is kept and shared below is that one's)
      lods[0].fine->wanted.store(true, std::memory_order_relaxed);
      continue;
    }
    world.rays.Forget(*model);
    auto shape = [](const render::ModelLod& from, render::ModelLod* to) { to->vertices = from.vertices, to->indices = from.indices, to->indexCount = from.indexCount, to->vertexCount = from.vertexCount, to->indexBytes = from.indexBytes; };
    for (size_t i = 0; i < now->was.size() && i < lods.size(); ++i) shape(now->was[i], &lods[i]);
    if (now->mine) device.Destroy(now->mine);
    now->mine = {}, now->was.clear(), now->hides = hides;
    if (!hides.empty() && !lods.empty()) {
      const std::vector<uint32_t>& corners = now->maker->Surface()->corners;
      std::vector<uint32_t> left;
      for (size_t t = 0, h = 0; t * 3 + 2 < corners.size(); ++t) {
        if (h < hides.size() && hides[h] == t) ++h;
        else left.insert(left.end(), corners.begin() + static_cast<ptrdiff_t>(t * 3), corners.begin() + static_cast<ptrdiff_t>(t * 3 + 3));
      }
      render::gfx::BufferDesc d;
      d.kind = render::gfx::BufferKind::Index, d.stride = 4, d.size = static_cast<uint32_t>(left.size() * 4), d.data = left.data();
      now->mine = left.empty() ? render::gfx::Buffer() : device.CreateBuffer(d);
      if (now->mine) {
        now->was = lods;
        for (size_t i = 0; i < lods.size(); ++i) {
          if (i && (lods[i].albedo.id != lods[0].albedo.id || lods[i].specular.id != lods[0].specular.id)) continue;
          shape(now->was[0], &lods[i]);
          lods[i].indices = now->mine, lods[i].indexCount = static_cast<uint32_t>(left.size()), lods[i].indexBytes = 4;
        }
      }
    }
    world.meshes.ModelsRenewed();
  }
}

// [oldparts] The unit's own faces that are still drawn and seen, each with how sharp it is, as a share of what is enough.
std::vector<MapCommands::ShownFace> MapCommands::OldFacesOf(const std::string& unit) {
  std::vector<ShownFace> out;
  PartBench* bench = BenchOf(unit);
  const render::Model* model = picture_->world()->models.Unit(unit);
  int width = 0, height = 0, mips = 0;
  if (!bench || model->lods.empty()) return out;
  if (const auto was = hiddenFaces_.find(unit); !picture_->world()->textures.Size(model->lods[0].albedo, &width, &height, &mips) && was != hiddenFaces_.end()) width = height = 0;
  if (const auto skin = skins_.find(unit); skin != skins_.end() && skin->second->Sheet(PaintSheet::Color)) width = skin->second->Sheet(PaintSheet::Color)->Width() / skin->second->Finer(PaintSheet::Color), height = skin->second->Sheet(PaintSheet::Color)->Height() / skin->second->Finer(PaintSheet::Color);  // (its own texture's)
  if (width <= 0) width = height = 1024;
  const auto skin = skins_.find(unit);
  const PaintSheet* sheet = skin == skins_.end() ? nullptr : skin->second->Sheet(PaintSheet::Color);
  for (const OldFace& f : bench->maker->OldFaces(bench->hides, width, height)) {
    if (!f.seen) continue;
    ShownFace one{f, f.sharp < 1 ? 1 : f.sharp / oldEnough_, false};  // (all of it on one pixel: a plain colour)
    if (sheet && !sheet->Second() && !sheet->Picture(PaintSheet::Color).empty()) {
      auto wrap = [](float v, int size) { return std::clamp(static_cast<int>((v - std::floor(v)) * static_cast<float>(size)), 0, size - 1); };
      const size_t at = (static_cast<size_t>(wrap(f.v, sheet->Height())) * static_cast<size_t>(sheet->Width()) + static_cast<size_t>(wrap(f.u, sheet->Width()))) * 4 + 3;
      one.painted = at < sheet->Picture(PaintSheet::Color).size() && sheet->Picture(PaintSheet::Color)[at] >= 128;
    }
    out.push_back(one);
  }
  return out;
}

std::string MapCommands::OldJson(const std::string& unit, size_t most) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const UnitBodies& bodies = BenchOf(unit)->maker->Bodies();
  const render::UnitSurface& s = *BenchOf(unit)->maker->Surface();
  struct Sum {
    float area = 0, sharp = 0, best = 0;
    uint32_t largest = 0;
  };
  std::map<int, Sum> sums;
  float all = 0, left = 0, blurred = 0, ours = 0;
  for (const ShownFace& f : OldFacesOf(unit)) {
    all += f.face.area;
    if (f.painted) {
      ours += f.face.area;
      continue;
    }
    left += f.face.area, blurred += f.share < 1 ? f.face.area : 0;
    if (f.share >= 1) continue;
    Sum& b = sums[bodies.Of(f.face.triangle)];
    b.area += f.face.area, b.sharp += f.face.area * f.face.sharp;
    if (f.face.area > b.best) b.best = f.face.area, b.largest = f.face.triangle;
  }
  for (const UnitPart& p : PartsOf(unit)->parts)  // (the new parts, all of their surface)
    if (const auto made = MadeOf(unit, p.id); made && !partsHidden_)
      for (const auto& t : made->triangles) {
        const float area = Length(Cross(made->corners[t[1]].at - made->corners[t[0]].at, made->corners[t[2]].at - made->corners[t[0]].at)) * 0.5f;
        all += area, ours += area;
      }
  // the worst first: how much of it there is and how far it is from sharp
  std::vector<std::pair<float, int>> order;
  for (const auto& [body, sum] : sums) order.emplace_back(-sum.area * (1 - std::min(sum.sharp / sum.area / oldEnough_, 1.0f)), body);
  std::sort(order.begin(), order.end());
  std::vector<std::string> worst;
  all = std::max(all, 1e-9f);
  for (const auto& [by, body] : order) {
    if (worst.size() >= most) break;
    const UnitBody& b = bodies.All()[static_cast<size_t>(body)];
    const Sum& sum = sums[body];
    const uint32_t* c = &s.corners[sum.largest * 3];
    const Vec3 out = Normalize(s.normals[c[0]] + s.normals[c[1]] + s.normals[c[2]]);
    worst.push_back("{\"place\":" + Triple((s.points[c[0]] + s.points[c[1]] + s.points[c[2]]) * (1.0f / 3)) + ",\"outward\":" + Triple(out) + ",\"bone\":" + Quoted(BoneName(*model, b.bone)) + ",\"share\":" + Number(std::round(sum.area / all * 1000) / 1000) + ",\"sharp\":" + Number(std::round(sum.sharp / sum.area)) +
                    ",\"size\":" + Triple(b.high - b.low) + "}");
  }
  auto share = [all](float v) { return Number(std::round(v / all * 1000) / 1000); };
  return "{\"unit\":" + Quoted(unit) + ",\"old\":" + share(left) + ",\"blurred\":" + share(blurred) + ",\"ours\":" + share(ours) + ",\"enough\":" + Number(oldEnough_) + ",\"old_parts\":" + std::to_string(sums.size()) + ",\"worst\":" + Listed(worst, false) + "}";
}

// What of a unit is not drawn: a click goes through it.
std::vector<uint32_t> MapCommands::HiddenOf(const std::string& unit) const {
  const auto at = benches_.find(unit);
  return at == benches_.end() || !at->second || partsHidden_ ? std::vector<uint32_t>() : at->second->hides;
}

MapCommands::PartBench* MapCommands::BenchOf(const std::string& unit) {
  const auto surface = picture_->world()->models.Surface(unit);
  const render::Model* model = picture_->world()->models.Unit(unit);
  if (!surface || !model->ok) return nullptr;
  std::shared_ptr<PartBench>& bench = benches_[unit];
  if (!bench) bench = std::make_shared<PartBench>();
  if (!bench->maker || bench->maker->Surface() != surface) {  // (another map: the unit was read again)
    bench->maker = std::make_shared<PartMaker>(surface, *model);
    bench->maker->turrets = TurretsOf(unit);
    bench->maker->treadsRun = TreadsRun(unit);
    bench->made.clear();
    bench->now = std::make_shared<int>(0);
  }
  return bench.get();
}

const PartMaker& MapCommands::PartMakerOf(const std::string& unit) { return *BenchOf(unit)->maker; }

std::shared_ptr<const MadePart> MapCommands::MakePart(const std::string& unit, const UnitPart& part, bool rough, std::string* why) {
  PartBench* bench = BenchOf(unit);
  if (!bench) return *why = "nothing can be put on the model of " + unit, nullptr;
  if (const auto at = bench->made.find(part.id); !rough && at != bench->made.end() && at->second->of == part) return at->second;
  const Kit* kit = KitOf(part.kit);
  if (!kit) return *why = "there is no kit \"" + part.kit + "\"; part_kits gives them", nullptr;
  std::shared_ptr<const MadePart> made = bench->maker->Make(*kit, part, rough, why);
  if (!made || rough) return made;
  // a wire across a turret that turns all round would be wound up
  const render::Model* model = picture_->world()->models.Unit(unit);
  if (!made->wires.empty()) {
    const std::vector<Turret>& turrets = bench->maker->turrets;
    auto under = [&](int bone, int turret) {
      for (int at = bone, k = 0; at >= 0 && static_cast<size_t>(at) < model->bones.size() && k < 300; at = model->bones[static_cast<size_t>(at)].parent, ++k)
        if (at == turret) return true;
      return false;
    };
    for (const MadePart::Wire& w : made->wires)
      for (const Turret& t : turrets)
        if (const int bone = BoneOf(*model, t.yaw); bone >= 0 && t.yawTo - t.yawFrom >= 340 && under(w.from, bone) != under(w.to, bone))
          return *why = "the turret " + BoneName(*model, bone) + " turns all round: a wire from it to the rest would be wound up. Both ends on the turret, or both off it", nullptr;
  }
  bench->made[part.id] = made;
  return made;
}

std::shared_ptr<const MadePart> MapCommands::MadeOf(const std::string& unit, uint32_t id) const {
  const auto bench = benches_.find(unit);
  if (bench == benches_.end() || !bench->second) return nullptr;
  const auto at = bench->second->made.find(id);
  return at == bench->second->made.end() ? nullptr : at->second;
}

bool MapCommands::ChangeParts(const std::string& unit, UnitParts parts, bool again, std::string* why) {
  std::shared_ptr<const UnitParts> was = PartsOf(unit);
  if (parts == *was) return true;
  size_t bones = picture_->world()->models.Unit(unit)->bones.size(), triangles = 0;
  for (const UnitPart& p : parts.parts) {
    const auto made = MakePart(unit, p, false, why);
    if (!made) return false;
    for (const MadePart::Wire& w : made->wires) bones += static_cast<size_t>(w.links);
    bones += made->wheels.size();
    triangles += made->triangles.size();
  }
  if (bones > kMostBones) return *why = "that would be " + std::to_string(bones) + " bones, and a model has " + std::to_string(kMostBones) + " at most: fewer wheels, or fewer and shorter wires between parts that move", false;
  if (triangles > 2000000) return *why = "two million triangles are the most", false;
  if (again && !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit) was = undo_.back().unitPartsBefore, undo_.pop_back();
  Change change{"unit_parts", ground_.layers, ground_.layers, {}, {}, {}, {}, {}, {}, {}, unit};
  change.unitPartsBefore = was, change.unitPartsAfter = std::make_shared<const UnitParts>(std::move(parts));
  partsHidden_ = false;
  const std::shared_ptr<const UnitParts> after = change.unitPartsAfter;
  Remember(std::move(change));
  PutParts(unit, after);
  return true;
}

void MapCommands::PutParts(const std::string& unit, const std::shared_ptr<const UnitParts>& parts) {
  parts_[unit] = parts;
  if (PartBench* bench = BenchOf(unit)) bench->now = std::make_shared<int>(0);
}

// Once a frame: the units that stand there wear their parts, posed as they are.
void MapCommands::ShowParts() {
  if (!there_ || parts_.empty()) return;
  DriveOn();
  render::World& world = *picture_->world();
  for (const auto& [unit, parts] : parts_) {
    const auto shown = world.figureParts.find(unit);
    const bool there = shown != world.figureParts.end() && shown->second.model.ok;
    if (((partsHidden_ || parts->parts.empty()) && oldShown_ != unit) || !Standing(world, unit)) {
      if (there) world.SetFigureParts(unit, nullptr, {}, {}, {}, {}, {});
      if (const auto b = benches_.find(unit); parts->parts.empty() && b != benches_.end() && b->second) b->second->hides.clear();
      continue;
    }
    PartBench* bench = BenchOf(unit);
    if (!bench) continue;
    const render::Model* model = world.models.Unit(unit);
    const BoneTurns pose = PoseOf(unit);
    const bool fresh = !there || shown->second.of != bench->now;
    if (fresh) {
      std::vector<render::ScmVertex> vertices;
      std::vector<uint32_t> indices, colors, materials;
      std::vector<render::ModelBone> bones = model->bones;
      std::vector<KitRole> roles;
      std::vector<std::array<uint32_t, 3>> corners;
      std::vector<size_t> roleOf;  // a vertex's
      std::set<uint32_t> hides;
      render::World::FigureBelts belts;  // [treads]
      const UnitPart* belt = nullptr;
      if (parts->parts.empty() || partsHidden_) bench->hides.clear();
      for (const UnitPart& p : partsHidden_ ? std::vector<UnitPart>() : parts->parts) {
        std::string why;
        const auto made = MakePart(unit, p, false, &why);
        if (!made) {
          std::fprintf(stderr, "moho64map: parts: %s: %s\n", unit.c_str(), why.c_str());
          continue;
        }
        hides.insert(made->hides.begin(), made->hides.end());
        std::vector<int> links;
        for (const MadePart::Wire& w : made->wires) {
          links.push_back(static_cast<int>(bones.size()));
          for (const render::ModelBone& b : LinkBones(w, "link")) bones.push_back(b);
        }
        const int wheels = static_cast<int>(bones.size());
        for (const MadePart::Wheel& w : made->wheels) bones.push_back({"wheel", w.bone, w.at, {}});
        if (!belt && p.tread.length > 0) belt = &*std::find_if(parts->parts.begin(), parts->parts.end(), [&](const UnitPart& k) { return k.id == p.id; });
        std::map<std::pair<uint32_t, size_t>, uint32_t> known;  // (a corner between two roles: one for each)
        for (size_t t = 0; t < made->triangles.size(); ++t) {
          if (made->corners[made->triangles[t][0]].belt.side) {  // (its links are counted here: its sheet says where they lie)
            for (uint32_t c : made->triangles[t]) {
              const MadePart::Corner& k = made->corners[c];
              const Vec3 place = k.at * (1 / model->scale);
              render::ScmVertex s = {};
              for (int i = 0; i < 3; ++i) s.position[i] = (&place.x)[i], s.normal[i] = (&k.normal.x)[i], s.tangent[i] = (&k.belt.along.x)[i], s.binormal[i] = (&k.belt.over.x)[i];
              s.uv0[0] = s.uv1[0] = k.belt.links, s.uv0[1] = s.uv1[1] = (k.belt.side == 1 ? 0.951f : 0.901f) + 0.048f * k.belt.across;
              s.bones[0] = static_cast<uint8_t>(k.bone);
              belts.indices.push_back(static_cast<uint32_t>(belts.vertices.size())), belts.vertices.push_back(s);
            }
            continue;
          }
          const KitRole& role = made->roles[made->role[t]];
          const size_t r = static_cast<size_t>(std::find(roles.begin(), roles.end(), role) - roles.begin());
          if (r == roles.size()) roles.push_back(role);
          for (uint32_t c : made->triangles[t]) {
            const auto [at, first] = known.try_emplace({c, r}, static_cast<uint32_t>(vertices.size()));
            if (first) {
              const MadePart::Corner& k = made->corners[c];
              const Vec3 place = k.at * (1 / model->scale), side = Normalize(Cross(k.normal, std::fabs(k.normal.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0})), other = Cross(k.normal, side);
              const int bone = k.bone >= MadePart::kWheel ? wheels + k.bone - MadePart::kWheel : k.bone >= MadePart::kLink ? links[static_cast<size_t>(k.bone - MadePart::kLink) / 64] + (k.bone - MadePart::kLink) % 64 : k.bone;
              render::ScmVertex s = {};
              for (int i = 0; i < 3; ++i) s.position[i] = (&place.x)[i], s.normal[i] = (&k.normal.x)[i], s.tangent[i] = (&side.x)[i], s.binormal[i] = (&other.x)[i];
              s.bones[0] = static_cast<uint8_t>(bone);
              vertices.push_back(s), roleOf.push_back(r);
            }
            indices.push_back(at->second);
          }
        }
      }
      if (!partsHidden_) bench->hides.assign(hides.begin(), hides.end());
      if (oldShown_ == unit) {  // [oldparts] its own faces, coloured by how sharp their texture is
        const render::UnitSurface& s = *bench->maker->Surface();
        const float off = Length(model->boundsMax - model->boundsMin) * 0.0006f;
        for (const ShownFace& f : OldFacesOf(unit)) {
          const size_t color = f.painted ? 5 : f.share < 0.25f ? 0 : f.share < 0.5f ? 1 : f.share < 0.75f ? 2 : f.share < 1 ? 3 : 4;
          static const float colors[6][3] = {{0.9f, 0.05f, 0.05f}, {0.95f, 0.4f, 0.05f}, {0.9f, 0.8f, 0.1f}, {0.5f, 0.75f, 0.15f}, {0.1f, 0.6f, 0.2f}, {0.25f, 0.4f, 0.75f}};
          KitRole role;
          role.name = "old", role.roughness = 0.8f, role.metal = 0, role.glow = 0.12f, std::copy(colors[color], colors[color] + 3, role.color);
          const size_t r = static_cast<size_t>(std::find(roles.begin(), roles.end(), role) - roles.begin());
          if (r == roles.size()) roles.push_back(role);
          for (size_t k = 0; k < 3; ++k) {
            const uint32_t c = s.corners[f.face.triangle * 3 + k];
            const Vec3 place = s.points[c] + s.normals[c] * off;
            render::ScmVertex v = {};
            for (int i = 0; i < 3; ++i) v.position[i] = (&place.x)[i], v.normal[i] = (&s.normals[c].x)[i], v.tangent[i] = (&s.tangents[c].x)[i], v.binormal[i] = (&s.binormals[c].x)[i];
            v.bones[0] = s.bones[c];
            indices.push_back(static_cast<uint32_t>(vertices.size())), vertices.push_back(v), roleOf.push_back(r);
          }
        }
      }
      for (size_t i = 0; i < vertices.size(); ++i) {
        vertices[i].uv0[0] = vertices[i].uv1[0] = (static_cast<float>(roleOf[i]) + 0.5f) / static_cast<float>(roles.size());
        vertices[i].uv0[1] = vertices[i].uv1[1] = 0.5f;
      }
      auto texel = [](float r, float g, float b, float a) {
        uint32_t out = 0;
        const float all[4] = {r, g, b, a};
        for (int i = 0; i < 4; ++i) out |= static_cast<uint32_t>(std::lround(std::clamp(all[i], 0.0f, 1.0f) * 255)) << (8 * i);
        return out;
      };
      for (const KitRole& r : roles) colors.push_back(texel(r.color[0], r.color[1], r.color[2], 1)), materials.push_back(texel(r.metal, r.roughness, r.glow, r.army ? 1.0f : 0.0f));
      if (belt) {
        belts.sheet = BeltSheet(unit, *belt);
        for (render::ScmVertex& s : belts.vertices) s.uv0[0] = s.uv1[0] = s.uv0[0] / static_cast<float>(belts_[unit].links);
      }
      // [smalllights] lights that shine by themselves, each group on its bone
      bench->glows.clear();
      const size_t count = bones.size();
      size_t at = model->bones.size();
      for (const UnitPart& p : partsHidden_ ? std::vector<UnitPart>() : parts->parts)
        if (const auto made = MadeOf(unit, p.id)) {
          for (const MadePart::Wire& w : made->wires) at += static_cast<size_t>(w.links);
          for (const MadePart::Wheel& w : made->wheels) {
            if (w.period > 0) bench->glows.push_back({at, w});
            ++at;
          }
        }
      world.SetFigureParts(unit, bench->now, vertices, indices, std::move(bones), colors, materials, belt ? &belts : nullptr);
      if (render::World::FigureParts& worn = world.figureParts[unit]; !bench->glows.empty() && worn.model.ok) {
        const auto spec = std::make_shared<render::MachinerySpec>();
        spec->glows = true, spec->simBones = count, worn.model.machinery = spec, worn.glows.assign(count, 1.0f);
      } else worn.glows.clear();
    }
    if (const auto run = belts_.find(unit); run != belts_.end())  // [treads] (so many of its links have passed)
      for (int i = 0; i < 2; ++i) {
        const double passed = driven_[i] / run->second.linkLength / run->second.links;
        world.figureParts[unit].treads[i] = static_cast<float>(passed - std::floor(passed));
      }
    if (!bench->glows.empty()) {  // [smalllights] (as machinery.cpp's Pulse)
      const double now = lightsAt_ >= 0 ? lightsAt_ : std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      std::vector<float>& glows = world.figureParts[unit].glows;
      for (const auto& [bone, g] : bench->glows) {
        const double turns = now / static_cast<double>(g.period) + static_cast<double>(g.phase);
        const float u = static_cast<float>(turns - std::floor(turns)), wave = g.beat ? (u < 0.15f ? u / 0.15f : 1 - (u - 0.15f) / 0.85f) : 0.5f - 0.5f * std::cos(u * 6.2831853f);
        if (bone < glows.size()) glows[bone] = g.low + (1 - g.low) * wave;
      }
    }
    const float rolled = static_cast<float>(drivenAlong_);
    if (!fresh && pose == bench->posed && rolled == bench->rolled) continue;
    bench->posed = pose, bench->rolled = rolled;
    std::vector<render::FrameBone> all = Posed(*model, pose);
    if (all.empty() && (rolled != 0 || !bench->glows.empty())) all = Posed(*model, {{"-", {}}});  // (as it rests)
    if (!all.empty())
      for (const UnitPart& p : parts->parts)
        if (const auto made = MadeOf(unit, p.id)) {
          std::vector<render::FrameBone> more;
          const std::vector<render::FrameBone> body(all.begin(), all.begin() + static_cast<ptrdiff_t>(model->bones.size()));
          for (const MadePart::Wire& w : made->wires)
            for (const render::FrameBone& b : PosedLinks(w, *model, body)) more.push_back(b);
          for (const MadePart::Wheel& w : made->wheels) more.push_back(RolledWheel(w, *model, body, rolled));
          for (render::FrameBone& b : more) b.bone = static_cast<uint32_t>(all.size()), all.push_back(b);
        }
    world.figureParts[unit].pose = std::move(all);
  }
}

std::string MapCommands::PartJson(const std::string& unit, const UnitPart& p, bool points) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const Kit* kit = KitOf(p.kit);
  const KitPiece* piece = kit ? kit->Piece(p.piece) : nullptr;
  std::string out = "{" + ValuesJson(p, model) + (piece ? ",\"kind\":" + Quoted(piece->kind) : "");
  if (points) {
    std::vector<std::string> all;
    for (const PaintPoint& at : p.points) all.push_back("{\"bone\":" + Quoted(BoneName(*model, at.bone)) + ",\"at\":" + Triple(at.at) + ",\"normal\":" + Triple(at.normal) + (at.starts ? ",\"starts\":true}" : "}"));
    return out + ",\"points\":" + Listed(all, false) + "}";
  }
  out += ",\"points\":" + std::to_string(p.points.size()) + ",\"on\":" + Quoted(BoneName(*model, p.bone >= 0 ? p.bone : p.points.front().bone));
  if (const auto made = MadeOf(unit, p.id)) {
    out += ",\"triangles\":" + std::to_string(made->triangles.size()) + ",\"pieces\":" + std::to_string(made->pieces);
    if (piece && piece->kind == "barrel") {  // (as it is: a list to change and give back)
      out += ",\"long\":" + Number(made->length) + ",\"thick\":" + Number(made->thick) + ",\"hides\":" + std::to_string(made->hides.size()) + (p.sections.empty() ? ",\"sections\":" + SectionsJson(piece->sections) : "");
    } else if (made->length > 0) out += ",\"to\":" + Quoted(BoneName(*model, p.bone >= 0 ? p.bone : p.points.back().bone)) + ",\"length\":" + Number(made->length) + (p.slack < 0 ? ",\"slack\":" + Number(made->slack) : "") + ",\"moves\":" + YesNo(!made->wires.empty());
    if (!made->notes.empty()) out += ",\"notes\":" + Listed(made->notes);
  }
  return out + "}";
}

std::string MapCommands::PartsJson(const std::string& unit) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const auto surface = picture_->world()->models.Surface(unit);
  const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  std::vector<std::string> all;
  size_t triangles = 0, links = 0;
  for (const UnitPart& p : PartsOf(unit)->parts) {
    all.push_back(PartJson(unit, p, false));
    if (const auto made = MadeOf(unit, p.id)) {
      triangles += made->triangles.size();
      for (const MadePart::Wire& w : made->wires) links += static_cast<size_t>(w.links);
    }
  }
  return "{\"unit\":" + Quoted(unit) + ",\"faction\":" + Quoted(FactionOf(unit)) + ",\"size\":{\"wide\":" + Number(size.x) + ",\"high\":" + Number(size.y) + ",\"long\":" + Number(size.z) + "},\"triangles\":" + std::to_string(surface ? surface->corners.size() / 3 : 0) +
         ",\"parts_triangles\":" + std::to_string(triangles) + ",\"bones\":" + std::to_string(model->bones.size()) + ",\"wire_bones\":" + std::to_string(links) + ",\"shown\":" + YesNo(!partsHidden_) + ",\"unsaved\":" + YesNo(PartsUnsaved(unit)) + (LeftOut(unit).empty() ? "" : ",\"left_out\":" + Quoted(LeftOut(unit))) +
         ",\"parts\":" + Listed(all, false) + "}";
}

std::string MapCommands::PiecesFile(const std::string& unit, const char* what) const {
  std::string id = unit;
  for (char& c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return work_ + "/units/" + id + "/" + id + "_pieces" + what;
}

bool MapCommands::ReadParts(const std::string& unit, std::string* why) {
  if (parts_.contains(unit)) return true;
  std::ifstream in(std::filesystem::path(PiecesFile(unit, ".json")), std::ios::binary);
  if (!in) return !FileThere(PiecesFile(unit, ".json")) || (*why = HeldNow(PiecesFile(unit, ".json")), false);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const render::Model* model = picture_->world()->models.Unit(unit);
  JsonValue v;
  if (!render::ReadJson(text, &v, why)) return *why = PiecesFile(unit, ".json") + " cannot be read: " + *why, false;
  const auto parts = std::make_shared<UnitParts>();
  int left = 0;
  auto three = [](const JsonValue& t) { return Vec3{static_cast<float>(t.items[0].number), static_cast<float>(t.items[1].number), static_cast<float>(t.items[2].number)}; };
  for (const JsonValue& one : v["parts"].items) {
    UnitPart p;
    std::string wrong;
    p.weapon = static_cast<int>(one["weapon"].NumberOr(0)), p.old = Yes(one["old"], false), p.inTurret = static_cast<uint32_t>(one["in_turret"].NumberOr(0));
    p.id = static_cast<uint32_t>(one["id"].NumberOr(0)), p.kit = one["kit"].StringOr(""), p.piece = one["piece"].StringOr("");
    bool whole = Edit(one, model, &p, &wrong);
    Within(&p);
    for (const JsonValue& at : one["points"].items) {
      const int bone = BoneOf(*model, at["bone"].StringOr(""));
      if (bone < 0 || at["at"].items.size() < 3 || at["normal"].items.size() < 3) whole = false, wrong = "it has no bone " + at["bone"].StringOr("") + " any more";
      else p.points.push_back({bone, three(at["at"]), three(at["normal"]), Yes(at["starts"], false)});
    }
    if (whole && !p.points.empty()) whole = MakePart(unit, p, false, &wrong) != nullptr;
    if (!whole || p.points.empty()) ++left, std::fprintf(stderr, "moho64map: parts: %s, part %u left out: %s\n", unit.c_str(), p.id, wrong.c_str());
    else parts->next = std::max(parts->next, p.id + 1), parts->parts.push_back(std::move(p));
  }
  if (left) leftOut_[PiecesFile(unit, ".json")] = left;
  partsSaved_[unit] = parts;
  PutParts(unit, parts);
  return true;
}

bool MapCommands::SaveParts(const std::string& unit, std::string* why, std::string* json) {
  const render::Model* model = picture_->world()->models.Unit(unit);
  const std::shared_ptr<const UnitParts> parts = PartsOf(unit);
  std::string recipe, mesh, wires, tones;
  std::map<std::string, bool> told;
  size_t triangles = 0;
  std::vector<std::string> bones;
  std::set<uint32_t> hides;
  std::string coarser, remade, rolling, strip, still, glows;
  const UnitPart* belted = nullptr;
  for (const UnitPart& p : parts->parts) {
    recipe += (recipe.empty() ? "\n  " : ",\n  ") + PartJson(unit, p, true);
    const auto made = MakePart(unit, p, false, why);
    if (!made) return false;
    for (const KitRole& r : made->roles)
      if (told.try_emplace(p.kit + "/" + r.name, true).second)
        tones += (tones.empty() ? "\n  " : ",\n  ") + Quoted(p.kit + "/" + r.name) + ":{\"color\":[" + Number(r.color[0]) + "," + Number(r.color[1]) + "," + Number(r.color[2]) + "],\"roughness\":" + Number(r.roughness) + ",\"metal\":" + Number(r.metal) + ",\"glow\":" + Number(r.glow) +
                 ",\"army\":" + YesNo(r.army) + "}";
    std::vector<std::string> names;
    for (size_t w = 0; w < made->wires.size(); ++w) {
      const MadePart::Wire& wire = made->wires[w];
      const std::string name = "wire" + std::to_string(p.id) + (w ? "b" : "");
      names.push_back(name);
      std::vector<std::string> links;
      for (const render::ModelBone& b : LinkBones(wire, name)) {
        links.push_back(b.name);
        bones.push_back("{\"name\":" + Quoted(b.name) + ",\"parent\":" + Quoted(BoneName(*model, wire.from)) + ",\"at\":" + Triple(b.position) + ",\"turn\":[" + Number(b.rotation.x) + "," + Number(b.rotation.y) + "," + Number(b.rotation.z) + "," + Number(b.rotation.w) + "]}");
      }
      wires += (wires.empty() ? "\n  " : ",\n  ") + std::string("{\"name\":") + Quoted(name) + ",\"from\":" + Quoted(BoneName(*model, wire.from)) + ",\"from_at\":" + Triple(wire.rest.a) + ",\"from_way\":" + Triple(wire.rest.wayA) + ",\"to\":" + Quoted(BoneName(*model, wire.to)) +
               ",\"to_at\":" + Triple(wire.rest.b) + ",\"to_way\":" + Triple(wire.rest.wayB) + ",\"side\":" + Triple(wire.rest.side) + ",\"length\":" + Number(wire.length) + ",\"sag\":" + Number(wire.sag) + ",\"bones\":" + Listed(links) + "}";
    }
    // (in whole pieces of one bone each, so that a modeller's program takes each as an object of its own)
    auto pieces = [&](const MadePart& from, std::string* mesh, const std::string& more) {
    const MadePart* made = &from;
    std::map<std::pair<int, int>, std::vector<size_t>> byBone;  // (a belt that runs: one of its own for each side)
    for (size_t t = 0; t < made->triangles.size(); ++t) byBone[{made->corners[made->triangles[t][0]].bone, made->corners[made->triangles[t][0]].belt.side}].push_back(t);
    for (const auto& [where, list] : byBone) {
      const int bone = where.first, belt = where.second;
      std::string at, normals, faces, roles, bodies, places;
      std::map<uint32_t, uint32_t> like;
      std::map<uint32_t, size_t> known;
      for (size_t t : list) {
        std::string face;
        for (uint32_t c : made->triangles[t]) {
          const auto [k, first] = known.try_emplace(c, known.size());
          if (first) at += (at.empty() ? "" : ",") + Triple(made->corners[c].at * (1 / model->scale)), normals += (normals.empty() ? "" : ",") + Triple(made->corners[c].normal);
          if (first && belt) places += (places.empty() ? "[" : ",[") + Number(made->corners[c].belt.links) + "," + Number(made->corners[c].belt.across) + "]";
          face += (face.empty() ? "" : ",") + std::to_string(k->second);
        }
        faces += (faces.empty() ? "[" : ",[") + face + "]", roles += (roles.empty() ? "" : ",") + Quoted(made->roles[made->role[t]].name);
        if (const uint32_t b = made->body[t]; b < made->like.size()) bodies += (bodies.empty() ? "" : ",") + std::to_string(b), like[b] = made->like[b];
      }
      std::string alike;
      for (const auto& [b, l] : like) alike += (alike.empty() ? "\"" : ",\"") + std::to_string(b) + "\":" + std::to_string(l);
      if (more.empty()) triangles += list.size();
      const std::string on = bone >= MadePart::kWheel ? (made->wheels[static_cast<size_t>(bone - MadePart::kWheel)].period > 0 ? "light" : "wheel") + std::to_string(p.id) + "_" + std::to_string(bone - MadePart::kWheel + 1) : bone >= MadePart::kLink ? names[static_cast<size_t>(bone - MadePart::kLink) / 64] + "_" + std::to_string((bone - MadePart::kLink) % 64 + 1) : BoneName(*model, bone);
      *mesh += (mesh->empty() ? "\n  " : ",\n  ") + std::string("{\"part\":") + std::to_string(p.id) + ",\"kit\":" + Quoted(p.kit) + ",\"piece\":" + Quoted(p.piece) + ",\"bone\":" + Quoted(on) + ",\"points\":[" + at + "],\"normals\":[" + normals + "],\"faces\":[" + faces +
              "],\"roles\":[" + roles + "]" + (bodies.empty() ? "" : ",\"bodies\":[" + bodies + "],\"like\":{" + alike + "}") + (belt ? ",\"belt\":" + std::to_string(belt) + ",\"links\":[" + places + "]" : "") + more + "}";
    }
    };
    for (size_t w = 0; w < made->wheels.size(); ++w) {  // [treads] (as <ID>_machinery.json has them)
      const MadePart::Wheel& g = made->wheels[w];
      if (g.period <= 0) continue;
      // [smalllights] (a bone that does not move, and its glow)
      const std::string name = Quoted("light" + std::to_string(p.id) + "_" + std::to_string(w + 1));
      still += (still.empty() ? "\n  " : ",\n  ") + std::string("{\"bone\":") + name + ",\"parent\":" + Quoted(BoneName(*model, g.bone)) + ",\"head\":" + Triple(g.at) + "}";
      glows += (glows.empty() ? "\n  " : ",\n  ") + std::string("{\"bone\":") + name + ",\"period\":" + Number(g.period) + ",\"phase\":" + Number(g.phase) + ",\"low\":" + Number(g.low) + ",\"ease\":" + (g.beat ? "\"beat\"" : "\"sine\"") + "}";
    }
    for (size_t w = 0; w < made->wheels.size(); ++w)
      if (made->wheels[w].period <= 0)
      rolling += (rolling.empty() ? "\n  " : ",\n  ") + std::string("{\"bone\":") + Quoted("wheel" + std::to_string(p.id) + "_" + std::to_string(w + 1)) + ",\"parent\":" + Quoted(BoneName(*model, made->wheels[w].bone)) + ",\"head\":" + Triple(made->wheels[w].at) +
                 ",\"mode\":\"wheel\",\"axis\":[" + (made->wheels[w].way < 0 ? "-1" : "1") + ",0,0],\"radius\":" + Number(made->wheels[w].radius) + "}";
    if (!belted && p.tread.length > 0) belted = &p;
    if (p.old && p.piece == "same") {  // (the unit's own shape is not written down: which of its triangles, and their tone)
      std::string list;
      for (uint32_t t : made->hides) list += (list.empty() ? "" : ",") + std::to_string(t);
      remade += (remade.empty() ? "{\"part\":" : ",{\"part\":") + std::to_string(p.id) + ",\"kit\":" + Quoted(p.kit) + ",\"role\":" + Quoted(made->roles.empty() ? "" : made->roles[0].name) + ",\"triangles\":[" + list + "]}";
      continue;
    }
    hides.insert(made->hides.begin(), made->hides.end());
    pieces(*made, &mesh, "");
    if (const Kit* kit = KitOf(p.kit); kit && kit->Piece(p.piece) && (kit->Piece(p.piece)->kind == "barrel" || kit->Piece(p.piece)->kind == "turret" || kit->Piece(p.piece)->kind == "tread" || kit->Piece(p.piece)->kind == "wheel" || kit->Piece(p.piece)->kind == "light" || kit->Piece(p.piece)->kind == "thruster" || kit->Piece(p.piece)->kind == "wing"))  // [barrels] its coarser levels
      for (int level = 1; level <= 3; ++level) {
        PartMaker& maker = *BenchOf(unit)->maker;
        maker.level = level;
        const auto less = maker.Make(*kit, p, false, why);
        maker.level = 0;
        if (!less) return false;
        pieces(*less, &coarser, ",\"level\":" + std::to_string(level));
      }
  }
  SaveSet files;  // (the recipe, the mesh and the tread's pictures: all of them or none)
  if (belted && !SaveStrip(unit, *belted, &files, &strip, why)) return false;
  std::string gone;
  for (uint32_t t : hides) gone += (gone.empty() ? "" : ",") + std::to_string(t);
  std::string whole;
  if (!KeepWhole(PiecesFile(unit, ".json"), {PiecesFile(unit, "_mesh.json")}, &whole, why)) return false;
  const std::string recipeFile = PiecesFile(unit, ".json"), meshFile = PiecesFile(unit, "_mesh.json");
  if (!files.Add(recipeFile, "{\"unit\":" + Quoted(unit) + ",\"scale\":" + Number(model->scale) + ",\"note\":\"points in the model's own units, at rest; sizes in world units: divide by scale\",\"parts\":[" + recipe + "\n]}\n")) return *why = recipeFile + " could not be written", false;
  if (!files.Add(meshFile, "{\"unit\":" + Quoted(unit) + ",\"scale\":" + Number(model->scale) + ",\"note\":\"all in the model's own units and axes, at rest; bones: the wires' links, to go after the unit's own; wires: for <ID>_machinery.json; roles: kit/role; bodies: a face's plate or barrel, like: those with the same number are the same shape; hides: triangles of the unit's finest mesh, from 0, that a part is in place of; remade: those that keep their shape and get a tone of ours in place of the old texture; levels: the coarser ones, of what has any\",\"roles\":{" + tones + "},\"bones\":" +
                                                     Listed(bones, false) + ",\"wires\":[" + wires + "],\"hides\":[" + gone + "],\"remade\":[" + remade + "],\"wheels\":[" + rolling + "]" + (glows.empty() ? "" : ",\"light_bones\":[" + still + "],\"glow\":[" + glows + "]") + (strip.empty() ? "" : ",\"tread\":" + strip) + ",\"levels\":[" + coarser + "],\"pieces\":[" + mesh + "\n]}\n"))
    return *why = meshFile + " could not be written", false;
  if (!files.Place(why)) return *why = "the parts could not be written: " + *why, false;
  files.Keep();
  partsSaved_[unit] = parts;
  *json = "{\"saved\":" + Quoted(PiecesFile(unit, ".json")) + whole + ",\"mesh\":" + Quoted(PiecesFile(unit, "_mesh.json")) + ",\"parts\":" + std::to_string(parts->parts.size()) + ",\"triangles\":" + std::to_string(triangles) + ",\"wire_bones\":" + std::to_string(bones.size()) + "}";
  return true;
}

// Where a part is put: pixels of a picture or of the window, or places on the model. A wire's are its stops alone, a row's its whole path.
bool MapCommands::PartPlaces(const JsonValue& v, const std::string& unit, bool wire, std::vector<PaintPoint>* points, std::string* why) const {
  const auto surface = picture_->world()->models.Surface(unit);
  const render::Model* model = picture_->world()->models.Unit(unit);
  if (!surface) return *why = "nothing can be put on the model of " + unit, false;
  points->clear();
  if (!v["places"].items.empty()) {
    const std::string side = Lower(v["from"].StringOr("outside"));
    const std::vector<std::string> sides = {"nearest", "outside", "front", "back", "left", "right", "above", "below"};
    if (std::find(sides.begin(), sides.end(), side) == sides.end()) return *why = "from is nearest, outside, front, back, left, right, above or below", false;
    for (const JsonValue& at : v["places"].items) {
      PaintPoint point;
      if (!PlaceOn(*surface, {static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number), static_cast<float>(at.items[2].number)}, side, &point))
        return *why = "nothing of " + unit + " is at " + Number(at.items[0].number) + ", " + Number(at.items[1].number) + ", " + Number(at.items[2].number), false;
      point.starts = points->empty();
      points->push_back(point);
    }
  } else {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    const JsonValue& window = v["window"];
    const bool own = window.items.size() == 3;
    std::vector<std::pair<float, float>> pixels;
    for (const JsonValue& at : v["pixels"].items) pixels.emplace_back(static_cast<float>(at.items[0].number), static_cast<float>(at.items[1].number));
    if (pixels.empty()) return *why = "pixels of the last view_shot, or places on the model, are needed", false;
    if (!own && (which >= shots_.size() || shotMap_ != ground_.map)) return *why = "there is no such picture of this map: view_shot first", false;
    const float across = own ? static_cast<float>(window.items[0].number) : static_cast<float>(shotWidth_), down = own ? static_cast<float>(window.items[1].number) : static_cast<float>(shotHeight_);
    if (!PaintPath(own ? camera : shots_[which].camera, pixels, across, down, unit, wire ? "fill" : "line", points, why)) return false;
  }
  if (wire && points->size() > 24) return *why = "a wire has 24 places at most", false;
  if (!wire) *points = Simpler(*points, Length(model->boundsMax - model->boundsMin) * 0.0005f);
  return true;
}

bool MapCommands::EditPart(const JsonValue& v, const std::string& unit, UnitPart* p, std::string* why) const { return Edit(v, picture_->world()->models.Unit(unit), p, why); }

const std::map<std::string, UnitPart>& MapCommands::PartStyles() {
  if (partStyles_) return *partStyles_;
  partStyles_ = std::make_shared<std::map<std::string, UnitPart>>();
  const std::string file = work_ + "/units/part_styles.json";
  int left = 0;  // (KeepStyle puts the whole file aside before it writes one without them)
  std::ifstream in(std::filesystem::path(file), std::ios::binary);
  if (!in && FileThere(file)) {  // (held by another program: none for now, read again the next time)
    static const std::map<std::string, UnitPart> none;
    partStyles_ = nullptr;
    return none;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  JsonValue v;
  std::string why;
  if (!text.empty() && !render::ReadJson(text, &v, &why))
    ++left, std::fprintf(stderr, "moho64map: %s cannot be read, so no style of yours is known: %s\n", file.c_str(), why.c_str());
  else
    for (const auto& [name, one] : v["styles"].members) {
      UnitPart p;
      p.kit = one["kit"].StringOr(""), p.piece = one["piece"].StringOr("");
      if (Edit(one, nullptr, &p, &why)) Within(&p), (*partStyles_)[name] = p;
      else ++left, std::fprintf(stderr, "moho64map: the style \"%s\" is left out: %s\n", name.c_str(), why.c_str());
    }
  if (left) leftOut_[file] = left;
  return *partStyles_;
}

bool MapCommands::KeepStyle(const std::string& name, const UnitPart* part, std::string* why) {
  std::map<std::string, UnitPart> styles = PartStyles();
  if (!partStyles_) return *why = HeldNow(work_ + "/units/part_styles.json"), false;
  if (!part && !styles.erase(name)) return *why = "there is no style \"" + name + "\"; part_kits gives them", false;
  if (part) {
    UnitPart p = *part;  // (what it looks like, not where it is)
    p.id = 0, p.points.clear(), p.bone = -1, p.count = p.sections.empty() ? 0 : p.count, p.mirror = false;
    p.weapon = 0, p.clear = 0, p.keepOld = false, p.inTurret = 0;
    styles[name] = p;
  }
  std::string all, aside;
  if (!KeepWhole(work_ + "/units/part_styles.json", {}, &aside, why)) return false;
  for (const auto& [n, p] : styles) all += (all.empty() ? "\n  " : ",\n  ") + Quoted(n) + ":{" + ValuesJson(p, nullptr) + "}";
  if (!WriteFile(work_ + "/units/part_styles.json", "{\"styles\":{" + all + "\n}}\n", why)) return false;
  *partStyles_ = std::move(styles);
  return true;
}

bool MapCommands::NewPart(const JsonValue& v, const std::string& unit, UnitPart* p, bool* wire, std::string* why) {
  std::string kits;
  for (const Kit& k : Kits()) kits += (kits.empty() ? "" : ", ") + k.name;
  if (kits.empty()) return *why = "there are no kits: they come with --unit-library", false;
  if (const std::string style = v["style"].StringOr(""); !style.empty()) {
    const auto at = PartStyles().find(style);
    if (at == PartStyles().end()) return *why = "there is no style \"" + style + "\"; part_kits gives them", false;
    *p = at->second;
  }
  p->kit = Lower(v["kit"].StringOr(p->kit));
  if (p->kit.empty()) p->kit = FactionOf(unit);
  const Kit* kit = KitOf(p->kit);
  if (!kit) return *why = "there is no kit for \"" + p->kit + "\"; kit is one of: " + kits, false;
  p->piece = v["piece"].StringOr(p->piece);
  const KitPiece* piece = kit->Piece(p->piece);
  std::string names;
  for (const KitPiece& k : kit->pieces) names += (names.empty() ? "" : ", ") + k.name;
  if (!piece) return *why = "piece is one of: " + names, false;
  if (piece->kind == "turret") return *why = "part_turret puts a turret in place", false;
  if (piece->kind == "tread" || piece->kind == "wheel") return *why = "part_" + piece->kind + " puts a " + piece->kind + " in place", false;
  if (piece->kind == "light" && p->light.height < 0) p->light = piece->light;  // [smalllights]
  if (piece->kind == "thruster" && p->thruster.sections.empty()) p->thruster = piece->thruster;  // [thrusters]
  if (piece->kind == "wing" && p->wing.plan.empty()) p->wing = piece->wing;  // [wings]
  *wire = piece->kind == "wire" || piece->kind == "barrel" || piece->kind == "thruster" || piece->kind == "wing";  // (places, no path)
  return Edit(v, picture_->world()->models.Unit(unit), p, why);
}

std::vector<std::vector<Vec3>> MapCommands::PartLinesOf(const std::string& unit, uint32_t id) const {
  const auto made = there_ ? MadeOf(unit, id) : nullptr;
  const render::World::Figure* f = made ? Standing(*picture_->world(), unit) : nullptr;
  return f ? LinesOf(*made, *f, *picture_->world()->models.Unit(unit)) : std::vector<std::vector<Vec3>>();
}

std::vector<Vec3> MapCommands::PartHandles(const std::string& unit, uint32_t id) const {
  std::vector<Vec3> out;
  const std::shared_ptr<const UnitParts> parts = PartsOf(unit);
  const UnitPart* p = there_ ? parts->Part(id) : nullptr;
  const render::World::Figure* f = p ? Standing(*picture_->world(), unit) : nullptr;
  if (!f) return out;
  const render::Model* model = picture_->world()->models.Unit(unit);
  for (const PaintPoint& at : p->points) out.push_back(Now(*f, *model, p->bone >= 0 ? p->bone : at.bone, at.at * model->scale));
  return out;
}

MapCommands::OldSeen MapCommands::OldPartSeen(const std::string& unit, Vec3 place, bool alike, bool mirror, bool with) {
  const render::World::Figure* f = there_ ? Standing(*picture_->world(), unit) : nullptr;
  PartBench* bench = f ? BenchOf(unit) : nullptr;
  if (!bench) return {};
  const auto& surface = bench->maker->Surface();
  OldKept& k = oldKept_;
  if (k.of != surface || k.place.x != place.x || k.place.y != place.y || k.place.z != place.z || k.part.alike != alike || k.part.mirror != mirror || k.part.with != with) {
    k = {surface, {}, place, {}};
    k.part.old = true, k.part.piece = "same", k.part.alike = alike, k.part.mirror = mirror, k.part.with = with;
    PaintPoint at;
    if (PlaceOn(*surface, place, "nearest", &at)) k.part.points = {at}, k.lines = bench->maker->OldLines(k.part);
  }
  if (k.part.points.empty()) return {};
  const render::Model* model = picture_->world()->models.Unit(unit);
  const PaintPoint& p = k.part.points[0];
  auto now = [&](int bone, Vec3 at) { return Now(*f, *model, bone, at * model->scale); };
  OldSeen out;
  out.there = true, out.at = now(p.bone, p.at), out.outward = Normalize(now(p.bone, p.at + Normalize(p.normal)) - out.at);
  for (const auto& line : k.lines) {
    out.lines.emplace_back();
    for (const PaintPoint& q : line) out.lines.back().push_back(now(q.bone, q.at));
  }
  return out;
}

std::vector<std::vector<Vec3>> MapCommands::PartPreview(const std::string& unit, const JsonValue& values, const std::vector<std::pair<float, float>>& pixels, float width, float height) {
  const render::World::Figure* f = there_ ? Standing(*picture_->world(), unit) : nullptr;
  UnitPart p;
  bool wire = false;
  std::string why;
  if (!f || pixels.empty() || !NewPart(values, unit, &p, &wire, &why) || !PaintPath(camera, pixels, width, height, unit, wire || !p.fill.empty() ? "fill" : "line", &p.points, &why)) return {};
  if (!wire && p.fill.empty()) p.points = Simpler(p.points, Length(picture_->world()->models.Unit(unit)->boundsMax - picture_->world()->models.Unit(unit)->boundsMin) * 0.0005f);
  if (wire && KitOf(p.kit)->Piece(p.piece)->kind == "wire" && p.points.size() == 1) {  // (its first end alone: the socket's place)
    if (const KitPiece* piece = KitOf(p.kit)->Piece(p.piece); piece->socket.empty()) return {};
    else p.piece = piece->socket;
  }
  const auto made = MakePart(unit, p, true, &why);
  return made ? LinesOf(*made, *f, *picture_->world()->models.Unit(unit)) : std::vector<std::vector<Vec3>>();
}

uint32_t MapCommands::PartUnder(const render::Ray& ray, const std::string& unit) const {
  const render::World::Figure* f = partsHidden_ ? nullptr : Standing(*picture_->world(), unit);
  if (!f) return 0;
  const render::Model* model = picture_->world()->models.Unit(unit);
  const render::Quat back{0, -std::sin(f->heading * 0.5f), 0, std::cos(f->heading * 0.5f)};
  const Vec3 from = Rotate(back, ray.origin - f->position), along = Rotate(back, Normalize(ray.direction));
  HullPoint h;
  float best = HullUnder(ray, unit, &h) ? Length(h.at - ray.origin) : 1e9f;
  uint32_t found = 0;
  for (const UnitPart& p : PartsOf(unit)->parts) {
    const auto made = MadeOf(unit, p.id);
    if (!made) continue;
    const std::vector<Vec3> at = PosedCorners(*made, *model, f->pose);
    for (const auto& t : made->triangles) {
      const Vec3 ab = at[t[1]] - at[t[0]], ac = at[t[2]] - at[t[0]], n = Cross(along, ac), to = from - at[t[0]], q = Cross(to, ab);
      const float d = Dot(ab, n);
      if (std::fabs(d) < 1e-14f) continue;
      const float u = Dot(to, n) / d, w = Dot(along, q) / d, away = Dot(ac, q) / d;
      if (u >= 0 && w >= 0 && u + w <= 1 && away > 0 && away < best) best = away, found = p.id;
    }
  }
  return found;
}

bool MapCommands::DoParts(const std::string& name, const JsonValue& v) {
  if (!name.starts_with("part_")) return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  std::string why, json;
  if (name == "part_kits") {
    if (Yes(v["reload"], false)) {
      kits_.reset();
      for (auto& [unit, bench] : benches_)
        if (bench) bench->made.clear(), bench->now = std::make_shared<int>(0);
    }
    std::vector<std::string> all;
    const std::string only = Lower(v["kit"].StringOr(""));
    auto sheet = [&](const Kit& k) -> std::string {  // (its pieces in their order, five in a row, on dark grey)
      if (!Yes(v["picture"], false) || k.pieces.empty()) return "";
      constexpr size_t kEach = 200, kRow = 5;
      const size_t wide = kEach * std::min(k.pieces.size(), kRow), high = kEach * ((k.pieces.size() + kRow - 1) / kRow);
      std::vector<uint32_t> all(wide * high, 0xff2a2d33);
      const float army[3] = {0.15f, 0.35f, 0.9f};
      for (size_t i = 0; i < k.pieces.size(); ++i) {
        const std::vector<uint8_t> one = PiecePicture(k, k.pieces[i], kEach, kEach, army);
        for (size_t p = 0; p < kEach * kEach; ++p) {
          const uint32_t a = one[p * 4 + 3], ground[3] = {0x2a, 0x2d, 0x33};
          uint32_t to = 0xff;
          for (size_t c = 0; c < 3; ++c) to = to << 8 | (one[p * 4 + c] * a + ground[c] * (255 - a)) / 255;
          all[((i / kRow) * kEach + p / kEach) * wide + (i % kRow) * kEach + p % kEach] = to;
        }
      }
      std::error_code error;
      std::filesystem::create_directories(work_ + "/units", error);
      const std::string file = work_ + "/units/parts_" + k.name + ".png";
      return WritePicture(file, all, static_cast<int>(wide), static_cast<int>(high), &why) ? ",\"picture\":" + Quoted(file) : "";
    };
    for (const Kit& k : Kits()) {
      if (!only.empty() && k.name != only) continue;
      std::vector<std::string> roles, pieces;
      for (const KitRole& r : k.roles) roles.push_back(r.name);
      for (const KitPiece& p : k.pieces)
        pieces.push_back("{\"piece\":" + Quoted(p.name) + ",\"title\":" + Quoted(p.title) + ",\"kind\":" + Quoted(p.kind) + ",\"tone\":" + Quoted(k.roles[static_cast<size_t>(p.role)].name) + ",\"wide\":" + Number(p.size[0]) + ",\"high\":" + Number(p.size[1]) + ",\"thick\":" + Number(p.size[2]) +
                         (p.kind == "wire" ? ",\"stiff\":" + Number(p.stiff) + ",\"sag\":" + Number(p.sag) + ",\"socket\":" + Quoted(p.socket) + ",\"armor\":" + Quoted(p.armor) : "") + "}");
      all.push_back("{\"kit\":" + Quoted(k.name) + ",\"title\":" + Quoted(k.title) + ",\"tones\":" + Listed(roles) + ",\"pieces\":" + Listed(pieces, false) + sheet(k) + "}");
    }
    std::string styles;
    for (const auto& [n, p] : PartStyles()) styles += (styles.empty() ? "" : ",") + Quoted(n) + ":{" + ValuesJson(p, nullptr) + "}";
    return done("{\"kits\":" + Listed(all, false) + ",\"styles\":{" + styles + "}" + (kitsWrong_.empty() ? "" : ",\"wrong\":" + Listed(kitsWrong_)) + "}");
  }
  if (name == "part_show") return partsHidden_ = !Yes(v["on"], true), done("{\"shown\":" + YesNo(!partsHidden_) + "}");
  const std::string unit = Lower(v["unit"].StringOr(unitShown_));
  render::ModelCache& models = picture_->world()->models;
  if (unit.empty()) return failed("no unit is shown: unit_show first");
  if (unit.size() > 32 || unit.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos || !models.Unit(unit)->ok) return failed("there is no unit \"" + unit + "\"");
  if (!BenchOf(unit)) return failed("nothing can be put on the model of " + unit);
  if (!ReadParts(unit, &why)) return failed(why);
  const render::Model* model = models.Unit(unit);
  if (name == "part_list") return done(PartsJson(unit));
  if (name == "part_save") return SaveParts(unit, &why, &json) ? done(json) : failed(why);
  if (name == "part_barrels") {
    std::vector<std::string> all;
    for (const WeaponBarrels& w : BarrelsOf(unit)) {
      std::vector<std::string> each;
      for (size_t i = 0; i < w.barrels.size(); ++i) {
        const OldBarrel& b = w.barrels[i];
        each.push_back("{\"muzzle\":" + Quoted(w.muzzles[i]) + ",\"long\":" + Number(b.length) + ",\"thick\":" + Number(b.thick) + ",\"on\":" + Quoted(BoneName(*model, b.base.bone)) + ",\"moves\":" + Quoted(BoneName(*model, b.end.bone)) + ",\"begins\":" + Triple(b.base.at) + ",\"ends\":" + Triple(b.end.at) + "}");
      }
      all.push_back("{\"weapon\":" + std::to_string(w.number) + ",\"name\":" + Quoted(w.name) + ",\"barrels\":" + Listed(each, false) + "}");
    }
    return done("{\"unit\":" + Quoted(unit) + ",\"weapons\":" + Listed(all, false) + "}");
  }
  if (name == "part_turrets" || name == "part_turret" || name == "part_fitting") return DoTurret(name, v, unit, &json, &why) ? done(json) : failed(why);
  if (name == "part_treads" || name == "part_tread" || name == "part_wheel" || name == "part_drive") return DoTread(name, v, unit, &json, &why) ? done(json) : failed(why);
  if (name == "part_light") return DoLight(v, unit, &json, &why) ? done(json) : failed(why);
  if (name == "part_thrusters" || name == "part_thruster" || name == "part_thruster_section") return DoThruster(name, v, unit, &json, &why) ? done(json) : failed(why);  // [thrusters]
  if (name == "part_flame") return DoFlame(v, unit, &json, &why) ? done(json) : failed(why);  // [flames]
  if (name == "part_wing") return DoWing(v, unit, &json, &why) ? done(json) : failed(why);  // [wings]
  if (name == "part_old") {  // [oldparts]
    oldEnough_ = static_cast<float>(v["enough"].NumberOr(oldEnough_));
    if (v["show"].kind == JsonValue::Bool) oldShown_ = v["show"].boolean ? unit : "";
    PutParts(unit, PartsOf(unit));
    return done(OldJson(unit, static_cast<size_t>(v["most"].NumberOr(12))));
  }
  if (name == "part_at") {
    const size_t which = static_cast<size_t>(v["picture"].NumberOr(1)) - 1;
    if (which >= shots_.size() || shotMap_ != ground_.map) return failed("there is no such picture of this map: view_shot first");
    const render::Ray ray = shots_[which].camera.PixelRay(static_cast<float>(v["pixel_x"].number), static_cast<float>(v["pixel_y"].number), static_cast<float>(shotWidth_), static_cast<float>(shotHeight_));
    HullPoint h;
    const bool hit = HullUnder(ray, unit, &h) && h.number >= 0;
    return done("{\"part\":" + std::to_string(PartUnder(ray, unit)) + ",\"surface\":" + (hit ? "{\"bone\":" + Quoted(h.bone) + ",\"place\":" + Triple(h.on) + "}" : "null") + "}");
  }
  if (name == "part_check") {
    std::vector<std::shared_ptr<const MadePart>> made;
    for (const UnitPart& p : PartsOf(unit)->parts)
      if (auto m = MadeOf(unit, p.id)) made.push_back(std::move(m));
    const std::vector<Turret>& turrets = BenchOf(unit)->maker->turrets;
    const std::vector<PartTrouble> found = CheckParts(made, *models.Surface(unit), *model, turrets);
    const render::World::Figure* f = Standing(*picture_->world(), unit);
    auto turned = [](const BoneTurns& pose) {
      std::string all;
      for (const auto& [bone, t] : pose) all += (all.empty() ? "" : ",") + Quoted(bone) + ":{\"turn\":" + Number(t.first) + ",\"tilt\":" + Number(t.second) + "}";
      return "{" + all + "}";
    };
    std::vector<std::string> all, checked;
    for (const PartTrouble& t : found) {
      const render::Quat turn{0, f ? std::sin(f->heading * 0.5f) : 0, 0, f ? std::cos(f->heading * 0.5f) : 1};
      all.push_back("{\"part\":" + std::to_string(t.part) + ",\"what\":" + Quoted(t.what) + ",\"by\":" + Number(t.by) + ",\"pose\":" + turned(t.pose) + ",\"at\":" + Triple((f ? f->position : Vec3{}) + Rotate(turn, t.at)) + "}");
    }
    for (const Turret& t : turrets) checked.push_back("{\"turret\":" + Quoted(t.yaw) + ",\"turn\":[" + Number(t.yawFrom) + "," + Number(t.yawTo) + "],\"barrel\":" + Quoted(t.pitch) + ",\"tilt\":[" + Number(t.pitchFrom) + "," + Number(t.pitchTo) + "]}");
    if (const size_t show = static_cast<size_t>(v["show"].NumberOr(0)); show && show <= found.size()) {
      if (found[show - 1].pose.empty()) unitPoses_.erase(unit);
      else unitPoses_[unit] = found[show - 1].pose;
      PoseFigures();
    }
    return done("{\"unit\":" + Quoted(unit) + ",\"good\":" + YesNo(found.empty()) + ",\"troubles\":" + Listed(all, false) + ",\"checked\":" + Listed(checked, false) + "}");
  }
  const bool again = Yes(v["again"], false), last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
  if (name == "part_add") {
    UnitParts parts = again && last ? *undo_.back().unitPartsBefore : *PartsOf(unit);  // (again: the one this is in place of was never there)
    UnitPart p;
    bool wire = false;
    if (!NewPart(v, unit, &p, &wire, &why)) return failed(why);
    if (KitOf(p.kit)->Piece(p.piece)->kind == "thruster") return failed("part_thruster puts an engine in place");  // [thrusters]
    if (KitOf(p.kit)->Piece(p.piece)->kind == "wing") return failed("part_wing puts a wing in place");  // [wings]
    if (const int weapon = static_cast<int>(v["weapon"].NumberOr(0)); weapon) {  // [barrels] in place of its old ones
      if (KitOf(p.kit)->Piece(p.piece)->kind != "barrel") return failed("weapon is for barrels");
      const std::vector<WeaponBarrels> weapons = BarrelsOf(unit);
      const auto own = std::find_if(weapons.begin(), weapons.end(), [weapon](const WeaponBarrels& w) { return w.number == weapon; });
      auto like = [&](const WeaponBarrels& w) {  // (as many, as long and as thick, on other muzzles)
        return p.alike && own != weapons.end() && w.barrels.size() == own->barrels.size() && std::fabs(w.barrels[0].length - own->barrels[0].length) < own->barrels[0].length * 0.04f && std::fabs(w.barrels[0].thick - own->barrels[0].thick) < own->barrels[0].thick * 0.08f;
      };
      std::set<std::string> muzzles;
      std::vector<float> thick;
      for (const WeaponBarrels& w : weapons)
        if (w.number == weapon || like(w)) {
          if (!muzzles.insert(w.muzzles[0]).second) continue;
          p.weapon = weapon;
          for (const OldBarrel& b : w.barrels) p.points.push_back(b.base), p.points.push_back(b.end), thick.push_back(b.thick), p.clear = std::max(p.clear, b.reach);
          std::sort(thick.begin(), thick.end());
          if (v["thickness"].kind != JsonValue::Number) p.thickness = thick[thick.size() / 2] * p.size;
          if (v["clear"].kind == JsonValue::Number) p.clear = static_cast<float>(v["clear"].number);
        }
      if (!p.weapon) return failed("there are no old barrels of weapon " + std::to_string(weapon) + "; part_barrels gives them");
    } else if (!PartPlaces(v, unit, wire || !p.fill.empty(), &p.points, &why)) return failed(why);
    if (parts.parts.size() >= 500) return failed("a unit has 500 parts at most");
    p.id = parts.next++;
    parts.parts.push_back(p);
    return ChangeParts(unit, std::move(parts), again, &why) ? done(PartJson(unit, p, false)) : failed(why);
  }
  if (name == "part_replace") {  // [oldparts]
    UnitParts parts = again && last ? *undo_.back().unitPartsBefore : *PartsOf(unit);
    UnitPart p;
    p.old = true, p.kit = Lower(v["kit"].StringOr(FactionOf(unit))), p.piece = v["piece"].StringOr("same");
    if (!KitOf(p.kit)) return failed("there is no kit \"" + p.kit + "\"; part_kits gives them");
    if (!Edit(v, model, &p, &why) || !PartPlaces(v, unit, true, &p.points, &why)) return failed(why);
    if (parts.parts.size() >= 500) return failed("a unit has 500 parts at most");
    p.id = parts.next++;
    parts.parts.push_back(p);
    return ChangeParts(unit, std::move(parts), again, &why) ? done(PartJson(unit, p, false)) : failed(why);
  }
  UnitParts parts = *PartsOf(unit);
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  const auto p = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
  if (name == "part_style") {
    const std::string style = v["name"].StringOr("");
    if (style.empty() || style.size() > 60) return failed("name is 1 to 60 letters");
    if (!Yes(v["remove"], false) && p == parts.parts.end()) return failed("id says which part is kept; part_list gives them");
    if (!Yes(v["remove"], false) && p->old) return failed("what is in place of an old part has no style");
    return KeepStyle(style, Yes(v["remove"], false) ? nullptr : &*p, &why) ? done("{\"styles\":" + std::to_string(PartStyles().size()) + "}") : failed(why);
  }
  if (name == "part_remove") {
    const size_t gone = Yes(v["all"], false) ? parts.parts.size() : p != parts.parts.end() ? 1 : 0;
    if (!gone && !Yes(v["all"], false)) return failed(id ? "there is no part " + std::to_string(id) + "; part_list gives them" : "id, or all, is needed");
    if (Yes(v["all"], false)) parts.parts.clear();
    else parts.parts.erase(p), std::erase_if(parts.parts, [id](const UnitPart& k) { return k.inTurret == id; });  // (a turret's barrels go with it)
    return ChangeParts(unit, std::move(parts), again, &why) ? done("{\"removed\":" + std::to_string(gone) + "}") : failed(why);
  }
  if (p == parts.parts.end()) return failed("there is no part " + std::to_string(id) + "; part_list gives them");
  if (name == "part_section") {  // [barrels]
    const Kit* kit = KitOf(p->kit);
    const KitPiece* piece = kit ? kit->Piece(p->piece) : nullptr;
    if (!piece || piece->kind != "barrel") return failed("part " + std::to_string(id) + " is no barrel");
    if (p->sections.empty()) p->sections = piece->sections;
    std::vector<BarrelSection>& all = p->sections;
    size_t at = static_cast<size_t>(v["section"].NumberOr(1));
    if (at > all.size() || (!at && !Yes(v["insert"], false))) return failed("it has sections 1 to " + std::to_string(all.size()) + (at ? "" : "; 0 is for insert: before the first"));
    if (Yes(v["drop"], false)) {
      if (all.size() < 2) return failed("a barrel needs a section");
      all.erase(all.begin() + static_cast<ptrdiff_t>(at - 1));
    } else {
      if (Yes(v["insert"], false) || Yes(v["copy"], false)) {
        BarrelSection fresh = at ? all[at - 1] : all[0];
        if (!Yes(v["copy"], false)) fresh = {"tube", 0.5f, fresh.thickEnd > 0 && at ? fresh.thickEnd : fresh.thick, 0, "", -1, 0, 0, fresh.moves};
        all.insert(all.begin() + static_cast<ptrdiff_t>(at), fresh), ++at;
      }
      JsonValue values;
      values.kind = JsonValue::Object;
      for (const auto& m : v.members)
        for (const char* n : {"shape", "length", "thick", "thick_end", "tone", "bevel", "sides", "count", "moves"})
          if (m.first == n) values.members.push_back(m);
      if (!ReadSection(values, &all[at - 1], &why)) return failed(why);
      if (NullGiven(v, "tone")) all[at - 1].tone.clear();
      if (const size_t to = static_cast<size_t>(v["to"].NumberOr(0)); to) {
        if (to > all.size()) return failed("to is 1 to " + std::to_string(all.size()));
        const BarrelSection moved = all[at - 1];
        all.erase(all.begin() + static_cast<ptrdiff_t>(at - 1)), all.insert(all.begin() + static_cast<ptrdiff_t>(to - 1), moved);
      }
    }
    if (all.size() > 40) return failed("a barrel has 40 sections at most");
    const UnitPart now = *p;
    return ChangeParts(unit, std::move(parts), again, &why) ? done(PartJson(unit, now, false)) : failed(why);
  }
  // part_set
  if (const std::string piece = v["piece"].StringOr(p->piece); p->old) {
    p->piece = piece;
  } else if (piece != p->piece) {
    const Kit* kit = KitOf(p->kit);
    const KitPiece *from = kit ? kit->Piece(p->piece) : nullptr, *to = kit ? kit->Piece(piece) : nullptr;
    if (!to) return failed("the kit " + p->kit + " has no piece \"" + piece + "\"");
    if (from && ((from->kind == "wire") != (to->kind == "wire") || (from->kind == "barrel") != (to->kind == "barrel") || from->kind == "turret" || to->kind == "turret" || ((from->kind == "tread" || to->kind == "tread" || from->kind == "wheel" || to->kind == "wheel" || from->kind == "light" || to->kind == "light" || from->kind == "thruster" || to->kind == "thruster" || from->kind == "wing" || to->kind == "wing") && from->kind != to->kind)))
      return failed("a wire stays a wire, a barrel a barrel; part_turret, part_tread, part_wheel, part_light and part_thruster change theirs");
    if (to->kind == "thruster") return failed("part_thruster's preset gives it another engine");
    if (to->kind == "wing") return failed("part_wing's preset gives it another wing");
    if (to->kind == "light") p->light = to->light;
    if (to->kind == "barrel" && v["sections"].kind != JsonValue::Array) p->sections.clear();  // (the new one's own)
    p->piece = piece;
  }
  if (!Edit(v, model, &*p, &why)) return failed(why);
  const bool wire = KitOf(p->kit) && KitOf(p->kit)->Piece(p->piece) && (KitOf(p->kit)->Piece(p->piece)->kind == "wire" || KitOf(p->kit)->Piece(p->piece)->kind == "barrel" || KitOf(p->kit)->Piece(p->piece)->kind == "thruster" || KitOf(p->kit)->Piece(p->piece)->kind == "wing");
  if (p->turret.length > 0 && (!v["pixels"].items.empty() || !v["places"].items.empty() || Yes(v["drop"], false))) return failed("a turret stays on its joint: ahead and lift of part_turret move its shell");
  if ((p->tread.length > 0 || p->wheel.radius > 0) && (!v["pixels"].items.empty() || !v["places"].items.empty() || Yes(v["drop"], false))) return failed("part_tread and part_wheel move it");
  if (p->weapon && (!v["pixels"].items.empty() || !v["places"].items.empty() || Yes(v["drop"], false))) return failed("it is in place of an old barrel: length, thickness and lift change it");
  const bool stops = wire || p->old || !p->fill.empty();
  const size_t point = static_cast<size_t>(v["point"].NumberOr(0));
  if (point > p->points.size()) return failed("it has " + std::to_string(p->points.size()) + " places");
  if (Yes(v["drop"], false)) {
    if (!point || p->points.size() < (wire ? 3u : 2u)) return failed(point ? "it needs the places it has" : "point says which place");
    p->points.erase(p->points.begin() + static_cast<ptrdiff_t>(point - 1));
    p->points.front().starts = true;
  } else if (!v["pixels"].items.empty() || !v["places"].items.empty()) {
    std::vector<PaintPoint> to;
    if (!PartPlaces(v, unit, stops || point, &to, &why)) return failed(why);
    if (!point) p->points = std::move(to);
    else if (Yes(v["insert"], false)) to[0].starts = false, p->points.insert(p->points.begin() + static_cast<ptrdiff_t>(point), to[0]);
    else to[0].starts = p->points[point - 1].starts, p->points[point - 1] = to[0];
    if (wire && p->points.size() > 24) return failed("a wire has 24 places at most");
  }
  const UnitPart now = *p;
  return ChangeParts(unit, std::move(parts), again, &why) ? done(PartJson(unit, now, false)) : failed(why);
}

}  // namespace maptool
