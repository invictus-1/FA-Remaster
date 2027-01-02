#include "effects.h"

#include <cmath>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <set>

#include "blasts.h"
#include "build_effects.h"
#include "cpu_times.h"  // [fxparts]
#include "core/fpenv.h"  // [fxthreads]
#include "jobs.h"  // [fxthreads]
#include "effect_files.h"
#include "exhausts.h"  // (unitsfx)
#include "factory_flow.h"  // [factoryflow]
#include "volfx_log.h"  // (MOHO64_DEBUG_VOLFX)
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

// (MOHO64_DEBUG_SHOTGLOW=1: once for each effect blueprint on a shot: whether it lights, its ramp and the light's colour)
static void SayGlow(const char* what, const std::string& blueprint, const std::string& ramp, bool glows, Vec3 color) {
  static const bool on = std::getenv("MOHO64_DEBUG_SHOTGLOW") != nullptr;
  if (!on) return;
  static std::set<std::string> said;
  if (!said.insert(blueprint).second) return;
  printf("render: shot glow: %s %s: %s, ramp %s, colour %.2f %.2f %.2f\n", what, blueprint.c_str(), glows ? "lights" : "no light",
         ramp.empty() ? "(none)" : ramp.c_str(), color.x, color.y, color.z);
}
namespace {

constexpr uint32_t kNone = 0xffffffffu;

Vec3 V(const float p[3]) { return {p[0], p[1], p[2]}; }
Quat Q(const float q[4]) { return {q[0], q[1], q[2], q[3]}; }

// [snowkick] The snow's twin of a ground effect the game picked by the map's terrain type: an emitter named as the terrain
// types name theirs (/lua/TerrainTypes.lua: tt_<type>_<kind><nn>_<nn>_emit.bp, kind footfall, groundkickup or hover) of a
// type that is no snow's or water's -> the Snowy02 type's emitter for that kind, the same one of its list where it has as
// many. "": none (not such an emitter, or already snow's or water's).
std::string SnowKick(const std::string& path) {
  std::string low = path;
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const size_t slash = low.find_last_of('/');
  const size_t at = slash == std::string::npos ? 0 : slash + 1;
  if (low.compare(at, 3, "tt_") != 0) return std::string();
  const size_t type = at + 3, kind = low.find('_', type);
  if (kind == std::string::npos || low.compare(type, 5, "snowy") == 0 || low.compare(type, 5, "water") == 0) return std::string();
  // (Snowy02's lists, as TerrainTypes.lua gives them: its GroundKickup03 is its 01's)
  static const struct {
    const char* kind;
    const char* emitters[2];
  } kSnow[] = {{"footfall01", {"footfall01_01", "footfall01_02"}}, {"footfall02", {"footfall02_01", nullptr}},
               {"groundkickup01", {"groundkickup01_01", nullptr}}, {"groundkickup02", {"groundkickup02_01", "groundkickup02_02"}},
               {"groundkickup03", {"groundkickup01_01", nullptr}}, {"groundkickup04", {"groundkickup04_01", nullptr}},
               {"hover01", {"hover01_01", nullptr}}};
  for (const auto& s : kSnow) {
    const size_t n = std::strlen(s.kind);
    // <kind>_<nn>_emit.bp after the type's name
    if (low.compare(kind + 1, n, s.kind) != 0 || low.size() != kind + 1 + n + 11 || low[kind + 1 + n] != '_' ||
        low.compare(kind + 1 + n + 3, 8, "_emit.bp") != 0)
      continue;
    const int which = (low[kind + n + 2] - '0') * 10 + (low[kind + n + 3] - '0');
    const char* e = which >= 2 && s.emitters[1] ? s.emitters[1] : s.emitters[0];
    return path.substr(0, at) + "tt_snowy02_" + e + "_emit.bp";
  }
  return std::string();
}

}  // namespace

bool IsTeleportEffect(const std::string& path) {
  std::string low = path;
  for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return low.find("/unitteleport") != std::string::npos;
}

// [restart] (effects.h)
void Effects::ForgetModels() {  // [unitslive]
  for (auto& [id, e] : effects_) e.model = nullptr;
}

void Effects::Clear() {
  pending_.clear();
  held_.clear();  // [heldworld]
  heldOf_.clear();
  heldLater_.clear();
  heldSwept_ = 0;
  heldNow_ = 0;
  effects_.clear();
  rests_.clear();  // [fxtable]
  restsEnded_ = 0;
  decalOf_.clear();
  decalMade_.clear();  // [devicelost]
  timedMade_.clear();
  hanging_.clear();
  shotGlow_.clear();
  shotCells_.clear();
  shotKinds_.clear();  // [shotlight]
  shotHarm_.clear();
  warpIns_.clear();  // [latewarp] (another game's list of names may lie where this one's did)
  warpKind_.clear();
  projectileAt_.clear();
  beamAt_.clear();
  entityAt_.clear();
  armyFactions_.clear();
  armyFactionsTick_ = 0xffffffffu;
  hits_.clear();
  live = started = curvesSet = notShown = shotLights = 0;
}

void Effects::Queue(std::vector<FrameEffectEvent>&& events) {
  if (!held_.empty() || !heldLater_.empty()) ReleaseHeld();  // [heldworld] (what a hold kept came before these)
  for (FrameEffectEvent& e : events) pending_.push_back(std::move(e));
}

// [heldworld] (effects.h)
void Effects::QueueHeld(std::vector<FrameEffectEvent>&& events, double tick) {
  heldNow_ = std::max(heldNow_, tick);
  for (FrameEffectEvent& event : events) {
    // (the simulation runs two beats ahead of what is shown; a host that holds the picture may give no moment at all)
    heldNow_ = std::max(heldNow_, static_cast<double>(event.tick) - 2);
    heldLater_.push_back(std::move(event));
  }
  while (!heldLater_.empty() && static_cast<double>(heldLater_.front().tick) <= heldNow_) {
    Hold(std::move(heldLater_.front()));
    heldLater_.pop_front();
  }
  // (a long hold: what has run out meanwhile is let go of now and then, so that the list stays about as long as the list
  // of what would be alive)
  if (held_.size() > heldSwept_ * 2 + 4096) SweepHeld();
}

// [heldworld] One event whose beat has come while the world is not shown: kept, or let go of with what it ends.
void Effects::Hold(FrameEffectEvent&& event) {
  auto pendingMade = [&](uint32_t id) {  // (made before the hold and not yet due: it will be)
    for (const FrameEffectEvent& p : pending_)
      if (p.id == id && p.kind == FrameEffectEvent::Create) return true;
    return false;
  };
  auto keep = [&](FrameEffectEvent&& e, bool listed) {
    if (listed) heldOf_[e.id].push_back(heldNext_);
    held_.emplace(heldNext_++, std::move(e));
  };
  const uint32_t id = event.id;
  auto of = heldOf_.find(id);
  if (event.kind == FrameEffectEvent::Destroy) {
    // all that was kept of it goes; the Destroy itself is for an effect or a mark from before the hold
    bool madeHere = false;
    if (of != heldOf_.end()) {
      for (uint64_t at : of->second)
        if (auto it = held_.find(at); it != held_.end()) {
          madeHere = madeHere || it->second.kind == FrameEffectEvent::Create;
          held_.erase(it);
        }
      heldOf_.erase(of);
    }
    if (!madeHere && (effects_.count(id) || decalOf_.count(id) || pendingMade(id))) keep(std::move(event), false);
    return;
  }
  if (event.kind == FrameEffectEvent::Call) {
    if (of == heldOf_.end() && !effects_.count(id) && !pendingMade(id)) return;  // (on something let go of)
    // (the last call of each kind is enough, as Remember keeps them: a script that scales an emitter every beat)
    if (of != heldOf_.end())
      for (auto at = of->second.begin(); at != of->second.end(); ++at)
        if (auto it = held_.find(*at); it != held_.end() && it->second.kind == FrameEffectEvent::Call && it->second.name == event.name &&
                                       it->second.text == event.text) {
          held_.erase(it);
          of->second.erase(at);
          break;
        }
    keep(std::move(event), true);
    return;
  }
  const std::string& f = event.name;
  const bool lasts = f == "CreateAttachedEmitter" || f == "CreateEmitterOnEntity" || f == "CreateTrail" || f == "CreateBeamEmitter" ||
                     f == "CreateBeamEmitterOnEntity" || f == "CreateBeamEntityToEntity" || f == "AttachBeamEntityToEntity" ||
                     f == "CreateAttachedBeam" || f == "CreateBeamToEntityBone" || f == "CreateDecal" || f == "CreateSplat" ||
                     f == "CreateEmitterAtBone" || f == "CreateEmitterAtEntity";
  if (lasts) keep(std::move(event), true);
}

void Effects::SweepHeld() {
  for (auto it = held_.begin(); it != held_.end();) {
    const FrameEffectEvent& e = it->second;
    bool over = false;
    if (e.kind == FrameEffectEvent::Create) {
      if (e.name == "CreateDecal" || e.name == "CreateSplat") {  // (numbers[4]: the seconds it lies; 0 or less: for good)
        over = e.numbers.size() >= 5 && e.numbers[4] > 0 && static_cast<double>(e.tick) * 0.1 + static_cast<double>(e.numbers[4]) < heldNow_ * 0.1;
      } else if (e.name == "CreateAttachedEmitter" || e.name == "CreateEmitterOnEntity" || e.name == "CreateEmitterAtBone" || e.name == "CreateEmitterAtEntity") {
        const float shows = particles_->ShowsFor(e.blueprint);
        over = shows >= 0 && heldNow_ - static_cast<double>(e.tick) > static_cast<double>(shows);
        // (but not one a script gave another lifetime)
        if (over)
          if (auto of = heldOf_.find(e.id); of != heldOf_.end())
            for (uint64_t at : of->second)
              if (auto call = held_.find(at); call != held_.end() && call->second.kind == FrameEffectEvent::Call && call->second.name == "SetEmitterParam") over = false;
      }
    }
    if (!over) {
      ++it;
      continue;
    }
    const uint32_t id = e.id;
    it = held_.erase(it);
    if (auto of = heldOf_.find(id); of != heldOf_.end()) {  // (and the calls on it)
      for (uint64_t at : of->second)
        if (auto call = held_.find(at); call != held_.end()) {
          if (it != held_.end() && it->first == at) ++it;
          held_.erase(call);
        }
      heldOf_.erase(of);
    }
  }
  heldSwept_ = held_.size();
}

void Effects::ReleaseHeld() {
  SweepHeld();
  for (auto& [at, e] : held_) {
    // (what was made more than a second ago is no news: a mark is laid without a blast's wave, dust or burn, as one laid
    // again in a world made anew, Keep; an emitter at a place is started however long ago it began, Update's stale rule)
    if (e.kind == FrameEffectEvent::Create && heldNow_ - static_cast<double>(e.tick) > 10) e.replayed = true;
    pending_.push_back(std::move(e));
  }
  for (FrameEffectEvent& e : heldLater_) pending_.push_back(std::move(e));  // (not yet due: as they came, nothing let go of)
  held_.clear();
  heldOf_.clear();
  heldLater_.clear();
  heldSwept_ = 0;
  heldNow_ = 0;
}

const FrameUnit* Effects::UnitOf(const Frame& frame, uint32_t entity) const {  // [fxlean]
  auto find = [&]() -> const FrameUnit* {
    auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
    return unit != frame.units.end() && unit->id == entity ? &*unit : nullptr;
  };
  std::vector<UnitSlot>& slots = slotsHere_ ? *slotsHere_ : unitSlot_;  // [fxthreads] (a worker's own)
  if (!inUpdate_ || slots.empty()) return find();
  UnitSlot& slot = slots[entity & (slots.size() - 1)];
  if (slot.entity != entity) {
    const FrameUnit* unit = find();
    slot.entity = entity;
    slot.index = unit ? static_cast<uint32_t>(unit - frame.units.data()) : 0xffffffffu;
  }
  return slot.index == 0xffffffffu ? nullptr : &frame.units[slot.index];
}

bool Effects::Hidden(const Frame& frame, uint32_t entity) const {
  if (entity == kNone) return false;
  if (const FrameUnit* unit = UnitOf(frame, entity)) return !unit->Seen();
  auto shot = projectileAt_.find(entity);
  if (shot != projectileAt_.end()) return !frame.projectiles[shot->second].seen;
  auto made = entityAt_.find(entity);
  if (made != entityAt_.end()) return !frame.entities[made->second].seen;
  // [fogbeam] a weapon's beam (by its unit)
  auto beam = beamAt_.find(entity);
  if (beam != beamAt_.end() && beam->second < frame.beams.size() && frame.beams[beam->second].id == entity) return !frame.beams[beam->second].seen;
  return false;
}

