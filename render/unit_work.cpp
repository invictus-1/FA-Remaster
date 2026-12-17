// [unitwork] The looks the units' loop of World::AddFrame hands each unit to that keep a state of their own - the deep
// tracks, the movement dust, what is on the water, the lamps - each of them going through the frame's units by itself, at
// the same time as the others (world.h, World::unitThreads).
//
// Why the picture is the same: each of them is called for the same units with the same numbers in the same order as by the
// loop, from one thread at a time, and none reads what another or the loop changes meanwhile:
//  - they read the frame, the models and the map's heights, which nobody writes while they run: where the loop is about to
//    change the ground (LevelUnder) what is written down so far is worked off first;
//  - what is looked up the first time a kind of unit comes (its blueprint read, its prints' textures made) is looked up by
//    the loop as it writes the unit down;
//  - a look's random numbers are its own and drawn in its own calls' order.
#include "world.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <tuple>

#include "core/fpenv.h"
#include "jobs.h"
#include "known_ahead.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

namespace {

long long pooled = 0;  // (the check's: rounds the workers took part in)

bool Checking() {
  static const bool on = std::getenv("MOHO64_DEBUG_UNITWORK") != nullptr;
  return on;
}

template <class... T>
std::tuple<T...> Values(const std::tuple<T&...>& of) {
  return of;
}

}  // namespace

// All that the looks here change of their own for a unit.
auto World::UnitState() {
  return std::tuple_cat(trackField.UnitState(), dust.UnitState(), water.ripples.UnitState(), water.surf.UnitState(), water.UnitState(),
                        water.ocean.UnitState(), wakes.UnitState(), std::tie(moving_, hullsSeen_, hullsSwept_, lampUnits_, pendingUnits_, pendingLamps_));
}

void World::BeginUnits(const Frame& frame) {
  unitAsks_.clear();
  lampAsks_.clear();
  unitFrame_ = &frame;
  if (Checking() && unitThreads != 1) unitWorkWas_ = std::make_shared<decltype(Values(UnitState()))>(Values(UnitState()));
}

void World::EndUnits() {
  WorkUnits();
  unitFrame_ = nullptr;
  unitWorkWas_.reset();
}

void World::KnowTracks(const FrameUnit& u, const std::string& blueprint, const Model* model) {
  if (blueprint.empty() || !model || !model->ok) return;
  UnitKind& kind = KindKept(u.blueprint, model, unitFrame_->blueprints->size());  // (as PressUnit)
  if (!kind.path) kind.path = &models.UnitBlueprintPath(blueprint);
  if (!kind.feet) kind.feet = &trackField.FootBones(model, *kind.path);
  trackField.Know(*kind.path, model, &kind.tracks);
}

void World::AskUnit(const UnitAsk& given) {
  if (unitThreads == 1 || Checking()) WorkUnit(given, 0xff);
  if (unitThreads == 1 || !given.wants) return;
  UnitAsk ask = given;
  if (ask.wants & UnitAsk::Press) KnowTracks(*ask.unit, *ask.blueprint, ask.model);
  if ((ask.wants & UnitAsk::Dust) && !ask.blueprint->empty()) {
    MovementDust::KeptKind& kept = KindKept(ask.unit->blueprint, ask.model, unitFrame_->blueprints->size()).dust;
    if (!kept) kept = dust.Know(*ask.blueprint);
  }
  if (ask.wants & UnitAsk::Spray) {
    if (water.surf.Asks(ask.at) && !ask.blueprint->empty()) water.surf.Know(*ask.blueprint);
    else ask.wants &= static_cast<uint8_t>(~UnitAsk::Spray);
  }
  unitAsks_.push_back(ask);
}

void World::AskLamps(const LampAsk& ask) {
  // (without steadyLamps each lamp is lit as it is placed, into the lights themselves: in the loop, as before)
  if (unitThreads == 1 || Checking() || !steadyLamps) WorkLamps(ask);
  if (unitThreads != 1 && steadyLamps) lampAsks_.push_back(ask);
}

void World::WorkLamps(const LampAsk& ask) { AddLamps(ask.model, ask.at, ask.turn, &ask.pose, &ask.color, ask.id, ask.building); }

