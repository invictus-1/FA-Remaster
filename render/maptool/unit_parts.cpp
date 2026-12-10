// (unit_parts.h) Plates and ready-made pieces; the wires are in part_wires.cpp.
#include "unit_parts.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace maptool {

using render::Vec3;

namespace {

constexpr float kDegree = 3.14159265f / 180;
constexpr float kSharp = 0.819f;  // the cosine of 35 degrees: a harder edge stays an edge

Vec3 Mirrored(Vec3 v) { return {-v.x, v.y, v.z}; }

using Flat = std::array<float, 2>;
float Turn2(Flat a, Flat b, Flat c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

bool ColorOf(const std::string& text, float color[3]) {
  if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
  for (size_t i = 0; i < 3; ++i) color[i] = static_cast<float>(std::stoi(text.substr(1 + i * 2, 2), nullptr, 16)) / 255;
  return true;
}

// A flat outline (anticlockwise) as triangles.
std::vector<std::array<uint32_t, 3>> Ears(const std::vector<Flat>& p) {
  std::vector<uint32_t> left(p.size());
  for (size_t i = 0; i < left.size(); ++i) left[i] = static_cast<uint32_t>(i);
  std::vector<std::array<uint32_t, 3>> out;
  while (left.size() > 3) {
    size_t best = left.size();
    float most = -1;
    for (size_t i = 0; i < left.size(); ++i) {
      const uint32_t a = left[(i + left.size() - 1) % left.size()], b = left[i], c = left[(i + 1) % left.size()];
      const float area = Turn2(p[a], p[b], p[c]);
      if (area < 0) continue;
      bool clear = true;
      for (uint32_t k : left)
        if (k != a && k != b && k != c && Turn2(p[a], p[b], p[k]) > 0 && Turn2(p[b], p[c], p[k]) > 0 && Turn2(p[c], p[a], p[k]) > 0) clear = false;
      if (!clear) continue;
      // (the fattest ear first: no long thin triangles where there is another way)
      const float longest = std::max({std::hypot(p[a][0] - p[b][0], p[a][1] - p[b][1]), std::hypot(p[b][0] - p[c][0], p[b][1] - p[c][1]), std::hypot(p[a][0] - p[c][0], p[a][1] - p[c][1]), 1e-9f});
      if (area / (longest * longest) > most) most = area / (longest * longest), best = i;
    }
    if (best == left.size()) break;  // (an outline that crosses itself)
    out.push_back({left[(best + left.size() - 1) % left.size()], left[best], left[(best + 1) % left.size()]});
    left.erase(left.begin() + static_cast<ptrdiff_t>(best));
  }
  if (left.size() == 3) out.push_back({left[0], left[1], left[2]});
  return out;
}

// An outline drawn in by `inset`.
std::vector<Flat> Inset(const std::vector<Flat>& p, float inset) { return DrawnIn(p, inset); }

// Along one side of a piece, from `half` to `to`: `keep` at its rim stays as it is.
float Grown(float v, float half, float to, float keep) {
  if (half < 1e-9f) return v;
  keep = std::min(keep, half * 0.98f);
  if (to <= keep * 1.05f || keep <= 0) return v * to / half;
  const float off = std::fabs(v);
  return std::copysign(off > half - keep ? to - (half - off) : off * (to - keep) / (half - keep), v);
}

// Adds it to the part, with its normals: soft over gentle edges, hard over sharp ones.
void Finish(const RawPart& raw, const std::vector<KitRole>& roles, bool turned, float least, MadePart* made) {
  std::map<std::array<int64_t, 3>, uint32_t> places;
  std::vector<uint32_t> place(raw.at.size());
  for (size_t i = 0; i < raw.at.size(); ++i)
    place[i] = places.try_emplace({std::llround(raw.at[i].x / least), std::llround(raw.at[i].y / least), std::llround(raw.at[i].z / least)}, static_cast<uint32_t>(places.size())).first->second;
  std::vector<Vec3> normal(raw.triangles.size());
  std::vector<std::vector<uint32_t>> at(places.size());
  for (size_t t = 0; t < raw.triangles.size(); ++t) {
    const auto& c = raw.triangles[t];
    const Vec3 n = Cross(raw.at[c[1]] - raw.at[c[0]], raw.at[c[2]] - raw.at[c[0]]);
    if (place[c[0]] == place[c[1]] || place[c[1]] == place[c[2]] || place[c[0]] == place[c[2]] || Length(n) < 1e-14f) continue;
    normal[t] = Normalize(n);
    for (uint32_t k : c) at[place[k]].push_back(static_cast<uint32_t>(t));
  }
  std::map<std::array<int64_t, 9>, uint32_t> known;
  for (size_t t = 0; t < raw.triangles.size(); ++t) {
    const Vec3 n = normal[t];
    if (Dot(n, n) < 0.5f) continue;
    const KitRole& role = roles[static_cast<size_t>(raw.role[t])];
    const size_t r = static_cast<size_t>(std::find(made->roles.begin(), made->roles.end(), role) - made->roles.begin());
    if (r == made->roles.size()) made->roles.push_back(role);
    std::array<uint32_t, 3> corners{};
    for (size_t k = 0; k < 3; ++k) {
      const uint32_t i = raw.triangles[t][k];
      Vec3 soft;
      for (uint32_t o : at[place[i]]) {
        if (Dot(normal[o], n) < kSharp) continue;
        const auto& c = raw.triangles[o];  // (each by its angle there)
        const size_t j = place[c[0]] == place[i] ? 0 : place[c[1]] == place[i] ? 1 : 2;
        const Vec3 a = Normalize(raw.at[c[(j + 1) % 3]] - raw.at[c[j]]), b = Normalize(raw.at[c[(j + 2) % 3]] - raw.at[c[j]]);
        soft += normal[o] * std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f));
      }
      soft = Length(soft) < 1e-6f ? n : Normalize(soft);
      if (i < raw.normal.size() && Length(raw.normal[i]) > 0.5f) soft = raw.normal[i];
      const BeltPoint belt = i < raw.belt.size() ? raw.belt[i] : BeltPoint();
      const std::array<int64_t, 9> same = {place[i], std::lround(soft.x * 500), std::lround(soft.y * 500), std::lround(soft.z * 500), raw.bone[i], static_cast<int64_t>(r), belt.side, std::lround(belt.links * 1000), std::lround(belt.across * 1000)};
      const auto [where, fresh] = known.try_emplace(same, static_cast<uint32_t>(made->corners.size()));
      if (fresh) made->corners.push_back({raw.at[i], soft, raw.bone[i], belt});
      corners[k] = where->second;
    }
    if (turned) std::swap(corners[1], corners[2]);  // (the order the unit's own triangles have)
    made->triangles.push_back(corners), made->role.push_back(static_cast<uint8_t>(r)), made->body.push_back(raw.body[t]);
  }
}

}  // namespace

const UnitPart* UnitParts::Part(uint32_t id) const {
  for (const UnitPart& p : parts)
    if (p.id == id) return &p;
  return nullptr;
}

PartMaker::PartMaker(std::shared_ptr<const render::UnitSurface> surface, const render::Model& model)
    : surface_(std::move(surface)), model_(&model), scale_(std::max(model.scale, 1e-6f)), extent_(std::max(Length(model.boundsMax - model.boundsMin) * scale_, 1e-4f)), hull_(*surface_, model, {}) {}

Vec3 PartMaker::Frame::Normal(float x, float y) const {
  return Normalize(out - across * (bend[1] + 2 * bend[3] * x + bend[5] * y) - up * (bend[2] + 2 * bend[4] * y + bend[5] * x));
}
Vec3 PartMaker::Frame::Place(float x, float y, float z) const { return at + across * x + up * y + out * Over(x, y) + Normal(x, y) * z; }

// How high the surface is at a place of the frame's plane, looked for from `from` over it down to `most` under that.
bool PartMaker::Under(const Frame& f, float x, float y, float from, float most, float* height) const {
  float gone = 0;
  for (int k = 0; k < 4; ++k) {
    Hull::Hit hit;
    if (!hull_.Cast(f.at + f.across * x + f.up * y + f.out * (from - gone), f.out * -1.0f, most - gone, &hit)) return false;
    gone += hit.away;
    if (hit.outside) return *height = from - gone, true;
    gone += extent_ * 1e-5f;  // (begun inside something: on from its far side)
  }
  return false;
}

