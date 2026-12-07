// The map tool's paint brush: strokes over a map's ground layers, kept as a GroundPaint (render/ground_paint.h).
#pragma once
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "../ground_paint.h"

namespace maptool {

struct PaintStroke {
  int layer = -1;                                // 0 (the ground under all others) to 8: what is painted; -1 (restore): every layer
  bool restore = false;                          // back to the map's own masks
  std::vector<bool> there;                       // by layer: the map has it
  std::vector<std::pair<float, float>> points;   // a path, world units; one point: a dab
  float radius = 10, hardness = 0.5f;            // hardness: the share of the radius with the full effect
  float share = 1;                               // 0..1 of the way at the full effect
  float ragged = 0, grain = 5;                   // 0..1 how torn the edge is, and how wide its tongues are, world units
  int seed = 1;
  std::function<float(float x, float z)> where;  // 0..1 times the effect at a place (empty: 1 everywhere)
};

struct PaintPatch {  // what a stroke did, for undo and redo: the changed layers' value and cover, before and after
  render::PaintRect rect;
  std::vector<size_t> layers;
  std::vector<uint8_t> before, after;
  size_t changed = 0;  // samples
  size_t Bytes() const { return before.size() + after.size(); }
};

PaintPatch Paint(render::GroundPaint* paint, const PaintStroke& stroke);
void PutPaint(render::GroundPaint* paint, const PaintPatch& patch, bool after);

}  // namespace maptool
