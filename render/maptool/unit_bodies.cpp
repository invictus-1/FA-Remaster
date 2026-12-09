// [oldparts] A unit's old parts (unit_parts.h): its surface in the bodies it is made of, one of them taken away, made anew or with a piece
// of a kit in its place; and how sharp the texture on what is left is.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <numeric>
#include <thread>

#include "unit_parts.h"

namespace maptool {

using render::Vec3;

UnitBodies::UnitBodies(const render::UnitSurface& s, float scale, float extent) {
  const size_t count = s.corners.size() / 3;
  // triangles that share a place, on one bone
  std::map<std::array<int64_t, 4>, uint32_t> places;
  std::vector<uint32_t> up(count);
  std::iota(up.begin(), up.end(), 0u);
  auto root = [&up](uint32_t i) {
    while (up[i] != i) i = up[i] = up[up[i]];
    return i;
  };
  const float least = extent * 2e-6f;
  for (uint32_t t = 0; t < count; ++t)
    for (size_t k = 0; k < 3; ++k) {
      const uint32_t c = s.corners[t * 3 + k];
      const Vec3 p = s.points[c] * scale;
      const auto [at, fresh] = places.try_emplace({std::llround(p.x / least), std::llround(p.y / least), std::llround(p.z / least), s.bones[s.corners[t * 3]]}, t);
      if (!fresh) up[root(t)] = root(at->second);
    }
  std::map<uint32_t, int> number;
  of_.resize(count);
  for (uint32_t t = 0; t < count; ++t) {
    const auto [at, fresh] = number.try_emplace(root(t), static_cast<int>(all_.size()));
    if (fresh) all_.emplace_back().bone = s.bones[s.corners[t * 3]];
    all_[static_cast<size_t>(of_[t] = at->second)].triangles.push_back(t);
  }
  for (UnitBody& b : all_) {
    b.low = {1e30f, 1e30f, 1e30f}, b.high = b.low * -1.0f;
    for (uint32_t t : b.triangles) {
      const Vec3 p[3] = {s.points[s.corners[t * 3]] * scale, s.points[s.corners[t * 3 + 1]] * scale, s.points[s.corners[t * 3 + 2]] * scale};
      const float area = Length(Cross(p[1] - p[0], p[2] - p[0])) * 0.5f;
      b.area += area, b.middle += (p[0] + p[1] + p[2]) * (area / 3);
      for (Vec3 q : p) b.low = {std::min(b.low.x, q.x), std::min(b.low.y, q.y), std::min(b.low.z, q.z)}, b.high = {std::max(b.high.x, q.x), std::max(b.high.y, q.y), std::max(b.high.z, q.z)};
    }
    b.middle = b.area > 0 ? b.middle * (1 / b.area) : (b.low + b.high) * 0.5f;
    for (uint32_t t : b.triangles) {
      const Vec3 p[3] = {s.points[s.corners[t * 3]] * scale, s.points[s.corners[t * 3 + 1]] * scale, s.points[s.corners[t * 3 + 2]] * scale};
      const float area = Length(Cross(p[1] - p[0], p[2] - p[0])) * 0.5f;
      for (Vec3 q : p) b.spread += Length(q - b.middle) * area / 3;
    }
    if (b.area > 0) b.spread /= b.area;
    area_ += b.area;
  }
}

std::vector<int> UnitBodies::Alike(int body) const {
  std::vector<int> out = {body};
  const UnitBody& a = all_[static_cast<size_t>(body)];
  for (size_t i = 0; i < all_.size(); ++i) {
    const UnitBody& b = all_[i];
    const float more = static_cast<float>(std::max(a.triangles.size(), b.triangles.size())), less = static_cast<float>(std::min(a.triangles.size(), b.triangles.size()));
    if (static_cast<int>(i) != body && less >= more * 0.9f && std::fabs(a.area - b.area) <= a.area * 0.02f && std::fabs(a.spread - b.spread) <= a.spread * 0.015f) out.push_back(static_cast<int>(i));
  }
  return out;
}

// What sits on it: bodies that lie wholly in its box, a little widened.
std::vector<int> UnitBodies::On(int body) const {
  std::vector<int> out;
  const UnitBody& a = all_[static_cast<size_t>(body)];
  const Vec3 size = a.high - a.low;
  const float more = std::max({size.x, size.y, size.z}) * 0.1f;
  for (size_t i = 0; i < all_.size(); ++i) {
    const UnitBody& b = all_[i];
    if (static_cast<int>(i) != body && b.area < a.area * 0.8f && b.low.x >= a.low.x - more && b.low.y >= a.low.y - more && b.low.z >= a.low.z - more && b.high.x <= a.high.x + more && b.high.y <= a.high.y + more && b.high.z <= a.high.z + more)
      out.push_back(static_cast<int>(i));
  }
  return out;
}

const UnitBodies& PartMaker::Bodies() const {
  if (!bodies_) bodies_ = std::make_shared<const UnitBodies>(*surface_, scale_, extent_);
  return *bodies_;
}

// The triangle a place (model units) lies on.
static int TriangleAt(const render::UnitSurface& s, const PaintPoint& p) {
  int best = -1;
  float nearest = 1e30f;
  for (size_t t = 0; t * 3 + 2 < s.corners.size(); ++t) {
    if (s.bones[s.corners[t * 3]] != p.bone) continue;
    const Vec3 a = s.points[s.corners[t * 3]], ab = s.points[s.corners[t * 3 + 1]] - a, ac = s.points[s.corners[t * 3 + 2]] - a, n = Cross(ab, ac), to = p.at - a;
    const float nn = Dot(n, n);
    if (nn <= 0) continue;
    float u = Dot(Cross(to, ac), n) / nn, v = Dot(Cross(ab, to), n) / nn;
    u = std::clamp(u, 0.0f, 1.0f), v = std::clamp(v, 0.0f, 1.0f - u);
    const float away = Length(a + ab * u + ac * v - p.at) + (Dot(n, p.normal) * Dot(n, p.normal) < nn * 0.25f ? 1e-4f : 0.0f);
    if (away < nearest) nearest = away, best = static_cast<int>(t);
  }
  return best;
}

// Which way round the unit's own triangles go: clockwise seen from outside?
bool PartMaker::Turned() const {
  size_t same = 0, all = 0;
  const render::UnitSurface& s = *surface_;
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3 * std::max<size_t>(s.corners.size() / 3000, 1), ++all) {
    const Vec3 a = s.points[s.corners[i]];
    same += Dot(Cross(s.points[s.corners[i + 1]] - a, s.points[s.corners[i + 2]] - a), s.normals[s.corners[i]]) > 0;
  }
  return same * 2 < all;
}