PartMaker::Frame PartMaker::Seat(const PaintPoint& p, Vec3 across, Vec3 up, float wide, float high, float thick, bool bends) const {
  Frame f;
  f.at = p.at * scale_, f.out = p.normal, f.across = across, f.up = up;
  const float hx = wide * 0.5f, hy = high * 0.5f, look = std::min(wide, high) * 0.3f + thick;
  struct Seen {
    double x, y, z;
    bool taken;
  };
  std::vector<Seen> seen;
  double fit[6] = {};
  auto basis = [](const Seen& s, double b[6]) { b[0] = 1, b[1] = s.x, b[2] = s.y, b[3] = s.x * s.x, b[4] = s.y * s.y, b[5] = s.x * s.y; };
  auto off = [&](const Seen& s) {
    double b[6], all = s.z;
    basis(s, b);
    for (int i = 0; i < 6; ++i) all -= fit[i] * b[i];
    return all;
  };
  // twice laid onto the plane under it, then bent as that surface is
  for (int pass = 0; pass < 3; ++pass) {
    const int use = pass == 2 && bends ? 6 : 3;
    seen.clear();
    for (int k = 0; k < 81; ++k) {
      const float x = static_cast<float>(k % 9 - 4) / 4 * 0.94f, y = static_cast<float>(k / 9 - 4) / 4 * 0.94f;
      float z = 0;
      if (Under(f, x * hx, y * hy, look, look * 2.2f, &z)) seen.push_back({x, y, z, true});
    }
    std::fill(fit, fit + 6, 0.0);
    if (seen.size() < 9) return f;
    for (int round = 0; round < 6; ++round) {
      double m[6][7] = {};
      for (const Seen& s : seen) {
        if (!s.taken) continue;
        double b[6];
        basis(s, b);
        for (int i = 0; i < use; ++i) {
          for (int j = 0; j < use; ++j) m[i][j] += b[i] * b[j];
          m[i][6] += b[i] * s.z;
        }
      }
      for (int i = 0; i < use; ++i) m[i][i] += i < 3 ? 1e-4 : 0.4;  // (no bend that only a few places ask for)
      for (int i = 0; i < use; ++i)
        for (int j = i + 1; j < use; ++j) {
          const double r = m[j][i] / m[i][i];
          for (int k = i; k < 7; ++k) m[j][k] -= r * m[i][k];
        }
      for (int i = use - 1; i >= 0; --i) {
        fit[i] = m[i][6];
        for (int j = i + 1; j < use; ++j) fit[i] -= m[i][j] * fit[j];
        fit[i] /= m[i][i];
      }
      std::vector<double> away;
      for (const Seen& s : seen) away.push_back(std::fabs(off(s)));
      std::nth_element(away.begin(), away.begin() + static_cast<ptrdiff_t>(away.size() / 2), away.end());
      const double most = std::max(away[away.size() / 2] * 2.5, static_cast<double>(thick) * 0.15);
      for (Seen& s : seen) s.taken = std::fabs(off(s)) <= most;
    }
    if (pass == 2) break;
    float e = static_cast<float>(fit[1]) / hx, g = static_cast<float>(fit[2]) / hy;
    const float least = std::min(1.0f, 0.8f / std::max(std::hypot(e, g), 1e-6f));  // (not turned over)
    e *= least, g *= least;
    const float hand = Dot(Cross(f.across, f.up), f.out) < 0 ? -1.0f : 1.0f;  // (a twin's frame is the other way round)
    f.at += f.out * static_cast<float>(fit[0]);
    f.out = Normalize(f.out - f.across * e - f.up * g);
    f.up = Normalize(f.up - f.out * Dot(f.up, f.out));
    f.across = Cross(f.up, f.out) * hand;
  }
  // (a bend is gentle: a plate is no blanket)
  const double gentle = std::min(hx, hy) * 0.45;
  for (int i = 1; i < 6; ++i) fit[i] = std::clamp(fit[i], -gentle * (i < 3 ? 0.4 : 1), gentle * (i < 3 ? 0.4 : 1));
  // it sits on what stands out there, where that is not much
  std::vector<double> over;
  for (const Seen& s : seen) over.push_back(off(s));
  std::nth_element(over.begin(), over.begin() + static_cast<ptrdiff_t>(over.size() * 3 / 4), over.end());
  fit[0] += std::clamp(over[over.size() * 3 / 4], 0.0, static_cast<double>(thick) * 0.6);
  f.bend[0] = static_cast<float>(fit[0]), f.bend[1] = static_cast<float>(fit[1]) / hx, f.bend[2] = static_cast<float>(fit[2]) / hy;
  f.bend[3] = static_cast<float>(fit[3]) / (hx * hx), f.bend[4] = static_cast<float>(fit[4]) / (hy * hy), f.bend[5] = static_cast<float>(fit[5]) / (hx * hy);
  return f;
}

