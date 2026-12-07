// The lifted world: a map overlay's hills (src/sim/map_overlay.h) are the picture's alone. The simulation keeps the map's own
// ground, so everything it places is drawn higher (or lower) by the overlay's difference there.
//
// What is near the ground goes with the ground exactly. What flies goes with a wide, soft copy of it that is never under the
// raised ground, so an aircraft does not shake over every ridge. The lift depends on the place alone (x, y, z): a shot's end
// and what it hits are lifted alike.
#pragma once
#include <cstdint>
#include <vector>

#include "linalg.h"
#include "scmap.h"

namespace render {

class GroundLift {
 public:
  // `differences`: raw height samples, (width + 1) * (height + 1); the map's heights already hold them.
  void Begin(const MapData* map, std::vector<int16_t> differences);
  void Reset();  // as Begin left it (a new game on the same map)
  bool On() const { return map_ != nullptr; }

  int Raw(int x, int z) const { return now_[Index(x, z)]; }  // (a vertex of the map; only while On)
  // World units; 0 while not On. Off the map the edge's.
  float Ground(float x, float z) const;
  float At(Vec3 place) const;  // a place of the simulation's
  void Raise(float place[3]) const {
    if (On()) place[1] += At({place[0], place[1], place[2]});
  }
  Vec3 Raised(Vec3 place) const { return {place.x, place.y + At(place), place.z}; }
  // How something on the ground, `half` wide to each side, leans with the raised ground: the turn to add, and its height's
  // lift (its corners' mean).
  Quat Lean(float x, float z, float half, const Quat& turn, float* lift) const;

  // The ground under a building laid level: the difference inside its box (its middle, its two ways along the ground, half its
  // size along each) is its middle's, fading to what it was over a few units. False: level already. Else the vertices changed,
  // whose drawn heights the caller moves by `moved` (raw samples, row by row).
  struct Change {
    int x0, z0, x1, z1;
    std::vector<int> moved;
  };
  bool Level(Vec3 middle, Vec3 across, Vec3 along, float halfAcross, float halfAlong, Change* out);

  // (a world made anew after a lost device: World::Keep, Give)
  struct Kept {
    std::vector<int16_t> now;
    std::vector<uint8_t> built;
  };
  Kept Keep() const { return {now_, built_}; }
  void Give(const Kept& kept) {
    if (kept.now.size() == now_.size()) now_ = kept.now, built_ = kept.built;
  }

 private:
  size_t Index(int x, int z) const { return static_cast<size_t>(z) * static_cast<size_t>(map_->width + 1) + static_cast<size_t>(x); }
  const MapData* map_ = nullptr;
  std::vector<int16_t> begun_, now_;
  std::vector<uint8_t> built_;  // (a building's: another beside it does not change it)
  std::vector<float> high_;     // (what flies: world units, every kHighCell)
  int highX_ = 0, highZ_ = 0;
};

}  // namespace render
