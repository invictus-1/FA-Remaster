// [shipmotion] Ships with weight (Chris, 2026-12-16: "Ship motion and wakes"), in the picture alone: World::shipMotion,
// on by default (viewer --no-ship-motion). Without it what floats is set on the waves exactly as they stand under it at each moment
// (World::RideWaves, Ocean::BobAt); with it each ship is a damped spring after them:
//   - its heave, pitch and roll follow the waves with a delay, the slower the longer the ship, and swing on after a push;
//   - it leans outward in a turn (a hover unit inward) and lifts its bow as it gathers speed;
//   - its own guns push it back, hits and near misses push it away;
//   - the waves of a ship going by rock it, a small one more than a large one.
// Stepped once a frame by the game's clock, in steps of at most 1/120 s, so that it moves alike at any frame rate and
// stands still in a paused game; after a jump (a replay wound on, a load, a teleport, a while out of sight) it starts
// again at rest on the waves. All a ship carries follows, its pose being asked in one place (RideWaves).
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "linalg.h"

namespace render {

class ShipMotion {
 public:
  // A ship (or a hover unit) as the game has it this frame, and the waves under it: their rise over the water's level and
  // their slopes along x and z (Ocean::Bob).
  struct Ship {
    uint32_t id = 0;
    Vec3 place;
    Vec3 forward;          // its way (made level here)
    float length = 1, beam = 1;  // world units
    bool hover = false;
    bool still = false;    // no sea moves it (being built, a hover unit on the beach): it comes to rest, level
    bool level = true;     // it lies at the water's level itself: there it settles into the sea by its draught
    float rise = 0, slopeX = 0, slopeZ = 0;
  };
  struct Pose {
    float rise = 0, slopeX = 0, slopeZ = 0;  // as Ocean::Bob, with the ship's own motion in it
    float settled = 0;                       // 0..1: how far it has settled into a sea with waves (its draught, eased)
    float seaRise = 0, seaSlopeX = 0, seaSlopeZ = 0;  // the waves under it themselves
  };
  // The frame's ships all at once; `clock` the game's time in seconds. The same clock again: nothing moves.
  void Step(double clock, const std::vector<Ship>& ships);
  // A ship's pose now; false: not one of the ships stepped lately.
  bool At(uint32_t id, Pose* out) const;
  // The pose of one that has left the ships (it is sinking), easing out within two seconds; false: none, or over.
  bool Leaving(uint32_t id, double clock, Pose* out) const;
  // A push on a ship, `force` as a share of what its hull stands (a shell's damage over the ship's health), along `way`
  // (the way it is pushed, any length; its height lifts it), from the next step on.
  void Push(uint32_t id, Vec3 way, float force);
  bool Known(uint32_t id) const { return ships_.count(id) != 0; }
  void Clear() { ships_.clear(), clock_ = -1; }

  // How far the waves behind the bow of a ship going by (its place, way, length, beam, speed) lift the water at (x, z), and
  // their slopes there: the two arms of crests it draws after it, some 19 degrees to either side of its track.
  static void WakeAt(Vec3 place, Vec3 forward, float length, float beam, float speed, float x, float z, float* rise, float* slopeX, float* slopeZ);

 private:
  struct Spring {
    float at = 0, speed = 0, goal = 0;
    void Go(float goalNow, float period, float damping, float most, float dt);
  };
  struct State {
    Vec3 place, forward;
    float length = 1, beam = 1;
    Vec3 velocity;             // eased (the game moves by tenths of a second)
    Vec3 turning;              // the change of its way a second, eased
    float gathering = 0;       // its speed's change a second, eased
    float before = 0;          // its speed the frame before
    Spring heave, pitch, roll;  // pitch: the slope along its way (bow up +); roll: the slope to its side (that side up +)
    float settled = 0;
    float seaRise = 0, seaSlopeX = 0, seaSlopeZ = 0;
    double seen = -1;
  };
  static void PoseOf(const State& b, Pose* out);
  std::unordered_map<uint32_t, State> ships_;
  double clock_ = -1;
};

}  // namespace render
