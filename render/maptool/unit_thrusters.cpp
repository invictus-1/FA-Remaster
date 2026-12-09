// [thrusters] Engines put on a unit (part_thrusters.h has their shapes): where each lies, which way it runs, its tones.
#include <algorithm>
#include <cmath>
#include <numeric>

#include "unit_parts.h"

namespace maptool {

using render::Vec3;

namespace {

constexpr float kDegree = 3.14159265f / 180;

// A section's tones as places of the palette. A tone the kit does not have falls back on the piece's own, so that the engines every kit
// has (OwnThrusters) fit them all; `strict`: it is said instead.
bool TonesOf(const Kit& kit, const KitPiece& piece, const ThrusterShape& shape, const std::vector<int>& roles, bool strict, std::vector<KitRole>* palette, std::vector<ThrusterTones>* tones, std::string* why) {
  const int dark = DarkOf(kit);
  int glow = -1, army = -1, light = piece.role;
  auto sum = [&](int i) { return kit.roles[static_cast<size_t>(i)].color[0] + kit.roles[static_cast<size_t>(i)].color[1] + kit.roles[static_cast<size_t>(i)].color[2]; };
  for (int i = 0; i < static_cast<int>(kit.roles.size()); ++i) {
    const KitRole& r = kit.roles[static_cast<size_t>(i)];
    if (r.glow > 0 && (glow < 0 || r.glow > kit.roles[static_cast<size_t>(glow)].glow)) glow = i;
    if (r.army && army < 0) army = i;
    if (r.glow <= 0 && !r.army && sum(i) > sum(light)) light = i;
  }
  auto put = [&](const KitRole& r) {
    if (const auto at = std::find(palette->begin(), palette->end(), r); at != palette->end()) return static_cast<int>(at - palette->begin());
    palette->push_back(r);
    return static_cast<int>(palette->size()) - 1;
  };
  auto toned = [&](const std::string& tone, int own, bool hot) {
    int at = roles[static_cast<size_t>(own)];
    if (tone == "dark") at = roles[static_cast<size_t>(dark)];
    else if (tone == "glow") at = roles[static_cast<size_t>(glow < 0 ? own : glow)];
    else if (tone == "army" || tone == "team") at = roles[static_cast<size_t>(army < 0 ? own : army)];
    else if (!tone.empty() && (strict || tone.starts_with("#") || kit.Role(tone) >= 0)) at = ToneOf(kit, tone, own, roles, palette, why);
    if (at < 0 || !hot || shape.heat <= 0) return at;
    KitRole r = (*palette)[static_cast<size_t>(at)];
    if (r.glow > 0 || r.army) return at;
    // metal that has been hot: darker, a little blue
    const float by = shape.heat * 0.65f, to[3] = {0.07f, 0.08f, 0.13f};
    for (int c = 0; c < 3; ++c) r.color[c] += (to[c] - r.color[c]) * by;
    r.roughness = std::min(r.roughness + 0.12f * shape.heat, 1.0f), r.name += " hot";
    return put(r);
  };
  for (const ThrusterSection& s : shape.sections) {
    const bool hot = NozzleEnd(s);
    ThrusterTones t;
    t.own = toned(s.tone, piece.role, hot), t.trim = toned(s.trim, light, hot), t.dark = roles[static_cast<size_t>(dark)], t.inside = toned(s.inside, dark, false);
    t.glow = glow < 0 ? t.dark : roles[static_cast<size_t>(glow)];
    if (hot && glow >= 0) {  // what glows deep in a nozzle at rest: an ember, no lamp (its flame is the game's)
      KitRole r = (*palette)[static_cast<size_t>(t.glow)];
      r.glow *= 0.22f, r.name += " ember";
      t.glow = put(r);
    }
    if (t.own < 0 || t.trim < 0 || t.inside < 0) return false;
    tones->push_back(t);
  }
  return true;
}

}  // namespace

bool PartMaker::AddThrusters(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const ThrusterShape& s = part.thruster.sections.empty() ? piece.thruster : part.thruster;
  if (s.sections.empty()) return *why = "\"" + piece.name + "\" has no sections", false;
  std::vector<ThrusterTones> tones;
  if (!TonesOf(kit, piece, s, roles, !part.thruster.sections.empty(), palette, &tones, why)) return false;
  if (!part.aim.empty() && part.aim != "back" && part.aim != "down" && part.aim != "out" && part.aim != "bone" && part.aim != "ahead" && part.aim != "up") return *why = "aim is back, down, out, bone, ahead or up", false;
  if (!part.layout.empty() && part.layout != "side" && part.layout != "stack") return *why = "layout is side or stack", false;
  if (part.count > 8) return *why = "8 engines side by side at most", false;
  const int count = std::max(part.count, 1);
  for (const PaintPoint& p : points) {
    ThrusterLine line;
    line.bone = p.bone, line.flip = flip;
    line.base = (part.thickness > 0 ? part.thickness : std::clamp(extent_ * 0.045f, 0.03f, 0.8f)) * part.size;
    line.detail = part.detail > 0 ? part.detail : std::clamp(extent_ / 5, 0.5f, 1.0f);
    // which way its flame goes
    Vec3 along{0, 0, -1};
    if (part.aim == "down") along = {0, -1, 0};
    else if (part.aim == "up") along = {0, 1, 0};
    else if (part.aim == "ahead") along = {0, 0, 1};
    else if (part.aim == "out") along = Normalize(p.normal);
    else if (part.aim == "bone" && static_cast<size_t>(p.bone) < model_->bones.size()) along = Normalize(Rotate(model_->bones[static_cast<size_t>(p.bone)].rotation, Vec3{0, 0, 1}));
    const Vec3 ref = std::fabs(along.y) > 0.9f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    Vec3 up = Normalize(ref - along * Dot(ref, along)), across = Cross(up, along);
    const float turn = (flip ? -part.turn : part.turn) * kDegree, c = std::cos(turn), sn = std::sin(turn);
    const Vec3 a = across * c + up * sn, u = up * c - across * sn;
    line.along = along, line.across = a, line.up = u;
    const float own = ThrusterLength(s) * line.base, all = part.length > 0 ? part.length : own;
    line.length = part.length > 0 ? part.length : 0;
    const Vec3 at = p.at * scale_ + Normalize(p.normal) * part.lift;
    const Vec3 from = at - along * (s.anchor == "intake" ? 0.0f : s.anchor == "middle" ? all * 0.5f : all);
    const float apart = part.spacing > 0 ? part.spacing : ThrusterWidest(s) * line.base * 1.06f;
    for (int k = 0; k < count; ++k) {
      const float off = static_cast<float>(k) - static_cast<float>(count - 1) * 0.5f;
      line.from = from + (part.layout == "stack" ? u : a * (flip ? -1.0f : 1.0f)) * (apart * off);
      AddThruster(s, tones, line, level, raw, &made->ends);
      ++raw->now, ++made->pieces, made->like.push_back(flip);
      made->lines.push_back({PaintPoint{p.bone, line.from * (1 / scale_), along, true}, PaintPoint{p.bone, (line.from + along * all) * (1 / scale_), along, false}});
    }
    made->thick = line.base, made->length = all;
    if (along.z > 0.3f && made->notes.empty()) made->notes.push_back("its nozzle faces the nose: its flame would go ahead of the unit (aim back, down or out)");
  }
  return true;
}

void ThrusterPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw) {
  std::vector<int> roles(kit.roles.size());
  std::iota(roles.begin(), roles.end(), 0);
  std::vector<ThrusterTones> tones;
  std::string why;
  if (!TonesOf(kit, piece, piece.thruster, roles, false, palette, &tones, &why)) return;
  ThrusterLine line;
  // (seen from behind and a little above, its nozzle to the eye)
  line.along = Normalize(Vec3{0.95f, -0.15f, 0.28f}), line.up = Normalize(Vec3{0, 1, 0} - line.along * line.along.y), line.across = Cross(line.up, line.along);
  line.base = 1, line.from = line.along * (-0.5f * ThrusterLength(piece.thruster));
  AddThruster(piece.thruster, tones, line, 0, raw, nullptr);
}

}  // namespace maptool
