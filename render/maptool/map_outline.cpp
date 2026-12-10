// [outline] unit_outline: the game's own model's outline drawn over the unit shown, as lines, from wherever the view is (the edges where its
// surface turns away from the eye), and how far our shape has gone from it seen from above, from the side and from the front. Both at rest.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "../world.h"
#include "map_commands.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

struct MapCommands::Outline {
  std::string unit;
  std::vector<Vec3> points;                        // the original's, joined where they are at one place; world units about the unit's place
  std::vector<std::array<uint32_t, 3>> triangles;
  struct Edge {
    uint32_t a = 0, b = 0;
    int32_t one = -1, other = -1;  // the triangles either side (-1: none)
  };
  std::vector<Edge> edges;
  float round = 1;  // its size
};

namespace {

std::string Number(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string YesNo(bool b) { return b ? "true" : "false"; }
std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool Plain(const std::string& s) {  // (a blueprint id: letters, digits, - and _)
  if (s.empty() || s.size() > 32) return false;
  for (const char c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
  return true;
}

render::Quat Turn(const render::World::Figure& f) { return {0, -std::sin(f.heading * 0.5f), 0, std::cos(f.heading * 0.5f)}; }

// How much of a shape lies outside another and the other way, seen along one axis: per cent of the first one's area there.
struct Drift {
  float outside = 0, missing = 0;
};
Drift Compare(const render::UnitSurface& was, float wasScale, const render::UnitSurface& now, float nowScale, int along) {
  const int ax = along == 0 ? 2 : 0, ay = along == 1 ? 2 : 1;  // (along x: z by y; along y: x by z; along z: x by y)
  auto flat = [&](const Vec3& p, float scale) {
    const float v[3] = {p.x * scale, p.y * scale, p.z * scale};
    return std::array<float, 2>{v[ax], v[ay]};
  };
  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const auto* s : {&was, &now})
    for (const Vec3& p : s->points) {
      const auto q = flat(p, s == &was ? wasScale : nowScale);
      for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], q[k]), high[k] = std::max(high[k], q[k]);
    }
  const float cell = std::max({high[0] - low[0], high[1] - low[1], 1e-6f}) / 400;
  const int w = static_cast<int>((high[0] - low[0]) / cell) + 3, h = static_cast<int>((high[1] - low[1]) / cell) + 3;
  std::vector<uint8_t> grid(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  auto lay = [&](const render::UnitSurface& s, float scale, uint8_t bit) {
    for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
      std::array<float, 2> p[3];
      for (size_t k = 0; k < 3; ++k) p[k] = flat(s.points[s.corners[i + k]], scale), p[k] = {(p[k][0] - low[0]) / cell + 1, (p[k][1] - low[1]) / cell + 1};
      const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
      if (std::fabs(area) < 1e-9f) continue;
      const int x0 = std::max(static_cast<int>(std::min({p[0][0], p[1][0], p[2][0]})), 0), x1 = std::min(static_cast<int>(std::max({p[0][0], p[1][0], p[2][0]})), w - 1);
      const int y0 = std::max(static_cast<int>(std::min({p[0][1], p[1][1], p[2][1]})), 0), y1 = std::min(static_cast<int>(std::max({p[0][1], p[1][1], p[2][1]})), h - 1);
      for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
          const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
          const float b = ((px - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (py - p[0][1])) / area, c = ((p[1][0] - p[0][0]) * (py - p[0][1]) - (px - p[0][0]) * (p[1][1] - p[0][1])) / area;
          if (b >= -0.01f && c >= -0.01f && b + c <= 1.01f) grid[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] |= bit;
        }
    }
  };
  lay(was, wasScale, 1), lay(now, nowScale, 2);
  size_t old = 0, out = 0, gone = 0;
  for (const uint8_t g : grid) old += g & 1, out += g == 2, gone += g == 1;
  if (!old) return {};
  return {static_cast<float>(out) * 100 / static_cast<float>(old), static_cast<float>(gone) * 100 / static_cast<float>(old)};
}

}  // namespace