// [fogwar] Is that entity in the frame's lists (a unit, a shot, a script's entity with a mesh), so that Hidden can say?
bool Effects::Listed(const Frame& frame, uint32_t entity) const {
  if (entity == kNone) return false;
  return UnitOf(frame, entity) || projectileAt_.count(entity) || entityAt_.count(entity) || beamAt_.count(entity);
}

// [movedhost] Where a script's entity without a mesh is now; null: it is none, or it has stood since it was first seen.
const FramePlace* Effects::Place(const Frame& frame, uint32_t entity) {
  if (frame.places.empty() || entity == kNone) return nullptr;
  const auto at = std::lower_bound(frame.places.begin(), frame.places.end(), entity, [](const FramePlace& p, uint32_t id) { return p.id < id; });
  return at != frame.places.end() && at->id == entity ? &*at : nullptr;
}

void Effects::SeeWarpIns(double now, const Frame& frame) {
  // (thirty seconds after the last of it, or in a game played back from earlier: forgotten)
  if (!warpIns_.empty())
    warpIns_.erase(std::remove_if(warpIns_.begin(), warpIns_.end(), [&](const WarpIn& w) { return now - w.last > 30 || w.first > now + 1; }), warpIns_.end());
  if (!frame.blueprints) return;
  if (warpNames_ != frame.blueprints) warpNames_ = frame.blueprints, warpKind_.clear();
  if (warpKind_.size() < frame.blueprints->size()) warpKind_.resize(frame.blueprints->size(), 0);
  for (const FrameProjectile& p : frame.projectiles) {
    if (p.blueprint >= warpKind_.size()) continue;
    uint8_t& kind = warpKind_[p.blueprint];
    if (!kind) kind = IsTeleportEffect((*frame.blueprints)[p.blueprint]) ? 2 : 1;
    if (kind != 2) continue;
    const Vec3 at = V(p.position);
    WarpIn* known = nullptr;
    for (WarpIn& w : warpIns_)
      if (Length(w.at - at) < 4) known = &w;
    if (known) known->last = now;
    else warpIns_.push_back({at, now, now});
  }
}

bool Effects::WarpInNear(Vec3 at, double born) const {
  for (const WarpIn& w : warpIns_)
    if (std::hypot(w.at.x - at.x, w.at.z - at.z) < 6 && born > w.first - 1.5 && born < w.last + 1.5) return true;
  return false;
}

bool Effects::Explosion(const FrameEffectEvent& event, const Frame& frame) const {
  // (what a reclaim ends with, /lua/EffectUtilitiesGeneric.lua PlayReclaimEndEffects: made on the thing reclaimed, which
  // may be gone from the frame already - a unit reclaimed)
  const std::vector<float>& n = event.numbers;
  if (n.size() >= 2 && n[0] == 4 && n[1] == 6 && event.blueprint == "glow_02" && event.text == "ramp_flare_02") return false;
  const uint32_t entity = event.entity;
  if (entity == kNone) return true;
  auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
  if (unit != frame.units.end() && unit->id == entity) return unit->dead;
  if (auto shot = projectileAt_.find(entity); shot != projectileAt_.end()) {  // (but a warp-in's light, thrown by its own effect)
    const uint32_t bp = frame.projectiles[shot->second].blueprint;
    return !(frame.blueprints && bp < frame.blueprints->size() && IsTeleportEffect((*frame.blueprints)[bp]));
  }
  if (entityAt_.count(entity)) return true;
  return !(isProp && isProp(entity));  // (a shot gone with its impact is in no list: an explosion)
}

bool Effects::AttachPoint(const Frame& frame, uint32_t entity, int bone, Vec3* position, Quat* orientation, const Model** remembered) {
  if (entity == kNone) return false;
  // a unit: the frame's units are in entity-id order
  if (const FrameUnit* unit = UnitOf(frame, entity)) {
    Vec3 unitPosition = V(unit->position);
    Quat unitOrientation = Q(unit->orientation);
    const Model* model = remembered ? *remembered : nullptr;
    if (!frame.blueprints || unit->blueprint >= frame.blueprints->size()) return false;  // (a frame taken mid-change)
    const std::string& blueprint = (*frame.blueprints)[unit->blueprint];
    auto loadModel = [&] {
      if (model) return;
      // ([freshkinds] on a worker, StepOnPool, only models made already are asked for)
      model = blueprint.empty() ? nullptr : slotsHere_ ? models_->Unit(blueprint) : models_->UnitTogether(blueprint);
      if (remembered) *remembered = model;
    };
    if (drawnMoves && drawnAt) {  // [whitecaps] (where the picture draws it: a ship riding the lifted waves)
      // [drawnonce] (the cost map of 2026-12-04: about a tenth of the frames' thread late in a full game) once a unit
      // in an Update, not once for each of the effects hung on it: the waves' lift under the unit is the same for all
      // [fxthreads] (a Step on a worker: worked out ahead, StepOnPool; StepsAlone saw to it that it is there)
      const std::unordered_map<uint32_t, Drawn>& cache = slotsHere_ ? drawnAhead_ : drawnCache_;
      auto known = inUpdate_ ? cache.find(entity) : cache.end();
      if (known != cache.end()) {
        unitPosition = known->second.position;
        unitOrientation = known->second.orientation;
        // [fxtable] (each effect remembers its unit's model, not only the one that asked first: how large its unit is,
        // stillSize, does not hang on the order they are gone through in)
        if (remembered) loadModel();
      } else {
        loadModel();
        drawnAt(blueprint, *unit, model, &unitPosition, &unitOrientation);
        if (inUpdate_) drawnCache_[entity] = {unitPosition, unitOrientation};
      }
    }
    *position = unitPosition;
    *orientation = unitOrientation;
    if (bone < 0) return true;
    // the bone in the unit's frame: its pose between the two beats, or where it stands at rest
    loadModel();
    if (!model || !model->ok || static_cast<size_t>(bone) >= model->bones.size()) return true;
    const ModelBone& rest = model->bones[static_cast<size_t>(bone)];
    auto posed = [&](uint32_t first, uint32_t count, Vec3* p, Quat* q) {
      *p = rest.position * model->scale;
      *q = rest.rotation;
      for (uint32_t i = first; i < first + count && i < frame.bones.size(); ++i)
        if (frame.bones[i].bone == static_cast<uint32_t>(bone)) {
          *p = V(frame.bones[i].position);
          *q = Q(frame.bones[i].orientation);
          return;
        }
    };
    Vec3 pa, pb;
    Quat qa, qb;
    posed(unit->firstBone, unit->boneCount, &pa, &qa);
    posed(unit->nextFirstBone, unit->nextBoneCount, &pb, &qb);
    *position = unitPosition + Rotate(unitOrientation, Lerp(pa, pb, frame.blend));
    *orientation = Mul(unitOrientation, Nlerp(qa, qb, frame.blend));
    return true;
  }
  auto projectile = projectileAt_.find(entity);
  if (projectile != projectileAt_.end()) {
    const FrameProjectile& p = frame.projectiles[projectile->second];
    *position = V(p.position);
    *orientation = Q(p.orientation);
    return true;
  }
  auto made = entityAt_.find(entity);
  if (made != entityAt_.end()) {  // something a script made (the nodes of an adjacency's link)
    const FrameEntity& f = frame.entities[made->second];
    *position = V(f.position);
    *orientation = Q(f.orientation);
    return true;
  }
  auto beam = beamAt_.find(entity);
  if (beam != beamAt_.end()) {  // a weapon's beam: bone 0 is its start, 1 and 2 its end
    const FrameBeam& b = frame.beams[beam->second];
    *position = bone >= 1 ? V(b.end) : V(b.start);
    // (both turned as the beam lies, its +z from its start to its end: the game's beam is an entity on the
    // muzzle facing along it, so what its scripts make on its ends faces that way too)
    const Vec3 along = V(b.end) - V(b.start);
    *orientation = Quat{};
    if (Length(along) > 1e-4f) {
      const Vec3 d = Normalize(along);
      const float heading = std::atan2(d.x, d.z), pitch = -std::asin(std::clamp(d.y, -1.0f, 1.0f));
      *orientation = Mul(Quat{0, std::sin(heading * 0.5f), 0, std::cos(heading * 0.5f)}, Quat{std::sin(pitch * 0.5f), 0, 0, std::cos(pitch * 0.5f)});
    }
    return true;
  }
  return false;
}

std::string Effects::FactionOfUnit(const std::string& id) {  // [wakes]
  std::string f = UnitFaction(id);  // (the game's own: by the id, without looking anything up)
  if (f.empty() && models_) f = models_->Faction(id);  // (a mod's: as its blueprint names it, read once a kind)
  return f;
}

float Effects::DyingWidth(const FrameEffectEvent& event, const Frame& frame, std::string* unitId) {
  if (event.entity == kNone || !frame.blueprints) return 0;
  auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), event.entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
  if (unit == frame.units.end() || unit->id != event.entity || !unit->dead || unit->blueprint >= frame.blueprints->size()) return 0;
  const Model* model = models_->UnitTogether((*frame.blueprints)[unit->blueprint]);  // [freshkinds]
  if (!model || !model->ok) return 0;
  if (unitId) {  // [blastsize]
    *unitId = (*frame.blueprints)[unit->blueprint];
    for (char& c : *unitId) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  return 0.5f * std::max(size.x, size.z);
}

float Effects::BuiltScale(const FrameEffectEvent& event, const Frame& frame) {
  if (!seraBuild || event.entity == kNone || !frame.blueprints || event.blueprint.find("seraphim_being_built_ambient_") == std::string::npos) return 1;
  auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), event.entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
  if (unit == frame.units.end() || unit->id != event.entity || unit->blueprint >= frame.blueprints->size()) return 1;
  const Model* model = models_->UnitTogether((*frame.blueprints)[unit->blueprint]);  // [freshkinds]
  if (!model || !model->ok || model->lods.empty() || !model->lods[0].buildMap) return 1;
  const Vec3 size = (model->boundsMax - model->boundsMin) * model->scale;
  return std::clamp(0.5f * std::sqrt(size.x * size.z) / 0.6f, 1.0f, 5.0f);  // (0.6: the T1 tank's)
}

std::string Effects::FactionOf(const FrameEffectEvent& event, const Frame& frame) {
  if (!event.faction.empty()) return event.faction;
  if (!frame.blueprints) return std::string();
  int army = event.army > 0 ? event.army - 1 : -1;  // (the script's army is counted from 1)
  std::string own;
  if (event.entity != kNone) {
    auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), event.entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
    if (unit != frame.units.end() && unit->id == event.entity) {
      if (unit->blueprint < frame.blueprints->size()) own = FactionOfUnit((*frame.blueprints)[unit->blueprint]);
      if (army < 0) army = static_cast<int>(unit->Army());
    } else if (auto shot = projectileAt_.find(event.entity); shot != projectileAt_.end()) {
      const FrameProjectile& p = frame.projectiles[shot->second];
      if (p.blueprint < frame.blueprints->size()) own = PathFaction((*frame.blueprints)[p.blueprint]);
      if (army < 0 && p.army != 0xff) army = static_cast<int>(p.army);
    } else if (auto made = entityAt_.find(event.entity); made != entityAt_.end()) {
      const FrameEntity& f = frame.entities[made->second];
      if (f.mesh < frame.blueprints->size()) own = MeshFaction((*frame.blueprints)[f.mesh]);
      if (army < 0 && f.army != 0xff) army = static_cast<int>(f.army);
    }
  }
  return own.empty() ? ArmyFaction(frame, army) : own;
}

const std::string& Effects::ArmyFaction(const Frame& frame, int army) {
  static const std::string none;
  if (army < 0) return none;
  if (frame.tick != armyFactionsTick_) {
    armyFactionsTick_ = frame.tick;
    armyFactions_.clear();
    // (counted: uef, aeon, cybran, seraphim, per army)
    static const char* const kNames[4] = {"uef", "aeon", "cybran", "seraphim"};
    std::vector<std::array<int, 4>> counts;
    for (const FrameUnit& u : frame.units) {
      if (u.blueprint >= frame.blueprints->size()) continue;
      const std::string f = FactionOfUnit((*frame.blueprints)[u.blueprint]);
      for (int k = 0; k < 4; ++k)
        if (f == kNames[k]) {
          if (counts.size() <= u.Army()) counts.resize(u.Army() + 1, {0, 0, 0, 0});
          ++counts[u.Army()][static_cast<size_t>(k)];
        }
    }
    armyFactions_.resize(counts.size());
    for (size_t a = 0; a < counts.size(); ++a) {
      int best = -1, most = 0;
      for (int k = 0; k < 4; ++k)
        if (counts[a][static_cast<size_t>(k)] > most) {
          most = counts[a][static_cast<size_t>(k)];
          best = k;
        }
      if (best >= 0) armyFactions_[a] = kNames[best];
    }
  }
  return static_cast<size_t>(army) < armyFactions_.size() ? armyFactions_[static_cast<size_t>(army)] : none;
}

