// [unitlook] What the map tool tries on a unit (unit_layer_set): dirt, dust, snow, water, rust or soot laid over its surface, ours or the
// game's own, worked out in the shader from its shape alone. Drawn by a variant of the models' shader (MeshRenderer::PrepareLooks) that
// nothing but a level with a look asks for: a game never makes it, and its shaders stay as they are. Never part of a unit's files.
#pragma once
#include <array>
#include <memory>
#include <string>

#include "json.h"
#include "linalg.h"

namespace render {

struct UnitLook {
  // In the order they lie over each other.
  enum Kind { Rust, Scorch, Dirt, Dust, Wet, Snow, Kinds };
  static constexpr const char* kNames[Kinds] = {"rust", "scorch", "dirt", "dust", "wet", "snow"};
  // Where a layer gathers first.
  enum Where { All, Up, Recesses, Edges, Ground, Wheres };
  static constexpr const char* kWheres[Wheres] = {"all", "up", "recesses", "edges", "ground"};
  struct Layer {
    float strength = 0;             // 0 none, 1 all it can
    float size = 1;                 // its patches, times their own size
    int where = All;
    float color[3] = {-1, -1, -1};  // as on the screen; -1: its own
    bool operator==(const Layer&) const = default;
  };
  std::array<Layer, Kinds> layers;
  UnitLook();  // each layer where it lies by itself, none of it there
  bool operator==(const UnitLook&) const = default;
  bool Any() const;
  std::string Json() const;  // {"rust": {...}, ...}: every layer's values
};

// The same as the shader takes it (cbuffer MeshKind's rows from its ninth on): two rows a layer (its colour, linear, and its strength;
// where, 1 / size), then the model's lowest point, 1 / its height, its patches' scale and how far up the ground's dirt reaches.
struct UnitLookDraw {
  static constexpr int kRows = UnitLook::Kinds * 2 + 1;
  float rows[kRows * 4] = {};
  UnitLookDraw(const UnitLook& look, Vec3 low, Vec3 high);  // (the model's box, world units)
};

extern const char kUnitLookBlock[];  // UnitLookSurface; after the lighting's block and MeshKind

}  // namespace render
