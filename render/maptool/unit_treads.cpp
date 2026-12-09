// [treads] A unit's own treads and wheels, found on its mesh; new ones in their place (part_treads.h has their shapes).
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>

#include "unit_parts.h"

namespace maptool {

using render::Quat;
using render::Vec3;

namespace {

constexpr float kPi = 3.14159265f;
using Flat2 = std::array<float, 2>;

std::vector<Flat2> Round(std::vector<Flat2> p) {  // the outline round them all, anticlockwise
  std::sort(p.begin(), p.end());
  p.erase(std::unique(p.begin(), p.end()), p.end());
  if (p.size() < 3) return p;
  std::vector<Flat2> hull;
  for (int pass = 0; pass < 2; ++pass) {
    const size_t begin = hull.size();
    for (size_t i = 0; i < p.size(); ++i) {
      const Flat2 c = p[pass ? p.size() - 1 - i : i];
      while (hull.size() >= begin + 2) {
        const Flat2 a = hull[hull.size() - 2], b = hull.back();
        if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0) break;
        hull.pop_back();
      }
      hull.push_back(c);
    }
    hull.pop_back();
  }
  return hull;
}
bool Inside(const std::vector<Flat2>& hull, Flat2 p, float over) {
  for (size_t i = 0; i < hull.size(); ++i) {
    const Flat2 a = hull[i], b = hull[(i + 1) % hull.size()];
    const float far = std::hypot(b[0] - a[0], b[1] - a[1]);
    if (far > 1e-9f && ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) / far < -over) return false;
  }
  return hull.size() > 2;
}

struct Box {
  Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
  void Add(Vec3 p) { low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)}, high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)}; }
  void Add(const Box& b) { Add(b.low), Add(b.high); }
};

// A box of eight corners (its four below, then its four above, going round) with its upper edges cut.
void Slab(const std::array<Vec3, 4>& below, const std::array<Vec3, 4>& above, int bone, int role, RawPart* raw) {
  Vec3 middle;
  for (size_t i = 0; i < 4; ++i) middle += (below[i] + above[i]) * 0.125f;
  auto face = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
    const Vec3 out = (a + b + c + d) * 0.25f - middle;
    const bool flip = Dot(Cross(b - a, c - a), out) < 0;
    const uint32_t i = raw->Add(a, bone), j = raw->Add(b, bone), k = raw->Add(c, bone), l = raw->Add(d, bone);
    raw->Face(i, j, k, role, flip), raw->Face(i, k, l, role, flip);
  };
  face(below[0], below[1], below[2], below[3]), face(above[0], above[1], above[2], above[3]);
  for (size_t i = 0; i < 4; ++i) face(below[i], below[(i + 1) % 4], above[(i + 1) % 4], above[i]);
}

struct TreadTones {
  int own = 0, link = 0, guard = 0, skirt = 0, dark = 0, cover = 0;
};
WheelTones TonesOf(const Kit& kit, const KitPiece& piece, const WheelShape& s, const std::vector<int>& roles, std::vector<KitRole>* palette, std::string* why) {
  const int dark = roles[static_cast<size_t>(DarkOf(kit))];
  int glow = dark;
  for (size_t i = 0; i < kit.roles.size(); ++i)
    if (kit.roles[i].glow > 0) glow = roles[i];
  auto toned = [&](const std::string& tone, int none) { return tone.empty() ? none : ToneOf(kit, tone, piece.role, roles, palette, why); };
  const int own = roles[static_cast<size_t>(piece.role)];
  WheelTones t{own, toned(s.tireTone, dark), toned(s.rimTone, own), toned(s.hubTone, own), toned(s.capTone, own), toned(s.ringTone, glow), dark, toned(s.lugTone, own)};
  if (std::min({t.tire, t.rim, t.hub, t.cap, t.ring, t.lug}) < 0) t.own = -1;
  return t;
}

}  // namespace