bool PartMaker::OldOnes(const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, std::vector<OldOne>* ones, std::string* why) const {
  const render::UnitSurface& s = *surface_;
  std::vector<OldOne>& all = *ones;
  auto known = [&all](int b) { return std::any_of(all.begin(), all.end(), [b](const OldOne& o) { return o.body == b; }); };
  for (const std::vector<PaintPoint>& side : sides)
    for (const PaintPoint& p : side) {
      const int t = TriangleAt(s, p), b = t < 0 ? -1 : Bodies().Of(static_cast<uint32_t>(t));
      if (b < 0) return *why = "there is no old part there", false;
      if (Bodies().All()[static_cast<size_t>(b)].area > Bodies().Area() * 0.45f && part.piece != "same") return *why = "that part is most of the unit: it can be made anew (same), not taken away", false;
      if (known(b)) continue;
      all.push_back({b, p, true});
      if (!part.alike) continue;
      const int face = Faces().At(p);
      std::map<int, int> faces;  // a body's that is like that one
      if (face >= 0) {
        std::vector<int> like = Faces().Alike(face);
        std::sort(like.begin(), like.end());
        for (uint32_t k = 0; k * 3 + 2 < s.corners.size(); ++k)
          if (const int f = Faces().Of(k); f >= 0 && std::binary_search(like.begin(), like.end(), f)) faces.try_emplace(Bodies().Of(k), f);
      }
      for (int o : Bodies().Alike(b)) {
        if (known(o)) continue;
        const auto f = faces.find(o);  // (the same place on it)
        all.push_back({o, f == faces.end() ? p : Faces().Moved(p, face, f->second), f != faces.end()});
      }
    }
  return all.size() <= 400 || (*why = std::to_string(all.size()) + " old parts are alike there: 400 are the most", false);
}

std::vector<int> PartMaker::OldGone(const UnitPart& part, int body) const {
  std::vector<int> gone = {body};
  if (part.with) {
    const std::vector<int> on = Bodies().On(body);
    gone.insert(gone.end(), on.begin(), on.end());
  }
  return gone;
}

