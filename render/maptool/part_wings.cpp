// [wings] part_wings.h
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

constexpr float kDegree = 3.14159265f / 180;
const char* const kPlans[] = {"straight", "trapezoid", "swept", "delta", "forward", "crescent", "blade"};
const float kPlanValues[][3] = {{1, 0, 0}, {0.6f, 10, 0}, {0.45f, 35, 0}, {0.06f, 55, 0}, {0.55f, -22, 0}, {0.3f, 30, 1}, {0.12f, -25, 2}};  // taper, sweep, curve
const std::vector<ShapeValue<WingShape>> kValues = {
    {"span", &WingShape::span, 0, 200},        {"chord", &WingShape::chord, 0, 200},      {"taper", &WingShape::taper, 0.02f, 3},   {"sweep", &WingShape::sweep, -70, 75},
    {"curve", &WingShape::curve, -3, 3},       {"thick", &WingShape::thick, 0.01f, 0.6f}, {"thick_tip", &WingShape::thickTip, 0, 0.6f}, {"crown", &WingShape::crown, 0.15f, 0.7f},
    {"dihedral", &WingShape::dihedral, -90, 90}, {"twist", &WingShape::twist, -30, 30},   {"pitch", &WingShape::pitch, -45, 45},    {"fold", &WingShape::fold, 0, 0.95f},
    {"fold_angle", &WingShape::foldAngle, -80, 80}, {"lead", &WingShape::lead, 0, 0.4f},  {"trail", &WingShape::trail, 0, 0.4f},    {"field", &WingShape::field, 0, 0.3f},
    {"lines", &WingShape::lines, 0, 3},        {"along", &WingShape::along, 0, 8},        {"across", &WingShape::across, 0, 12},    {"rivets", &WingShape::rivets, 0, 1},
    {"flap", &WingShape::flap, 0, 0.8f},       {"aileron", &WingShape::aileron, 0, 0.8f}, {"surface", &WingShape::surface, 0.08f, 0.5f}, {"belly", &WingShape::belly, 0, 1},
    {"sink", &WingShape::sink, 0, 0.5f},     {"steps", &WingShape::steps, 0, 6},       {"teeth", &WingShape::teeth, 0, 6},     {"tooth", &WingShape::tooth, 0.05f, 0.7f},
    {"field_cut", &WingShape::fieldCut, 0, 0.2f}, {"aspect", &WingShape::aspect, 0, 8},     {"split", &WingShape::split, 0, 0.9f},  {"circuit", &WingShape::circuit, 0, 6},
    {"slits", &WingShape::slits, 0, 16},       {"lamps", &WingShape::lamps, 0, 6},        {"blades", &WingShape::blades, 0, 3}};
const std::vector<ShapeWord<WingShape>> kWords = {{"plan", &WingShape::plan},          {"edge", &WingShape::edge},           {"tip", &WingShape::tip},
                                                  {"root", &WingShape::root},          {"tone", &WingShape::tone},           {"trim", &WingShape::trim},
                                                  {"lead_tone", &WingShape::leadTone}, {"trail_tone", &WingShape::trailTone}, {"field_tone", &WingShape::fieldTone}};
const char kAll[] = "plan, edge, tip, root, tone, trim, lead_tone, trail_tone, field_tone, span, chord, taper, sweep, curve, thick, thick_tip, crown, dihedral, twist, pitch, fold, fold_angle, lead, trail, field, lines, along, "
                    "across, rivets, flap, aileron, surface, belly, sink, steps, teeth, tooth, field_cut, aspect, split, circuit, slits, lamps, blades, stations";

bool OneOf(const std::string& word, std::initializer_list<const char*> all) {
  return word.empty() || std::any_of(all.begin(), all.end(), [&](const char* w) { return word == w; });
}

// A profile's upper and under side: how far from its middle, in half thicknesses, at shares of its chord.
struct Profile {
  std::vector<float> at, top, under;
};
Profile ProfileOf(const WingShape& s) {
  const float c = s.crown;
  if (s.edge == "sharp") return {{0, c, 1}, {0, 1, 0}, {0, -1, 0}};
  if (s.edge == "chisel") return {{0, 0.14f, 0.9f, 1}, {-1, 1, 1, 0.2f}, {-1, -1, -1, -1}};
  return {{0, 0.025f, 0.1f, c, 0.72f, 1}, {0, 0.42f, 0.78f, 1, 0.55f, 0.08f}, {0, -0.34f, -0.62f, -0.8f, -0.44f, -0.08f}};
}
float Along(const std::vector<float>& at, const std::vector<float>& value, float k) {
  for (size_t i = 1; i < at.size(); ++i)
    if (k <= at[i] || i + 1 == at.size()) return value[i - 1] + (value[i] - value[i - 1]) * std::clamp((k - at[i - 1]) / std::max(at[i] - at[i - 1], 1e-6f), 0.0f, 1.0f);
  return value.empty() ? 0 : value[0];
}

struct Maker {
  const WingShape& s;
  const WingTones& tones;
  const WingFrame& f;
  RawPart* raw;
  int level;
  Profile profile;
  std::vector<float> ts, ks;  // where its skin has edges: shares of its span, of its chord
  std::vector<WingStation> outline;
  float fillet = 0;
  float split = 0;  // (where its two bands meet, on an edge of its skin)