const std::vector<OldTread>& PartMaker::OldTreads() const {
  if (oldTreads_) return *oldTreads_;
  auto all = std::make_shared<std::vector<OldTread>>();
  oldTreads_ = all;
  const render::UnitSurface& s = *surface_;
  if (!treadsRun) return *all;
  struct Group {
    int strip;
    Box box;
    std::vector<uint32_t> faces;
  };
  std::map<std::pair<int, int>, Group> bodies;  // (what hangs together, on each strip)
  for (uint32_t t = 0; t * 3 + 2 < s.corners.size(); ++t) {
    const uint32_t* c = &s.corners[t * 3];
    float v = 0, least = 1;
    for (int k = 0; k < 3; ++k) v += s.places[c[k]][1] / 3, least = std::min(least, s.places[c[k]][1]);
    if (least < 0.895f || v < 0.9f) continue;
    Group& g = bodies[{Bodies().Of(t), v > 0.95f}];
    g.strip = v > 0.95f;
    g.faces.push_back(t);
    for (int k = 0; k < 3; ++k) g.box.Add(s.points[c[k]]);
  }
  std::vector<Group> groups;
  for (auto& [key, g] : bodies) groups.push_back(std::move(g));
  const float unit = extent_ / scale_, hair = unit * 0.004f;
  // a tire whose texture runs: as far from its middle on all sides (six at least)
  auto round = [&](const Group& g) {
    const Vec3 size = g.box.high - g.box.low, middle = (g.box.low + g.box.high) * 0.5f;
    if (std::fabs(size.y - size.z) > std::max(size.y, size.z) * 0.17f) return false;
    std::vector<Flat2> side;
    for (uint32_t f : g.faces)
      for (int k = 0; k < 3; ++k) side.push_back({s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]].z - middle.z, s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]].y - middle.y});
    const std::vector<Flat2> outline = Round(side);
    float least = 1e9f, most = 0;
    for (size_t i = 0; i < outline.size(); ++i) {
      const Flat2 a = outline[i], b = outline[(i + 1) % outline.size()];
      most = std::max(most, std::hypot(a[0], a[1]));
      if (std::hypot(b[0] - a[0], b[1] - a[1]) > size.y * 0.1f) least = std::min(least, std::hypot((a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f));
    }
    return outline.size() > 5 && least < 1e8f && least > most * 0.82f;
  };
  for (bool joined = true; joined;) {  // (those that lie over one another are one belt)
    joined = false;
    for (size_t i = 0; i < groups.size() && !joined; ++i)
      for (size_t j = i + 1; j < groups.size() && !joined; ++j) {
        const Box &a = groups[i].box, &b = groups[j].box;
        if (std::min(a.high.x, b.high.x) - std::max(a.low.x, b.low.x) < -hair || std::min(a.high.z, b.high.z) - std::max(a.low.z, b.low.z) < -hair || std::min(a.high.y, b.high.y) - std::max(a.low.y, b.low.y) < -hair) continue;
        if ((a.low.x + a.high.x > 0) != (b.low.x + b.high.x > 0)) continue;
        if (std::fabs(a.low.z + a.high.z - b.low.z - b.high.z) > (a.high.z - a.low.z) * 0.4f && round(groups[i]) && round(groups[j])) continue;  // (two tires side by side)
        groups[i].box.Add(b), groups[i].faces.insert(groups[i].faces.end(), groups[j].faces.begin(), groups[j].faces.end());
        groups.erase(groups.begin() + static_cast<ptrdiff_t>(j)), joined = true;
      }
  }
  for (Group& g : groups) {
    const Vec3 size = g.box.high - g.box.low;
    if (size.z < unit * 0.06f || size.y < unit * 0.015f || size.x < unit * 0.008f) continue;
    OldTread t;
    t.low = g.box.low, t.high = g.box.high;
    std::vector<Flat2> side;
    std::map<int, size_t> bones;
    for (uint32_t f : g.faces)
      for (int k = 0; k < 3; ++k) {
        const uint32_t c = s.corners[f * 3 + static_cast<uint32_t>(k)];
        side.push_back({s.points[c].z, s.points[c].y}), ++bones[s.bones[c]];
      }
    t.outline = Round(side);
    const Flat2 middle = {(t.low.z + t.high.z) * 0.5f, (t.low.y + t.high.y) * 0.5f};
    {
      if (round(g)) {
        OldWheel w;
        w.radius = std::max(size.y, size.z) * 0.5f, w.width = size.x;
        const int on = std::max_element(bones.begin(), bones.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
        w.place = {on, {(t.low.x + t.high.x) * 0.5f, middle[1], middle[0]}, {t.low.x + t.high.x > 0 ? 1.0f : -1.0f, 0, 0}, true};
        for (uint32_t f = 0; f * 3 + 2 < s.corners.size(); ++f) {
          bool in = true;
          for (int k = 0; k < 3 && in; ++k) {
            const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]] - w.place.at;
            in = std::fabs(p.x) < size.x * 0.66f && std::hypot(p.y, p.z) < w.radius * 1.22f;
          }
          if (in) w.faces.push_back(f);
        }
        runningWheels_.push_back(std::move(w));
        continue;
      }
    }
    float all_ = 0, beside_ = 0;  // (a belt lies across; panels that only use that part of the texture do not)
    for (uint32_t f : g.faces) {
      const Vec3 a = s.points[s.corners[f * 3]], d = Cross(s.points[s.corners[f * 3 + 1]] - a, s.points[s.corners[f * 3 + 2]] - a);
      all_ += Length(d), beside_ += std::fabs(d.x);
    }
    if (beside_ > all_ * 0.5f) continue;
    const int bone = std::max_element(bones.begin(), bones.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    const bool right = t.low.x + t.high.x > 0;
    t.place = {bone, {(t.low.x + t.high.x) * 0.5f, t.low.y, (t.low.z + t.high.z) * 0.5f}, {right ? 1.0f : -1.0f, 0, 0}, true};
    // with it goes all that lies inside its loop
    std::vector<bool> own(s.corners.size() / 3);
    for (uint32_t f : g.faces) own[f] = true;
    const float over = size.y * 0.03f, beside = size.x * 0.12f;
    std::map<int, bool> bodies;  // (those it is part of; the others: whole or not at all, and no armour beside it)
    for (uint32_t f : g.faces) bodies[Bodies().Of(f)] = true;
    std::map<int, Box> others;
    for (uint32_t f = 0; f < own.size(); ++f)
      if (const int b = Bodies().Of(f); !bodies.contains(b)) {
        Box& box = others[b];
        for (int k = 0; k < 3; ++k) {
          const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]];
          box.Add(p);
          if (p.x < t.low.x - beside || p.x > t.high.x + beside || !Inside(t.outline, {p.z, p.y}, over * 1.5f)) box.Add(Vec3{1e8f, 0, 0});
        }
      }
    std::map<int, bool> gone;
    for (const auto& [b, box] : others) {
      const Vec3 wide = box.high - box.low, middle = (box.low + box.high) * 0.5f;
      bool armor = wide.x < size.x * 0.4f && (right ? box.high.x - t.high.x : t.low.x - box.low.x) > -size.x * 0.06f && wide.z > size.y * 0.3f && wide.y > size.y * 0.2f && (wide.x > hair * 0.25f || wide.z < size.z * 0.6f);
      if (armor && box.high.x < 1e7f && std::fabs(wide.y - wide.z) < wide.z * 0.08f) {  // (round: a wheel)
        float far = 0;
        for (uint32_t f : Bodies().All()[static_cast<size_t>(b)].triangles)
          for (int k = 0; k < 3; ++k) far = std::max(far, std::hypot(s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]].y - middle.y, s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]].z - middle.z));
        armor = far > wide.z * 0.54f;
      }
      gone[b] = box.high.x < 1e7f && !armor;
    }
    for (uint32_t f = 0; f < own.size(); ++f) {
      if (const auto b = gone.find(Bodies().Of(f)); b != gone.end()) {
        if (b->second) t.faces.push_back(f);
        continue;
      }
      bool in = true;
      for (int k = 0; k < 3 && in && !own[f]; ++k) {
        const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]];
        in = p.x > t.low.x - beside && p.x < t.high.x + beside && Inside(t.outline, {p.z, p.y}, over);
      }
      if (in) t.faces.push_back(f);
    }
    all->push_back(std::move(t));
  }
  std::sort(all->begin(), all->end(), [unit](const OldTread& a, const OldTread& b) { return std::fabs(a.place.at.z - b.place.at.z) > unit * 0.03f ? a.place.at.z > b.place.at.z : a.place.at.x > b.place.at.x; });
  return *all;
}