std::vector<std::vector<PaintPoint>> PartMaker::OldLines(const UnitPart& part) const {
  constexpr size_t kMost = 400;  // (the longest: more hide the part)
  const render::UnitSurface& s = *surface_;
  UnitStroke both;
  both.points = part.points, both.mirror = part.mirror;
  std::vector<OldOne> ones;
  std::string why;
  if (!OldOnes(part, PaintSides(both, *model_), &ones, &why)) return {};
  std::vector<int> bodies;
  for (const OldOne& one : ones)
    for (int b : OldGone(part, one.body)) bodies.push_back(b);
  std::sort(bodies.begin(), bodies.end());
  bodies.erase(std::unique(bodies.begin(), bodies.end()), bodies.end());
  // an edge shows where one face alone has it, or where two meet at 35 degrees or more
  struct Edge {
    uint32_t from, to;
    Vec3 normal;
    bool sharp;
  };
  using Place = std::array<int64_t, 3>;
  const float least = extent_ * 2e-6f;
  std::vector<Edge> shown;
  for (int b : bodies) {
    std::map<std::pair<Place, Place>, Edge> edges;
    for (uint32_t t : Bodies().All()[static_cast<size_t>(b)].triangles) {
      const uint32_t* c = &s.corners[t * 3];
      const Vec3 n = Cross(s.points[c[1]] - s.points[c[0]], s.points[c[2]] - s.points[c[0]]);
      if (Dot(n, n) <= 0) continue;
      for (size_t k = 0; k < 3; ++k) {
        auto place = [&](uint32_t i) { return Place{std::llround(s.points[i].x * scale_ / least), std::llround(s.points[i].y * scale_ / least), std::llround(s.points[i].z * scale_ / least)}; };
        const uint32_t i = c[k], j = c[(k + 1) % 3];
        const Place p = place(i), q = place(j);
        const auto [at, fresh] = edges.try_emplace(p < q ? std::pair(p, q) : std::pair(q, p), Edge{i, j, Normalize(n), true});
        if (!fresh) at->second.sharp = Dot(at->second.normal, Normalize(n)) < 0.82f;
      }
    }
    for (const auto& [at, e] : edges)
      if (e.sharp) shown.push_back(e);
  }
  if (shown.size() > kMost) {
    std::nth_element(shown.begin(), shown.begin() + kMost, shown.end(), [&s](const Edge& a, const Edge& b) { return Length(s.points[a.to] - s.points[a.from]) > Length(s.points[b.to] - s.points[b.from]); });
    shown.resize(kMost);
  }
  std::vector<std::vector<PaintPoint>> out;
  for (const Edge& e : shown) out.push_back({{s.bones[e.from], s.points[e.from], s.normals[e.from], true}, {s.bones[e.to], s.points[e.to], s.normals[e.to], false}});
  return out;
}

