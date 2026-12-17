// [shipmotion] (ship_motion.h)
#include "ship_motion.h"

#include <algorithm>
#include <cmath>

namespace render {

namespace {
constexpr float kMostStep = 1.0f / 120;
constexpr double kJump = 0.6;       // seconds: more than this between two frames is a jump, not a step
constexpr double kLeave = 2;        // seconds in which the pose of one that sinks eases out
constexpr float kMostSpeed = 25;    // world units a second: faster than any ship goes, it was set there
constexpr float kMostRoll = 0.30f, kMostPitch = 0.16f;  // slopes

// What the sea does to a ship, made larger: the waves under a hull, evened out over its length, tilt it by a tenth to a third
// of a degree in fair weather and by about one in a storm, which no one sees from the game's height. Softly held at `most`.
constexpr float kSeaTilt = 7.0f, kSeaRise = 2.2f;
float Softly(float v, float most) { return most * std::tanh(v / most); }

Vec3 Level(Vec3 v) {
  const float l = std::sqrt(v.x * v.x + v.z * v.z);
  return l > 1e-5f ? Vec3{v.x / l, 0, v.z / l} : Vec3{0, 0, 1};
}
Vec3 Side(Vec3 forward) { return {forward.z, 0, -forward.x}; }
float Ease(float dt, float seconds) { return 1 - std::exp(-dt / seconds); }
}  // namespace

void ShipMotion::Spring::Go(float goalNow, float period, float damping, float most, float dt) {
  const int steps = std::max(1, static_cast<int>(std::ceil(dt / kMostStep)));
  const float h = dt / static_cast<float>(steps), w = 6.2831853f / period, from = goal;
  for (int k = 1; k <= steps; ++k) {
    const float to = from + (goalNow - from) * static_cast<float>(k) / static_cast<float>(steps);
    speed += (w * w * (to - at) - 2 * damping * w * speed) * h;
    at = std::clamp(at + speed * h, -most, most);
  }
  goal = goalNow;
}

void ShipMotion::WakeAt(Vec3 place, Vec3 forward, float length, float beam, float speed, float x, float z, float* rise, float* slopeX, float* slopeZ) {
  *rise = *slopeX = *slopeZ = 0;
  if (speed < 0.4f) return;
  const Vec3 side = Side(forward);
  const float dx = x - place.x, dz = z - place.z;
  const float behind = length * 0.45f - (dx * forward.x + dz * forward.z);  // (from the bow)
  if (behind <= 0 || behind > 45) return;
  const float across = dx * side.x + dz * side.z, out = std::fabs(across);
  constexpr float kOpen = 0.35f;  // (the arm's angle: tan 19.5 degrees)
  const float waveLong = 0.9f + 0.35f * speed;
  const float from = (out - beam * 0.5f - behind * kOpen) / waveLong;  // (waves from the arm's crest, outward +)
  if (std::fabs(from) > 1.6f) return;
  const float high = std::min(0.022f * beam * speed, 0.20f) / std::sqrt(1 + behind / (length + 2)) * std::min(1.0f, behind / (0.2f * length + 0.2f)) *
                     std::min(1.0f, (45 - behind) / 10);
  const float bell = std::exp(-from * from * 1.6f), turn = 6.2831853f * from;
  *rise = high * bell * std::cos(turn);
  const float change = high * bell * (-6.2831853f * std::sin(turn) - 3.2f * from * std::cos(turn)) / waveLong;  // (d rise / d out)
  const float outward = across >= 0 ? 1.0f : -1.0f;
  *slopeX = change * (side.x * outward + forward.x * kOpen);
  *slopeZ = change * (side.z * outward + forward.z * kOpen);
}

void ShipMotion::Step(double clock, const std::vector<Ship>& ships) {
  const double gone = clock - clock_;
  if (clock_ >= 0 && gone == 0) {  // (a paused game, or the same frame again: only what is new is taken up)
    bool fresh = false;
    for (const Ship& s : ships) {
      const auto it = ships_.find(s.id);
      fresh = fresh || it == ships_.end() || it->second.seen != clock;  // (come into view since)
    }
    if (!fresh) return;
  }
  if (gone < 0 || gone > kJump) ships_.clear();
  const float dt = static_cast<float>(std::max(gone, 0.0));
  clock_ = clock;
  // (those under way, as they stood at the last step: the order the ships come in changes nothing)
  struct Mover {
    uint32_t id;
    Vec3 place, forward;
    float length, beam, speed;
  };
  std::vector<Mover> movers;
  for (const Ship& s : ships)
    if (const auto it = ships_.find(s.id); !s.hover && it != ships_.end())
      if (const float going = Dot(it->second.velocity, it->second.forward); going >= 0.4f) movers.push_back({s.id, s.place, Level(s.forward), s.length, s.beam, going});
  for (const Ship& s : ships) {
    auto [it, made] = ships_.try_emplace(s.id);
    State& b = it->second;
    const Vec3 forward = Level(s.forward), side = Side(forward);
    const Vec3 moved{s.place.x - b.place.x, 0, s.place.z - b.place.z};
    const float far = std::sqrt(moved.x * moved.x + moved.z * moved.z);
    const float since = static_cast<float>(clock - b.seen);  // (more than the frame's when it was out of sight in between)
    const bool again = made || since > kJump || (dt > 0 && far > kMostSpeed * since + 0.5f);
    const float alongSlope = s.slopeX * forward.x + s.slopeZ * forward.z, sideSlope = s.slopeX * side.x + s.slopeZ * side.z;
    const bool waves = s.rise != 0 || s.slopeX != 0 || s.slopeZ != 0;
    if (again) {
      b = State{};
      const float size = 1 / (1 + 0.03f * std::min(s.length, 20.0f));
      b.heave.at = b.heave.goal = Softly(s.rise * kSeaRise, 0.16f);
      b.pitch.at = b.pitch.goal = Softly(alongSlope * kSeaTilt, 0.11f * size);
      b.roll.at = b.roll.goal = Softly(sideSlope * kSeaTilt, 0.17f * size);
      b.settled = waves && s.level ? 1.0f : 0.0f;
    } else if (dt > 0 && since > 0) {
      const float ease = Ease(dt, 0.2f);
      b.velocity = b.velocity + (moved * (1 / since) - b.velocity) * ease;
      b.turning = b.turning + ((forward - b.forward) * (1 / since) - b.turning) * Ease(dt, 0.25f);
      const float speed = Dot(b.velocity, forward);
      b.gathering += ((speed - b.before) / since - b.gathering) * Ease(dt, 0.3f);
      b.before = speed;
      b.settled += ((waves && s.level ? 1.0f : 0.0f) - b.settled) * Ease(dt, 0.7f);
      // the waves of the others going by
      const float size = 1 / (1 + 0.03f * std::min(s.length, 20.0f));
      float rise = Softly(s.rise * kSeaRise, 0.16f), along = Softly(alongSlope * kSeaTilt, 0.11f * size), across = Softly(sideSlope * kSeaTilt, 0.17f * size);
      for (const Mover& o : movers) {
        if (o.id == s.id || s.still) continue;
        const float ox = s.place.x - o.place.x, oz = s.place.z - o.place.z;
        if (ox * ox + oz * oz > 45 * 45) continue;
        float r, x, z;
        WakeAt(o.place, o.forward, o.length, o.beam, o.speed, s.place.x, s.place.z, &r, &x, &z);
        // (a ship long against the waves lies across several of them: they lift it less)
        const float waveLong = 0.9f + 0.35f * o.speed, most = 1 / (1 + (s.length * s.length) / (waveLong * waveLong * 6));
        rise += r * most, along += 0.6f * (x * forward.x + z * forward.z) * most, across += 0.5f * (x * side.x + z * side.z) * most;
      }
      // its lean in a turn (by how hard it is pushed outward, the larger ship leaning at less) and its bow as it gathers speed
      const float outward = s.still ? 0.0f : speed * Dot(b.turning, side);
      const float lean = (s.hover ? -0.07f : 0.120f - 0.0055f * std::min(s.length, 14.0f)) * std::tanh(outward * (1 + 0.25f * s.length) / 3.5f);
      const float trim = s.still ? 0.0f : 0.085f / (1 + 0.09f * s.length) * std::tanh(b.gathering * (1 + 0.15f * s.length) / 2.5f) + (s.hover ? 0.0f : 0.012f * std::tanh(speed / 3));
      const float slow = (0.9f + 0.17f * std::min(s.length, 20.0f)) * (s.hover ? 0.7f : 1.0f);
      b.heave.Go(rise, 0.75f * slow, 0.45f, 10.0f, dt);
      b.pitch.Go(along + trim, 0.85f * slow, 0.42f, kMostPitch, dt);
      b.roll.Go(across + lean, slow, 0.24f + 0.016f * std::min(s.length, 16.0f), kMostRoll, dt);
    }
    b.place = s.place;
    b.forward = forward;
    b.length = s.length;
    b.beam = s.beam;
    b.seaRise = s.rise, b.seaSlopeX = s.slopeX, b.seaSlopeZ = s.slopeZ;
    b.seen = clock;
  }
  if (ships_.size() > 64 + ships.size() * 2)
    for (auto it = ships_.begin(); it != ships_.end();) it = clock - it->second.seen > kLeave ? ships_.erase(it) : std::next(it);
}

bool ShipMotion::At(uint32_t id, Pose* out) const {
  const auto it = ships_.find(id);
  if (it == ships_.end() || it->second.seen != clock_) return false;
  PoseOf(it->second, out);
  return true;
}

bool ShipMotion::Leaving(uint32_t id, double clock, Pose* out) const {
  const auto it = ships_.find(id);
  if (it == ships_.end()) return false;
  const double since = clock - it->second.seen;
  if (since < 0 || since >= kLeave) return false;
  PoseOf(it->second, out);
  const float t = static_cast<float>(1 - since / kLeave), kept = t * t * (3 - 2 * t);
  out->rise *= kept, out->slopeX *= kept, out->slopeZ *= kept, out->settled *= kept;
  return true;
}

void ShipMotion::PoseOf(const State& b, Pose* out) {
  const Vec3 side = Side(b.forward);
  out->rise = b.heave.at;
  out->slopeX = b.forward.x * b.pitch.at + side.x * b.roll.at;
  out->slopeZ = b.forward.z * b.pitch.at + side.z * b.roll.at;
  out->settled = b.settled;
  out->seaRise = b.seaRise, out->seaSlopeX = b.seaSlopeX, out->seaSlopeZ = b.seaSlopeZ;
}

void ShipMotion::Push(uint32_t id, Vec3 way, float force) {
  const auto it = ships_.find(id);
  if (it == ships_.end() || !(force > 0)) return;
  State& b = it->second;
  const float l = Length(way);
  if (!(l > 1e-5f)) return;
  way = way * (1 / l);
  // (pushed toward a side above its middle it goes over to that side: that side down)
  const float hard = std::min(0.5f * std::sqrt(force), 0.25f);  // (the root: a battleship feels a shell too, a frigate is not thrown over)
  b.roll.speed = std::clamp(b.roll.speed - Dot(way, Side(b.forward)) * hard, -0.8f, 0.8f);
  b.pitch.speed = std::clamp(b.pitch.speed - Dot(way, b.forward) * hard * 0.45f, -0.4f, 0.4f);
  b.heave.speed = std::clamp(b.heave.speed + way.y * hard * 0.5f, -0.5f, 0.5f);
}

}  // namespace render
