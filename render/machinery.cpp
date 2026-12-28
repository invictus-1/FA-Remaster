#include "machinery.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "build_effects.h"
#include "factory_flow.h"  // [factoryflow]
#include "json.h"
#include "particles.h"
#include "ribbons.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

namespace {

constexpr float kPi = 3.14159265f;

Quat Turned(Vec3 axis, float degrees) {
  const float a = degrees * kPi / 360;  // (half the angle)
  return {axis.x * std::sin(a), axis.y * std::sin(a), axis.z * std::sin(a), std::cos(a)};
}

// [rx, ry, rz] degrees turned X, then Y, then Z
Quat Euler(const JsonValue& v) {
  const float x = static_cast<float>(v.items.size() > 0 ? v.items[0].NumberOr(0) : 0);
  const float y = static_cast<float>(v.items.size() > 1 ? v.items[1].NumberOr(0) : 0);
  const float z = static_cast<float>(v.items.size() > 2 ? v.items[2].NumberOr(0) : 0);
  return Mul(Turned({0, 0, 1}, z), Mul(Turned({0, 1, 0}, y), Turned({1, 0, 0}, x)));
}

Vec3 Vector(const JsonValue& v, Vec3 fallback = {}) {
  if (v.kind != JsonValue::Array || v.items.size() < 3) return fallback;
  return {static_cast<float>(v.items[0].NumberOr(0)), static_cast<float>(v.items[1].NumberOr(0)),
          static_cast<float>(v.items[2].NumberOr(0))};
}

int BoneNamed(const std::vector<ModelBone>& bones, const std::string& name) {
  for (size_t i = 0; i < bones.size(); ++i)
    if (bones[i].name.size() == name.size() &&
        std::equal(name.begin(), name.end(), bones[i].name.begin(), [](char a, char b) { return (a | 0x20) == (b | 0x20); }))
      return static_cast<int>(i);
  return -1;
}

float Fraction(double x) { return static_cast<float>(x - std::floor(x)); }

// How strong a pulse is (1: full) at the unit's clock, in its state by how far the unit is at work (`w`).
// ([charge] or by how far its weapon is loaded)
float Pulse(const MachinerySpec::Lamp& l, double clock, float offset, float w, float charge) {
  if (l.state == MachinerySpec::State::Charge) {
    const float u = charge >= 1 ? 1.0f : std::clamp((charge - l.phase) / l.rise, 0.0f, 1.0f);
    return l.low + (1 - l.low) * u * u * (3 - 2 * u);
  }
  const float in = l.state == MachinerySpec::State::Always ? 1.0f : l.state == MachinerySpec::State::Idle ? 1 - w : w;
  const float u = Fraction(clock / l.period + l.phase + offset);
  const float wave = l.beat ? (u < 0.15f ? u / 0.15f : 1 - (u - 0.15f) / 0.85f) : 0.5f - 0.5f * std::cos(u * 2 * kPi);
  return 1 - in * (1 - (l.low + (1 - l.low) * wave));
}

MachinerySpec::State StateNamed(const std::string& s, MachinerySpec::State fallback) {
  if (s == "idle") return MachinerySpec::State::Idle;
  if (s == "always") return MachinerySpec::State::Always;
  if (s == "charge") return MachinerySpec::State::Charge;
  if (s == "building") return MachinerySpec::State::Building;
  return fallback;
}

// One of a part's motions from the file ("building" or "idle"; none there: Still).
void ReadMotion(const JsonValue& w, MachinerySpec::Motion* m) {
  const std::string mode = w["mode"].StringOr("");
  m->period = std::max(0.05f, static_cast<float>(w["period"].NumberOr(1)));
  m->phase = static_cast<float>(w["phase"].NumberOr(0));
  const bool sine = w["ease"].StringOr("sine") != "linear";
  if (mode == "keys") {
    m->mode = MachinerySpec::Motion::Keys;
    for (const JsonValue& k : w["keys"].items) {
      if (k.items.size() < 3) continue;
      MachinerySpec::Key key;
      key.t = Fraction(k.items[0].NumberOr(0));
      key.turn = Euler(k.items[1]);
      key.move = Vector(k.items[2]);
      // (a 4th: its scale, a number or [sx, sy, sz], or the ease; a 5th: the ease after a scale)
      size_t ease = 3;
      if (k.items.size() > 3 && k.items[3].kind == JsonValue::Number) {
        const float v = static_cast<float>(k.items[3].number);
        key.scale = {v, v, v};
        ease = 4;
      } else if (k.items.size() > 3 && k.items[3].kind == JsonValue::Array) {
        key.scale = Vector(k.items[3], {1, 1, 1});
        ease = 4;
      }
      key.sine = k.items.size() > ease ? k.items[ease].StringOr(sine ? "sine" : "linear") != "linear" : sine;
      m->keys.push_back(key);
    }
    std::sort(m->keys.begin(), m->keys.end(), [](const MachinerySpec::Key& a, const MachinerySpec::Key& b) { return a.t < b.t; });
    if (m->keys.empty()) m->mode = MachinerySpec::Motion::Still;
  } else if (mode == "loop") {
    m->mode = MachinerySpec::Motion::Loop;
    m->axis = Vector(w["axis"], {0, 0, 1});
    m->from = static_cast<float>(w["range"].items.size() > 1 ? w["range"].items[0].NumberOr(0) : 0);
    m->to = static_cast<float>(w["range"].items.size() > 1 ? w["range"].items[1].NumberOr(0) : 0);
    m->gap = std::clamp(static_cast<float>(w["gap"].NumberOr(0)), 0.0f, 0.9f);
  } else if (mode == "scroll") {
    m->mode = MachinerySpec::Motion::Scroll;
  }
}

// A motion at the point `u` (0..1) of its cycle: its turn and move, and whether it hides (a loop's jump back: then it
// waits where it comes back, so that the frame it shows again it does not streak there).
void Evaluate(const MachinerySpec::Motion& m, float u, Quat* r, Vec3* move, bool* hidden, Vec3* scale) {
  *r = Quat{};
  *move = Vec3{};
  *hidden = false;
  *scale = {1, 1, 1};
  if (m.mode == MachinerySpec::Motion::Keys) {
    const std::vector<MachinerySpec::Key>& k = m.keys;
    size_t j = k.size() - 1;
    for (size_t n = 0; n < k.size(); ++n)
      if (k[n].t <= u) j = n;
    const MachinerySpec::Key& a = k[j];
    const MachinerySpec::Key& b = k[(j + 1) % k.size()];
    float along = 0;
    if (k.size() > 1) {
      const float from = a.t > u ? a.t - 1 : a.t;  // (before the first key: from the last, a cycle back)
      float to = b.t;
      if (to <= from) to += 1;
      along = std::clamp((u - from) / std::max(to - from, 1e-4f), 0.0f, 1.0f);
      if (a.sine) along = 0.5f - 0.5f * std::cos(along * kPi);
    }
    *r = Nlerp(a.turn, b.turn, along);
    *move = Lerp(a.move, b.move, along);
    *scale = Lerp(a.scale, b.scale, along);
  } else if (m.mode == MachinerySpec::Motion::Loop) {
    const float run = 1 - m.gap;
    *hidden = u >= run;
    const float s = *hidden ? 0.0f : std::min(u / run, 1.0f);
    *move = m.axis * (m.from + (m.to - m.from) * s);
  }
}

// A unit's own offset into the cycles (factories side by side do not work in step), 0..1.
float UnitOffset(uint32_t id) { return Fraction(id * 0.6180339887); }

}  // namespace