  // Its outline as straight pieces from root to tip, in root chords: its stations, or its plan's with a bow made of `steps` pieces, and
  // its trailing edge cut into saw teeth.
  void Outline(bool plain) {
    std::vector<float> at{0, 1};
    if (s.stations.size() >= 2) {
      at.clear();
      for (const WingStation& st : s.stations) at.push_back(st.at);
      at.front() = 0, at.back() = 1;
    } else if (std::fabs(s.curve) > 1e-3f) {
      const int n = s.steps >= 1 ? static_cast<int>(s.steps + 0.5f) : plain ? 3 : f.detail < 0.7f ? 5 : 8;
      at.clear();
      for (int i = 0; i <= n; ++i) at.push_back(static_cast<float>(i) / static_cast<float>(n));
    }
    std::vector<WingStation> base;
    for (const float u : at)
      base.push_back({u, WingLead(s, f.span, f.chord, u) / f.chord,
                      s.stations.size() >= 2 ? Lerp(u, &WingStation::chord, s.stations) : 1 - (1 - s.taper) * (s.plan == "delta" ? u : std::pow(u, 1 + 0.5f * std::max(s.curve, 0.0f)))});
    const int teeth = static_cast<int>(s.teeth + 0.5f);
    constexpr float kFrom = 0.12f, kJump = 0.006f;
    std::vector<float> all = at;
    for (int i = 0; i < teeth; ++i) {
      const float from = kFrom + (1 - kFrom) * static_cast<float>(i) / static_cast<float>(teeth);
      all.push_back(from), all.push_back(from + kJump);
    }
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end(), [](float p, float q) { return q - p < 0.002f; }), all.end());
    outline.clear();
    for (const float u : all) {
      float share = 1;  // of its chord: a tooth is short at its inner end and whole at its outer one
      if (teeth > 0 && u > kFrom) {
        const float wide = (1 - kFrom) / static_cast<float>(teeth), in = std::fmod(u - kFrom, wide);
        share = u > 1 - 1e-4f ? 1 : in < kJump ? 1 - s.tooth * in / kJump : 1 - s.tooth * (1 - (in - kJump) / (wide - kJump));
      }
      outline.push_back({u, Lerp(u, &WingStation::lead, base), std::max(Lerp(u, &WingStation::chord, base) * share, 0.02f)});
    }
  }
  static float Lerp(float u, float WingStation::*value, const std::vector<WingStation>& all) {
    size_t i = 1;
    while (i + 1 < all.size() && u > all[i].at) ++i;
    return all[i - 1].*value + (all[i].*value - all[i - 1].*value) * std::clamp((u - all[i - 1].at) / std::max(all[i].at - all[i - 1].at, 1e-5f), 0.0f, 1.0f);
  }
  // how far back its leading edge lies and its chord, world units, at a share of its span
  void Plan(float t, float* lead, float* chord) const {
    const float u = std::clamp(t, 0.0f, 1.0f);
    *lead = Lerp(u, &WingStation::lead, outline) * f.chord, *chord = std::max(Lerp(u, &WingStation::chord, outline) * f.chord, f.chord * 0.02f);
    const float wide = fillet * (1 - std::clamp(t / 0.08f, 0.0f, 1.0f));  // (wider where it meets the body)
    *lead -= *chord * 0.1f * wide, *chord *= 1 + 0.2f * wide;
  }
  float Thick(float t, float chord) const {
    const float u = std::clamp(t, 0.0f, 1.0f), share = s.thick + (s.thickTip > 0 ? (s.thickTip - s.thick) * u : 0);
    if (s.stations.size() >= 2) chord = std::min(chord, f.chord);  // (a prong wider than its root is no thicker than its root)
    return std::max(chord * share, f.chord * 0.012f) * (1 + 0.6f * fillet * (1 - std::clamp(t / 0.08f, 0.0f, 1.0f)));
  }
  // A place on it: t along its span, k along its chord, on its upper (side 1) or under side (-1), `lift` off its skin.
  Vec3 On(float t, float k, int side, float lift = 0) const {
    float lead, chord;
    Plan(t, &lead, &chord);
    const float high = Along(profile.at, side > 0 ? profile.top : profile.under, k) * Thick(t, chord) * 0.5f + static_cast<float>(side) * lift;
    const float a = s.twist * kDegree * std::clamp(t, 0.0f, 1.0f), from = (k - 0.3f) * chord;
    const float back = lead + 0.3f * chord + from * std::cos(a) + high * std::sin(a);
    const float bend = s.fold > 0 && t > s.fold ? -(t - s.fold) * f.span * std::tan(s.foldAngle * kDegree) : 0;
    return f.root + f.out * (t * f.span) + f.up * (high * std::cos(a) - from * std::sin(a) + bend) + f.back * back;
  }
  uint32_t Add(Vec3 p) const { return raw->Add(p, f.bone); }
  // (its corners in any order round it: `out` says which way it faces)
  void Quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d, Vec3 out, int role) const {
    const Vec3 n = Cross(raw->at[c] - raw->at[a], raw->at[d] - raw->at[b]);
    const bool flip = Dot(n, out) < 0;
    auto flat = [&](uint32_t p, uint32_t q, uint32_t w) { return Length(Cross(raw->at[q] - raw->at[p], raw->at[w] - raw->at[p])) < 1e-12f; };
    if (!flat(a, b, c)) raw->Face(a, b, c, role, flip);
    if (!flat(a, c, d)) raw->Face(a, c, d, role, flip);
  }
  void Tri(uint32_t a, uint32_t b, uint32_t c, Vec3 out, int role) const { raw->Face(a, b, c, role, Dot(Cross(raw->at[b] - raw->at[a], raw->at[c] - raw->at[a]), out) < 0); }
  static std::vector<float> Cut(const std::vector<float>& all, float from, float to) {
    std::vector<float> out{from};
    for (float v : all)
      if (v > from + 1e-4f && v < to - 1e-4f) out.push_back(v);
    out.push_back(to);
    return out;
  }
  // A plate lying on its skin over a part of it, standing `high` proud of `base` (both off the skin), with walls down to `base`.
  // `cut`: its corners clipped so far, a share of its chord.
  void Plate(float t0, float t1, float k0, float k1, int side, float base, float high, int role, bool walls, float cut = 0) const {
    if (t1 - t0 < 1e-4f || k1 - k0 < 1e-4f) return;
    std::vector<float> tt = Cut(ts, t0, t1);
    const std::vector<float> kk = Cut(ks, k0, k1);
    const float across = cut * f.chord / std::max(f.span, 1e-4f);
    if (cut < 0.004f || t1 - t0 < across * 2.2f || k1 - k0 < cut * 2.2f) cut = 0;
    if (cut > 0) tt.push_back(t0 + across), tt.push_back(t1 - across), std::sort(tt.begin(), tt.end());
    auto in = [&](float t, float k) {  // (a place past a clipped corner lies on its cut)
      if (cut <= 0) return k;
      const float off = cut * std::max({0.0f, 1 - (t - t0) / across, 1 - (t1 - t) / across});
      return std::clamp(k, k0 + off, k1 - off);
    };
    const Vec3 facing = f.up * static_cast<float>(side);
    std::vector<std::vector<uint32_t>> top(tt.size(), std::vector<uint32_t>(kk.size()));
    for (size_t i = 0; i < tt.size(); ++i)
      for (size_t j = 0; j < kk.size(); ++j) top[i][j] = Add(On(tt[i], in(tt[i], kk[j]), side, base + high));
    for (size_t i = 0; i + 1 < tt.size(); ++i)
      for (size_t j = 0; j + 1 < kk.size(); ++j) Quad(top[i][j], top[i + 1][j], top[i + 1][j + 1], top[i][j + 1], facing, role);
    if (!walls) return;
    for (size_t i = 0; i + 1 < tt.size(); ++i)
      for (const size_t j : {size_t{0}, kk.size() - 1}) {
        const uint32_t a = Add(On(tt[i], in(tt[i], kk[j]), side, base)), b = Add(On(tt[i + 1], in(tt[i + 1], kk[j]), side, base));
        Quad(a, b, top[i + 1][j], top[i][j], f.back * (j ? 1.0f : -1.0f), role);
      }
    for (size_t j = 0; j + 1 < kk.size(); ++j)
      for (const size_t i : {size_t{0}, tt.size() - 1}) {
        const uint32_t a = Add(On(tt[i], in(tt[i], kk[j]), side, base)), b = Add(On(tt[i], in(tt[i], kk[j + 1]), side, base));
        Quad(a, b, top[i][j + 1], top[i][j], f.out * (i ? 1.0f : -1.0f), role);
      }
  }
  // A line lying on its skin from place to place (each a share of its span and of its chord), so wide (a share of its chord).
  void Line(const std::vector<std::array<float, 2>>& way, float wide, int side, float base, float high, int role) const {
    const Vec3 facing = f.up * static_cast<float>(side);
    const float wideT = wide * f.chord / std::max(f.span, 1e-4f);
    for (size_t n = 0; n + 1 < way.size(); ++n) {
      const float ta = way[n][0], ka = way[n][1], tb = way[n + 1][0], kb = way[n + 1][1];
      std::vector<float> at{0, 1};  // (and where it crosses an edge of the skin)
      for (const float t : ts)
        if ((t - ta) * (t - tb) < 0) at.push_back((t - ta) / (tb - ta));
      for (const float k : ks)
        if ((k - ka) * (k - kb) < 0) at.push_back((k - ka) / (kb - ka));
      std::sort(at.begin(), at.end());
      const bool across = std::fabs(kb - ka) * f.chord > std::fabs(tb - ta) * f.span * 2;  // (from front to back: its width lies along the span)
      uint32_t before[2] = {0, 0};
      for (size_t i = 0; i < at.size(); ++i) {
        const float t = ta + (tb - ta) * at[i], k = ka + (kb - ka) * at[i];
        const uint32_t now[2] = {Add(On(across ? t - wideT * 0.5f : t, across ? k : k - wide * 0.5f, side, base + high)), Add(On(across ? t + wideT * 0.5f : t, across ? k : k + wide * 0.5f, side, base + high))};
        if (i) Quad(before[0], now[0], now[1], before[1], facing, role);
        before[0] = now[0], before[1] = now[1];
      }
    }
  }
  // A box in its own places: `u` along its span from its root, `v` up, `w` back from its root's leading edge.
  Vec3 At(float u, float v, float w) const { return f.root + f.out * u + f.up * v + f.back * w; }
  // A tube of 8 sides along its chord at its tip: (how far back, radius) from its nose on.
  void Tube(Vec3 middle, const std::vector<std::array<float, 2>>& rings, int role, int nose) const {
    std::vector<std::array<uint32_t, 8>> ring(rings.size());
    for (size_t i = 0; i < rings.size(); ++i)
      for (size_t c = 0; c < 8; ++c) {
        const float a = (static_cast<float>(c) + 0.5f) * 0.78539816f;
        ring[i][c] = Add(middle + f.back * rings[i][0] + (f.out * std::cos(a) + f.up * std::sin(a)) * rings[i][1]);
      }
    for (size_t i = 0; i + 1 < rings.size(); ++i)
      for (size_t c = 0; c < 8; ++c) {
        const float a = (static_cast<float>(c) + 1.0f) * 0.78539816f;
        Quad(ring[i][c], ring[i][(c + 1) % 8], ring[i + 1][(c + 1) % 8], ring[i + 1][c], f.out * std::cos(a) + f.up * std::sin(a), i == 0 ? nose : role);
      }
    const uint32_t front = Add(middle + f.back * rings.front()[0]), rear = Add(middle + f.back * rings.back()[0]);
    for (size_t c = 0; c < 8; ++c) Tri(front, ring.front()[c], ring.front()[(c + 1) % 8], f.back * -1.0f, nose), Tri(rear, ring.back()[c], ring.back()[(c + 1) % 8], f.back, role);
  }

  void Make() {
    profile = ProfileOf(s);
    fillet = s.root == "fillet" ? 1.0f : 0.0f;
    const bool plain = level >= 2, fine = level == 0;
    // where its skin has edges
    Outline(plain);
    ts = {-s.sink, 0, 1};
    for (const WingStation& st : outline) ts.push_back(st.at);
    if (s.fold > 0.02f) ts.push_back(s.fold);
    if (fillet > 0 && !plain) ts.push_back(0.04f), ts.push_back(0.08f);
    if (std::fabs(s.twist) > 1 && !plain) ts.push_back(0.5f);
    std::sort(ts.begin(), ts.end());
    ts.erase(std::unique(ts.begin(), ts.end(), [](float a, float b) { return b - a < 0.003f; }), ts.end());
    if (ts.back() < 1) ts.back() = 1;
    ks = profile.at;
    const float lead = std::min(s.lead, 0.4f), trail = std::min(s.trail, 0.4f);
    if (lead > 0.01f) ks.push_back(lead);
    if (trail > 0.01f) ks.push_back(1 - trail);
    split = s.split > lead + 0.05f && s.split < 1 - trail - 0.05f ? s.split : 0;
    if (split > 0) ks.push_back(split);
    std::sort(ks.begin(), ks.end());
    ks.erase(std::unique(ks.begin(), ks.end(), [](float a, float b) { return b - a < 0.008f; }), ks.end());
    if (split > 0) split = *std::min_element(ks.begin(), ks.end(), [&](float a, float b) { return std::fabs(a - split) < std::fabs(b - split); });
    // (behind the split its upper side, and with belly its under side, is its field's tone)
    auto toned = [&](float k, int side) { return lead > 0.01f && k < lead ? tones.lead : trail > 0.01f && k > 1 - trail ? tones.trail : split > 0 && k > split && (side == 0 || s.belly > 0.5f) ? tones.field : tones.own; };
    // its skin
    std::vector<std::vector<uint32_t>> skin[2];
    for (int side = 0; side < 2; ++side) {
      skin[side].assign(ts.size(), std::vector<uint32_t>(ks.size()));
      for (size_t i = 0; i < ts.size(); ++i)
        for (size_t j = 0; j < ks.size(); ++j) skin[side][i][j] = Add(On(ts[i], ks[j], side ? -1 : 1));
      for (size_t i = 0; i + 1 < ts.size(); ++i)
        for (size_t j = 0; j + 1 < ks.size(); ++j) {
          Quad(skin[side][i][j], skin[side][i + 1][j], skin[side][i + 1][j + 1], skin[side][i][j + 1], f.up * (side ? -1.0f : 1.0f), toned((ks[j] + ks[j + 1]) * 0.5f, side));
        }
    }
    const size_t last = ks.size() - 1, end = ts.size() - 1;
    for (size_t i = 0; i + 1 < ts.size(); ++i) {  // its edges, where they are blunt
      Quad(skin[0][i][last], skin[0][i + 1][last], skin[1][i + 1][last], skin[1][i][last], f.back, toned(1, 0));
      Quad(skin[0][i][0], skin[0][i + 1][0], skin[1][i + 1][0], skin[1][i][0], f.back * -1.0f, lead > 0.01f ? tones.lead : tones.own);
    }
    for (size_t j = 0; j + 1 < ks.size(); ++j) Quad(skin[0][0][j], skin[0][0][j + 1], skin[1][0][j + 1], skin[1][0][j], f.out * -1.0f, tones.own);  // its root's end
    const bool claw = s.tip == "claw", pod = s.tip == "pod" && !plain, fence = s.tip == "fence" && !plain;
    float tipLead, tipChord;
    Plan(1, &tipLead, &tipChord);
    const float tipThick = Thick(1, tipChord), bend = s.fold > 0 ? -(1 - s.fold) * f.span * std::tan(s.foldAngle * kDegree) : 0;
    if (claw) {  // its tip drawn out into a hook that reaches ahead
      const float reach = std::max(tipChord, f.chord * 0.22f);  // (a hook as long on a pointed tip)
      const uint32_t apex = Add(At(f.span + reach * 0.3f, bend - tipThick * 0.3f, tipLead - reach * 0.95f));
      for (size_t j = 0; j + 1 < ks.size(); ++j) Tri(skin[0][end][j], skin[0][end][j + 1], apex, f.up, tones.trim), Tri(skin[1][end][j], skin[1][end][j + 1], apex, f.up * -1.0f, tones.trim);
      Tri(skin[0][end][last], skin[1][end][last], apex, f.back, tones.trim);
    } else
      for (size_t j = 0; j + 1 < ks.size(); ++j) Quad(skin[0][end][j], skin[0][end][j + 1], skin[1][end][j + 1], skin[1][end][j], f.out, toned((ks[j] + ks[j + 1]) * 0.5f, 0));
    if (pod) {
      const float r = std::max(tipThick * 0.7f, f.chord * 0.045f), from = tipLead - tipChord * 0.18f, all = tipChord * 1.3f;
      Tube(At(f.span + r * 0.55f, bend, 0), {{from, r * 0.12f}, {from + all * 0.16f, r}, {from + all * 0.8f, r}, {from + all, r * 0.45f}}, tones.own, tones.trim);
    }
    if (fence) {  // a small fin standing across its tip
      const float half = f.chord * 0.012f, high = std::max(f.chord * 0.2f, tipThick * 1.6f), w0 = tipLead - tipChord * 0.05f, w1 = tipLead + tipChord * 1.06f;
      const std::array<std::array<float, 2>, 5> shape = {{{w0, -high * 0.45f}, {w0 + (w1 - w0) * 0.3f, high}, {w1, high}, {w1, -high}, {w0 + (w1 - w0) * 0.12f, -high}}};
      uint32_t p[2][5];
      for (int o = 0; o < 2; ++o)
        for (size_t i = 0; i < 5; ++i) p[o][i] = Add(At(f.span + (o ? half : -half), bend + shape[i][1], shape[i][0]));
      for (int o = 0; o < 2; ++o) {
        const Vec3 way = f.out * (o ? 1.0f : -1.0f);
        Tri(p[o][0], p[o][1], p[o][4], way, tones.trim), Quad(p[o][1], p[o][2], p[o][3], p[o][4], way, tones.trim);
      }
      const Vec3 ways[5] = {f.back * -1.0f + f.up * 0.4f, f.up, f.back, f.up * -1.0f, f.back * -1.0f - f.up * 0.4f};
      for (size_t i = 0; i < 5; ++i) Quad(p[0][i], p[0][(i + 1) % 5], p[1][(i + 1) % 5], p[1][i], ways[i], tones.trim);
    }
    // what lies on it
    const float unit = f.chord, fieldHigh = unit * 0.008f, lineHigh = unit * 0.003f, lineWide = 0.012f, lineSpan = lineWide * f.chord / std::max(f.span, 1e-4f);
    const bool surfaces = s.flap > 0.02f || s.aileron > 0.02f;
    const float hinge = 1 - trail - s.surface, kEnd = surfaces ? hinge - 0.02f : 1 - trail - 0.01f, kBegin = lead + 0.01f;
    const float toT = f.chord / std::max(f.span, 1e-4f), inT = s.field * toT;
    const float f0 = 0.05f + inT, f1 = (claw ? 0.9f : 0.97f) - inT, g0 = kBegin + s.field, g1 = kEnd - s.field;
    const bool field = s.field > 0.004f && f1 - f0 > 0.1f && g1 - g0 > 0.1f;
    for (int side = 1; side >= -1; side -= 2) {
      const bool dressed = side > 0 || s.belly > 0.5f;
      const bool on = field && dressed;
      if (on) Plate(f0, f1, g0, g1, side, 0, fieldHigh, tones.field, !plain, s.fieldCut);
      if (plain) continue;
      if (split > 0 && dressed) Plate(0.02f, 0.98f, split - lineWide * 0.5f, split + lineWide * 0.5f, side, 0, lineHigh, tones.trim, false);  // a light line where its bands meet
      if (side > 0)
        for (int n = 0, all = static_cast<int>(s.lamps + 0.5f); n < all; ++n) {  // small lamps in housings, a row from near its tip inward
          const float sizeT = 0.036f * toT, t = 0.82f - sizeT * 1.8f * static_cast<float>(n);
          if (t < 0.1f) break;
          float back, chord;  // (as large on a prong wider than its root)
          Plan(t, &back, &chord);
          const float narrow = std::min(1.0f, f.chord / chord), size = 0.024f * narrow, rim = 0.007f * narrow, k = kBegin + 0.065f * narrow;
          Plate(t - sizeT * 0.5f - 0.007f * toT, t + sizeT * 0.5f + 0.007f * toT, k - size * 0.5f - rim, k + size * 0.5f + rim, 1, 0, unit * 0.006f, tones.trim, true);
          Plate(t - sizeT * 0.5f, t + sizeT * 0.5f, k - size * 0.5f, k + size * 0.5f, 1, unit * 0.006f, unit * 0.003f, tones.glow, true);
        }
      float base = on ? fieldHigh : 0, t0 = on ? f0 : 0.03f, t1 = on ? f1 : 0.97f, k0 = on ? g0 : kBegin, k1 = on ? g1 : kEnd;
      if (fine && on)
        for (int n = 1; n <= static_cast<int>(s.lines + 0.5f); ++n) {  // lines that follow the field: a light step, and the field again inside it
          const float d = 0.04f * static_cast<float>(n), dt = d * f.chord / std::max(f.span, 1e-4f);
          if (f1 - f0 < 2 * (dt + lineSpan) + 0.05f || g1 - g0 < 2 * (d + lineWide) + 0.05f) break;
          Plate(f0 + dt, f1 - dt, g0 + d, g1 - d, side, base, lineHigh * 0.5f, tones.trim, false, std::max(s.fieldCut - d * 0.586f, 0.0f)), base += lineHigh * 0.5f;
          Plate(f0 + dt + lineSpan, f1 - dt - lineSpan, g0 + d + lineWide, g1 - d - lineWide, side, base, lineHigh * 0.5f, tones.field, false, std::max(s.fieldCut - (d + lineWide) * 0.586f, 0.0f)), base += lineHigh * 0.5f;
          t0 = f0 + dt + lineSpan * 1.8f, t1 = f1 - dt - lineSpan * 1.8f, k0 = g0 + d + lineWide * 1.8f, k1 = g1 - d - lineWide * 1.8f;
        }
      const float clip = on ? s.fieldCut * f.chord / std::max(f.span, 1e-4f) : 0;  // (lines from root to tip end before a clipped corner)
      if (fine && dressed) {
        for (int n = 1, all = static_cast<int>(s.along + 0.5f); n <= all; ++n) {  // panel lines from root to tip
          const float k = k0 + (k1 - k0) * static_cast<float>(n) / static_cast<float>(all + 1);
          Plate(t0 + clip, t1 - clip, k - lineWide * 0.4f, k + lineWide * 0.4f, side, base, lineHigh * 0.6f, tones.dark, false);
        }
        for (int n = 1, all = static_cast<int>(s.across + 0.5f); n <= all; ++n) {  // and from front to back
          const float t = t0 + (t1 - t0) * static_cast<float>(n) / static_cast<float>(all + 1);
          Plate(t - lineSpan * 0.4f, t + lineSpan * 0.4f, k0, k1, side, base, lineHigh * 0.6f, tones.dark, false);
        }
      }
      // a comb of short slits ahead of its trailing edge
      const bool banded = split > k0 + 0.08f && split < k1 - 0.08f;
      const float slitTo = k1 - 0.04f, slitFrom = s.slits > 0.5f ? std::max(slitTo - 0.16f, (banded ? split : k0) + 0.04f) : k1;
      if (fine && dressed && s.slits > 0.5f && slitTo - slitFrom > 0.03f) {
        const int all = static_cast<int>(s.slits + 0.5f);
        const float gap = std::min(0.034f * toT, 0.8f / static_cast<float>(all));
        for (int n = 0; n < all; ++n) {
          const float t = 0.1f + gap * static_cast<float>(n);
          Plate(t - std::min(lineSpan, gap) * 0.45f, t + std::min(lineSpan, gap) * 0.45f, slitFrom, slitTo, side, base, lineHigh * 0.6f, tones.dark, false);
        }
      }
      if (fine && dressed && s.circuit > 0.5f) {  // circuit traces: light on its own tone, dark on its field's
        const int all = static_cast<int>(s.circuit + 0.5f);
        const float pad = 0.028f;
        struct Band {
          float lo, hi;
          int tone, count;
        };
        const Band bands[2] = {{k0 + (s.lamps > 0.5f && side > 0 ? 0.12f : 0.03f), (banded ? split : slitFrom) - 0.03f, banded ? tones.trim : tones.dark, banded ? all / 2 : all},
                               {split + 0.03f, slitFrom - 0.03f, tones.dark, banded ? all - all / 2 : 0}};
        for (int which = 0; which < 2; ++which) {
          const Band& b = bands[which];
          const float room = b.count ? (b.hi - b.lo) / static_cast<float>(b.count) : 0;
          if (room < 0.04f) continue;
          for (int n = 0; n < b.count; ++n) {
            const float k = b.lo + room * (static_cast<float>(n) + 0.5f), dk = room * 0.36f * (n % 2 ? -1.0f : 1.0f), dt = std::fabs(dk) * toT;
            const float jog = 0.2f + 0.14f * static_cast<float>((n * 3 + which) % 4), to = std::min(0.9f - 0.08f * static_cast<float>((n * 5 + which * 2) % 3), t1 - 0.02f);
            std::vector<std::array<float, 2>> way{{t0 + 0.02f, k}};
            float now = k, from = t0 + 0.02f;
            if (jog > from + 0.03f && jog + dt < to - 0.06f) way.push_back({jog, k}), way.push_back({jog + dt, k + dk}), now = k + dk, from = jog + dt;
            if (to < from + 0.05f) continue;
            way.push_back({to, now});
            Line(way, lineWide * 0.8f, side, base, lineHigh * 0.6f, b.tone);
            Plate(to - pad * toT * 0.5f, to + pad * toT * 0.5f, now - pad * 0.5f, now + pad * 0.5f, side, base, lineHigh * 0.8f, b.tone, false);
            const float at = (from + to) * 0.5f, end = now - dk * 0.8f;  // a branch across
            Line({{at, now}, {at, end}}, lineWide * 0.8f, side, base, lineHigh * 0.6f, b.tone);
            Plate(at - pad * toT * 0.5f, at + pad * toT * 0.5f, end - pad * 0.5f, end + pad * 0.5f, side, base, lineHigh * 0.8f, b.tone, false);
          }
        }
      }
      // its flap and aileron: the gaps round them
      for (const auto& [from, to] : {std::pair{0.06f, s.flap > 0.02f ? 0.06f + s.flap : 0.0f}, std::pair{s.aileron > 0.02f ? 0.95f - s.aileron : 2.0f, 0.95f}}) {
        if (to <= from || to > 1 || hinge < lead + 0.05f) continue;
        Plate(from, to, hinge - lineWide * 0.5f, hinge + lineWide * 0.5f, side, 0, lineHigh * 0.6f, tones.dark, false);
        for (const float t : {from, to}) Plate(t - lineSpan * 0.5f, t + lineSpan * 0.5f, hinge, 1 - trail, side, 0, lineHigh * 0.6f, tones.dark, false);
      }
      if (fine && s.rivets > 0.5f && dressed) {  // rivets round it, between its outline and its field
        const float size = 0.014f, sizeT = size * f.chord / std::max(f.span, 1e-4f), ka = on ? kBegin + s.field * 0.5f : kBegin + 0.03f, kb = on ? kEnd - s.field * 0.5f : kEnd - 0.03f;
        const int count = std::clamp(static_cast<int>(f.span / (f.chord * 0.09f)), 4, 18);
        for (int n = 0; n < count; ++n) {
          const float t = 0.05f + 0.9f * (static_cast<float>(n) + 0.5f) / static_cast<float>(count);
          for (const float k : {ka, kb}) Plate(t - sizeT * 0.5f, t + sizeT * 0.5f, k - size * 0.5f, k + size * 0.5f, side, 0, lineHigh, tones.trim, false);
        }
      }
    }
    if (s.tip == "light" && !plain) {  // a lamp in a housing on its tip's front
      Plate(0.9f, 0.985f, 0.04f, 0.24f, 1, 0, unit * 0.012f, tones.trim, true);
      Plate(0.915f, 0.97f, 0.08f, 0.2f, 1, unit * 0.012f, unit * 0.004f, tones.glow, true);
    }
  }
};

}  // namespace