// [devicelost] (effects.h, Keep) An event that has just taken effect, kept if what it made lasts: with its effect where
// that hangs on something, in the marks' lists where it laid a mark. Moved, not copied: it was about to be let go of.
void Effects::Remember(FrameEffectEvent&& event) {
  if (event.kind == FrameEffectEvent::Destroy) return;  // (End has let go of what was kept of it)
  if (event.kind == FrameEffectEvent::Call) {
    auto it = effects_.find(event.id);
    if (it == effects_.end() || it->second.made.empty()) return;
    std::vector<FrameEffectEvent>& made = it->second.made;
    // (the last call of each kind is enough: a script that scales an emitter every beat would fill the list)
    for (size_t i = 1; i < made.size(); ++i)
      if (made[i].name == event.name && made[i].text == event.text) {
        made[i] = std::move(event);
        return;
      }
    made.push_back(std::move(event));
    return;
  }
  if (auto it = effects_.find(event.id); it != effects_.end()) {
    Effect& e = it->second;
    if (e.made.empty() && (e.attached || e.kind == Kind::Beam || e.kind == Kind::TextureBeam)) e.made.push_back(std::move(event));
    return;
  }
  if (event.name != "CreateDecal" && event.name != "CreateSplat") return;
  if (decalOf_.count(event.id)) {
    decalMade_[event.id] = std::move(event);
  } else if (event.numbers.size() >= 5 && event.numbers[4] > 0 && event.seen) {
    timedMade_.push_back(std::move(event));
    if (timedMade_.size() % 256 == 0) {  // (those run out, from the front: laid in the order of their beats)
      const double now = static_cast<double>(timedMade_.back().tick) * 0.1;
      while (!timedMade_.empty() && static_cast<double>(timedMade_.front().tick) * 0.1 + static_cast<double>(timedMade_.front().numbers[4]) < now)
        timedMade_.pop_front();
    }
  }
}

void Effects::Keep(std::vector<FrameEffectEvent>* out, uint32_t tick) const {
  const size_t first = out->size();
  const double now = static_cast<double>(tick) * 0.1;
  for (const FrameEffectEvent& e : timedMade_)
    if (static_cast<double>(e.tick) * 0.1 + static_cast<double>(e.numbers[4]) > now) out->push_back(e);
  for (const auto& [id, e] : decalMade_) out->push_back(e);
  const size_t marks = out->size();
  for (const auto& [id, e] : effects_)
    for (const FrameEffectEvent& made : e.made) {
      out->push_back(made);
      out->back().tick = tick;
    }
  for (size_t i = first; i < out->size(); ++i) (*out)[i].replayed = true;
  // (in the order the scripts made them: the marks by their beats, then the effects by their numbers, each one's event
  // that made it before its calls, which the stable sort leaves so)
  std::stable_sort(out->begin() + static_cast<std::ptrdiff_t>(first), out->begin() + static_cast<std::ptrdiff_t>(marks),
                   [](const FrameEffectEvent& a, const FrameEffectEvent& b) { return a.tick != b.tick ? a.tick < b.tick : a.id < b.id; });
  std::stable_sort(out->begin() + static_cast<std::ptrdiff_t>(marks), out->end(),
                   [](const FrameEffectEvent& a, const FrameEffectEvent& b) { return a.id < b.id; });
  for (const FrameEffectEvent& e : pending_) out->push_back(e);  // (not yet due: as they came)
  for (const auto& [at, e] : held_) out->push_back(e);  // [heldworld] (and what a hold has kept, which came after those)
  for (const FrameEffectEvent& e : heldLater_) out->push_back(e);
}

void Effects::End(uint32_t id) {
  if (auto d = decalOf_.find(id); d != decalOf_.end()) {  // a mark on the ground (DecalHandle:Destroy)
    decals_->Remove(d->second);
    decalOf_.erase(d);
    decalMade_.erase(id);  // [devicelost]
    return;
  }
  auto it = effects_.find(id);
  if (it == effects_.end()) return;
  const Effect& e = it->second;
  if (e.kind == Kind::Emitter) particles_->Stop(e.handle);
  if (e.kind == Kind::Trail) ribbons_->StopTrail(e.handle);
  if (e.attached) {
    auto h = hanging_.find(e.entity);
    if (h != hanging_.end() && --h->second <= 0) hanging_.erase(h);
  }
  rests_[e.row].effect = nullptr, rests_[e.row].stillKnown = false, ++restsEnded_;  // [fxtable]
  effects_.erase(it);
}

// [fxtable] The rows of the ended taken out once they are many, the others' order kept.
void Effects::SweepRests() {
  if (restsEnded_ < 64 || restsEnded_ * 4 < rests_.size()) return;
  size_t to = 0;
  for (Rest& r : rests_) {
    if (!r.effect) continue;
    r.effect->row = static_cast<uint32_t>(to);
    rests_[to++] = r;
  }
  rests_.resize(to);
  restsEnded_ = 0;
}

