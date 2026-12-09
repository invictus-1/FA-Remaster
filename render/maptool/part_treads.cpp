// (part_treads.h)
#include "part_treads.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../json.h"
#include "unit_parts.h"

namespace maptool {

std::string Quoted(const std::string& text);  // (map_commands.h)

using render::JsonValue;
using render::Vec3;

const std::vector<ShapeValue<WheelShape>> kWheelValues = {
    {"radius", &WheelShape::radius, 0, 50}, {"width", &WheelShape::width, 0, 50}, {"tire", &WheelShape::tire, 0, 0.7f}, {"shoulder", &WheelShape::shoulder, 0, 1},
    {"blocks", &WheelShape::blocks, 4, 60}, {"block_height", &WheelShape::blockHeight, 0, 0.3f}, {"dish", &WheelShape::dish, -0.3f, 0.45f}, {"spokes", &WheelShape::spokes, 3, 24},
    {"hub", &WheelShape::hub, 0.05f, 0.8f}, {"hub_out", &WheelShape::hubOut, 0, 1}, {"bolts", &WheelShape::bolts, 0, 24}, {"cap", &WheelShape::cap, 0, 1}, {"cap_sides", &WheelShape::capSides, 3, 24},
    {"ring", &WheelShape::ring, 0, 0.4f}, {"split", &WheelShape::split, 0, 0.6f}, {"teeth", &WheelShape::teeth, 0, 40}, {"tooth", &WheelShape::tooth, 0, 0.4f}, {"lugs", &WheelShape::lugs, 0, 12}, {"lug", &WheelShape::lug, 0.04f, 0.5f}};
const std::vector<ShapeWord<WheelShape>> kWheelWords = {{"pattern", &WheelShape::pattern}, {"face", &WheelShape::face}, {"tire_tone", &WheelShape::tireTone}, {"rim_tone", &WheelShape::rimTone},
                                                        {"hub_tone", &WheelShape::hubTone}, {"cap_tone", &WheelShape::capTone}, {"ring_tone", &WheelShape::ringTone}, {"lug_tone", &WheelShape::lugTone}, {"points", &WheelShape::points}, {"runs", &WheelShape::runs}};
const std::vector<ShapeValue<TreadShape>> kTreadValues = {
    {"length", &TreadShape::length, 0, 200}, {"width", &TreadShape::width, 0, 100}, {"height", &TreadShape::height, 0, 100}, {"ahead", &TreadShape::ahead, -100, 100}, {"lift", &TreadShape::lift, -50, 50}, {"out", &TreadShape::out, -50, 50},
    {"front", &TreadShape::front, 0.15f, 1}, {"front_lift", &TreadShape::frontLift, 0, 0.85f}, {"rear", &TreadShape::rear, 0.15f, 1}, {"rear_lift", &TreadShape::rearLift, 0, 0.85f},
    {"road_front", &TreadShape::roadFront, 0, 0.5f}, {"road_rear", &TreadShape::roadRear, 0, 0.5f}, {"roads", &TreadShape::roads, 0, 12}, {"road_size", &TreadShape::roadSize, 0.12f, 1},
    {"rollers", &TreadShape::rollers, 0, 8}, {"top", &TreadShape::top, 0.2f, 1}, {"sag", &TreadShape::sag, 0, 0.2f}, {"thick", &TreadShape::thick, 0.02f, 0.25f}, {"wheels", &TreadShape::wheels, 0.2f, 1.1f},
    {"link", &TreadShape::link, 0.05f, 2}, {"columns", &TreadShape::columns, 1, 6}, {"stagger", &TreadShape::stagger, 0, 1}, {"link_gap", &TreadShape::linkGap, 0.02f, 0.6f}, {"bar", &TreadShape::bar, 0.1f, 0.95f}, {"relief", &TreadShape::relief, 0, 0.6f},
    {"wear", &TreadShape::wear, 0, 1}, {"lit", &TreadShape::lit, 0, 1}, {"bolts", &TreadShape::bolts, 0, 4},
    {"guard", &TreadShape::guard, 0, 0.4f}, {"guard_front", &TreadShape::guardFront, 0, 120}, {"guard_rear", &TreadShape::guardRear, 0, 120}, {"guard_out", &TreadShape::guardOut, 0, 0.6f},
    {"skirt_high", &TreadShape::skirtHigh, 0, 1}, {"skirt_plates", &TreadShape::skirtPlates, 1, 16}, {"skirt_gap", &TreadShape::skirtGap, 0, 0.2f}, {"skirt_thick", &TreadShape::skirtThick, 0.01f, 0.3f},
    {"cover", &TreadShape::cover, 0, 1.2f}, {"cover_in", &TreadShape::coverIn, 0, 0.6f}};
const std::vector<ShapeWord<TreadShape>> kTreadWords = {{"drive", &TreadShape::drive}, {"idler", &TreadShape::idler}, {"road", &TreadShape::road}, {"roller", &TreadShape::roller}, {"drive_at", &TreadShape::driveAt},
                                                        {"pattern", &TreadShape::pattern}, {"skirt", &TreadShape::skirt}, {"link_tone", &TreadShape::linkTone}, {"pad_tone", &TreadShape::padTone}, {"lit_tone", &TreadShape::litTone},
                                                        {"guard_tone", &TreadShape::guardTone}, {"skirt_tone", &TreadShape::skirtTone}, {"cover_tone", &TreadShape::coverTone}, {"points", &TreadShape::points}, {"runs", &TreadShape::runs}};

namespace {

constexpr float kPi = 3.14159265f;

bool OneOf(const std::string& what, std::initializer_list<const char*> all) {
  return std::any_of(all.begin(), all.end(), [&](const char* a) { return what == a; });
}

template <class T>
void ReadShape(const JsonValue& v, const std::vector<ShapeValue<T>>& values, const std::vector<ShapeWord<T>>& words, T* s) {
  for (const auto& w : words) s->*w.value = v[w.name].kind == JsonValue::Null ? s->*w.value : v[w.name].StringOr("");
  for (const auto& t : values) s->*t.value = std::clamp(static_cast<float>(v[t.name].NumberOr(s->*t.value)), t.low, t.high);
}
template <class T>
std::string ShapeJson(const T& s, const std::vector<ShapeValue<T>>& values, const std::vector<ShapeWord<T>>& words) {
  std::string out = "{";
  for (const auto& w : words) out += (out.size() > 1 ? "," : "") + Quoted(w.name) + ":" + Quoted(s.*w.value);
  for (const auto& t : values) {
    char text[32];
    std::snprintf(text, sizeof text, "%.5g", static_cast<double>(s.*t.value));
    out += "," + Quoted(t.name) + ":" + text;
  }
  return out + "}";
}

float Smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
float Part(float x) { return x - std::floor(x); }

// The links of the originals, drawn anew.
std::vector<LinkForm> FormsOf(const std::string& pattern) {
  using P = std::vector<std::array<float, 2>>;
  auto box = [](float x0, float y0, float x1, float y1) { return P{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; };
  auto cut = [](float x0, float y0, float x1, float y1, float cx, float cy) { return P{{x0 + cx, y0}, {x1 - cx, y0}, {x1, y0 + cy}, {x1, y1 - cy}, {x1 - cx, y1}, {x0 + cx, y1}, {x0, y1 - cy}, {x0, y0 + cy}}; };
  std::vector<LinkForm> f;
  if (pattern == "lock") {  // UEF engineers: plates that lock into each other, rails beside them
    f.push_back({box(-0.1f, 0.02f, 1.1f, 0.98f), 0.18f, 0.02f, "link"});
    f.push_back({cut(0.05f, 0.1f, 0.88f, 0.86f, 0.05f, 0.05f), 0.9f, 0.05f, "pad"});
    f.push_back({box(0.14f, 0.2f, 0.79f, 0.76f), 0.8f, 0.03f, "pad"});
    f.push_back({box(0, 0.34f, 0.15f, 0.62f), 0.12f, 0.03f, "link"});
    f.push_back({cut(0.8f, 0.39f, 1.09f, 0.57f, 0.03f, 0.03f), 0.75f, 0.03f, "link"});
    f.push_back({box(-0.1f, 0.93f, 1.1f, 1.1f), 0.6f, 0.03f, "link"});
  } else if (pattern == "bent") {  // UEF tanks: ribs side by side, bent towards the belt's middle
    auto rib = [](float x, float w, float y0, float y1) { return P{{x, y0}, {x + w, y0}, {x + w, 0.6f}, {x + w + 0.26f, y1}, {x + 0.26f, y1}, {x, 0.6f}}; };
    f.push_back({rib(0.02f, 0.9f, 0.03f, 0.95f), 0.45f, 0.04f, "link"});
    f.push_back({rib(0.07f, 0.24f, 0.06f, 0.93f), 1, 0.05f, "pad"});
    f.push_back({rib(0.38f, 0.2f, 0.06f, 0.93f), 0.82f, 0.05f, "pad"});
    f.push_back({rib(0.65f, 0.2f, 0.06f, 0.93f), 0.82f, 0.05f, "pad"});
  } else if (pattern == "inset") {  // UEF field engineer: square pads with a block let in
    f.push_back({cut(0.03f, 0.04f, 0.97f, 0.96f, 0.1f, 0.1f), 0.85f, 0.06f, "pad"});
    f.push_back({box(0.58f, 0.26f, 1.02f, 0.74f), 0.3f, 0.03f, "link"});
    f.push_back({cut(0.65f, 0.33f, 0.9f, 0.67f, 0.03f, 0.04f), 1, 0.04f, "pad"});
    f.push_back({box(0.16f, 0.2f, 0.2f, 0.8f), 0.6f, 0.02f, "link"});
  } else if (pattern == "octagon") {  // Cybran: eight-sided links, one inside the other
    f.push_back({cut(0.03f, 0.04f, 0.97f, 0.96f, 0.22f, 0.22f), 0.62f, 0.07f, "link"});
    f.push_back({P{{0.2f, 0.26f}, {0.34f, 0.15f}, {0.84f, 0.2f}, {0.84f, 0.8f}, {0.34f, 0.85f}, {0.2f, 0.74f}}, 0.22f, 0.03f, "link"});
    f.push_back({P{{0.28f, 0.32f}, {0.39f, 0.23f}, {0.77f, 0.28f}, {0.77f, 0.72f}, {0.39f, 0.77f}, {0.28f, 0.68f}}, 1, 0.07f, "pad"});
  } else if (pattern == "grille") {  // Cybran tanks: narrow bars over three rails
    for (float y : {0.18f, 0.5f, 0.82f}) f.push_back({box(-0.1f, y - 0.07f, 1.1f, y + 0.07f), 0.5f, 0.04f, "link"});
    f.push_back({cut(0.1f, 0.03f, 0.44f, 0.97f, 0.08f, 0.03f), 1, 0.06f, "pad"});
    f.push_back({cut(0.6f, 0.08f, 0.86f, 0.92f, 0.06f, 0.03f), 0.78f, 0.06f, "pad"});
  } else if (pattern == "zigzag") {  // Cybran engineers' tires: a W across
    f.push_back({box(-0.1f, 0, 1.1f, 1), 0.4f, 0.03f, "link"});
    f.push_back({P{{0, 0.02f}, {0.45f, 0.26f}, {0.02f, 0.5f}, {0.45f, 0.74f}, {0, 0.98f}, {0.5f, 0.98f}, {0.95f, 0.74f}, {0.52f, 0.5f}, {0.95f, 0.26f}, {0.5f, 0.02f}}, 1, 0.07f, "pad"});
  } else if (pattern == "slats") {  // Aeon artillery: bevelled slats
    f.push_back({box(-0.1f, 0.02f, 1.1f, 0.98f), 0.1f, 0.02f, "link"});
    f.push_back({cut(0.07f, 0.05f, 0.93f, 0.95f, 0.08f, 0.03f), 1, 0.26f, "pad"});
  } else if (pattern == "tiles") {  // Aeon tank: pale tiles with a curved line let in
    f.push_back({cut(0.06f, 0.05f, 0.94f, 0.95f, 0.07f, 0.07f), 0.95f, 0.05f, "pad"});
    P line;
    for (int i = 0; i <= 8; ++i) line.push_back({0.62f + 0.2f * std::sin(kPi * static_cast<float>(i) / 8), 0.12f + 0.76f * static_cast<float>(i) / 8});
    for (int i = 8; i >= 0; --i) line.push_back({0.53f + 0.2f * std::sin(kPi * static_cast<float>(i) / 8), 0.12f + 0.76f * static_cast<float>(i) / 8});
    f.push_back({line, 0.05f, 0.03f, "lit"});
  } else if (pattern == "arrows") {  // Seraphim: white arrowheads, one in the other, level with the metal round them
    f.push_back({box(-0.1f, 0.01f, 1.1f, 0.99f), 0.72f, 0.02f, "link"});
    const P arrow = {{0.02f, 0.05f}, {0.36f, 0.05f}, {0.66f, 0.2f}, {0.96f, 0.5f}, {0.66f, 0.8f}, {0.36f, 0.95f}, {0.02f, 0.95f}, {0.24f, 0.74f}, {0.4f, 0.5f}, {0.24f, 0.26f}};
    P round = arrow;
    for (auto& p : round) p = {0.45f + (p[0] - 0.45f) * 1.1f, 0.5f + (p[1] - 0.5f) * 1.05f};
    f.push_back({round, 0.15f, 0.02f, "lit"}), f.push_back({arrow, 1, 0.1f, "pad"});
  }
  return f;
}

struct Maker {  // triangles that look away from `inside`
  RawPart* raw;
  int bone;
  void Face(Vec3 a, Vec3 b, Vec3 c, Vec3 out, int role) {
    const bool flip = Dot(Cross(b - a, c - a), out) < 0;
    const uint32_t i = raw->Add(a, bone), j = raw->Add(b, bone), k = raw->Add(c, bone);
    raw->Face(i, j, k, role, flip);
  }
  void Quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 out, int role) { Face(a, b, c, out, role), Face(a, c, d, out, role); }
  // rings of as many points, from its foot to its top; closed above
  void Loft(const std::vector<std::vector<Vec3>>& rings, int role, int top) {
    const size_t n = rings[0].size();
    Vec3 inside;
    for (const auto& r : rings)
      for (Vec3 p : r) inside += p * (1.0f / static_cast<float>(n * rings.size()));
    for (size_t k = 0; k + 1 < rings.size(); ++k)
      for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const Vec3 a = rings[k][i], b = rings[k][j], c = rings[k + 1][j], d = rings[k + 1][i];
        Quad(a, b, c, d, (a + b + c + d) * 0.25f - inside, role);
      }
    const auto& last = rings.back();
    for (size_t i = 1; i + 1 < n; ++i) Face(last[0], last[i], last[i + 1], last[0] + last[i] + last[i + 1] - inside * 3, top);
  }
};

}  // namespace