float WingLead(const WingShape& s, float span, float chord, float u) {
  if (s.stations.size() >= 2) {
    size_t i = 1;
    while (i + 1 < s.stations.size() && u > s.stations[i].at) ++i;
    const WingStation &a = s.stations[i - 1], &b = s.stations[i];
    return (a.lead + (b.lead - a.lead) * std::clamp((u - a.at) / std::max(b.at - a.at, 1e-5f), 0.0f, 1.0f)) * chord;
  }
  if (s.plan == "delta") return chord * (1 - s.taper) * u;  // (its trailing edge stays straight)
  return span * std::tan(s.sweep * kDegree) * (u + s.curve * (u * u - u));
}

bool ReadWing(const JsonValue& v, WingShape* shape, std::string* why) {
  if (v.kind != JsonValue::Object) return *why = "a wing's shape is its values", false;
  for (const auto& m : v.members) {
    const bool known = m.first == "stations" || std::any_of(kValues.begin(), kValues.end(), [&](const auto& k) { return m.first == k.name; }) || std::any_of(kWords.begin(), kWords.end(), [&](const auto& k) { return m.first == k.name; });
    if (!known) return *why = "a wing has no \"" + m.first + "\"; there are: " + kAll, false;
  }
  WingShape now = *shape;
  if (v["plan"].kind == JsonValue::String) {  // a plan's own taper, sweep and curve, where the same call sets no others
    const std::string plan = v["plan"].text;
    size_t i = 0;
    while (i < std::size(kPlans) && plan != kPlans[i]) ++i;
    if (i == std::size(kPlans)) return *why = "plan is straight, trapezoid, swept, delta, forward, crescent or blade", false;
    now.taper = kPlanValues[i][0], now.sweep = kPlanValues[i][1], now.curve = kPlanValues[i][2], now.stations.clear();
  }
  ReadShape(v, kValues, kWords, &now);
  if (v["stations"].kind == JsonValue::Array) {
    if (v["stations"].items.size() == 1 || v["stations"].items.size() > 24) return *why = "its outline has 2 to 24 stations (none: its plan's)", false;
    now.stations.clear();
    for (const JsonValue& one : v["stations"].items) {
      WingStation st;
      st.at = std::clamp(static_cast<float>(one["at"].NumberOr(0)), 0.0f, 1.0f), st.lead = std::clamp(static_cast<float>(one["lead"].NumberOr(0)), -20.0f, 20.0f), st.chord = std::clamp(static_cast<float>(one["chord"].NumberOr(1)), 0.02f, 10.0f);
      if (!now.stations.empty() && st.at <= now.stations.back().at) return *why = "its stations go from its root (at 0) to its tip (at 1), each farther out than the one before", false;
      now.stations.push_back(st);
    }
  }
  if (!OneOf(now.edge, {"round", "sharp", "chisel"})) return *why = "edge is round, sharp or chisel", false;
  if (!OneOf(now.tip, {"plain", "light", "pod", "fence", "claw"})) return *why = "tip is plain, light, pod, fence or claw", false;
  if (!OneOf(now.root, {"plain", "fillet"})) return *why = "root is plain or fillet", false;
  if (now.edge == "round") now.edge.clear();
  if (now.tip == "plain") now.tip.clear();
  if (now.root == "plain") now.root.clear();
  *shape = now;
  return true;
}

