// [unitlights] What the map tool does with a unit's lights (docs/render-unit-lights.md): its list read, changed and written again; the
// unit turned at its turrets; and its surface, for where a click lands on it and what a lamp shines on.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../frame.h"
#include "../models.h"

namespace maptool {

struct LightEntry {  // one entry of <id>_lights.bp, with what is left out as the renderer takes it
  render::Vec3 position, direction, color{1, 1, 1};
  std::string bone, kind;
  float radius = 1.5f, strength = 1, blink = 0, cone = 0, glow = 0.15f;
  bool Beam() const { return cone > 0 && cone < 179 && Length(direction) >= 0.01f; }
};
bool ReadLightList(const std::string& text, std::vector<LightEntry>* list);
std::string WriteLightList(const std::string& id, const std::vector<LightEntry>& list);

// Degrees as the tool gives them: turn 0 straight ahead, + to the unit's right; tilt 0 level, + up.
render::Vec3 Facing(float turn, float tilt);
void AimOf(render::Vec3 facing, float* turn, float* tilt);

// A light's twin on the unit's other side (on the bone there, where the unit has one by that name).
LightEntry Twin(LightEntry light, const std::vector<render::ModelBone>& bones);

// Bones turned about their own axes, by name in lower case: turn and tilt in degrees. The pose: every bone, as a game's frame has it.
using BoneTurns = std::map<std::string, std::pair<float, float>>;
std::vector<render::FrameBone> Posed(const render::Model& model, const BoneTurns& turns);

// A unit's surface as it is posed, in its own frame (world units, the unit not turned).
class Hull {
 public:
  Hull(const render::UnitSurface& surface, const render::Model& model, const std::vector<render::FrameBone>& pose);
  struct Hit {
    float away = 0;
    render::Vec3 normal;  // outward
    int bone = 0;
    bool outside = false;  // it is met from outside
  };
  bool Cast(render::Vec3 from, render::Vec3 along, float most, Hit* hit) const;
  // Most ways out of this point meet the surface from within. `nearest`: how far the nearest it meets is, of fourteen ways (1e9: none).
  bool Inside(render::Vec3 at, float* nearest) const;

 private:
  struct Chunk {
    render::Vec3 low, high;
    size_t from, to;  // of triangles_
  };
  struct Triangle {
    render::Vec3 a, ab, ac, normal;
    int bone;
  };
  std::vector<Triangle> triangles_;
  std::vector<Chunk> chunks_;
};

}  // namespace maptool