void Effects::Apply(const FrameEffectEvent& event, const Frame& frame) {
  if (event.kind == FrameEffectEvent::Destroy) {
    End(event.id);
    return;
  }
  if (event.kind == FrameEffectEvent::Call) {
    if (VolfxLog* log = VolfxLog::Get(); log && event.name == "ScaleEmitter" && !event.numbers.empty()) log->Scaled(event.id, event.numbers[0]);  // (MOHO64_DEBUG_VOLFX)
    auto it = effects_.find(event.id);
    if (it == effects_.end()) return;
    Effect& e = it->second;
    const std::vector<float>& n = event.numbers;
    if (event.name == "ScaleEmitter" && !n.empty()) {
      if (e.kind == Kind::Emitter) particles_->SetScale(e.handle, n[0]);
    } else if (event.name == "OffsetEmitter" && n.size() >= 3) {
      e.offset = {n[0], n[1], n[2]};
      // (one that stays where it was made is moved now, in the frame of what it was made on: a shield's
      // hit sparks are made at its flash's centre and moved out to the hit, the flash turned toward it)
      if (!e.attached && e.kind == Kind::Emitter) {
        particles_->Move(e.handle, e.position + Rotate(e.orientation, e.offset), e.orientation);
        if (hits_.size() < 256) hits_.push_back({e.position + Rotate(e.orientation, e.offset), e.entity});
      }
    } else if (event.name == "SetEmitterParam" && !n.empty()) {
      std::string parameter = event.text;
      for (char& c : parameter) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      // the emitter's place in the frame of what it hangs on, or one of the parameters the particles know
      if (parameter == "POSITION_X") e.offset.x = n[0];
      else if (parameter == "POSITION_Y") e.offset.y = n[0];
      else if (parameter == "POSITION_Z") e.offset.z = n[0];
      else if (e.kind == Kind::Emitter) particles_->SetParam(e.handle, parameter, n[0]), rests_[e.row].farCutoff = 0;  // ([fxfar] its cutoff may be another)
    } else if (event.name == "SetBeamParam" && !n.empty() && e.kind == Kind::Beam) {
      // (unitsfx) a beam's length or thickness as a script sets it: kept for the real exhausts (exhausts.h), which ease
      // a drive's plume to it; the band itself is drawn as before
      std::string parameter = event.text;
      for (char& c : parameter) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      if (parameter == "LENGTH") e.beamLength = n[0];
      else if (parameter == "THICKNESS") e.beamThickness = n[0];
    } else if (event.name == "ResizeEmitterCurve" && !n.empty()) {  // (FAF 3841's Emissary shell held in a shield)
      if (e.kind == Kind::Emitter) particles_->ResizeCurve(e.handle, event.text, n[0]);
    } else if (event.name == "SetEmitterCurveParam" && n.size() >= 2) {
      if (e.kind == Kind::Emitter) {
        particles_->SetCurve(e.handle, event.text, n[0], n[1]);
        ++curvesSet;
      }
    } else if (event.name == "AttachBeamToEntity") {  // a beam made without a place gets one
      if (e.attached) {  // (hung on something before: that one let go of, as End does)
        auto h = hanging_.find(e.entity);
        if (h != hanging_.end() && --h->second <= 0) hanging_.erase(h);
      }
      e.entity = event.entity;
      e.bone = event.bone;
      e.attached = true;
      e.model = nullptr;  // [fxtable] (what it hangs on now has another)
      e.position = V(event.position);
      rests_[e.row].entity = e.entity;  // [fxtable] (not its position: only an emitter's is asked for, and this is a beam)
      ++hanging_[e.entity];
    }
    return;
  }

  // Create
  const std::string& f = event.name;
  // (one made in the original effects' look whatever the world's: the effects stand's side by side)
  struct Look {
    Particles* p;
    Ribbons* r;
    bool particles, ribbons;
    ~Look() {
      p->remastered = particles;
      r->remastered = ribbons;
    }
  } look{particles_, ribbons_, particles_->remastered, ribbons_->remastered};
  if (event.original) particles_->remastered = ribbons_->remastered = false;
  // what is made at a place and stays there (an explosion, a flash of light, a mark on the ground)
  // is not made where the army the picture is for does not see; what hangs on a unit or a shot is
  // made all the same and hidden while that is not seen (Update)
  // (but a resource deposit's mark is part of the map: every army sees every deposit from the first
  // moment, explored or not, as the original shows them)
  const bool deposit = f == "CreateSplat" && Decals::IsDepositMark(event.blueprint);
  // [fogwar] (an emitter made at a unit's or a shot's bone stays where it was made, but it is that thing's: it is made
  // whatever the place, and shown or hidden at every frame by what the army sees of the thing now, Update; Chris's big
  // test, 2026-11-01: glows of Cybran units in the fog of war. By the place, as before, when the thing is in no list)
  const bool onThing = (f == "CreateEmitterAtBone" || f == "CreateEmitterAtEntity") && Listed(frame, event.entity);
  // [nukefog] (a nuke's flash is there whether seen or not: the original asks for sight, at the place, only in
  // CreateLightParticleIntel, 0x66fea0; the plain one, 0x66fae0, asks nothing. It would show every small shot's flash in the fog of
  // war too: those stay hidden, as Chris has played it - glows in the fog were a fault to him, big test 2026-11-01)
  const bool openFlash = f == "CreateLightParticle" && !event.numbers.empty() && event.numbers[0] >= 100 && !entityAt_.count(event.entity) && Explosion(event, frame);
  if (!event.seen && !deposit && !onThing && !openFlash &&
      (f == "CreateEmitterAtBone" || f == "CreateEmitterAtEntity" || f.compare(0, 19, "CreateLightParticle") == 0 ||
       f == "CreateDecal" || f == "CreateSplat" || f == "CreateSplatOnBone"))
    return;
  if (verbose && (f.compare(0, 19, "CreateLightParticle") == 0 || f == "CreateDecal" || f == "CreateSplat" || f == "CreateSplatOnBone")) {
    std::string what = f + " " + event.blueprint + " | " + event.text + " | " + event.text2;
    if (!said_[what]++) {
      printf("render: effects: %s; numbers", what.c_str());
      for (float n : event.numbers) printf(" %g", n);
      printf("\n");
    }
  }
  // (what is not drawn is counted, and with `verbose` named once)
  auto missed = [&]() {
    ++notShown;
    if (!verbose) return;
    const std::string what = "not drawn: " + f + " " + event.blueprint + " | " + event.text2;
    if (!said_[what]++) printf("render: effects: %s\n", what.c_str());
  };
  Effect e;
  e.entity = event.entity;
  e.entity2 = event.entity2;
  e.bone = event.bone;
  e.bone2 = event.bone2;
  e.position = V(event.position);
  e.hasEnd = event.hasPosition2;
  e.end = V(event.position2);
  e.blueprint = event.blueprint;
  // (whose blueprint it plays: in the remastered look only, and only for what reads blueprints)
  const bool readsBlueprint = f == "CreateAttachedEmitter" || f == "CreateEmitterOnEntity" || f == "CreateEmitterAtBone" ||
                              f == "CreateEmitterAtEntity" || f == "CreateTrail" || f == "CreateBeamEmitter" ||
                              f == "CreateBeamEmitterOnEntity" || f == "CreateBeamEntityToEntity" || f == "AttachBeamEntityToEntity";
  if (readsBlueprint && (particles_->remastered || ribbons_->remastered)) {
    e.faction = FactionOf(event, frame);
    // [byunit] a shell's trail or emitter as the unit that fired it has it, where the visuals track made one (the Pillar's
    // wider Gauss trails: ModelCache::ShotEffectByUnit)
    if (event.entity != kNone && frame.blueprints) {
      if (auto shot = projectileAt_.find(event.entity); shot != projectileAt_.end()) {
        const FrameProjectile& p = frame.projectiles[shot->second];
        if (p.launcher && p.launcher < frame.blueprints->size() && p.blueprint < frame.blueprints->size()) {
          std::string own = models_->ShotEffectByUnit((*frame.blueprints)[p.blueprint], event.blueprint, (*frame.blueprints)[p.launcher]);
          // ([unitfx] else the unit's own version of the emitter whatever it is on: the trails of the debris a dying
          // unit throws, its shells' trails without a folder per shell)
          if (own.empty() && unitEmitters && f != "CreateTrail" && f.compare(0, 10, "CreateBeam") != 0 && f != "AttachBeamEntityToEntity") {
            own = models_->EmitterByUnit(event.blueprint, (*frame.blueprints)[p.launcher]);
            if (!own.empty()) ++unitEmittersPlayed;
          }
          if (!own.empty()) e.blueprint = std::move(own);
        }
      } else if (event.shot && event.shotBy && event.shot < frame.blueprints->size() && event.shotBy < frame.blueprints->size()) {
        // [hitown] a shell in no list any more: what its hit makes, from the same folder. Only from there, not from the
        // unit's own folder ([unitfx]): that one holds its death's pieces, larger, and hits play several of the same names.
        std::string own = models_->ShotEffectByUnit((*frame.blueprints)[event.shot], event.blueprint, (*frame.blueprints)[event.shotBy]);
        if (!own.empty()) e.blueprint = std::move(own);
      }
    }
    // [unitfx] an emitter made on or at a unit as that unit has it, where the visuals track made one (ModelCache::
    // EmitterByUnit): the pieces every unit's death plays, larger for an experimental, its script untouched. Before
    // the faction's own version of the same name.
    if (unitEmitters && event.entity != kNone && frame.blueprints &&
        (f == "CreateAttachedEmitter" || f == "CreateEmitterOnEntity" || f == "CreateEmitterAtBone" || f == "CreateEmitterAtEntity")) {
      auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), event.entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
      if (unit != frame.units.end() && unit->id == event.entity && unit->blueprint < frame.blueprints->size()) {
        std::string own = models_->EmitterByUnit(event.blueprint, (*frame.blueprints)[unit->blueprint]);
        if (!own.empty()) {
          e.blueprint = std::move(own);
          ++unitEmittersPlayed;
        }
      }
    }
  }
  // (MOHO64_DEBUG_FXOWN: each emitter blueprint once per owner, with what it was made on: for telling which file a
  // unit's own version of it belongs in, [byunit] / [unitfx])
  if (static const bool say = getenv("MOHO64_DEBUG_FXOWN") != nullptr; say && readsBlueprint && frame.blueprints) {
    std::string on = "nothing";
    if (event.entity != kNone) {
      auto unit = std::lower_bound(frame.units.begin(), frame.units.end(), event.entity, [](const FrameUnit& u, uint32_t id) { return u.id < id; });
      if (unit != frame.units.end() && unit->id == event.entity && unit->blueprint < frame.blueprints->size()) {
        on = "unit " + (*frame.blueprints)[unit->blueprint];
      } else if (auto shot = projectileAt_.find(event.entity); shot != projectileAt_.end()) {
        const FrameProjectile& p = frame.projectiles[shot->second];
        on = "projectile " + (p.blueprint < frame.blueprints->size() ? (*frame.blueprints)[p.blueprint] : std::string("?")) + " of " +
             (p.launcher && p.launcher < frame.blueprints->size() ? (*frame.blueprints)[p.launcher] : std::string("no unit"));
      } else if (entityAt_.count(event.entity)) {
        on = "a script's entity";
      } else if (event.shot && event.shot < frame.blueprints->size()) {  // [hitown]
        on = "gone projectile " + (*frame.blueprints)[event.shot] + " of " +
             (event.shotBy && event.shotBy < frame.blueprints->size() ? (*frame.blueprints)[event.shotBy] : std::string("no unit"));
      } else {
        on = "something in no list";
      }
    }
    static std::set<std::string> said;
    if (said.insert(f + " " + event.blueprint + " " + on).second)
      printf("render: fxown: %s %s on %s -> %s\n", f.c_str(), event.blueprint.c_str(), on.c_str(), e.blueprint.c_str());
  }
  // [fxturn] (Chris's test of 18 November: a hit-only shield's patch on the side away from the hit) The turn of the point it
  // is made at: the thing's in the frame where it is listed; else as the engine says it (FrameEffectEvent::orientation).
  // Before, an emitter made on a thing that is in no list had no turn at all, and OffsetEmitter moved it along the WORLD's
  // axes: a personal shield's script makes its hit sparks on a helper entity without a mesh, turned toward the hit, and
  // moves them out along that entity's z - so the sparks, and the place the shield's lattice lights up, which is read from
  // them, sat straight along the world's z from the shield's middle whatever side the shot came from.
  if (!AttachPoint(frame, e.entity, e.bone, &e.position, &e.orientation) && event.hasOrientation)
    e.orientation = Quat{event.orientation[0], event.orientation[1], event.orientation[2], event.orientation[3]};
  e.position = V(event.position);
  const double at = static_cast<double>(event.tick) * 0.1;
  if (f == "CreateAttachedEmitter" || f == "CreateEmitterOnEntity" || f == "CreateEmitterAtBone" || f == "CreateEmitterAtEntity") {
    e.kind = Kind::Emitter;
    e.attached = f == "CreateAttachedEmitter" || f == "CreateEmitterOnEntity";
    if (VolfxLog* log = VolfxLog::Get()) log->SetOrigin(event, frame);  // (MOHO64_DEBUG_VOLFX: what it is made on)
    // [fogflash] made on a thing the army does not see now: hidden from its start, and no flash of light (the update hides it
    // only a frame later, and the flash was already made)
    // ([fogbeam] on an entity in none of the frame's lists - a script's Entity() without a mesh, as the Cybran build beams'
    // far ends that carry their sparks: by its place when made, as long as it lasts)
    e.unlisted = e.attached && !Listed(frame, event.entity);
    e.unlistedUnseen = e.unlisted && !event.seen;
    const bool unseen = Hidden(frame, event.entity) || e.unlistedUnseen;
    // [snowkick] a ground effect of the map's terrain type, its snow's for the share of the snow lying (which ones: by the
    // effect's number, so that the same ones always are)
    if (snowLying > 0 && particles_->remastered && (event.id * 2654435761u >> 8) % 1000 < snowLying * 1000) {
      const std::string snow = SnowKick(event.blueprint);
      if (!snow.empty()) e.handle = particles_->Start(snow, e.position, e.orientation, 1, at, e.attached, e.faction, unseen);
    }
    if (!e.handle) e.handle = particles_->Start(e.blueprint, e.position, e.orientation, BuiltScale(event, frame), at, e.attached, e.faction, unseen);
    if (VolfxLog* log = VolfxLog::Get()) log->ClearOrigin();
    if (!e.handle) return;
  } else if (f == "CreateTrail") {
    e.kind = Kind::Trail;
    e.attached = true;
    // [trailstart] (Chris's test of 2026-12-03: the Pillar's shot "starts far from barrel") a trail begins where the thing
    // it hangs on is DRAWN in this frame, not where the engine had it when the script made the trail: a shell new in a
    // beat is drawn from its muzzle ([shellstart], sim_frames.cpp) while the engine's place for it is already one step
    // out (3 units for a tank's shell), and the trail's first point lay there: a gap between the barrel and the streak.
    if (trailStart) {
      Vec3 p;
      Quat q;
      if (AttachPoint(frame, e.entity, e.bone, &p, &q)) e.position = p + Rotate(q, e.offset);
    }
    // [shotstart] (Chris's big test of 2026-12-29: "Rhino has no laser it shoots but nothing is visible") a shot new in this
    // beat has its trail from the muzzle on, where its first step began (FrameProjectile::previous), and at once to where it
    // is drawn: one that hits within that beat (a fast shot, 10 units a beat, at a near target) is listed once, standing
    // where it hit, so its trail had the one point there and showed nothing. By the shot's age, not its number: numbers are
    // used again. (One the army does not see now keeps its one point: nothing drawn, and no line from a hidden muzzle.)
    Vec3 from = e.position;
    bool stepped = false;
    if (trailStart && !Hidden(frame, e.entity))
      if (const auto shot = projectileAt_.find(e.entity); shot != projectileAt_.end()) {
        const FrameProjectile& p = frame.projectiles[shot->second];
        if (p.hasPrevious && p.id == e.entity && p.age < 0.0999f) {
          const Vec3 step = V(p.position) - V(p.previous);
          if (Dot(step, step) < 900) from = V(p.previous) + (e.position - V(p.position)), stepped = true;  // (not one its script set down far off)
        }
      }
    e.handle = ribbons_->StartTrail(e.blueprint, from, e.faction);
    if (!e.handle) return;
    if (stepped) ribbons_->MoveTrail(e.handle, e.position);
    e.unlisted = !Listed(frame, event.entity);  // [fogbeam] (as a beam's, below)
    e.unlistedUnseen = e.unlisted && !event.seen;
  } else if (f == "CreateBeamEmitter" || f == "CreateBeamEmitterOnEntity" || f == "CreateBeamEntityToEntity" || f == "AttachBeamEntityToEntity") {
    e.kind = Kind::Beam;
    e.attached = e.entity != kNone;
    e.buildBeam = BuildEffects::IsBuildBeam(event.blueprint);  // (buildfx)
    e.original = event.original;
    // [fogbeam] (review of 2026-11-09, effects 5) a beam hung on an entity in none of the frame's lists (a script's Entity()
    // without a mesh: the corner nodes of an adjacency's link, a mod's helpers): no list says whether the army sees it, and
    // Update draws it where it was made, so that it was drawn in the fog of war, a glowing band that gave an unseen base
    // away. Like the emitters above it is hidden where the army did not see the place when it was made; and since a beam
    // lasts (an adjacency's as long as its structures), Update asks again each frame what the army sees of the place.
    e.unlisted = e.attached && !Listed(frame, event.entity);
    e.unlistedUnseen = e.unlisted && !event.seen;
  } else if (f == "CreateAttachedBeam" || f == "CreateBeamToEntityBone") {
    e.kind = Kind::TextureBeam;
    e.attached = true;
    e.unlisted = !Listed(frame, event.entity);  // [fogbeam] (as a beam's, above)
    e.unlistedUnseen = e.unlisted && !event.seen;
    const std::vector<float>& n = event.numbers;
    if (f == "CreateAttachedBeam" && n.size() >= 2) {
      e.length = n[0];
      e.halfWidth = n[1];
    } else if (!n.empty()) {
      e.halfWidth = n[0];
    }
  } else if (f == "CreateLightParticle" || f == "CreateLightParticleIntel") {
    // numbers: size, lifetime in ticks; the texture and the ramp are names in /textures/particles
    const std::vector<float>& n = event.numbers;
    if (VolfxLog* log = VolfxLog::Get()) log->SetOrigin(event, frame);  // (MOHO64_DEBUG_VOLFX: what the flash is on)
    // [scars] not a light that is no explosion's: Chris, 2026-10-20, a black mass under every wall begun and wherever a
    // wreck or a tree was reclaimed; nor a volume explosion where nothing exploded (Lights::onFlash)
    const bool explosion = Explosion(event, frame);
    // [warpin] (effects.h, warpInColours) a warp-in's flash in its army's faction's ramp: one thrown by the warp-in's own
    // effect (no explosion, on a projectile of /effects/entities/UnitTeleport..), where the visuals track has made that
    // ramp for the faction; every other flash, and this one without her file, by the game's ramp as always
    std::string ramp = "/textures/particles/" + event.text + ".dds";
    if (warpInColours && particles_->remastered && !explosion && !event.text.empty()) {
      auto shot = projectileAt_.find(event.entity);
      const uint32_t bp = shot != projectileAt_.end() ? frame.projectiles[shot->second].blueprint : kNone;
      if (frame.blueprints && bp < frame.blueprints->size() && IsTeleportEffect((*frame.blueprints)[bp])) {
        const std::string faction = FactionOf(event, frame);
        std::string own = std::string(kRemasteredEffects) + "/textures/particles/warpin/" + faction + "_" + event.text + ".dds";
        for (char& c : own) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!faction.empty() && lights_->HasRamp(own)) {
          ramp = own;
          ++warpInFlashes;
          if (verbose) printf("render: effects: a warp-in's flash (%s, size %g) in the %s ramp %s\n", event.blueprint.c_str(), n.empty() ? 0.0 : static_cast<double>(n[0]), faction.c_str(), own.c_str());
        }
      }
    }
    // [birthflash] (visuals' request 224: with FAF the Ohwalli bomb flashes 15 large as it is made, under its bomber, and a
    // fireball stood there in the air. A flash where a shell hits, the shell still there, stays an explosion; so does one
    // of an effect's own helper, /effects/entities/..., which a hit makes and which may flash as it is made; and a large
    // one: some helpers of explosions are shells by their place, FAF's Yolona death 80, BlackOps' Artemis warheads 75)
    bool atBirth = false;
    if (auto shot = explosion && !n.empty() && n[0] < 40 ? projectileAt_.find(event.entity) : projectileAt_.end(); shot != projectileAt_.end()) {
      const FrameProjectile& p = frame.projectiles[shot->second];
      const bool shell = frame.blueprints && p.blueprint < frame.blueprints->size() && (*frame.blueprints)[p.blueprint].find("/effects/") == std::string::npos;
      atBirth = shell && !p.stopped && at < updateTick_ * 0.1 - p.age + 0.05;
    }
    // the modern look gets a light; the original look the glow on the ground the original draws
    const bool seen = event.seen && !Hidden(frame, event.entity);
    if (n.size() >= 2 && !event.blueprint.empty() && (seen || openFlash)) {
      FlashFrom from;  // (for the volume explosions: whose it is, and how large a unit it is that dies)
      from.explosion = explosion;
      from.seen = seen;
      if (explosion && lights_->onFlash && n[0] >= 5) {
        from.faction = FactionOf(event, frame);
        from.dyingWidth = DyingWidth(event, frame, &from.dyingUnit);
        from.atBirth = atBirth;
      }
      lights_->Flash(ramp, e.position, n[0], at, n[1] * 0.1f, from);
    }
    if (VolfxLog* log = VolfxLog::Get()) log->ClearOrigin();
    // (a blast, blasts.h)
    if (blasts_ && n.size() >= 2 && seen && explosion && !atBirth) blasts_->FromFlash(e.position, n[0], at, event.entity);
    if (n.size() >= 2 && !event.blueprint.empty() && (seen || openFlash))  // ([fogwar] as the flash)
      decals_->AddLight("/textures/particles/" + event.blueprint + ".dds", ramp, e.position, n[0], at, n[1] * 0.1f);
    return;
  } else if (f == "CreateDecal" || f == "CreateSplat") {
    // numbers: heading, sizeX, sizeZ, lod, duration (seconds - a GUESS), fidelity; a decal's kind is text2
    const std::vector<float>& n = event.numbers;
    // (the kind comes in text2 after a second texture's name, or in text when the script gave no
    // second texture, which is the usual: seen so in games)
    std::string kind = event.text2.empty() ? event.text : event.text2;
    for (char& c : kind) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // (one laid for good is remembered, for the script to take away: DecalHandle:Destroy)
    auto keep = [&]() {
      if (n[4] <= 0) decalOf_[event.id] = decals_->LastAdded();
    };
    // [tarmac] (one the original effects lay, the effects stand's right side: a pad of it keeps the game's pictures)
    struct Original {
      Decals* d;
      ~Original() { d->addingOriginal = false; }
    } original{decals_};
    decals_->addingOriginal = event.original;
    // ([devicelost] not one laid again in a world made anew: the explosion was long ago)
    if (blasts_ && n.size() >= 5 && Decals::IsScar(event.blueprint) && !event.replayed) blasts_->FromScar(e.position, n[1], n[2], at);  // (a blast, blasts.h)
    if (n.size() >= 5 && (f == "CreateSplat" || kind == "albedo") && decals_->Add(event.blueprint, e.position, n[1], n[2], n[0], n[3], at, n[4])) return keep();
    // the campaign's objective areas ("Water Albedo": unlit, and over water on its surface)
    if (n.size() >= 5 && kind == "water albedo" && decals_->AddWater(event.blueprint, e.position, n[1], n[2], n[0], n[3], at, n[4])) return keep();
    // the ground's shape under it: a crater's dent, the joints of a building's tarmac ("Normals",
    // "Alpha Normals": both drawn as the map's own normal decals are)
    if (n.size() >= 5 && kind.find("normals") != std::string::npos && decals_->AddNormal(event.blueprint, e.position, n[1], n[2], n[0], n[3], at, n[4])) return keep();
    missed();
    return;
  } else if (f == "CreateSplatOnBone") {
    // a mark left on the ground under a part of a unit (a footprint, a track's print): where that
    // bone is now, moved by the offset in the unit's own frame, turned as the unit is.
    // numbers: offset x, y, z, sizeX, sizeZ, lod, duration
    const std::vector<float>& n = event.numbers;
    Vec3 place;
    Quat turn;
    if (n.size() >= 7 && AttachPoint(frame, e.entity, e.bone, &place, &turn) && !Hidden(frame, e.entity)) {
      const Vec3 forward = Rotate(turn, {0, 0, 1});
      const Vec3 centre = place + Rotate(turn, {n[0], n[1], n[2]});
      const float heading = std::atan2(forward.x, forward.z);
      // (in lying snow the print is pressed into the snow as well: the unit's track there; with deep tracks on it
      // is pressed into the ground by its own shape, and its picture is not laid)
      if (tracks_ && tracks_->AddPrint(e.entity, centre, n[3], n[4], heading, event.blueprint)) return;
      if (decals_->Add(event.blueprint, centre, n[3], n[4], heading, n[5], at, n[6])) return;
    }
    missed();
    return;
  } else {
    missed();  // anything new
    return;
  }
  if (e.attached) ++hanging_[e.entity];
  const auto [kept, fresh] = effects_.try_emplace(event.id);
  if (fresh) rests_.emplace_back();  // [fxtable]
  e.row = fresh ? static_cast<uint32_t>(rests_.size() - 1) : kept->second.row;
  Rest& rest = rests_[e.row];
  rest = Rest{};
  rest.id = event.id, rest.entity = e.entity, rest.effect = &kept->second;
  kept->second = std::move(e);
  ++started;
}