std::string WingJson(const WingShape& shape) {
  std::string out = ShapeJson(shape, kValues, kWords);
  out.pop_back();
  out += ",\"stations\":[";
  for (size_t i = 0; i < shape.stations.size(); ++i) {
    char text[96];
    std::snprintf(text, sizeof text, "%s{\"at\":%.4g,\"lead\":%.4g,\"chord\":%.4g}", i ? "," : "", static_cast<double>(shape.stations[i].at), static_cast<double>(shape.stations[i].lead), static_cast<double>(shape.stations[i].chord));
    out += text;
  }
  return out + "]}";
}

void AddWing(const WingShape& shape, const WingTones& tones, const WingFrame& frame, int level, RawPart* raw) {
  Maker m{shape, tones, frame, raw, level, {}, {}, {}, {}, 0, 0};
  m.Make();
  WingShape more = shape;  // more blades behind it, fanned
  more.blades = 0, more.lamps = 0;
  for (int i = 1; i <= static_cast<int>(shape.blades + 0.5f); ++i) {
    const float n = static_cast<float>(i), a = 13 * kDegree * n;
    WingFrame fr = frame;
    fr.out = frame.out * std::cos(a) + frame.back * std::sin(a), fr.back = frame.back * std::cos(a) - frame.out * std::sin(a);
    fr.span = frame.span * (1 - 0.1f * n), fr.chord = frame.chord * (1 - 0.1f * n);
    fr.root = frame.root + frame.back * (frame.chord * 0.45f * n) - frame.up * (frame.chord * shape.thick * 0.9f * n) - frame.out * (frame.span * 0.03f * n);
    Maker again{more, tones, fr, raw, level, {}, {}, {}, {}, 0, 0};
    again.Make();
  }
}

