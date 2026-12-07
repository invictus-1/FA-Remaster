// (map_lights.h)
#include "map_lights.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "../bp_reader.h"

namespace maptool {

using render::Quat;
using render::Vec3;

namespace {
constexpr float kDegree = 0.01745329252f;

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

bool ReadLightList(const std::string& text, std::vector<LightEntry>* list) {
  list->clear();
  render::BpValue file;
  if (text.empty()) return true;
  if (!render::ReadBlueprintFile(text, &file)) return false;
  for (const render::BpValue& e : file.items) {
    auto three = [&](const char* name, Vec3 fallback) {
      const render::BpValue& v = e[name];
      if (v.items.size() < 3) return fallback;
      return Vec3{static_cast<float>(v.Item(0).NumberOr(0)), static_cast<float>(v.Item(1).NumberOr(0)), static_cast<float>(v.Item(2).NumberOr(0))};
    };
    auto number = [&](const char* name, float fallback) { return static_cast<float>(e[name].NumberOr(fallback)); };
    LightEntry l;
    l.position = three("Position", l.position);
    l.direction = three("Direction", l.direction);
    l.color = three("Color", l.color);
    l.bone = e["Bone"].StringOr(std::string());
    l.kind = e["Kind"].StringOr(std::string());
    l.radius = number("Radius", l.radius);
    l.strength = number("Strength", l.strength);
    l.blink = number("Blink", l.blink);
    l.cone = number("Cone", l.cone);
    l.glow = number("Glow", l.glow);
    list->push_back(l);
  }
  return true;
}

std::string WriteLightList(const std::string& id, const std::vector<LightEntry>& list) {
  std::string out = "-- " + id + ": its lights, written by Takumi (docs/render-unit-lights.md)\nUnitLights {\n";
  char text[200];
  auto three = [&](const char* name, Vec3 v) {
    for (float* f : {&v.x, &v.y, &v.z})
      if (std::fabs(*f) < 1e-5f) *f = 0;
    std::snprintf(text, sizeof text, "%s = { %.6g, %.6g, %.6g }, ", name, v.x, v.y, v.z);
    out += text;
  };
  auto number = [&](const char* name, float v) { std::snprintf(text, sizeof text, "%s = %.5g, ", name, v), out += text; };
  for (const LightEntry& l : list) {
    out += "    { ";
    if (!l.kind.empty()) out += "Kind = '" + l.kind + "', ";
    if (!l.bone.empty()) out += "Bone = '" + l.bone + "', ";
    three("Position", l.position);
    if (l.Beam()) three("Direction", l.direction), number("Cone", l.cone);
    three("Color", l.color);
    number("Radius", l.radius);
    number("Strength", l.strength);
    if (l.Beam()) number("Glow", l.glow);
    if (l.blink > 0) number("Blink", l.blink);
    out.resize(out.size() - 2);
    out += " },\n";
  }
  return out + "}\n";
}

Vec3 Facing(float turn, float tilt) {
  const float t = turn * kDegree, e = tilt * kDegree;
  return {-std::sin(t) * std::cos(e), std::sin(e), std::cos(t) * std::cos(e)};
}

void AimOf(Vec3 facing, float* turn, float* tilt) {
  facing = Normalize(facing);
  *tilt = std::asin(std::clamp(facing.y, -1.0f, 1.0f)) / kDegree;
  *turn = std::hypot(facing.x, facing.z) < 1e-4f ? 0 : std::atan2(-facing.x, facing.z) / kDegree;
}

LightEntry Twin(LightEntry light, const std::vector<render::ModelBone>& bones) {
  light.position.x = -light.position.x;
  light.direction.x = -light.direction.x;
  const std::string bone = Lower(light.bone);
  static const std::pair<const char*, const char*> sides[] = {{"left", "right"}, {"right", "left"}, {"_l", "_r"}, {"_r", "_l"}, {"l_", "r_"}, {"r_", "l_"}};
  for (const auto& [here, there] : sides)
    for (size_t at = bone.find(here); at != std::string::npos; at = bone.find(here, at + 1)) {
      std::string other = bone;
      other.replace(at, std::string(here).size(), there);
      for (const render::ModelBone& b : bones)
        if (Lower(b.name) == other) return light.bone = b.name, light;
    }
  return light;
}

std::vector<render::FrameBone> Posed(const render::Model& model, const BoneTurns& turns) {
  std::vector<render::FrameBone> out;
  if (turns.empty() || model.bones.empty()) return out;
  std::vector<std::pair<Vec3, Quat>> now(model.bones.size());
  for (size_t i = 0; i < model.bones.size(); ++i) {
    const render::ModelBone& b = model.bones[i];
    now[i] = {b.position, b.rotation};
    if (b.parent >= 0 && static_cast<size_t>(b.parent) < i) {
      const render::ModelBone& up = model.bones[static_cast<size_t>(b.parent)];
      const auto& [upPlace, upTurn] = now[static_cast<size_t>(b.parent)];
      const Quat back = Conjugate(up.rotation);
      now[i] = {upPlace + Rotate(upTurn, Rotate(back, b.position - up.position)), Mul(upTurn, Mul(back, b.rotation))};
    }
    if (const auto t = turns.find(Lower(b.name)); t != turns.end()) {
      const float yaw = -t->second.first * kDegree * 0.5f, pitch = -t->second.second * kDegree * 0.5f;
      now[i].second = Mul(now[i].second, Mul(Quat{0, std::sin(yaw), 0, std::cos(yaw)}, Quat{std::sin(pitch), 0, 0, std::cos(pitch)}));
    }
    render::FrameBone f;
    f.bone = static_cast<uint32_t>(i);
    const Vec3 p = now[i].first * model.scale;
    const Quat q = now[i].second;
    f.position[0] = p.x, f.position[1] = p.y, f.position[2] = p.z;
    f.orientation[0] = q.x, f.orientation[1] = q.y, f.orientation[2] = q.z, f.orientation[3] = q.w;
    out.push_back(f);
  }
  return out;
}

Hull::Hull(const render::UnitSurface& s, const render::Model& model, const std::vector<render::FrameBone>& pose) {
  std::vector<Vec3> points(s.points.size()), normals(s.points.size());
  for (size_t i = 0; i < s.points.size(); ++i) {
    points[i] = s.points[i] * model.scale, normals[i] = s.normals[i];
    const size_t bone = s.bones[i];
    if (bone >= pose.size() || bone >= model.bones.size()) continue;
    const render::FrameBone& f = pose[bone];
    const Quat back = Conjugate(model.bones[bone].rotation), turn{f.orientation[0], f.orientation[1], f.orientation[2], f.orientation[3]};
    points[i] = Vec3{f.position[0], f.position[1], f.position[2]} + Rotate(turn, Rotate(back, s.points[i] - model.bones[bone].position) * model.scale);
    normals[i] = Rotate(turn, Rotate(back, s.normals[i]));
  }
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const uint32_t a = s.corners[i], b = s.corners[i + 1], c = s.corners[i + 2];
    Triangle t{points[a], points[b] - points[a], points[c] - points[a], {}, s.bones[a]};
    t.normal = Cross(t.ab, t.ac);
    if (Length(t.normal) < 1e-12f) continue;
    t.normal = Normalize(t.normal);
    if (Dot(t.normal, normals[a] + normals[b] + normals[c]) < 0) t.normal = t.normal * -1.0f;
    if (triangles_.size() % 32 == 0) chunks_.push_back({{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}, triangles_.size(), 0});
    Chunk& k = chunks_.back();
    for (const Vec3& p : {points[a], points[b], points[c]}) {
      k.low = {std::min(k.low.x, p.x), std::min(k.low.y, p.y), std::min(k.low.z, p.z)};
      k.high = {std::max(k.high.x, p.x), std::max(k.high.y, p.y), std::max(k.high.z, p.z)};
    }
    triangles_.push_back(t);
    k.to = triangles_.size();
  }
}

bool Hull::Cast(Vec3 from, Vec3 along, float most, Hit* hit) const {
  bool any = false;
  auto over = [](float d) { return 1 / (std::fabs(d) < 1e-9f ? 1e-9f : d); };
  const Vec3 way{over(along.x), over(along.y), over(along.z)};
  for (const Chunk& k : chunks_) {
    const float x0 = (k.low.x - from.x) * way.x, x1 = (k.high.x - from.x) * way.x, y0 = (k.low.y - from.y) * way.y, y1 = (k.high.y - from.y) * way.y, z0 = (k.low.z - from.z) * way.z,
                z1 = (k.high.z - from.z) * way.z;
    const float in = std::max({std::min(x0, x1), std::min(y0, y1), std::min(z0, z1), 0.0f}), out = std::min({std::max(x0, x1), std::max(y0, y1), std::max(z0, z1), most});
    if (in > out + 1e-4f) continue;
    for (size_t i = k.from; i < k.to; ++i) {
      const Triangle& t = triangles_[i];
      const Vec3 p = Cross(along, t.ac);
      const float det = Dot(t.ab, p);
      if (std::fabs(det) < 1e-14f) continue;
      const Vec3 s = from - t.a;
      const float u = Dot(s, p) / det;
      if (u < 0 || u > 1) continue;
      const Vec3 q = Cross(s, t.ab);
      const float v = Dot(along, q) / det, away = Dot(t.ac, q) / det;
      if (v < 0 || u + v > 1 || away <= 0 || away >= most) continue;
      most = away;
      any = true;
      *hit = {away, t.normal, t.bone, Dot(t.normal, along) < 0};
    }
  }
  return any;
}

bool Hull::Inside(Vec3 at, float* nearest) const {
  int within = 0;
  *nearest = 1e9f;
  for (int x = -1; x <= 1; ++x)
    for (int y = -1; y <= 1; ++y)
      for (int z = -1; z <= 1; ++z) {
        const int axes = std::abs(x) + std::abs(y) + std::abs(z);
        if (axes != 1 && axes != 3) continue;
        Hit hit;
        // (a little off the axes: a ray along a wall meets it at its edge)
        if (!Cast(at, Normalize(Vec3{static_cast<float>(x) + 0.031f, static_cast<float>(y) + 0.017f, static_cast<float>(z) - 0.023f}), 1e9f, &hit)) continue;
        within += !hit.outside;
        *nearest = std::min(*nearest, hit.away);
      }
  return within >= 11;  // (of 14)
}

}  // namespace maptool