const std::vector<OldWheel>& PartMaker::OldWheels() const {
  if (oldWheels_) return *oldWheels_;
  OldTreads();
  auto all = std::make_shared<std::vector<OldWheel>>(runningWheels_);
  oldWheels_ = all;
  const render::UnitSurface& s = *surface_;
  std::vector<bool> taken(s.corners.size() / 3);
  for (const OldTread& t : OldTreads())
    for (uint32_t f : t.faces) taken[f] = true;
  for (const OldWheel& w : runningWheels_)
    for (uint32_t f : w.faces) taken[f] = true;
  const float unit = extent_ / scale_, ground = model_->boundsMin.y;
  auto look = [&](const std::vector<uint32_t>& faces, int bone, bool named) {
    Box box;
    for (uint32_t f : faces)
      for (int k = 0; k < 3; ++k) box.Add(s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]]);
    const Vec3 size = box.high - box.low, middle = (box.low + box.high) * 0.5f;
    const float radius = std::max(size.y, size.z) * 0.5f;
    if (radius < unit * 0.012f || std::fabs(size.y - size.z) > radius * (named ? 0.3f : 0.1f) || size.x > radius * 3.2f || size.x < radius * 0.12f || box.low.y - ground > radius * (named ? 1.2f : 0.35f) || (std::fabs(middle.x) < size.x * 0.3f && std::fabs(middle.x) > size.x * 0.03f)) return false;
    // round: something at the rim on all sides, nothing in the box's corners
    int rim = 0;
    for (uint32_t f : faces)
      for (int k = 0; k < 3; ++k) {
        const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]] - middle;
        const float far = std::hypot(p.y, p.z);
        if (far > radius * 1.17f) return false;
        if (far > radius * 0.84f) rim |= 1 << std::clamp(static_cast<int>((std::atan2(p.y, p.z) / kPi + 1) * 4), 0, 7);
      }
    if (rim != 255) return false;
    OldWheel w;
    w.radius = radius, w.width = size.x, w.faces = faces;
    w.place = {bone, middle, {middle.x > 0 ? 1.0f : -1.0f, 0, 0}, true};
    for (OldWheel& o : *all)  // (the same one again, or a small one on it)
      if (Length(o.place.at - middle) < radius * 0.5f || (radius < o.radius * 0.7f && std::hypot(o.place.at.y - middle.y, o.place.at.z - middle.z) < o.radius * 1.05f && std::fabs(o.place.at.x - middle.x) < o.width * 0.5f + size.x)) return o.faces.insert(o.faces.end(), faces.begin(), faces.end()), true;
    for (OldTread& t : *oldTreads_)  // (a tread's own, that stands out at its side)
      if (std::fabs(middle.x - t.place.at.x) < (t.high.x - t.low.x) * 0.5f + size.x && Inside(t.outline, {middle.z, middle.y}, 0) && radius < t.high.y - t.low.y) return t.faces.insert(t.faces.end(), faces.begin(), faces.end()), true;
    for (uint32_t f = 0; f < taken.size(); ++f) {  // (its hub and bolts with it)
      bool in = !taken[f];
      for (int k = 0; k < 3 && in; ++k) {
        const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]] - middle;
        in = std::fabs(p.x) < size.x * 0.62f && std::hypot(p.y, p.z) < radius * 1.02f;
      }
      if (in && !std::binary_search(faces.begin(), faces.end(), f)) w.faces.push_back(f);
    }
    if (std::fabs(middle.x) < size.x * 0.3f) {  // (one in the unit's middle: two halves, each with its own face)
      w.width *= 0.5f, w.place.at.x = middle.x + w.width * 0.5f, w.place.normal = {1, 0, 0};
      all->push_back(w);
      w.place.at.x = middle.x - w.width * 0.5f, w.place.normal = {-1, 0, 0};
    }
    all->push_back(std::move(w));
    return true;
  };
  std::map<int, std::vector<uint32_t>> byBone;
  for (uint32_t f = 0; f < taken.size(); ++f)
    if (!taken[f]) byBone[s.bones[s.corners[f * 3]]].push_back(f);
  for (const auto& [bone, faces] : byBone) {
    std::string name = static_cast<size_t>(bone) < model_->bones.size() ? model_->bones[static_cast<size_t>(bone)].name : "";
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name.find("wheel") == std::string::npos && name.find("tire") == std::string::npos && !name.starts_with("w_")) continue;
    look(faces, bone, true);
  }
  for (const UnitBody& b : Bodies().All())
    if (!b.triangles.empty() && b.triangles.size() >= 12 && !taken[b.triangles[0]]) {
      std::vector<uint32_t> faces = b.triangles;
      std::sort(faces.begin(), faces.end());
      look(faces, b.bone, false);
    }
  // what is on a wheel goes with it: whole bodies by its rim and its face, and small wheels
  for (size_t i = 0; i < all->size(); ++i)
    for (size_t j = 0; j < all->size(); ++j) {
      OldWheel &w = (*all)[i], &o = (*all)[j];
      if (w.radius >= o.radius * 0.7f || std::hypot(o.place.at.y - w.place.at.y, o.place.at.z - w.place.at.z) > o.radius * 1.05f || std::fabs(o.place.at.x - w.place.at.x) > o.width * 0.5f + w.width) continue;
      o.faces.insert(o.faces.end(), w.faces.begin(), w.faces.end());
      all->erase(all->begin() + static_cast<ptrdiff_t>(i)), --i;
      break;
    }
  for (OldWheel& w : *all) {
    float outer = w.width * 0.5f;
    for (const UnitBody& b : Bodies().All()) {
      float far = -1e9f;
      const bool in = std::all_of(b.triangles.begin(), b.triangles.end(), [&](uint32_t f) {
        for (int k = 0; k < 3; ++k) {
          const Vec3 p = s.points[s.corners[f * 3 + static_cast<uint32_t>(k)]] - w.place.at;
          const float out = p.x * w.place.normal.x;
          if (out < w.width * -0.8f || out > w.width * 1.35f || std::hypot(p.y, p.z) > w.radius * 1.2f) return false;
          far = std::max(far, out);
        }
        return true;
      });
      if (in && !b.triangles.empty()) w.faces.insert(w.faces.end(), b.triangles.begin(), b.triangles.end()), outer = std::max(outer, far);
    }
    if (outer > w.width * 0.8f) {  // (its cap stands out far: as wide with it)
      const float more = outer - w.width * 0.5f;
      w.place.at.x += w.place.normal.x * more * 0.5f, w.width += more;
    }
  }
  std::sort(all->begin(), all->end(), [unit](const OldWheel& a, const OldWheel& b) { return std::fabs(a.place.at.z - b.place.at.z) > unit * 0.03f ? a.place.at.z > b.place.at.z : a.place.at.x > b.place.at.x; });
  return *all;
}