// [fxthreads] One kept effect moved, hidden or shown, its glow on a shot said, its end found: Update's loop, as it was, for
// one effect. What it would change that other effects share is left in `out` for Finish (on the frames' thread, in the
// effects' order) and its counts in `counts`.
void Effects::Step(uint32_t id, Effect& e, const Frame& frame, StepCounts* counts, StepOut* out) {
  if (!Rests(rests_[e.row], frame, counts)) Move(id, e, frame, counts, out);
}

bool Effects::Rests(Rest& e, const Frame& frame, StepCounts* counts) {
  // [fxstill] (effects.h) an emitter on a unit that has not moved, far from every view: left as it is
  // (stillKnown: only ever an attached emitter's, on a unit in the lists)
  if (skipStill && nearView && e.stillKnown && ((updates_ + e.id) & 15u) != 0) {
    const FrameUnit* unit = UnitOf(frame, e.entity);
    // (as it stood: within a thousandth of a unit of length and of a turn's number; the frames blend two beats, and a
    // unit at rest is not the same to the last bit in each)
    auto stands = [&] {
      for (int k = 0; k < 3; ++k)
        if (std::fabs(unit->position[k] - e.stillAt[k]) > 1e-3f) return false;
      for (int k = 0; k < 4; ++k)
        if (std::fabs(unit->orientation[k] - e.stillAt[3 + k]) > 1e-3f) return false;
      return true;
    };
    // [fxfar] (effects.h) past its cutoff for every view: it throws nothing, wherever its bone is now
    if (leaveFar && e.farCutoff > 0 && unit && unit->Seen() != e.stillHidden && farFromViews && farFromViews(V(unit->position), e.farCutoff) &&
        farFromViews(e.position, e.farCutoff)) {
      if (!e.stillLeft && !stands()) {  // (one whose unit stands where it stood is where it belongs: it need not wait)
        particles_->Left(e.effect->handle);
        e.stillLeft = true;
      }
      ++counts->farSkipped;
      return true;
    }
    bool leave = unit && unit->Seen() != e.stillHidden && !nearView(V(unit->position), e.stillSize);
    if (leave && !stands()) {
      leave = e.stillOnlySeen == 1 && !nearView(e.position, e.stillSize);
      if (leave) {
        if (!e.stillLeft) particles_->Left(e.effect->handle);
        e.stillLeft = true;
      } else if (sayStill_) ++counts->stillNot[1];
    } else if (unit && sayStill_ && !leave) {  // (checks: MOHO64_DEBUG_FXSTILL)
      ++counts->stillNot[unit->Seen() == e.stillHidden ? 0 : 2];
    }
    if (leave) {
      ++counts->stillSkipped;
      return true;
    }
  }
  return false;
}