void World::WorkUnit(const UnitAsk& ask, uint8_t which) {
  const uint8_t wants = ask.wants & which;
  if (!wants) return;
  const FrameUnit& u = *ask.unit;
  const Model* model = ask.model;
  if (wants & UnitAsk::Press) PressUnit(u, *unitFrame_, *ask.blueprint, model, ask.at, ask.turn);
  if (wants & UnitAsk::Dust) dust.AddUnit(u.id, *ask.blueprint, model, ask.at, ask.turn, &KindKept(u.blueprint, model, unitFrame_->blueprints->size()).dust);
  if (wants & UnitAsk::Spray) {
    Ocean::Bob sea = ask.rode;
    if (ShipMotion::Pose own; shipMotion && water.ocean.Riding() && shipsMotion.At(u.id, &own)) sea = {own.seaRise, own.seaSlopeX, own.seaSlopeZ};  // [shipmotion] (the water at its bow, not the bow)
    water.surf.AddShip(u.id, *ask.blueprint, model, ask.at, ask.turn, sea.rise, sea.slopeX, sea.slopeZ);
  }
  if (wants & UnitAsk::Ripples) water.ripples.AddHull(u.id, ask.at, ask.turn, model->boundsMin * model->scale, model->boundsMax * model->scale, ask.ship);
  if (wants & UnitAsk::Afloat) water.AddAfloat(ask.at, ask.turn, model->boundsMin * model->scale, model->boundsMax * model->scale);
  if (wants & UnitAsk::Wake) LayWake(u.id, model, ask.at, ask.turn);
  if (wants & UnitAsk::Hull) ListHull(u.id, model, ask.at, ask.turn, ask.rode);
}

// What is written down, each look by itself: in pieces that share nothing, the longest first.
void World::RunUnitWork() {
  constexpr uint8_t kOnWater = UnitAsk::Spray | UnitAsk::Ripples | UnitAsk::Afloat | UnitAsk::Wake | UnitAsk::Hull;
  auto piece = [&](int k) {
    struct Ahead {  // (a first look-up from here on is told of: known_ahead.h)
      Ahead() { KnownAhead::now = true; }
      ~Ahead() { KnownAhead::now = false; }
    } ahead;
    if (k == 3) {
      for (const LampAsk& ask : lampAsks_) WorkLamps(ask);
      return;
    }
    const uint8_t which = k == 0 ? UnitAsk::Press : k == 1 ? UnitAsk::Dust : kOnWater;
    for (const UnitAsk& ask : unitAsks_) WorkUnit(ask, which);
  };
  const int pieces = lampAsks_.empty() ? 3 : 4;
  constexpr size_t kFew = 48;  // (fewer units than it takes to wake the workers for)
  if (unitAsks_.size() + lampAsks_.size() < kFew) {
    for (int k = 0; k < pieces; ++k) piece(k);
    return;
  }
  ++pooled;
  const moho::FpState fp = moho::GetFpState();  // (the frames' thread's rounding and denormals on every worker)
  Jobs::Shared().Run(pieces, [&](int k) {
    struct Here {  // (put back whatever happens)
      moho::FpState was = moho::GetFpState();
      explicit Here(const moho::FpState& to) { moho::SetFpState(to); }
      ~Here() { moho::SetFpState(was); }
    } here(fp);
    piece(k);
  });
}

void World::WorkUnits() {
  if (!unitFrame_ || (unitAsks_.empty() && lampAsks_.empty())) return;
  if (!unitWorkWas_) {
    RunUnitWork();
  } else {
    // The check: the loop has asked each look as before. What that left is kept, the looks are set back to what they were
    // before the loop, what was written down is worked off the new way, and what that leaves is compared with it, every
    // number of every unit, puff, stamp, ripple, wake and lamp. The next stretch of the loop goes on from there.
    using Kept = decltype(Values(UnitState()));
    Kept& was = *static_cast<Kept*>(unitWorkWas_.get());
    const Kept old = Values(UnitState());
    const int litUnits = lampUnits_;
    const uint32_t litPending = pendingUnits_;
    UnitState() = was;
    if (!steadyLamps) lampUnits_ = litUnits, pendingUnits_ = litPending;  // (lit in the loop, the old way alone: AskLamps)
    RunUnitWork();
    static long long rounds = 0, asked = 0, lamps = 0, differ = 0;
    int part = 0;
    auto same = [&](const auto& a, const auto& b) {
      if (!(a == b)) {
        if (++differ <= 20) printf("UNITWORK differs: part %d of what the looks keep, round %lld\n", part, rounds);
      }
      ++part;
    };
    const Kept now = Values(UnitState());
    [&]<size_t... I>(std::index_sequence<I...>) { (same(std::get<I>(now), std::get<I>(old)), ...); }(std::make_index_sequence<std::tuple_size_v<Kept>>{});
    asked += static_cast<long long>(unitAsks_.size()), lamps += static_cast<long long>(lampAsks_.size());
    if (++rounds % 200 == 0) printf("UNITWORK %lld rounds, %lld units and %lld units' lamps both ways, %lld rounds on the workers, %lld parts differ\n", rounds, asked, lamps, pooled, differ);
    was = now;
  }
  unitAsks_.clear();
  lampAsks_.clear();
}