std::shared_ptr<const MachinerySpec> ReadMachinery(const std::string& text, const std::vector<ModelBone>& bones, std::string* why) {
  JsonValue root;
  if (!ReadJson(text, &root, why)) return nullptr;
  auto spec = std::make_shared<MachinerySpec>();
  spec->blend = std::max(0.05f, static_cast<float>(root["states"]["blend"].NumberOr(0.5)));
  spec->simBones = bones.size();
  const JsonValue& list = root["bones"];
  // (the parts first, so that an emitter's "of" may name a part listed after it)
  for (const JsonValue& b : list.items) {
    MachinerySpec::Part part;
    part.bone = BoneNamed(bones, b["bone"].StringOr(""));
    part.parent = BoneNamed(bones, b["parent"].StringOr(""));
    if (part.bone < 0 || part.parent < 0 || part.parent == part.bone) {
      *why = "bone " + b["bone"].StringOr("?") + " or its parent " + b["parent"].StringOr("?") + " is not in the model (" + std::to_string(bones.size()) + " bones, the last " + (bones.empty() ? std::string() : bones.back().name) + ")";
      return nullptr;
    }
    spec->simBones = std::min(spec->simBones, static_cast<size_t>(part.bone));
    const JsonValue& w = b["building"];
    ReadMotion(w, &part.work);
    ReadMotion(b["idle"], &part.idle);
    if (part.idle.mode == MachinerySpec::Motion::Scroll) part.idle.mode = MachinerySpec::Motion::Still;  // (a belt moves at work only)
    if (part.work.mode == MachinerySpec::Motion::Scroll) {
      const JsonValue& rect = w["uv_rect"];
      if (spec->beltBone < 0 && rect.items.size() >= 4) {
        spec->beltAxis = w["axis"].StringOr("v") == "u" ? 0 : 1;
        const float from = static_cast<float>(rect.items[spec->beltAxis].NumberOr(0));
        const float to = static_cast<float>(rect.items[spec->beltAxis + 2].NumberOr(1));
        spec->beltFrom = std::min(from, to);
        spec->beltLength = std::max(std::fabs(to - from), 1e-5f);
        spec->beltSpeed = static_cast<float>(w["speed"].NumberOr(0));
        spec->beltBone = part.bone;
      }
    }
    // [buildarms] its aim at what is built, and its beams
    auto vec3 = [](const JsonValue& v, Vec3 d) {
      return v.items.size() >= 3 ? Vec3{static_cast<float>(v.items[0].NumberOr(d.x)), static_cast<float>(v.items[1].NumberOr(d.y)), static_cast<float>(v.items[2].NumberOr(d.z))} : d;
    };
    if (b["mode"].StringOr("") == "wheel") {  // [wheels]
      part.wheelRadius = std::max(static_cast<float>(b["radius"].NumberOr(0)), 0.0f);
      part.wheelAxis = Vector(b["axis"], {1, 0, 0});
      part.wheelAxis = Length(part.wheelAxis) < 1e-5f ? Vec3{1, 0, 0} : Normalize(part.wheelAxis);
      spec->wheels = spec->wheels || part.wheelRadius > 0;
    }
    const JsonValue& aim = b["aim"];
    if (aim.kind != JsonValue::Null) {
      part.aim.at = BoneNamed(bones, aim["at"].StringOr(""));
      part.aim.lift = static_cast<float>(aim["lift"].NumberOr(0));
      part.aim.strength = std::clamp(static_cast<float>(aim["strength"].NumberOr(1)), 0.0f, 1.0f);
      part.aim.axis = vec3(aim["axis"], Vec3{0, 0, 1});
      if (Length(part.aim.axis) < 1e-5f) part.aim.axis = Vec3{0, 0, 1};
      part.aim.axis = Normalize(part.aim.axis);
    }
    for (const JsonValue& e : b["beams"].items) {
      MachinerySpec::Beam beam;
      beam.blueprint = e["blueprint"].StringOr("");
      beam.at = BoneNamed(bones, e["at"].StringOr(""));
      beam.lift = static_cast<float>(e["lift"].NumberOr(0));
      beam.width = std::max(0.01f, static_cast<float>(e["width"].NumberOr(0.08)));
      beam.offset = vec3(e["offset"], Vec3{});
      for (const JsonValue& w2 : e["on_keys"].items)
        if (w2.items.size() >= 2) beam.windows.push_back({static_cast<float>(w2.items[0].NumberOr(0)), static_cast<float>(w2.items[1].NumberOr(0))});
      if (beam.at >= 0) part.beams.push_back(beam);
    }
    spec->parts.push_back(part);
  }
  // a part's parent that is a part itself comes before it (the file's order is taken; told when it is not so)
  for (size_t i = 0; i < spec->parts.size(); ++i)
    for (size_t k = i + 1; k < spec->parts.size(); ++k)
      if (spec->parts[i].parent == spec->parts[k].bone) {
        *why = "bone " + bones[spec->parts[i].bone].name + " is listed before its parent";
        return nullptr;
      }
  for (size_t i = 0; i < list.items.size(); ++i)
    for (const JsonValue& e : list.items[i]["emitters"].items) {
      MachinerySpec::Emitter emitter;
      emitter.blueprint = e["emitter"].StringOr("");
      const int of = BoneNamed(bones, e["of"].StringOr(""));
      for (size_t k = 0; k < spec->parts.size(); ++k)
        if (spec->parts[k].bone == of) emitter.of = static_cast<int>(k);
      for (const JsonValue& w : e["on_keys"].items)
        if (w.items.size() >= 2)
          emitter.windows.push_back({static_cast<float>(w.items[0].NumberOr(0)), static_cast<float>(w.items[1].NumberOr(0))});
      if (emitter.of < 0 && e["of"].kind == JsonValue::Null) emitter.of = static_cast<int>(i);  // (its own part's cycle)
      emitter.state = StateNamed(e["state"].StringOr(""), MachinerySpec::State::Building);
      if (emitter.state == MachinerySpec::State::Charge) emitter.state = MachinerySpec::State::Building;  // (lamps and glows only)
      if (!emitter.blueprint.empty() && emitter.of >= 0) spec->parts[i].emitters.push_back(emitter);
    }
  for (const JsonValue& l : root["wires"].items) {  // [wires]
    MachinerySpec::Wire wire;
    const std::string name = l["name"].StringOr("a wire");
    wire.from = BoneNamed(bones, l["from"].StringOr("")), wire.to = BoneNamed(bones, l["to"].StringOr(""));
    wire.rest.a = Vector(l["from_at"]), wire.rest.wayA = Vector(l["from_way"], {0, 1, 0});
    wire.rest.b = Vector(l["to_at"]), wire.rest.wayB = Vector(l["to_way"], {0, 1, 0});
    wire.rest.side = Vector(l["side"], {1, 0, 0});
    wire.length = static_cast<float>(l["length"].NumberOr(0)), wire.sag = std::clamp(static_cast<float>(l["sag"].NumberOr(0)), 0.0f, 1.0f);
    for (const JsonValue& b : l["bones"].items) wire.bones.push_back(BoneNamed(bones, b.StringOr("")));
    if (wire.from < 0 || wire.to < 0 || wire.bones.empty() || wire.length <= 0 || Length(wire.rest.wayA) < 1e-5f || Length(wire.rest.wayB) < 1e-5f || Length(wire.rest.side) < 1e-5f ||
        !std::is_sorted(wire.bones.begin(), wire.bones.end()) || wire.bones[0] <= std::max(wire.from, wire.to)) {
      *why = name + ": its two bones, or its links' after them, are not in the model, or it has no length";
      return nullptr;
    }
    wire.rest.wayA = Normalize(wire.rest.wayA), wire.rest.wayB = Normalize(wire.rest.wayB), wire.rest.side = Normalize(wire.rest.side);
    wire.joints.resize(wire.bones.size());
    WireJoints(wire.rest, wire.length, wire.sag, wire.joints.size(), wire.joints.data());
    spec->simBones = std::min(spec->simBones, static_cast<size_t>(wire.bones[0]));
    spec->wires.push_back(std::move(wire));
  }
  for (const JsonValue& l : root["lamps"].items) {
    MachinerySpec::Lamp lamp;
    lamp.index = static_cast<int>(l["lamp"].NumberOr(-1));
    lamp.period = std::max(0.05f, static_cast<float>(l["period"].NumberOr(2)));
    lamp.phase = static_cast<float>(l["phase"].NumberOr(0));
    lamp.low = std::clamp(static_cast<float>(l["low"].NumberOr(0.2)), 0.0f, 1.0f);
    lamp.beat = l["ease"].StringOr("sine") == "beat";
    lamp.state = StateNamed(l["state"].StringOr(""), MachinerySpec::State::Always);
    lamp.rise = std::max(0.01f, static_cast<float>(l["rise"].NumberOr(0.2)));
    if (lamp.index >= 0) spec->lamps.push_back(lamp);
  }
  for (const JsonValue& g : root["glow"].items) {
    MachinerySpec::Glow glow;
    glow.bone = BoneNamed(bones, g["bone"].StringOr(""));
    glow.timing.period = std::max(0.05f, static_cast<float>(g["period"].NumberOr(2)));
    glow.timing.phase = static_cast<float>(g["phase"].NumberOr(0));
    glow.timing.low = std::clamp(static_cast<float>(g["low"].NumberOr(0.2)), 0.0f, 1.0f);
    glow.timing.beat = g["ease"].StringOr("sine") == "beat";
    glow.timing.state = StateNamed(g["state"].StringOr(""), MachinerySpec::State::Always);
    glow.timing.rise = std::max(0.01f, static_cast<float>(g["rise"].NumberOr(0.2)));
    if (glow.bone >= 0) spec->glowParts.push_back(glow);
  }
  spec->glows = !spec->glowParts.empty();
  for (const MachinerySpec::Part& part : spec->parts)
    for (const MachinerySpec::Motion* m : {&part.work, &part.idle})
      for (const MachinerySpec::Key& k : m->keys) spec->scales = spec->scales || k.scale.x != 1 || k.scale.y != 1 || k.scale.z != 1;
  if (spec->parts.empty() && spec->lamps.empty() && spec->glowParts.empty() && spec->wires.empty()) {
    *why = "no bones, lamps, glows or wires";
    return nullptr;
  }
  if (spec->lamps.empty() && spec->glowParts.empty() && spec->wires.empty() && spec->beltSpeed == 0) {  // [manyunits]
    float largest = 0;
    for (const MachinerySpec::Part& part : spec->parts) {
      // (one on a part the game turns would only ride with it, not roll, where it is not posed: [ownbones])
      if (part.wheelRadius <= 0 || part.bone < 0 || bones[static_cast<size_t>(part.bone)].parent > 0 || !part.emitters.empty() || !part.beams.empty() || part.aim.at >= 0 || part.work.mode != MachinerySpec::Motion::Still || part.idle.mode != MachinerySpec::Motion::Still) {
        largest = 0;
        break;
      }
      largest = std::max(largest, part.wheelRadius);
    }
    spec->wheelsAlone = largest;
  }
  // [charge] (its parts then ride on their parents where nothing poses them: [ownbones])
  spec->chargeAlone = spec->glows && spec->lamps.empty() && spec->wires.empty() && spec->beltSpeed == 0;
  for (const MachinerySpec::Glow& g : spec->glowParts) spec->chargeAlone = spec->chargeAlone && g.timing.state == MachinerySpec::State::Charge;
  for (const MachinerySpec::Part& part : spec->parts)
    spec->chargeAlone = spec->chargeAlone && part.wheelRadius <= 0 && part.emitters.empty() && part.beams.empty() && part.aim.at < 0 &&
                        part.work.mode == MachinerySpec::Motion::Still && part.idle.mode == MachinerySpec::Motion::Still;
  return spec;
}