void Effects::Move(uint32_t, Effect& e, const Frame& frame, StepCounts* counts, StepOut* out) {
  bool here = false;  // is what it hangs on in this frame
  bool placed = false;  // [movedhost]
  if (e.attached) {
    Vec3 p;
    Quat q;
    here = AttachPoint(frame, e.entity, e.bone, &p, &q, &e.model);
    if (here) {
      e.position = p + Rotate(q, e.offset);
      e.orientation = q;
      e.everHere = true;
    } else if (const FramePlace* const at = Place(frame, e.entity)) {
      // [movedhost] (a script's entity without a mesh that has moved: in no list, so still hidden or shown by its place, below)
      here = true;
      e.orientation = Q(at->orientation);
      e.position = V(at->position) + Rotate(e.orientation, e.offset);
      placed = true;
    } else if (e.kind == Kind::Beam && e.entity2 != kNone && !e.everHere) {
      here = true;  // (hung on a thing the frame never listed: it stands where it was made)
    }
  }
  // [fogbeam] (a beam or a trail on a thing in no list: by what the army sees of its place now, where the world can say;
  // once the thing is in a list, by the thing, as any other. An emitter on such a thing stays by the place's answer
  // when it was made, as before.)
  if (e.unlisted) {
    if (Listed(frame, e.entity)) e.unlisted = e.unlistedUnseen = false;
    else if (seenAt && (placed || e.kind != Kind::Emitter)) e.unlistedUnseen = !seenAt(e.position);
  }
  // what hangs on something the army the picture is for does not see is not shown
  // ([fogbeam] also one on a beam or on a script's entity without a mesh, which AttachPoint may not place)
  const bool hidden = e.attached && (Hidden(frame, e.entity) || (e.unlistedUnseen && !Listed(frame, e.entity)));
  if (hidden && e.unlistedUnseen) ++counts->unlistedHidden;
  switch (e.kind) {
    case Kind::Emitter:
      // one that is not attached and has run out is forgotten (the particle system has ended it)
      // [fogwar] (one made at a thing's bone and left there: hidden while the army does not see that thing now, as long
      // as the thing is in the frame; its particles already out live on)
      // [fxlean] (whether it runs, where it is and whether it is hidden: said with one lookup of it, Particles::Placed)
      {
        bool hide = hidden, sayHide = e.attached;
        if (!e.attached && e.entity != kNone && Listed(frame, e.entity)) hide = Hidden(frame, e.entity), sayHide = true;
        Rest& rest = rests_[e.row];
        const bool jumped = rest.stillLeft;  // [fxstill]
        rest.stillLeft = false;
        rest.farCutoff = 0;  // [fxfar]
        if (!particles_->Placed(e.handle, e.attached ? &e.position : nullptr, e.attached ? &e.orientation : nullptr, sayHide ? &hide : nullptr, jumped, &rest.farCutoff)) {
          out->ended = true;  // (Finish ends it)
          return;
        }
      }
      if (e.attached) {
        // [fxstill] (its unit as it is now, for the next Updates' question whether anything changed)
        const FrameUnit* unit = skipStill && here && !e.unlisted ? UnitOf(frame, e.entity) : nullptr;
        Rest& rest = rests_[e.row];
        rest.stillKnown = unit != nullptr;
        if (unit) {
          if (rest.stillOnlySeen < 0) rest.stillOnlySeen = particles_->EmitsOnlySeen(e.handle) ? 1 : 0;
          std::memcpy(rest.stillAt, unit->position, sizeof(float) * 3);
          std::memcpy(rest.stillAt + 3, unit->orientation, sizeof(float) * 4);
          rest.stillHidden = hidden;
          rest.position = e.position;
          rest.stillSize = e.model && e.model->ok ? 0.5f * Length(e.model->boundsMax - e.model->boundsMin) * e.model->scale : 10.0f;
        }
        // (a glow on a shot in flight: it lights what it passes)
        if (here && !hidden && shotLight > 0) {
          auto shot = projectileAt_.find(e.entity);
          if (shot != projectileAt_.end()) {
            if (e.glows < 0 || e.glowDrawn != shotKinds) {  // (once: whether it glows, and in which colour)
              std::string ramp, picture;
              float unused = 1;
              e.glows = particles_->Glows(e.handle, &ramp, &unused, shotKinds ? &picture : nullptr) ? 1 : 0;
              if (e.glows) e.glowColor = shotKinds ? lights_->DrawnGlow(ramp, picture) : lights_->RampGlow(ramp);
              e.glowDrawn = shotKinds;
              SayGlow("emitter", e.blueprint, ramp, e.glows != 0, e.glowColor);
            }
            if (e.glows) {  // (Finish adds it to the shot's)
              out->glowShot = shot->second;
              out->glowColor = e.glowColor;
              out->glowScale = particles_->ScaleOf(e.handle);
              out->glowScaled = true;
            }
          }
        }
      }
      break;
    case Kind::Trail:
      if (!hidden) ribbons_->MoveTrail(e.handle, e.position);
      if (here && !hidden && shotLight > 0) {  // (a glowing trail's head lights as a glow does)
        auto shot = projectileAt_.find(e.entity);
        if (shot != projectileAt_.end()) {
          if (e.glows < 0 || e.glowTracers != ribbons_->tracers || e.glowDrawn != shotKinds) {  // (once, and again when tracers are switched)
            std::string ramp, picture;
            Vec3 own;
            e.glows = ribbons_->Glows(e.blueprint, &ramp, &own, e.faction, shotKinds ? &picture : nullptr) ? 1 : 0;
            // [shothue] (Chris's test of 2026-12-03: "Cybran light lasers: the light should be red, not white, since the
            // bolt is red") the Cybran lasers' trails (cybran_laser_trail_01 / _02) take their red from the trail's
            // picture; their colour ramp (ramp_cy_laser) is white, and the light on the ground is read from the ramp:
            // white. Those trails' light is the bolt's red, as strong as the ramp's light was.
            // ([shotlight] with shotKinds every trail's light takes its picture's colour too, that one's among them)
            if (e.glows) e.glowColor = ramp.empty() ? own : shotKinds ? lights_->DrawnGlow(ramp, picture) : lights_->RampGlow(ramp);  // (a tracer says its colour itself)
            e.glowDrawn = shotKinds;
            if (e.glows && shotHue && !shotKinds && e.blueprint.find("cybran_laser_trail") != std::string::npos) {
              const float most = std::max({e.glowColor.x, e.glowColor.y, e.glowColor.z});
              e.glowColor = Vec3{1.0f, 0.16f, 0.10f} * most;
            }
            SayGlow("trail", e.blueprint, ramp, e.glows != 0, e.glowColor);
            e.glowTracers = ribbons_->tracers;
          }
          if (e.glows) {  // (Finish adds it to the shot's)
            out->glowShot = shot->second;
            out->glowColor = e.glowColor; out->glowTrail = true;
          }
        }
      }
      break;
    case Kind::Beam:
    case Kind::TextureBeam: {
      // [factoryflow] (the simulation's build beams of an air or naval factory whose deck follows its product: its own beams stand in)
      if (factory_flow::on && e.buildBeam && !factory_flow::DeckOrders::docks.empty() &&
          (factory_flow::DeckOrders::docks.count(e.entity) || factory_flow::DeckOrders::docks.count(e.entity2)))
        break;
      if (!here || hidden) break;  // made but not yet put anywhere, or its weapon's beam is off, or not seen
      Vec3 end;
      Quat unused;
      // between two things; with the second one gone the original falls back to the form on one thing
      if (e.entity2 != kNone && AttachPoint(frame, e.entity2, e.bone2, &end, &unused)) {
        e.everEnd = true;
      } else if (const FramePlace* const at = e.entity2 != kNone && !e.everEnd ? Place(frame, e.entity2) : nullptr) {
        end = e.end = V(at->position);  // [movedhost]
        e.hasEnd = true;
      } else if (e.entity2 != kNone && !e.everEnd && e.hasEnd) {
        end = e.end;  // (its far end is a thing the frame never lists: it stands where the simulation said)
      } else if (e.entity2 != kNone && !e.everEnd) {
        break;  // (... and where that is was not said)
      } else if (beamAt_.count(e.entity)) {
        // on a weapon's beam: from where it is to where the simulation's beam ends this beat (the
        // beam entity's own turn is not the way it shoots: a Galactic Colossus's laser was drawn
        // straight south, away from what it hit)
        const FrameBeam& b = frame.beams[beamAt_.find(e.entity)->second];
        end = Vec3{b.end[0], b.end[1], b.end[2]};
      } else {
        // on one thing: along the way that thing faces, as long as the blueprint (or the call) says
        const Vec3 forward = Rotate(e.orientation, {0, 0, 1});
        if (e.kind == Kind::Beam) {
          // (unitsfx) an engine's exhaust while the real exhausts are on: a plume (exhausts.h) in place of the band
          if (exhausts_ && (exhausts_->On() || exhausts_->hideBeams) && !e.original && exhausts_->Takes(e.blueprint, e.faction, ribbons_->remastered)) {  // ([flames] hideBeams: none at all; Add takes none while the look is off)
            Vec3 origin = e.position;
            Quat turn;
            AttachPoint(frame, e.entity, -1, &origin, &turn);
            exhausts_->Add((static_cast<uint64_t>(e.entity) << 32) | static_cast<uint32_t>(e.bone + 1), e.blueprint, e.faction, ribbons_->remastered,
                           e.position, forward, e.beamLength, e.beamThickness, origin);
            break;
          }
          ribbons_->BeamAlong(e.blueprint, e.position, forward, e.faction);
          break;
        }
        end = e.position + forward * e.length;
      }
      if (e.kind == Kind::Beam)
        ribbons_->Beam(e.blueprint, e.position, end, e.faction,
                       e.original ? 0 : ((static_cast<uint64_t>(e.entity) << 32) ^ e.entity2 ^ (static_cast<uint64_t>(e.bone + 1) << 24)) + 1);
      else ribbons_->TextureBeam(e.blueprint, e.position, end, e.halfWidth);
      // (buildfx) a build beam, for the remastered build look's light and sparks where it meets what it builds
      if (e.buildBeam && !e.original && build_ && build_->On()) {
        std::string unusedRamp;
        Vec3 glow{0, 0, 0};
        if (!ribbons_->Glows(e.blueprint, &unusedRamp, &glow, e.faction)) glow = Vec3{0, 0, 0};
        build_->AddBeam(e.position, end, e.faction, glow, (static_cast<uint64_t>(e.entity) << 32) ^ e.entity2 ^ (static_cast<uint64_t>(e.bone + 1) << 24));
      }
      // a weapon's beam lights the ground it runs over and, more, what it hits
      if (e.kind == Kind::Beam && shotLight > 0 && beamAt_.count(e.entity)) {
        std::string unusedRamp;
        Vec3 color{1, 1, 1};
        if (ribbons_->Glows(e.blueprint, &unusedRamp, &color, e.faction)) {
          const Vec3 light = color * (1.4f * shotLight * lights_->night);
          const float length = Length(end - e.position);
          const int steps = std::min(static_cast<int>(length / 5), 8);
          for (int k = 1; k <= steps; ++k)
            lights_->Add(e.position + (end - e.position) * (static_cast<float>(k) / static_cast<float>(steps + 1)), 4.5f, light * 0.3f);
          lights_->Add(end + Vec3{0, 0.3f, 0}, 5.5f, light);
          shotLights += steps + 1;
        }
      }
      break;
    }
  }
}

// [fxthreads] What a Step left for the frames' thread: its glow added to its shot's, then its end.
void Effects::Finish(uint32_t id, const StepOut& out) {
  if (out.glowShot != kNoShot) {
    ShotGlow& g = shotGlow_[out.glowShot];
    const Vec3 c = out.glowColor;
    Vec3& to = shotKinds && out.glowTrail ? g.trail : g.color;  // [shotlight]
    if (c.x + c.y + c.z > to.x + to.y + to.z) to = c;
    if (out.glowScaled) g.scale = std::max(g.scale, out.glowScale);
    ++g.count;
  }
  if (out.ended) End(id);
}

// [shotlight] What a kind of shot lights by. A shell is as hot as its weapon hits hard: the root of its damage over a
// battleship's 1,000 (a frigate's 85: 0.29, flak's 5: 0.07). A missile's is its engine's, whatever its warhead.
const Effects::ShotKind& Effects::ShotKindOf(const Frame& frame, const FrameProjectile& p) {
  auto [at, fresh] = shotKinds_.try_emplace((static_cast<uint64_t>(p.blueprint) << 32) | (static_cast<uint64_t>(p.launcher) << 1) | (p.original ? 1 : 0));
  ShotKind& kind = at->second;
  if (!fresh || !frame.blueprints || p.blueprint >= frame.blueprints->size()) return kind;
  const auto began = std::chrono::steady_clock::now();
  auto lower = [](std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
  };
  const std::string path = lower((*frame.blueprints)[p.blueprint]);
  const std::string unit = p.launcher && p.launcher < frame.blueprints->size() ? (*frame.blueprints)[p.launcher] : std::string();
  if (path.empty()) return kind;
  const bool effect = path.compare(0, 9, "/effects/") == 0;  // (debris, a nuke's fires: things an effect throws, no weapon's shot)
  const std::string name = path.substr(path.rfind('/') + 1);
  auto called = [&](std::initializer_list<const char*> names) {
    return std::any_of(names.begin(), names.end(), [&](const char* n) { return name.find(n) != std::string::npos; });
  };
  bool torpedo = called({"torpedo"}), strategic = called({"nuke"});
  if (effect) {
    kind.fire = called({"nuke", "strategicmissile", "empflux", "ohwalli"});
  } else {
    kind.missile = called({"missile", "rocket", "warhead", "nuke"});
    BpValue bp;
    if (readBlueprint && readBlueprint(path, &bp))
      for (const BpValue& c : bp["Categories"].items) {
        const std::string category = c.StringOr(std::string());
        kind.missile = kind.missile || category == "MISSILE";
        strategic = strategic || category == "STRATEGIC";
        torpedo = torpedo || category == "TORPEDO";
      }
    // (what shoots missiles down is a bolt or a flare; Cybran's nano darts count as missiles, but glow along all their length)
    if (called({"antimissile", "nanodart"}) || torpedo) kind.missile = false;
    if (called({"antinuke"})) strategic = false;  // (an interceptor: a small rocket's flame)
  }
  float harm = 0;
  if (!effect && !unit.empty() && readBlueprint) {
    auto [weapons, first] = shotHarm_.try_emplace(p.launcher);
    BpValue from;
    if (first && readBlueprint(unit, &from))
      for (const BpValue& w : from["Weapon"].items)
        weapons->second.emplace_back(lower(w["ProjectileId"].StringOr(std::string())), static_cast<float>(w["Damage"].NumberOr(0)));
    for (const auto& [shot, damage] : weapons->second)
      if (shot == path) harm = std::max(harm, damage);
  }
  // (not known - a shell a shell threw, a mod's script's own, debris - a middling shell's)
  // (and not under a small shell's from a damage of 30 on, so that its colour shows on the water: a red dart's red)
  const float power = harm <= 0 ? 0.35f : std::max(std::sqrt(std::min(harm / 1000.0f, 1.0f)), harm >= 30 && !torpedo ? 0.3f : 0.0f);
  kind.strength = kind.fire ? 1.0f : kind.missile ? 0.4f : power * (torpedo ? 0.5f : 1.0f);
  kind.reach = kind.fire ? 6.0f : kind.missile ? (strategic ? 6.0f : 1.2f + 1.3f * power) : 2.5f + 4.5f * power;
  const auto filesRead = std::chrono::steady_clock::now();
  if (models_) {  // (the very model the world draws it by: World::AddFrame)
    const bool original = p.original || !ribbons_->remastered;
    const Model* own = unit.empty() || original ? nullptr : models_->ShotByUnit((*frame.blueprints)[p.blueprint], unit);
    kind.body = own && own->ok ? own : models_->Blueprint((*frame.blueprints)[p.blueprint], original, std::string(), effect);
    if (kind.body && !kind.body->ok) kind.body = nullptr;
  }
  static const bool say = std::getenv("MOHO64_DEBUG_SHOTGLOW") != nullptr;
  if (say) printf("render: shot kind: %s of %s: %s, damage %.0f, strength %.2f, reach %.1f, %zu lights of its own, %.2f ms for its blueprints and %.2f for its model\n", path.c_str(), unit.c_str(),
                  kind.fire ? "fire" : kind.missile ? "missile" : torpedo ? "torpedo" : effect ? "debris" : "shell", harm, kind.strength, kind.reach,
                  kind.body ? kind.body->lights.size() : 0, std::chrono::duration<double, std::milli>(filesRead - began).count(),
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - filesRead).count());
  return kind;
}

