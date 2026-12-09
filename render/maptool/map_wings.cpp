// [wings] part_wing: a wing, fin, canard or blade put on the unit (unit_wings.cpp), or one changed.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../world.h"
#include "map_commands.h"
#include "unit_parts.h"

namespace maptool {

using render::JsonValue;

namespace {

using render::Vec3;

// A wing's outline read from the original between two places, seen from above: its stations, span, chord, thickness, how it rises, and
// its root's leading edge.
bool OutlineOf(const render::UnitSurface& s, float scale, PaintPoint* root, const PaintPoint& tip, WingShape* w, std::string* why) {
  const float side = root->at.x + tip.at.x < 0 ? -1.0f : 1.0f, lo = root->at.x * side, hi = tip.at.x * side;
  if (hi - lo < 0.02f / std::max(scale, 1e-6f) || lo < -(hi - lo) * 0.1f) return *why = "copy: the first place is its root, the second its tip, farther out on the same side", false;
  struct Cut {
    float front = -1e30f, back = 1e30f, low = 1e30f, high = -1e30f;
  };
  constexpr int kCuts = 21;
  std::array<Cut, kCuts> cuts;
  auto where = [&](int i) { return lo + (hi - lo) * std::clamp(static_cast<float>(i) / (kCuts - 1), 0.015f, 0.985f); };
  // At each cut across it: what of the original lies there, seen from above, as stretches from back to front. The stretch that the line
  // from its root to its tip passes through (or the nearest) is the wing's; what lies apart from it ahead or behind is another part.
  std::array<std::vector<Cut>, kCuts> stretches;
  for (size_t t = 0; t + 2 < s.corners.size(); t += 3) {
    const Vec3 corner[3] = {s.points[s.corners[t]], s.points[s.corners[t + 1]], s.points[s.corners[t + 2]]};
    const float least = std::min({corner[0].x * side, corner[1].x * side, corner[2].x * side}), most = std::max({corner[0].x * side, corner[1].x * side, corner[2].x * side});
    if (most < lo || least > hi) continue;
    for (int i = 0; i < kCuts; ++i) {
      const float at = where(i);
      if (at < least || at > most) continue;
      Cut one;
      for (size_t k = 0; k < 3; ++k) {
        const Vec3 p = corner[k], q = corner[(k + 1) % 3];
        if ((p.x * side - at) * (q.x * side - at) > 0 || p.x == q.x) continue;
        const Vec3 c = p + (q - p) * ((at - p.x * side) / (q.x * side - p.x * side));
        one = {std::max(one.front, c.z), std::min(one.back, c.z), std::min(one.low, c.y), std::max(one.high, c.y)};
      }
      if (one.front >= one.back) stretches[static_cast<size_t>(i)].push_back(one);
    }
  }
  for (int i = 0; i < kCuts; ++i) {
    std::vector<Cut>& all = stretches[static_cast<size_t>(i)];
    if (all.empty()) continue;
    std::sort(all.begin(), all.end(), [](const Cut& a, const Cut& b) { return a.back < b.back; });
    std::vector<Cut> joined;
    for (const Cut& c : all)
      if (!joined.empty() && c.back <= joined.back().front + (hi - lo) * 0.012f) joined.back() = {std::max(joined.back().front, c.front), joined.back().back, std::min(joined.back().low, c.low), std::max(joined.back().high, c.high)};
      else joined.push_back(c);
    const float line = root->at.z + (tip.at.z - root->at.z) * (where(i) - lo) / (hi - lo);
    float nearest = 1e30f;
    for (const Cut& c : joined)
      if (const float off = line < c.back ? c.back - line : line > c.front ? line - c.front : 0; off < nearest) nearest = off, cuts[static_cast<size_t>(i)] = c;
  }
  // (its root is where the original's wing begins, its tip where it ends: the places may lie beside it)
  auto there = [&](int i) { return cuts[static_cast<size_t>(i)].front - cuts[static_cast<size_t>(i)].back > (hi - lo) * 0.01f; };
  int begin = 0, end = kCuts - 1;
  while (begin < kCuts && !there(begin)) ++begin;
  while (end > begin && !there(end)) --end;
  if (end - begin < 2) return *why = "copy: nothing of the original lies between those places", false;
  std::vector<WingStation> all;
  const Cut& first = cuts[static_cast<size_t>(begin)];
  const float chord = first.front - first.back, wide = where(end) - where(begin);
  float rise = 0;
  for (int i = begin; i <= end; ++i) {
    const Cut& c = cuts[static_cast<size_t>(i)];
    if (!there(i)) continue;
    all.push_back({(where(i) - where(begin)) / wide, (first.front - c.front) / chord, std::max((c.front - c.back) / chord, 0.02f)});
    rise = (c.low + c.high - first.low - first.high) * 0.5f;
  }
  all.back().at = 1;
  // (only the stations where its outline turns)
  std::vector<uint8_t> keep(all.size());
  keep.front() = keep.back() = 1;
  std::vector<std::pair<size_t, size_t>> spans{{0, all.size() - 1}};
  while (!spans.empty()) {
    const auto [from, to] = spans.back();
    spans.pop_back();
    size_t worst = from;
    float most = 0.025f;
    for (size_t i = from + 1; i < to; ++i) {
      const float u = (all[i].at - all[from].at) / (all[to].at - all[from].at);
      const float off = std::max(std::fabs(all[i].lead - (all[from].lead + (all[to].lead - all[from].lead) * u)), std::fabs(all[i].chord - (all[from].chord + (all[to].chord - all[from].chord) * u)));
      if (off > most) most = off, worst = i;
    }
    if (worst != from) keep[worst] = 1, spans.emplace_back(from, worst), spans.emplace_back(worst, to);
  }
  w->stations.clear();
  for (size_t i = 0; i < all.size(); ++i)
    if (keep[i]) w->stations.push_back(all[i]);
  const float up = std::atan2(rise, wide);
  w->dihedral = std::fabs(up) > 0.035f ? up * 57.29578f : 0;
  w->span = wide * scale / std::max(std::cos(up), 0.2f), w->chord = chord * scale, w->sink = 0;
  w->thick = std::clamp((first.high - first.low) / chord, 0.03f, 0.25f), w->fold = 0, w->twist = 0, w->pitch = 0;
  root->at = {where(begin) * side, (first.low + first.high) * 0.5f, first.front};
  return true;
}

}  // namespace

bool MapCommands::DoWing(const JsonValue& v, const std::string& unit, std::string* json, std::string* why) {
  auto wing = [this](const UnitPart& k) {
    const Kit* kit = KitOf(k.kit);
    const KitPiece* piece = kit ? kit->Piece(k.piece) : nullptr;
    return piece && piece->kind == "wing";
  };
  const uint32_t id = static_cast<uint32_t>(v["id"].NumberOr(0));
  const bool again = v["again"].kind == JsonValue::Bool && v["again"].boolean, last = !undo_.empty() && undo_.back().command == "unit_parts" && undo_.back().unit == unit;
  UnitParts parts = again && last && !id ? *undo_.back().unitPartsBefore : *PartsOf(unit);
  const auto was = std::find_if(parts.parts.begin(), parts.parts.end(), [id](const UnitPart& k) { return k.id == id; });
  if (id && (was == parts.parts.end() || !wing(*was))) return *why = "part " + std::to_string(id) + " is no wing; part_list gives them", false;
  // (what the part itself keeps, and what is its shape's)
  JsonValue own, shape;
  own.kind = shape.kind = JsonValue::Object;
  for (const auto& m : v.members) {
    bool part = false;
    for (const char* n : {"kit", "style", "size", "turn", "lift", "mirror", "bone", "detail"}) part = part || m.first == n;
    if (part) own.members.push_back(m);
    else if (m.first != "id" && m.first != "unit" && m.first != "preset" && m.first != "pixels" && m.first != "places" && m.first != "picture" && m.first != "window" && m.first != "from" && m.first != "again" && m.first != "copy") shape.members.push_back(m);
  }
  const std::string preset = v["preset"].StringOr("");
  const bool placed = !v["pixels"].items.empty() || !v["places"].items.empty();
  UnitPart p;
  if (!id) {
    const Kit* kit = KitOf(v["kit"].StringOr(FactionOf(unit)));
    std::string piece = preset;
    for (size_t i = 0; kit && piece.empty() && i < kit->pieces.size(); ++i)
      if (kit->pieces[i].kind == "wing") piece = kit->pieces[i].name;
    if (piece.empty()) return *why = "that kit has no wings", false;
    JsonValue word;
    word.kind = JsonValue::String, word.text = piece, own.members.emplace_back("piece", word);
    bool wire = false;
    if (!NewPart(own, unit, &p, &wire, why)) return false;
    if (!wing(p)) return *why = "\"" + p.piece + "\" is no wing; part_kits gives them (kind wing)", false;
    if (v["mirror"].kind == JsonValue::Null) p.mirror = true;  // (a wing has its twin, unless said)
    if (!placed) return *why = "pixels or places say where its root lies", false;
  } else {
    p = *was;
    if (!preset.empty()) {
      const Kit* kit = KitOf(p.kit);
      const KitPiece* piece = kit ? kit->Piece(preset) : nullptr;
      if (!piece || piece->kind != "wing") return *why = "the kit " + p.kit + " has no wing \"" + preset + "\"; part_kits gives them", false;
      const float span = p.wing.span, chord = p.wing.chord;
      p.piece = piece->name, p.wing = piece->wing, p.wing.span = span, p.wing.chord = chord;  // (its size stays)
    }
    if (!EditPart(own, unit, &p, why)) return false;
  }
  if (placed && !PartPlaces(v, unit, true, &p.points, why)) return false;
  if (v["copy"].kind == JsonValue::Bool && v["copy"].boolean) {  // its outline from the original's own wing
    const auto surface = picture_->world()->models.Surface(unit);
    const render::Model* model = picture_->world()->models.Unit(unit);
    if (!placed || p.points.size() != 2) return *why = "copy: two places, its root and its tip on the original's wing", false;
    const PaintPoint tip = p.points[1];
    p.points.resize(1);
    if (!surface || !model || !OutlineOf(*surface, model->scale, &p.points[0], tip, &p.wing, why)) return false;
    p.turn = 0, p.lift = 0, p.size = 1;
  }
  if (!ReadWing(shape, &p.wing, why)) return false;
  if (id) *was = p;
  else {
    if (parts.parts.size() >= 500) return *why = "a unit has 500 parts at most", false;
    p.id = parts.next++, parts.parts.push_back(p);
  }
  if (!ChangeParts(unit, std::move(parts), again, why)) return false;
  return *json = PartJson(unit, p, false), true;
}

}  // namespace maptool