// One tread at a place of its own: its ground middle, `out` to its outer side, `ahead`, `up`.
static bool LayTread(const Kit& kit, const KitPiece& piece, const TreadShape& s, Vec3 at, Vec3 out, Vec3 ahead, Vec3 up, int bone, int side, float detail, int level, float scale, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why,
                     const std::function<float(Vec3 at, float radius, float skirt)>& seen = {}) {
  const int own = piece.role;
  auto toned = [&](const std::string& tone) { return ToneOf(kit, tone, own, roles, palette, why); };
  const TreadTones tones{toned(""), toned(s.linkTone), toned(s.guardTone), toned(s.skirtTone), roles[static_cast<size_t>(DarkOf(kit))], toned(s.coverTone)};
  if (std::min({tones.link, tones.guard, tones.skirt, tones.cover}) < 0) return false;
  const TreadLoop loop = LoopOf(s, detail, level);
  const float h = s.height, l = s.length, half = s.width * 0.5f, t = loop.thick;
  const size_t n = loop.points.size();
  if (n < 4) return *why = "that is no loop: more length or height", false;
  auto place = [&](float x, float z, float y) { return at + out * x + ahead * z + up * y; };
  auto next = [&]() { ++raw->now, made->like.push_back(static_cast<uint32_t>(made->like.size())); };
  // the belt: the ways of its corners, its outer side in columns, its inner side, its edges
  std::vector<Flat2> way(n), inner(n);
  for (size_t i = 0; i < n; ++i) {
    const Flat2 a = loop.points[(i + n - 1) % n], b = loop.points[i], c = loop.points[(i + 1) % n];
    const float f = std::max(std::hypot(b[0] - a[0], b[1] - a[1]), 1e-9f), g = std::max(std::hypot(c[0] - b[0], c[1] - b[1]), 1e-9f);
    Flat2 w = {(b[0] - a[0]) / f + (c[0] - b[0]) / g, (b[1] - a[1]) / f + (c[1] - b[1]) / g};
    const float q = std::max(std::hypot(w[0], w[1]), 1e-9f);
    way[i] = {w[0] / q, w[1] / q}, inner[i] = {b[0] - way[i][1] * t, b[1] + way[i][0] * t};
  }
  const float count = std::round(loop.length / LinkLength(s));
  const int columns = static_cast<int>(s.columns);
  const float run = s.runs == "reverse" ? -1.0f : 1.0f;
  auto belt = [&](size_t i, float x, float across, float far, bool odd) {
    const uint32_t k = raw->Add(place(x, loop.points[i][0], loop.points[i][1]), bone);
    raw->belt.resize(raw->at.size()), raw->normal.resize(raw->at.size());
    raw->belt[k] = {side, far / loop.length * count * run, across, (ahead * way[i][0] + up * way[i][1]) * run, out * (odd ? -1.0f : 1.0f)};
    raw->normal[k] = ahead * way[i][1] - up * way[i][0];
    return k;
  };
  float far = 0;
  for (size_t i = 0; i < n; ++i) {
    const size_t j = (i + 1) % n;
    const float step = std::hypot(loop.points[j][0] - loop.points[i][0], loop.points[j][1] - loop.points[i][1]);
    const Vec3 outward = ahead * (way[i][1] + way[j][1]) - up * (way[i][0] + way[j][0]);
    for (int c = 0; c < columns; ++c) {
      const float x0 = -half + s.width * static_cast<float>(c) / static_cast<float>(columns), x1 = -half + s.width * static_cast<float>(c + 1) / static_cast<float>(columns);
      // (every second column the other way round, so that a belt of two is the same on both sides of its middle)
      const bool odd = c % 2;
      const float ahead1 = odd ? s.stagger * loop.length / count : 0;
      const uint32_t a = belt(i, x0, odd, far + ahead1, odd), b = belt(i, x1, !odd, far + ahead1, odd), d = belt(j, x1, !odd, far + step + ahead1, odd), e = belt(j, x0, odd, far + step + ahead1, odd);
      const bool flip = Dot(Cross(raw->at[b] - raw->at[a], raw->at[d] - raw->at[a]), outward) < 0;
      raw->Face(a, b, d, tones.link, flip), raw->Face(a, d, e, tones.link, flip);
    }
    auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 to, int role) {
      const bool flip = Dot(Cross(b - a, c - a), to) < 0;
      const uint32_t p = raw->Add(a, bone), q = raw->Add(b, bone), r = raw->Add(c, bone), u = raw->Add(d, bone);
      raw->Face(p, q, r, role, flip), raw->Face(p, r, u, role, flip);
    };
    quad(place(-half, inner[i][0], inner[i][1]), place(half, inner[i][0], inner[i][1]), place(half, inner[j][0], inner[j][1]), place(-half, inner[j][0], inner[j][1]), outward * -1.0f, tones.dark);
    for (float x : {-half, half}) quad(place(x, loop.points[i][0], loop.points[i][1]), place(x, loop.points[j][0], loop.points[j][1]), place(x, inner[j][0], inner[j][1]), place(x, inner[i][0], inner[i][1]), out * x, tones.link);
    far += step;
  }
  next();
  // a wall behind its wheels: the unit may have none there
  const float wheelWide = s.width * s.wheels, wall = -half * 0.96f;
  for (size_t i = 1; i + 1 < n; ++i)
    for (float to : {1.0f, -1.0f}) {
      auto in = [&](size_t k) { return place(wall, loop.points[k][0] - way[k][1] * t * 0.9f, loop.points[k][1] + way[k][0] * t * 0.9f); };
      const uint32_t a = raw->Add(in(0), bone), b = raw->Add(in(i), bone), c = raw->Add(in(i + 1), bone);
      raw->Face(a, b, c, s.cover > 0 && to < 0 ? tones.cover : tones.dark, Dot(Cross(raw->at[b] - raw->at[a], raw->at[c] - raw->at[a]), out * to) < 0);
    }
  next();
  if (s.cover > 0) {  // the panel beside its wheels
    const float x1 = half * s.cover, x0 = x1 - half * 0.18f, cut = h * 0.035f;
    auto ring = [&](float x, float in) {
      std::vector<Vec3> p;
      for (size_t k = 0; k < n; ++k) p.push_back(place(x, loop.points[k][0] - way[k][1] * (t + in), loop.points[k][1] + way[k][0] * (t + in)));
      return p;
    };
    // (no farther in than the loop's corners are round)
    const float in = std::min(s.coverIn * h, std::max(std::min({s.front, s.rear, s.roads > 0 ? s.roadSize : 1.0f}) * h * 0.5f - t - cut * 2, 0.0f));
    const std::vector<Vec3> low = ring(x0, in), edge = ring(x1 - cut * 0.6f, in), top = ring(x1, in + cut);
    const Vec3 middle = place(x0, 0, h * 0.5f);
    for (size_t k = 0; k < n; ++k) {
      const size_t j = (k + 1) % n;
      for (const auto& [p, q] : {std::pair{&low, &edge}, std::pair{&edge, &top}}) {
        const Vec3 a = (*p)[k], b = (*p)[j], c = (*q)[j], d = (*q)[k];
        const bool flip = Dot(Cross(b - a, c - a), (a + b + c + d) * 0.25f - middle) < 0;
        const uint32_t i0 = raw->Add(a, bone), i1 = raw->Add(b, bone), i2 = raw->Add(c, bone), i3 = raw->Add(d, bone);
        raw->Face(i0, i1, i2, tones.cover, flip), raw->Face(i0, i2, i3, tones.cover, flip);
      }
      if (k && k + 1 < n) {
        const uint32_t i0 = raw->Add(top[0], bone), i1 = raw->Add(top[k], bone), i2 = raw->Add(top[k + 1], bone);
        raw->Face(i0, i1, i2, tones.cover, Dot(Cross(top[k] - top[0], top[k + 1] - top[0]), out) < 0);
      }
    }
    if (level == 0 && loop.wheels.size() > 1) {  // a raised bar between the wheels at its ends with ribs on it, bolts along its foot
      const TreadWheel &a = loop.wheels[1], &b = loop.wheels[0];
      const float zs = b.z - a.z, ys = b.y - a.y, far = std::max(std::hypot(zs, ys), 1e-6f), room = far - a.radius - b.radius;
      const Flat2 u = {zs / far, ys / far}, v = {-u[1], u[0]};
      // along, across from the bar's line; how far out; chamfered
      auto block = [&](float s0, float s1, float o0, float o1, float out0, float out1, int tone) {
        const float c = std::min({s1 - s0, o1 - o0, out1 - out0}) * 0.35f;
        auto at = [&](float q, float o, float x) { return place(x, a.z + u[0] * q + v[0] * o, a.y + u[1] * q + v[1] * o); };
        const std::array<std::array<float, 2>, 4> foot = {{{s0, o0}, {s1, o0}, {s1, o1}, {s0, o1}}}, lid = {{{s0 + c, o0 + c}, {s1 - c, o0 + c}, {s1 - c, o1 - c}, {s0 + c, o1 - c}}};
        const Vec3 inside = at((s0 + s1) * 0.5f, (o0 + o1) * 0.5f, out0);
        auto quad = [&](Vec3 p, Vec3 q, Vec3 r, Vec3 w) {
          const bool flip = Dot(Cross(q - p, r - p), (p + q + r + w) * 0.25f - inside) < 0;
          const uint32_t i0 = raw->Add(p, bone), i1 = raw->Add(q, bone), i2 = raw->Add(r, bone), i3 = raw->Add(w, bone);
          raw->Face(i0, i1, i2, tone, flip), raw->Face(i0, i2, i3, tone, flip);
        };
        for (size_t k = 0; k < 4; ++k) {
          const auto p = foot[k], q = foot[(k + 1) % 4], r = lid[k], w = lid[(k + 1) % 4];
          quad(at(p[0], p[1], out0), at(q[0], q[1], out0), at(q[0], q[1], out1 - c), at(p[0], p[1], out1 - c));
          quad(at(p[0], p[1], out1 - c), at(q[0], q[1], out1 - c), at(w[0], w[1], out1), at(r[0], r[1], out1));
        }
        quad(at(lid[0][0], lid[0][1], out1), at(lid[1][0], lid[1][1], out1), at(lid[2][0], lid[2][1], out1), at(lid[3][0], lid[3][1], out1));
      };
      if (room > h * 0.25f) {
        const float s0 = a.radius + room * 0.1f, s1 = far - b.radius - room * 0.1f, high = h * 0.11f, up = h * 0.035f;
        block(s0, s1, -high, high * 0.8f, x1 - up * 0.2f, x1 + up, tones.guard), next();
        const int ribs = std::clamp(static_cast<int>(room / (h * 0.16f)), 2, 12);
        for (int i = 0; i < ribs; ++i) {
          const float q = s0 + (s1 - s0) * (static_cast<float>(i) + 0.75f) / (static_cast<float>(ribs) + 0.5f);
          block(q - h * 0.025f, q + h * 0.025f, -high * 0.6f, high * 0.4f, x1 + up * 0.9f, x1 + up * 1.7f, tones.skirt), next();
        }
        const int bolts = std::clamp(static_cast<int>(room / (h * 0.11f)), 3, 16);
        for (int i = 0; i < bolts; ++i) {
          const float q = s0 + (s1 - s0) * (static_cast<float>(i) + 0.5f) / static_cast<float>(bolts);
          block(q - h * 0.014f, q + h * 0.014f, -high * 1.75f, -high * 1.75f + h * 0.028f, x1 - up * 0.2f, x1 + up * 0.5f, tones.skirt), next();
        }
      }
    }
    next();
  }
  for (const TreadWheel& w : loop.wheels) {
    const std::string& name = w.kind == "drive" ? s.drive : w.kind == "idler" ? s.idler : w.kind == "road" ? s.road : s.roller;
    if (name.empty() || (level > 1 && w.kind == "roller")) continue;
    const KitPiece* wheel = kit.Piece(name);
    if (!wheel || wheel->kind != "wheel") return *why = "the kit " + kit.name + " has no wheel \"" + name + "\"", false;
    const WheelTones wt = TonesOf(kit, *wheel, wheel->wheel, roles, palette, why);
    if (wt.own < 0) return false;
    WheelSeat seat;
    // (no wider than it is tall by half: a disc at the belt's outer side, no roller across it)
    const float wide1 = std::min(wheelWide, w.radius * 1.1f), outer = (half - wheelWide * 0.5f) * (s.wheels < 1 ? 0.35f : 0) + wheelWide * 0.5f;
    seat.at = place(outer - wide1 * 0.5f, w.z, w.y), seat.out = out, seat.ahead = ahead, seat.radius = w.radius, seat.width = wide1;
    seat.bone = MadePart::kWheel + static_cast<int>(made->wheels.size());
    made->wheels.push_back({bone, seat.at * (1 / scale), w.radius / scale, run});
    seat.back = false;  // (the wall is behind it)
    const float skirt = s.skirtHigh > 0 ? h * (1 - s.skirtHigh) : h * 9, share = seen ? seen(seat.at + out * (wide1 * 0.5f), w.radius, skirt - w.y) : 1;
    AddWheel(wheel->wheel, wt, seat, detail * std::clamp(w.radius / h * 2.6f, 0.35f, 1.0f), std::max(level, share <= 0 ? 2 : share < 0.2f ? 1 : 0), raw);
    next();
  }
  TreadShape tight = s;
  tight.sag = 0;
  const TreadLoop over = LoopOf(tight, detail, level);
  const size_t m = over.points.size();
  const float gap = h * 0.035f + t * 0.2f, plate = s.guard * h, wide = half + s.guardOut * s.width;
  if (s.guard > 0) {  // round its ends as far as asked: 0 straight up, + ahead
    struct Rib {
      Flat2 p, n;
      float angle;
    };
    std::vector<Rib> ribs;
    for (size_t i = 0; i < m; ++i) {
      const Flat2 a = over.points[i], b = over.points[(i + 1) % m];
      const float f = std::max(std::hypot(b[0] - a[0], b[1] - a[1]), 1e-9f);
      const Flat2 nn = {(b[1] - a[1]) / f, -(b[0] - a[0]) / f};
      const float angle = std::atan2(nn[0], nn[1]) * 180 / kPi;
      if (angle > s.guardFront || angle < -s.guardRear) continue;
      ribs.push_back({a, nn, angle}), ribs.push_back({b, nn, angle});
    }
    std::stable_sort(ribs.begin(), ribs.end(), [](const Rib& a, const Rib& b) { return a.angle > b.angle + 0.01f; });
    std::vector<Rib> path;  // (a corner of two pieces: one rib between them)
    for (const Rib& r : ribs) {
      if (!path.empty() && std::hypot(path.back().p[0] - r.p[0], path.back().p[1] - r.p[1]) < h * 0.004f) {
        const Flat2 q = {path.back().n[0] + r.n[0], path.back().n[1] + r.n[1]};
        const float f = std::max(std::hypot(q[0], q[1]), 1e-9f);
        path.back().n = {q[0] / f, q[1] / f};
      } else path.push_back(r);
    }
    auto corner = [&](const Rib& r, float x, float off) { return place(x, r.p[0] + r.n[0] * off, r.p[1] + r.n[1] * off); };
    const float cut = std::min(plate * 0.45f, s.width * 0.06f);
    for (size_t i = 0; i + 1 < path.size(); ++i) {
      const Rib &a = path[i], &b = path[i + 1];
      const std::array<std::array<float, 2>, 6> ring = {{{-half, gap}, {wide, gap}, {wide, gap + plate - cut}, {wide - cut, gap + plate}, {-half + cut, gap + plate}, {-half, gap + plate - cut}}};
      const Vec3 middle = (corner(a, 0, gap + plate * 0.5f) + corner(b, 0, gap + plate * 0.5f)) * 0.5f;
      auto face = [&](const std::vector<Vec3>& c, Vec3 to) {
        const bool flip = Dot(Cross(c[1] - c[0], c[2] - c[0]), to) < 0;
        std::vector<uint32_t> k;
        for (Vec3 p : c) k.push_back(raw->Add(p, bone));
        for (size_t q = 1; q + 1 < k.size(); ++q) raw->Face(k[0], k[q], k[q + 1], tones.guard, flip);
      };
      for (size_t k = 0; k < 6; ++k) {
        const auto p = ring[k], q = ring[(k + 1) % 6];
        const std::vector<Vec3> c = {corner(a, p[0], p[1]), corner(a, q[0], q[1]), corner(b, q[0], q[1]), corner(b, p[0], p[1])};
        face(c, (c[0] + c[1] + c[2] + c[3]) * 0.25f - middle);
      }
      for (const Rib* e : {&a, &b}) {
        if ((e == &a && i) || (e == &b && i + 2 < path.size())) continue;
        std::vector<Vec3> c;
        for (const auto& p : ring) c.push_back(corner(*e, p[0], p[1]));
        face(c, corner(*e, 0, gap + plate * 0.5f) - middle);
      }
    }
    next();
  }
  if (s.skirtHigh > 0) {  // beside it: plates that hang from its top
    auto top = [&](float z) {
      float y = 0;
      for (size_t i = 0; i < m; ++i) {
        const Flat2 a = over.points[i], b = over.points[(i + 1) % m];
        if ((a[0] - z) * (b[0] - z) > 0 || a[0] == b[0]) continue;
        y = std::max(y, a[1] + (b[1] - a[1]) * (z - a[0]) / (b[0] - a[0]));
      }
      return y + (s.guard > 0 ? gap + plate * 0.4f : 0);
    };
    const float front = std::min(s.front * h, l) * 0.5f, rear = std::min(s.rear * h, l) * 0.5f, z0 = -l * 0.5f + rear * 0.3f, z1 = l * 0.5f - front * 0.3f;
    const int plates = static_cast<int>(s.skirtPlates);
    const float space = s.skirtGap * l, each = (z1 - z0 - space * static_cast<float>(plates - 1)) / static_cast<float>(plates), thick = s.skirtThick * h, x0 = std::max(wide, half * 1.02f) - thick * 0.1f, x1 = x0 + thick;
    const KitPiece* shape = s.skirt.empty() ? nullptr : kit.Piece(s.skirt);
    if (!s.skirt.empty() && (!shape || shape->kind != "plate")) return *why = "the kit " + kit.name + " has no plate \"" + s.skirt + "\"", false;
    for (int i = 0; i < plates && each > 0; ++i) {
      const float a = z0 + (each + space) * static_cast<float>(i), b = a + each, ya = top(a), yb = top(b), down = s.skirtHigh * h, cut = std::min({thick * 0.5f, each * 0.2f, down * 0.2f});
      // (the foremost and the last follow the belt up)
      const float la = std::max(ya - down, i ? 0.0f : ya - down * 0.75f), lb = std::max(yb - down, i + 1 < plates ? 0.0f : yb - down * 0.75f);
      const std::array<Vec3, 4> foot = {place(x0, a, la), place(x0, b, lb), place(x0, b, yb), place(x0, a, ya)}, side4 = {place(x1 - cut, a, la), place(x1 - cut, b, lb), place(x1 - cut, b, yb), place(x1 - cut, a, ya)},
                                face = {place(x1, a + cut, la + cut), place(x1, b - cut, lb + cut), place(x1, b - cut, yb - cut), place(x1, a + cut, ya - cut)};
      Slab(foot, side4, bone, tones.skirt, raw), Slab(side4, face, bone, tones.skirt, raw);
      if (shape && level == 0) {  // the kit's plate on it, as large as it goes
        const float low = std::max(la, lb) + cut * 2, high = std::min(ya, yb) - cut * 2, w = (each - cut * 4) / std::max(shape->size[0], 1e-6f), q = (high - low) / std::max(shape->size[1], 1e-6f), d = thick * 0.7f / std::max(shape->size[2], 1e-6f);
        if (w > 0 && q > 0) {
          const float inset = std::min(w, q);
          const uint32_t count2 = static_cast<uint32_t>(shape->outline.size());
          std::vector<std::vector<Vec3>> rings;
          for (const auto& e : shape->edge) {
            rings.emplace_back();
            for (const FlatPoint& p : DrawnIn(shape->outline, 0)) {
              const float shrinkX = 1 - 2 * e[0] * inset / std::max(shape->size[0] * w, 1e-6f), shrinkY = 1 - 2 * e[0] * inset / std::max(shape->size[1] * q, 1e-6f);
              rings.back().push_back(place(x1 + e[1] * d, (a + b) * 0.5f + p[0] * w * shrinkX, (low + high) * 0.5f + p[1] * q * shrinkY));
            }
          }
          for (size_t k = 0; k + 1 < rings.size(); ++k)
            for (uint32_t i0 = 0; i0 < count2; ++i0) {
              const uint32_t i1 = (i0 + 1) % count2;
              const Vec3 p0 = rings[k][i0], p1 = rings[k][i1], p2 = rings[k + 1][i1], p3 = rings[k + 1][i0], mid = place(x1, (a + b) * 0.5f, (low + high) * 0.5f);
              const bool flip = Dot(Cross(p1 - p0, p2 - p0), (p0 + p1 + p2 + p3) * 0.25f - mid) < 0;
              const uint32_t v0 = raw->Add(p0, bone), v1 = raw->Add(p1, bone), v2 = raw->Add(p2, bone), v3 = raw->Add(p3, bone);
              raw->Face(v0, v1, v2, roles[static_cast<size_t>(shape->role)], flip), raw->Face(v0, v2, v3, roles[static_cast<size_t>(shape->role)], flip);
            }
          const std::vector<Vec3>& last = rings.back();
          for (uint32_t i0 = 1; i0 + 1 < count2; ++i0) {
            const uint32_t v0 = raw->Add(last[0], bone), v1 = raw->Add(last[i0], bone), v2 = raw->Add(last[i0 + 1], bone);
            raw->Face(v0, v1, v2, roles[static_cast<size_t>(shape->role)], Dot(Cross(last[i0] - last[0], last[i0 + 1] - last[0]), out) < 0);
          }
        }
      }
      next();
    }
  }
  if (made->grips.empty()) {
    const float high = half + s.guardOut * s.width;
    made->grips = {{"length", place(0, l * 0.5f, s.frontLift * h + s.front * h * 0.5f), ahead, 2}, {"height", place(0, 0, h), up, 1}, {"width", place(high, 0, h * 0.5f), out, 2},
                   {"front", place(half, l * 0.5f - s.front * h * 0.5f, (s.frontLift + s.front) * h), up, 1 / h}, {"rear", place(half, -l * 0.5f + s.rear * h * 0.5f, (s.rearLift + s.rear) * h), up, 1 / h},
                   {"front_lift", place(half, l * 0.5f - s.front * h * 0.5f, s.frontLift * h), up, 1 / h}, {"rear_lift", place(half, -l * 0.5f + s.rear * h * 0.5f, s.rearLift * h), up, 1 / h},
                   {"road_front", place(half, l * 0.5f - s.roadFront * l, 0), ahead * -1.0f, 1 / l}, {"road_rear", place(half, -l * 0.5f + s.roadRear * l, 0), ahead, 1 / l}};
    if (s.skirtHigh > 0) made->grips.push_back({"skirt_high", place(high, 0, std::max(h * (1 - s.skirtHigh), 0.0f)), up * -1.0f, 1 / h});
  }
  std::vector<PaintPoint> line;
  for (size_t i = 0; i <= n; ++i) line.push_back({bone, place(half, loop.points[i % n][0], loop.points[i % n][1]) * (1 / scale), out, i == 0});
  made->lines.push_back(line);
  return true;
}