// [shotlight] The light of this frame's shots in flight. Of shots flying close together (a salvo) one lights a pace of
// ground, the strongest, the first of those alike; at most 400 lights.
void Effects::LightShots(const Frame& frame) {
  if (!frame.blueprints) return;  // (a frame taken mid-change)
  if (shotKindsRemastered_ != ribbons_->remastered) shotKinds_.clear(), shotKindsRemastered_ = ribbons_->remastered;
  struct Lit {
    uint32_t index;
    const ShotKind* kind;
    const ShotGlow* glow;
    float strength;
  };
  auto most = [](Vec3 c) { return std::max({c.x, c.y, c.z}); };
  std::vector<Lit> lit;
  static const ShotGlow none{};
  for (uint32_t i = 0; i < frame.projectiles.size(); ++i) {
    const FrameProjectile& p = frame.projectiles[i];
    if (!p.seen || p.blueprint >= frame.blueprints->size()) continue;
    const auto found = shotGlow_.find(i);
    const ShotGlow& g = found == shotGlow_.end() ? none : found->second;
    const bool glows = most(g.color) >= 0.02f || most(g.trail) >= 0.02f;
    // (what neither glows nor is a shot - debris - asks for nothing; a missile's model may have a light of its own)
    if (!glows && (*frame.blueprints)[p.blueprint].compare(0, 9, "/effects/") == 0) continue;
    const ShotKind& kind = ShotKindOf(frame, p);
    const bool listed = kind.body && !kind.body->lights.empty();
    if (!glows && !listed) continue;
    const bool flies = p.velocity[0] * p.velocity[0] + p.velocity[1] * p.velocity[1] + p.velocity[2] * p.velocity[2] >= 1;
    if (!flies && !(listed && kind.missile)) continue;  // (the UEF's slices of light stand; a missile's engine burns before it rises)
    if (kind.strength < 0.08f && !listed) continue;     // (flak and the small quick guns: no light worth the name)
    lit.push_back({i, &kind, &g, kind.strength * kind.reach});
  }
  std::sort(lit.begin(), lit.end(), [&](const Lit& a, const Lit& b) {
    return a.strength != b.strength ? a.strength > b.strength : frame.projectiles[a.index].id < frame.projectiles[b.index].id;
  });
  // (as bright as its colour is strong, in the colour's own hue)
  auto tint = [&](Vec3 c) { return c * (std::min(most(c) * 3, 1.0f) / std::max(most(c), 1e-3f)); };
  const float all = shotLight * lights_->night;
  for (const Lit& l : lit) {
    if (shotLights >= 400) break;
    const FrameProjectile& p = frame.projectiles[l.index];
    const uint64_t cell = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(p.position[0] / 3.0f)))) << 32) |
                          static_cast<uint32_t>(static_cast<int32_t>(std::floor(p.position[2] / 3.0f)));
    if (!shotCells_.insert(cell).second) continue;
    const ShotKind& kind = *l.kind;
    const Vec3 at = V(p.position), velocity = V(p.velocity);
    const Quat turn = Q(p.orientation);
    const float speed = Length(velocity);
    const Vec3 way = speed >= 1 ? velocity * (1 / speed) : Rotate(turn, Vec3{0, 0, 1});
    const bool trails = most(l.glow->trail) >= 0.02f;
    Vec3 back = at;  // (where its trail begins)
    if (kind.body && !kind.body->lights.empty()) {  // (its model says where its flames are, how far and in which colour they light; as World::AddLamps has them)
      const float scale = p.sized ? p.size[2] : kind.body->scale;
      for (const ModelLight& f : kind.body->lights) {
        Vec3 place = f.place, along = f.direction;
        if (f.bone >= 0 && static_cast<size_t>(f.bone) < kind.body->bones.size()) {
          const ModelBone& bone = kind.body->bones[static_cast<size_t>(f.bone)];
          place = bone.position + Rotate(bone.rotation, place);
          along = Rotate(bone.rotation, along);
        }
        place = at + Rotate(turn, place * scale);
        along = f.cone > 0 ? Rotate(turn, along) : way * -1.0f;
        lights_->AddBeam(place, f.radius * scale, f.color * (0.5f * f.strength * all), along, f.cone > 0 ? f.cone : 100.0f, f.cone > 0 ? f.glow : 0.15f, &at, &at, 0, false);
        ++shotLights;
        back = place;
      }
    } else if (kind.missile) {
      const Vec3 flame = most(l.glow->color) >= 0.02f ? l.glow->color : l.glow->trail;
      back = at - way * (kind.body ? std::max(-kind.body->boundsMin.z, 0.0f) * (p.sized ? p.size[2] : kind.body->scale) : 0.2f);
      lights_->AddBeam(back, kind.reach, tint(flame) * (kind.strength * all), way * -1.0f, 100.0f, 0.15f, &at, &at, 0, false);
      ++shotLights;
    } else {
      // (a shell's: all that glows on it and behind it together, as it is seen; one laid over the other adds)
      const float reach = kind.fire ? kind.reach * std::clamp(l.glow->scale, 0.8f, 2.0f) : kind.reach;
      lights_->Add(at, reach, tint(l.glow->color + l.glow->trail) * (1.1f * kind.strength * all));
      ++shotLights;
    }
    // (its trail's own light, where something else than the trail lights its head - a flame, a glow: white in front, red
    // behind - half as far and a third as strong)
    if (trails && (kind.missile || most(l.glow->color) >= 0.02f) && speed >= 1) {
      lights_->Add(back - way * std::clamp(speed * 0.06f, 0.6f, 2.0f), std::max(kind.reach * 0.6f, 1.5f), tint(l.glow->trail) * (0.35f * kind.strength * all));
      ++shotLights;
    }
  }
}

// [fxthreads] May this effect's Step run on another thread: does it touch nothing other effects or the frames' thread use?
// Not a beam (what beams make goes into shared lists, in order); not one whose unit's model is still to be looked up (that
// loads it); not one whose shot's glow is still to be looked up (that fills shared tables); with the waves lifting the units,
// not one whose unit's place on them was not worked out ahead (drawnAhead_). Asked on the frames' thread before any Step.
bool Effects::StepsAlone(const Effect& e, const Frame& frame) const {
  if (e.kind != Kind::Emitter && e.kind != Kind::Trail) return false;
  if (e.attached && UnitOf(frame, e.entity)) {
    if (!e.model) return false;
    if (drawnMoves && drawnAt && !drawnAhead_.count(e.entity)) return false;
  }
  if (shotLight > 0 && projectileAt_.count(e.entity)) {
    if (e.glows < 0 || e.glowDrawn != shotKinds) return false;
    if (e.kind == Kind::Trail && e.glowTracers != ribbons_->tracers) return false;
  }
  return true;
}

// [fxthreads] The kept effects moved on the work pool: in the effects' order, cut into `pieces` runs one after the other;
// each run's effects that may (StepsAlone) step on a worker thread with a UnitOf table of its own, the others wait. Then on
// the frames' thread, in the effects' order: each effect's Finish, or, for one that waited, its Step and Finish there. What
// the frame comes to is the same as one thread's loop, to the bit: no Step reads what another writes (each writes its own
// effect, its own emitter or trail), and all that is shared is changed by Finish and the waiting ones in the loop's order.
void Effects::StepOnPool(const Frame& frame, int pieces, StepCounts* counts) {
  steps_.clear();
  steps_.reserve(effects_.size());
  for (auto& kept : effects_) steps_.push_back({kept.first, &kept.second, false});
  // the units' places on the waves, once each, as AttachPoint works them out, in drawnAhead_ (apart from drawnCache_, which
  // the waiting ones go on filling as before): what the events of this Update already worked out (drawnCache_ as it is), and
  // for a unit not among those, by the model all its effects remember. Only where they all remember the same one: then
  // whichever of them came first in the loop, the answer is that model's. A unit whose effects remember different models (an
  // effect left from an earlier unit of the same id) or one still to look up (that one would look up the unit's model now)
  // gets none, and its effects wait (StepsAlone), as AttachPoint has them.
  drawnAhead_ = drawnCache_;
  if (drawnMoves && drawnAt && frame.blueprints) {
    modelOn_.clear();
    for (const StepAt& at : steps_) {
      const Effect& e = *at.effect;
      // (a beam's far end on a unit is placed with the unit's model looked up then, AttachPoint without one remembered: none)
      if ((e.kind == Kind::Beam || e.kind == Kind::TextureBeam) && e.entity2 != kNone && UnitOf(frame, e.entity2)) modelOn_[e.entity2] = nullptr;
      if (!e.attached || !UnitOf(frame, e.entity)) continue;
      auto known = modelOn_.try_emplace(e.entity, e.model).first;
      if (known->second != e.model) known->second = nullptr;  // (different ones: none)
    }
    for (const auto& [entity, model] : modelOn_) {
      if (!model || drawnAhead_.count(entity)) continue;
      const FrameUnit* unit = UnitOf(frame, entity);
      if (unit->blueprint >= frame.blueprints->size()) continue;
      Vec3 position = V(unit->position);
      Quat orientation = Q(unit->orientation);
      drawnAt((*frame.blueprints)[unit->blueprint], *unit, model, &position, &orientation);
      drawnAhead_[entity] = {position, orientation};
    }
  }
  for (StepAt& at : steps_) at.alone = StepsAlone(*at.effect, frame);
  stepOut_.assign(steps_.size(), StepOut{});
  pieceCounts_.assign(static_cast<size_t>(pieces), StepCounts{});
  const size_t n = steps_.size(), each = (n + static_cast<size_t>(pieces) - 1) / static_cast<size_t>(pieces);
  pieceSlots_.resize(static_cast<size_t>(pieces));
  // (a worker does its sums as the frames' thread does: its floating-point state, rounding and flushing, taken for the piece)
  const moho::FpState fp = moho::GetFpState();
  Jobs::Shared().Run(pieces, [&](int k) {
    std::vector<UnitSlot>& slots = pieceSlots_[static_cast<size_t>(k)];
    slots.assign(unitSlot_.size(), UnitSlot{});
    struct Here {  // (put back whatever happens)
      moho::FpState was = moho::GetFpState();
      explicit Here(std::vector<UnitSlot>* slots, const moho::FpState& fp) {
        slotsHere_ = slots;
        moho::SetFpState(fp);
      }
      ~Here() {
        slotsHere_ = nullptr;
        moho::SetFpState(was);
      }
    } here(&slots, fp);
    const size_t from = std::min(n, static_cast<size_t>(k) * each), to = std::min(n, from + each);
    for (size_t i = from; i < to; ++i)
      if (steps_[i].alone) Step(steps_[i].id, *steps_[i].effect, frame, &pieceCounts_[static_cast<size_t>(k)], &stepOut_[i]);
  });
  for (const StepCounts& c : pieceCounts_) {
    counts->stillSkipped += c.stillSkipped;
    counts->farSkipped += c.farSkipped;
    counts->unlistedHidden += c.unlistedHidden;
    for (int k = 0; k < 3; ++k) counts->stillNot[k] += c.stillNot[k];
  }
  for (size_t i = 0; i < n; ++i) {
    if (!steps_[i].alone) Step(steps_[i].id, *steps_[i].effect, frame, counts, &stepOut_[i]);
    else ++steppedAlone;
    Finish(steps_[i].id, stepOut_[i]);
  }
}

