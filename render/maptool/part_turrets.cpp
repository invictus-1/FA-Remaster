// (part_turrets.h)
#include "part_turrets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "../json.h"
#include "unit_parts.h"

namespace maptool {

std::string Quoted(const std::string& text);  // (map_commands.h)

using render::JsonValue;
using render::Vec3;

const std::vector<TurretValue> kTurretValues = {
    {"length", &TurretShape::length, 0, 100}, {"width", &TurretShape::width, 0, 100}, {"height", &TurretShape::height, 0, 100}, {"ahead", &TurretShape::ahead, -50, 50}, {"lift", &TurretShape::lift, -50, 50},
    {"front", &TurretShape::front, 0.1f, 1}, {"rear", &TurretShape::rear, 0.1f, 1}, {"cheek", &TurretShape::cheek, 0.02f, 0.9f}, {"rear_cheek", &TurretShape::rearCheek, 0.02f, 0.9f},
    {"waist", &TurretShape::waist, 0.05f, 0.95f}, {"foot", &TurretShape::foot, 0.3f, 1.3f}, {"roof", &TurretShape::roof, 0.2f, 1.2f}, {"slope", &TurretShape::slope, 0, 0.7f}, {"rear_slope", &TurretShape::rearSlope, -0.2f, 0.5f},
    {"tilt", &TurretShape::tilt, -0.4f, 0.6f}, {"ring", &TurretShape::ring, 0, 1.5f}, {"ring_height", &TurretShape::ringHeight, 0, 4}, {"plate", &TurretShape::plate, 0, 0.2f}, {"gap", &TurretShape::gap, 0, 0.1f},
    {"roof_plates", &TurretShape::roofPlates, 1, 6}, {"floor", &TurretShape::floor, 0.05f, 0.95f}, {"housing_size", &TurretShape::housingSize, 1, 8}, {"housing_length", &TurretShape::housingLength, 0, 12},
    {"columns", &TurretShape::columns, 1, 8}, {"rows", &TurretShape::rows, 1, 6}};
const std::vector<TurretWord> kTurretWords = {{"form", &TurretShape::form}, {"housing", &TurretShape::housing}, {"barrel", &TurretShape::barrel}, {"side_tone", &TurretShape::sideTone}, {"cheek_tone", &TurretShape::cheekTone},
                                              {"roof_tone", &TurretShape::roofTone}, {"roof_front_tone", &TurretShape::roofFrontTone}, {"rear_tone", &TurretShape::rearTone}, {"housing_tone", &TurretShape::housingTone}};

namespace {

constexpr float kPi = 3.14159265f;

std::string Number(float v) {
  char text[32];
  std::snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
  return text;
}
bool OneOf(const std::string& what, std::initializer_list<const char*> all) {
  return std::any_of(all.begin(), all.end(), [&](const char* a) { return what == a; });
}

}  // namespace

bool ReadFitting(const JsonValue& v, TurretFitting* f, std::string* why) {
  f->piece = v["piece"].StringOr(f->piece), f->face = v["face"].StringOr(f->face), f->tone = v["tone"].StringOr(f->tone);
  if (!OneOf(f->face, {"roof", "side", "cheek", "front", "rear"})) return *why = "face is roof, side, cheek, front or rear", false;
  f->x = std::clamp(static_cast<float>(v["x"].NumberOr(f->x)), -1.0f, 1.0f), f->y = std::clamp(static_cast<float>(v["y"].NumberOr(f->y)), -1.0f, 1.0f);
  f->size = std::clamp(static_cast<float>(v["size"].NumberOr(f->size)), 0.01f, 2.0f), f->turn = static_cast<float>(v["turn"].NumberOr(f->turn));
  if (v["both"].kind == JsonValue::Bool) f->both = v["both"].boolean;
  return true;
}

bool ReadTurret(const JsonValue& v, TurretShape* shape, std::string* why) {
  TurretShape s = *shape;
  for (const TurretWord& w : kTurretWords) s.*w.value = v[w.name].StringOr(s.*w.value);
  for (const TurretValue& t : kTurretValues) s.*t.value = std::clamp(static_cast<float>(v[t.name].NumberOr(s.*t.value)), t.low, t.high);
  if (!OneOf(s.form, {"closed", "open", "ball"})) return *why = "form is closed, open or ball", false;
  if (!OneOf(s.housing, {"sleeve", "shared", "ball", "launcher", "none"})) return *why = "housing is sleeve, shared, ball, launcher or none", false;
  if (v["fittings"].kind == JsonValue::Array) {
    s.fittings.clear();
    if (v["fittings"].items.size() > 40) return *why = "a turret has 40 fittings at most", false;
    for (const JsonValue& one : v["fittings"].items)
      if (!ReadFitting(one, &s.fittings.emplace_back(), why)) return false;
  }
  *shape = std::move(s);
  return true;
}

std::string TurretJson(const TurretShape& s) {
  std::string out, all;
  for (const TurretWord& w : kTurretWords)
    if (!(s.*w.value).empty()) out += (out.empty() ? "\"" : ",\"") + std::string(w.name) + "\":" + Quoted(s.*w.value);
  for (const TurretValue& t : kTurretValues) out += ",\"" + std::string(t.name) + "\":" + Number(s.*t.value);
  for (const TurretFitting& f : s.fittings)
    all += (all.empty() ? "{\"piece\":" : ",{\"piece\":") + Quoted(f.piece) + ",\"face\":" + Quoted(f.face) + ",\"x\":" + Number(f.x) + ",\"y\":" + Number(f.y) + ",\"size\":" + Number(f.size) + (f.turn != 0 ? ",\"turn\":" + Number(f.turn) : "") +
           (f.tone.empty() ? "" : ",\"tone\":" + Quoted(f.tone)) + (f.both ? ",\"both\":true}" : "}");
  return "{" + out + ",\"fittings\":[" + all + "]}";
}

namespace {

struct Builder {
  RawPart* raw;
  TurretMade* made;
  uint32_t next = 0;  // (MadePart::like)
  void Whole() { ++raw->now, made->like.push_back(next++); }
  // A flat face, seen from the side away from `inside`.
  void Face(std::vector<Vec3> p, Vec3 inside, int role, int bone) const {
    Vec3 n, m;
    for (size_t i = 0; i < p.size(); ++i) n += Cross(p[i], p[(i + 1) % p.size()]), m += p[i] * (1 / static_cast<float>(p.size()));
    if (Dot(n, m - inside) < 0) std::reverse(p.begin(), p.end());
    std::vector<uint32_t> at;
    for (Vec3 q : p) at.push_back(raw->Add(q, bone));
    for (size_t i = 1; i + 1 < at.size(); ++i) raw->Face(at[0], at[i], at[i + 1], role, false);
  }
  // Rings of as many corners each, the last and the first closed if asked.
  void Loft(const std::vector<std::vector<Vec3>>& rings, int role, int bone, bool first, bool last) const {
    Vec3 inside;
    for (const auto& r : rings)
      for (Vec3 p : r) inside += p * (1 / static_cast<float>(rings.size() * r.size()));
    for (size_t k = 0; k + 1 < rings.size(); ++k)
      for (size_t i = 0, n = rings[k].size(); i < n; ++i) Face({rings[k][i], rings[k][(i + 1) % n], rings[k + 1][(i + 1) % n], rings[k + 1][i]}, inside, role, bone);
    if (first) Face(rings.front(), inside, role, bone);
    if (last) Face(rings.back(), inside, role, bone);
  }
  struct Plane {
    Vec3 middle, normal, across, up;
    float wide = 0, high = 0;  // halved
    std::vector<FlatPoint> outline;
    Vec3 Place(FlatPoint p, float out) const { return middle + across * p[0] + up * p[1] + normal * out; }
  };
  // The plane of a face: its middle that of its box, `up` as near to the one given as it goes.
  static Plane On(const std::vector<Vec3>& p, Vec3 inside, Vec3 up) {
    Plane f;
    Vec3 n, m;
    for (size_t i = 0; i < p.size(); ++i) n += Cross(p[i], p[(i + 1) % p.size()]), m += p[i] * (1 / static_cast<float>(p.size()));
    f.normal = Length(n) > 1e-12f ? Normalize(n) : up;
    if (Dot(f.normal, m - inside) < 0) f.normal = f.normal * -1.0f;
    f.up = up - f.normal * Dot(up, f.normal);
    f.up = Length(f.up) > 1e-3f ? Normalize(f.up) : Normalize(Cross(f.normal, std::fabs(f.normal.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 0, 1}));
    f.across = Cross(f.up, f.normal);
    FlatPoint low = {1e30f, 1e30f}, high = {-1e30f, -1e30f};
    for (Vec3 q : p) {
      const FlatPoint at = {Dot(q - m, f.across), Dot(q - m, f.up)};
      low = {std::min(low[0], at[0]), std::min(low[1], at[1])}, high = {std::max(high[0], at[0]), std::max(high[1], at[1])};
      f.outline.push_back(at);
    }
    const FlatPoint c = {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f};
    for (FlatPoint& q : f.outline) q = {q[0] - c[0], q[1] - c[1]};
    f.middle = m + f.across * c[0] + f.up * c[1], f.wide = (high[0] - low[0]) * 0.5f, f.high = (high[1] - low[1]) * 0.5f;
    if (Signed(f.outline) < 0) std::reverse(f.outline.begin(), f.outline.end());
    return f;
  }
  static float Signed(const std::vector<FlatPoint>& p) {
    float all = 0;
    for (size_t i = 0; i < p.size(); ++i) all += p[i][0] * p[(i + 1) % p.size()][1] - p[i][1] * p[(i + 1) % p.size()][0];
    return all;
  }
  // A raised plate in an outline of the plane (anticlockwise, convex).
  void Plate(const Plane& f, const std::vector<FlatPoint>& outline, float thick, float gap, int role, int bone) {
    std::vector<FlatPoint> whole = RoomFor(outline, gap);
    if (whole.empty()) return;
    whole = DrawnIn(whole, gap);
    const float cut = thick * 0.45f;
    whole = RoomFor(whole, cut);
    if (whole.empty()) return;
    const std::vector<FlatPoint> top = DrawnIn(whole, cut);
    const size_t n = whole.size();
    std::vector<uint32_t> rings[3];
    for (size_t i = 0; i < n; ++i) rings[0].push_back(raw->Add(f.Place(whole[i], -thick * 0.5f), bone)), rings[1].push_back(raw->Add(f.Place(whole[i], thick - cut), bone)), rings[2].push_back(raw->Add(f.Place(top[i], thick), bone));
    for (size_t k = 0; k < 2; ++k)
      for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        raw->Face(rings[k][i], rings[k][j], rings[k + 1][j], role, false), raw->Face(rings[k][i], rings[k + 1][j], rings[k + 1][i], role, false);
      }
    for (size_t i = 1; i + 1 < n; ++i) raw->Face(rings[2][0], rings[2][i], rings[2][i + 1], role, false);
    Whole();
  }
};

}  // namespace