bool TreadShape::SameLinks(const TreadShape& o) const {
  return pattern == o.pattern && forms == o.forms && points == o.points && runs == o.runs && linkTone == o.linkTone && padTone == o.padTone && litTone == o.litTone && std::fabs(LinkLength(*this) - LinkLength(o)) < LinkLength(*this) * 0.04f && columns == o.columns &&
         std::fabs(width - o.width) < width * 0.05f && linkGap == o.linkGap && bar == o.bar && relief == o.relief && wear == o.wear && lit == o.lit && bolts == o.bolts;
}

bool ReadWheel(const JsonValue& v, WheelShape* shape, std::string* why) {
  WheelShape s = *shape;
  ReadShape(v, kWheelValues, kWheelWords, &s);
  if (!OneOf(s.pattern, {"none", "blocks", "chevron", "zigzag", "ribs", "paddles"})) return *why = "pattern is none, blocks, chevron, zigzag, ribs or paddles", false;
  if (!OneOf(s.face, {"disc", "spokes", "dish", "armor", "rings"})) return *why = "face is disc, spokes, dish, armor or rings", false;
  if (!OneOf(s.points, {"forward", "reverse"}) || !OneOf(s.runs, {"forward", "reverse"})) return *why = "points and runs are forward or reverse", false;
  return *shape = s, true;
}
bool ReadTread(const JsonValue& v, TreadShape* shape, std::string* why) {
  TreadShape s = *shape;
  ReadShape(v, kTreadValues, kTreadWords, &s);
  if (v["forms"].kind == JsonValue::Array) {
    s.forms.clear();
    for (const JsonValue& f : v["forms"].items) {
      LinkForm k;
      for (const JsonValue& p : f["points"].items)
        if (p.items.size() == 2) k.points.push_back({std::clamp(static_cast<float>(p.items[0].number), -1.0f, 2.0f), std::clamp(static_cast<float>(p.items[1].number), -0.5f, 1.5f)});
      k.height = std::clamp(static_cast<float>(f["height"].NumberOr(1)), 0.0f, 1.0f), k.slope = std::clamp(static_cast<float>(f["slope"].NumberOr(0.05)), 0.005f, 0.6f), k.part = f["part"].StringOr("pad");
      if (k.points.size() < 3 || k.points.size() > 64 || !OneOf(k.part, {"link", "pad", "lit"})) return *why = "a form has 3 to 64 points [along, across], a height, a slope, and part link, pad or lit", false;
      s.forms.push_back(k);
    }
    if (s.forms.size() > 40) return *why = "a link has 40 forms at most", false;
    if (!s.forms.empty() && v["pattern"].kind != JsonValue::String) s.pattern = "own";
  }
  if (s.pattern == "own" ? s.forms.empty() : !OneOf(s.pattern, {"pads", "bars", "blocks", "chevron", "claws", "scales"}) && FormsOf(s.pattern).empty())
    return *why = "pattern is pads, bars, blocks, chevron, claws, scales, lock, bent, inset, octagon, grille, zigzag, slats, tiles or arrows, or own with forms", false;
  if (!OneOf(s.driveAt, {"front", "rear"})) return *why = "drive_at is front or rear", false;
  if (!OneOf(s.points, {"forward", "reverse"}) || !OneOf(s.runs, {"forward", "reverse"})) return *why = "points and runs are forward or reverse", false;
  s.roads = std::round(s.roads), s.rollers = std::round(s.rollers), s.columns = std::round(s.columns), s.bolts = std::round(s.bolts), s.skirtPlates = std::round(s.skirtPlates);
  return *shape = s, true;
}
std::string WheelJson(const WheelShape& s) { return ShapeJson(s, kWheelValues, kWheelWords); }
std::string TreadJson(const TreadShape& s) {
  std::string out = ShapeJson(s, kTreadValues, kTreadWords), forms;
  if (s.forms.empty()) return out;
  for (const LinkForm& f : s.forms) {
    std::string points;
    char text[64];
    for (const auto& p : f.points) std::snprintf(text, sizeof text, "%s[%.4g,%.4g]", points.empty() ? "" : ",", static_cast<double>(p[0]), static_cast<double>(p[1])), points += text;
    std::snprintf(text, sizeof text, "],\"height\":%.4g,\"slope\":%.4g", static_cast<double>(f.height), static_cast<double>(f.slope));
    forms += (forms.empty() ? "{\"points\":[" : ",{\"points\":[") + points + text + ",\"part\":" + Quoted(f.part) + "}";
  }
  out.insert(out.size() - 1, ",\"forms\":[" + forms + "]");
  return out;
}