// [fxthreads] (checks) effects.h
uint64_t Effects::StateHash() const {
  StateHasher h;
  size_t rows = 0, wrong = 0;  // [fxtable] (every effect in one row, and that its own)
  for (const Rest& r : rests_) rows += r.effect ? 1 : 0;
  for (const auto& [id, e] : effects_) wrong += e.row >= rests_.size() || rests_[e.row].effect != &e || rests_[e.row].id != id || rests_[e.row].entity != e.entity ? 1 : 0;
  if (wrong || rows != effects_.size()) printf("FXROWS: %zu effects, %zu rows, %zu wrong\n", effects_.size(), rows, wrong);
  // (checks: MOHO64_DEBUG_FXPARTS=<file>: a line a frame with the state after each of its parts: kept effects, glows, counts, emitters, ribbons, lights)
  static FILE* const parts = getenv("MOHO64_DEBUG_FXPARTS") ? fopen(getenv("MOHO64_DEBUG_FXPARTS"), "w") : nullptr;
  static const char* const every = getenv("MOHO64_DEBUG_FXEACH");  // (and with a frame's number, counted from 0, each kept effect of it)
  static int asked = -1;
  ++asked;
  uint64_t whole = 0;  // (all parts of it together, for each part begins anew)
  auto part = [&](const char* name) {
    if (!parts) return;
    fprintf(parts, "%s %016llx ", name, static_cast<unsigned long long>(h.h));
    whole = whole * 1099511628211ull ^ h.h;
    h = StateHasher();
  };
  h.Add(static_cast<uint64_t>(effects_.size()));
  for (const auto& kept : effects_) {
    const Effect& e = kept.second;
    if (parts && every && asked == atoi(every))
      fprintf(parts, "\n  %u kind %d %s of %u bone %d at %.4f %.4f %.4f here %d end %d still %d %d %d glows %d %g %g %g unlisted %d %d", kept.first, static_cast<int>(e.kind), e.blueprint.c_str(), e.entity, e.bone,
              e.position.x, e.position.y, e.position.z, e.everHere, e.everEnd, rests_[e.row].stillKnown, rests_[e.row].stillHidden, rests_[e.row].stillLeft, static_cast<int>(e.glows), e.glowColor.x, e.glowColor.y, e.glowColor.z,
              e.unlisted, e.unlistedUnseen);
    h.Add(kept.first), h.Add(e.position), h.Add(e.orientation), h.Add(e.everHere), h.Add(e.everEnd);
    const Rest& rest = rests_[e.row];
    h.Add(rest.stillKnown), h.Add(rest.stillHidden), h.Add(rest.stillLeft), h.Add(static_cast<int>(rest.stillOnlySeen)), h.Add(rest.stillSize);
    for (float f : rest.stillAt) h.Add(f);
    h.Add(static_cast<int>(e.glows)), h.Add(e.glowTracers), h.Add(e.glowColor), h.Add(e.unlisted), h.Add(e.unlistedUnseen);
    h.Add(e.model != nullptr);
  }
  part("kept");
  h.Add(static_cast<uint64_t>(shotGlow_.size()));
  h.Each(shotGlow_, [](StateHasher& to, const auto& g) { to.Add(g.first), to.Add(g.second.color), to.Add(g.second.scale), to.Add(g.second.count); });
  if (shotKinds) h.Each(shotGlow_, [](StateHasher& to, const auto& g) { to.Add(g.first), to.Add(g.second.trail); });  // [shotlight]
  part("glows");
  h.Add(stillSkipped), h.Add(unlistedHidden), h.Add(shotLights), h.Add(stillNot_[0]), h.Add(stillNot_[1]), h.Add(stillNot_[2]);
  part("counts");
  particles_->HashInto(&h);
  part("emitters");
  ribbons_->HashInto(&h);
  part("ribbons");
  lights_->HashInto(&h);
  part("lights");
  if (parts) fprintf(parts, "\n"), fflush(parts);
  return parts ? whole : h.h;
}

void Effects::Update(double tick, const Frame& frame) {
  const auto t0 = std::chrono::steady_clock::now();
  updateTick_ = tick;  // [birthflash]
  drawnCache_.clear();  // [drawnonce] (AttachPoint)
  unitSlot_.assign(8192, UnitSlot{});  // [fxlean] (UnitOf: this frame's)
  inUpdate_ = true;
  // [fxparts] (the optimisation pass, 2026-12-11) the work below in four parts for --timings, ended with the part it
  // began in: the frame's lookups, the events of these beats started, the kept effects moved, the shots' lights
  const char* outer = CpuTimes::Current();
  if (readFreshKinds) readFreshKinds(frame);  // [freshkinds]
  if (drawnMoves && aheadOfDrawnAt) {  // [bobahead]
    CpuTimes::Part("ships' ride on the waves");
    aheadOfDrawnAt(frame);
  }
  CpuTimes::Part("effects: the frame's lookups");
  struct Leave {
    Effects* self;
    const char* outer;
    ~Leave() {
      self->inUpdate_ = false;
      CpuTimes::Part(outer);
    }
  } leave{this, outer};
  projectileAt_.clear();
  beamAt_.clear();
  shotGlow_.clear();
  shotLights = 0;
  entityAt_.clear();
  for (uint32_t i = 0; i < frame.entities.size(); ++i) entityAt_[frame.entities[i].id] = i;
  for (uint32_t i = 0; i < frame.projectiles.size(); ++i) projectileAt_[frame.projectiles[i].id] = i;
  SeeWarpIns(tick * 0.1, frame);  // [latewarp]
  for (uint32_t i = 0; i < frame.beams.size(); ++i) beamAt_[frame.beams[i].id] = i;
  if (VolfxLog* log = VolfxLog::Get()) log->SeeShots(frame);  // (MOHO64_DEBUG_VOLFX: an impact's shot, once it is gone)
  if (build_ && build_->On()) build_->TakeSites(frame, models_);  // (buildfx: the units under construction)

  CpuTimes::Part("effects: events started");  // [fxparts]
  if (!held_.empty() || !heldLater_.empty()) ReleaseHeld();  // [heldworld] (the world is shown again)
  while (!pending_.empty() && static_cast<double>(pending_.front().tick) <= tick) {
    FrameEffectEvent& event = pending_.front();
    // when the game has run ahead: what began long ago and does not hang on anything is over, or
    // would only now throw out all it should have thrown over that time
    // ([heldworld] but not one a hold kept, ReleaseHeld: it has let go of those with nothing left to show, and the
    // particles make up no more than an emitter's last 24 ticks)
    bool stale = event.kind == FrameEffectEvent::Create && tick - static_cast<double>(event.tick) > 100 && !event.replayed &&
                 (event.name == "CreateEmitterAtBone" || event.name == "CreateEmitterAtEntity");
    // [stalelast] (the review of 2026-11-09, effects 10) ... but only what IS over: an emitter left at a place whose
    // blueprint never ends (a lasting fire or smoke, a structure's lamps and ambient effects made at one of its bones)
    // is still burning however long ago it began, and one with a long life may have time left. They were dropped with
    // the rest whenever the picture's clock jumped more than ten seconds past them (a replay's jump forward, the first
    // frame after a long load or hitch) and stayed missing until their Destroy. Such a one is started as no news (as
    // a hold's are, ReleaseHeld): without its flash, and the particles make up no more than its last 24 ticks.
    if (stale && keepLastingStale) {
      const float shows = particles_->ShowsFor(event.blueprint);  // (ticks; under 0: until it is stopped)
      if (shows < 0 || tick - static_cast<double>(event.tick) <= static_cast<double>(shows)) {
        stale = false;
        event.replayed = true;
        ++staleKept;
      }
    }
    if (!stale) {
      Apply(event, frame);
      Remember(std::move(event));  // [devicelost] (what it made that lasts, for a world made anew: Keep)
    }
    pending_.pop_front();
  }

  CpuTimes::Part("effects: kept ones moved");  // [fxparts]
  unlistedHidden = 0;  // [fogbeam]
  stillSkipped = 0;
  ++updates_;
  stillNot_[0] = stillNot_[1] = stillNot_[2] = 0;
  StepCounts counts;
  steppedAlone = 0;
  const int pieces = stepThreads == 1 ? 1 : stepThreads > 1 ? stepThreads : Jobs::Shared().Workers() + 1;
  if (pieces <= 1 && byRows == 2) {  // [fxtable] (checks) each looked up and stepped as before, in the rows' order
    for (size_t i = 0; i < rests_.size(); ++i) {
      const auto it = rests_[i].effect ? effects_.find(rests_[i].id) : effects_.end();
      if (it == effects_.end()) continue;
      StepOut out;
      Step(it->first, it->second, frame, &counts, &out);
      Finish(rests_[i].id, out);
    }
  } else if (pieces <= 1 && byRows) {  // [fxtable]
    for (size_t i = 0; i < rests_.size(); ++i) {
      Rest& r = rests_[i];
      if (!r.effect) continue;
      StepOut out;
      if (Rests(r, frame, &counts)) continue;
      Move(r.id, *r.effect, frame, &counts, &out);
      Finish(r.id, out);
    }
  } else if (pieces <= 1 || effects_.size() < kStepAloneFrom) {
    for (auto it = effects_.begin(); it != effects_.end();) {
      const uint32_t id = it->first;
      Effect& e = it->second;
      ++it;  // (before Finish, which may end this one)
      StepOut out;
      Step(id, e, frame, &counts, &out);
      Finish(id, out);
    }
  } else {
    StepOnPool(frame, pieces, &counts);
  }
  SweepRests();  // [fxtable] (whichever way they were gone through)
  stillSkipped = counts.stillSkipped;
  farSkipped = counts.farSkipped;
  unlistedHidden = counts.unlistedHidden;
  for (int k = 0; k < 3; ++k) stillNot_[k] += counts.stillNot[k];
  // the shots in flight that glow: one light each, in its glow's colour (at most 400 lights a frame).
  // Only what flies: the slices of light the UEF builds with are "projectiles" too, dozens standing
  // in one place, and would pile their lights on a building site until it is white. And of shots
  // flying close together (a salvo) one light to a pace of ground, the others' being the same light.
  CpuTimes::Part("effects: shots' lights");  // [fxparts]
  shotCells_.clear();
  if (shotKinds && shotLight > 0) LightShots(frame);  // [shotlight]
  else for (const auto& g : shotGlow_) {
    if (shotLights >= 400 || g.first >= frame.projectiles.size()) break;
    const FrameProjectile& p = frame.projectiles[g.first];
    if (p.velocity[0] * p.velocity[0] + p.velocity[1] * p.velocity[1] + p.velocity[2] * p.velocity[2] < 1) continue;
    const uint64_t cell = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(p.position[0] / 3.0f)))) << 32) |
                          static_cast<uint32_t>(static_cast<int32_t>(std::floor(p.position[2] / 3.0f)));
    if (!shotCells_.insert(cell).second) continue;
    const float most = std::max({g.second.color.x, g.second.color.y, g.second.color.z, 1e-3f});
    if (most < 0.02f) continue;
    // (as bright as its colour is strong, in the colour's own hue)
    const Vec3 tint = g.second.color * (std::min(most * 3, 1.0f) / most);
    // (it reaches six paces: a shot skimming the ground lays a clear patch under it, one flying
    // four paces up a faint one, one high in its arc none)
    lights_->Add(V(p.position), 6.0f * std::clamp(g.second.scale, 0.8f, 2.0f), tint * (1.1f * shotLight * lights_->night));
    ++shotLights;
  }
  live = static_cast<int>(effects_.size());
  if (sayStill_ && updates_ % 120 == 0) {  // (checks)
    printf("render: fxstill: not left: %d seen otherwise, %d moved, %d near a view\n", stillNot_[0], stillNot_[1], stillNot_[2]);
    int emitters = 0, attached = 0, onUnit = 0, known = 0, left = 0, unlisted = 0, sameAt = 0, far = 0;
    for (auto& fx : effects_) {
      const Effect& e = fx.second;
      if (e.kind != Kind::Emitter) continue;
      ++emitters;
      if (!e.attached) {
        if (e.entity != kNone) ++left;
        continue;
      }
      ++attached;
      if (e.unlisted) ++unlisted;
      const Rest& rest = rests_[e.row];
      if (rest.stillKnown) ++known;
      const FrameUnit* unit = UnitOf(frame, e.entity);
      if (!unit) continue;
      ++onUnit;
      const bool same = std::memcmp(rest.stillAt, unit->position, 12) == 0 && std::memcmp(rest.stillAt + 3, unit->orientation, 16) == 0;
      if (same) ++sameAt;
      if (same && nearView && !nearView(V(unit->position), rest.stillSize)) ++far;
    }
    printf("render: fxstill: %d effects, %d emitters: %d attached (%d on a unit, %d with a record, %d unlisted, %d unmoved, %d of those far from every view), %d left at an entity; skipped %d, %d past their cutoff\n",
           live, emitters, attached, onUnit, known, unlisted, sameAt, far, left, stillSkipped, farSkipped);
  }
  const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  cpuMs = cpuMs == 0 ? ms : cpuMs * 0.95f + ms * 0.05f;
}

}  // namespace render