void AddTurret(const Kit& kit, const TurretShape& s, const TurretTones& tone, const TurretSeat& seat, float detail, int level, RawPart* raw, TurretMade* made) {
  Builder b{raw, made};
  const float L = s.length, W = s.width, H = s.height, thick = level < 2 ? s.plate * W : 0, gap = s.gap * W;
  const Vec3 origin = seat.at + seat.up * s.lift + seat.ahead * s.ahead;
  auto place = [&](float x, float y, float z) { return origin + seat.right * x + seat.up * y + seat.ahead * z; };
  auto local = [&](Vec3 p) { return Vec3{Dot(p - origin, seat.right), Dot(p - origin, seat.up), Dot(p - origin, seat.ahead)}; };
  const Vec3 inside = place(0, H * 0.45f, 0);
  const int round = level ? 8 : detail < 0.6f ? 10 : 16;
  auto circle = [&](float y, float wide, float lengthways, float z) {
    std::vector<Vec3> out;
    for (int i = 0; i < round; ++i) {
      const float a = 2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(round);
      out.push_back(place(std::cos(a) * wide, y, z + std::sin(a) * lengthways));
    }
    return out;
  };
  // the guns' row: the shell's front is never narrower
  const float t = seat.thick, sleeve = t * s.housingSize * 0.5f;
  const bool launcher = s.housing == "launcher";
  float row = 0, least = 1e9f;
  for (size_t i = 0; i < seat.guns.size(); ++i) {
    row = std::max(row, std::fabs(local(seat.guns[i].from).x));
    for (size_t k = 0; k < i; ++k)
      if (const float apart = std::fabs(local(seat.guns[i].from).x - local(seat.guns[k].from).x); apart > t * 0.5f) least = std::min(least, apart);
  }
  const float half = s.housing == "sleeve" || s.housing == "ball" ? std::min(sleeve, least * 0.485f) : sleeve;
  const bool housed = s.housing != "none" && !seat.guns.empty();
  row = launcher ? W * s.front * 0.42f : seat.guns.empty() ? 0 : row + (housed ? half : t * 0.6f);
  const bool open = s.form == "open";
  const float between = open ? std::min(row + std::max(t * 0.2f, W * 0.015f), W * 0.42f) : 0;  // (halved)

  // the ring it turns on: from the hull's side of its joint up into its foot
  if (s.ring > 0 && s.ringHeight > 0) {
    const float r = W * s.ring * 0.5f, z = std::clamp(-s.ahead, -L * 0.5f, L * 0.5f);
    if (s.ringHeight > 0.22f) {  // a tower: eight sides with plates, its ring on top
      std::vector<std::vector<Vec3>> rings(2);
      const float neck = -H * 0.1f;
      for (size_t k = 0; k < 2; ++k)
        for (int i = 0; i < 8; ++i) {
          const float a = kPi * 0.25f * (static_cast<float>(i) + 0.5f), wide = (k ? 0.88f : 1.06f) * r;
          rings[k].push_back(place(std::cos(a) * wide, k ? neck : -H * s.ringHeight, z + std::sin(a) * wide));
        }
      b.Loft(rings, tone.own, seat.bone, true, true), b.Whole();
      const Vec3 in = place(0, (neck - H * s.ringHeight) * 0.5f, z);
      for (size_t i = 0; i < 8 && thick > 0; ++i) {
        const Builder::Plane f = Builder::On({rings[0][i], rings[0][(i + 1) % 8], rings[1][(i + 1) % 8], rings[1][i]}, in, seat.up);
        const int rows = std::clamp(static_cast<int>(std::lround(f.high / std::max(f.wide, 1e-6f))), 1, 4);
        for (int k = 0; k < rows; ++k) {
          const float step = f.high * 2 / static_cast<float>(rows);
          std::vector<FlatPoint> one = CutOff(f.outline, 0, 1, -f.high + step * static_cast<float>(k + 1));
          if (k) one = CutOff(one, 0, -1, f.high - step * static_cast<float>(k));
          if (one.size() >= 3) b.Plate(f, one, thick * 0.8f, gap, i % 2 ? tone.side == tone.roof ? tone.cheek : tone.rear : tone.cheek, seat.bone);
        }
      }
      b.Loft({circle(neck * 1.05f, r * 0.8f, r * 0.8f, z), circle(H * 0.04f, r * 0.8f, r * 0.8f, z)}, tone.dark, seat.bone, false, false), b.Whole();
    } else {
      b.Loft({circle(-H * s.ringHeight, r, r, z), circle(H * 0.04f, r, r, z)}, tone.dark, seat.bone, true, false);
      b.Whole();
    }
  }

  struct Level {
    float y, wide, front, rear, zf, zr, zfc, zrc;  // halved widths; z of the front, the rear, and where the slanted corners end
  };
  float lows = s.foot, zf = L * 0.5f, zr = -L * 0.5f;
  auto levelAt = [&](float y, float wide, float front, float rear) {
    Level l;
    const float most = std::max(W * 0.5f * wide, open ? between + W * 0.05f : row * 1.06f);
    l.y = y, l.wide = most, l.zf = front, l.zr = rear;
    l.front = std::min(std::max(W * 0.5f * wide * s.front, open ? between + W * 0.03f : row * 1.03f), most), l.rear = std::min(std::max(W * 0.5f * wide * s.rear, open ? between + W * 0.03f : 0), most);
    float fore = L * s.cheek, aft = L * s.rearCheek;
    const float all = front - rear, use = std::min(1.0f, all * 0.94f / std::max(fore + aft, 1e-6f));
    l.zfc = front - fore * use, l.zrc = rear + aft * use;
    return l;
  };
  const float draw = (1 - std::min(lows, 1.0f)) * 0.35f;
  const Level levels[3] = {levelAt(0, lows, zf - L * draw, zr + L * draw), levelAt(H * s.waist, 1, zf, zr), levelAt(H, s.roof, zf - L * s.slope, std::min(zr + L * s.rearSlope, zf - L * s.slope - L * 0.1f))};
  // (the roof falls ahead)
  auto high = [&](const Level& l, float z) { return &l == &levels[2] ? std::max(H - H * s.tilt * (z - l.zr) / std::max(l.zf - l.zr, 1e-6f), H * (s.waist + 0.04f)) : l.y; };
  auto at = [&](const Level& l, float x, float z) { return place(x, high(l, z), z); };

  std::vector<Builder::Plane> ahead;  // a closed one's front, below and above its waist
  std::vector<Builder::Plane> roofs, sides, cheeks, fronts, rears;  // (for the fittings: the right one first)
  const Vec3 up = seat.up;
  if (s.form == "ball") {
    std::vector<std::vector<Vec3>> rings;
    const int rows = level ? 4 : detail < 0.6f ? 5 : 8;
    for (int k = 0; k <= rows; ++k) {  // (its foot cut off)
      const float a = (-0.9f + (kPi * 0.5f + 0.9f) * static_cast<float>(k) / static_cast<float>(rows)), r = std::max(std::cos(a), 0.02f), y = (std::sin(a) + std::sin(0.9f)) / (1 + std::sin(0.9f)) * H;
      rings.push_back(circle(y, W * 0.5f * r, L * 0.5f * r, 0));
    }
    b.Loft(rings, tone.side, seat.bone, true, true), b.Whole();
    if (level < 2) {  // a belt round its widest
      const float y = std::sin(0.9f) / (1 + std::sin(0.9f)) * H, e = std::max(thick, W * 0.01f);
      b.Loft({circle(y - H * 0.07f, W * 0.49f, L * 0.49f, 0), circle(y - H * 0.05f, W * 0.5f + e, L * 0.5f + e, 0), circle(y + H * 0.05f, W * 0.5f + e, L * 0.5f + e, 0), circle(y + H * 0.07f, W * 0.49f, L * 0.49f, 0)}, tone.cheek, seat.bone, false, false), b.Whole();
    }
    const float r = 0.3f;
    roofs.push_back(Builder::On({place(W * r, H * 0.95f, -L * r), place(W * r, H * 0.95f, L * r), place(-W * r, H * 0.95f, L * r), place(-W * r, H * 0.95f, -L * r)}, inside, seat.ahead));
    for (float side : {1.0f, -1.0f}) sides.push_back(Builder::On({place(side * W * 0.5f, H * 0.3f, -L * 0.2f), place(side * W * 0.5f, H * 0.3f, L * 0.2f), place(side * W * 0.46f, H * 0.7f, L * 0.2f), place(side * W * 0.46f, H * 0.7f, -L * 0.2f)}, inside, up));
    cheeks = sides, rears.push_back(Builder::On({place(-W * 0.2f, H * 0.3f, zr), place(W * 0.2f, H * 0.3f, zr), place(W * 0.2f, H * 0.7f, zr * 0.9f), place(-W * 0.2f, H * 0.7f, zr * 0.9f)}, inside, up)), fronts = rears;
  } else {
    // its corners, going round: the whole of it, or one cheek of an open one
    for (int part = 0; part < (open ? 2 : 1); ++part) {
      const float hand = part ? -1.0f : 1.0f;
      std::vector<std::vector<Vec3>> rings;
      for (const Level& l : levels) {
        std::vector<Vec3> r;
        auto put = [&](float x, float z) { r.push_back(at(l, x * hand, z)); };
        if (open) put(between, l.zf);
        put(l.front, l.zf), put(l.wide, l.zfc), put(l.wide, l.zrc), put(l.rear, l.zr);
        if (open) put(between, l.zr);
        else put(-l.rear, l.zr), put(-l.wide, l.zrc), put(-l.wide, l.zfc), put(-l.front, l.zf);
        rings.push_back(r);
      }
      b.Loft(rings, tone.own, seat.bone, true, true), b.Whole();
      const size_t n = rings[0].size();
      Vec3 in;
      for (const auto& r : rings)
        for (Vec3 p : r) in += p * (1 / static_cast<float>(3 * n));
      struct Side {
        std::vector<Builder::Plane>* kept;
        int role;
      };
      // (from corner to corner; the front of a closed one is the guns', the inner sides of an open one are bare)
      const Side right{&cheeks, tone.cheek}, flank{&sides, tone.side}, back{&rears, tone.rear}, face{&fronts, housed || launcher ? -1 : tone.cheek}, none{nullptr, -1};
      const std::vector<Side> round8 = open ? std::vector<Side>{{&fronts, tone.cheek}, right, flank, {nullptr, tone.rear}, back, none} : std::vector<Side>{right, flank, {nullptr, tone.rear}, back, {nullptr, tone.rear}, flank, right, face};
      for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const bool upper = s.waist < 0.5f;
        for (int k = 0; k < 2; ++k) {
          const Builder::Plane f = Builder::On({rings[static_cast<size_t>(k)][i], rings[static_cast<size_t>(k)][j], rings[static_cast<size_t>(k) + 1][j], rings[static_cast<size_t>(k) + 1][i]}, in, up);
          if (round8[i].kept && (k == 1) == upper) round8[i].kept->push_back(f);
          if (!open && i == n - 1) ahead.push_back(f);
          if (thick > 0 && round8[i].role >= 0) b.Plate(f, f.outline, thick, gap, round8[i].role, seat.bone);
        }
      }
      const Builder::Plane roof = Builder::On(rings[2], in, seat.ahead);
      roofs.push_back(roof);
      if (thick > 0) {
        const int rows = std::max(static_cast<int>(std::lround(s.roofPlates)), 1);
        for (int k = 0; k < rows; ++k) {  // from the rear on
          std::vector<FlatPoint> one = roof.outline;
          const float step = roof.high * 2 / static_cast<float>(rows);
          if (k) one = CutOff(one, 0, -1, roof.high - step * static_cast<float>(k));
          if (k + 1 < rows) one = CutOff(one, 0, 1, -roof.high + step * static_cast<float>(k + 1));
          if (one.size() >= 3) b.Plate(roof, one, thick, gap, k + 1 == rows && rows > 1 ? tone.roofFront : tone.roof, seat.bone);
        }
      }
    }
    if (open) {  // what carries the cheeks, and the axle between them
      std::vector<std::vector<Vec3>> rings;
      for (float y : {0.0f, H * s.floor}) rings.push_back({place(between * 1.02f, y, zf - L * 0.06f), place(between * 1.02f, y, zr + L * 0.04f), place(-between * 1.02f, y, zr + L * 0.04f), place(-between * 1.02f, y, zf - L * 0.06f)});
      b.Loft(rings, tone.own, seat.bone, true, true), b.Whole();
      const Vec3 p = local(seat.tilts);
      const float r = std::min(std::max(t * 0.55f, H * 0.06f), H * 0.2f);
      std::vector<std::vector<Vec3>> axle(2);
      for (int side = 0; side < 2; ++side)
        for (int i = 0; i < 8; ++i) axle[static_cast<size_t>(side)].push_back(place((side ? -1.0f : 1.0f) * between * 1.1f, p.y + std::sin(kPi * 0.25f * static_cast<float>(i)) * r, p.z + std::cos(kPi * 0.25f * static_cast<float>(i)) * r));
      b.Loft(axle, tone.dark, seat.bone, false, false), b.Whole();
    }
  }

  // the housings tilt with the guns
  const Vec3 joint = local(seat.tilts);
  auto frontAt = [&](float y) {  // how far ahead the shell's front is at a height
    if (s.form == "ball") return L * 0.5f * std::sqrt(std::max(1 - std::pow((y / H - 0.44f) / 0.6f, 2.0f), 0.1f));
    const float waist = H * s.waist, roof = high(levels[2], levels[2].zf);
    return y <= waist ? levels[0].zf + (levels[1].zf - levels[0].zf) * std::clamp(y / waist, 0.0f, 1.0f) : levels[1].zf + (levels[2].zf - levels[1].zf) * std::clamp((y - waist) / std::max(roof - waist, 1e-6f), 0.0f, 1.0f);
  };
  auto block = [&](Vec3 from, Vec3 along, float begins, float ends, float w, float h, int role, int bone) {  // eight-sided, its nose a little smaller
    Vec3 side = Normalize(Cross(seat.up, along));
    const Vec3 over = Cross(along, side);
    std::vector<std::vector<Vec3>> rings;
    const float nose = std::min((ends - begins) * 0.3f, h * 0.5f);
    for (const auto& [x, k] : {std::pair{begins, 0.9f}, std::pair{ends - nose, 1.0f}, std::pair{ends, 0.8f}}) {
      std::vector<Vec3> r;
      const float a = w * k, c = h * k, cut = std::min(a, c) * 0.4f;
      for (const auto& q : {FlatPoint{a - cut, -c}, FlatPoint{a, -c + cut}, FlatPoint{a, c - cut}, FlatPoint{a - cut, c}, FlatPoint{-a + cut, c}, FlatPoint{-a, c - cut}, FlatPoint{-a, -c + cut}, FlatPoint{-a + cut, -c}}) r.push_back(from + along * x + side * q[0] + over * q[1]);
      rings.push_back(r);
    }
    b.Loft(rings, role, bone, true, true), b.Whole();
    if (thick > 0) {  // a plate on its top
      const std::vector<Vec3> top = {rings[0][3], rings[1][3], rings[1][4], rings[0][4]};
      std::vector<Vec3> seen = top;
      const float shell = begins + (ends - begins) * 0.35f;
      seen[0] = rings[1][3] - along * (ends - nose - shell), seen[3] = rings[1][4] - along * (ends - nose - shell);
      const Builder::Plane f = Builder::On(seen, from + along * shell, along);
      b.Plate(f, f.outline, std::min(thick * 0.7f, h * 0.25f), std::min(gap, h * 0.08f), tone.cheek, bone);
    }
    return rings;
  };
  if (!seat.guns.empty() || launcher) {
    const bool shared = s.housing == "shared" || launcher;
    const Vec3 along = seat.guns.empty() ? seat.ahead : seat.guns[0].along;
    std::vector<std::pair<Vec3, int>> all;  // where, and on which bone
    if (shared || s.housing == "none") {
      Vec3 m;
      for (const TurretGun& g : seat.guns) m += g.from * (1 / static_cast<float>(seat.guns.size()));
      if (seat.guns.empty() || launcher) m = place(0, open ? std::max(joint.y, H * s.floor + H * 0.36f) : H * 0.5f, joint.z);
      all.emplace_back(m, seat.tiltBone);
    } else
      for (const TurretGun& g : seat.guns)
        if (std::none_of(all.begin(), all.end(), [&](const auto& o) { return std::fabs(local(o.first).x - local(g.from).x) < t * 0.5f; })) all.emplace_back(g.from, seat.tiltBone);
    float stack = 0, slotLow = H, slotHigh = 0, slotWide = 0;  // (guns over one another; the slots they move in)
    for (const TurretGun& g : seat.guns) stack = std::max(stack, std::fabs(local(g.from).y - local(all[0].first).y));
    for (const auto& [from, bone] : all) {
      const Vec3 g = local(from);
      const float back = Dot(seat.tilts - from, along), out = frontAt(g.y) - g.z;
      const float h = launcher ? H * 0.34f : half + stack, w = launcher ? row : shared ? row : half;
      float begins = open ? back - std::max(h, t) : std::max(back, out - std::max(h * 4, L * 0.5f)), ends = std::max({open ? 0.0f : out + t * s.housingLength, t * 0.3f, begins + t});
      if (!open && !launcher && s.housing != "none" && out < t * 0.5f) block(from, along, out - std::max(t, W * 0.12f), t * 0.2f, t * 0.6f, t * 0.6f, tone.dark, bone);  // (it begins ahead of the shell: an arm to it)
      if (s.housing == "none") continue;
      if (launcher && open) begins = zr * 0.85f - g.z, ends = zf * 1.02f - g.z;
      if (s.housing == "ball") {
        std::vector<std::vector<Vec3>> rings;
        const Vec3 side = Normalize(Cross(seat.up, along)), over = Cross(along, side), middle = from + along * std::max(out, 0.0f);
        const int n = level ? 6 : 10;
        for (int k = 0; k <= 5; ++k) {
          const float a = kPi * (static_cast<float>(k) / 5 - 0.5f), r = std::max(std::cos(a), 0.05f) * half * 1.15f;
          rings.emplace_back();
          for (int i = 0; i < n; ++i) rings.back().push_back(middle + along * (std::sin(a) * half * 1.15f) + side * (std::cos(2 * kPi * static_cast<float>(i) / static_cast<float>(n)) * r) + over * (std::sin(2 * kPi * static_cast<float>(i) / static_cast<float>(n)) * r));
        }
        b.Loft(rings, tone.housing, bone, true, true), b.Whole();
      } else {
        const auto rings = block(from, along, begins, ends, w, h, tone.housing, bone);
        if (launcher) {  // its tubes' mouths
          const int columns = std::max(static_cast<int>(std::lround(s.columns)), 1), rows = std::max(static_cast<int>(std::lround(s.rows)), 1);
          const Vec3 side = Normalize(Cross(seat.up, along)), over = Cross(along, side);
          const float wide = w * 0.8f * 1.84f / static_cast<float>(columns), tall = h * 0.8f * 1.84f / static_cast<float>(rows), r = std::min(wide, tall) * 0.42f;
          for (int c = 0; c < columns * rows; ++c) {
            const Vec3 m = from + along * ends + side * ((static_cast<float>(c % columns) - static_cast<float>(columns - 1) * 0.5f) * wide) + over * ((static_cast<float>(c / columns) - static_cast<float>(rows - 1) * 0.5f) * tall);
            std::vector<std::vector<Vec3>> tube(3);
            for (int i = 0; i < (level ? 6 : 10); ++i) {
              const float a = 2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(level ? 6 : 10);
              const Vec3 o = side * std::cos(a) + over * std::sin(a);
              tube[0].push_back(m + o * (r * 1.12f) - along * (r * 0.2f)), tube[1].push_back(m + o * (r * 1.12f) + along * (r * 0.3f)), tube[2].push_back(m + o * (r * 0.85f) + along * (r * 0.3f));
            }
            b.Loft({tube[0], tube[1], tube[2]}, tone.cheek, bone, false, false);
            b.Face(tube[2], m - along * r, tone.dark, bone);
          }
          b.Whole();
        }
      }
      if (!open && s.form != "ball" && level < 2) {  // the dark slot they move in
        const float reach = std::max(g.z + out - joint.z, 0.0f), roof = high(levels[2], levels[2].zf) - H * 0.05f, off = std::max(thick * 0.15f, W * 0.003f);
        const float y0 = std::clamp(joint.y + (g.y - joint.y) + reach * std::tan(std::clamp(seat.tiltFrom, -40.0f, 0.0f) * kPi / 180) - h * 1.12f, H * 0.04f, roof), y1 = std::clamp(g.y + reach * std::tan(std::clamp(seat.tiltTo, 0.0f, 50.0f) * kPi / 180) + h * 1.12f, H * 0.04f, roof);
        const float x = std::min(w * 1.1f, std::max(levels[1].front - std::fabs(g.x), w)), waist = H * s.waist;
        slotLow = std::min(slotLow, y0), slotHigh = std::max(slotHigh, y1), slotWide = std::max(slotWide, std::fabs(g.x) + x);
        for (const auto& [a, c] : {std::pair{y0, std::min(y1, waist)}, std::pair{std::max(y0, waist), y1}})
          if (c > a + H * 0.01f) b.Face({place(g.x - x, a, frontAt(a) + off), place(g.x + x, a, frontAt(a) + off), place(g.x + x, c, frontAt(c) + off), place(g.x - x, c, frontAt(c) + off)}, inside, tone.dark, seat.bone), b.Whole();
      }
      // how far they tilt before they go through the roof or the foot
      if (!open && s.form != "ball") {
        const float away = std::max(g.z + out - joint.z, t), top = std::atan2(high(levels[2], levels[2].zf) - g.y - h * 0.3f, away) * 180 / kPi, foot = std::atan2(h * 0.3f - g.y, away) * 180 / kPi;
        made->most = std::min(made->most, top), made->least = std::max(made->least, foot);
      }
    }
    if (thick > 0 && slotHigh > slotLow)  // plates round the slots
      for (const Builder::Plane& f : ahead) {
        const float lean = std::max(Dot(f.up, seat.up), 0.05f), middle = Dot(f.middle - origin, seat.up), low = (slotLow - middle) / lean, over = (slotHigh - middle) / lean;
        auto put = [&](std::vector<FlatPoint> one) {
          if (one.size() >= 3 && AreaOf(one) > W * H * 0.004f) b.Plate(f, one, thick, gap, tone.cheek, seat.bone);
        };
        put(CutOff(f.outline, 0, 1, low)), put(CutOff(f.outline, 0, -1, -over));
        std::vector<FlatPoint> row_ = CutOff(f.outline, 0, 1, over);
        if (row_.size() >= 3) row_ = CutOff(row_, 0, -1, -low);
        if (row_.size() >= 3) put(CutOff(row_, 1, 0, -slotWide)), put(CutOff(row_, -1, 0, -slotWide));
      }
  }

  // fittings
  for (size_t i = 0; i < s.fittings.size() && !level; ++i) {
    const TurretFitting& f = s.fittings[i];
    const KitPiece* piece = kit.Piece(f.piece);
    if (!piece || piece->kind != "piece") continue;
    const std::vector<Builder::Plane>& on = f.face == "roof" ? roofs : f.face == "side" ? sides : f.face == "cheek" ? cheeks : f.face == "front" ? fronts : rears;
    const bool pair = f.face == "side" || f.face == "cheek";
    for (int other = 0; other < (f.both ? 2 : 1) && !on.empty(); ++other) {
      const bool left = (other == 1) != seat.flip;
      const bool split = on.size() > 1 && (f.face != "roof" ? true : f.x != 0);
      Builder::Plane to = on[split && left ? on.size() - 1 : 0];
      float x = f.x;
      if (f.face == "roof") {  // (one whole, or the two of an open one: x is from the turret's middle)
        const Builder::Plane &a = on.front(), &z = on.back();
        if (on.size() > 1) {
          const bool rightOne = (x >= 0) != left;
          to = rightOne ? a : z;
          const float m = std::fabs(Dot(to.middle - origin, seat.right)), want = std::fabs(x) * (m + to.wide);
          x = std::clamp((want - m) / std::max(to.wide, 1e-6f), -0.6f, 0.6f) * (rightOne ? 1.0f : -1.0f) * (Dot(to.across, seat.right) < 0 ? -1.0f : 1.0f);
        } else
          x = x * (left ? -1.0f : 1.0f) * (Dot(to.across, seat.right) < 0 ? -1.0f : 1.0f);
      } else if (pair) {  // (x goes ahead on both sides)
        x *= Dot(to.across, seat.ahead) < 0 ? -1.0f : 1.0f;
      } else if (left)
        x = -x;
      const bool across = std::fabs(std::remainder(f.turn, 180.0f)) > 45;  // (never larger than its face)
      const float size = std::min({f.size * W / std::max({piece->size[0], piece->size[1], 1e-6f}), to.wide * 1.8f / std::max(piece->size[across ? 1 : 0], 1e-6f), to.high * 1.8f / std::max(piece->size[across ? 0 : 1], 1e-6f)}), a = f.turn * kPi / 180, c = std::cos(a), n = std::sin(a);
      const uint32_t first = static_cast<uint32_t>(raw->at.size());
      const Vec3 m = to.Place({x * to.wide, f.y * to.high}, std::max(thick * 0.96f, 0.0f));
      for (Vec3 p : piece->mesh.points) {
        const float px = (p.x * c - p.y * n) * size, py = (p.x * n + p.y * c) * size;
        raw->Add(m + to.across * px + to.up * py + to.normal * (p.z > piece->size[2] * 0.02f ? p.z * size : p.z * size - thick), seat.bone);
      }
      for (size_t k = 0; k < piece->mesh.triangles.size(); ++k) {
        const auto& q = piece->mesh.triangles[k];
        raw->Face(first + q[0], first + q[1], first + q[2], tone.fittings[i][static_cast<size_t>(piece->mesh.roles[k])], false);
      }
      b.Whole(), ++made->fittings;
    }
  }

  // its outlines, and what can be taken hold of
  for (const Level& l : levels) {
    made->lines.emplace_back();
    for (const auto& [x, z] : {std::pair{l.front, l.zf}, std::pair{l.wide, l.zfc}, std::pair{l.wide, l.zrc}, std::pair{l.rear, l.zr}, std::pair{-l.rear, l.zr}, std::pair{-l.wide, l.zrc}, std::pair{-l.wide, l.zfc}, std::pair{-l.front, l.zf}, std::pair{l.front, l.zf}}) made->lines.back().push_back(at(l, x, z));
  }
  const Level &waist = levels[1], &roof = levels[2];
  made->grips = {{"length", at(waist, 0, waist.zr), seat.ahead * -1.0f, 2},
                 {"width", at(waist, waist.wide, (waist.zfc + waist.zrc) * 0.5f), seat.right, 2},
                 {"height", at(roof, 0, (roof.zf + roof.zr) * 0.5f), seat.up, 1},
                 {"front", at(waist, waist.front, waist.zf), seat.right, 2 / W},
                 {"rear", at(waist, waist.rear, waist.zr), seat.right, 2 / W},
                 {"cheek", at(waist, waist.wide, waist.zfc), seat.ahead * -1.0f, 1 / L},
                 {"rear_cheek", at(waist, waist.wide, waist.zrc), seat.ahead, 1 / L},
                 {"waist", at(waist, -waist.wide, 0), seat.up, 1 / H},
                 {"roof", at(roof, roof.wide, (roof.zfc + roof.zrc) * 0.5f), seat.right, 2 / W},
                 {"slope", at(roof, roof.front * 0.5f, roof.zf), seat.ahead * -1.0f, 1 / L},
                 {"rear_slope", at(roof, roof.rear * 0.5f, roof.zr), seat.ahead, 1 / L},
                 {"tilt", at(roof, -roof.front, roof.zf), seat.up * -1.0f, 1 / H},
                 {"foot", at(levels[0], levels[0].wide, 0), seat.right, 2 / W},
                 {"ahead", place(0, H * 0.02f, waist.zf), seat.ahead, 1}};
}

}  // namespace maptool
