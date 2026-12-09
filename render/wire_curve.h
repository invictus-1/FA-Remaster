// [wires] A wire between two parts of a unit that move against each other: its length stays, it leaves each end along that end's own
// way, and what it has too much of bows out (and hangs, with `sag`). The game's picture (machinery.h) and the map tool work it out alike.
#pragma once
#include <cstddef>

#include "linalg.h"

namespace render {

struct WireEnds {
  Vec3 a, wayA;  // where it begins, and the way it leaves there (of length 1)
  Vec3 b, wayB;  // the other end: the way out of it there, toward the wire
  Vec3 side;     // at a, across the wire: its links' x there
  Vec3 down{0, -1, 0};
};
struct WireJoint {
  Vec3 at;    // the link's middle
  Quat turn;  // its y along the wire
};
// `count` joints at equal lengths along it. Returns its length as it lies: more than `length` where its ends are too far apart for it.
float WireJoints(const WireEnds& ends, float length, float sag, size_t count, WireJoint* joints);
// Its place at t (0..1), for drawing it as a line (made of the same curve).
void WireLine(const WireEnds& ends, float length, float sag, size_t count, Vec3* line);
// The turn whose x, y and z axes these are (right-handed, of length 1).
Quat TurnOf(Vec3 x, Vec3 y, Vec3 z);

}  // namespace render