bool PartMaker::AddOld(const KitPiece* piece, const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, const std::vector<int>& roles, int role, RawPart* raw, MadePart* made, std::string* why) const {
  const render::UnitSurface& s = *surface_;
  std::vector<OldOne> all;
  if (!OldOnes(part, sides, &all, why)) return false;
  size_t unseated = 0;
  for (const OldOne& one : all) {
    const UnitBody& body = Bodies().All()[static_cast<size_t>(one.body)];
    const std::vector<int> gone = OldGone(part, one.body);
    if (piece && !one.seat) {  // (no such face on it: it stays)
      ++unseated;
      continue;
    }
    for (int g : gone) {
      const std::vector<uint32_t>& t = Bodies().All()[static_cast<size_t>(g)].triangles;
      made->hides.insert(made->hides.end(), t.begin(), t.end());
    }
    ++made->pieces;
    if (part.piece == "none") continue;
    if (!piece) {  // its own shape
      const bool turned = Turned();
      for (int g : gone)
        for (uint32_t t : Bodies().All()[static_cast<size_t>(g)].triangles) {
          uint32_t c[3];
          for (size_t k = 0; k < 3; ++k) {
            const uint32_t from = s.corners[t * 3 + k];
            c[k] = raw->Add(s.points[from] * scale_, s.bones[from]);
            raw->normal.resize(raw->at.size()), raw->normal.back() = s.normals[from];
          }
          raw->Face(c[0], c[1], c[2], role, turned);
        }
      ++raw->now, made->like.push_back(0);
      continue;
    }
    // as large as it was, turned as it lay: the narrowest box round it, seen from outside there
    Vec3 across, up;
    const Vec3 out = Normalize(one.at.normal);
    SurfaceAxes(out, 0, &across, &up);
    float best = 1e30f, turn = 0, low[3] = {}, high[3] = {};
    for (int d = -44; d <= 45; ++d) {
      const float c = std::cos(static_cast<float>(d) * 0.01745329f), sn = std::sin(static_cast<float>(d) * 0.01745329f);
      const Vec3 axes[3] = {across * c - up * sn, up * c + across * sn, out};
      float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
      for (uint32_t t : body.triangles)
        for (size_t k = 0; k < 3; ++k)
          for (size_t a = 0; a < 3; ++a) {
            const float x = Dot(s.points[s.corners[t * 3 + k]] * scale_, axes[a]);
            lo[a] = std::min(lo[a], x), hi[a] = std::max(hi[a], x);
          }
      const float area = (hi[0] - lo[0]) * (hi[1] - lo[1]) * (1 + 0.0005f * static_cast<float>(std::abs(d)));
      if (area < best * 0.999f) best = area, turn = static_cast<float>(d), std::copy(lo, lo + 3, low), std::copy(hi, hi + 3, high);
    }
    const float c = std::cos(turn * 0.01745329f), sn = std::sin(turn * 0.01745329f);
    Frame f;
    f.across = across * c - up * sn, f.up = up * c + across * sn, f.out = out;
    float wide = high[0] - low[0], tall = high[1] - low[1];
    f.at = f.across * ((low[0] + high[0]) * 0.5f) + f.up * ((low[1] + high[1]) * 0.5f) + out * low[2];
    if (const int quarters = static_cast<int>(std::lround(part.turn / 90)) & 3; quarters) {  // (its top end to another side)
      for (int q = 0; q < quarters; ++q) {
        const Vec3 was = f.across;
        f.across = f.up * -1.0f, f.up = was, std::swap(wide, tall);
      }
    }
    UnitPart now = part;
    now.size = std::min({part.size, wide / std::max(piece->size[0], 1e-6f), tall / std::max(piece->size[1], 1e-6f), piece->kind == "piece" ? (high[2] - low[2]) / std::max(piece->size[2], 1e-6f) : 1e9f});  // (rims no larger than it can have)
    now.thickness = part.thickness > 0 ? part.thickness : std::max(high[2] - low[2], extent_ * 1e-4f);
    if (part.width > 0) wide = part.width;
    if (part.height > 0) tall = part.height;
    if (piece->kind == "plate") AddPlate(*piece, now, f, wide, tall, body.bone, false, roles[static_cast<size_t>(piece->role)], raw, made);
    else AddPiece(*piece, now, f, wide, tall, body.bone, false, roles, raw, made);
    ++raw->now, made->like.push_back(0);
  }
  std::sort(made->hides.begin(), made->hides.end());
  made->hides.erase(std::unique(made->hides.begin(), made->hides.end()), made->hides.end());
  if (all.size() > 1) made->notes.push_back(std::to_string(made->pieces) + " old parts");
  if (unseated) made->notes.push_back(std::to_string(unseated) + " more like it have no flat side there: they stay as they are");
  return true;
}

std::vector<OldFace> PartMaker::OldFaces(const std::vector<uint32_t>& hides, int width, int height) const {
  const render::UnitSurface& s = *surface_;
  std::vector<OldFace> all;
  for (uint32_t t = 0, h = 0; t * 3 + 2 < s.corners.size(); ++t) {
    if (h < hides.size() && hides[h] == t) {
      ++h;
      continue;
    }
    const uint32_t *c = &s.corners[t * 3];
    const Vec3 a = s.points[c[0]] * scale_, n = Cross(s.points[c[1]] * scale_ - a, s.points[c[2]] * scale_ - a);
    OldFace f;
    f.triangle = t, f.area = Length(n) * 0.5f;
    if (f.area <= 0) continue;
    const auto &p = s.places[c[0]], &q = s.places[c[1]], &r = s.places[c[2]];
    f.u = (p[0] + q[0] + r[0]) / 3, f.v = (p[1] + q[1] + r[1]) / 3;
    f.sharp = std::sqrt(std::fabs((q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])) * 0.5f * static_cast<float>(width) * static_cast<float>(height) / f.area);
    all.push_back(f);
  }
  // what something lies close over is not seen
  std::atomic<size_t> next{0};
  std::vector<std::thread> hands;
  for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u); ++i)
    hands.emplace_back([&] {
      for (size_t from; (from = next.fetch_add(256)) < all.size();)
        for (size_t k = from; k < std::min(from + 256, all.size()); ++k) {
          const uint32_t* c = &s.corners[all[k].triangle * 3];
          const Vec3 n = Normalize(s.normals[c[0]] + s.normals[c[1]] + s.normals[c[2]]), at = (s.points[c[0]] + s.points[c[1]] + s.points[c[2]]) * (scale_ / 3);
          Hull::Hit hit;
          all[k].seen = !hull_.Cast(at + n * (extent_ * 2e-4f), n, extent_ * 0.03f, &hit);
        }
    });
  for (std::thread& t : hands) t.join();
  return all;
}

}  // namespace maptool
