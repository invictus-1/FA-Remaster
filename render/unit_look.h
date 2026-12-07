// [unitlook] What the map tool tries on a unit (unit_layer_set): dirt, dust, snow, water, rust or soot laid over its surface, ours or the
// game's own, worked out in the shader from its shape alone. Drawn by a variant of the models' shader (MeshRenderer::PrepareLooks) that
// nothing but a level with a look asks for: a game never makes it, and its shaders stay as they are. Never part of a unit's files.
// And materials by the unit's parts (unit_material_set): steel, light steel, tracks, ... as its part map says (<kUnitLibrary>/units/<ID>/
// <ID>_parts.png, _parts.json, _wear.png: the visuals session's unit_parts.py), else the whole unit. A material is one of the library's
// (<kUnitLibrary>/materials/materials.json; <name>_albedo, _normal, _arh.dds, the arh's alpha its metalness), laid on along the model's
// three axes; the paint's own light and dark (panel lines, wear) stays in it. Recipe(): the same for whoever bakes the unit's textures
// (visuals/takumi/RECIPE.md).
#pragma once
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gfx.h"
#include "json.h"
#include "linalg.h"

namespace render {

inline constexpr const char* kUnitLibrary = "/unit-library";  // (the map tool's --unit-library)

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
  struct Part {
    std::string material;           // "": its own
    float size = 1;                 // times the material's own
    float strength = 1;             // how much of the material, 0..1
    float color[3] = {-1, -1, -1};  // what the material, or its own paint, is multiplied by, as on the screen; -1: not
    float roughness = 0;            // added: -1 a mirror .. 1 matt
    float metal = 0;                // added: -1 paint .. 1 bare metal
    float relief = 1;               // the material's, times its own
    float wear = 0;                 // paint gone from its edges down to bare metal, 0..1
    float dirt = 0;                 // dark dirt in its recesses, 0..1
    bool operator==(const Part&) const = default;
  };
  std::map<std::string, Part> parts;  // by the part's name; kWhole: every part without one of its own
  static constexpr const char* kWhole = "Whole unit";
  UnitLook();  // each layer where it lies by itself, none of it there
  bool operator==(const UnitLook&) const = default;
  bool Any() const;
  std::string Json() const;       // {"rust": {...}, ...}: every layer's values
  std::string PartsJson() const;  // {"Steel": {...}, ...}: the parts with values of their own
};

// The same as the shader takes it (cbuffer MeshKind's rows from its ninth on): two rows a layer (its colour, linear, and its strength;
// where, 1 / size), then the model's lowest point, 1 / its height, its patches' scale and how far up the ground's dirt reaches.
// Then three rows for each number of the part map (0: where there is none): its tint (linear; 1: none) and strength; the material's
// slice (-1: none), 1 / its size in world units, roughness, metal; relief, wear, dirt
// and how light the part's own paint is on average (linear; 0: not known).
struct UnitPart {
  int id = 0;
  std::string name;
  float share = 0;        // of its texture
  float color[3] = {};    // its paint on average, as on the screen
};
struct UnitMaterial {
  std::string name, what, files;  // files: the path up to "albedo.dds"
  float size = 1;                 // world units a tile covers
};
std::string Recipe(const std::string& id, const UnitLook& look, const std::vector<UnitPart>& there, const std::vector<UnitMaterial>& materials);
struct UnitLookDraw {
  static constexpr int kParts = 16, kPartsAt = UnitLook::Kinds * 2 + 1, kRows = kPartsAt + kParts * 3;
  float rows[kRows * 4] = {};
  // slots 17..21: the part map, worn edges and recesses, the materials' pictures (none: nothing of it is read)
  gfx::Texture parts, wear, albedo, normal, arh;
  UnitLookDraw(const UnitLook& look, Vec3 low, Vec3 high);  // (the model's box, world units)
  // `there`: the unit's parts (none: the whole unit); `slices`: the materials laid, each its place in the pictures.
  void SetParts(const UnitLook& look, const std::vector<UnitPart>& there, const std::vector<UnitMaterial>& slices);
};

extern const char kUnitLookBlock[];  // UnitLookSurface; after the lighting's block and MeshKind

}  // namespace render