WireEnds WireNow(const MachinerySpec::Wire& wire, const std::vector<ModelBone>& bones, Vec3 fromAt, const Quat& fromTurn, Vec3 toAt, const Quat& toTurn) {
  const ModelBone &from = bones[static_cast<size_t>(wire.from)], &to = bones[static_cast<size_t>(wire.to)];
  const Quat out = Mul(toTurn, Conjugate(to.rotation)), in = Mul(from.rotation, Conjugate(fromTurn));
  WireEnds now = wire.rest;
  now.b = from.position + Rotate(in, toAt + Rotate(out, wire.rest.b - to.position) - fromAt);
  now.wayB = Rotate(in, Rotate(out, wire.rest.wayB));
  return now;
}

float Machinery::LampScale(uint32_t unit, size_t lamp) const {
  auto it = units_.find(unit);
  return it == units_.end() || lamp >= it->second.lamps.size() ? 1.0f : it->second.lamps[lamp];
}

void Machinery::Begin(double clock, bool first, Vec3 eye, float fovY, bool second) {
  first_ = first;
  second_ = second_ || second;
  if (!first) return;
  eye_ = eye;
  wheelTo_ = second_ ? 1e9f : kWheelTo * std::max(1.0f, std::tan(0.45f) / std::max(std::tan(fovY * 0.5f), 1e-3f));
  second_ = false;
  // (the units not drawn in the frame before are let go, their emitters stopped)
  for (auto it = units_.begin(); it != units_.end();) {
    if (it->second.seen == clock_) {
      ++it;
      continue;
    }
    if (particles_)
      for (uint32_t h : it->second.emitters)
        if (h) particles_->Stop(h);
    it = units_.erase(it);
  }
  lists_.clear();
  scaleLists_.clear();
  glowLists_.clear();
  clock_ = clock;
  posed = 0;
}

