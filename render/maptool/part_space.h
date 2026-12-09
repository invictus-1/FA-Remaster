// [unitparts] A box of cells round a unit, or a part of one: what is outside it, how far its surface is, and the shortest free way from
// one place to another. World units, the model at rest.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "../models.h"

namespace maptool {

// The nearest place of a triangle (a, and the ways from it to its other corners).
render::Vec3 NearestOf(render::Vec3 p, render::Vec3 a, render::Vec3 ab, render::Vec3 ac);

class PartSpace {
 public:
  // `whole`: one round the whole unit, whose outside this one's begins from (null: from the box's rim). `takes`: which bones' triangles count.
  PartSpace(const render::UnitSurface& surface, float scale, render::Vec3 low, render::Vec3 high, float cell, const PartSpace* whole, const std::function<bool(int bone)>& takes);
  bool Holds(render::Vec3 low, render::Vec3 high) const;
  float CellSize() const { return cell_; }
  // How far the surface is (below 0: inside): well known near it, about right farther off; far outside the box 1e9. And the way out.
  float Away(render::Vec3 p) const;
  render::Vec3 Out(render::Vec3 p) const;
  // For something of this radius, from a to b; empty: there is none.
  std::vector<render::Vec3> Way(render::Vec3 a, render::Vec3 b, float thick) const;

 private:
  size_t At(int x, int y, int z) const { return (static_cast<size_t>(z) * static_cast<size_t>(n_[1]) + static_cast<size_t>(y)) * static_cast<size_t>(n_[0]) + static_cast<size_t>(x); }
  bool In(int x, int y, int z) const { return x >= 0 && y >= 0 && z >= 0 && x < n_[0] && y < n_[1] && z < n_[2]; }
  render::Vec3 Middle(int x, int y, int z) const { return low_ + render::Vec3{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f} * cell_; }
  bool Cell(render::Vec3 p, int c[3]) const;
  void Spread(int by, float from);

  render::Vec3 low_;
  float cell_ = 1;
  int n_[3] = {};
  std::vector<float> away_;        // each cell's middle's
  std::vector<uint8_t> outside_;  // (and not touched by the surface)
};

}  // namespace maptool