void PartMaker::AddPlate(const KitPiece& piece, const UnitPart& part, const Frame& f, float wide, float high, int bone, bool flip, int role, RawPart* raw, MadePart* made, const std::vector<FlatPoint>* shape) const {
  const float own = part.size, x0 = piece.size[0] * own * 0.5f, y0 = piece.size[1] * own * 0.5f, x1 = wide * 0.5f, y1 = high * 0.5f;
  const float thick = part.thickness > 0 ? part.thickness : piece.size[2] * own, tall = thick / piece.size[2], kept = shape ? 1.0f : std::min({1.0f, x1 / x0, y1 / y0});
  // its corners keep their shape, what lies between them stretches
  auto grow = [kept](float v, float half, float to) {
    const float off = std::min(std::fabs(v), half), u = off / half, w = std::clamp((u - 0.15f) / 0.4f, 0.0f, 1.0f);
    return std::copysign(u * to * (1 - w) + (to - kept * (half - off)) * w, v);
  };
  const float flat = std::max(thick * 0.1f, std::min(wide, high) * 0.004f);
  auto bent = [&](Flat a, Flat b) { return std::fabs(f.Over((a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f) - (f.Over(a[0], a[1]) + f.Over(b[0], b[1])) * 0.5f) > flat; };
  std::vector<Flat> outline;
  auto put = [&](auto&& self, Flat a, Flat b, int deep) -> void {
    if (!deep || !bent(a, b)) return outline.push_back(a);
    const Flat m = {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f};
    self(self, a, m, deep - 1), self(self, m, b, deep - 1);
  };
  if (shape) outline = *shape;
  for (size_t i = 0; i < piece.outline.size() && !shape; ++i) {
    const Flat a = piece.outline[i], b = piece.outline[(i + 1) % piece.outline.size()];
    put(put, {grow(a[0] * own, x0, x1), grow(a[1] * own, y0, y1)}, {grow(b[0] * own, x0, x1), grow(b[1] * own, y0, y1)}, 4);
  }
  float deepest = 0;
  for (const Flat& e : piece.edge) deepest = std::max(deepest, e[0]);
  const float inset = std::min(own * kept, 0.42f * std::min(wide, high) / std::max(deepest, 1e-6f));
  const size_t n = outline.size();
  // its foot goes down to the surface, so that nothing is seen under it
  const std::vector<Flat> low = Inset(outline, piece.edge[0][0] * inset);
  std::vector<uint32_t> foot(n);
  bool open = false;
  for (size_t i = 0; i < n; ++i) {
    const float over = f.Over(low[i][0], low[i][1]) + part.lift, look = (thick + std::min(wide, high) * 0.2f) * 2;
    float height = 0, down = -thick * 0.5f;
    if (Under(f, low[i][0], low[i][1], over + thick, thick + look + part.lift, &height)) down = std::min(height - over, 0.0f) - thick * 0.08f;
    else open = true;
    foot[i] = raw->Add(f.Place(low[i][0], low[i][1], part.lift + down), bone);
  }
  std::vector<Flat> top = low;
  std::vector<uint32_t> before = foot;
  for (size_t k = piece.edge[0][0] == piece.edge[1][0] ? 1 : 0; k < piece.edge.size(); ++k) {
    top = Inset(outline, piece.edge[k][0] * inset);
    std::vector<uint32_t> ring(n);
    for (size_t i = 0; i < n; ++i) ring[i] = raw->Add(f.Place(top[i][0], top[i][1], part.lift + piece.edge[k][1] * tall), bone);
    for (size_t i = 0; i < n; ++i) {
      const size_t j = (i + 1) % n;
      raw->Face(before[i], before[j], ring[j], role, flip), raw->Face(before[i], ring[j], ring[i], role, flip);
    }
    before = ring;
  }
  // its face, split where it bends
  std::vector<std::array<uint32_t, 3>> faces = Ears(top);
  for (int round = 0; round < 5; ++round) {
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> split;
    auto middle = [&](uint32_t a, uint32_t b) -> int64_t {
      if (a > b) std::swap(a, b);
      if (b < n && (b - a == 1 || (a == 0 && b == n - 1))) return -1;  // (its rim is its wall's)
      if (const auto at = split.find({a, b}); at != split.end()) return at->second;
      if (!bent(top[a], top[b])) return -1;
      top.push_back({(top[a][0] + top[b][0]) * 0.5f, (top[a][1] + top[b][1]) * 0.5f});
      return split[{a, b}] = static_cast<uint32_t>(top.size() - 1);
    };
    std::vector<std::array<uint32_t, 3>> next;
    for (std::array<uint32_t, 3> t : faces) {
      int64_t m[3] = {middle(t[0], t[1]), middle(t[1], t[2]), middle(t[2], t[0])};
      const int count = (m[0] >= 0) + (m[1] >= 0) + (m[2] >= 0);
      // (turned so that one split is its first side, and of two the third has none)
      while (count && count < 3 && (count == 1 ? m[0] < 0 : m[2] >= 0)) std::rotate(t.begin(), t.begin() + 1, t.end()), std::rotate(m, m + 1, m + 3);
      const uint32_t p = static_cast<uint32_t>(m[0]), q = static_cast<uint32_t>(m[1]), r = static_cast<uint32_t>(m[2]);
      if (!count) next.push_back(t);
      else if (count == 1) next.insert(next.end(), {{t[0], p, t[2]}, {p, t[1], t[2]}});
      else if (count == 2) next.insert(next.end(), {{p, t[1], q}, {t[0], p, q}, {t[0], q, t[2]}});
      else next.insert(next.end(), {{t[0], p, r}, {p, t[1], q}, {r, q, t[2]}, {p, q, r}});
    }
    faces = std::move(next);
    if (split.empty()) break;
  }
  // (places of its own, with the bend's exact normals: no triangle shows in its shine)
  before.clear();
  for (const Flat& p : top) before.push_back(raw->Add(f.Place(p[0], p[1], part.lift + piece.edge.back()[1] * tall), bone));
  raw->normal.resize(raw->at.size());
  for (size_t i = 0; i < top.size(); ++i) raw->normal[before[i]] = f.Normal(top[i][0], top[i][1]);
  for (const auto& t : faces) raw->Face(before[t[0]], before[t[1]], before[t[2]], role, flip);
  if (open)  // (it reaches over the unit's edge: closed from below)
    for (const auto& t : Ears(low)) raw->Face(foot[t[0]], foot[t[2]], foot[t[1]], role, flip);
  made->lines.emplace_back();
  for (size_t i = 0; i <= n; ++i) made->lines.back().push_back({bone, f.Place(outline[i % n][0], outline[i % n][1], part.lift + thick) * (1 / scale_), f.out, i == 0});
}

void PartMaker::AddPiece(const KitPiece& piece, const UnitPart& part, const Frame& f, float wide, float high, int bone, bool flip, const std::vector<int>& roles, RawPart* raw, MadePart* made) const {
  const float own = part.size, x0 = piece.size[0] * own * 0.5f, y0 = piece.size[1] * own * 0.5f, z0 = piece.size[2] * own, thick = part.thickness > 0 ? part.thickness : z0;
  const uint32_t first = static_cast<uint32_t>(raw->at.size());
  for (Vec3 p : piece.mesh.points) {
    const float x = Grown(p.x * own, x0, wide * 0.5f, piece.keep[0] * own), y = Grown(p.y * own, y0, high * 0.5f, piece.keep[1] * own);
    float z = p.z > 0 ? Grown(p.z * own, z0, thick, piece.keep[2] * own) : p.z * own;
    if (p.z <= piece.size[2] * 0.02f) {  // (its foot goes down to the surface)
      const float over = f.Over(x, y) + part.lift;
      float height = 0;
      if (Under(f, x, y, over + thick, (thick + std::min(wide, high) * 0.2f) * 2 + thick + part.lift, &height)) z = std::min(z, height - over - thick * 0.03f);
    }
    raw->Add(f.Place(x, y, part.lift + z), bone);
  }
  for (size_t t = 0; t < piece.mesh.triangles.size(); ++t) {
    const auto& c = piece.mesh.triangles[t];
    raw->Face(first + c[0], first + c[1], first + c[2], roles[static_cast<size_t>(piece.mesh.roles[t])], flip);
  }
  if (!made) return;
  made->lines.emplace_back();
  const float x = wide * 0.5f, y = high * 0.5f, xs[5] = {-x, x, x, -x, -x}, ys[5] = {-y, -y, y, y, -y};
  for (size_t i = 0; i < 5; ++i) made->lines.back().push_back({bone, f.Place(xs[i], ys[i], part.lift + thick * 0.5f) * (1 / scale_), f.out, i == 0});
}

const UnitFaces& PartMaker::Faces() const {
  if (!faces_) faces_ = std::make_shared<const UnitFaces>(*surface_, scale_, extent_);
  return *faces_;
}

// Plates in the shape of the unit's own flat faces.
bool PartMaker::AddFaces(const KitPiece& piece, const UnitPart& part, const std::vector<std::vector<PaintPoint>>& sides, int role, RawPart* raw, MadePart* made, std::string* why) const {
  if (part.fill != "face" && part.fill != "alike") return *why = "fill is face or alike", false;
  std::vector<int> all;
  for (const std::vector<PaintPoint>& side : sides)
    for (const PaintPoint& p : side) {
      const int face = Faces().At(p);
      if (face < 0 && &side == &sides[0]) return *why = "there is no flat face there", false;
      if (face < 0) continue;
      for (int f : part.fill == "alike" ? Faces().Alike(face) : std::vector<int>{face})
        if (std::find(all.begin(), all.end(), f) == all.end()) all.push_back(f);
    }
  if (all.size() > 600) return *why = std::to_string(all.size()) + " faces are alike there: 600 are the most", false;
  float deepest = 0;
  for (const Flat& e : piece.edge) deepest = std::max(deepest, e[0]);
  const float gap = part.gap >= 0 ? part.gap : piece.gap * part.size, thick = part.thickness > 0 ? part.thickness : piece.size[2] * part.size, c = std::cos(part.turn * kDegree), s = std::sin(part.turn * kDegree);
  size_t covered = 0, narrow = 0, holes = 0;
  std::vector<std::vector<Flat>> shapes;
  auto cellOf = [&](const std::vector<Flat>& one, float wide, float tall) {
    for (size_t k = 0; k < shapes.size(); ++k) {
      bool same = shapes[k].size() == one.size();
      for (size_t n = 0; n < one.size() && same; ++n) same = std::hypot(shapes[k][n][0] - one[n][0], shapes[k][n][1] - one[n][1]) < std::min(wide, tall) * 0.03f;
      if (same) return static_cast<uint32_t>(k);
    }
    shapes.push_back(one);
    return static_cast<uint32_t>(shapes.size() - 1);
  };
  for (size_t i = 0; i < all.size(); ++i) {
    const UnitFace& face = Faces().All()[static_cast<size_t>(all[i])];
    if (i) {  // (one found by itself, with other things on it or against another part of the unit: left as it is)
      size_t hit = 0, looked = 0;
      for (const auto& t : Ears(face.outline)) {
        Hull::Hit h;
        const Flat a = face.outline[t[0]], b = face.outline[t[1]], d = face.outline[t[2]];
        hit += hull_.Cast(face.Place({(a[0] + b[0] + d[0]) / 3, (a[1] + b[1] + d[1]) / 3}) + face.normal * (extent_ * 0.0005f), face.normal, std::max(thick * 2, extent_ * 0.01f), &h), ++looked;
      }
      if (hit * 2 > looked && ++covered) continue;
    }
    const std::vector<Flat> whole = RoomFor(face.outline, gap);
    if (whole.empty() && ++narrow) continue;
    holes += face.holes;
    const std::vector<Flat> inside = DrawnIn(whole, gap);
    // cut into columns and rows, along its turned axes
    float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
    const float axes[2][2] = {{c, -s}, {s, c}};
    for (const Flat& p : inside)
      for (int k = 0; k < 2; ++k) low[k] = std::min(low[k], p[0] * axes[k][0] + p[1] * axes[k][1]), high[k] = std::max(high[k], p[0] * axes[k][0] + p[1] * axes[k][1]);
    const int count[2] = {std::clamp(part.columns, 1, 60), std::clamp(part.rows, 1, 60)};
    const float step[2] = {(high[0] - low[0] + gap) / static_cast<float>(count[0]), (high[1] - low[1] + gap) / static_cast<float>(count[1])};
    size_t made0 = 0;
    for (int x = 0; x < count[0]; ++x)
      for (int y = 0; y < count[1]; ++y) {
        std::vector<Flat> one = inside;
        const int at[2] = {x, y};
        for (int k = 0; k < 2; ++k) {
          const float from = low[k] + step[k] * static_cast<float>(at[k]);
          if (at[k]) one = CutOff(one, -axes[k][0], -axes[k][1], -from);
          if (at[k] + 1 < count[k]) one = CutOff(one, axes[k][0], axes[k][1], from + step[k] - gap);
        }
        if (one.size() < 3 || AreaOf(one) < step[0] * step[1] * 0.03f) continue;
        Flat least = {1e30f, 1e30f}, most = {-1e30f, -1e30f};
        for (const Flat& p : one) least = {std::min(least[0], p[0]), std::min(least[1], p[1])}, most = {std::max(most[0], p[0]), std::max(most[1], p[1])};
        const float wide = most[0] - least[0], tall = most[1] - least[1], inset = std::min(part.size, 0.42f * std::min(wide, tall) / std::max(deepest, 1e-6f));
        one = RoomFor(one, deepest * inset);
        if (one.empty()) continue;
        const Flat m = {(least[0] + most[0]) * 0.5f, (least[1] + most[1]) * 0.5f};
        for (Flat& p : one) p = {p[0] - m[0], p[1] - m[1]};
        Frame f;
        f.at = face.Place(m), f.across = face.across, f.up = face.up, f.out = face.normal;
        AddPlate(piece, part, f, wide, tall, face.bone, false, role, raw, made, &one);
        // (the cells of faces alike: the same shape)
        ++made->pieces, ++made0, ++raw->now;
        made->like.push_back(cellOf(one, wide, tall));
      }
    narrow += made0 == 0;
  }
  if (!made->pieces) return *why = "the face is too narrow for this plate's edge and gap: smaller size or gap", false;
  if (part.fill == "alike") made->notes.push_back("on " + std::to_string(all.size() - covered - narrow) + (all.size() - covered - narrow == 1 ? " face" : " faces") + (covered ? "; " + std::to_string(covered) + " more like it have something on them" : ""));
  if (narrow) made->notes.push_back(std::to_string(narrow) + " faces are too narrow for it");
  if (holes) made->notes.push_back("things stand on " + std::to_string(holes) + " of the faces: look whether the plate goes through them");
  return true;
}

bool PartMaker::AddBarrels(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const std::vector<BarrelSection>& sections = part.sections.empty() ? piece.sections : part.sections;
  auto lightest = [&](bool lit) {  // (its light; or what its openings show)
    int best = -1;
    for (size_t i = 0; i < kit.roles.size(); ++i) {
      const KitRole &r = kit.roles[i], *b = best < 0 ? nullptr : &kit.roles[static_cast<size_t>(best)];
      if (lit ? r.glow > 0 && (!b || r.glow > b->glow) : r.glow <= 0 && !r.army && (!b || r.color[0] + r.color[1] + r.color[2] < b->color[0] + b->color[1] + b->color[2])) best = static_cast<int>(i);
    }
    return best;
  };
  const int dark = std::max(lightest(false), 0), glow = lightest(true);
  auto toned = [&](const std::string& tone, int own) {
    float color[3];
    if (tone.empty()) return roles[static_cast<size_t>(own)];
    KitRole now = (*palette)[static_cast<size_t>(roles[static_cast<size_t>(own)])];
    if (now.glow > 0 && tone == "army") now.name += " army", now.army = true;
    else if (now.glow > 0 && tone == "off") now.name += " off", now.glow = 0, now.roughness = 0.4f, now.color[0] *= 0.15f, now.color[1] *= 0.15f, now.color[2] *= 0.15f;
    else if (ColorOf(tone, color)) now.name += " " + tone, now.army = false, std::copy(color, color + 3, now.color);
    else if (const int k = kit.Role(tone); k >= 0) return roles[static_cast<size_t>(k)];
    else return *why = "the kit " + kit.name + " has no tone \"" + tone + "\", and a colour is #rrggbb", -1;
    if (const auto at = std::find(palette->begin(), palette->end(), now); at != palette->end()) return static_cast<int>(at - palette->begin());
    palette->push_back(now);
    return static_cast<int>(palette->size()) - 1;
  };
  std::vector<BarrelTones> tones;
  const std::string& boreTone = part.boreTone.empty() ? piece.boreTone : part.boreTone;
  for (const BarrelSection& s : sections) {
    BarrelTones t;
    const bool light = s.shape == "light";
    t.own = toned(light ? "" : s.tone, piece.role), t.dark = roles[static_cast<size_t>(dark)];
    t.light = glow < 0 ? t.own : toned(light ? s.tone : "", glow);
    t.bore = boreTone == "glow" && glow >= 0 ? roles[static_cast<size_t>(glow)] : toned(boreTone, boreTone.starts_with("#") && glow >= 0 ? glow : dark);
    if (t.own < 0 || t.light < 0 || t.bore < 0) return false;
    tones.push_back(t);
  }
  float widest = 0;
  for (const BarrelSection& s : sections) widest = std::max({widest, s.thick, s.thickEnd});
  if (part.weapon && points.size() % 2) return *why = "a barrel in place of an old one has two places", false;
  if (!part.layout.empty() && part.layout != "side" && part.layout != "stack" && part.layout != "ring") return *why = "layout is side, stack or ring", false;
  if (!part.aim.empty() && part.aim != "out" && part.aim != "ahead" && part.aim != "up") return *why = "aim is out, ahead or up", false;
  if (part.count > 12) return *why = "12 barrels at most", false;
  const int count = std::max(part.count, 1);
  for (size_t i = 0; i < points.size(); i += part.weapon ? 2 : 1) {
    BarrelLine line;
    line.thick = part.thickness > 0 ? part.thickness : piece.size[2] * part.size, line.bore = part.bore >= 0 ? part.bore : piece.bore;
    line.detail = part.detail > 0 ? part.detail : std::clamp(extent_ / 7, 0.45f, 1.0f);
    const PaintPoint &base = points[i], &end = points[part.weapon ? i + 1 : i];
    line.fixed = base.bone, line.moving = end.bone;
    line.along = part.weapon ? end.normal : part.aim == "ahead" ? Vec3{0, 0, 1} : part.aim == "up" ? Vec3{0, 1, 0} : base.normal;
    SurfaceAxes(line.along, part.turn, &line.across, &line.up);
    // (round the line the way AddBarrel goes)
    if (Dot(Cross(line.across, line.up), line.along) < 0) line.across = line.across * -1.0f;
    const float own = LengthOf(sections) * line.thick;
    // an old one's: its muzzle stays where it was, its length goes back from there
    line.length = part.length > 0 ? part.length : part.weapon ? Dot(end.at - base.at, line.along) * scale_ : own;
    if (line.length < line.thick * 0.1f) return *why = "it is too short", false;
    const Vec3 from = part.weapon ? end.at * scale_ - line.along * line.length : base.at * scale_ - line.along * (line.thick * 0.1f);
    const float apart = part.spacing > 0 ? part.spacing : widest * line.thick * 1.06f, ring = apart * 0.5f / std::max(std::sin(3.14159265f / static_cast<float>(std::max(count, 2))), 1e-3f);
    for (int k = 0; k < count; ++k) {
      const float off = static_cast<float>(k) - static_cast<float>(count - 1) * 0.5f, a = 3.14159265f * (0.5f + 2 * static_cast<float>(k) / static_cast<float>(count));
      line.from = from + line.along * part.lift + (count == 1 ? Vec3{} : part.layout == "ring" ? line.across * (ring * std::cos(a)) + line.up * (ring * std::sin(a)) : (part.layout == "stack" ? line.up : line.across) * (apart * off));
      AddBarrel(sections, tones, line, level, raw, &made->ends);
      ++raw->now, ++made->pieces, made->like.push_back(0);
      for (int side = 0; side < 2; ++side) {  // (its outline from the side and from above)
        made->lines.emplace_back();
        const Vec3 out = (side ? line.up : line.across) * (line.thick * 0.5f), far = line.along * line.length, corner[5] = {line.from - out, line.from + out, line.from + far + out, line.from + far - out, line.from - out};
        for (int c = 0; c < 5; ++c) made->lines.back().push_back({line.moving, corner[c] * (1 / scale_), line.up, c == 0});
      }
    }
    made->thick = line.thick, made->length = line.length;
    if (part.weapon && !part.keepOld) HideOld(base, end, part.clear > 0 ? part.clear : line.thick * 0.6f, &made->hides);
  }
  return true;
}

// [turrets]
std::vector<uint32_t> PartMaker::TurretFaces(const std::vector<PaintPoint>& place, float reach, bool barrels) const {
  const render::UnitSurface& s = *surface_;
  std::vector<int> turns(model_->bones.size(), -1);  // 1: with it
  std::vector<bool> other(model_->bones.size(), false);
  for (size_t i = 0; i < other.size(); ++i) {
    std::string name = model_->bones[i].name;
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    other[i] = static_cast<int>(i) != place[0].bone && static_cast<int>(i) != place[1].bone && std::any_of(turrets.begin(), turrets.end(), [&](const Turret& t) { return t.yaw == name; });
  }
  for (size_t i = 0; i < turns.size(); ++i)
    for (int at = static_cast<int>(i), k = 0; at >= 0 && k < 300; at = model_->bones[static_cast<size_t>(at)].parent, ++k) {
      if (other[static_cast<size_t>(at)]) break;
      if (at == place[0].bone) {
        turns[i] = 1;
        break;
      }
    }
  std::vector<uint32_t> out, guns;
  if (!barrels)
    for (size_t i = 2; i + 1 < place.size(); i += 2) HideOld(place[i], place[i + 1], reach, &guns);
  std::sort(guns.begin(), guns.end());
  for (uint32_t t = 0; t * 3 + 2 < s.corners.size(); ++t)
    if (turns[s.bones[s.corners[t * 3]]] == 1 && !std::binary_search(guns.begin(), guns.end(), t)) out.push_back(t);
  return out;
}

static void TurretAxes(const PaintPoint& joint, bool down, Vec3* right, Vec3* up, Vec3* ahead) {
  *up = down ? Vec3{0, -1, 0} : Vec3{0, 1, 0};
  const Vec3 flat{joint.normal.x, 0, joint.normal.z};
  *ahead = Length(flat) > 0.05f ? Normalize(flat) : Vec3{0, 0, 1};
  *right = Cross(*up, *ahead);
}

bool PartMaker::MeasureTurret(const std::vector<PaintPoint>& place, float reach, bool down, Vec3* low, Vec3* high) const {
  Vec3 axes[3];
  TurretAxes(place[0], down, &axes[0], &axes[1], &axes[2]);
  const render::UnitSurface& s = *surface_;
  std::vector<std::pair<float, float>> seen[3];  // (where, how much of its surface)
  float all = 0, body = 0, bodyEnds = -1e9f;  // (what turns but does not tilt: how far ahead it goes)
  for (uint32_t t : TurretFaces(place, reach, false)) {
    const uint32_t* c = &s.corners[t * 3];
    const float area = Length(Cross(s.points[c[1]] - s.points[c[0]], s.points[c[2]] - s.points[c[0]]));
    all += area;
    if (s.bones[c[0]] == static_cast<uint32_t>(place[0].bone)) {
      body += area;
      for (size_t k = 0; k < 3; ++k) bodyEnds = std::max(bodyEnds, Dot(s.points[c[k]] - place[0].at, axes[2]) * scale_);
    }
    for (size_t k = 0; k < 3; ++k)
      for (size_t a = 0; a < 3; ++a) seen[a].emplace_back(Dot(s.points[c[k]] - place[0].at, axes[a]) * scale_, area / 3);
  }
  if (all <= 0) return false;
  for (size_t a = 0; a < 3; ++a) {  // (an aerial or a hook does not count)
    std::sort(seen[a].begin(), seen[a].end());
    float gone = 0;
    for (const auto& [at, area] : seen[a]) {
      if (gone <= all * 0.015f) (&low->x)[a] = at;
      if (gone <= all * 0.985f) (&high->x)[a] = at;
      gone += area;
    }
  }
  if (place.size() > 2 && place[0].bone != place[1].bone && body > all * 0.2f && bodyEnds > low->z + (high->z - low->z) * 0.2f) high->z = std::min(high->z, bodyEnds);
  return high->x - low->x > extent_ * 0.004f && high->y - low->y > extent_ * 0.004f && high->z - low->z > extent_ * 0.004f;
}

float PartMaker::TurretShare(const std::vector<PaintPoint>& place, float reach) const {
  auto area = [&](uint32_t t) {
    const uint32_t* c = &surface_->corners[t * 3];
    return Length(Cross(surface_->points[c[1]] - surface_->points[c[0]], surface_->points[c[2]] - surface_->points[c[0]]));
  };
  float part = 0, whole = 0;
  for (uint32_t t : TurretFaces(place, reach, false)) part += area(t);
  for (uint32_t t = 0; t * 3 + 2 < surface_->corners.size(); ++t) whole += area(t);
  return whole > 0 ? part / whole : 0;
}

int DarkOf(const Kit& kit) {
  int dark = 0;
  auto sum = [&](int i) { return kit.roles[static_cast<size_t>(i)].color[0] + kit.roles[static_cast<size_t>(i)].color[1] + kit.roles[static_cast<size_t>(i)].color[2]; };
  for (int i = 1; i < static_cast<int>(kit.roles.size()); ++i)
    if (const KitRole& r = kit.roles[static_cast<size_t>(i)]; r.glow <= 0 && !r.army && sum(i) < sum(dark)) dark = i;
  return dark;
}

int ToneOf(const Kit& kit, const std::string& tone, int own, const std::vector<int>& roles, std::vector<KitRole>* palette, std::string* why) {
  float color[3];
  if (tone.empty()) return roles[static_cast<size_t>(own)];
  if (const int k = kit.Role(tone); k >= 0) return roles[static_cast<size_t>(k)];
  for (size_t i = 0; i < kit.roles.size() && tone == "army"; ++i)
    if (kit.roles[i].army) return static_cast<int>(i);
  if (!ColorOf(tone, color)) return *why = "the kit " + kit.name + " has no tone \"" + tone + "\", and a colour is #rrggbb", -1;
  KitRole now = (*palette)[static_cast<size_t>(roles[static_cast<size_t>(own)])];
  now.name += " " + tone, now.army = false, std::copy(color, color + 3, now.color);
  if (const auto at = std::find(palette->begin(), palette->end(), now); at != palette->end()) return static_cast<int>(at - palette->begin());
  palette->push_back(now);
  return static_cast<int>(palette->size()) - 1;
}

bool PartMaker::AddTurrets(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const TurretShape& s = part.turret;
  if (s.length <= 0 || s.width <= 0 || s.height <= 0) return *why = "a turret needs a length, a width and a height", false;
  const int dark = DarkOf(kit);
  auto toned = [&](const std::string& tone, int own) { return ToneOf(kit, tone, own, roles, palette, why); };
  const int own = piece.role;
  TurretTones tones{toned("", own), toned(s.sideTone, own), toned(s.cheekTone, own), toned(s.roofTone, own), toned(s.roofFrontTone, own), toned(s.rearTone, own), toned(s.housingTone, own), roles[static_cast<size_t>(dark)], {}};
  if (std::min({tones.own, tones.side, tones.cheek, tones.roof, tones.roofFront, tones.rear, tones.housing}) < 0) return false;
  for (const TurretFitting& f : s.fittings) {
    const KitPiece* on = kit.Piece(f.piece);
    if (!on || on->kind != "piece") return *why = "the kit " + kit.name + " has no fitting \"" + f.piece + "\"", false;
    tones.fittings.push_back(roles);
    if (!f.tone.empty() && (tones.fittings.back()[static_cast<size_t>(on->role)] = toned(f.tone, on->role)) < 0) return false;
  }
  std::vector<std::vector<PaintPoint>> places;
  for (const PaintPoint& p : part.points) {
    if (places.empty() || p.starts) places.emplace_back();
    places.back().push_back(p);
  }
  TurretMade all;
  float tiltFrom = 0, tiltTo = 0;
  for (const std::vector<PaintPoint>& place : places) {
    if (place.size() < 2 || place.size() % 2) return *why = "a turret's places are not whole", false;
    TurretSeat seat;
    TurretAxes(place[0], part.aim == "down", &seat.right, &seat.up, &seat.ahead);
    seat.at = place[0].at * scale_, seat.tilts = place[1].at * scale_, seat.bone = place[0].bone, seat.tiltBone = place[1].bone, seat.thick = part.thickness > 0 ? part.thickness : s.width * 0.12f;
    seat.flip = seat.at.x < -extent_ * 0.01f;
    std::string tilts = model_->bones[static_cast<size_t>(seat.tiltBone)].name;
    for (char& c : tilts) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const Turret& t : turrets)
      if (t.pitch == tilts) seat.tiltFrom = t.steep ? t.pitchFrom : std::max(t.pitchFrom, -10.0f), seat.tiltTo = t.steep ? t.pitchTo : std::min(t.pitchTo, 14.0f);  // (a low gun hardly uses more)
    if (part.aim == "down") seat.tiltFrom = -std::exchange(seat.tiltTo, -seat.tiltFrom);
    for (size_t i = 2; i + 1 < place.size(); i += 2) seat.guns.push_back({place[i].at * scale_, place[i + 1].normal, place[i].bone});
    TurretMade one;
    AddTurret(kit, s, tones, seat, part.detail > 0 ? part.detail : std::clamp(extent_ / 7, 0.45f, 1.0f), level, raw, &one);
    made->like.insert(made->like.end(), one.like.begin(), one.like.end());
    for (const std::vector<Vec3>& l : one.lines) {
      made->lines.emplace_back();
      for (Vec3 p : l) made->lines.back().push_back({seat.bone, p * (1 / scale_), seat.up, made->lines.back().empty()});
    }
    if (!made->pieces) made->grips = one.grips, all = one, tiltFrom = seat.tiltFrom, tiltTo = seat.tiltTo;
    ++made->pieces;
    if (part.keepOld) continue;
    const std::vector<uint32_t> gone = TurretFaces(place, part.clear, s.barrel != "old");
    made->hides.insert(made->hides.end(), gone.begin(), gone.end());
  }
  if (tiltTo > all.most + 2) made->notes.push_back("its guns tilt up to " + std::to_string(std::lround(tiltTo)) + " degrees and go through the roof from " + std::to_string(std::lround(all.most)) + " on: form open, or more slope");
  if (tiltFrom < all.least - 2) made->notes.push_back("its guns tilt down to " + std::to_string(std::lround(tiltFrom)) + " degrees and go through its foot from " + std::to_string(std::lround(all.least)) + " on");
  return true;
}