float Machinery::PoseUnit(const FrameUnit& unit, const Model& model, Vec3 at, const Quat& turn, const std::string& faction, Pose* pose) {
  // [factoryflow] (an upgrade the private factory flow marks with a fake bone: drawn by its own rows, mesh_renderer BuildRows)
  if (factory_flow::on && pose && pose->nowCount == 1 && pose->now[0].position[1] == -2016.f) return -1;
  if (factory_flow::on && pose && pose->nowCount == 1 && pose->now[0].bone == 71 && pose->now[0].position[1] == -1906.f) return -1;
  const MachinerySpec& spec = *model.machinery;
  // (far off: not worked out; the unit is let go at the next Begin, its emitters stopped, and comes back at rest when near)
  if (Length(at - eye_) > (spec.wheelsAlone > 0 ? std::min(kFar, wheelTo_ * spec.wheelsAlone * model.scale) : kFar)) return -1;
  // [charge] (not one with a lamp or a ball of plasma on such a part: those take their place from the pose)
  if (spec.chargeAlone && unit.charge >= 1 && (model.plasma.bone < 0 || static_cast<size_t>(model.plasma.bone) < spec.simBones) &&
      std::none_of(model.lights.begin(), model.lights.end(), [&](const ModelLight& l) { return l.bone >= 0 && static_cast<size_t>(l.bone) >= spec.simBones; }))
    return -1;
  UnitState& s = units_[unit.id];
  // (MOHO64_DEBUG_MACHINERY: every factory with machinery works, building or not: its parts looked at alone)
  static const bool always = std::getenv("MOHO64_DEBUG_MACHINERY") != nullptr;
  // building: its work going on, its progress moved within the last half second (a paused build, one without the power
  // for it, stands); the parts come to their work and back to rest over the blend
  if (first_) {
    if (unit.workProgress != s.progress) s.progress = unit.workProgress, s.moved = clock_;
    const bool working = always || (unit.workProgress > 0 && unit.workProgress < 1 && !unit.beingBuilt && clock_ - s.moved < 0.5);
    const float dt = s.seen < 0 ? 0.0f : static_cast<float>(std::clamp(clock_ - s.seen, 0.0, 1.0));
    s.work = std::clamp(s.work + (working ? dt : -dt) / spec.blend, 0.0f, 1.0f);
    s.seen = clock_;
    s.belt = std::fmod(s.belt + spec.beltSpeed * s.work * dt, static_cast<double>(spec.beltLength));  // (its belt slows and stops with it)
    if (s.belt < 0) s.belt += spec.beltLength;
    // [wheels] its travel: how far it has moved along the way it faces since the frame before. Not a jump (a transport's
    // drop, a teleport, a replay's jump: faster than anything drives, kWheelFastest), nor while it is carried in the air.
    if (spec.wheels) {
      constexpr float kWheelFastest = 60;  // world units a second
      if (s.hasStood && dt > 0 && !(unit.layer & 0x30u)) {
        const Vec3 moved = at - s.stood;
        if (Length(moved) <= kWheelFastest * dt) s.travel += Dot(moved, Rotate(turn, Vec3{0, 0, 1}));
      }
      s.stood = at;
      s.hasStood = true;
      static const bool told = std::getenv("MOHO64_DEBUG_WHEELS") != nullptr;  // (checks: a unit's travel, twice a second)
      if (told && static_cast<long long>(clock_ * 2) != static_cast<long long>((clock_ - dt) * 2))
        printf("render: wheels: unit %u at %.1f s has travelled %.2f, its treads' scroll %.4f %.4f\n", unit.id, clock_, s.travel, unit.treads[0], unit.treads[1]);
    }
  }
  // [factoryflow] a Cybran factory whose deck follows its product (factory_flow DeckOrders): at work, its parts at the product's phase
  const factory_flow::DeckOrders::Command* cmd = nullptr;
  if (factory_flow::on)
    if (const auto c = factory_flow::DeckOrders::current.find(unit.id); c != factory_flow::DeckOrders::current.end()) cmd = &c->second;
  const bool follow = cmd != nullptr;
  const float phase05 = follow ? cmd->t : 0;
  const float w = follow ? 1.f : s.work * s.work * (3 - 2 * s.work);  // (eased)
  const float offset = UnitOffset(unit.id);
  auto cycle = [&](const MachinerySpec::Motion& m) { return Fraction(clock_ / m.period + m.phase + offset); };

  // the simulation's bones as BuildRows reads them: model units, between the two beats
  const float toModel = 1.0f / model.scale;
  auto simPose = [&](size_t bone, Vec3* p, Quat* q) {
    const FrameBone* a = nullptr;
    const FrameBone* b = nullptr;
    for (size_t i = 0; i < pose->nowCount; ++i)
      if (pose->now[i].bone == bone) a = &pose->now[i];
    for (size_t i = 0; i < pose->nextCount; ++i)
      if (pose->next[i].bone == bone) b = &pose->next[i];
    const ModelBone& rest = model.bones[bone];
    auto place = [&](const FrameBone* f) { return f ? Vec3{f->position[0], f->position[1], f->position[2]} * toModel : rest.position; };
    auto rot = [&](const FrameBone* f) { return f ? Quat{f->orientation[0], f->orientation[1], f->orientation[2], f->orientation[3]} : rest.rotation; };
    *p = Lerp(place(a), place(b), pose->blend);
    *q = Nlerp(rot(a), rot(b), pose->blend);
  };

  // [machdbg] (whether this call tells its parts' turns: the first unit that comes, ten times a second)
  static const char* const tellWhich = std::getenv("MOHO64_DEBUG_MACHINERY_POSE");
  static double told = -1;
  static uint32_t toldUnit = 0;
  const bool tellPose = tellWhich && first_ && (toldUnit == 0 || toldUnit == unit.id) && clock_ - told >= 0.1;
  if (tellPose) told = clock_, toldUnit = unit.id;
  std::vector<Vec3> placed(spec.parts.size());
  std::vector<Quat> turned(spec.parts.size());
  std::vector<bool> hidden(spec.parts.size(), false);
  std::vector<Vec3> scaled(spec.parts.size(), Vec3{1, 1, 1});
  for (size_t i = 0; i < spec.parts.size(); ++i) {
    const MachinerySpec::Part& part = spec.parts[i];
    // its idle motion (or rest) and its work, blended by how far the factory is at work
    Quat r, workR;
    Vec3 move, workMove, scale{1, 1, 1}, workScale{1, 1, 1};
    bool idleHidden = false, workHidden = false;
    if (w < 1) Evaluate(part.idle, cycle(part.idle), &r, &move, &idleHidden, &scale);
    if (w > 0) Evaluate(part.work, follow ? (cmd->harbor ? phase05 : phase05 * .5f) : cycle(part.work), &workR, &workMove, &workHidden, &workScale);  // ([factoryflow])
    r = Nlerp(r, workR, w);
    move = Lerp(move, workMove, w);
    if (part.wheelRadius > 0) {  // [wheels] (rolling forward its top goes forward: about +x, the model's y toward its z)
      const double round = 2 * 3.14159265358979 * static_cast<double>(part.wheelRadius * model.scale);
      const float angle = static_cast<float>(std::fmod(s.travel, round) / static_cast<double>(part.wheelRadius * model.scale));
      const float h = std::sin(angle * 0.5f);
      r = Mul(Quat{part.wheelAxis.x * h, part.wheelAxis.y * h, part.wheelAxis.z * h, std::cos(angle * 0.5f)}, r);
    }
    scaled[i] = Lerp(scale, workScale, w);
    hidden[i] = w >= 0.5f ? workHidden : idleHidden;
    if (follow && cmd->rollback && model.bones.size() == 236 && part.bone >= 220 && (part.bone < 224 || part.bone >= 226)) {  // [factoryflow] (rolled back: its weld rays off)
      hidden[i] = true;
      scaled[i] = {0, 0, 0};
    }
    // the parent as posed now (the simulation's bone, or a part before this one), and this part on it as it stands to it
    // at rest, turned and moved about its head in the parent's axes at rest
    Vec3 pp;
    Quat pq;
    const int parent = part.parent;
    size_t of = spec.parts.size();
    for (size_t k = 0; k < i; ++k)
      if (spec.parts[k].bone == parent) of = k;
    if (of < spec.parts.size()) pp = placed[of], pq = turned[of];
    else simPose(static_cast<size_t>(parent), &pp, &pq);
    const ModelBone& restParent = model.bones[parent];
    const ModelBone& rest = model.bones[part.bone];
    const Quat back = Conjugate(restParent.rotation);
    const Quat relQ = Mul(back, Mul(r, rest.rotation));
    const Vec3 relP = Rotate(back, rest.position + move - restParent.position);
    turned[i] = Mul(pq, relQ);
    placed[i] = pp + Rotate(pq, relP);
    if (follow && !cmd->harbor && rest.name.find("transfer_claw") != std::string::npos) {  // [factoryflow] the jaws spread to the carried product's width
      auto c = factory_flow::cargo80::host.find(unit.id);
      if (c != factory_flow::cargo80::host.end()) {
        float t = 1 + 432 * phase05;
        float blend = factory_flow::Step(t, 98, 115) * (1 - factory_flow::Step(t, 180, 193));
        placed[i].x += (placed[i].x < 0 ? -1 : 1) * (factory_flow::cargo80::span[c->second] - .24145f) * blend * toModel;
      }
    }
    if (factory_flow::on && parent == 0 && model.bones.back().name == "reactorpontoon") {  // [factoryflow] a shipyard's pontoons plunge as its hull leaves
      const auto it = factory_flow::DeckOrders::basin.find(unit.id);
      if (it != factory_flow::DeckOrders::basin.end()) {
        const float k = it->second;
        if (rest.name == "outerpontoon" || rest.position.x * model.scale < -3.f) placed[i].y -= 3.20f * k * toModel;
        else placed[i].x += (spec.parts.size() >= 56 ? 2.10f : 1.45f) * k * toModel;
      }
    }
    // [buildarms] turned toward what is built, by its work: its axis onto the way to the target (the shortest turn)
    if (part.aim.at >= 0 && w > 0) {
      Vec3 tp;
      Quat tq;
      simPose(static_cast<size_t>(part.aim.at), &tp, &tq);
      const Vec3 to = tp + Vec3{0, part.aim.lift * toModel, 0} - placed[i];
      const Vec3 now = Rotate(turned[i], Rotate(Conjugate(rest.rotation), part.aim.axis));
      if (Length(to) > 1e-4f) {
        const Vec3 a = Normalize(now), d = Normalize(to);
        const float c = std::clamp(Dot(a, d), -1.0f, 1.0f);
        Vec3 ax = Cross(a, d);
        if (Length(ax) > 1e-6f) {
          const float angle = std::acos(c) * w * part.aim.strength;
          ax = Normalize(ax);
          const Quat by{ax.x * std::sin(angle * 0.5f), ax.y * std::sin(angle * 0.5f), ax.z * std::sin(angle * 0.5f), std::cos(angle * 0.5f)};
          turned[i] = Mul(by, turned[i]);
        }
      }
    }
    if (parent >= 0 && of < spec.parts.size() && hidden[of]) hidden[i] = true;
    {  // [machdbg] (checks: MOHO64_DEBUG_MACHINERY_POSE=<part of a bone's name>: the parts whose bone's name holds it, ten
       // times a second: each one's own turn against its rest, in degrees, and how far the factory is at work)
      if (tellPose && rest.name.find(tellWhich) != std::string::npos)
        printf("render: machinery pose: %.2f s: %s turned %.2f degrees (%.3f %.3f %.3f %.3f), at work %.2f%s\n", clock_, rest.name.c_str(),
               2 * std::acos(std::min(1.0f, std::fabs(r.w))) * 57.29578f, r.x, r.y, r.z, r.w, w, hidden[i] ? ", hidden" : "");
    }
  }

  // [factoryflow] A rigid emitter has a curved path between keys. Solve AFTER interpolation.
  if (follow && model.scale > 0 && model.bones.size() == 236 && spec.parts.size() == 165 && model.bones[214].name == "foundry_cradle" &&
      model.bones[234].name == "finish") {
    auto weld = [&](int ray, int tool, Vec3 offset) {
      const int r = ray - 71, a = tool - 71;
      if (spec.parts[r].bone != ray || spec.parts[a].bone != tool || spec.parts[r + 1].bone != ray + 1 || scaled[r].x < 1.e-6f) return;
      const Vec3 start = placed[a] + Rotate(turned[a], offset * (1.f / model.scale));
      const Vec3 d = placed[r + 1] - start;
      const float length = Length(d);
      if (length < 1.e-6f) return;
      placed[r] = start;
      scaled[r].z = length * model.scale;
      const Vec3 current = Rotate(turned[r], {0, 0, 1}), aim = Normalize(d);
      const Vec3 axis = Cross(current, aim);
      const float w = 1.f + Dot(current, aim);
      if (w <= 1.e-5f) return;
      const float k = 1.f / std::sqrt(Dot(axis, axis) + w * w);
      turned[r] = Mul(Quat{axis.x * k, axis.y * k, axis.z * k, w * k}, turned[r]);
    };
    weld(220, 218, {.105f, -.043f, 0});
    weld(222, 218, {.105f, -.043f, 0});
    weld(226, 224, {-.105f, -.043f, 0});
    weld(228, 224, {-.105f, -.043f, 0});
    weld(230, 176, {0, -.236f, 0});
    weld(232, 185, {0, -.349f, 0});
    weld(234, 185, {0, -.349f, 0});
  }
  std::vector<FrameBone> links;  // [wires]
  if (!spec.wires.empty()) {
    const bool near = Length(at - eye_) <= kWiresTo * std::max(Length(model.boundsMax - model.boundsMin) * model.scale, 1.0f);
    s.wires.resize(spec.wires.size());
    for (size_t k = 0; k < spec.wires.size(); ++k) {
      const MachinerySpec::Wire& wire = spec.wires[k];
      Vec3 p[2];
      Quat q[2];
      bool gone = !near;
      for (int end = 0; end < 2; ++end) {
        const int bone = end ? wire.to : wire.from;
        size_t of = 0;
        while (of < spec.parts.size() && spec.parts[of].bone != bone) ++of;
        if (of < spec.parts.size()) p[end] = placed[of], q[end] = turned[of], gone = gone || hidden[of];
        else simPose(static_cast<size_t>(bone), &p[end], &q[end]);
        for (size_t i = 0; i < pose->nowCount; ++i) gone = gone || (pose->now[i].bone == static_cast<uint32_t>(bone) && pose->now[i].hidden);
      }
      UnitState::Laid& laid = s.wires[k];
      if (!gone) {
        const WireEnds ends = WireNow(wire, model.bones, p[0], q[0], p[1], q[1]);
        if (laid.joints.empty() || Length(ends.b - laid.b) > wire.length * 1e-4f || Length(ends.wayB - laid.wayB) > 1e-3f) {
          laid.b = ends.b, laid.wayB = ends.wayB;
          laid.joints.resize(wire.bones.size());
          WireJoints(ends, wire.length, wire.sag, laid.joints.size(), laid.joints.data());
        }
      }
      const ModelBone& from = model.bones[static_cast<size_t>(wire.from)];
      const Quat by = Mul(q[0], Conjugate(from.rotation));
      for (size_t i = 0; i < wire.bones.size(); ++i) {
        const ModelBone& rest = model.bones[static_cast<size_t>(wire.bones[i])];
        FrameBone f;
        f.bone = static_cast<uint32_t>(wire.bones[i]);
        f.hidden = gone;
        Vec3 to = p[0];
        Quat turn2 = q[0];
        if (!gone) {  // (its joint now, against its joint at rest)
          const WireJoint &now = laid.joints[i], &was = wire.joints[i];
          const Quat r = Mul(now.turn, Conjugate(was.turn));
          to = p[0] + Rotate(by, now.at + Rotate(r, rest.position - was.at) - from.position);
          turn2 = Mul(by, Mul(r, rest.rotation));
        }
        to = to * model.scale;
        f.position[0] = to.x, f.position[1] = to.y, f.position[2] = to.z;
        f.orientation[0] = turn2.x, f.orientation[1] = turn2.y, f.orientation[2] = turn2.z, f.orientation[3] = turn2.w;
        links.push_back(f);
      }
    }
  }

  // the lists: the simulation's bones, then the parts' (rising bone order: the parts' bones come after the simulation's)
  for (int which = 0; which < 2; ++which) {
    const FrameBone* src = which == 0 ? pose->now : pose->next;
    const size_t count = which == 0 ? pose->nowCount : pose->nextCount;
    lists_.emplace_back();
    std::vector<FrameBone>& out = lists_.back();
    out.reserve(count + spec.parts.size());
    for (size_t i = 0; i < count; ++i)
      if (src[i].bone < spec.simBones) out.push_back(src[i]);
    std::vector<size_t> order(spec.parts.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return spec.parts[a].bone < spec.parts[b].bone; });
    for (size_t i : order) {
      FrameBone f;
      f.bone = static_cast<uint32_t>(spec.parts[i].bone);
      const Vec3 p = placed[i] * model.scale;  // (poses are in world units)
      f.position[0] = p.x, f.position[1] = p.y, f.position[2] = p.z;
      f.orientation[0] = turned[i].x, f.orientation[1] = turned[i].y, f.orientation[2] = turned[i].z, f.orientation[3] = turned[i].w;
      f.hidden = hidden[i];
      out.push_back(f);
    }
    if (!links.empty()) {  // [wires]
      out.insert(out.end(), links.begin(), links.end());
      std::stable_sort(out.begin(), out.end(), [](const FrameBone& a, const FrameBone& b) { return a.bone < b.bone; });
    }
    if (out.empty() && spec.glows && !model.bones.empty()) {  // (posed all the same, at rest: its glows ride on its rows)
      FrameBone f;
      const Vec3 p = model.bones[0].position * model.scale;
      f.position[0] = p.x, f.position[1] = p.y, f.position[2] = p.z;
      const Quat& q = model.bones[0].rotation;
      f.orientation[0] = q.x, f.orientation[1] = q.y, f.orientation[2] = q.z, f.orientation[3] = q.w;
      out.push_back(f);
    }
    if (which == 0) pose->now = out.data(), pose->nowCount = out.size();
    else pose->next = out.data(), pose->nextCount = out.size();
  }
  if (spec.scales && !spec.parts.empty()) {  // (the parts' scales, by bone from the first part's: BuildRows)
    uint32_t lo = 0xffffffffu, hi = 0;
    for (const MachinerySpec::Part& part : spec.parts) lo = std::min(lo, static_cast<uint32_t>(part.bone)), hi = std::max(hi, static_cast<uint32_t>(part.bone));
    scaleLists_.emplace_back(static_cast<size_t>(hi - lo + 1) * 3, 1.0f);
    std::vector<float>& sc = scaleLists_.back();
    for (size_t i = 0; i < spec.parts.size(); ++i) {
      float* d = sc.data() + (static_cast<uint32_t>(spec.parts[i].bone) - lo) * 3;
      d[0] = scaled[i].x, d[1] = scaled[i].y, d[2] = scaled[i].z;
    }
    pose->scales = sc.data();
    pose->scaleFrom = lo;
    pose->scaleCount = hi - lo + 1;
  }
  // its lamps' pulse: in their state by how far the unit is at work (outside it as the list has them)
  if (first_) {
    s.lamps.assign(model.lights.size(), 1.0f);
    for (const MachinerySpec::Lamp& l : spec.lamps)
      if (static_cast<size_t>(l.index) < s.lamps.size()) s.lamps[static_cast<size_t>(l.index)] = Pulse(l, clock_, offset, w, unit.charge);
  }
  if (spec.glows) {  // its lit parts' glow, by bone from the first of them (MeshRenderer::BuildRows)
    uint32_t lo = 0xffffffffu, hi = 0;
    for (const MachinerySpec::Glow& g : spec.glowParts) lo = std::min(lo, static_cast<uint32_t>(g.bone)), hi = std::max(hi, static_cast<uint32_t>(g.bone));
    glowLists_.emplace_back(static_cast<size_t>(hi - lo + 1), 1.0f);
    std::vector<float>& gl = glowLists_.back();
    for (const MachinerySpec::Glow& g : spec.glowParts) gl[static_cast<uint32_t>(g.bone) - lo] = Pulse(g.timing, clock_, offset, w, unit.charge);
    if (factory_flow::on)  // [factoryflow] the sequence lamps: dim, and on an air or naval deck at work running along its side
      for (const auto& g : spec.glowParts) {
        const std::string& n = model.bones[g.bone].name;
        if (n.find("sequence_") == std::string::npos) continue;
        float b = .075f;
        if (follow && cmd->harbor) {
          const auto& d = factory_flow::DeckOrders::docks.at(unit.id);
          const float t = d.frame - (d.row->frames - 192);
          if (t >= 106 && t <= 191 && (n.find("east") != std::string::npos) == (d.sign == 1)) {
            const float a = std::fmod((t - 106) / 23.f + 1.f - .24f * float(n.back() - '1'), 1.f);
            b += .925f * std::pow(std::max(0.f, 1.f - std::abs(a - .18f) / .18f), .65f);
          }
        }
        gl[g.bone - lo] = b;
      }
    pose->glows = gl.data();
    pose->glowFrom = lo;
    pose->glowCount = hi - lo + 1;
  }
  ++posed;

  const float belt = spec.beltBone >= 0 ? static_cast<float>(s.belt) : -1.0f;
  // [buildarms] its parts' build beams while it builds (the first view: the ribbons' beams are the frame's, drawn in each)
  if (first_ && w > 0.5f && ribbons_) {
    auto world = [&](Vec3 p) { return at + Rotate(turn, p * model.scale); };
    if (follow && cmd->harbor) {  // [factoryflow] an air or naval deck's torches on its product, by the product's track (contacts.bin)
      const auto& dock = factory_flow::DeckOrders::docks.at(unit.id);
      const auto& row = *dock.row;
      unsigned step = (unsigned)std::max(0.f, dock.frame);
      if (!dock.cancel && step < row.frames - 1)
        for (unsigned j = 0; j < row.n; ++j) {
          auto& t = row.heads[j];
          unsigned i = t.bone;
          unsigned f = 3 + j * 3;
          if (i >= spec.parts.size() || hidden[i]) continue;
          auto valid = [&](unsigned k) { return row.track[k][f] || row.track[k][f + 1] || row.track[k][f + 2]; };
          if (!valid(step) || !valid(step + 1)) continue;
          Vec3 offset{t.pivot[0], t.pivot[1], t.pivot[2]};
          Vec3 tip = world(placed[i] + Rotate(turned[i], offset * toModel));
          Vec3 end = world(Vec3{row.sample(dock.frame, f) * dock.sign, row.sample(dock.frame, f + 1), row.sample(dock.frame, f + 2) * dock.sign} * toModel);
          const float length = Length(tip - end);
          if (length < .002f || length > 12.f) continue;
          if (!ribbons_->Beam("/effects/emitters/build_beam_01_emit.bp", tip, end, faction))
            ribbons_->PlainBeam(tip, end, Vec3{1.f, .14f, .04f}, row.host[6] == '2' ? .014f : .028f);
          if (build_ && build_->On()) build_->AddBeam(tip, end, faction, {1.f, .13f, .045f}, (uint64_t(unit.id) << 32) ^ uint64_t(0x6000 + j));
        }
    }
    for (size_t i = 0; i < spec.parts.size(); ++i) {
      const MachinerySpec::Part& part = spec.parts[i];
      if (part.beams.empty() || hidden[i]) continue;
      const float t = cycle(part.work);
      for (size_t k = 0; k < part.beams.size(); ++k) {
        const MachinerySpec::Beam& beam = part.beams[k];
        bool on = beam.windows.empty();
        for (const auto& win : beam.windows) on = on || (win.first <= win.second ? t >= win.first && t < win.second : t >= win.first || t < win.second);
        if (!on) continue;
        Vec3 tp;
        Quat tq;
        simPose(static_cast<size_t>(beam.at), &tp, &tq);
        const Quat rest = model.bones[part.bone].rotation;
        const Vec3 tip = world(placed[i] + Rotate(turned[i], Rotate(Conjugate(rest), beam.offset * toModel)));
        const Vec3 end = world(tp + Vec3{0, beam.lift * toModel, 0});
        // the game's build beam (the faction's look where the remastered effects have one), its light and sparks as the
        // game's own beams have them (effects.cpp)
        static const std::string kBuildBeam = "/effects/emitters/build_beam_01_emit.bp";
        const std::string& bp = beam.blueprint.empty() ? kBuildBeam : beam.blueprint;
        if (!ribbons_->Beam(bp, tip, end, faction)) ribbons_->PlainBeam(tip, end, Vec3{0.35f, 0.75f, 1.0f}, beam.width);
        if (build_ && build_->On()) {
          std::string unusedRamp;
          Vec3 glow{0, 0, 0};
          if (!ribbons_->Glows(bp, &unusedRamp, &glow, faction)) glow = Vec3{0, 0, 0};
          build_->AddBeam(tip, end, faction, glow, (static_cast<uint64_t>(unit.id) << 32) ^ (static_cast<uint64_t>(i + 1) << 8) ^ k ^ (1ull << 62));
        }
      }
    }
  }
  // its emitters (the first view): playing while their part's cycle is within a window, on the part they are on
  if (!first_ || !particles_) return belt;
  size_t n = 0;
  for (const MachinerySpec::Part& part : spec.parts) n += part.emitters.size();
  s.emitters.resize(n, 0);
  size_t e = 0;
  for (size_t i = 0; i < spec.parts.size(); ++i)
    for (const MachinerySpec::Emitter& em : spec.parts[i].emitters) {
      uint32_t& handle = s.emitters[e++];
      const bool atWork = w >= 0.5f;
      bool on = !hidden[i] && (em.state == MachinerySpec::State::Always || (em.state == MachinerySpec::State::Building) == atWork);
      if (on && !em.windows.empty()) {
        const MachinerySpec::Part& of = spec.parts[em.of];
        const float u = cycle(atWork || of.idle.mode == MachinerySpec::Motion::Still ? of.work : of.idle);
        bool in = false;
        for (const auto& win : em.windows) in = in || (u >= win.first && u <= win.second);
        on = in;
      }
      const Vec3 where = at + Rotate(turn, placed[i] * model.scale);
      const Quat facing = Mul(turn, turned[i]);
      if (on && !handle) handle = particles_->Start(em.blueprint, where, facing, 1, -1, true, faction);
      else if (on) particles_->Move(handle, where, facing);
      else if (handle) particles_->Stop(handle), handle = 0;
    }
  return belt;
}

}  // namespace render