void AddWheel(const WheelShape& s, const WheelTones& tones, const WheelSeat& seat, float detail, int level, RawPart* raw) {
  Maker make{raw, seat.bone};
  const Vec3 up = Cross(seat.out, seat.ahead);
  const float r = seat.radius, w = seat.width, half = w * 0.5f;
  const int sides = std::clamp(static_cast<int>(std::lround(28 * std::sqrt(detail))) >> (level > 1 ? 2 : level), 6, 48);
  auto at = [&](float x, float far, float angle) { return seat.at + seat.out * x + seat.ahead * (far * std::cos(angle)) + up * (far * std::sin(angle)); };
  if (level > 1) {  // from afar a plain drum: tire, rim, hub
    const int n = level > 2 ? 8 : 10;
    const int tread = s.tire > 0 ? tones.tire : tones.rim;
    const float in = r * std::clamp(1 - std::max(s.tire, 0.1f), 0.3f, 0.9f);
    for (int i = 0; i < n; ++i) {
      const float a = 2 * kPi * static_cast<float>(i) / static_cast<float>(n), b = 2 * kPi * static_cast<float>(i + 1) / static_cast<float>(n);
      make.Quad(at(-half, r, a), at(half, r, a), at(half, r, b), at(-half, r, b), seat.ahead * std::cos((a + b) * 0.5f) + up * std::sin((a + b) * 0.5f), tread);
      make.Quad(at(half, r, a), at(half, in, a), at(half, in, b), at(half, r, b), seat.out, tread);
      make.Face(at(half, in, a), at(half, in, b), at(half, 0, 0), seat.out, s.cap > 0 ? tones.cap : tones.rim);
      make.Face(at(-half, r, a), at(-half, r, b), at(-half, 0, 0), seat.out * -1.0f, tread);
    }
    return;
  }
  const bool rolls = s.pattern != "none" && s.tire > 0 && level == 0;  // (its blocks stand on the tire: the whole stays as large as asked)
  const float block = rolls ? s.blockHeight * r : 0, tooth = s.teeth >= 3 ? s.tooth * r : 0, outer = r - block - tooth;
  const float tire = s.tire * r, rim = std::max(outer - tire, r * 0.2f), hub = std::min(s.hub * r, rim * 0.85f), round = std::min(s.shoulder * tire, half * 0.5f);
  const float deep = level > 1 ? 0 : s.dish * std::min(w, r), hubOut = level > 1 ? 0 : s.hubOut * r;
  const float ring = level > 1 ? 0 : std::min(s.ring * r, (rim - hub) * 0.6f);
  // its side from the hub's middle out to the tire, over it, and down the other side
  struct Step {
    float x, far;
    int role;  // of what comes after it
  };
  std::vector<Step> path;
  const float face = half - deep;  // (a negative dish stands out)
  auto side = [&](float way, bool outside) {
    std::vector<Step> one;
    const float lip = rim * 0.92f, f = outside ? face : half * 0.85f;
    one.push_back({f + (outside ? hubOut : 0), 0, tones.hub});
    one.push_back({f + (outside ? hubOut : 0), hub * 0.82f, tones.hub});
    one.push_back({f + (outside ? hubOut * 0.75f : 0), hub, tones.hub});
    if (outside && ring > 0) {
      one.push_back({f, hub, tones.dark}), one.push_back({f - w * 0.02f, hub * 1.03f, tones.ring}), one.push_back({f - w * 0.02f, hub + ring, tones.dark}), one.push_back({f, hub + ring * 1.05f, tones.rim});
    } else one.push_back({f, hub * 1.02f, tones.rim});
    one.push_back({s.face == "dish" && outside ? (f + half) * 0.5f : f, s.face == "dish" ? (hub + lip) * 0.6f : lip * 0.96f, tones.rim});
    if (s.face == "dish") one.push_back({half * 0.97f, lip * 0.96f, tones.rim});
    one.push_back({half * 0.97f, lip, tones.rim});
    one.push_back({half * 0.97f, rim, s.tire > 0 ? tones.tire : tones.rim});
    if (s.tire > 0) one.push_back({half, rim + (outer - rim) * 0.12f, tones.tire}), one.push_back({half, outer - round, tones.tire});
    one.push_back({half - round, outer, s.tire > 0 ? tones.tire : tones.rim});
    if (level == 0 && round > 0 && s.tire > 0) one.insert(one.end() - 1, {half - round * 0.29f, outer - round * 0.29f, tones.tire});
    for (Step& k : one) k.x *= way;
    return one;
  };
  path = side(1, true);
  if (s.split > 0 && level < 2) {
    const float gap = s.split * half, in = std::max(outer - tire * 1.4f, hub);
    path.push_back({gap, outer, tones.dark}), path.push_back({gap, in, tones.dark}), path.push_back({-gap, in, tones.dark}), path.push_back({-gap, outer, s.tire > 0 ? tones.tire : tones.rim});
  }
  std::vector<Step> back = side(-1, false);
  std::reverse(back.begin(), back.end());
  for (size_t i = 0; i < back.size(); ++i) {  // (a step's role is of what comes after it: one on, the other way)
    const int role = i + 1 < back.size() ? back[i + 1].role : tones.hub;
    path.push_back({back[i].x, back[i].far, role});
  }
  for (size_t k = 0; k + 1 < path.size(); ++k) {
    const Step &a = path[k], &b = path[k + 1];
    const float dx = b.x - a.x, dr = b.far - a.far;
    if (std::fabs(dx) + std::fabs(dr) < r * 1e-5f) continue;
    for (int i = 0; i < sides; ++i) {
      const float p = 2 * kPi * static_cast<float>(i) / static_cast<float>(sides), q = 2 * kPi * static_cast<float>(i + 1) / static_cast<float>(sides), m = (p + q) * 0.5f;
      const Vec3 out = seat.out * dr + (seat.ahead * std::cos(m) + up * std::sin(m)) * -dx;
      if (a.far < r * 1e-5f) make.Face(at(a.x, 0, 0), at(b.x, b.far, p), at(b.x, b.far, q), out, a.role);
      else if (b.far < r * 1e-5f) make.Face(at(a.x, a.far, p), at(a.x, a.far, q), at(b.x, 0, 0), out, a.role);
      else make.Quad(at(a.x, a.far, p), at(a.x, a.far, q), at(b.x, b.far, q), at(b.x, b.far, p), out, a.role);
    }
  }
  if (level > 1) return;
  const float lip = rim * 0.92f;
  if (tooth > 0) {
    const int n = std::max(static_cast<int>(std::lround(s.teeth)), 3);
    for (int i = 0; i < n; ++i)
      for (float x : {-0.62f, 0.62f}) {
        const float a = 2 * kPi * static_cast<float>(i) / static_cast<float>(n), wide = kPi / static_cast<float>(n) * 0.62f, x0 = x * half - w * 0.09f, x1 = x * half + w * 0.09f;
        auto ringOf = [&](float far, float open) { return std::vector<Vec3>{at(x0, far, a - open), at(x1, far, a - open), at(x1, far, a + open), at(x0, far, a + open)}; };
        make.Loft({ringOf(outer * 0.97f, wide), ringOf(outer + tooth * 0.45f, wide * 0.8f), ringOf(outer + tooth, wide * 0.35f)}, tones.rim, tones.rim);
      }
  }
  if (level) return;
  if (rolls) {  // the tire's blocks, each a little curved
    const int n = std::max(static_cast<int>(std::lround(s.blocks * std::sqrt(detail))), 6);
    const float way = s.points == "reverse" ? -1.0f : 1.0f;
    auto lay = [&](float x0, float x1, float from, float to, float lean) {  // `lean`: how far its outer end stays behind
      std::vector<std::vector<Vec3>> rings;
      for (const auto& [far, in] : {std::pair{outer - block * 0.6f, 0.0f}, std::pair{outer + block * 0.7f, 0.0f}, std::pair{outer + block, 0.14f}}) {
        const float cut = (to - from) * 0.5f * in, dx = std::min((x1 - x0) * 0.5f, w * 0.1f) * in;
        rings.push_back({at(x0 + dx, far, (from + cut) * way), at(x1 - dx, far, (from + cut + lean) * way), at(x1 - dx, far, (to - cut + lean) * way), at(x0 + dx, far, (to - cut) * way)});
      }
      make.Loft(rings, tones.tire, tones.tire);
    };
    const float step = 2 * kPi / static_cast<float>(n), end = half - round * 0.4f;
    for (int i = 0; i < n; ++i) {
      const float a = step * static_cast<float>(i);
      if (s.pattern == "blocks") lay(w * 0.02f, end, a, a + step * 0.62f, 0), lay(-end, -w * 0.02f, a + step * 0.5f, a + step * 1.12f, 0);
      else if (s.pattern == "chevron") lay(w * 0.01f, end, a, a + step * 0.5f, -step * 0.6f), lay(-end, -w * 0.01f, a - step * 0.6f, a - step * 0.1f, step * 0.6f);
      else if (s.pattern == "zigzag")
        for (int k = 0; k < 4; ++k) lay(-end + end * 0.5f * static_cast<float>(k), -end + end * 0.5f * static_cast<float>(k + 1), a + (k % 2 ? step * 0.5f : 0), a + (k % 2 ? step * 0.95f : step * 0.45f), k % 2 ? -step * 0.5f : step * 0.5f);
      else if (s.pattern == "paddles") lay(-end, end, a, a + step * 0.3f, 0);
      else
        for (int k = -1; k <= 1; ++k) lay(static_cast<float>(k) * half * 0.6f - w * 0.1f, static_cast<float>(k) * half * 0.6f + w * 0.1f, a, a + step * 1.001f, 0);
    }
  }
  auto box = [&](float angle, float from, float to, float wide, float narrow, float x0, float x1, int role) {  // along a spoke
    const Vec3 along = seat.ahead * std::cos(angle) + up * std::sin(angle), across = seat.ahead * -std::sin(angle) + up * std::cos(angle);
    auto ringOf = [&](float x, float in) { return std::vector<Vec3>{seat.at + seat.out * x + along * (from + in) + across * (wide - in), seat.at + seat.out * x + along * (from + in) - across * (wide - in), seat.at + seat.out * x + along * (to - in) - across * (narrow - in), seat.at + seat.out * x + along * (to - in) + across * (narrow - in)}; };
    make.Loft({ringOf(x0, 0), ringOf(x1 - wide * 0.2f, 0), ringOf(x1, wide * 0.2f)}, role, role);
  };
  if (s.face == "spokes")
    for (int i = 0, n = static_cast<int>(std::lround(s.spokes)); i < n; ++i)
      box(2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(n), hub * 0.95f + ring, lip * 0.98f, std::min(hub * 0.45f, rim * 1.6f / static_cast<float>(n)), std::min(hub * 0.3f, rim * 1.1f / static_cast<float>(n)), face - w * 0.02f, std::max(half * 0.9f, face + w * 0.08f), tones.rim);
  auto disc = [&](Vec3 middle, float far, float x0, float x1, int n, float bevel, float turn, int role) {
    auto ringOf = [&](float x, float q) {
      std::vector<Vec3> out;
      for (int i = 0; i < n; ++i) {
        const float a = 2 * kPi * (static_cast<float>(i) + turn) / static_cast<float>(n);
        out.push_back(middle + seat.out * x + seat.ahead * (q * std::cos(a)) + up * (q * std::sin(a)));
      }
      return out;
    };
    make.Loft({ringOf(x0, far), ringOf(x1 - bevel, far), ringOf(x1, far - bevel * 1.6f)}, role, role);
  };
  if (s.face == "armor" && s.cap <= 0) {  // plates round the hub
    const int n = std::max(static_cast<int>(std::lround(s.spokes)), 3);
    for (int i = 0; i < n; ++i) {
      const float a = 2 * kPi * static_cast<float>(i) / static_cast<float>(n), b = 2 * kPi * static_cast<float>(i + 1) / static_cast<float>(n), cut = kPi / static_cast<float>(n) * 0.12f, in = hub * 1.12f + ring, far = lip * 0.97f, top = std::max(half * 0.95f, face + w * 0.06f);
      auto ringOf = [&](float x, float less) { return std::vector<Vec3>{at(x, in + less, a + cut + less / in), at(x, far - less, a + cut * 0.6f + less / far), at(x, far - less, (a + b) * 0.5f), at(x, far - less, b - cut * 0.6f - less / far), at(x, in + less, b - cut - less / in)}; };
      make.Loft({ringOf(face - w * 0.02f, 0), ringOf(top - w * 0.03f, 0), ringOf(top, r * 0.03f)}, tones.rim, tones.rim);
    }
  }
  if (s.face == "rings" && s.cap <= 0) {  // one in the other, stepping in
    const float room = lip * 0.97f - hub * 1.08f - ring;
    for (int i = 0; i < 2 && room > 0; ++i) {
      const float far = hub * 1.08f + ring + room * (i ? 0.46f : 1.0f), in = far - room * 0.3f, x1 = face + (half - face) * (i ? 0.45f : 0.95f), x0 = face - w * 0.01f;
      auto ringOf = [&](float x, float q, int k) { return at(x, q, 2 * kPi * static_cast<float>(k) / static_cast<float>(sides)); };
      const std::array<std::array<float, 2>, 4> cut = {{{x0, far}, {x1, far - room * 0.05f}, {x1, in + room * 0.05f}, {x0, in}}};
      for (int k = 0; k < sides; ++k)
        for (size_t e = 0; e < 3; ++e) {
          const float m = 2 * kPi * (static_cast<float>(k) + 0.5f) / static_cast<float>(sides);
          const Vec3 rim2 = seat.ahead * std::cos(m) + up * std::sin(m), out = e == 1 ? seat.out : rim2 * (e ? -1.0f : 1.0f) + seat.out * 0.01f;
          make.Quad(ringOf(cut[e][0], cut[e][1], k), ringOf(cut[e][0], cut[e][1], k + 1), ringOf(cut[e + 1][0], cut[e + 1][1], k + 1), ringOf(cut[e + 1][0], cut[e + 1][1], k), out, i ? tones.hub : tones.rim);
        }
    }
  }
  if (const int n = static_cast<int>(std::lround(s.lugs)); n > 0) {
    const float size = s.lug * r, far = std::min(hub + ring + (lip - hub - ring) * 0.5f, lip - size * 0.6f);
    for (int i = 0; i < n; ++i) box(2 * kPi * (static_cast<float>(i) + 0.25f) / static_cast<float>(n), far - size * 0.6f, far + size * 0.6f, size * 0.42f, size * 0.55f, face - w * 0.02f, std::max(half, face + hubOut) + r * 0.04f, tones.lug);
  }
  if (s.cap > 0) {
    const float far = s.cap * r, from = std::min(face, half * 0.8f), top = std::max(half + r * 0.06f, face + hubOut + r * 0.03f);
    disc(seat.at, far, from, top, static_cast<int>(std::lround(s.capSides)), r * 0.05f, 0.5f, tones.cap);
    disc(seat.at, far * 0.4f, top - r * 0.01f, top + r * 0.04f, static_cast<int>(std::lround(s.capSides)), r * 0.015f, 0.5f, tones.hub);
  }
  if (const int n = static_cast<int>(std::lround(s.bolts)); n > 0) {
    const bool capped = s.cap > 0;
    const float far = capped ? s.cap * r * 0.72f : std::min((hub + ring + lip) * 0.5f, hub * 1.45f + ring), small = std::min(r * 0.05f, far * 2 / static_cast<float>(n));
    const float x = capped ? std::max(half + r * 0.06f, face + hubOut + r * 0.03f) : face;
    const bool between = s.face == "spokes" || s.face == "armor" ? !capped : false;
    if (!between || s.face == "spokes")
      for (int i = 0; i < n; ++i) {
        const float a = 2 * kPi * static_cast<float>(i) / static_cast<float>(n);
        disc(seat.at + seat.ahead * (far * std::cos(a)) + up * (far * std::sin(a)), small, x - r * 0.02f, x + r * 0.035f, 6, small * 0.25f, 0, tones.hub);
      }
  }
}

