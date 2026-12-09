// [barrels] Barrels (unit_parts.h): a row of sections along a line, and the old barrels of a unit's weapon that one is put in place of.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../json.h"
#include "unit_parts.h"

namespace maptool {

std::string Quoted(const std::string& text);  // (map_commands.h)

using render::JsonValue;
using render::Vec3;

namespace {

constexpr float kPi = 3.14159265f;
const char* const kShapes[] = {"tube", "jacket", "cone", "collar", "ribs", "light", "vents", "brake"};

bool Long(const BarrelSection& s) { return s.shape == "tube" || s.shape == "jacket" || s.shape == "cone"; }  // (these take up what length is left)

// A cross-section's corner: where it lies, the flat sides or the round at distance 1, and whether an opening cuts it deeper.
struct Station {
  float x = 0, y = 0;
  bool open = false;
};

std::vector<Station> Round(int sides) {
  std::vector<Station> out;
  for (int i = 0; i < sides; ++i) {
    const float a = 2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(sides);
    out.push_back({std::cos(a), std::sin(a), false});
  }
  return out;
}

// Flat sides, one straight up; `soft`: its edges are cut off a little.
std::vector<Station> Flats(int sides, bool soft) {
  std::vector<Station> out;
  const float far = 1 / std::cos(kPi / static_cast<float>(sides));
  auto corner = [&](int i) {
    const float a = kPi * 0.5f + 2 * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(sides);
    return Station{far * std::cos(a), far * std::sin(a), false};
  };
  for (int i = 0; i < sides; ++i) {
    const Station c = corner(i), before = corner(i - 1), after = corner(i + 1);
    if (!soft) out.push_back(c);
    else
      for (const Station& o : {before, after}) out.push_back({c.x + (o.x - c.x) * 0.13f, c.y + (o.y - c.y) * 0.13f, false});
  }
  return out;
}

// Round with `count` openings round it.
std::vector<Station> Vented(int count, int fine) {
  std::vector<Station> out;
  for (int i = 0; i < count; ++i)
    for (int half = 0; half < 2; ++half)
      for (int k = 0; k <= fine; ++k) {
        const float a = kPi * 0.5f + 2 * kPi / static_cast<float>(count) * (static_cast<float>(i) - 0.27f + (half ? 0.54f : 0.0f) + (half ? 0.46f : 0.54f) * static_cast<float>(k) / static_cast<float>(fine));
        out.push_back({std::cos(a), std::sin(a), half == 0});
      }
  return out;
}

// Eight flat sides with the left and the right one open.
std::vector<Station> Ported() {
  const std::vector<Station> eight = Flats(8, false);
  std::vector<Station> out;
  for (size_t i = 0; i < eight.size(); ++i) {
    const Station &a = eight[i], &before = eight[(i + 7) % 8], &after = eight[(i + 1) % 8];
    auto side = [](const Station& p, const Station& q) { return std::fabs(p.x + q.x) > 1.9f; };
    if (side(before, a)) out.push_back({a.x, a.y, true});
    out.push_back(a);
    if (side(a, after)) out.push_back({a.x, a.y, true});
  }
  return out;
}

struct Row {
  float at = 0, wide = 0;  // along the line; its radius
  float open = 1;          // the openings' there, times that
  int role = 0;            // of the faces from here to the next row
};

struct Lofter {
  RawPart* raw;
  const BarrelLine* line;
  int bone = 0, dark = 0;
  uint32_t Put(float at, float x, float y) const { return raw->Add(line->from + line->along * at + line->across * x + line->up * y, bone); }
  std::vector<uint32_t> Ring(const std::vector<Station>& s, const Row& r) const {
    std::vector<uint32_t> out;
    for (const Station& p : s) out.push_back(Put(r.at, p.x * r.wide * (p.open ? r.open : 1), p.y * r.wide * (p.open ? r.open : 1)));
    return out;
  }
  std::vector<uint32_t> Circle(const std::vector<Station>& s, float at, float wide) const {
    std::vector<uint32_t> out;
    for (const Station& p : s) {
      const float far = std::max(std::hypot(p.x, p.y), 1e-6f);
      out.push_back(Put(at, p.x / far * wide, p.y / far * wide));
    }
    return out;
  }
  // Between two rings: seen from outside where the second lies ahead or the first is the wider and the end faces ahead.
  void Band(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int role, const std::vector<Station>* open = nullptr) const {
    for (size_t i = 0, n = a.size(); i < n; ++i) {
      const size_t j = (i + 1) % n;
      const int now = open && (*open)[i].open && (*open)[j].open ? dark : role;
      raw->Face(a[i], a[j], b[j], now, false), raw->Face(a[i], b[j], b[i], now, false);
    }
  }
  void Cap(const std::vector<uint32_t>& ring, float at, int role, bool back) const {
    const uint32_t middle = Put(at, 0, 0);
    for (size_t i = 0, n = ring.size(); i < n; ++i) raw->Face(ring[i], ring[(i + 1) % n], middle, role, back);
  }
};

}  // namespace

float LengthOf(const std::vector<BarrelSection>& sections) {
  float all = 0;
  for (const BarrelSection& s : sections) all += s.length;
  return all;
}

bool ReadSections(const JsonValue& v, std::vector<BarrelSection>* out, std::string* why) {
  out->clear();
  if (v.items.size() > 40) return *why = "a barrel has 40 sections at most", false;
  for (const JsonValue& one : v.items) {
    BarrelSection s;
    if (!ReadSection(one, &s, why)) return *why = "section " + std::to_string(out->size() + 1) + ": " + *why, false;
    out->push_back(std::move(s));
  }
  return true;
}

bool ReadSection(const JsonValue& v, BarrelSection* s, std::string* why) {
  if (v.kind != JsonValue::Object) return *why = "it is an object: {\"shape\": \"tube\", \"length\": 2}", false;
  auto number = [&v, why](const char* name, float* value, float low, float high) {
    const JsonValue& n = v[name];
    if (n.kind == JsonValue::Null) return true;
    if (n.kind != JsonValue::Number || !(n.number >= low && n.number <= high)) return *why = std::string(name) + " is a number from " + std::to_string(low).substr(0, 4) + " to " + std::to_string(static_cast<int>(high)), false;
    *value = static_cast<float>(n.number);
    return true;
  };
  for (const auto& m : v.members)
    if (const std::string& n = m.first; n != "shape" && n != "length" && n != "thick" && n != "thick_end" && n != "tone" && n != "bevel" && n != "sides" && n != "count" && n != "moves")
      return *why = "there is no \"" + n + "\"; there are: shape, length, thick, thick_end, tone, bevel, sides, count, moves", false;
  s->shape = v["shape"].StringOr(s->shape), s->tone = v["tone"].StringOr(s->tone);
  if (std::find(std::begin(kShapes), std::end(kShapes), s->shape) == std::end(kShapes)) return *why = "shape is tube, jacket, cone, collar, ribs, light, vents or brake", false;
  float sides = static_cast<float>(s->sides), count = static_cast<float>(s->count);
  if (!number("length", &s->length, 0.01f, 100) || !number("thick", &s->thick, 0.05f, 10) || !number("thick_end", &s->thickEnd, 0, 10) || !number("bevel", &s->bevel, 0, 1) || !number("sides", &sides, 0, 32) || !number("count", &count, 0, 24)) return false;
  s->sides = static_cast<int>(sides), s->count = static_cast<int>(count);
  if (s->sides && s->sides < 4) return *why = "sides is 4 to 32 (0: the shape's own)", false;
  if (v["moves"].kind == JsonValue::Bool) s->moves = v["moves"].boolean;
  return true;
}

std::string SectionsJson(const std::vector<BarrelSection>& sections) {
  std::string out;
  auto number = [](float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
    return std::string(text);
  };
  for (const BarrelSection& s : sections) {
    out += (out.empty() ? "{\"shape\":" : ",{\"shape\":") + Quoted(s.shape) + ",\"length\":" + number(s.length) + ",\"thick\":" + number(s.thick);
    if (s.thickEnd > 0) out += ",\"thick_end\":" + number(s.thickEnd);
    if (!s.tone.empty()) out += ",\"tone\":" + Quoted(s.tone);
    if (s.bevel >= 0) out += ",\"bevel\":" + number(s.bevel);
    if (s.sides) out += ",\"sides\":" + std::to_string(s.sides);
    if (s.count) out += ",\"count\":" + std::to_string(s.count);
    out += s.moves ? ",\"moves\":true}" : "}";
  }
  return "[" + out + "]";
}

void AddBarrel(const std::vector<BarrelSection>& sections, const std::vector<BarrelTones>& tones, const BarrelLine& line, int level, RawPart* raw, std::vector<float>* ends) {
  if (sections.empty()) return;
  // what has a shape of its own along the line keeps it; tubes and jackets take up the rest
  const float thick = line.thick, want = line.length / thick;
  float stretch = 0, kept = 0;
  for (const BarrelSection& s : sections) (Long(s) ? stretch : kept) += s.length;
  float grow = stretch > 0 ? (want - kept) / stretch : 0, keep = 1;
  if (stretch <= 0 || want - kept < stretch * 0.25f) grow = stretch > 0 ? 0.25f : 0, keep = kept > 0 ? (want - stretch * grow) / kept : 1;
  if (keep < 0.2f) grow = keep = want / (stretch + kept);
  auto first = [](const BarrelSection& s) { return s.thick; };
  auto last = [](const BarrelSection& s) { return s.thickEnd > 0 ? s.thickEnd : s.shape == "cone" ? s.thick * 0.75f : s.thick; };
  Lofter loft{raw, &line};
  float at = 0;
  if (ends) ends->assign(1, 0);
  for (size_t i = 0; i < sections.size(); ++i) {
    const BarrelSection& s = sections[i];
    const BarrelTones& tone = tones[i];
    const float length = s.length * thick * (Long(s) ? grow : keep), to = at + length, r0 = first(s) * thick * 0.5f, r1 = last(s) * thick * 0.5f;
    const bool end = i + 1 == sections.size(), slides = i && s.moves != sections[i - 1].moves && first(s) < last(sections[i - 1]);
    const float from = slides ? std::max(at - thick * 0.3f, 0.0f) : at;  // (what slides begins within what it slides in)
    const float bevel = std::min({(s.bevel >= 0 ? s.bevel : s.shape == "collar" ? 0.05f : 0.035f) * thick, length * 0.3f, std::min(r0, r1) * 0.4f}) * (line.detail < 0.6f && s.shape != "collar" && s.shape != "jacket" ? 0.0f : 1.0f);
    loft.bone = s.moves ? line.moving : line.fixed, loft.dark = tone.dark;
    std::vector<Station> round;
    std::vector<Row> rows;
    if (level >= 2) {
      round = Round(level == 2 ? 8 : 6);
      rows = {{from, r0, 1, s.shape == "light" ? tone.light : tone.own}, {to, r1, 1, tone.own}};
    } else {
      const int sides = std::max(s.sides ? s.sides : s.shape == "jacket" ? 8 : std::max(static_cast<int>(std::lround(20 * line.detail / 2)) * 2, 10), 4);
      round = s.shape == "jacket" ? Flats(level ? std::max(sides / 2, 4) : sides, !level && line.detail >= 0.6f) : s.shape == "vents" ? Vented(s.count ? std::clamp(s.count, 2, 12) : 8, level || line.detail < 0.6f ? 1 : 2) : s.shape == "brake" ? Ported() : s.sides && sides <= 10 ? Flats(sides, false) : Round(level ? std::max(sides / 2, 6) : sides);
      auto add = [&](float x, float wide, int role, float open = 1) { rows.push_back({x, wide, open, role}); };
      auto block = [&](float a, float b, float ra, float rb, int after) {  // with its two edges cut
        const float cut = std::min(bevel, (b - a) * 0.3f);
        if (cut <= 0) {
          add(a, ra, tone.own), add(b, rb, after);
          return;
        }
        add(a, ra - cut, tone.own), add(a + cut, ra, tone.own), add(b - cut, rb, tone.own), add(b, rb - cut, after);
      };
      if (s.shape == "ribs" || s.shape == "light") {
        // a light lies sunk between collars: they are its housing
        const bool light = s.shape == "light";
        const int count = s.count ? s.count : light ? 1 : 5, blocks = light ? count + 1 : count;
        const float between = light ? 1.5f : 0.7f, each = length / (static_cast<float>(blocks) + between * static_cast<float>(count)), deep = light ? 0.9f : 0.8f;
        float x = at;
        for (int k = 0; k < blocks; ++k) {
          const float r = r0 + (r1 - r0) * (blocks > 1 ? static_cast<float>(k) / static_cast<float>(blocks - 1) : 0.0f);
          block(x, x + each, r, r, tone.own), x += each;
          if (light && k + 1 == blocks) break;
          add(x, r * deep, light ? tone.light : tone.dark), add(x + each * between, r * deep, tone.own), x += each * between;
        }
      } else if (s.shape == "vents" || s.shape == "brake") {
        const bool brake = s.shape == "brake";
        const int count = brake ? (s.count ? std::min(s.count, 6) : 2) : 1;
        const float rim = length * (brake ? 0.16f : 0.2f), gap = brake ? length * 0.12f : 0, each = (length - rim * 2 - gap * static_cast<float>(count - 1)) / static_cast<float>(count), deep = brake ? 0.5f : 0.76f;
        auto wide = [&](float x) { return r0 + (r1 - r0) * (x - at) / length; };
        add(at, r0 - bevel, tone.own), add(at + bevel, r0, tone.own);
        for (int k = 0; k < std::max(count, 1); ++k) {
          const float a = at + rim + (each + gap) * static_cast<float>(k), b = a + each;
          add(a, wide(a), tone.own), add(a, wide(a), tone.own, deep), add(b, wide(b), tone.own, deep), add(b, wide(b), tone.own);
        }
        add(to - bevel, r1, tone.own), add(to, r1 - bevel, tone.own);
      } else {
        block(from, to, r0, r1, tone.own);
      }
    }
    std::vector<std::vector<uint32_t>> rings;
    for (const Row& r : rows) rings.push_back(loft.Ring(round, r));
    for (size_t k = 0; k + 1 < rings.size(); ++k) loft.Band(rings[k], rings[k + 1], rows[k].role, rows[k].open < 1 && rows[k + 1].open < 1 ? &round : nullptr);
    // its ends, as far in as what comes before and after it leaves them to be seen
    if (!i) loft.Cap(rings.front(), rows.front().at, tone.own, true);
    else if (const float inner = last(sections[i - 1]) * thick * 0.5f * 0.86f; inner < rows.front().wide && !slides) loft.Band(loft.Circle(round, rows.front().at, inner), rings.front(), tone.own);
    if (!end) {
      if (const float inner = first(sections[i + 1]) * thick * 0.5f * 0.86f; inner < rows.back().wide) loft.Band(rings.back(), loft.Circle(round, to, inner), tone.own);
    } else if (line.bore <= 0 || level >= 2) {
      loft.Cap(rings.back(), to, line.bore > 0 ? tone.bore : tone.own, false);
    } else {
      const float bore = rows.back().wide * std::min(line.bore, 0.95f), deep = std::min(bore * 2.5f, line.length * 0.5f);
      const std::vector<uint32_t> lip = loft.Circle(round, to, bore), foot = loft.Circle(round, to - deep, bore);
      loft.Band(rings.back(), lip, tone.own), loft.Band(lip, foot, tone.bore), loft.Cap(foot, to - deep, tone.bore, false);
    }
    at = to;
    if (ends) ends->push_back(at);
  }
}

// How thick what lies round a place of a line is: the middle one of sixteen ways out (below 0: nothing does).
static float RoundIt(const Hull& hull, Vec3 at, Vec3 across, Vec3 up, float most) {
  std::vector<float> all;
  for (int k = 0; k < 16; ++k) {
    const float a = 2 * kPi * (static_cast<float>(k) + 0.37f) / 16;
    const Vec3 way = across * std::cos(a) + up * std::sin(a);
    float gone = 0, out = -1;
    for (int n = 0; n < 12 && gone < most; ++n) {
      Hull::Hit h;
      if (!hull.Cast(at + way * gone, way, most - gone, &h)) break;
      gone += h.away + most * 1e-4f;
      if (!h.outside) out = gone;
      else if (out >= 0) break;  // (what comes next is another thing)
    }
    all.push_back(out);
  }
  std::sort(all.begin(), all.end());
  return all[8];
}

OldBarrel PartMaker::Old(int muzzle, int fixed, int moving, float room) const {
  OldBarrel old;
  const render::ModelBone &m = model_->bones[static_cast<size_t>(muzzle)], &root = model_->bones[static_cast<size_t>(fixed)];
  Vec3 along = Normalize(Rotate(m.rotation, Vec3{0, 0, 1}));
  const Vec3 tip = m.position * scale_, foot = root.position * scale_;
  if (Dot(tip - foot, along) < Length(tip - foot) * 0.5f) along = Length(tip - foot) > 1e-5f ? Normalize(tip - foot) : Vec3{0, 0, 1};
  Vec3 across, up;
  SurfaceAxes(along, 0, &across, &up);
  const float back = std::max(Dot(tip - foot, along), extent_ * 0.03f) * 1.15f, most = std::min(room, back * 0.6f);
  std::vector<float> seen;
  float from = -1, to = 0;
  int wider = 0;
  for (int k = 0; k <= 80; ++k) {
    const float x = back * (static_cast<float>(k) + 0.5f) / 80, r = RoundIt(hull_, tip - along * x, across, up, most);
    if (r < 0) {
      if (seen.empty()) continue;  // (the muzzle lies ahead of its barrel)
      if (++wider > 3) break;
      continue;
    }
    std::vector<float> sorted = seen;
    std::sort(sorted.begin(), sorted.end());
    if (seen.size() >= 6 && r > sorted[sorted.size() / 2] * 1.9f) {
      if (++wider > 2) break;
      continue;
    }
    wider = 0, seen.push_back(r), to = x;
    if (from < 0) from = x;
    old.reach = std::max(old.reach, r);
  }
  if (seen.size() < 4) return old;
  std::sort(seen.begin(), seen.end());
  if (seen[seen.size() / 2] < to * 0.01f) return old;  // (an edge of something, no barrel)
  old.thick = seen[seen.size() / 2] * 2, old.length = to, old.reach = std::min(old.reach * 1.15f, room);
  const PaintPoint base{fixed, (tip - along * to) * (1 / scale_), along, true}, end{moving, m.position, along, false};
  old.base = base, old.end = end, old.found = true;
  return old;
}

// The unit's own triangles that a barrel in place of an old one takes away: those on its bones that lie wholly round its line.
void PartMaker::HideOld(const PaintPoint& base, const PaintPoint& end, float reach, std::vector<uint32_t>* hides) const {
  const render::UnitSurface& s = *surface_;
  const Vec3 from = base.at * scale_, along = end.normal;
  auto rides = [&](int bone) {
    if (bone == base.bone) return 1;
    for (int at = bone, k = 0; at >= 0 && static_cast<size_t>(at) < model_->bones.size() && k < 300; at = model_->bones[static_cast<size_t>(at)].parent, ++k)
      if (at == end.bone) return 2;
    return 0;
  };
  for (size_t i = 0; i + 2 < s.corners.size(); i += 3) {
    const int on = rides(s.bones[s.corners[i]]);
    bool within = on != 0;
    for (size_t k = 0; k < 3 && within; ++k) {
      const Vec3 p = s.points[s.corners[i + k]] * scale_ - from;
      const float x = Dot(p, along);
      within = (on == 2 || x > -reach * 0.05f) && Length(p - along * x) <= reach;
    }
    if (within) hides->push_back(static_cast<uint32_t>(i / 3));
  }
}

}  // namespace maptool
