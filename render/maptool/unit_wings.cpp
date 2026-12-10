// [wings] Wings on a unit: at each of the part's places one, its root there, out to the side the place lies on.
#include <algorithm>
#include <cmath>
#include <numeric>

#include "unit_parts.h"

namespace maptool {

using render::Vec3;

namespace {

constexpr float kDegree = 3.14159265f / 180;

// Its tones as places of the palette. A tone the kit does not have falls back, so that the wings every kit has (OwnWings) fit them all;
// `strict`: it is said instead.
bool TonesOf(const Kit& kit, const KitPiece& piece, const WingShape& s, const std::vector<int>& roles, bool strict, std::vector<KitRole>* palette, WingTones* t, std::string* why) {
  const int dark = DarkOf(kit);
  int glow = -1, army = -1, light = piece.role;
  auto sum = [&](int i) { return kit.roles[static_cast<size_t>(i)].color[0] + kit.roles[static_cast<size_t>(i)].color[1] + kit.roles[static_cast<size_t>(i)].color[2]; };
  for (int i = 0; i < static_cast<int>(kit.roles.size()); ++i) {
    const KitRole& r = kit.roles[static_cast<size_t>(i)];
    if (r.glow > 0 && (glow < 0 || r.glow > kit.roles[static_cast<size_t>(glow)].glow)) glow = i;
    if (r.army && army < 0) army = i;
    if (r.glow <= 0 && !r.army && sum(i) > sum(light)) light = i;
  }
  auto toned = [&](const std::string& tone, int own) {
    if (tone == "dark") return roles[static_cast<size_t>(dark)];
    if (tone == "glow") return roles[static_cast<size_t>(glow < 0 ? own : glow)];
    if (tone == "army" || tone == "team") return roles[static_cast<size_t>(army < 0 ? own : army)];
    if (!tone.empty() && (strict || tone.starts_with("#") || kit.Role(tone) >= 0)) return ToneOf(kit, tone, own, roles, palette, why);
    return roles[static_cast<size_t>(own)];
  };
  t->own = toned(s.tone, piece.role), t->trim = toned(s.trim, light), t->lead = toned(s.leadTone.empty() ? s.trim : s.leadTone, light), t->trail = toned(s.trailTone.empty() ? s.trim : s.trailTone, light);
  t->field = toned(s.fieldTone.empty() ? "army" : s.fieldTone, piece.role), t->dark = roles[static_cast<size_t>(dark)], t->glow = glow < 0 ? t->trim : roles[static_cast<size_t>(glow)];
  return t->own >= 0 && t->trim >= 0 && t->lead >= 0 && t->trail >= 0 && t->field >= 0;
}

}  // namespace

bool PartMaker::AddWings(const Kit& kit, const KitPiece& piece, const UnitPart& part, const std::vector<PaintPoint>& points, bool flip, const std::vector<int>& roles, std::vector<KitRole>* palette, RawPart* raw, MadePart* made, std::string* why) const {
  const WingShape& s = part.wing.plan.empty() ? piece.wing : part.wing;
  WingTones tones;
  if (!TonesOf(kit, piece, s, roles, !part.wing.plan.empty(), palette, &tones, why)) return false;
  for (const PaintPoint& p : points) {
    WingFrame f;
    f.bone = p.bone;
    f.span = (s.span > 0 ? s.span : std::clamp(extent_ * 0.25f, 0.05f, 40.0f)) * part.size;
    f.chord = s.chord > 0 ? s.chord * part.size : s.aspect > 0.05f ? f.span / s.aspect : f.span * (s.plan == "delta" && s.stations.empty() ? 0.9f : 0.45f);
    f.detail = part.detail > 0 ? part.detail : std::clamp(extent_ / 5, 0.5f, 1.0f);
    // (made as the right side's: out to +x, up, back; the left side's is its mirror image)
    // (the side its place lies on; on the middle line the mirrored copy is the left one, and a fin standing there is made once)
    const bool middle = std::fabs(p.at.x * scale_) <= 1e-4f;
    if (middle && flip && std::fabs(s.dihedral) >= 45) continue;
    const float left = middle ? (flip ? -1.0f : 1.0f) : p.at.x * scale_ < 0 ? -1.0f : 1.0f;
    const float d = s.dihedral * kDegree, turn = part.turn * kDegree, pitch = s.pitch * kDegree;
    Vec3 out{std::cos(d), std::sin(d), 0}, up{-std::sin(d), std::cos(d), 0}, back{0, 0, -1};
    const Vec3 swung = out * std::cos(turn) + back * std::sin(turn), behind = back * std::cos(turn) - out * std::sin(turn);
    out = swung, back = behind * std::cos(pitch) - up * std::sin(pitch), up = up * std::cos(pitch) + behind * std::sin(pitch);
    f.out = {out.x * left, out.y, out.z}, f.up = {up.x * left, up.y, up.z}, f.back = {back.x * left, back.y, back.z};
    f.root = p.at * scale_ + Vec3{0, 1, 0} * part.lift;
    AddWing(s, tones, f, level, raw);
    ++raw->now, ++made->pieces, made->like.push_back(left < 0);
    const float lead = WingLead(s, f.span, f.chord, 1);
    made->lines.push_back({PaintPoint{p.bone, f.root * (1 / scale_), f.up, true}, PaintPoint{p.bone, (f.root + f.out * f.span + f.back * lead) * (1 / scale_), f.up, false}});
    made->length = f.span, made->thick = f.chord;
  }
  return true;
}

void WingPicture(const Kit& kit, const KitPiece& piece, std::vector<KitRole>* palette, RawPart* raw) {
  std::vector<int> roles(kit.roles.size());
  std::iota(roles.begin(), roles.end(), 0);
  WingTones tones;
  std::string why;
  if (!TonesOf(kit, piece, piece.wing, roles, false, palette, &tones, &why)) return;
  WingFrame f;
  // (seen from above and a little behind; a fin from its side)
  const bool fin = piece.wing.dihedral > 50;
  f.out = Normalize(Vec3{0.9f, fin ? 0.0f : -0.25f, fin ? 0.0f : -0.3f});
  f.up = fin ? Vec3{0, 0, 1} : Normalize(Vec3{0, 0.45f, 0.9f});
  f.up = Normalize(f.up - f.out * Dot(f.up, f.out)), f.back = Cross(f.out, f.up) * -1.0f;
  if (f.back.y > 0) f.back = f.back * -1.0f;
  WingShape s = piece.wing;
  s.dihedral = 0, s.sink = 0;
  // (all of it in the picture: an outline that reaches far ahead of its root is made smaller)
  float chord = s.aspect > 0.05f ? 1 / s.aspect : 0.45f, front = 0, rear = chord * (1 + 0.5f * s.blades);
  for (const WingStation& st : s.stations) front = std::min(front, st.lead * chord), rear = std::max(rear, (st.lead + st.chord) * chord);
  const float fit = std::min(1.0f, 1.1f / std::max(rear - front, 0.1f));
  f.span = fit, f.chord = chord * fit, f.root = f.out * (-0.5f * fit) - f.back * (s.stations.empty() ? 0.2f : (front + rear) * 0.5f * fit);
  AddWing(s, tones, f, 0, raw);
}

}  // namespace maptool