// A ship's wake, by how far it has come since the frame before (what is on the water: AddFrame).
void World::LayWake(uint32_t id, const Model* model, Vec3 position, const Quat& orientation) {
  // [wakeway] What a ship's wake is laid from - how fast it goes, how far it has come, where it has been - is kept by
  // the game's own frames alone: a side picture (the minimap's ground, redrawn now and then with the last whole beat's
  // clock) and a further view read it and leave it, so that none of them can set a ship's clock ahead of the frames'.
  const bool keeps = !sidePicture && !extraView;
  Moving& m = moving_[id];
  const double dt = keeps ? clock_ - m.clock : 0;
  if (dt > 1e-4 && dt < 1.0) m.speed += (Length(position - m.place) / static_cast<float>(dt) - m.speed) * 0.2f;
  if (dt > 1e-4 && dt < 1.0) m.odometer += Length(Vec3{position.x - m.place.x, 0, position.z - m.place.z});  // [wakes]
  if (dt >= 1.0 || dt < 0) {
    m.speed = 0;
    m.trailCount = 0;
  }
  if (dt != 0) {
    m.place = position;
    m.clock = clock_;
  }
  const bool overWater = map.Height(Clamp(position.x, 0, static_cast<float>(map.width)), Clamp(position.z, 0, static_cast<float>(map.height))) < map.water.elevation - 0.15f;
  if (m.speed > 0.4f && overWater) {
    const Vec3 back = Rotate(orientation, {0, 0, -1});
    const Vec3 level = Normalize(Vec3{back.x, 0, back.z});
    const float halfX = (model->boundsMax.x - model->boundsMin.x) * 0.5f * model->scale, halfZ = (model->boundsMax.z - model->boundsMin.z) * 0.5f * model->scale;
    const Vec3 stern{position.x + level.x * halfZ * 0.6f, map.water.elevation + 0.03f, position.z + level.z * halfZ * 0.6f};
    // where it has been: a place kept every third of a second, the wake laid along them
    // ([wakes] the remade wake: where its middle has been, at least a tenth of the way the wake needs from the last,
    // so that the twelve kept reach the wake's end behind a large slow ship too)
    const float length = std::min(m.speed * 1.8f, 14.0f) + halfZ;
    float strength = std::min(m.speed / 2.5f, 1.0f);
    const bool remade = wakesRemade && look == Look::Modern;
    const Vec3 kept = remade ? Vec3{position.x, stern.y, position.z} : stern;
    const bool spaced = !remade || m.trailCount == 0 ||
                        Length(Vec3{kept.x - m.trail[0].x, 0, kept.z - m.trail[0].z}) >= std::max(0.5f, (length + halfZ * 0.6f) * 0.1f);
    if (keeps && ((clock_ - m.trailClock > 0.33 && spaced) || m.trailCount == 0)) {
      for (int k = std::min(m.trailCount, 11); k > 0; --k) m.trail[k] = m.trail[k - 1];
      m.trail[0] = kept;
      m.trailCount = std::min(m.trailCount + 1, 12);
      m.trailClock = clock_;
    }
    Vec3 places[13];
    places[0] = kept;
    for (int k = 0; k < m.trailCount; ++k) places[k + 1] = m.trail[k];
    // [shipwaves] (near by the ship draws real waves and leaves its own foam: the drawn wake only faintly, whole again from afar,
    // where the waves are finer than a pixel)
    if (water.ripples.shipWaves && look == Look::Modern && !extraView)
      strength *= 1 - 0.88f * water.ripples.WavesShown(position.x, position.z) * (1 - std::clamp((camera.distance - 90) / 110, 0.0f, 1.0f));
    if (remade) wakes.AddPathRemade(places, m.trailCount + 1, halfZ * 0.6f, level, length, halfX * 0.7f, strength, m.odometer);
    else if (m.trailCount >= 2) wakes.AddPath(places, m.trailCount + 1, length, halfX * 0.7f, strength);
    else wakes.Add(stern, level, length, halfX * 0.7f, strength);
  } else if (keeps && wakesRemade && look == Look::Modern) {
    // [wakeway] (a ship that has stopped, or gone aground: the way it came is let go of. Kept, it was the way of the
    // next wake too: a ship that turned where it lay and went on drew its wake along the old way, beside itself and
    // at the old heading - Chris's test of 18 November, "the wakes imprint in a spot then disappear and/or lag behind
    // the ship".)
    m.trailCount = 0;
  }
}

}  // namespace render