std::shared_ptr<const MadePart> PartMaker::Make(const Kit& kit, const UnitPart& part, bool rough, std::string* why) const {
  const KitPiece* piece = kit.Piece(part.piece);
  const bool plainOld = part.old && (part.piece == "same" || part.piece == "none");
  static const KitPiece bare;
  if (part.old && piece && piece->kind != "plate" && piece->kind != "piece") return *why = "in place of an old part goes a plate or a piece, same or none", nullptr;
  if (plainOld) piece = &bare;
  if (!piece) return *why = "the kit " + kit.name + " has no piece \"" + part.piece + "\"", nullptr;
  if (part.points.empty()) return *why = "it has no place on the unit", nullptr;
  if (part.old && piece->kind == "turret") return *why = "part_turret puts a turret in place", nullptr;
  if (piece->kind == "armor") return *why = "\"" + piece->name + "\" goes over a wire: a wire's value armor", nullptr;
  const KitPiece* armor = piece->kind != "wire" || part.armor == "none" ? nullptr : kit.Piece(part.armor.empty() ? piece->armor : part.armor);
  if (piece->kind == "wire" && !part.armor.empty() && part.armor != "none" && (!armor || armor->kind != "armor")) return *why = "the kit " + kit.name + " has no armor \"" + part.armor + "\"", nullptr;
  // the kit's roles, and after them the colours this part has of its own
  std::vector<KitRole> palette = kit.roles;
  auto toned = [&](const std::string& tone, int own) {
    float color[3];
    if (tone.empty()) return own;
    if (!ColorOf(tone, color)) return kit.Role(tone);
    KitRole now = kit.roles[static_cast<size_t>(own)];
    now.name += " " + tone, now.army = false, std::copy(color, color + 3, now.color);
    palette.push_back(now);
    return static_cast<int>(palette.size()) - 1;
  };
  const int tone = toned(part.tone, piece->role), armorTone = armor ? toned(part.armorTone, armor->role) : 0;
  if (tone < 0 || armorTone < 0) return *why = "the kit " + kit.name + " has no tone \"" + (tone < 0 ? part.tone : part.armorTone) + "\", and a colour is #rrggbb", nullptr;
  float light[3] = {};
  if (!part.glow.empty() && part.glow != "army" && part.glow != "off" && !ColorOf(part.glow, light)) return *why = "glow is #rrggbb, army or off", nullptr;
  std::vector<int> roles(kit.roles.size());
  for (size_t i = 0; i < roles.size(); ++i) {
    roles[i] = static_cast<int>(i);
    if (kit.roles[i].glow <= 0 || (part.glow.empty() && part.strength < 0)) continue;
    KitRole now = kit.roles[i];
    if (!part.glow.empty()) now.name += " " + part.glow, now.army = part.glow == "army";
    if (part.glow == "off") now.glow = 0, now.roughness = 0.4f, now.color[0] *= 0.15f, now.color[1] *= 0.15f, now.color[2] *= 0.15f;
    else if (!part.glow.empty() && !now.army) std::copy(light, light + 3, now.color);
    if (part.strength >= 0 && part.glow != "off") now.glow = part.strength, now.name += " " + std::to_string(std::lround(part.strength * 100)) + "%";
    palette.push_back(now), roles[i] = static_cast<int>(palette.size()) - 1;
  }
  std::vector<int> armorRoles = roles;
  const std::vector<int> plain = roles;  // (a wire's sockets)
  auto lit = [lights = roles](int role) { return static_cast<size_t>(role) < lights.size() ? lights[static_cast<size_t>(role)] : role; };
  if (armor && !part.armorTone.empty()) armorRoles[static_cast<size_t>(armor->role)] = lit(armorTone);
  if (!part.tone.empty()) roles[static_cast<size_t>(piece->role)] = lit(tone);
  auto made = std::make_shared<MadePart>();
  made->of = part;
  RawPart raw;
  UnitStroke both;  // (one more point says which bone it rides on, for its twin's)
  both.points = part.points, both.mirror = part.mirror;
  if (part.bone >= 0) both.points.push_back({part.bone, part.points[0].at, part.points[0].normal, false});
  const std::vector<std::vector<PaintPoint>> sides = PaintSides(both, *model_);
  const float wide0 = part.width > 0 ? part.width : piece->size[0] * part.size, high = part.height > 0 ? part.height : piece->size[1] * part.size;
  const float thick = part.thickness > 0 ? part.thickness : piece->size[2] * part.size;
  if (part.old && !AddOld(plainOld ? nullptr : piece, part, sides, roles, part.tone.empty() ? roles[0] : lit(tone), &raw, made.get(), why)) return nullptr;
  const bool turret = piece->kind == "turret";
  const bool rolls = piece->kind == "tread" || piece->kind == "wheel";  // [treads]
  if (turret && !AddTurrets(kit, *piece, part, roles, &palette, &raw, made.get(), why)) return nullptr;
  if (rolls && !AddTreads(kit, *piece, part, roles, &palette, &raw, made.get(), why)) return nullptr;
  if (!part.old && !turret && !rolls && !part.fill.empty()) {
    if (piece->kind != "plate") return *why = "fill is for plates", nullptr;
    if (!AddFaces(*piece, part, sides, roles[static_cast<size_t>(piece->role)], &raw, made.get(), why)) return nullptr;
  }
  for (const std::vector<PaintPoint>& side : sides) {
    if (part.old || turret || rolls || !part.fill.empty()) break;
    const bool flip = &side != &sides[0];
    std::vector<PaintPoint> points = side;
    if (part.bone >= 0) {
      points.pop_back();
      for (PaintPoint& p : points) p.bone = side.back().bone;
    }
    if (piece->kind == "barrel") {
      if (!AddBarrels(kit, *piece, part, points, roles, &palette, &raw, made.get(), why)) return nullptr;
      continue;
    }
    if (piece->kind == "wing") {  // [wings]
      if (!AddWings(kit, *piece, part, points, flip, roles, &palette, &raw, made.get(), why)) return nullptr;
      continue;
    }
    if (piece->kind == "thruster") {  // [thrusters]
      if (!AddThrusters(kit, *piece, part, points, flip, roles, &palette, &raw, made.get(), why)) return nullptr;
      continue;
    }
    if (piece->kind == "light") {  // [smalllights]
      if (!AddLightRows(kit, *piece, part, points, flip, roles, &palette, &raw, made.get(), why)) return nullptr;
      continue;
    }
    if (piece->kind == "wire") {
      if (!AddWire(kit, *piece, part, points, flip, roles, armorRoles, plain, rough, &raw, made.get(), why)) return nullptr;
      continue;
    }
    auto place = [&](const PaintPoint& p, Vec3 along, float wide) {
      // (a twin's axes are the other side's, mirrored)
      const Vec3 normal = flip ? Mirrored(p.normal) : p.normal;
      if (flip) along = Mirrored(along);
      Vec3 across, up;
      SurfaceAxes(normal, Length(along) > 1e-6f ? 0 : part.turn, &across, &up);
      if (Length(along) > 1e-6f) {
        Vec3 a = along - normal * Dot(along, normal);
        a = Length(a) < 1e-6f ? across : Normalize(a);
        if (Dot(a, across) < -0.05f) a = a * -1.0f;  // (its top end stays up, whichever way the row was drawn)
        const Vec3 u = Cross(normal, a);
        const float c = std::cos(part.turn * kDegree), s = std::sin(part.turn * kDegree);
        across = a * c - u * s, up = u * c + a * s;
      }
      if (flip) across = Mirrored(across), up = Mirrored(up);
      const Frame f = Seat(p, across, up, wide, high, thick, piece->kind == "plate");
      if (piece->kind == "plate") AddPlate(*piece, part, f, wide, high, p.bone, flip, roles[static_cast<size_t>(piece->role)], &raw, made.get());
      else AddPiece(*piece, part, f, wide, high, p.bone, flip, roles, &raw, made.get());
      ++made->pieces, ++raw.now, made->like.push_back(flip);
    };
    if (points.size() == 1) {
      place(points[0], {}, wide0);
      continue;
    }
    // a row along its path
    std::vector<std::vector<PaintPoint>> runs;
    for (const PaintPoint& p : points) {
      if (runs.empty() || p.starts) runs.emplace_back();
      runs.back().push_back(p);
    }
    const float gap = part.gap >= 0 ? part.gap : piece->gap * part.size;
    for (const std::vector<PaintPoint>& run : runs) {
      float length = 0;
      for (size_t i = 1; i < run.size(); ++i) length += Length(run[i].at - run[i - 1].at) * scale_;
      auto on = [&](float far) {
        far = std::clamp(far, 0.0f, length);
        PaintPoint p = run[0];
        for (size_t i = 1; i < run.size(); ++i) {
          const float step = Length(run[i].at - run[i - 1].at) * scale_, t = std::clamp(far / std::max(step, 1e-9f), 0.0f, 1.0f);
          const Vec3 n = Lerp(run[i - 1].normal, run[i].normal, t);
          p = t < 0.5f ? run[i - 1] : run[i];
          p.at = Lerp(run[i - 1].at, run[i].at, t), p.normal = Length(n) < 0.1f ? p.normal : Normalize(n);
          if (far <= step) break;
          far -= step;
        }
        return p;
      };
      const int count = part.count > 0 ? part.count : std::clamp(static_cast<int>(std::floor((length + gap) / std::max(wide0 + gap, 1e-4f) + 0.02f)), 1, 400);
      const bool fills = part.count > 0 && piece->kind == "plate" && part.width <= 0;  // (so many plates fill it from end to end)
      const float wide = fills ? std::max((length - gap * static_cast<float>(count - 1)) / static_cast<float>(count), wide0 * 0.1f) : wide0;
      const float step = part.count > 0 && !fills ? length / static_cast<float>(count) : wide + gap, begin = (length - step * static_cast<float>(count - 1)) * 0.5f;
      for (int k = 0; k < count; ++k) {
        const float at = begin + step * static_cast<float>(k);
        const Vec3 along = on(at + wide * 0.4f).at - on(at - wide * 0.4f).at;
        place(on(at), Length(along) * scale_ < wide * 1e-3f ? run.back().at - run[0].at : along, wide);
      }
    }
  }
  if (raw.triangles.size() > 400000) return *why = "that would be " + std::to_string(raw.triangles.size()) + " triangles: fewer or larger ones", nullptr;
  Finish(raw, palette, Turned(), extent_ * 2e-6f, made.get());
  return made;
}