bool MapCommands::DoOutline(const std::string& name, const JsonValue& v) {
  if (name != "unit_outline") return false;
  render::ModelCache& models = picture_->world()->models;
  const std::string unit = Lower(v["unit"].StringOr(unitShown_));
  if (unit.empty() || !Plain(unit) || !models.Unit(unit)->ok) return Failed("no unit is shown: unit_show first"), true;
  const render::Model* own = models.Unit(unit);
  const render::Model* old = models.Unit(unit, true);
  const std::shared_ptr<const render::UnitSurface> was = old->ok ? models.ReadSurface(old) : nullptr;
  if (!was || was->corners.size() < 3) return Failed("the game's own model of " + unit + " cannot be read"), true;
  const bool ours = vfs_->Exists("/preview/" + unit + "/" + unit + "_lod0.scm");
  const std::shared_ptr<const render::UnitSurface> now = ours ? models.ReadSurface(own) : nullptr;
  if (v["show"].kind == JsonValue::Bool) {
    if (v["show"].boolean && unit != unitShown_) return Failed(unit + " is not shown: unit_show first"), true;
    outline_.reset();
    picture_->world()->toolLines.clear();
    if (v["show"].boolean) {
      const auto o = std::make_shared<Outline>();
      o->unit = unit, o->round = Length(old->boundsMax - old->boundsMin) * old->scale;
      const float fine = std::max(o->round * 2e-5f, 1e-7f);
      std::map<std::array<int64_t, 3>, uint32_t> at;
      std::vector<uint32_t> to(was->points.size());
      for (size_t i = 0; i < was->points.size(); ++i) {
        const Vec3 p = was->points[i] * old->scale;
        const auto [where, fresh] = at.try_emplace({std::llround(p.x / fine), std::llround(p.y / fine), std::llround(p.z / fine)}, static_cast<uint32_t>(o->points.size()));
        if (fresh) o->points.push_back(p);
        to[i] = where->second;
      }
      std::map<std::pair<uint32_t, uint32_t>, size_t> edges;
      for (size_t i = 0; i + 2 < was->corners.size(); i += 3) {
        const std::array<uint32_t, 3> t = {to[was->corners[i]], to[was->corners[i + 1]], to[was->corners[i + 2]]};
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        for (size_t k = 0; k < 3; ++k) {
          const auto [e, fresh] = edges.try_emplace(std::minmax(t[k], t[(k + 1) % 3]), o->edges.size());
          if (fresh) o->edges.push_back({t[k], t[(k + 1) % 3], static_cast<int32_t>(o->triangles.size()), -1});
          else if (o->edges[e->second].other < 0) o->edges[e->second].other = static_cast<int32_t>(o->triangles.size());
        }
        o->triangles.push_back(t);
      }
      outline_ = o;
    }
  }
  const Vec3 a = (old->boundsMax - old->boundsMin) * old->scale, b = (own->boundsMax - own->boundsMin) * own->scale;
  std::string json = "{\"unit\":" + Quoted(unit) + ",\"shown\":" + YesNo(outline_ && outline_->unit == unit) + ",\"ours\":" + YesNo(now != nullptr) + ",\"original\":{\"wide\":" + Number(a.x) + ",\"high\":" + Number(a.y) + ",\"long\":" +
                     Number(a.z) + "}";
  if (now) {
    json += ",\"ours_size\":{\"wide\":" + Number(b.x) + ",\"high\":" + Number(b.y) + ",\"long\":" + Number(b.z) + "}";
    const char* views[3] = {"side", "above", "front"};
    for (int along = 0; along < 3; ++along) {
      const Drift d = Compare(*was, old->scale, *now, own->scale, along);
      json += std::string(",\"") + views[along] + "\":{\"outside\":" + Number(std::round(d.outside * 10) / 10) + ",\"missing\":" + Number(std::round(d.missing * 10) / 10) + "}";
    }
  }
  return Done(json + "}"), true;
}

// The lines for a picture taken from there (none: the outline is off, or its unit is no longer shown).
void MapCommands::LayOutline(const render::Camera& from) {
  render::World& world = *picture_->world();
  world.toolLines.clear();
  LayExhausts();  // [thrusters]
  LayFlames();  // [flames]
  LayOriginal(from);
  LayTrace(from);  // [lines]
  // (lines are drawn nearer the eye so that they show over the unit: never more than half way to it)
  float nearest = 1e9f;
  for (const render::World::Line& l : world.toolLines) nearest = std::min({nearest, Length(l.a - from.Eye()), Length(l.b - from.Eye())});
  world.toolPull = std::min(world.toolPull, nearest * 0.45f);
}

void MapCommands::LayOriginal(const render::Camera& from) {
  render::World& world = *picture_->world();
  if (!outline_) return;
  const auto f = std::find_if(world.figures.begin(), world.figures.end(), [&](const render::World::Figure& g) { return !g.original && g.unit == outline_->unit; });
  if (f == world.figures.end() || unitShown_ != outline_->unit) {
    outline_.reset();
    return;
  }
  const Outline& o = *outline_;
  const render::Quat turn = Turn(*f);
  const Vec3 eye = Rotate(turn, from.Eye() - f->position);
  std::vector<uint8_t> faces(o.triangles.size());
  for (size_t i = 0; i < o.triangles.size(); ++i) {
    const Vec3 &a = o.points[o.triangles[i][0]], &b = o.points[o.triangles[i][1]], &c = o.points[o.triangles[i][2]];
    faces[i] = Dot(Cross(b - a, c - a), eye - a) > 0;
  }
  world.toolPull = o.round * 1.2f + 1;
  for (const Outline::Edge& e : o.edges) {
    if (e.other >= 0 && faces[static_cast<size_t>(e.one)] == faces[static_cast<size_t>(e.other)]) continue;
    world.toolLines.push_back({f->position + Rotate(Conjugate(turn), o.points[e.a]), f->position + Rotate(Conjugate(turn), o.points[e.b]), 0xffffc830u, 2.0f});
  }
}

}  // namespace maptool
