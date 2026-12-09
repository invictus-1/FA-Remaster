// [thrusters] An engine's sections made into faces (part_thrusters.h), their values read and written, and the engines every kit has.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "../json.h"
#include "shape_values.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;
using render::Vec3;

namespace {

constexpr float kPi = 3.14159265f;
const char* const kShapes[] = {"intake", "casing", "collar", "light", "fins", "vents", "cowl", "nozzle", "petals", "claws", "ducts"};
const char* const kFaces[] = {"dark", "glow", "fan", "grille", "cone", "vanes", "holder"};

const std::vector<ShapeValue<ThrusterSection>> kValues = {
    {"length", &ThrusterSection::length, 0.02f, 20}, {"wide", &ThrusterSection::wide, 0.05f, 10}, {"high", &ThrusterSection::high, 0, 10},
    {"wide_end", &ThrusterSection::wideEnd, 0, 10},  {"high_end", &ThrusterSection::highEnd, 0, 10}, {"corner", &ThrusterSection::corner, 0, 0.95f},
    {"count", &ThrusterSection::count, 0, 48},       {"depth", &ThrusterSection::depth, 0, 10},      {"raise", &ThrusterSection::raise, 0, 1},
    {"open", &ThrusterSection::open, 0, 1},          {"rake", &ThrusterSection::rake, -2, 2},        {"lit", &ThrusterSection::lit, 0, 1}};
const std::vector<ShapeWord<ThrusterSection>> kWords = {{"shape", &ThrusterSection::shape}, {"form", &ThrusterSection::form},   {"form_end", &ThrusterSection::formEnd},
                                                        {"tone", &ThrusterSection::tone},   {"trim", &ThrusterSection::trim},   {"inside", &ThrusterSection::inside},
                                                        {"face", &ThrusterSection::face}};

bool Long(const ThrusterSection& s) { return s.shape == "casing" || s.shape == "fins" || s.shape == "vents" || s.shape == "cowl"; }  // (these take up what length is left)
bool Round(const std::string& form) { return form != "box" && form != "octagon"; }

struct Flat2 {
  float x = 0, y = 0;
};
// A cross-section's corners, anticlockwise seen from behind (x across, y up), round its middle at 0, cy. Every form has the same count, the
// same way round, so that one runs into another.
struct Loop {
  std::vector<Flat2> p;
  float cy = 0;
};

Loop RingOf(bool round, float hw, float hh, float cut, int per, float cy = 0) {
  auto eight = [](float w, float h, float c) {
    return std::array<Flat2, 8>{{{w, -h + c}, {w, h - c}, {w - c, h}, {-w + c, h}, {-w, h - c}, {-w, -h + c}, {-w + c, -h}, {w - c, -h}}};
  };
  const std::array<Flat2, 8> e = round ? eight(1, 1, 0.5858f) : eight(hw, hh, std::min(cut, std::min(hw, hh) * 0.98f));
  Loop out;
  out.cy = cy;
  for (size_t i = 0; i < 8; ++i)
    for (int k = 0; k < per; ++k) {
      const Flat2 &a = e[i], &b = e[(i + 1) % 8];
      const float t = static_cast<float>(k) / static_cast<float>(per);
      Flat2 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
      if (round) {
        const float far = std::hypot(p.x, p.y);
        p = {p.x / far * hw, p.y / far * hh};
      }
      out.p.push_back({p.x, p.y + cy});
    }
  return out;
}
Loop Mixed(const Loop& a, const Loop& b, float t) {
  Loop out = a;
  out.cy = a.cy + (b.cy - a.cy) * t;
  for (size_t i = 0; i < out.p.size(); ++i) out.p[i] = {a.p[i].x + (b.p[i].x - a.p[i].x) * t, a.p[i].y + (b.p[i].y - a.p[i].y) * t};
  return out;
}
Loop Scaled(Loop l, float k) {
  for (Flat2& p : l.p) p = {p.x * k, l.cy + (p.y - l.cy) * k};
  return l;
}
Flat2 HalfOf(const Loop& l) {
  Flat2 half{1e-6f, 1e-6f};
  for (const Flat2& p : l.p) half = {std::max(half.x, std::fabs(p.x)), std::max(half.y, std::fabs(p.y - l.cy))};
  return half;
}
// So much larger all round (less: smaller), its flat sides staying flat.
Loop Grown(Loop l, float by) {
  const Flat2 half = HalfOf(l);
  const float kx = std::max(1 + by / half.x, 0.05f), ky = std::max(1 + by / half.y, 0.05f);
  for (Flat2& p : l.p) p = {p.x * kx, l.cy + (p.y - l.cy) * ky};
  return l;
}

// A section's surface from its start to its end: t along it, f round it (a corner at every whole number).
struct Span {
  Loop a, b;
  float z0 = 0, z1 = 1;
  Vec3 On(float t, float f) const {
    const float n = static_cast<float>(a.p.size());
    f = std::fmod(f, n);
    if (f < 0) f += n;
    const size_t i = static_cast<size_t>(f) % a.p.size(), j = (i + 1) % a.p.size();
    const float u = f - std::floor(f);
    const Flat2 p{a.p[i].x + (a.p[j].x - a.p[i].x) * u, a.p[i].y + (a.p[j].y - a.p[i].y) * u}, q{b.p[i].x + (b.p[j].x - b.p[i].x) * u, b.p[i].y + (b.p[j].y - b.p[i].y) * u};
    return {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, z0 + (z1 - z0) * t};
  }
  Vec3 Out(float t, float f) const { return Normalize(Cross(On(t, f + 0.02f) - On(t, f - 0.02f), On(t + 0.02f, f) - On(t - 0.02f, f))); }
  float Step(float t, float f) const { return std::max(Length(On(t, std::floor(f) + 1) - On(t, std::floor(f))), 1e-6f); }
};

// Places are the engine's own: x across, y up, z along it from its front end. Faces are given anticlockwise seen from outside.
struct Maker {
  RawPart* raw;
  const ThrusterLine* line;
  uint32_t Add(Vec3 p) const { return raw->Add(line->from + line->across * (line->flip ? -p.x : p.x) + line->up * p.y + line->along * p.z, line->bone); }
  void Face(uint32_t a, uint32_t b, uint32_t c, int role) const { raw->Face(a, b, c, role, line->flip); }
  void Quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int role) const { Face(a, b, c, role), Face(a, c, d, role); }
  // `rake`: its top lies so far ahead of its foot (`high`: half its height)
  std::vector<uint32_t> Ring(const Loop& l, float z, float rake = 0, float high = 1) const {
    std::vector<uint32_t> out;
    for (const Flat2& p : l.p) out.push_back(Add({p.x, p.y, z - rake * ((p.y - l.cy) / high + 1) * 0.5f}));
    return out;
  }
  // Seen from outside where the second lies farther along; from inside where it lies before the first. At one place along: from behind
  // where the second is the narrower.
  void Band(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int role) const {
    for (size_t i = 0, n = a.size(); i < n; ++i) Quad(a[i], a[(i + 1) % n], b[(i + 1) % n], b[i], role);
  }
  void Cap(const std::vector<uint32_t>& ring, Vec3 middle, int role, bool front) const {  // front: seen from ahead of the engine
    const uint32_t m = Add(middle);
    for (size_t i = 0, n = ring.size(); i < n; ++i) front ? Face(ring[(i + 1) % n], ring[i], m, role) : Face(ring[i], ring[(i + 1) % n], m, role);
  }
  void Tube(const std::vector<std::pair<float, Loop>>& rows, int role, bool front, bool back) const {
    std::vector<std::vector<uint32_t>> rings;
    for (const auto& [z, l] : rows) rings.push_back(Ring(l, z));
    for (size_t k = 0; k + 1 < rings.size(); ++k) Band(rings[k], rings[k + 1], role);
    if (front) Cap(rings.front(), {0, rows.front().second.cy, rows.front().first}, role, true);
    if (back) Cap(rings.back(), {0, rows.back().second.cy, rows.back().first}, role, false);
  }
  // A ring with a hole through it.
  void Ringed(const Loop& outer, const Loop& inner, float z0, float z1, int role) const {
    const std::vector<uint32_t> o0 = Ring(outer, z0), o1 = Ring(outer, z1), i0 = Ring(inner, z0), i1 = Ring(inner, z1);
    Band(o0, o1, role), Band(i1, i0, role), Band(i0, o0, role), Band(o1, i1, role);
  }
  void Box(Vec3 lo, Vec3 hi, int role) const {
    uint32_t c[8];
    for (int i = 0; i < 8; ++i) c[i] = Add({i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
    Quad(c[1], c[3], c[7], c[5], role), Quad(c[0], c[4], c[6], c[2], role), Quad(c[2], c[6], c[7], c[3], role);
    Quad(c[0], c[1], c[5], c[4], role), Quad(c[4], c[5], c[7], c[6], role), Quad(c[0], c[2], c[3], c[1], role);
  }
  // Its foot and its top, both anticlockwise seen from over it; no face under it.
  void Hexa(const std::array<Vec3, 4>& foot, const std::array<Vec3, 4>& top, int role) const {
    uint32_t f[4], t[4];
    for (size_t i = 0; i < 4; ++i) f[i] = Add(foot[i]), t[i] = Add(top[i]);
    Quad(t[0], t[1], t[2], t[3], role);
    for (size_t i = 0; i < 4; ++i) Quad(f[i], f[(i + 1) % 4], t[(i + 1) % 4], t[i], role);
  }
  // A raised panel on a section's surface, from t0 to t1 along it and f0 to f1 round it, `h` high, its top `inset` smaller all round.
  void Patch(const Span& s, float t0, float t1, float f0, float f1, float h, float inset, int role) const {
    std::vector<float> fs = {f0};
    for (float k = std::floor(f0) + 1; k < f1 - 1e-3f; ++k)
      if (k > f0 + 1e-3f) fs.push_back(k);
    fs.push_back(f1);
    const size_t m = fs.size();
    const float it = std::min(inset / std::max(s.z1 - s.z0, 1e-6f), (t1 - t0) * 0.4f), in = std::min(inset / s.Step((t0 + t1) * 0.5f, f0), (f1 - f0) * 0.4f);
    const float sink = h * 0.2f + line->base * 2e-3f;
    std::vector<uint32_t> foot[2], top[2];
    for (int e = 0; e < 2; ++e)
      for (size_t k = 0; k < m; ++k) {
        const float t = e ? t1 : t0, f = fs[k], ft = k == 0 ? std::min(f0 + in, fs[1]) : k + 1 == m ? std::max(f1 - in, fs[m - 2]) : f;
        const Vec3 n = s.Out(t, f);
        foot[e].push_back(Add(s.On(t, f) - n * sink)), top[e].push_back(Add(s.On(e ? t1 - it : t0 + it, ft) + n * h));
      }
    for (size_t k = 0; k + 1 < m; ++k) {
      Quad(top[0][k], top[0][k + 1], top[1][k + 1], top[1][k], role);
      Quad(foot[0][k], foot[0][k + 1], top[0][k + 1], top[0][k], role), Quad(foot[1][k + 1], foot[1][k], top[1][k], top[1][k + 1], role);
    }
    Quad(foot[1][0], foot[0][0], top[0][0], top[1][0], role), Quad(foot[0][m - 1], foot[1][m - 1], top[1][m - 1], top[0][m - 1], role);
  }
  // An opening at z that faces back (way 1, a nozzle's) or ahead (-1, an intake's): its rim from `outer` in to `lip`, its wall to `floor`
  // lying `deep` inside, and its floor.
  void Mouth(const Loop& outer, const Loop& lip, const Loop& floor, float z, float deep, float rake, float high, int rim, int wall, int bed, int way) const {
    const std::vector<uint32_t> o = Ring(outer, z, rake, high), l = Ring(lip, z, rake, high), f = Ring(floor, z - static_cast<float>(way) * deep);
    if (way > 0) Band(o, l, rim), Band(l, f, wall);
    else Band(l, o, rim), Band(f, l, wall);
    Cap(f, {0, floor.cy, z - static_cast<float>(way) * deep}, bed, way < 0);
  }
  void Cone(Vec3 foot, float rx, float ry, float tip, int per, int role) const {
    const std::vector<uint32_t> ring = Ring(RingOf(true, rx, ry, 0, per, foot.y), foot.z);
    const uint32_t t = Add({foot.x, foot.y, tip});
    for (size_t i = 0, n = ring.size(); i < n; ++i) tip > foot.z ? Face(ring[i], ring[(i + 1) % n], t, role) : Face(ring[(i + 1) % n], ring[i], t, role);
  }
  // What a jet's nozzle shows deep inside: a flame holder ring on spokes, the glow round a tail cone.
  void Holder(Vec3 c, float r, float deep, int per, const ThrusterTones& t) const {
    Ringed(RingOf(true, r * 0.47f, r * 0.47f, 0, per, c.y), RingOf(true, r * 0.37f, r * 0.37f, 0, per, c.y), c.z + r * 0.04f, c.z + r * 0.13f, t.trim);
    for (int k = 0; k < 6; ++k) {
      const float a = 2 * kPi * static_cast<float>(k) / 6, z = c.z + r * 0.08f;
      auto at = [&](float far, float by) { return Add({far * std::cos(a + by), c.y + far * std::sin(a + by), z}); };
      Quad(at(r * 0.45f, -0.1f), at(r * 0.95f, -0.06f), at(r * 0.95f, 0.06f), at(r * 0.45f, 0.1f), t.own);
    }
    Band(Ring(RingOf(true, r * 0.36f, r * 0.36f, 0, per, c.y), c.z + r * 0.02f), Ring(RingOf(true, r * 0.2f, r * 0.2f, 0, per, c.y), c.z + r * 0.02f), t.glow);
    Cone(c, r * 0.21f, r * 0.21f, c.z + deep * 0.55f, per, t.dark);
  }
};

bool Glows(const ThrusterSection& s) { return s.face == "glow" || s.face == "holder" || s.face == "vanes" || s.lit > 0.5f || (s.face.empty() && (s.shape == "petals" || s.shape == "ducts")); }

}  // namespace

bool NozzleEnd(const ThrusterSection& s) { return s.shape == "nozzle" || s.shape == "petals" || s.shape == "claws" || s.shape == "ducts"; }

float ThrusterLength(const ThrusterShape& shape) {
  float all = 0;
  for (const ThrusterSection& s : shape.sections) all += s.length;
  return all;
}

float ThrusterWidest(const ThrusterShape& shape) {
  float widest = 0;
  for (const ThrusterSection& s : shape.sections) widest = std::max({widest, s.wide, s.wideEnd});
  return widest;
}

bool ReadThrusterSection(const JsonValue& v, ThrusterSection* s, std::string* why) {
  if (v.kind != JsonValue::Object) return *why = "it is an object: {\"shape\": \"casing\", \"length\": 1.2}", false;
  for (const auto& m : v.members) {
    const bool known = std::any_of(kValues.begin(), kValues.end(), [&](const auto& k) { return m.first == k.name; }) || std::any_of(kWords.begin(), kWords.end(), [&](const auto& k) { return m.first == k.name; });
    if (!known) return *why = "there is no \"" + m.first + "\"; there are: shape, form, form_end, tone, trim, inside, face, length, wide, high, wide_end, high_end, corner, count, depth, raise, open, rake, lit", false;
  }
  ReadShape(v, kValues, kWords, s);
  if (std::find(std::begin(kShapes), std::end(kShapes), s->shape) == std::end(kShapes)) return *why = "shape is intake, casing, collar, light, fins, vents, cowl, nozzle, petals, claws or ducts", false;
  for (const std::string* form : {&s->form, &s->formEnd})
    if (!form->empty() && *form != "round" && *form != "box" && *form != "octagon") return *why = "form is round, box or octagon", false;
  if (!s->face.empty() && std::find(std::begin(kFaces), std::end(kFaces), s->face) == std::end(kFaces)) return *why = "face is dark, glow, fan, grille, cone (an intake's), vanes or holder (a nozzle's)", false;
  return true;
}

// [flames]
namespace {
const std::vector<ShapeValue<ThrusterFlame>> kFlameValues = {{"length", &ThrusterFlame::length, 0, 60},   {"width", &ThrusterFlame::width, 0, 5},   {"shock", &ThrusterFlame::shock, -1, 1}, {"flicker", &ThrusterFlame::flicker, -1, 4},
                                                             {"haze", &ThrusterFlame::haze, -1, 4},       {"light", &ThrusterFlame::light, -1, 4}, {"idle", &ThrusterFlame::idle, -1, 1},   {"bright", &ThrusterFlame::bright, -1, 4}};
const std::vector<ShapeWord<ThrusterFlame>> kFlameWords = {{"preset", &ThrusterFlame::preset}, {"core", &ThrusterFlame::core}, {"edge", &ThrusterFlame::edge}, {"tip", &ThrusterFlame::tip}};
struct NamedFlame {
  const char* name;
  FlameLook look;
};
const NamedFlame kFlames[] = {
    // (blue-white, an orange end, two faint shock diamonds; short and pale for lift; red-orange and short; a red glow; the others by their factions' lights)
    {"uef_jet", {{0.9f, 0.95f, 1}, {0.4f, 0.65f, 1}, {1, 0.6f, 0.3f}, 6, 1, 0.5f, 1, 1, 1, 0.35f, 1}},
    {"uef_lift", {{0.88f, 0.94f, 1}, {0.55f, 0.78f, 1}, {0.5f, 0.65f, 1}, 2, 1.15f, 0, 1, 1.2f, 1, 0.6f, 0.9f}},
    {"cybran_jet", {{1, 0.82f, 0.62f}, {1, 0.38f, 0.16f}, {0.6f, 0.1f, 0.06f}, 4, 1, 0, 1.3f, 1.2f, 1, 0.35f, 1}},
    {"cybran_lift", {{1, 0.7f, 0.5f}, {1, 0.3f, 0.12f}, {0.65f, 0.08f, 0.05f}, 1.3f, 1.15f, 0, 1.3f, 1.8f, 1, 0.6f, 0.9f}},
    {"aeon_jet", {{0.92f, 1, 0.96f}, {0.4f, 0.95f, 0.75f}, {0.3f, 0.7f, 0.95f}, 5, 1, 0, 0.8f, 1, 1, 0.35f, 1}},
    {"seraphim_jet", {{1, 1, 0.95f}, {0.45f, 0.82f, 1}, {0.95f, 0.75f, 0.35f}, 5, 1, 0, 0.8f, 1, 1, 0.35f, 1}},
};
}  // namespace

bool FlameColour(const std::string& text, float color[3]) {
  if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
  for (size_t i = 0; i < 3; ++i) color[i] = static_cast<float>(std::stoi(text.substr(1 + i * 2, 2), nullptr, 16)) / 255;
  return true;
}

const std::vector<std::string>& FlamePresets() {
  static const std::vector<std::string> all = [] {
    std::vector<std::string> out{"own"};
    for (const NamedFlame& f : kFlames) out.push_back(f.name);
    return out;
  }();
  return all;
}

bool FlamePreset(const std::string& name, FlameLook* out) {
  for (const NamedFlame& f : kFlames)
    if (name == f.name) return *out = f.look, true;
  if (name == "own") return *out = kFlames[0].look, true;
  return false;
}

bool ReadFlame(const JsonValue& v, ThrusterFlame* f, std::string* why) {
  ThrusterFlame now = *f;
  if (v.kind == JsonValue::String) now = ThrusterFlame(), now.preset = v.text;
  else if (v.kind == JsonValue::Object) {
    for (const auto& m : v.members) {
      const bool known = std::any_of(kFlameValues.begin(), kFlameValues.end(), [&](const auto& k) { return m.first == k.name; }) || std::any_of(kFlameWords.begin(), kFlameWords.end(), [&](const auto& k) { return m.first == k.name; });
      if (!known) return *why = "a flame has no \"" + m.first + "\"; there are: preset, core, edge, tip, length, width, shock, flicker, haze, light, idle, bright", false;
    }
    ReadShape(v, kFlameValues, kFlameWords, &now);
  } else return *why = "flame is a preset's name or its values", false;
  FlameLook look;
  if (!now.preset.empty() && !FlamePreset(now.preset, &look)) {
    std::string all;
    for (const std::string& n : FlamePresets()) all += (all.empty() ? "" : ", ") + n;
    return *why = "there is no flame \"" + now.preset + "\"; there are: " + all, false;
  }
  float c[3];
  for (const std::string* colour : {&now.core, &now.edge, &now.tip})
    if (!colour->empty() && !FlameColour(*colour, c)) return *why = "a flame's core, edge and tip are colours #rrggbb", false;
  *f = now;
  return true;
}

std::string FlameJson(const ThrusterFlame& f) { return ShapeJson(f, kFlameValues, kFlameWords); }

float NozzleWide(const ThrusterShape& shape) {
  if (shape.sections.empty()) return 1;
  const ThrusterSection& s = shape.sections.back();
  return s.wideEnd > 0 ? s.wideEnd : s.shape == "petals" ? s.wide * (0.62f + 0.33f * s.open) : s.wide;
}

bool ReadThruster(const JsonValue& v, ThrusterShape* shape, std::string* why) {
  if (v["sections"].kind == JsonValue::Array) {
    if (v["sections"].items.empty() || v["sections"].items.size() > 24) return *why = "an engine has 1 to 24 sections", false;
    std::vector<ThrusterSection> all;
    for (const JsonValue& one : v["sections"].items) {
      ThrusterSection s;
      if (!ReadThrusterSection(one, &s, why)) return *why = "section " + std::to_string(all.size() + 1) + ": " + *why, false;
      all.push_back(std::move(s));
    }
    shape->sections = std::move(all);
  }
  shape->anchor = v["anchor"].kind == JsonValue::Null ? shape->anchor : v["anchor"].StringOr("");
  if (v["flame"].kind != JsonValue::Null && !ReadFlame(v["flame"], &shape->flame, why)) return false;
  shape->heat = std::clamp(static_cast<float>(v["heat"].NumberOr(shape->heat)), 0.0f, 1.0f);
  if (shape->anchor == "nozzle") shape->anchor.clear();
  if (!shape->anchor.empty() && shape->anchor != "middle" && shape->anchor != "intake") return *why = "anchor is nozzle, middle or intake", false;
  return true;
}

std::string ThrusterSectionJson(const ThrusterSection& s) { return ShapeJson(s, kValues, kWords); }

std::string ThrusterJson(const ThrusterShape& shape) {
  std::string all;
  for (const ThrusterSection& s : shape.sections) all += (all.empty() ? "" : ",") + ThrusterSectionJson(s);
  char heat[32];
  std::snprintf(heat, sizeof heat, "%.4g", static_cast<double>(shape.heat));
  return "{\"anchor\":" + Quoted(shape.anchor.empty() ? "nozzle" : shape.anchor) + ",\"flame\":" + FlameJson(shape.flame) + ",\"heat\":" + heat + ",\"sections\":[" + all + "]}";
}

void AddThruster(const ThrusterShape& shape, const std::vector<ThrusterTones>& tones, const ThrusterLine& line, int level, RawPart* raw, std::vector<float>* ends) {
  if (shape.sections.empty()) return;
  const float b = line.base;
  float stretch = 0, kept = 0;
  for (const ThrusterSection& s : shape.sections) (Long(s) ? stretch : kept) += s.length;
  float grow = 1, keep = 1;
  if (line.length > 0 && stretch > 0) grow = std::max((line.length / b - kept) / stretch, 0.15f);
  else if (line.length > 0) keep = line.length / b / std::max(kept, 1e-4f);
  const Maker m{raw, &line};
  const int per = level >= 2 ? 1 : level == 1 || line.detail < 0.85f ? 2 : 3;
  const bool fine = level == 0;
  float z = 0;
  std::string form = "round";
  if (ends) ends->assign(1, 0);
  for (size_t i = 0; i < shape.sections.size(); ++i) {
    const ThrusterSection& s = shape.sections[i];
    const ThrusterTones& t = tones[i];
    const float length = s.length * b * (Long(s) ? grow : keep), z0 = z, z1 = z + length;
    const bool petals = s.shape == "petals";
    const std::string f0 = petals ? "round" : s.form.empty() ? form : s.form, f1 = petals ? "round" : s.formEnd.empty() ? f0 : s.formEnd;
    const float hw0 = s.wide * b * 0.5f, hh0 = (s.high > 0 ? s.high : s.wide) * b * 0.5f;
    const float hw1 = s.wideEnd > 0 ? s.wideEnd * b * 0.5f : petals ? hw0 * (0.62f + 0.33f * s.open) : hw0, hh1 = s.highEnd > 0 ? s.highEnd * b * 0.5f : hh0 * hw1 / hw0;
    auto loop = [&](const std::string& f, float hw, float hh, float cy = 0.0f) {
      const float small = std::min(hw, hh);
      return RingOf(Round(f), hw, hh, f == "octagon" ? small * 0.5858f : small * std::clamp(s.corner, 0.02f, 0.95f), per, cy);
    };
    const Loop A = loop(f0, hw0, hh0), B = loop(f1, hw1, hh1);
    const Span span{A, B, z0, z1};
    const float count = static_cast<float>(A.p.size());
    const int n = static_cast<int>(s.count);
    form = f1, z = z1;
    if (ends) ends->push_back(z);
    // its body, its two rims cut
    auto core = [&](int role) {
      const float e = std::min(0.03f * b, length * 0.2f);
      m.Tube({{z0, Grown(A, -e)}, {z0 + e, A}, {z1 - e, B}, {z1, Grown(B, -e)}}, role, true, true);
    };
    // a raised band round it
    auto band = [&](float from, float to, float by, int role) {
      const Loop la = Mixed(A, B, (from - z0) / length), lb = Mixed(A, B, (to - z0) / length);
      const float e = std::min(by, (to - from) * 0.3f);
      m.Tube({{from, Grown(la, -0.01f * b)}, {from + e, Grown(la, by)}, {to - e, Grown(lb, by)}, {to, Grown(lb, -0.01f * b)}}, role, false, false);
    };
    if (level >= 2) {
      m.Tube({{z0, A}, {z1, B}}, t.own, true, false);
      m.Cap(m.Ring(B, z1), {0, 0, z1}, NozzleEnd(s) ? (Glows(s) ? t.glow : t.dark) : t.own, false);
    } else if (s.shape == "casing") {
      core(t.own);
      for (int k = 0; k < n; ++k) {
        const float at = z0 + length * (static_cast<float>(k) + 0.5f) / static_cast<float>(n), w = std::min(length / static_cast<float>(n) * 0.22f, 0.12f * b);
        band(at - w, at + w, s.raise > 0 ? s.raise * b : 0.035f * b, t.trim);
      }
    } else if (s.shape == "collar" || s.shape == "light") {
      // a light lies sunk between two collars: they are its housing
      const bool light = s.shape == "light";
      const int blocks = light ? 2 : std::max(n, 1);
      const float between = light ? 1.2f : 0.6f, each = length / (static_cast<float>(blocks) + between * static_cast<float>(blocks - 1));
      float at = z0;
      for (int k = 0; k < blocks; ++k) {
        const Loop la = Mixed(A, B, (at - z0) / length), lb = Mixed(A, B, (at + each - z0) / length);
        const float e = std::min(0.025f * b, each * 0.3f);
        m.Tube({{at, Grown(la, -e)}, {at + e, la}, {at + each - e, lb}, {at + each, Grown(lb, -e)}}, t.own, k == 0, k + 1 == blocks);
        at += each;
        if (k + 1 == blocks) break;
        const float sunk = light ? 0.05f * std::min(hw0, hh0) * 2 : s.raise > 0 ? s.raise * b : 0.05f * b;
        m.Tube({{at, Grown(lb, -sunk)}, {at + each * between, Grown(Mixed(A, B, (at + each * between - z0) / length), -sunk)}}, light ? t.glow : t.dark, false, false);
        at += each * between;
      }
    } else if (s.shape == "fins") {
      core(t.own);
      const int fins = n ? n : 12;
      const float h = s.depth > 0 ? s.depth * b : 0.09f * b, w = 0.012f * b, lean = std::min(h * 0.9f, length * 0.3f);
      for (int k = 0; k < fins; ++k) {
        const float f = count * (static_cast<float>(k) + 0.5f) / static_cast<float>(fins);
        const Vec3 p0 = span.On(0.06f, f), p1 = span.On(0.94f, f), out = Normalize(span.Out(0.06f, f) + span.Out(0.94f, f)), along{0, 0, 1}, side = Normalize(Cross(along, out)), down = out * (0.01f * b);
        m.Hexa({p0 - side * w - down, p0 + side * w - down, p1 + side * w - down, p1 - side * w - down},
               {p0 + along * lean - side * (w * 0.5f) + out * h, p0 + along * lean + side * (w * 0.5f) + out * h, p1 - along * (lean * 0.45f) + side * (w * 0.5f) + out * h, p1 - along * (lean * 0.45f) - side * (w * 0.5f) + out * h}, t.trim);
      }
    } else if (s.shape == "vents") {
      core(t.own);
      const int vents = n ? n : 4;
      const float wide = Round(f0) ? count / static_cast<float>(vents) * 0.3f : std::min(count / static_cast<float>(vents) * 0.3f, static_cast<float>(per) * 0.42f);
      for (int k = 0; k < vents; ++k) {
        const float f = static_cast<float>(per) * 0.5f + static_cast<float>(k) * count / static_cast<float>(vents);
        m.Patch(span, 0.18f, 0.82f, f - wide, f + wide, 0.004f * b, 0, s.lit > 0.5f ? t.glow : t.dark);
        for (int j = 0; j < 4 && fine; ++j) m.Patch(span, 0.22f + 0.15f * static_cast<float>(j), 0.29f + 0.15f * static_cast<float>(j), f - wide * 0.9f, f + wide * 0.9f, 0.02f * b, 0.004f * b, t.trim);
      }
    } else if (s.shape == "cowl") {
      core(t.own);
      const float cut = s.depth > 0 ? std::clamp(s.depth / s.length, 0.1f, 1.0f) : 0.8f, q = static_cast<float>(per);
      m.Patch(span, 0, cut, q * 0.2f, q * 4.8f, s.raise > 0 ? s.raise * b : 0.05f * b, 0.012f * b, t.trim);
    } else if (s.shape == "intake") {
      const float rake = s.rake * b, deep = std::min(s.depth > 0 ? s.depth * b : length * 0.55f, length * 0.9f), neck = z0 + std::min(length * 0.25f, 0.2f * b);
      const Loop front = Scaled(A, 0.95f), lip = Scaled(A, 0.95f * 0.86f), floor = Scaled(Mixed(A, B, deep / length), 0.74f);
      const std::vector<uint32_t> shoulder = m.Ring(A, neck), end = m.Ring(B, z1);
      m.Band(m.Ring(front, z0, rake, hh0 * 0.95f), shoulder, t.own), m.Band(shoulder, end, t.own), m.Cap(end, {0, 0, z1}, t.own, false);
      m.Mouth(front, lip, floor, z0, deep, rake, hh0 * 0.95f, t.trim, t.inside, t.inside, -1);
      const Flat2 well = HalfOf(floor), mouth = HalfOf(lip);
      const Vec3 c{0, 0, z0 + deep};
      const float r = std::min(well.x, well.y);
      if (s.face == "fan") {
        m.Cone(c, r * 0.3f, r * 0.3f, c.z - deep * 0.7f, per, t.own);
        const int blades = n ? n : 9;
        for (int k = 0; k < blades && fine; ++k) {
          const float a = 2 * kPi * static_cast<float>(k) / static_cast<float>(blades), by = kPi / static_cast<float>(blades) * 0.7f;
          auto at = [&](float far, float turn, float back) { return m.Add({far * std::cos(a + turn), far * std::sin(a + turn), c.z - deep * back}); };
          const uint32_t q[4] = {at(r * 0.28f, -by, 0.04f), at(r * 0.28f, by, 0.32f), at(r * 0.97f, by + 0.2f, 0.32f), at(r * 0.97f, -by + 0.2f, 0.04f)};
          m.Quad(q[0], q[1], q[2], q[3], t.trim), m.Quad(q[3], q[2], q[1], q[0], t.trim);
        }
      } else if (s.face == "grille") {
        const int bars = n ? n : 5;
        const float cut = Round(f0) ? 0 : std::min(hw0, hh0) * (f0 == "octagon" ? 0.5858f : s.corner) * 0.95f * 0.86f;
        for (int k = 0; k < bars; ++k) {
          const float x = -mouth.x + 2 * mouth.x * (static_cast<float>(k) + 1) / static_cast<float>(bars + 1);
          const float high = Round(f0) ? mouth.y * std::sqrt(std::max(1 - x * x / (mouth.x * mouth.x), 0.0f)) * 0.97f : mouth.y - std::max(std::fabs(x) - (mouth.x - cut), 0.0f);
          m.Box({x - mouth.x * 0.05f, -high, z0 + 0.02f * b}, {x + mouth.x * 0.05f, high, z0 + 0.02f * b + std::min(0.12f * b, deep * 0.5f)}, t.trim);
        }
      } else if (s.face == "cone") {
        m.Cone(c, r * 0.62f, r * 0.62f, z0 - length * 0.25f, per, t.trim);
      }
      if (s.lit > 0.5f || s.face == "glow") m.Box({-well.x * 0.6f, -well.y * 0.82f, c.z - 0.012f * b}, {well.x * 0.6f, -well.y * 0.6f, c.z}, t.glow);
    } else if (s.shape == "nozzle" || s.shape == "claws") {
      const bool claws = s.shape == "claws";
      const float deep = std::min(!claws && s.depth > 0 ? s.depth * b : length * 0.6f, length * 0.92f);
      const Loop lip = Scaled(B, 0.88f), floor = Scaled(Mixed(A, B, 1 - deep / length), 0.8f);
      const std::vector<uint32_t> start = m.Ring(A, z0);
      m.Cap(start, {0, 0, z0}, t.own, true), m.Band(start, m.Ring(B, z1), t.own);
      m.Mouth(B, lip, floor, z1, deep, 0, 1, t.trim, t.inside, s.face == "glow" ? t.glow : t.inside, 1);
      const Flat2 well = HalfOf(floor);
      const Vec3 c{0, 0, z1 - deep};
      if (s.face == "vanes" && fine) {
        const int vanes = !claws && n ? n : 3;
        for (int k = 0; k < vanes; ++k) {
          const float x = -well.x + 2 * well.x * (static_cast<float>(k) + 1) / static_cast<float>(vanes + 1);
          const float high = (Round(f1) ? well.y * std::sqrt(std::max(1 - x * x / (well.x * well.x), 0.0f)) : well.y) * 0.9f;
          m.Box({x - well.x * 0.04f, -high, c.z}, {x + well.x * 0.04f, high, c.z + deep * 0.55f}, t.trim);
        }
      }
      if (s.face == "vanes") m.Box({-well.x * 0.6f, -well.y * 0.25f, c.z}, {well.x * 0.6f, well.y * 0.25f, c.z + 0.006f * b}, t.glow);
      if (s.face == "holder") m.Holder(c, std::min(well.x, well.y), deep, per, t);
      const int blades = claws ? (n ? n : 6) : 0;
      const float over = s.depth > 0 ? s.depth * b : length * 0.5f, curl = s.open * 0.6f;
      for (int k = 0; k < blades; ++k) {
        const float f = count * (static_cast<float>(k) + 0.5f) / static_cast<float>(blades), girth = count * span.Step(0.5f, f) / static_cast<float>(blades);
        const Vec3 along{0, 0, 1};
        auto cut = [&](Vec3 p, Vec3 out, float wide, float thick) {
          const Vec3 side = Normalize(Cross(along, out)), down = out * (0.012f * b);
          return std::vector<uint32_t>{m.Add(p + out * thick + side * wide), m.Add(p - down + side * wide), m.Add(p - down - side * wide), m.Add(p + out * thick - side * wide)};
        };
        const Vec3 end = span.On(1, f), out = span.Out(1, f);
        const std::vector<uint32_t> root = cut(span.On(0.08f, f), span.Out(0.08f, f), girth * 0.3f, 0.1f * b), mid = cut(span.On(0.85f, f), span.Out(0.85f, f), girth * 0.21f, 0.07f * b);
        const std::vector<uint32_t> tip = cut({end.x * (1 - curl), end.y * (1 - curl), z1 + over}, out, 0.012f * b, 0.015f * b);
        m.Band(root, mid, t.trim), m.Band(mid, tip, t.trim);
        m.Quad(root[3], root[2], root[1], root[0], t.trim), m.Quad(tip[0], tip[1], tip[2], tip[3], t.trim);
      }
    } else if (petals) {
      const Loop shell0 = Scaled(A, 0.97f), shell1 = Scaled(B, 0.97f), lip = Scaled(B, 0.86f), throat = Scaled(B, 0.76f), floor = Scaled(Mixed(A, B, 0.4f), 0.7f);
      const std::vector<uint32_t> start = m.Ring(shell0, z0), end = m.Ring(shell1, z1), rim = m.Ring(lip, z1), waist = m.Ring(throat, z1 - length * 0.3f), bed = m.Ring(floor, z1 - length * 0.62f);
      m.Cap(start, {0, 0, z0}, t.dark, true), m.Band(start, end, t.dark), m.Band(end, rim, t.dark), m.Band(rim, waist, t.inside), m.Band(waist, bed, t.inside);
      m.Cap(bed, {0, 0, z1 - length * 0.62f}, s.face == "glow" ? t.glow : t.inside, false);
      if (s.face.empty() || s.face == "holder") m.Holder({0, 0, z1 - length * 0.62f}, std::min(HalfOf(floor).x, HalfOf(floor).y), length * 0.62f, per, t);
      const int plates = n ? n : 14;
      for (int k = 0; k < plates; ++k) {
        const float from = count * (static_cast<float>(k) + 0.1f) / static_cast<float>(plates), to = count * (static_cast<float>(k) + 0.9f) / static_cast<float>(plates);
        const bool odd = k % 2;
        const float h = odd ? 0.03f * b : 0.048f * b;
        m.Patch(span, 0.05f, odd ? 0.97f : 0.84f, from, to, h, 0.008f * b, odd ? t.own : t.trim);
        if (fine) m.Patch(span, 0.07f, 0.19f, from + (to - from) * 0.18f, to - (to - from) * 0.18f, h + 0.016f * b, 0.003f * b, t.dark);  // (its hinge)
      }
      m.Ringed(Scaled(B, 1.05f), Scaled(B, 0.85f), z1 - length * 0.035f, z1 + length * 0.02f, t.trim);
    } else if (s.shape == "ducts") {
      const int ducts = std::clamp(n ? n : 3, 1, 8);
      const float step = (s.rake != 0 ? s.rake : 0.05f) * b;
      m.Tube({{z0, Grown(A, -0.07f * b)}, {z1 - length * 0.3f, Grown(Mixed(A, B, 0.7f), -0.07f * b)}}, t.dark, true, true);
      for (int k = 0; k < ducts; ++k) {
        const float high = hh0 / static_cast<float>(ducts) * 0.9f, cy = -hh0 + (2 * static_cast<float>(k) + 1) * hh0 / static_cast<float>(ducts);
        const float end = z1 - step * static_cast<float>(ducts - 1 - k), tip = std::min(length * 0.22f, high * 2.5f), from = end - tip, wall = high * 0.22f, deep = tip * 0.9f;
        const Loop body = RingOf(false, hw0, high, high * 0.25f, per, cy), mouth = RingOf(false, hw0 * 0.96f, high * 0.94f, high * 0.23f, per, cy);
        const Loop inner = RingOf(false, hw0 * 0.96f - wall, high * 0.94f - wall, high * 0.08f, per, cy);
        const std::vector<uint32_t> neck = m.Ring(body, from);
        m.Tube({{z0, body}, {from, body}}, t.own, true, false), m.Band(neck, m.Ring(mouth, end), t.trim);
        m.Mouth(mouth, inner, inner, end, deep, 0, 1, t.trim, t.inside, t.inside, 1);
        if (s.face != "dark") m.Box({-hw0 * 0.6f, cy - high * 0.3f, end - deep}, {hw0 * 0.6f, cy + high * 0.3f, end - deep + 0.006f * b}, t.glow);
        for (float x : {-0.4f, 0.0f, 0.4f})
          if (fine) m.Box({hw0 * (x - 0.02f), cy - (high * 0.94f - wall), end - deep}, {hw0 * (x + 0.02f), cy + (high * 0.94f - wall), end - tip * 0.4f}, t.own);
        for (float at : {0.3f, 0.72f}) {
          if (!fine) break;
          const float zc = z0 + (from - z0) * at, w = std::min(0.035f * b, (from - z0) * 0.08f);
          m.Tube({{zc - w, Grown(body, -0.004f * b)}, {zc - w * 0.6f, Grown(body, 0.012f * b)}, {zc + w * 0.6f, Grown(body, 0.012f * b)}, {zc + w, Grown(body, -0.004f * b)}}, t.trim, false, false);
        }
      }
    }
  }
}

std::vector<ThrusterPreset> OwnThrusters(const std::string& kit) {
  using S = ThrusterSection;
  std::vector<ThrusterPreset> out;
  auto add = [&out](const char* name, const char* title, std::vector<S> sections, float heat) {
    ThrusterPreset p;
    p.name = name, p.title = title, p.shape.sections = std::move(sections), p.shape.heat = heat;
    out.push_back(std::move(p));
  };
  if (kit == "cybran") {
    add("thruster_claw", "Engine, clawed nozzle",
        {S{.shape = "intake", .form = "octagon", .face = "grille", .length = 0.5f, .rake = 0.12f, .lit = 1},
         S{.shape = "casing", .tone = "dark", .length = 0.08f, .wide = 0.88f},
         S{.shape = "casing", .length = 0.9f, .count = 3},
         S{.shape = "vents", .length = 0.55f, .count = 4, .lit = 1},
         S{.shape = "cowl", .length = 0.5f},
         S{.shape = "collar", .tone = "frame", .length = 0.14f, .wide = 1.1f},
         S{.shape = "claws", .face = "glow", .length = 0.55f, .wide = 0.94f, .wideEnd = 0.84f, .count = 6, .depth = 0.3f}},
        0.4f);
    add("thruster_ducts", "Engine, three flat ducts",
        {S{.shape = "intake", .form = "box", .face = "grille", .length = 0.5f, .high = 1.2f, .corner = 0.3f, .rake = 0.14f, .lit = 1},
         S{.shape = "casing", .tone = "dark", .length = 0.08f, .wide = 0.88f, .high = 1.08f},
         S{.shape = "casing", .tone = "armor", .length = 1.0f, .high = 1.2f, .count = 3},
         S{.shape = "vents", .length = 0.55f, .high = 1.2f, .count = 4, .lit = 1},
         S{.shape = "collar", .tone = "frame", .length = 0.16f, .wide = 1.1f, .high = 1.32f},
         S{.shape = "ducts", .length = 1.15f, .high = 1.2f, .count = 3}},
        0.3f);
    add("thruster_jet", "Engine, box body and a round jet nozzle",
        {S{.shape = "intake", .form = "box", .face = "grille", .length = 0.5f, .high = 1.2f, .corner = 0.3f, .rake = 0.14f, .lit = 1},
         S{.shape = "casing", .tone = "dark", .length = 0.08f, .wide = 0.88f, .high = 1.08f},
         S{.shape = "casing", .tone = "armor", .length = 1.0f, .high = 1.2f, .count = 3},
         S{.shape = "vents", .length = 0.5f, .high = 1.2f, .count = 4, .lit = 1},
         S{.shape = "collar", .tone = "frame", .length = 0.16f, .wide = 1.1f, .high = 1.32f},
         S{.shape = "casing", .formEnd = "round", .length = 0.3f, .high = 1.2f, .wideEnd = 1.0f, .highEnd = 1.0f},
         S{.shape = "collar", .tone = "frame", .length = 0.12f, .wide = 1.06f},
         S{.shape = "petals", .length = 0.85f, .wide = 1.0f, .count = 14}},
        0.45f);
    add("thruster_vtol", "Lift nozzle",
        {S{.shape = "collar", .form = "octagon", .tone = "frame", .length = 0.18f, .wide = 1.1f},
         S{.shape = "vents", .length = 0.35f, .count = 4, .lit = 1},
         S{.shape = "nozzle", .face = "glow", .length = 0.45f, .wideEnd = 0.9f}},
        0.4f);
    return out;
  }
  const char* band = kit == "uef" ? "team" : "";
  add("thruster_jet", "Jet engine",
      {S{.shape = "intake", .face = "fan", .length = 0.45f, .count = 9},
       S{.shape = "casing", .length = 1.1f, .count = 2},
       S{.shape = "collar", .tone = "frame", .length = 0.12f, .wide = 1.08f},
       S{.shape = "casing", .tone = band, .length = 0.3f},
       S{.shape = "collar", .tone = "frame", .length = 0.12f, .wide = 1.08f},
       S{.shape = "fins", .length = 0.4f, .wide = 0.96f, .count = 16, .depth = 0.05f},
       S{.shape = "petals", .length = 0.8f, .count = 14}},
      0.4f);
  add("thruster_jet_box", "Jet engine, box body",
      {S{.shape = "intake", .form = "box", .face = "grille", .length = 0.45f, .corner = 0.25f, .count = 5},
       S{.shape = "casing", .length = 1.1f, .count = 2},
       S{.shape = "vents", .length = 0.45f, .count = 2},
       S{.shape = "collar", .tone = "frame", .length = 0.14f, .wide = 1.08f},
       S{.shape = "casing", .formEnd = "round", .tone = band, .length = 0.35f, .wideEnd = 0.96f},
       S{.shape = "light", .length = 0.16f, .wide = 1.02f},
       S{.shape = "petals", .length = 0.8f, .wide = 0.96f, .count = 14}},
      0.4f);
  add("thruster_nozzle", "Jet nozzle alone",
      {S{.shape = "collar", .tone = "frame", .length = 0.14f, .wide = 1.08f}, S{.shape = "petals", .length = 0.8f, .count = 14}}, 0.4f);
  add("thruster_vtol", "Lift nozzle",
      {S{.shape = "collar", .tone = "frame", .length = 0.16f, .wide = 1.1f},
       S{.shape = "casing", .length = 0.3f, .count = 1},
       S{.shape = "nozzle", .face = "vanes", .length = 0.45f, .wideEnd = 1.12f}},
      0.35f);
  return out;
}

}  // namespace maptool