std::vector<WingPreset> OwnWings(const std::string& kit) {
  auto made = [](WingShape s) {  // (its plan's own taper, sweep and curve)
    for (size_t i = 0; i < std::size(kPlans); ++i)
      if (s.plan == kPlans[i]) s.taper = kPlanValues[i][0], s.sweep = kPlanValues[i][1], s.curve = kPlanValues[i][2];
    return s;
  };
  using W = WingShape;
  if (kit == "cybran") {
    // (after the game's own Cybran aircraft: broad plates that droop, reach forward and end in points; a dark band ahead of an army-colour
    // one; circuit traces, slit combs, small lamps. Every edge straight, every corner hard.)
    const W base{.plan = "forward", .edge = "chisel", .thick = 0.05f, .dihedral = -14, .lead = 0.04f, .split = 0.42f, .circuit = 4, .slits = 6, .lamps = 3};
    auto with = [&](W s, std::vector<WingStation> stations, float aspect) {
      s.stations = std::move(stations), s.aspect = aspect;
      return s;
    };
    W shard = base, delta = base, swept = base, fin = base;
    shard.blades = 2, shard.slits = 0, shard.split = 0.45f, shard.circuit = 3, shard.trail = 0.08f, shard.trailTone = "dark";  // (a dark rim, so that the blades stand apart)
    delta.plan = "delta", delta.dihedral = -8, delta.teeth = 3, delta.tooth = 0.3f, delta.slits = 0, delta.thick = 0.06f;
    swept.plan = "swept", swept.tip = "claw", swept.fold = 0.55f, swept.foldAngle = 18, swept.dihedral = -6, swept.teeth = 2, swept.tooth = 0.28f, swept.slits = 0, swept.thick = 0.08f;
    fin.plan = "crescent", fin.tip = "claw", fin.dihedral = 75, fin.steps = 2, fin.slits = 0, fin.lamps = 0, fin.circuit = 2, fin.thick = 0.09f, fin.split = 0.5f;
    return {{"wing_blade", "Scythe wing, reaching forward", with(base, {{0, 0, 1}, {0.35f, -0.1f, 0.85f}, {0.7f, -0.55f, 0.75f}, {0.9f, -1.15f, 0.6f}, {1, -1.75f, 0.03f}}, 1.3f)},
            {"wing_fang", "Fanged wing, three claws forward",
             with(base, {{0, 0, 1}, {0.24f, 0.05f, 0.95f}, {0.25f, -0.45f, 1.4f}, {0.42f, 0, 0.85f}, {0.56f, -0.05f, 0.8f}, {0.57f, -0.7f, 1.35f}, {0.76f, -0.1f, 0.6f}, {0.84f, -0.15f, 0.5f}, {0.85f, -1, 1.2f}, {1, -0.35f, 0.03f}}, 1.1f)},
            {"wing_barb", "Notched wing with a barbed outer plate",
             with(base, {{0, 0, 1}, {0.4f, -0.12f, 0.9f}, {0.46f, 0.4f, 0.42f}, {0.5f, 0.4f, 0.42f}, {0.56f, -0.2f, 0.85f}, {0.78f, -0.7f, 1.05f}, {0.86f, -0.3f, 0.55f}, {1, 0.05f, 0.03f}}, 0.9f)},
            {"wing_shard", "Shard blades, fanned", with(shard, {{0, 0, 1}, {0.6f, -0.6f, 0.85f}, {0.88f, -1, 0.6f}, {1, -1.5f, 0.04f}}, 1)},
            {"wing_delta", "Delta wing, saw-toothed", made(delta)},
            {"wing_swept", "Swept wing with a fold", made(swept)},
            {"fin_blade", "Blade fin", made(fin)}};
  }
  return {{"wing_straight", "Tapered wing with flap and aileron", made(W{.plan = "trapezoid", .tip = "light", .root = "fillet", .thick = 0.11f, .lead = 0.07f, .field = 0.06f, .lines = 2, .across = 4, .rivets = 1, .flap = 0.4f, .aileron = 0.3f})},
          {"wing_swept", "Swept wing", made(W{.plan = "swept", .tip = "pod", .root = "fillet", .thick = 0.09f, .lead = 0.07f, .field = 0.06f, .lines = 2, .across = 3, .rivets = 1, .flap = 0.4f, .aileron = 0.3f})},
          {"wing_delta", "Delta wing", made(W{.plan = "delta", .edge = "sharp", .thick = 0.06f, .lead = 0.06f, .field = 0.06f, .lines = 1, .across = 2, .flap = 0.6f})},
          {"fin", "Tail fin", made(W{.plan = "swept", .tip = "light", .thick = 0.09f, .dihedral = 90, .lead = 0.08f, .field = 0.06f, .lines = 1, .rivets = 1, .aileron = 0.5f})},
          {"canard", "Canard", made(W{.plan = "trapezoid", .edge = "sharp", .thick = 0.08f, .lead = 0.08f, .field = 0.07f})}};
}

}  // namespace maptool