TreadLoop LoopOf(const TreadShape& s, float detail, int level) {
  TreadLoop out;
  const float h = s.height, l = s.length;
  out.thick = s.thick * h;
  const float t = out.thick;
  struct Round {
    float z, y, r;
  };
  std::vector<Round> all;
  auto put = [&](const char* kind, float z, float y, float r) { all.push_back({z, y, r}), out.wheels.push_back({kind, z, y, std::max(r - t, r * 0.3f)}); };
  auto end = [&](float size, float lift, float* r, float* y) {
    *r = std::min(size * h, l * 0.96f) * 0.5f;
    *y = std::min(lift * h, h - *r * 2) + *r;
  };
  float rf, yf, rr, yr;
  end(s.front, s.frontLift, &rf, &yf), end(s.rear, s.rearLift, &rr, &yr);
  const float zf = l * 0.5f - rf, zr = -l * 0.5f + rr;
  put(s.driveAt == "front" ? "drive" : "idler", zf, yf, rf);
  put(s.driveAt == "front" ? "idler" : "drive", zr, yr, rr);
  const int roads = static_cast<int>(s.roads);
  const float road = s.roadSize * h * 0.5f, from = -l * 0.5f + s.roadRear * l, to = std::max(l * 0.5f - s.roadFront * l, from);
  // (they keep clear of the wheels at the ends)
  auto clear = [&](float y, float r) { const float need = r + road * 1.04f, by = y - road; return need > std::fabs(by) ? std::sqrt(need * need - by * by) : 0.0f; };
  const float first = std::max(from, zr + clear(yr, rr)), last = std::min(to, zf - clear(yf, rf));
  if (last > first - road * 0.2f)
    for (int i = 0; i < roads; ++i) put("road", roads == 1 ? (first + last) * 0.5f : first + std::max(last - first, 0.0f) * static_cast<float>(i) / static_cast<float>(roads - 1), road, road);
  const float roundest = std::min(road, h * 0.25f);
  all.push_back({from, roundest, roundest}), all.push_back({to, roundest, roundest});  // (where it meets the ground, wheels there or not)
  const int rollers = static_cast<int>(s.rollers);
  const float small = std::min(h * 0.1f + t, road);
  for (int i = 0; i < rollers; ++i) {
    const float u = static_cast<float>(i + 1) / static_cast<float>(rollers + 1);
    put("roller", zr + (zf - zr) * u, s.top * h - small, small);
  }
  if (!rollers && s.top * h > std::max(yf + rf, yr + rr)) {  // (the old one's top, held up without rollers)
    all.push_back({zr + (zf - zr) * 0.3f, s.top * h - small, small}), all.push_back({zr + (zf - zr) * 0.7f, s.top * h - small, small});
  }
  // the outline round all of them, anticlockwise with z to the right: along the ground ahead, up the front, back over the top
  const int sides = std::clamp(static_cast<int>(std::lround(40 * std::sqrt(detail))) >> std::min(level, 2), 10, 64);
  std::vector<std::array<float, 2>> points;
  for (const Round& c : all)
    for (int i = 0; i < sides; ++i) {
      const float a = 2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(sides) , grow = 1 / std::cos(kPi / static_cast<float>(sides));
      points.push_back({c.z + c.r * grow * std::cos(a), c.y + c.r * grow * std::sin(a)});
    }
  std::sort(points.begin(), points.end());
  points.erase(std::unique(points.begin(), points.end()), points.end());
  auto left = [](const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 1e-9f; };
  std::vector<std::array<float, 2>> hull;
  for (int pass = 0; pass < 2; ++pass) {
    const size_t begin = hull.size();
    for (size_t i = 0; i < points.size(); ++i) {
      const auto& p = points[pass ? points.size() - 1 - i : i];
      while (hull.size() >= begin + 2 && !left(hull[hull.size() - 2], hull.back(), p)) hull.pop_back();
      hull.push_back(p);
    }
    hull.pop_back();
  }
  for (size_t i = 0; i < hull.size(); ++i) {
    const auto a = hull[i], b = hull[(i + 1) % hull.size()];
    const float far = std::hypot(b[0] - a[0], b[1] - a[1]);
    if (far < h * 1e-4f) continue;
    out.points.push_back(a);
    const bool above = b[0] < a[0] - far * 0.6f;
    const int cut = above && s.sag > 0 && far > h * 0.25f && level < 2 ? 6 : 1;
    for (int k = 1; k < cut; ++k) {
      const float u = static_cast<float>(k) / static_cast<float>(cut);
      out.points.push_back({a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u - s.sag * h * 4 * u * (1 - u)});
    }
  }
  for (size_t i = 0; i < out.points.size(); ++i) out.length += std::hypot(out.points[(i + 1) % out.points.size()][0] - out.points[i][0], out.points[(i + 1) % out.points.size()][1] - out.points[i][1]);
  return out;
}

