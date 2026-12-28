// [machinery] A factory's machinery that works while it builds, in the picture alone: the moving parts of a remastered
// unit stand on bones of its levels past the simulation's skeleton (appended after it, by name: models.cpp), and a side
// file beside its levels, <file>_machinery.json, says how each moves (docs/render-answers.md, "factory machinery as a
// production line"):
//   keys    a work cycle: keyframes [t, [rx, ry, rz], [tx, ty, tz]] over its period (t 0..1; degrees turned X, then Y, then
//           Z about the bone's head in its parent's axes at rest; a move in units), eased "sine" or "linear" between keys,
//           wrapping from the last key to the first
//   loop    a conveyor's part: slid along an axis from range[0] to range[1] over the period less its gap, then hidden for
//           the gap (the jump back)
//   scroll  a belt: its strip of the texture slides along its axis, wrapped within it (one belt a model)
// A key may also scale its part in its own axes at rest: [t, [rx, ry, rz], [tx, ty, tz], <scale>] with <scale> one number
// or [sx, sy, sz] (1: its size), eased with the rest of the key (a storage cell filling, a cap breathing).
// and emitters on a bone that play while a named bone's cycle is within windows of it ("on_keys"), in the state they name
// ("state": "building", the default, "idle" or "always"; without "on_keys" all through it), and lamps of the unit's
// lights.bp that pulse ("lamps": index, period, phase, low, state), and parts whose own lit texture pulses ("glow": bone,
// period, phase, low, ease, state; the same timing as a lamp gives both one beat). A lamp's or a glow's state "charge" follows
// the reload of the unit's first weapon (FrameUnit::charge) instead of the clock: `low` after a shot, from `phase` (a share of
// the reload) on up to full over `rise`; a loaded one stays full. A part's "building"
// motion plays while the factory builds; its "idle" motion (keys or loop, optional) while it does not - a slow standby, so
// that a base's factories are not dead still between builds; without one it rests.
// [wheels] A part may be a wheel instead ("mode": "wheel" on the part itself, with "radius" in the model's units and
// "axis", its axle in the model's axes at rest, [1, 0, 0] when left out): it turns about its head by how far its unit
// has travelled forward over the ground, travel / radius, back again as the unit backs; a mobile unit's wheels, each on a
// bone of its own after the simulation's. No state, no period: a standing unit's wheels stand, a paused game's too.
// [wires] A wire between two bones that move against each other ("wires", beside "bones"): {"name", "from", "from_at", "from_way",
// "to", "to_at", "to_way", "side", "length", "sag", "bones": [...]}, places and length in the model's units, at rest; the ways out of
// its sockets, and its links' x at `from`. Each of "bones" (its links, from end to end, after the simulation's; their parent `from`) is
// laid along the wire as its two ends stand now (wire_curve.h): its length stays. Seen from afar (kWiresTo times the model's size)
// the links are hidden. The map tool's part_save writes this entry.
// Building is the unit's work going on (0 < workProgress < 1, its progress moving within the last half second); the
// parts blend between their rest and their work over the file's blend (0.5 s), on the game's clock: a paused game stops
// them. The simulation never sees any of it.
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "frame.h"
#include "linalg.h"
#include "mesh_renderer.h"
#include "models.h"
#include "wire_curve.h"

