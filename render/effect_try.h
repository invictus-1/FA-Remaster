// What the map tool tries on an effect (render/maptool/map_play.h), by its blueprint's path; a game has none of it. Emitters
// take it in Particles::Start, beams and trails in Ribbons, in the remastered look.
#pragma once
#include <string>

#include "linalg.h"

namespace render {

struct EffectTry {
  bool on = true;
  float size = 1, time = 1, strength = 1;  // times its own; time 2: twice as long
  float count = 1, speed = 1;              // emitters: how many particles, how fast they are thrown
  bool colored = false;
  Vec3 color{1, 1, 1};  // in place of its own hue, linear (its brightness stays; a simulated fire's smoke keeps its own)
  bool Plain() const { return on && size == 1 && time == 1 && strength == 1 && count == 1 && speed == 1 && !colored; }
  bool operator==(const EffectTry& t) const {
    return on == t.on && size == t.size && time == t.time && strength == t.strength && count == t.count && speed == t.speed && colored == t.colored && color.x == t.color.x && color.y == t.color.y &&
           color.z == t.color.z;
  }
};

// One that played, in the order they first came.
struct EffectPlayed {
  std::string path;
  int count = 0, blend = 0;
  double first = 0;
  bool ours = false;     // its file is one of the visuals track's
  bool covered = false;  // a volume was drawn in its place (the last time)
  int band = 0;          // 1 a beam, 2 a trail
};

}  // namespace render
