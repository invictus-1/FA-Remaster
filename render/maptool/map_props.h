// The map tool's props: what there is to place, and the brush that scatters it. What stands is kept as an OverlayProps
// (render/ground_props.h).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../ground_props.h"
#include "core/vfs.h"

namespace maptool {

struct PropKind {
  std::string name;       // its blueprint's path without the first "/" and "_prop.bp": env/evergreen/props/trees/pine06
  std::string blueprint;  // the whole path, lower case
  std::string kind;       // tree, bush, rock, wreck, other
  std::string from;       // game, ours, map (the open map's own folder)
  float height = 0;       // world units, as its blueprint says; 0: not known
  bool here = false;      // the open map has some of its own
};

// What can be placed on a map: the game's and ours, the map's own (`folder`: the map's, with its last "/"), and all of `used` (blueprints of
// the props the map has). By name, the map's first.
std::vector<PropKind> PropKinds(const moho::Vfs& vfs, const std::string& folder, const std::vector<std::string>& used);
// By its name, or by the last part of it where only one has that; null: none.
const PropKind* FindProp(const std::vector<PropKind>& kinds, const std::string& name);
// One of a kind as it stands by itself: how far it leans with the ground, and how deep it stands in it.
render::OverlayProp Standing(const PropKind& kind);

// A prop drawn small, for a panel: triangles to lay over each other in their order (the far ones first), seen from a little above. It only reads
// files, so any thread may make it.
struct PropPicture {
  struct Corner {
    float x, y;  // 0..1 of a square, y down
    float u, v;
    float light;  // 0..1
  };
  struct Part {
    std::string texture;  // a .dds, virtual path
    bool alpha = false;   // it has holes (leaves); else its alpha channel means something else
    std::vector<Corner> corners;  // three a triangle
  } part;
  float width = 0, height = 0;  // world units, of the model itself
};
bool DrawProp(const moho::Vfs& vfs, const std::string& blueprint, PropPicture* picture);

struct PropPatch {  // what a command did, for undo and redo. One that was changed is in both, with its number
  std::vector<render::OverlayProp> added, removed;
  std::vector<render::OverlayProps::Gone> gone;
  bool Empty() const { return added.empty() && removed.empty() && gone.empty(); }
  size_t Bytes() const { return (added.size() + removed.size()) * sizeof(render::OverlayProp) + gone.size() * sizeof(render::OverlayProps::Gone); }
};
void PutProps(render::OverlayProps* props, const PropPatch& patch, bool after);

struct Scatter {
  std::vector<const PropKind*> kinds;
  std::vector<std::pair<float, float>> points;  // a path, world units; one point: a dab
  float radius = 20, hardness = 0.5f;           // hardness: the share of the radius with all of them; from there on fewer and fewer
  float spacing = 2;                            // world units between two
  float sizeFrom = 0.8f, sizeTo = 1.2f;
  float clumps = 0;                             // 0 evenly, 1 in groups with bare ground between
  int seed = 1;
  std::function<bool(const PropKind& kind, float x, float z)> may;  // may one stand there
  struct Taken {  // what stands already: one of the same kinds is kept half the spacing away from, another only so that they do not stand in each other
    float x, z;
    bool same;
  };
  std::vector<Taken> taken;
};
// The same places every time for the same values: a stroke that grows keeps what it had. False: far too many.
bool ScatterProps(const Scatter& scatter, render::OverlayProps* props, PropPatch* patch);

float AwayFrom(const std::vector<std::pair<float, float>>& points, float x, float z);  // how far a place is from a path

}  // namespace maptool