bool PartMaker::AddTreads(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const bool tread = piece.kind == "tread";
  if (tread && (part.tread.length <= 0 || part.tread.width <= 0 || part.tread.height <= 0)) return *why = "a tread needs a length, a width and a height", false;
  if (!tread && (part.wheel.radius <= 0 || part.wheel.width <= 0)) return *why = "a wheel needs a radius and a width", false;
  const float detail = part.detail > 0 ? part.detail : std::clamp(extent_ / 7, 0.4f, 1.0f);
  // how much of a wheel's face is seen past what stays of the unit, from its side, above, ahead and behind
  std::vector<bool> gone(surface_->corners.size() / 3);
  if (tread && !part.keepOld) {
    OldWheels();
    for (const OldTread& o : OldTreads())
      for (const PaintPoint& p : part.points)
        if (Length(o.place.at - p.at) < extent_ / scale_ * 0.004f)
          for (uint32_t f : o.faces) gone[f] = true;
  }
  auto seenFrom = [&](Vec3 out) {
    return [&, out](Vec3 at, float radius, float skirt) {
      struct Near {
        Vec3 a, ab, ac;
      };
      std::vector<Near> near_;
      for (size_t f = 0; f < gone.size(); ++f) {
        if (gone[f]) continue;
        const Vec3 a = surface_->points[surface_->corners[f * 3]] * scale_, b = surface_->points[surface_->corners[f * 3 + 1]] * scale_, c = surface_->points[surface_->corners[f * 3 + 2]] * scale_;
        if (std::max({Dot(a - at, out), Dot(b - at, out), Dot(c - at, out)}) > 0) near_.push_back({a, b - a, c - a});
      }
      const Vec3 up{0, 1, 0}, ahead{0, 0, 1};
      int free = 0, all = 0;
      for (int k = 0; k < 13; ++k) {
        const float far = k ? radius * (k < 7 ? 0.5f : 0.92f) : 0, angle = static_cast<float>(k) * kPi / 3 + (k < 7 ? 0 : kPi / 6), y = far * std::sin(angle);
        for (Vec3 to : {out, out + up * 0.5f, out + up, out + up * 0.5f + ahead, out + up * 0.5f - ahead}) {
          ++all;
          if (y > skirt) continue;
          const Vec3 from = at + out * (radius * 0.02f) + up * y + ahead * (far * std::cos(angle));
          free += std::none_of(near_.begin(), near_.end(), [&](const Near& t) {
            const Vec3 n = Cross(to, t.ac), s = from - t.a, q = Cross(s, t.ab);
            const float d = Dot(t.ab, n);
            if (std::fabs(d) < 1e-14f) return false;
            const float u = Dot(s, n) / d, w = Dot(to, q) / d;
            return u >= 0 && w >= 0 && u + w <= 1 && Dot(t.ac, q) / d > 0;
          });
        }
      }
      return static_cast<float>(free) / static_cast<float>(all);
    };
  };
  for (const PaintPoint& p : part.points) {
    const Vec3 out = {p.normal.x < 0 ? -1.0f : 1.0f, 0, 0}, ahead{0, 0, 1}, up{0, 1, 0};
    const int bone = part.bone >= 0 ? part.bone : p.bone;
    if (tread) {
      const TreadShape& s = part.tread;
      if (!LayTread(kit, piece, s, p.at * scale_ + out * s.out + ahead * s.ahead + up * s.lift, out, ahead, up, bone, p.normal.x < 0 ? 2 : 1, detail, level, scale_, roles, palette, raw, made, why, level < 2 ? seenFrom(out) : std::function<float(Vec3, float, float)>())) return false;
    } else {
      const WheelTones tones = TonesOf(kit, piece, part.wheel, roles, palette, why);
      if (tones.own < 0) return false;
      WheelSeat seat;
      seat.at = p.at * scale_ + out * part.lift, seat.out = out, seat.ahead = ahead, seat.radius = part.wheel.radius, seat.width = part.wheel.width, seat.bone = MadePart::kWheel + static_cast<int>(made->wheels.size());
      made->wheels.push_back({bone, seat.at * (1 / scale_), part.wheel.radius / scale_, part.wheel.runs == "reverse" ? -1.0f : 1.0f});
      AddWheel(part.wheel, tones, seat, detail, level, raw);
      ++raw->now, made->like.push_back(p.normal.x < 0);
      std::vector<PaintPoint> line;
      for (int i = 0; i <= 32; ++i) line.push_back({bone, (seat.at + out * (seat.width * 0.5f) + ahead * (seat.radius * std::cos(kPi * static_cast<float>(i) / 16)) + up * (seat.radius * std::sin(kPi * static_cast<float>(i) / 16))) * (1 / scale_), out, i == 0});
      made->lines.push_back(line);
    }
    ++made->pieces;
    if (part.keepOld) continue;
    const float near_ = extent_ / scale_ * 0.004f;  // (the old one its place was taken from)
    if (tread) {
      OldWheels();  // (what is a tread's own goes with it)
      for (const OldTread& o : OldTreads())
        if (Length(o.place.at - p.at) < near_) made->hides.insert(made->hides.end(), o.faces.begin(), o.faces.end());
    } else
      for (const OldWheel& o : OldWheels())
        if (Length(o.place.at - p.at) < near_) made->hides.insert(made->hides.end(), o.faces.begin(), o.faces.end());
  }
  return true;
}