std::vector<uint8_t> PiecePicture(const Kit& kit, const KitPiece& piece, int width, int height, const float army[3]) {
  std::vector<KitRole> palette = kit.roles;
  std::vector<Vec3> at;
  std::vector<std::array<uint32_t, 3>> triangles;
  std::vector<int> role;
  if (piece.kind == "barrel") {
    RawPart raw;
    std::vector<BarrelTones> tones;
    int glow = piece.role, dark = piece.role;
    for (size_t i = 0; i < kit.roles.size(); ++i) {
      if (kit.roles[i].glow > 0) glow = static_cast<int>(i);
      else if (!kit.roles[i].army && kit.roles[i].color[0] < kit.roles[static_cast<size_t>(dark)].color[0]) dark = static_cast<int>(i);
    }
    for (const BarrelSection& s : piece.sections) {
      const int own = s.tone.empty() || s.shape == "light" || kit.Role(s.tone) < 0 ? piece.role : kit.Role(s.tone);
      int light = glow;
      if (float c[3]; s.shape == "light" && ColorOf(s.tone, c)) palette.push_back(kit.roles[static_cast<size_t>(glow)]), std::copy(c, c + 3, palette.back().color), light = static_cast<int>(palette.size()) - 1;
      tones.push_back({own, light, dark, piece.boreTone == "glow" ? glow : dark});
    }
    BarrelLine line;
    line.along = Normalize(Vec3{0.8f, 0.45f, 0.55f}), line.across = Normalize(Cross(Vec3{0, 1, 0}, line.along)), line.up = Cross(line.along, line.across);
    line.thick = piece.size[2], line.length = piece.size[1], line.bore = piece.bore;
    AddBarrel(piece.sections, tones, line, 0, &raw, nullptr);
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "turret") {  // [turrets] with two guns, or as many as its housing is wide for
    RawPart raw;
    TurretMade made;
    TurretShape s = piece.turret;
    s.length = 1.3f, s.width = 1, s.height = s.form == "ball" ? 0.8f : 0.5f;
    int dark = piece.role, glow = piece.role, own = piece.role;
    for (size_t i = 0; i < kit.roles.size(); ++i) {
      if (kit.roles[i].glow > 0) glow = static_cast<int>(i);
      else if (!kit.roles[i].army && kit.roles[i].color[0] < kit.roles[static_cast<size_t>(dark)].color[0]) dark = static_cast<int>(i);
    }
    auto toned = [&](const std::string& tone) {
      for (size_t i = 0; i < kit.roles.size() && tone == "army"; ++i)
        if (kit.roles[i].army) return static_cast<int>(i);
      return tone.empty() || kit.Role(tone) < 0 ? own : kit.Role(tone);
    };
    TurretTones tones{own, toned(s.sideTone), toned(s.cheekTone), toned(s.roofTone), toned(s.roofFrontTone), toned(s.rearTone), toned(s.housingTone), dark, {}};
    std::vector<int> all(kit.roles.size());
    std::iota(all.begin(), all.end(), 0);
    tones.fittings.assign(s.fittings.size(), all);
    TurretSeat seat;
    seat.ahead = Normalize(Vec3{0.75f, 0, 0.66f}), seat.up = {0, 1, 0}, seat.right = Cross(seat.up, seat.ahead), seat.thick = 0.11f, seat.tiltTo = 20;
    seat.tilts = seat.ahead * 0.25f + seat.up * 0.24f;
    const KitPiece* barrel = kit.Piece(s.barrel);
    const bool guns = barrel && barrel->kind == "barrel" && s.housing != "launcher";
    for (float x : {-0.13f, 0.13f})
      if (guns) seat.guns.push_back({seat.tilts + seat.right * x + seat.ahead * 0.3f, seat.ahead, 0});
    AddTurret(kit, s, tones, seat, 1, 0, &raw, &made);
    for (const TurretGun& g : seat.guns) {
      BarrelLine line;
      line.from = g.from, line.along = g.along, line.across = seat.right, line.up = seat.up, line.thick = seat.thick, line.length = 0.95f, line.bore = barrel->bore;
      std::vector<BarrelTones> barrelTones;
      for (const BarrelSection& b : barrel->sections) barrelTones.push_back({b.shape == "light" ? barrel->role : b.tone.empty() || kit.Role(b.tone) < 0 ? barrel->role : kit.Role(b.tone), glow, dark, dark});
      AddBarrel(barrel->sections, barrelTones, line, 0, &raw, nullptr);
    }
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "tread" || piece.kind == "wheel") {  // [treads]
    RawPart raw;
    TreadPicture(kit, piece, &palette, &raw);
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "light") {  // [smalllights]
    RawPart raw;
    LightPicture(kit, piece, &palette, &raw);
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "thruster") {  // [thrusters]
    RawPart raw;
    ThrusterPicture(kit, piece, &palette, &raw);
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "wing") {  // [wings]
    RawPart raw;
    WingPicture(kit, piece, &palette, &raw);
    at = raw.at, triangles = raw.triangles, role = raw.role;
  } else if (piece.kind == "plate") {
    const uint32_t n = static_cast<uint32_t>(piece.outline.size());
    std::vector<Flat> top;
    for (size_t k = 0; k < piece.edge.size(); ++k) {
      top = Inset(piece.outline, piece.edge[k][0]);
      const uint32_t ring = static_cast<uint32_t>(at.size());
      for (const Flat& p : top) at.push_back({p[0], p[1], piece.edge[k][1]});
      for (uint32_t i = 0; k && i < n; ++i) {
        const uint32_t a = ring - n + i, b = ring - n + (i + 1) % n;
        triangles.push_back({a, b, b + n}), triangles.push_back({a, b + n, a + n});
      }
    }
    const uint32_t last = static_cast<uint32_t>(at.size()) - n;
    for (const auto& t : Ears(top)) triangles.push_back({last + t[0], last + t[1], last + t[2]});
    role.assign(triangles.size(), piece.role);
  } else {
    // (a wire: so many of its links round a bow)
    const float step = std::max(piece.pitch + (piece.kind == "armor" ? piece.gap : 0.0f), piece.pitch * 0.2f + 1e-6f);
    const int links = piece.kind != "piece" ? std::clamp(static_cast<int>(std::lround(std::max(piece.size[0], piece.size[2]) * 9 / step)), 4, 60) : 1;
    const float all = static_cast<float>(links) * step, round = 2.4f, radius = all / round;
    for (int i = 0; i < links; ++i) {
      const uint32_t first = static_cast<uint32_t>(at.size());
      for (Vec3 p : piece.mesh.points) {
        if (piece.kind != "piece") {
          if (piece.kind == "armor") p = {-p.z, p.y, p.x};  // (its outer side up)
          const float a = (static_cast<float>(i) * step + p.y) / radius - round * 0.5f;
          p = {std::sin(a) * (radius + p.x), -std::cos(a) * (radius + p.x), p.z};
        }
        at.push_back(p);
      }
      for (const auto& t : piece.mesh.triangles) triangles.push_back({first + t[0], first + t[1], first + t[2]});
      role.insert(role.end(), piece.mesh.roles.begin(), piece.mesh.roles.end());
    }
  }
  std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
  if (at.empty() || width < 4 || height < 4) return out;
  // seen from before it, a little from the right and from above
  const Vec3 eye = Normalize(Vec3{0.45f, 0.5f, 1}), right = Normalize(Cross(Vec3{0, 1, 0}, eye)), up = Cross(eye, right), light = Normalize(Vec3{-0.35f, 0.75f, 0.65f});
  Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
  for (Vec3& p : at) {
    p = {Dot(p, right), Dot(p, up), Dot(p, eye)};
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)}, high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
  }
  constexpr int kFine = 3;
  const int wide = width * kFine, tall = height * kFine;
  const float scale = 0.88f * std::min(static_cast<float>(wide) / std::max(high.x - low.x, 1e-9f), static_cast<float>(tall) / std::max(high.y - low.y, 1e-9f));
  for (Vec3& p : at) p = {(p.x - (low.x + high.x) * 0.5f) * scale + static_cast<float>(wide) * 0.5f, static_cast<float>(tall) * 0.5f - (p.y - (low.y + high.y) * 0.5f) * scale, p.z * scale};
  std::vector<float> depth(static_cast<size_t>(wide) * static_cast<size_t>(tall), -1e30f);
  std::vector<std::array<float, 3>> color(depth.size());
  const Vec3 lit{Dot(light, right), -Dot(light, up), Dot(light, eye)};
  for (size_t t = 0; t < triangles.size(); ++t) {
    const Vec3 a = at[triangles[t][0]], b = at[triangles[t][1]], c = at[triangles[t][2]];
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 1e-6f) continue;
    Vec3 n = Normalize(Cross(b - a, c - a));
    if (n.z < 0) n = n * -1;
    const KitRole& r = palette[static_cast<size_t>(role[t])];
    const Vec3 half = Normalize(lit + Vec3{0, 0, 1});
    const float shade = 0.5f + 1.0f * std::max(Dot(n, lit), 0.0f), shine = 0.3f * r.metal * std::pow(std::max(Dot(n, half), 0.0f), 24.0f);
    std::array<float, 3> now;
    for (size_t k = 0; k < 3; ++k) now[k] = std::min(r.glow > 0 ? r.color[k] : (r.army ? army[k] : r.color[k] * 1.25f + 0.04f) * shade + shine, 1.0f);  // (lighter than it is: for a dark panel)
    const int x0 = std::max(static_cast<int>(std::min({a.x, b.x, c.x})), 0), x1 = std::min(static_cast<int>(std::max({a.x, b.x, c.x})) + 1, wide - 1);
    const int y0 = std::max(static_cast<int>(std::min({a.y, b.y, c.y})), 0), y1 = std::min(static_cast<int>(std::max({a.y, b.y, c.y})) + 1, tall - 1);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
        const float u = ((c.x - b.x) * (py - b.y) - (c.y - b.y) * (px - b.x)) / area, v = ((a.x - c.x) * (py - c.y) - (a.y - c.y) * (px - c.x)) / area, w = 1 - u - v;
        if (u < 0 || v < 0 || w < 0) continue;
        const float z = a.z * u + b.z * v + c.z * w;
        const size_t i = static_cast<size_t>(y) * static_cast<size_t>(wide) + static_cast<size_t>(x);
        if (z > depth[i]) depth[i] = z, color[i] = now;
      }
  }
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      float sum[3] = {}, hit = 0;
      for (int j = 0; j < kFine * kFine; ++j) {
        const size_t i = static_cast<size_t>(y * kFine + j / kFine) * static_cast<size_t>(wide) + static_cast<size_t>(x * kFine + j % kFine);
        if (depth[i] < -1e29f) continue;
        ++hit;
        for (size_t k = 0; k < 3; ++k) sum[k] += color[i][k];
      }
      uint8_t* to = &out[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4];
      for (size_t k = 0; k < 3 && hit > 0; ++k) to[k] = static_cast<uint8_t>(sum[k] / hit * 255 + 0.5f);
      to[3] = static_cast<uint8_t>(hit * 255 / (kFine * kFine) + 0.5f);
    }
  return out;
}

}  // namespace maptool
