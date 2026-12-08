// [rocks] Rocks made from a few values and a seed (the rock_ commands): the shape, its four levels of detail and its baked textures, as
// the very files a prop of ours is made of (.scm, .dds, _prop.bp), so that the one being tried is drawn as the one saved will be. Every
// stone is a cube blown up to a ball and cut: a texel's and a vertex's place both come from the same function, so nothing is unwrapped.
// The surface is one of our ground materials; nothing of the game's files goes into one.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace maptool {

struct RockValues {
  std::string kind = "boulder";  // RockKinds
  int seed = 1;
  float width = 2, height = 1.4f;  // world units; height: above the ground
  float roughness = 0.5f, cracks = 0.3f, flat = 0.2f, moss = 0, snow = 0;  // 0..1
  float soil = 0, glow = 0;                                                // 0..1: how far up the ground's material lies on it; its light (crystal: all of it, else its cracks)
  std::string material = "setonsr_rock_pale", ground = "setonsr_soil";  // its stone; what lies at its foot
  bool operator==(const RockValues&) const = default;
};

struct RockKind {
  const char *name, *what;
  RockValues start;  // what a new one of it begins with
};
const std::vector<RockKind>& RockKinds();
const RockKind* FindRockKind(const std::string& name);

// A ground material's colour, roughness and height, from a size of its files about 1024 wide, and ever smaller ones.
struct RockSurface {
  std::string name;
  float tile = 4;  // world units across
  struct Level {
    int size;
    std::vector<float> texels;  // r g b roughness height
  };
  std::vector<Level> levels;
};
// `albedo`, `arh`: the two files' bytes. False: they cannot be read here.
bool ReadRockSurface(const std::string& name, const std::string& albedo, const std::string& arh, RockSurface* out);

struct RockFiles {
  std::vector<std::pair<std::string, std::string>> files;  // name, bytes: <name>_lod0.scm, ..., <name>_prop.bp
  std::vector<int> triangles;                              // of each level
  float size[3] = {};                                      // across, up (above the ground), along
  int texture = 0;                                         // the colour's side in texels
};
// `name`: what the files are called by. `draft`: smaller textures, for while a value moves. The textures come uncompressed (texconv
// makes the kept ones smaller).
// `ground`: the material of `values.ground` (null: no soil).
RockFiles MakeRock(const RockValues& values, const RockSurface& surface, const RockSurface* ground, const std::string& name, bool draft);

}  // namespace maptool