render::FrameBone RolledWheel(const MadePart::Wheel& w, const render::Model& model, const std::vector<render::FrameBone>& pose, float ahead) {
  const size_t b = static_cast<size_t>(w.bone);
  const render::ModelBone& rest = model.bones[b];
  const render::FrameBone& now = pose[b];
  const Quat by = Mul(Quat{now.orientation[0], now.orientation[1], now.orientation[2], now.orientation[3]}, Conjugate(rest.rotation));
  const Vec3 at = Vec3{now.position[0], now.position[1], now.position[2]} + Rotate(by, (w.at - rest.position) * model.scale);
  const float half = std::fmod(ahead * w.way / std::max(w.radius * model.scale, 1e-6f), 2 * kPi) * 0.5f;
  const Quat turn = Mul(by, Quat{std::sin(half), 0, 0, std::cos(half)});
  render::FrameBone out;
  out.position[0] = at.x, out.position[1] = at.y, out.position[2] = at.z;
  out.orientation[0] = turn.x, out.orientation[1] = turn.y, out.orientation[2] = turn.z, out.orientation[3] = turn.w;
  return out;
}

void TreadPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw) {
  std::vector<int> roles(kit.roles.size());
  std::iota(roles.begin(), roles.end(), 0);
  MadePart made;
  std::string why;
  const Vec3 out = Normalize(Vec3{0.45f, 0, 0.9f}), up{0, 1, 0}, ahead = Cross(out, up) * -1.0f;
  if (piece.kind == "wheel") {
    const WheelTones tones = TonesOf(kit, piece, piece.wheel, roles, palette, &why);
    WheelSeat seat;
    seat.out = out, seat.ahead = ahead, seat.radius = 1, seat.width = 0.8f;
    if (tones.own >= 0) AddWheel(piece.wheel, tones, seat, 1, 0, raw);
    return;
  }
  TreadShape s = piece.tread;
  s.length = 3.6f, s.width = 0.8f, s.height = 1, s.frontLift = std::min(s.frontLift, 1 - s.front);
  if (!LayTread(kit, piece, s, {}, out, ahead, up, 0, 1, 1, 0, 1, roles, palette, raw, &made, &why)) return;
  // (its links, which are a picture there, as bars here)
  const float step = LinkLength(s);
  const TreadLoop loop = LoopOf(s, 1, 0);
  const int bar = ToneOf(kit, s.padTone.empty() ? s.linkTone : s.padTone, piece.role, roles, palette, &why);
  float far = 0, at = 0;
  for (size_t i = 0; i < loop.points.size() && bar >= 0; ++i) {
    const Flat2 a = loop.points[i], b = loop.points[(i + 1) % loop.points.size()];
    const float f = std::hypot(b[0] - a[0], b[1] - a[1]);
    for (; at < far + f; at += step) {
      const float q = (at - far) / f, z = a[0] + (b[0] - a[0]) * q, y = a[1] + (b[1] - a[1]) * q, wz = (b[0] - a[0]) / f, wy = (b[1] - a[1]) / f, half = step * 0.3f, high = step * 0.18f;
      auto p = [&](float x, float along, float over) { return out * x + ahead * (z + wz * along + wy * over) + up * (y + wy * along - wz * over); };
      Slab({p(-0.38f, -half, 0), p(0.38f, -half, 0), p(0.38f, half, 0), p(-0.38f, half, 0)}, {p(-0.36f, -half * 0.7f, high), p(0.36f, -half * 0.7f, high), p(0.36f, half * 0.7f, high), p(-0.36f, half * 0.7f, high)}, 0, bar, raw);
    }
    far += f;
  }
}

}  // namespace maptool