namespace render {

class Particles;
class Ribbons;
class BuildEffects;

struct MachinerySpec {
  struct Key {
    float t = 0;
    Quat turn;
    Vec3 move;
    Vec3 scale{1, 1, 1};
    bool sine = true;
  };
  enum class State { Building, Idle, Always, Charge };
  struct Emitter {
    std::string blueprint;
    int of = -1;  // the part whose cycle its windows are of (an index into `parts`; its own part when the file names none)
    std::vector<std::pair<float, float>> windows;  // none: all through its state
    State state = State::Building;
  };
  // a lamp of the unit's lights.bp (its place in that list) pulsing between `low` and full over its period, in its state
  // (outside it the lamp is as the list has it); ease "sine" (a breath) or "beat" (a sharp flash and a slower fade)
  struct Lamp {
    int index = 0;
    float period = 2, phase = 0, low = 0.2f;
    bool beat = false;
    State state = State::Always;
    float rise = 0.2f;  // [charge] (Charge: from `phase` on, over this share of the reload, from low to full)
  };
  struct Motion {
    enum Mode { Still, Keys, Loop, Scroll } mode = Still;
    float period = 1, phase = 0;
    std::vector<Key> keys;  // (Keys: by t)
    Vec3 axis{0, 0, 1};     // (Loop)
    float from = 0, to = 0, gap = 0;
  };
  // [buildarms] (Chris's big test, 2026-11-02: "the extra arms just move but don't actually help build like shoot the build
  // laser thing and its pointing down") A part that turns toward what the factory builds while it builds: its `axis` (the
  // way it points at rest, in the model's axes) turned onto the way from its head to the target - a bone of the unit (`at`,
  // its build attach point) lifted `lift` units, where the unit being built stands - by `strength` of its work (1: all of
  // it), after its own motion. Its children follow it.
  struct Aim {
    int at = -1;
    float lift = 0, strength = 1;
    Vec3 axis{0, 0, 1};
  };
  // [buildarms] a build beam from a part (its head moved `offset`, in the model's axes at rest and in WORLD units (not the
  // model's: times UniformScale), the tool's tip) to the target
  // as the aim's (`at`, `lift`): a build beam (the game's, or `blueprint`, in the faction's look) with its sparks and light,
  // while the factory builds (within the part's own cycle's windows `on_keys`, else all through it)
  struct Beam {
    std::string blueprint;  // ("": the game's build beam, /effects/emitters/build_beam_01_emit.bp)
    int at = -1;
    float lift = 0, width = 0.08f;
    Vec3 offset;
    std::vector<std::pair<float, float>> windows;
  };
  struct Part {
    int bone = -1, parent = -1;  // in Model::bones
    Motion work, idle;           // while it builds, and while it does not (Still: at rest)
    std::vector<Emitter> emitters;
    Aim aim;    // [buildarms] (at -1: none)
    float wheelRadius = 0;      // [wheels] over 0: a wheel of this radius (model units), turned by the unit's travel ...
    Vec3 wheelAxis{1, 0, 0};    // ... about this axle (the model's axes at rest)
    std::vector<Beam> beams;  // [buildarms]
  };
  std::vector<Part> parts;  // parents before their children
  std::vector<Lamp> lamps;
  // a part whose lit texture pulses (its vertices' glow scaled), timed as a lamp
  struct Glow {
    int bone = -1;
    Lamp timing;
  };
  std::vector<Glow> glowParts;
  struct Wire {  // [wires]
    int from = -1, to = -1;  // in Model::bones
    WireEnds rest;           // the model at rest
    float length = 0, sag = 0;
    std::vector<int> bones;         // rising
    std::vector<WireJoint> joints;  // theirs at rest
  };
  std::vector<Wire> wires;
  bool chargeAlone = false;  // [charge] nothing but resting parts that glow by the charge: loaded, it stands as if it had none
  bool glows = false;  // (glowParts not empty: the rows carry each bone's glow, MeshRenderer)
  bool scales = false;      // a key of a part scales it
  bool wheels = false;      // [wheels] a part is a wheel
  size_t simBones = 0;      // Model::bones up to here are the simulation's
  float blend = 0.5f;       // seconds between rest and work
  // its belt (the first "scroll" part): the bone whose vertices are it, its axis (0: u, 1: v), where its strip begins along
  // it and how long it is (texture units), how fast it moves (texture units a second); beltBone -1: none
  int beltBone = -1, beltAxis = 1;
  float beltFrom = 0, beltLength = 1, beltSpeed = 0;
  float wheelsAlone = 0;  // [manyunits] nothing but wheels, each on the unit's root: the largest one's radius (model units); else 0
};

// Reads a side file against the model's bones (the extras appended). Null, with why, when nothing in it can be used.
std::shared_ptr<const MachinerySpec> ReadMachinery(const std::string& text, const std::vector<ModelBone>& bones, std::string* why);

// [wires] A wire's ends with its two bones posed so (model units), in `from`'s frame as it stands at rest; and its joints there.
WireEnds WireNow(const MachinerySpec::Wire& wire, const std::vector<ModelBone>& bones, Vec3 fromAt, const Quat& fromTurn, Vec3 toAt, const Quat& toTurn);

class Machinery {
 public:
  Machinery(Particles* particles, Ribbons* ribbons = nullptr, BuildEffects* build = nullptr) : particles_(particles), ribbons_(ribbons), build_(build) {}
  // Once a frame, before the first view lists its units (`first`: the first view; the others keep its lists). The units
  // not drawn in the frame before are let go (their emitters stopped). `eye`: where the camera is; a factory farther from it
  // than kFar is not worked out (its parts stand at rest and its emitters stop: from there its parts are a few pixels).
  // (`fovY`: the camera's; `second`: another view of the same scene, a second one or an inset)
  void Begin(double clock, bool first, Vec3 eye, float fovY, bool second);
  // [restart] (World::RestartGame, the interface's request 45 R1; with the particles cleared) A new game on the same map,
  // whose units' numbers are used again: every unit's parts at rest, its emitters' handles forgotten.
  void Forget() {
    units_.clear();
    clock_ = 0;
  }
  static constexpr float kFar = 250;
  // [manyunits] ... and a unit whose machinery is its wheels alone, only as far as the largest is a pixel in radius on a 4K screen
  // (this many of its radii away through the usual lens, more through a longer one; not while a second view is
  // drawn, whose camera may be nearer): in a battle of 16,000 units seen from 250 up every wheel of thousands of tanks was turned, a
  // tenth of a pixel each
  static constexpr float kWheelTo = 2400;
  static constexpr float kWiresTo = 30;  // [wires]
  // A unit drawn with a model that has machinery, standing at `at`, turned `turn`, of that faction (its emitters'): its
  // parts posed into `pose` (the simulation's bones and then the parts', in lists kept until the frame's last draw); its
  // emitters started, moved and stopped (the first view only). Returns how far its belt has moved along its strip
  // (MeshRenderer::Belt; -1: it has none).
  float PoseUnit(const FrameUnit& unit, const Model& model, Vec3 at, const Quat& turn, const std::string& faction, Pose* pose);
  // How strong a unit's lamp is this frame by its pulse (its place in the model's lights; 1: as the list has it).
  float LampScale(uint32_t unit, size_t lamp) const;