float FitLoop(const std::vector<std::array<float, 2>>& outline, TreadShape* shape) {
  constexpr int kWays = 72;
  std::array<float, 2> low = outline[0], high = low;
  for (const auto& p : outline) low = {std::min(low[0], p[0]), std::min(low[1], p[1])}, high = {std::max(high[0], p[0]), std::max(high[1], p[1])};
  shape->length = high[0] - low[0], shape->height = high[1] - low[1];
  const float middle = (low[0] + high[0]) * 0.5f;
  // how far each goes in so many directions
  float old[kWays];
  auto way = [](int i) { return std::array<float, 2>{std::cos(2 * kPi * static_cast<float>(i) / kWays), std::sin(2 * kPi * static_cast<float>(i) / kWays)}; };
  for (int i = 0; i < kWays; ++i) {
    old[i] = -1e9f;
    for (const auto& p : outline) old[i] = std::max(old[i], (p[0] - middle) * way(i)[0] + (p[1] - low[1]) * way(i)[1]);
  }
  TreadShape s = *shape;
  s.sag = 0, s.rollers = 0, s.roadSize = std::min(s.roadSize, 0.3f);
  auto off = [&](const TreadShape& t) {
    const TreadLoop loop = LoopOf(t, 0.3f, 1);
    float sum = 0;
    for (int i = 0; i < kWays; ++i) {
      float far = -1e9f;
      for (const auto& p : loop.points) far = std::max(far, p[0] * way(i)[0] + p[1] * way(i)[1]);
      sum += (far - old[i]) * (far - old[i]);
    }
    return std::sqrt(sum / kWays) / t.height;
  };
  TreadShape best = s;
  float least = 1e9f;
  float TreadShape::*const values[] = {&TreadShape::front, &TreadShape::frontLift, &TreadShape::rear, &TreadShape::rearLift, &TreadShape::roadFront, &TreadShape::roadRear, &TreadShape::top};
  const float most[] = {1, 0.8f, 1, 0.8f, 0.5f, 0.5f, 1}, fewest[] = {0.2f, 0, 0.2f, 0, 0.04f, 0.04f, 0.3f};
  for (float begins : {0.85f, 0.5f}) {
    TreadShape t = s;
    t.front = t.rear = begins, t.frontLift = t.rearLift = (1 - begins) * 0.5f, t.top = 0.9f, t.roadFront = t.roadRear = 0.2f;
    float now = off(t);
    for (float step = 0.16f; step > 0.008f; step *= 0.55f)
      for (int round = 0; round < 6; ++round) {
        const float before = now;
        for (size_t k = 0; k < 7; ++k)
          for (float by : {step, -step}) {
            TreadShape u = t;
            u.*values[k] = std::clamp(u.*values[k] + by, fewest[k], most[k]);
            if (const float f = off(u); f < now - 1e-6f) now = f, t = u;
          }
        if (before - now < 1e-5f) break;
      }
    if (now < least) least = now, best = t;
  }
  for (float TreadShape::*v : values) shape->*v = best.*v;
  // its road wheels as large as asked, or as the loop has room for; as many as fit side by side
  if (shape->roads > 0) {
    for (best.roads = 2; shape->roadSize > 0.3f; shape->roadSize -= 0.04f)
      if (best.roadSize = shape->roadSize; off(best) < least + 0.012f) break;
    auto fits = [&](float size) {  // how many, and a part
      best.roadSize = size;
      float first = 1e9f, last = -1e9f;
      for (const TreadWheel& w : LoopOf(best, 0.3f, 1).wheels)
        if (w.kind == "road") first = std::min(first, w.z), last = std::max(last, w.z);
      return last < first ? 0.0f : (last - first) / (size * shape->height * 1.02f) + 1;
    };
    float size = shape->roadSize, many = fits(size);
    if (many - std::floor(many) > 0.4f)  // (a gap: a little smaller, one more)
      while (size > 0.25f && fits(size) < std::ceil(many)) size -= 0.02f;
    shape->roadSize = size, shape->roads = std::clamp(std::floor(fits(size)), 0.0f, 12.0f);
  }
  return least;
}

float LinkLength(const TreadShape& s) {
  const float loop = LoopOf(s, 0.6f, 0).length, wanted = std::max(s.link * s.width, loop / 400);
  return loop / std::max(std::round(loop / std::max(wanted, 1e-6f)), 3.0f);
}

int StripLinks(const TreadShape& s, int width, int height) {
  const float texel = s.width / std::max(s.columns, 1.0f) / static_cast<float>(height);  // (as long as it is high)
  return std::clamp(static_cast<int>(std::lround(static_cast<float>(width) * texel / LinkLength(s) / 4)) * 4, 4, 400);
}

Strip DrawStrip(const TreadShape& s, const KitRole& link, const KitRole& pad, const KitRole& lit, int width, int height, int links) {
  Strip out;
  out.width = width, out.height = height, out.links = links;
  const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
  out.colors.resize(count), out.materials.resize(count), out.normals.resize(count);
  const float length = LinkLength(s), across = s.width / std::max(s.columns, 1.0f);
  struct Texel {
    float high = 0, raised = 0, bolt = 0, lit = 0;  // raised: on a pad
  };
  const std::vector<LinkForm> forms = s.pattern == "own" ? s.forms : FormsOf(s.pattern);
  // one link: u along it, v across one column; lengths in links where they matter (an edge is as wide both ways)
  const float square = across / length;  // how many link lengths a column is wide
  auto look = [&](float u, float v) {
    Texel t;
    if (!forms.empty()) {
      for (const LinkForm& f : forms)
        for (int shift = -1; shift <= 1; ++shift) {
          const float x = u + static_cast<float>(shift), y = v * square;
          float nearest = 1e9f;
          bool in = false;
          for (size_t i = 0, j = f.points.size() - 1; i < f.points.size(); j = i++) {
            const float ax = f.points[j][0], ay = f.points[j][1] * square, bx = f.points[i][0], by = f.points[i][1] * square, dx = bx - ax, dy = by - ay;
            const float k = std::clamp(((x - ax) * dx + (y - ay) * dy) / std::max(dx * dx + dy * dy, 1e-12f), 0.0f, 1.0f);
            nearest = std::min(nearest, std::hypot(x - ax - dx * k, y - ay - dy * k));
            if ((ay > y) != (by > y) && x < ax + (y - ay) / (by - ay) * dx) in = !in;
          }
          if (!in) continue;
          const float w = Smooth(0, f.slope, nearest);
          t.high += (f.height - t.high) * w, t.raised += ((f.part == "pad" ? 1.0f : 0.0f) - t.raised) * w, t.lit += ((f.part == "lit" ? 1.0f : 0.0f) - t.lit) * w;
        }
      return t;
    }
    const float c = std::fabs(v * 2 - 1);  // 0 in the middle, 1 at its sides
    float p = u;
    if (s.pattern == "chevron") p = Part(u + 0.55f * c);
    if (s.pattern == "claws") p = Part(u - 0.6f * (1 - c) + (c > 0.5f ? 0.25f * (c - 0.5f) : 0));
    const float gap = s.linkGap * 0.5f, e = 0.05f, d = std::min(p, 1 - p), rim = (1 - std::fabs(v * 2 - 1)) * 0.5f * square;
    const float body = Smooth(gap, gap + e, d) * Smooth(0.0f, e, rim);  // the link itself
    float top = 0;
    const float from = 0.5f - s.bar * 0.5f, to = 0.5f + s.bar * 0.5f, side = Smooth(0.07f, 0.07f + e, rim);
    auto bar = [&](float q, float a, float b) { return Smooth(a - e * 0.5f, a + e * 0.5f, q) * (1 - Smooth(b - e * 0.5f, b + e * 0.5f, q)); };
    if (s.pattern == "pads") {
      const float in = gap + (1 - s.bar) * 0.25f;
      top = Smooth(in, in + e, d) * side * (1 - 0.45f * bar(p, 0.47f, 0.53f) * Smooth(0.16f * square, 0.16f * square + e, rim));  // (a shallow groove across its middle)
    } else if (s.pattern == "bars" || s.pattern == "chevron") {
      top = bar(p, from, to) * side;
    } else if (s.pattern == "blocks") {  // two rubber blocks, one behind the other
      const float q = v < 0.5f ? p : Part(p + 0.5f), mid = std::fabs(v - 0.5f) * square;
      top = bar(q, from, to) * side * Smooth(0.05f, 0.05f + e, mid);
    } else if (s.pattern == "claws") {  // pointed ahead, narrower to its sides
      top = bar(p, from + 0.12f * c, to - 0.16f * c) * side;
    } else {  // scales: each rises towards the next and lies over it
      top = Smooth(gap, gap + e, p) * side * (0.35f + 0.65f * p);
    }
    t.raised = s.pattern == "scales" ? Smooth(0.5f, 0.9f, top) : top;
    t.high = body * (0.4f + 0.6f * top);
    for (int k = 0, n = static_cast<int>(s.bolts) * 2; k < n && s.pattern != "scales"; ++k) {  // beside the raised part, or on a pad
      const float x = s.pattern == "pads" ? (k % 2 ? 0.72f : 0.28f) : (from * 0.5f + gap * 0.25f), y = (static_cast<float>(k) + 0.5f) / static_cast<float>(n);
      const float bx = s.pattern == "pads" ? x : x, dist = std::hypot(p - bx, (v - y) * square), size = std::min({0.07f, square * 0.3f / static_cast<float>(n), s.pattern == "pads" ? 0.07f : from * 0.35f});
      if (size < 0.015f) continue;
      const float dome = 1 - Smooth(size * 0.75f, size, dist), moat = 1 - Smooth(size * 1.1f, size * 1.6f, dist);
      t.bolt = std::max(t.bolt, dome);
      t.high = t.high - 0.1f * moat * (1 - dome) * body + 0.07f * dome * body;
    }
    t.high = std::clamp(t.high, 0.0f, 1.0f);
    return t;
  };
  auto noise = [&](float x, float y, int wrap) {  // soft, the same again after `wrap`
    auto hash = [wrap](int a, int b) {
      uint32_t h = static_cast<uint32_t>((a % wrap + wrap) % wrap) * 374761393u + static_cast<uint32_t>(b) * 668265263u;
      h = (h ^ (h >> 13)) * 1274126177u;
      return static_cast<float>((h ^ (h >> 16)) & 0xffff) / 65535;
    };
    const int a = static_cast<int>(std::floor(x)), b = static_cast<int>(std::floor(y));
    const float u = Smooth(0, 1, x - static_cast<float>(a)), v = Smooth(0, 1, y - static_cast<float>(b));
    return (hash(a, b) * (1 - u) + hash(a + 1, b) * u) * (1 - v) + (hash(a, b + 1) * (1 - u) + hash(a + 1, b + 1) * u) * v;
  };
  std::vector<Texel> texels(count);
  constexpr int kFine = 3;
  // (one link drawn fine, then laid along the strip)
  const int along = std::clamp(width / std::max(links, 1), 16, 512) * 2, over = height * 2;
  std::vector<Texel> one(static_cast<size_t>(along) * static_cast<size_t>(over));
  const bool back = (s.points == "reverse") != (s.runs == "reverse");  // (a belt that runs the other way lies the other way round on its strip)
  for (int y = 0; y < over; ++y)
    for (int x = 0; x < along; ++x) one[static_cast<size_t>(y) * static_cast<size_t>(along) + static_cast<size_t>(x)] = look((static_cast<float>(back ? along - 1 - x : x) + 0.5f) / static_cast<float>(along), (static_cast<float>(y) + 0.5f) / static_cast<float>(over));
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      Texel sum;
      for (int k = 0; k < kFine * kFine; ++k) {
        const float u = (static_cast<float>(x) + (static_cast<float>(k % kFine) + 0.5f) / kFine) / static_cast<float>(width) * static_cast<float>(links), v = (static_cast<float>(y) + (static_cast<float>(k / kFine) + 0.5f) / kFine) / static_cast<float>(height);
        const Texel& t = one[static_cast<size_t>(std::min(static_cast<int>(v * static_cast<float>(over)), over - 1)) * static_cast<size_t>(along) + static_cast<size_t>(std::min(static_cast<int>(Part(u) * static_cast<float>(along)), along - 1))];
        sum.high += t.high, sum.raised += t.raised, sum.bolt += t.bolt, sum.lit += t.lit;
      }
      const float share = 1.0f / (kFine * kFine);
      texels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = {sum.high * share, sum.raised * share, sum.bolt * share, sum.lit * share};
    }
  auto on = [&](int x, int y) -> const Texel& { return texels[static_cast<size_t>(std::clamp(y, 0, height - 1)) * static_cast<size_t>(width) + static_cast<size_t>((x % width + width) % width)]; };
  auto texel = [](float r, float g, float b, float a) {
    uint32_t packed = 0;
    const float all[4] = {r, g, b, a};
    for (int i = 0; i < 4; ++i) packed |= static_cast<uint32_t>(std::lround(std::clamp(all[i], 0.0f, 1.0f) * 255)) << (8 * i);
    return packed;
  };
  const float long_ = length * static_cast<float>(links) / static_cast<float>(width), wide = across / static_cast<float>(height), deep = s.relief * length;
  const float bright[3] = {0.56f, 0.55f, 0.53f}, dirt[3] = {0.10f, 0.088f, 0.075f};
  const int reach = std::max(1, static_cast<int>(std::lround(static_cast<float>(width) / static_cast<float>(links) * 0.05f)));
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      const Texel& t = on(x, y);
      const float du = (on(x + 1, y).high - on(x - 1, y).high) * deep / (2 * long_), dv = (on(x, y + 1).high - on(x, y - 1).high) * deep / (2 * wide);
      const float size = 1 / std::sqrt(1 + du * du + dv * dv);
      const float around = (on(x + reach, y).high + on(x - reach, y).high + on(x, y + reach).high + on(x, y - reach).high) * 0.25f;
      const float grain = noise(static_cast<float>(x) * 0.35f, static_cast<float>(y) * 0.35f, std::max(static_cast<int>(static_cast<float>(width) * 0.35f), 1)), blotch = noise(static_cast<float>(x) * 16 / static_cast<float>(width) * 4, static_cast<float>(y) * 0.05f, 64);
      // bright along a raised edge, dirt where it lies low
      const float edge = std::clamp((t.high - around) * 5, 0.0f, 1.0f) * s.wear * (0.55f + 0.45f * grain) * Smooth(0.45f, 0.8f, t.high);
      const float low = (1 - Smooth(0.12f, 0.42f, t.high)) * (0.8f + 0.2f * blotch), light = s.lit > 0 ? (forms.empty() ? 1 - Smooth(0.03f, 0.16f, t.high) : t.lit > 0 || std::any_of(forms.begin(), forms.end(), [](const LinkForm& f) { return f.part == "lit"; }) ? t.lit : 1 - Smooth(0.03f, 0.16f, t.high)) : 0;
      const float metal = std::clamp((1 - t.raised) * link.metal + t.raised * pad.metal, 0.0f, 1.0f);
      const bool army = t.raised > 0.5f ? pad.army : link.army;
      const float worn = metal > 0.3f ? edge : edge * 0.25f;  // (rubber only greys)
      float color[3];
      for (size_t i = 0; i < 3; ++i) {
        float c = link.color[i] * (1 - t.raised) + pad.color[i] * t.raised;
        c *= 0.9f + 0.14f * grain + 0.08f * (blotch - 0.5f);
        c += (bright[i] - c) * worn * 0.75f;
        c += (dirt[i] * (0.8f + 0.4f * blotch) - c) * low * 0.75f;
        color[i] = c + (lit.color[i] - c) * light * s.lit;
      }
      const size_t i = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
      const float rough = std::clamp((link.roughness * (1 - t.raised) + pad.roughness * t.raised) + 0.12f * (grain - 0.5f) - 0.18f * worn + 0.3f * low, 0.12f, 0.97f);
      out.colors[i] = texel(color[0], color[1], color[2], t.high);
      out.materials[i] = texel(metal * (1 - 0.7f * low), rough, light * s.lit * std::max(lit.glow, 0.3f), army ? (1 - low) * (1 - worn) : 0);
      out.normals[i] = texel(0.5f, 0.5f - 0.5f * dv * size, 1, 0.5f - 0.5f * du * size);
    }
  return out;
}

}  // namespace maptool