  int posed = 0;  // units posed this frame

 private:
  struct UnitState {
    float work = 0;           // 0 rest .. 1 working
    float progress = -1;      // its workProgress when last seen
    double moved = -1e9;      // when that last changed
    double seen = -1;         // the clock it was last drawn at
    double belt = 0;          // how far its belt has moved (texture units)
    // [wheels] how far it has travelled forward since it was first posed (world units; back counts back), and where
    // it stood when that was last added up
    double travel = 0;
    Vec3 stood;
    bool hasStood = false;
    std::vector<uint32_t> emitters;  // per part's emitter, flattened (0: none playing)
    std::vector<float> lamps;        // per lamp of the model's lights: its strength this frame (1: as listed)
    struct Laid {  // [wires] a wire as it was last worked out, in `from`'s frame: again only once its ends move against each other
      Vec3 b, wayB;
      std::vector<WireJoint> joints;
    };
    std::vector<Laid> wires;
  };
  Particles* particles_;
  Ribbons* ribbons_;      // [buildarms] (the beams' line)
  BuildEffects* build_;   // [buildarms] (their sparks and light, with the remastered build look)
  std::unordered_map<uint32_t, UnitState> units_;
  std::deque<std::vector<FrameBone>> lists_;
  std::deque<std::vector<float>> scaleLists_, glowLists_;
  double clock_ = 0;
  bool first_ = true;
  float wheelTo_ = kWheelTo;  // [manyunits] (kWheelTo through this frame's lens)
  bool second_ = false;       // (a second view drawn since the last first one)
  Vec3 eye_;
};

}  // namespace render
