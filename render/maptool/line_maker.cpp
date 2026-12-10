// (line_maker.h) The Cybran's: a border inside the plate's edge, its corners cut; traces along the plate that step sideways at a shallow angle and
// run on, side by side; trapezoid tabs on the border; cuts at a steep angle, leaning one way on each side of the first trace; some of them in
// threes; broad bands beside them; slot rows and grilles; or a web of cells in their place. Every line but a band and a slot ends on another one
// or on the plate's edge, none cross. Borders differ from plate to plate: left out, open on a side, some corners cut. The angles: the originals' lines measured on their
// models (opus55/renderer.md, 2026-12-10): along and across, then 25 to 35 and 60 to 65 degrees. The motifs: visuals/line_study.
#include "line_maker.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace maptool {

namespace {

constexpr float kDegree = 0.017453293f;

FlatPoint Add(FlatPoint a, FlatPoint b, float t = 1) { return {a[0] + b[0] * t, a[1] + b[1] * t}; }
FlatPoint Less(FlatPoint a, FlatPoint b) { return {a[0] - b[0], a[1] - b[1]}; }
float Along(FlatPoint a, FlatPoint b) { return a[0] * b[0] + a[1] * b[1]; }
float Turned(FlatPoint a, FlatPoint b) { return a[0] * b[1] - a[1] * b[0]; }
float Far(FlatPoint a, FlatPoint b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
FlatPoint Unit(FlatPoint a) {
  const float l = std::max(std::hypot(a[0], a[1]), 1e-12f);
  return {a[0] / l, a[1] / l};
}

struct Dice {
  uint32_t state;
  float operator()() {
    uint32_t h = state += 0x9E3779B9u;
    h ^= h >> 16, h *= 0x21F0AAADu, h ^= h >> 15, h *= 0x735A2D97u, h ^= h >> 15;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
  }
  float In(float a, float b) { return a + (b - a) * (*this)(); }
};

struct Piece {
  FlatPoint a, b;
  enum Kind { Border, Trace, Tab, Cut, There, Open, Bare, Slots } kind;  // (Open: the middle of a plate made as a half: lines end on it, nothing is drawn there. Bare: a side without its border: lines go on to the
                                                                           // edge. Slots: round a row of them: no line ends there)
};

float ToPiece(FlatPoint p, const Piece& s) {
  const FlatPoint d = Less(s.b, s.a);
  const float t = std::clamp(Along(Less(p, s.a), d) / std::max(Along(d, d), 1e-20f), 0.0f, 1.0f);
  return Far(p, Add(s.a, d, t));
}

}  // namespace

bool InOutline(const std::vector<FlatPoint>& outline, FlatPoint p) {
  bool in = false;
  for (size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++)
    if ((outline[i][1] > p[1]) != (outline[j][1] > p[1]) && p[0] < (outline[j][0] - outline[i][0]) * (p[1] - outline[i][1]) / (outline[j][1] - outline[i][1]) + outline[i][0]) in = !in;
  return in;
}

namespace {

struct Net {
  std::vector<Piece> all;
  std::vector<FlatPoint> room;
  std::vector<std::vector<FlatPoint>> holes;
  float gap = 0;

  bool Inside(FlatPoint p) const {
    return InOutline(room, p) && std::none_of(holes.begin(), holes.end(), [&](const auto& h) { return InOutline(h, p); });
  }
  // The first piece met from p that way. `steep`: the sine of the angle it is met at.
  float Shoot(FlatPoint p, FlatPoint way, float* steep = nullptr, float from = 1e-5f) const {
    float best = 1e30f;
    bool no = false;
    for (const Piece& s : all) {
      const FlatPoint e = Less(s.b, s.a);
      const float den = Turned(way, e);
      if (std::fabs(den) < 1e-12f) continue;
      const FlatPoint o = Less(s.a, p);
      const float t = Turned(o, e) / den, u = Turned(o, way) / den;
      if (t > from && t < best && u >= -1e-4f && u <= 1.0001f) {
        best = t, no = s.kind == Piece::Slots;
        if (steep) *steep = std::fabs(den) / std::max(std::hypot(e[0], e[1]), 1e-12f);
      }
    }
    return no ? 1e30f : best;
  }
  // The least way from a path to the lines there; near its ends (`ends`) the lines those lie on left out. 0: it leaves the plate.
  float Clear(const std::vector<FlatPoint>& path, float ends) const {
    float total = 0, gone = 0, least = 1e30f;
    for (size_t i = 1; i < path.size(); ++i) total += Far(path[i - 1], path[i]);
    const float on = total * 1e-3f + 1e-6f;
    std::vector<uint8_t> first(all.size()), last(all.size());
    for (size_t i = 0; i < all.size(); ++i) first[i] = ToPiece(path.front(), all[i]) < on, last[i] = ToPiece(path.back(), all[i]) < on;
    for (size_t i = 1; i < path.size(); ++i) {
      const float l = Far(path[i - 1], path[i]);
      const int parts = std::clamp(static_cast<int>(l / std::max(ends * 0.25f, 1e-9f)) + 1, 4, 80);
      for (int k = 0; k <= parts; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(parts), at = gone + l * t;
        const FlatPoint p = Add(path[i - 1], Less(path[i], path[i - 1]), t);
        if (at > on * 4 && at < total - on * 4 && !Inside(p)) return 0;
        for (size_t n = 0; n < all.size(); ++n)
          if (!(first[n] && at < ends) && !(last[n] && at > total - ends)) {
            const float d = ToPiece(p, all[n]);
            if (all[n].kind == Piece::There && d < gap * 3) return 0;  // (a sliver beside a line of one's own)
            least = std::min(least, d);
          }
      }
      gone += l;
    }
    return least;
  }
  bool Grazes(FlatPoint end, FlatPoint from) const {  // (it ends on a line that goes nearly its own way: a sliver at that corner)
    const FlatPoint way = Unit(Less(end, from));
    return std::any_of(all.begin(), all.end(), [&](const Piece& s) { return ToPiece(end, s) < gap * 0.05f && std::fabs(Turned(Unit(Less(s.b, s.a)), way)) < 0.35f; });
  }
  void Lay(const std::vector<FlatPoint>& path, Piece::Kind kind) {
    for (size_t i = 1; i < path.size(); ++i) all.push_back({path[i - 1], path[i], kind});
  }
  // A path cut where it meets the lines there: its parts inside, none of which goes on where another one ended.
  std::vector<std::vector<FlatPoint>> Parts(const std::vector<FlatPoint>& path, float least) const {
    std::vector<std::vector<FlatPoint>> parts(1);
    for (size_t i = 0; i + 1 < path.size(); ++i) {
      const FlatPoint d = Less(path[i + 1], path[i]);
      const float l = std::hypot(d[0], d[1]);
      if (l < 1e-9f) continue;
      parts.back().push_back(path[i]);
      for (float gone = 0;;) {
        const float t = Shoot(Add(path[i], Unit(d), gone), Unit(d), nullptr, l * 1e-4f);
        if (gone + t >= l) break;
        gone += t;
        const FlatPoint hit = Add(path[i], Unit(d), gone);
        parts.back().push_back(hit), parts.push_back({hit});
      }
    }
    parts.back().push_back(path.back());
    auto length = [](const std::vector<FlatPoint>& p) {
      float l = 0;
      for (size_t i = 1; i < p.size(); ++i) l += Far(p[i - 1], p[i]);
      return l;
    };
    std::erase_if(parts, [&](const std::vector<FlatPoint>& p) {
      if (p.size() < 2 || length(p) < least) return true;
      for (float t : {0.25f, 0.5f, 0.75f}) {
        float want = length(p) * t;
        for (size_t i = 1; i < p.size(); ++i) {
          const float l = Far(p[i - 1], p[i]);
          if (want <= l) {
            if (!Inside(Add(p[i - 1], Less(p[i], p[i - 1]), want / std::max(l, 1e-12f)))) return true;
            break;
          }
          want -= l;
        }
      }
      return false;
    });
    std::sort(parts.begin(), parts.end(), [&](const auto& a, const auto& b) { return length(a) > length(b); });
    std::vector<std::vector<FlatPoint>> out;
    for (auto& p : parts)
      if (std::none_of(out.begin(), out.end(), [&](const auto& o) { return std::min({Far(o.front(), p.back()), Far(o.back(), p.front())}) < least * 0.1f; })) out.push_back(std::move(p));
    return out;
  }
};

std::vector<FlatPoint> Spun(std::vector<FlatPoint> p, FlatPoint u) {  // (into the frame whose first axis is u)
  for (FlatPoint& q : p) q = {Along(q, u), Turned(u, q)};
  return p;
}

// One try at a plate. `full`: how full of lines it is inside its border, 1 as its density asks for.
std::vector<MadeLine> OneTry(const PlateToLine& plate, const LineRule& rule, uint32_t which, float* full) {
  std::vector<MadeLine> out;
  *full = 1;
  if (plate.outline.size() < 3) return out;
  Dice dice{plate.seed * 2654435761u + static_cast<uint32_t>(rule.seed) * 40503u + which * 7919u};
  const float gap = std::max(rule.gap, plate.unit * 1e-4f), density = std::clamp(rule.density, 0.0f, 1.0f);

  // its long way: along the edge that gives the least box round it (a half: along or across the middle)
  std::vector<FlatPoint> whole = plate.outline;
  if (plate.halved) whole = CutOff(whole, plate.middle[0], plate.middle[1], plate.middle[2]);
  if (whole.size() < 3) return out;
  auto box = [](const std::vector<FlatPoint>& p, FlatPoint u, float b[4]) {
    b[0] = b[2] = 1e30f, b[1] = b[3] = -1e30f;
    for (const FlatPoint& q : p) {
      const float x = Along(q, u), y = Turned(u, q);
      b[0] = std::min(b[0], x), b[1] = std::max(b[1], x), b[2] = std::min(b[2], y), b[3] = std::max(b[3], y);
    }
  };
  FlatPoint u = {1, 0};
  float b[4];
  if (plate.halved) u = Unit({-plate.middle[1], plate.middle[0]});
  else {
    float least = 1e30f;
    for (size_t i = 0; i < whole.size(); ++i) {
      const FlatPoint e = Less(whole[(i + 1) % whole.size()], whole[i]), way = Unit(e);
      if (std::hypot(e[0], e[1]) < plate.unit * 1e-4f) continue;
      box(whole, way, b);
      const float cost = (b[1] - b[0]) * (b[3] - b[2]) * (1 - 0.05f * std::hypot(e[0], e[1]) / std::max(b[1] - b[0], b[3] - b[2]));
      if (cost < least) least = cost, u = way;
    }
    if (std::hypot(plate.lead[0], plate.lead[1]) > 0.5f) {
      const FlatPoint way = Unit(plate.lead);
      box(whole, way, b);
      if ((b[1] - b[0]) * (b[3] - b[2]) * 0.82f < least) u = way;
    }
  }
  box(whole, u, b);
  if (b[3] - b[2] > b[1] - b[0]) u = {-u[1], u[0]}, box(whole, u, b);
  if (u[0] < -1e-4f || (std::fabs(u[0]) <= 1e-4f && u[1] < 0)) u = {-u[0], -u[1]};  // (the same way for a plate however it was wound)

  const float longSide = b[1] - b[0], area = AreaOf(whole), wide = area / std::max(longSide, 1e-9f);
  float cell = plate.unit * (0.16f * std::pow(0.2f, density));  // (how large the parts between lines are to be)
  if (plate.picked) cell = std::min(cell, (plate.whole > 0 ? plate.whole : wide) * (0.95f - 0.6f * density));
  cell = std::max(cell, gap * 5);
  const float in = rule.inset > 0 ? std::max(std::min(rule.inset, wide * 0.25f), gap * 1.5f) : std::clamp(wide * 0.09f, gap * 2.0f, std::max(cell * 0.3f, gap * 2.0f));
  if (plate.whole > 0 && wide * (plate.halved ? 2.0f : 1.0f) < std::max(cell * 0.75f, gap * 9)) return out;
  if (wide < in * 2 + gap * 3 || longSide < in * 2 + gap * 6) return out;
  std::vector<FlatPoint> room = DrawnIn(RoomFor(plate.outline, in), in);
  if (room.size() < 3) return out;
  if (plate.halved) room = CutOff(room, plate.middle[0], plate.middle[1], plate.middle[2]);
  if (room.size() < 3 || AreaOf(room) < area * 0.25f) return out;
  auto open = [&](FlatPoint p) { return plate.halved && std::fabs(p[0] * plate.middle[0] + p[1] * plate.middle[1] - plate.middle[2]) < plate.unit * 1e-4f; };

  // the border: which sides have one, which of its sharp corners are cut (by dice of its own: the same whatever the density, and at every try)
  Dice rimDice{plate.seed * 2246822519u + static_cast<uint32_t>(rule.seed) * 374761393u};
  const size_t sides = room.size();
  const float middling = std::max(plate.picked ? std::min(plate.unit * 0.0716f, (plate.whole > 0 ? plate.whole : wide) * 0.65f) : plate.unit * 0.0716f, gap * 5);  // (a cell at density 0.5)
  const bool small = AreaOf(room) < middling * middling * 5;
  const float loose = std::clamp(rule.open, 0.0f, 1.0f);
  std::vector<bool> middle(sides), bare(sides);
  for (size_t i = 0; i < sides; ++i) {
    const FlatPoint a = room[i], c = room[(i + 1) % sides], way = Unit(Less(c, a)), half = Add(a, Less(c, a), 0.5f);
    middle[i] = open(a) && open(c);
    const bool drawn = std::any_of(plate.there.begin(), plate.there.end(), [&](const auto& t) { return ToPiece(half, {t[0], t[1], Piece::There}) < in * 1.4f && std::fabs(Turned(Unit(Less(t[1], t[0])), way)) < 0.2f; });
    if (drawn && loose > 0) bare[i] = true;  // (one's own line is border enough)
  }
  for (size_t i = 0; i < sides; ++i)  // (nor one over lines of one's own that go across there)
    for (const auto& t : plate.there) {
      const FlatPoint a = room[i], d = Less(room[(i + 1) % sides], a), e = Less(t[1], t[0]), o = Less(t[0], a);
      const float den = Turned(d, e);
      if (std::fabs(den) < 0.2f * std::hypot(d[0], d[1]) * std::hypot(e[0], e[1])) continue;
      if (const float x = Turned(o, e) / den, y = Turned(o, d) / den; x > 0.02f && x < 0.98f && y >= 0 && y <= 1) bare[i] = true;
    }
  if (const float p = rimDice(), none = loose * (small ? 0.6f : 0.3f); p < none) bare.assign(sides, true);
  else if (p < none + loose * (small ? 0.8f : 1.1f))
    for (int k = rimDice() < 0.5f && sides > 3 ? 2 : 1; k > 0; --k) bare[std::min(static_cast<size_t>(rimDice() * static_cast<float>(sides)), sides - 1)] = true;
  const float cuts_ = small ? 1 - loose : 1 - loose * 0.5f;  // (so many of its corners)
  std::vector<FlatPoint> rim;
  std::vector<Piece::Kind> kinds;  // (the edge from there on)
  for (size_t i = 0; i < sides; ++i) {
    const size_t before = (i + sides - 1) % sides;
    const FlatPoint p = room[i], a = room[before], c = room[(i + 1) % sides];
    const float la = Far(a, p), lc = Far(c, p), turn = Along(Unit(Less(p, a)), Unit(Less(c, p)));
    const float by = std::min({middling * 0.28f, la * 0.22f, lc * 0.22f}) * rule.corners * rimDice.In(0.75f, 1.15f), chance = rimDice();
    const Piece::Kind kind = middle[i] ? Piece::Open : bare[i] ? Piece::Bare : Piece::Border;
    if (open(p) || bare[i] || bare[before] || Turned(Less(p, a), Less(c, p)) <= 0 || turn > 0.45f || by < gap * 1.5f || chance > cuts_) rim.push_back(p), kinds.push_back(kind);
    else rim.push_back(Add(p, Unit(Less(a, p)), by)), kinds.push_back(Piece::Border), rim.push_back(Add(p, Unit(Less(c, p)), by)), kinds.push_back(kind);
  }

  Net net;
  net.gap = gap;
  for (const auto& h : plate.holes) net.holes.push_back(Spun(h, u));
  net.room = Spun(rim, u);
  for (size_t i = 0; i < rim.size(); ++i) net.all.push_back({net.room[i], net.room[(i + 1) % rim.size()], kinds[i]});
  std::vector<Piece> walls;  // (what a line goes on to where its side has no border)
  {
    const std::vector<FlatPoint> edge = Spun(whole, u);  // (a half: the middle too)
    for (size_t i = 0; i < edge.size(); ++i) walls.push_back({edge[i], edge[(i + 1) % edge.size()], Piece::Open});
  }
  for (const auto& t : plate.there) {
    const std::vector<FlatPoint> s = Spun({t[0], t[1]}, u);
    walls.push_back({s[0], s[1], Piece::There});
    for (int k = 0; k <= 8; ++k)
      if (net.Inside(Add(s[0], Less(s[1], s[0]), static_cast<float>(k) / 8))) {
        net.all.push_back({s[0], s[1], Piece::There});
        break;
      }
  }
  std::function<bool(FlatPoint, FlatPoint)> doubled;
  std::vector<Piece> rims;  // (the sides as they were laid, the inner ones too)
  auto onward = [&](FlatPoint end, FlatPoint from) {  // (an end on a side without a border goes on to the edge, or to one's own line)
    const FlatPoint way = Unit(Less(end, from));
    const bool no = std::any_of(rims.begin(), rims.end(), [&](const Piece& s) { return ToPiece(end, s) < gap * 0.1f && (s.kind == Piece::Bare || (s.kind == Piece::Border && doubled(end, Unit(Less(s.b, s.a))))); });
    if (!no) return end;
    float best = 1e30f;
    for (const Piece& s : walls) {
      const FlatPoint e = Less(s.b, s.a), o = Less(s.a, end);
      const float den = Turned(way, e);
      if (std::fabs(den) < 0.2f * std::hypot(e[0], e[1])) continue;
      const float t = Turned(o, e) / den, at = Turned(o, way) / den;
      if (t > 0 && t < best && at >= -1e-3f && at <= 1.001f) best = t;
    }
    return best < in * 3.5f + gap * 4 ? Add(end, way, best) : end;
  };
  struct Laid {
    std::vector<FlatPoint> at;
    float times;
    bool ends;
    int group;  // (the bars and the frame of one row, or a band)
  };
  std::vector<Laid> laidAll;
  int group = 0;
  auto keep = [&](std::vector<FlatPoint> path, float times, bool ends = true) {
    if (ends && path.size() > 1 && Far(path.front(), path.back()) > gap * 0.01f) path.front() = onward(path.front(), path[1]), path.back() = onward(path.back(), path[path.size() - 2]);
    laidAll.push_back({std::move(path), times, ends, group});
  };
  // Every line but a band and a slot ends on another one or on the edge: one that does not goes on to the next that way, or goes.
  auto tied = [&] {
    auto next = [&](size_t of, FlatPoint p, FlatPoint way, bool* on) {  // (how far it is to the next line or edge; `on`: p lies on one)
      float best = 1e30f;
      auto meet = [&](const Piece& s) {
        if (ToPiece(p, s) < gap * 0.2f) *on = true;
        const FlatPoint e = Less(s.b, s.a), o = Less(s.a, p);
        const float den = Turned(way, e);
        if (std::fabs(den) < 0.2f * std::hypot(e[0], e[1])) return;
        if (const float t = Turned(o, e) / den, at = Turned(o, way) / den; t > 0 && t < best && at >= -1e-3f && at <= 1.001f) best = t;
      };
      for (const Piece& s : walls) meet(s);
      for (size_t i = 0; i < laidAll.size(); ++i)
        if (i != of && laidAll[i].ends)
          for (size_t k = 1; k < laidAll[i].at.size(); ++k) meet({laidAll[i].at[k - 1], laidAll[i].at[k], Piece::Cut});
      return best;
    };
    // (two that went on to the edge through each other at an open corner: the later one ends on the other)
    for (size_t i = laidAll.size(); i-- > 0;)
      for (int side = 0; side < 2 && laidAll[i].ends && laidAll[i].at.size() > 1; ++side) {
        std::vector<FlatPoint>& l = laidAll[i].at;
        FlatPoint& end = side ? l.back() : l.front();
        const FlatPoint from = side ? l[l.size() - 2] : l[1], d = Less(end, from);
        const float long_ = std::hypot(d[0], d[1]);
        float cut = 1;
        for (size_t j = 0; j < laidAll.size(); ++j)
          for (size_t k = 1; j != i && laidAll[j].ends && k < laidAll[j].at.size(); ++k) {
            const FlatPoint o = Less(laidAll[j].at[k - 1], from), e = Less(laidAll[j].at[k], laidAll[j].at[k - 1]);
            const float den = Turned(d, e);
            if (std::fabs(den) < 1e-12f) continue;
            const float t = Turned(o, e) / den, v = Turned(o, d) / den, little = gap * 0.2f / std::max(std::hypot(e[0], e[1]), 1e-9f);
            if (v > little && v < 1 - little && t > 0 && t < cut && (1 - t) * long_ > gap * 0.2f && (1 - t) * long_ < in * 3.5f + gap * 4) cut = t;
          }
        if (cut < 1) end = Add(from, d, cut);
      }
    for (bool more = true; more;) {
      more = false;
      for (size_t i = 0; i < laidAll.size() && !more; ++i) {
        std::vector<FlatPoint>& l = laidAll[i].at;
        if (!laidAll[i].ends || l.size() < 2 || Far(l.front(), l.back()) < gap * 0.01f) continue;
        for (int side = 0; side < 2 && !more; ++side) {
          const FlatPoint end = side ? l.back() : l.front(), from = side ? l[l.size() - 2] : l[1], way = Unit(Less(end, from));
          bool on = false;
          const float far = next(i, end, way, &on);
          if (on) continue;
          if (far < std::max(cell * 1.5f, in * 3.5f + gap * 4)) (side ? l.back() : l.front()) = Add(end, way, far);
          else laidAll.erase(laidAll.begin() + static_cast<ptrdiff_t>(i)), more = true;  // (those that ended on it are looked at again)
        }
      }
    }
    // (a row or a band that a line now runs through or close by goes)
    std::vector<int> gone;
    for (const Laid& d : laidAll) {
      if (d.ends) continue;
      const float least = gap * (d.times * 0.5f + 1.5f);
      for (const Laid& l : laidAll)
        for (size_t i = 1; l.ends && i < l.at.size(); ++i)
          for (size_t k = 1; k < d.at.size(); ++k) {
            const Piece a = {l.at[i - 1], l.at[i], Piece::Cut}, c = {d.at[k - 1], d.at[k], Piece::Cut};
            const FlatPoint e = Less(a.b, a.a), f = Less(c.b, c.a);
            const bool across = Turned(e, Less(c.a, a.a)) * Turned(e, Less(c.b, a.a)) < 0 && Turned(f, Less(a.a, c.a)) * Turned(f, Less(a.b, c.a)) < 0;
            if (across || std::min({ToPiece(a.a, c), ToPiece(a.b, c), ToPiece(c.a, a), ToPiece(c.b, a)}) < least) gone.push_back(d.group);
          }
    }
    std::erase_if(laidAll, [&](const Laid& l) { return !l.ends && std::find(gone.begin(), gone.end(), l.group) != gone.end(); });
    for (const Laid& l : laidAll) {
      MadeLine line{{}, l.times};
      for (const FlatPoint& p : l.at) line.at.push_back({p[0] * u[0] - p[1] * u[1], p[0] * u[1] + p[1] * u[0]});
      out.push_back(std::move(line));
    }
  };
  // (where a line of one's own already runs along the edge no second one is laid beside it)
  doubled = [&](FlatPoint p, FlatPoint way) {
    return std::any_of(net.all.begin(), net.all.end(), [&](const Piece& s) { return s.kind == Piece::There && ToPiece(p, s) < std::max(in * 0.8f + gap * 2, gap * 5.5f) && std::fabs(Turned(Unit(Less(s.b, s.a)), way)) < 0.35f; });
  };
  auto border = [&](const std::vector<FlatPoint>& loop, const std::vector<Piece::Kind>& kind) {
    const size_t n = loop.size();
    std::vector<std::vector<FlatPoint>> runs;
    bool going = false;
    for (size_t i = 0; i < n; ++i) {
      const FlatPoint a = loop[i], c = loop[(i + 1) % n], way = Unit(Less(c, a));
      const int parts = plate.there.empty() ? 1 : std::clamp(static_cast<int>(Far(a, c) / (gap * 4)) + 1, 1, 100);
      for (int k = 0; k < parts; ++k) {
        auto at = [&](int j) { return Add(a, Less(c, a), static_cast<float>(j) / static_cast<float>(parts)); };
        if (kind[i] != Piece::Border || doubled(at(k), way) || doubled(at(k + 1), way)) {
          going = false;
          continue;
        }
        if (!going) runs.push_back({at(k)});
        else if (k) runs.back().pop_back();
        runs.back().push_back(at(k + 1)), going = true;
      }
    }
    if (runs.size() > 1 && going && Far(runs.back().back(), runs.front().front()) < gap * 0.01f) {
      runs.back().insert(runs.back().end(), runs.front().begin() + 1, runs.front().end());
      runs.erase(runs.begin());
    }
    for (const auto& r : runs) keep(r, 1);
  };
  rims = net.all;
  if (rule.border > 0) border(net.room, kinds);
  if (rule.border > 1) {  // (and a second one inside it: the lines end on that one)
    const float by = gap * 3.2f;
    std::vector<FlatPoint> inner = DrawnIn(RoomFor(plate.outline, in + by), in + by);
    if (plate.halved && inner.size() > 2) inner = CutOff(inner, plate.middle[0], plate.middle[1], plate.middle[2]);
    if (inner.size() > 2 && AreaOf(inner) > area * 0.2f) {
      const std::vector<FlatPoint> spun = Spun(inner, u);
      std::vector<Piece::Kind> second(inner.size());
      for (size_t i = 0; i < inner.size(); ++i) {
        const FlatPoint half = Add(spun[i], Less(spun[(i + 1) % spun.size()], spun[i]), 0.5f);
        const auto beside = std::min_element(rims.begin(), rims.end(), [&](const Piece& a, const Piece& c) { return ToPiece(half, a) < ToPiece(half, c); });
        second[i] = open(inner[i]) && open(inner[(i + 1) % inner.size()]) ? Piece::Open : beside->kind == Piece::Bare ? Piece::Bare : Piece::Border;
      }
      std::vector<Piece> laid;
      for (size_t i = 0; i < spun.size(); ++i) laid.push_back({spun[i], spun[(i + 1) % spun.size()], second[i]});
      rims.insert(rims.end(), laid.begin(), laid.end());
      border(spun, second);
      std::erase_if(net.all, [](const Piece& s) { return s.kind == Piece::Border || s.kind == Piece::Open || s.kind == Piece::Bare; });
      net.room = spun;
      net.all.insert(net.all.end(), laid.begin(), laid.end());
    }
  }
  if (rule.pattern == "border") return tied(), out;
  const size_t rimmed = laidAll.size();

  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const FlatPoint& p : net.room)
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
  const float L = high[0] - low[0], W = high[1] - low[1], across = AreaOf(net.room) / std::max(L, 1e-9f);
  const float shallow = std::clamp(rule.angle, 10.0f, 80.0f) * kDegree, steep = std::clamp(rule.cut, 20.0f, 90.0f) * kDegree;
  const bool traces = rule.pattern != "cuts", cuts = rule.pattern != "traces";
  const float apart = std::max(cell * 0.28f, gap * 3);

  // a web: cells of five and six sides, three lines at each joint, instead of the rest
  if (rule.pattern == "web") {
    const float s = std::max(cell * 0.62f, gap * 6), wideStep = s * 1.9f, highStep = s * 1.5f;
    const uint32_t salt = dice.state;
    auto corner = [&](int x, int y, int which) {  // (a hexagon lattice's two kinds of corner, each moved a little)
      Dice d{salt ^ static_cast<uint32_t>(x * 92821 + y * 68917 + which * 283)};
      const float left = low[0] + (static_cast<float>(x) + ((y & 1) ? 0.5f : 0.0f)) * wideStep, up = low[1] + static_cast<float>(y) * highStep;
      return FlatPoint{left + d.In(-0.3f, 0.3f) * s, up + (which ? s * 0.5f : 0) + d.In(-0.24f, 0.24f) * s};
    };
    struct Thread { FlatPoint a, b; };
    std::vector<Thread> threads;
    auto thread = [&](FlatPoint a, FlatPoint c) {
      const FlatPoint way = Unit(Less(c, a));
      const float l = Far(a, c);
      const bool in_[2] = {net.Inside(a), net.Inside(c)};
      const float t = in_[0] ? net.Shoot(a, way) : 0, back = in_[1] ? net.Shoot(c, {-way[0], -way[1]}) : 0;
      if (in_[0] && t >= l) threads.push_back({a, c});
      else {
        if (in_[0] && t > 0) threads.push_back({a, Add(a, way, t)});
        if (in_[1] && back > 0) threads.push_back({c, Add(c, way, -back)});
      }
    };
    const int columns = std::min(static_cast<int>(L / wideStep) + 2, 80), rows = std::min(static_cast<int>(W / highStep) + 2, 80);
    for (int y = -1; y <= rows; ++y)
      for (int x = -1; x <= columns; ++x) {
        const int on = (y & 1) ? x + 1 : x;  // (the row above is half a step aside)
        thread(corner(x, y, 0), corner(x, y, 1)), thread(corner(x, y, 1), corner((y & 1) ? on : on - 1, y + 1, 0)), thread(corner(x, y, 1), corner((y & 1) ? on - 1 : on, y + 1, 0));
      }
    for (bool more = true; more;) {  // (those that end nowhere, and those too near an edge, go)
      more = false;
      for (size_t i = 0; i < threads.size(); ++i) {
        auto held = [&](FlatPoint p) {
          for (const Piece& w : net.all)
            if (ToPiece(p, w) < gap * 0.05f) return true;
          for (size_t k = 0; k < threads.size(); ++k)
            if (k != i && (Far(threads[k].a, p) < gap * 0.05f || Far(threads[k].b, p) < gap * 0.05f)) return true;
          return false;
        };
        const FlatPoint half = Add(threads[i].a, Less(threads[i].b, threads[i].a), 0.5f);
        const bool near = std::any_of(net.all.begin(), net.all.end(), [&](const Piece& w) { return ToPiece(half, w) < gap * 2.5f; });
        if (!near && Far(threads[i].a, threads[i].b) > gap * 1.5f && held(threads[i].a) && held(threads[i].b)) continue;
        threads.erase(threads.begin() + static_cast<ptrdiff_t>(i)), more = true;
        break;
      }
    }
    for (const Thread& t : threads) keep({t.a, t.b}, 1);
    return tied(), out;
  }

  // traces: side by side, stepping the same way at the same place (so far on that they stay as far apart)
  struct Step { FlatPoint a, b; };
  std::vector<Step> steps;
  std::vector<float> traceAt;
  const int count = traces ? std::clamp(static_cast<int>(across / (cell * 1.15f) + dice.In(-0.15f, 0.35f)), across > cell * 0.75f ? 1 : 0, 6) : 0;
  if (count) {
    const int turns = std::clamp(static_cast<int>(L / (std::max(across, cell) * 2.6f) + dice.In(-0.2f, 0.4f)), 1, 4);
    const float by = std::min(W / static_cast<float>(count + 1) * dice.In(0.5f, 0.75f), cell * 0.9f), sign = dice() < 0.5f ? -1.0f : 1.0f;
    const float run = by / std::tan(shallow);
    std::vector<float> where;
    for (int k = 0; k < turns; ++k) where.push_back(low[0] + L * (static_cast<float>(k) + dice.In(0.35f, 0.65f)) / static_cast<float>(turns));
    for (int i = 0; i < count; ++i) {
      std::vector<std::vector<FlatPoint>> best;
      float score = 0, where_ = 0;
      for (int tries = 0; tries < 14; ++tries) {  // (the first as planned; the others looser, for a plate of a waisted or pointed shape)
        const float loose = static_cast<float>(tries) / 14, middleV = low[1] + W * (static_cast<float>(i) + 1 + dice.In(-0.12f, 0.12f) * (1 + loose * 3)) / static_cast<float>(count + 1);
        const float off = (middleV - (low[1] + high[1]) * 0.5f) * std::tan(shallow * 0.5f), aside = L * dice.In(-0.2f, 0.2f) * loose;
        float v = middleV - by * 0.5f * sign, s = sign;
        std::vector<FlatPoint> path = {{low[0] - 1, v}};
        for (const float x : where) {
          const float at = x + aside - off * s;
          path.push_back({at - run * 0.5f, v}), v += by * s, path.push_back({at + run * 0.5f, v}), s = -s;
        }
        path.push_back({high[0] + 1, v});
        for (size_t k = 1; k < path.size(); ++k) path[k][0] = std::max(path[k][0], path[k - 1][0]);  // (turns too near each other run into one)
        std::vector<std::vector<FlatPoint>> parts = net.Parts(path, cell * 0.8f);
        std::erase_if(parts, [&](const auto& part) { return net.Clear(part, apart * 1.6f) < apart * 0.75f || net.Grazes(part.front(), part[1]) || net.Grazes(part.back(), part[part.size() - 2]); });
        float length = 0;
        for (const auto& part : parts)
          for (size_t k = 1; k < part.size(); ++k) length += Far(part[k - 1], part[k]) * (std::fabs(part[k][1] - part[k - 1][1]) > by * 0.3f ? 2.5f : 1.0f);  // (one with its step in it rather than a straight one)
        if (length * (1 - loose * 0.25f) > score) score = length * (1 - loose * 0.25f), best = std::move(parts), where_ = middleV;
      }
      for (const std::vector<FlatPoint>& part : best) {
        for (size_t k = 0; k + 1 < part.size(); ++k)
          if (std::fabs(part[k][1] - part[k + 1][1]) > by * 0.3f) steps.push_back({part[k], part[k + 1]});
        net.Lay(part, Piece::Trace), keep(part, 1), traceAt.push_back(where_);
      }
    }
  }
  const float axis = traceAt.empty() ? (low[1] + high[1]) * 0.5f : traceAt[traceAt.size() / 2];

  // tabs on the border
  if (rule.pattern != "traces") {
    std::vector<Piece> edges;
    for (const Piece& s : net.all)
      if (s.kind == Piece::Border && Far(s.a, s.b) > cell * 1.6f) edges.push_back(s);
    std::sort(edges.begin(), edges.end(), [](const Piece& a, const Piece& c) { return Far(a.a, a.b) > Far(c.a, c.b); });
    const int most = static_cast<int>(density * 3 + dice.In(0.4f, 1.4f));
    int made = 0;
    for (const Piece& e : edges) {
      for (int tries = 0; tries < 8 && made < most; ++tries) {
        const float l = Far(e.a, e.b), deep = cell * dice.In(0.38f, 0.55f), leg = deep / std::tan(steep), base = std::min(l * dice.In(0.35f, 0.7f), cell * 3.2f);
        if (base < leg * 2 + cell * 0.5f) continue;
        const float at = dice.In(apart, l - base - apart);
        if (at < apart) continue;
        const FlatPoint way = Unit(Less(e.b, e.a)), inward = {-way[1], way[0]};  // (anticlockwise: inside is on its left)
        const FlatPoint p = Add(e.a, way, at), q = Add(p, way, base);
        const std::vector<FlatPoint> path = {p, Add(Add(p, way, leg), inward, deep), Add(Add(q, way, -leg), inward, deep), q};
        if (net.Clear(path, deep * 1.3f) < apart * 0.7f) continue;
        net.Lay(path, Piece::Tab), keep(path, 1), ++made;
        break;
      }
    }
  }

  // slot rows and grilles, close beside a line that is there: short bars side by side, free ones or within a frame
  if (cuts && rule.pattern == "full") {
    auto set = [&](bool framed) {
      const float pitch = gap * (framed ? 3.0f : 3.4f), bar = std::clamp(cell * dice.In(0.24f, 0.4f), gap * 5, gap * 22), round = framed ? gap * 3 : 0.0f;
      const int most = std::clamp(static_cast<int>(L * 0.4f / pitch), 0, framed ? 9 : 8), count_ = most < 3 ? 0 : std::min(framed ? 5 + static_cast<int>(dice() * 5) : 3 + static_cast<int>(dice() * 5), most);
      if (count_ < (framed ? 4 : 3)) return;
      const bool along = dice() < 0.75f, slant = !framed && dice() < 0.6f;
      const FlatPoint row = along ? FlatPoint{1, 0} : FlatPoint{0, 1}, up = along ? FlatPoint{0, 1} : FlatPoint{-1, 0};
      const float lean = slant ? bar * 0.5f / std::tan(steep) * (dice() < 0.5f ? 1.0f : -1.0f) : 0, l = pitch * static_cast<float>(count_ - 1) + round * 2 + std::fabs(lean) * 2, h = bar + round * 2;
      FlatPoint best{};
      float off = 1e30f;
      for (int tries = 0; tries < 60; ++tries) {
        const FlatPoint m = {dice.In(low[0], high[0]), dice.In(low[1], high[1])};
        const FlatPoint a = Add(Add(m, row, -l * 0.5f), up, -h * 0.5f);
        const std::vector<FlatPoint> frame = {a, Add(a, row, l), Add(Add(a, row, l), up, h), Add(a, up, h), a};
        if (!net.Inside(m) || !net.Inside(a)) continue;
        const float room = net.Clear(frame, 0), want = std::max(gap * 3.5f, apart * 0.6f);
        if (room < gap * 3 || std::fabs(room - want) >= off) continue;
        if (std::any_of(net.all.begin(), net.all.end(), [&](const Piece& s) { const FlatPoint q = Less(s.a, m); return std::fabs(Along(q, row)) < l * 0.5f && std::fabs(Along(q, up)) < h * 0.5f; })) continue;  // (a line within it)
        off = std::fabs(room - want), best = m;
      }
      if (off > 1e29f) return;
      const FlatPoint a = Add(Add(best, row, -l * 0.5f), up, -h * 0.5f), c = Add(Add(a, row, l), up, h);
      const float nick = framed ? std::min(h, l) * 0.22f : 0;
      const std::vector<FlatPoint> frame = {a, Add(a, row, l), Add(c, up, -nick), Add(c, row, -nick), Add(a, up, h), a};
      net.Lay(frame, framed ? Piece::Tab : Piece::Slots);
      ++group;
      if (framed) keep(frame, 1, false);
      for (int i = 0; i < count_; ++i) {
        const FlatPoint m = Add(best, row, pitch * (static_cast<float>(i) - static_cast<float>(count_ - 1) * 0.5f));
        const float shorter = framed && i + 1 == count_ ? nick * 0.5f : 0;  // (beside the frame's cut corner)
        keep({Add(Add(m, up, -bar * 0.5f), row, -lean), Add(Add(m, up, bar * 0.5f - shorter), row, lean)}, framed ? 1.0f : 1.4f, false);
      }
    };
    const float big = AreaOf(net.room) / (cell * cell);
    for (int i = 0; i < rule.grilles; ++i)
      if (dice() < 0.3f && big > 5) set(true);
    for (int i = 0; i < rule.slots; ++i)
      if (dice() < 0.35f + density * 0.3f && big > 2.5f) set(false);
  }

  // cuts: of a handful each time the one that leaves the most room about it
  struct Cut { std::vector<FlatPoint> at; };
  std::vector<Cut> cutsMade;
  if (cuts) {
    const float lean = dice() < 0.5f ? 1.0f : -1.0f;
    const int most = std::clamp(static_cast<int>(L * across / (cell * cell * 1.3f) + 0.6f), 1, 60);
    for (int k = 0; k < most; ++k) {
      std::vector<FlatPoint> best;
      float score = apart;
      std::vector<float> sum(net.all.size() + 1, 0);
      for (size_t i = 0; i < net.all.size(); ++i) sum[i + 1] = sum[i] + (net.all[i].kind == Piece::Open || net.all[i].kind == Piece::Slots ? 0.0f : Far(net.all[i].a, net.all[i].b));
      for (int tries = 0; tries < 90; ++tries) {
        const float pick = dice() * sum.back();
        const size_t i = std::min<size_t>(static_cast<size_t>(std::upper_bound(sum.begin(), sum.end(), pick) - sum.begin()) - 1, net.all.size() - 1);
        const Piece& s = net.all[i];
        const FlatPoint from = Add(s.a, Less(s.b, s.a), dice.In(0.08f, 0.92f));
        const float side = dice() < 0.5f ? 1.0f : -1.0f, kind = dice();
        const float flow = (from[1] + side * cell * 0.4f > axis ? 1.0f : -1.0f) * side * lean * (dice() < 0.12f ? -1.0f : 1.0f);
        const float turn = kind < 0.72f ? steep : kind < 0.86f ? shallow : 90 * kDegree;
        const FlatPoint way = {std::cos(turn) * flow, std::sin(turn) * side};
        if (std::fabs(Turned(Unit(Less(s.b, s.a)), way)) < 0.42f) continue;
        const FlatPoint begin = Add(from, way, gap * 0.02f);
        if (!net.Inside(Add(from, way, gap))) continue;
        float met = 0;
        float l = net.Shoot(begin, way, &met);
        if (l > 1e29f) continue;
        std::vector<FlatPoint> path = {from, Add(begin, way, l)};
        if (dice() < 0.28f && l > cell * 0.7f) {  // (it turns along the plate half way)
          const FlatPoint bend = Add(from, way, l * dice.In(0.4f, 0.65f)), on = {way[0] >= 0 ? 1.0f : -1.0f, 0};
          const float rest = net.Shoot(bend, on, &met);
          if (rest < cell * 3 && rest > cell * 0.4f) path = {from, bend, Add(bend, on, rest)}, l = l * 0.5f + rest;
        }
        if (met < 0.42f || l < cell * 0.5f || l > cell * 4.5f) continue;
        const float room = net.Clear(path, std::min(apart * 2, l * 0.45f)) * (path.size() == 2 && turn == steep ? 1.15f : 1.0f);
        if (room > score) score = room, best = path;
      }
      if (best.empty()) break;
      net.Lay(best, Piece::Cut), keep(best, 1), cutsMade.push_back({best});
    }
    // some of them in threes
    const int threes = static_cast<int>(density * 2.2f + dice.In(0, 0.8f));
    const float beside = std::max(cell * 0.17f, gap * 3);
    int made = 0;
    for (const Cut& c : cutsMade) {
      if (made >= threes || c.at.size() != 2 || Far(c.at[0], c.at[1]) < cell * 0.8f) continue;
      const FlatPoint way = Unit(Less(c.at[1], c.at[0]));
      for (const float side : {1.0f, -1.0f}) {
        const FlatPoint off = {-way[1] * side, way[0] * side}, half = Add(c.at[0], Less(c.at[1], c.at[0]), 0.5f);
        std::vector<std::vector<FlatPoint>> two;
        for (const float far : {beside, beside * 2}) {
          const FlatPoint m = Add(half, off, far);
          if (!net.Inside(m)) break;
          const float ahead = net.Shoot(m, way), back = net.Shoot(m, {-way[0], -way[1]});
          if (ahead > cell * 3 || back > cell * 3 || ahead + back < cell * 0.5f) break;
          std::vector<FlatPoint> path = {Add(m, way, -back), Add(m, way, ahead)};
          if (net.Grazes(path[0], path[1]) || net.Grazes(path[1], path[0]) || net.Clear(path, std::min(beside * 2, (ahead + back) * 0.45f)) < beside * 0.8f) break;
          two.push_back(path);
        }
        if (two.size() < 2) continue;
        for (const auto& p : two) net.Lay(p, Piece::Cut), keep(p, 1);
        ++made;
        break;
      }
    }
  }

  // bands: broad and dark, beside a trace's step or a cut
  std::vector<std::pair<FlatPoint, FlatPoint>> hosts;
  for (const Step& s : steps) hosts.emplace_back(s.a, s.b);
  for (const Cut& c : cutsMade)
    if (c.at.size() == 2) hosts.emplace_back(c.at[0], c.at[1]);
  std::stable_sort(hosts.begin(), hosts.end(), [](const auto& a, const auto& c) { return Far(a.first, a.second) > Far(c.first, c.second); });
  int bands = 0;  // (about one plate in three has one; a small one none: alone beside a line or two it looks lost)
  for (int i = 0; i < rule.bands; ++i) bands += rimDice() < 0.36f && AreaOf(room) > middling * middling * 8;
  for (const auto& [p, q] : hosts) {
    if (bands <= 0) break;
    const float l = Far(p, q), times = std::clamp(cell * 0.11f / gap, 2.0f, 4.0f), off = gap * (times * 0.5f + 2.5f);
    if (l < cell * 0.7f) continue;
    const FlatPoint way = Unit(Less(q, p));
    std::vector<FlatPoint> best;
    float score = gap * (times * 0.5f + 2.0f);
    for (const float side : {1.0f, -1.0f})
      for (const float from : {0.12f, 0.2f, 0.3f}) {
        const FlatPoint away = {-way[1] * side * off, way[0] * side * off};
        const std::vector<FlatPoint> path = {Add(Add(p, way, l * from), away), Add(Add(p, way, l * (1 - from)), away)};
        if (Far(path[0], path[1]) < cell * 0.35f) continue;
        if (const float room = net.Clear(path, gap * 0.5f); room > score) score = room * 1.02f, best = path;
      }
    if (best.empty()) continue;
    ++group, net.Lay(best, Piece::Cut), keep(best, times, false), --bands;
  }
  float length = 0;
  for (size_t i = rimmed; i < laidAll.size(); ++i)
    for (size_t k = 1; k < laidAll[i].at.size(); ++k) length += Far(laidAll[i].at[k - 1], laidAll[i].at[k]);
  tied();
  *full = length * cell / std::max(AreaOf(net.room) * 1.1f, 1e-12f);
  return out;
}

}  // namespace

std::vector<MadeLine> MakeLines(const PlateToLine& plate, const LineRule& rule) {
  std::vector<MadeLine> best;
  float off = 1e30f;
  for (uint32_t i = 0; i < (plate.picked ? 8u : 3u); ++i) {  // (of some tries the one nearest the density: chance alone leaves a small plate too bare or too full)
    float full = 0;
    std::vector<MadeLine> one = OneTry(plate, rule, i, &full);
    if (const float d = std::fabs(full - 1); d < off) off = d, best = std::move(one);
    if (off < 0.06f) break;
  }
  return best;
}

std::vector<FlatPoint> Straight(const std::vector<FlatPoint>& line, float slack) {
  if (line.size() < 3) return line;
  const Piece whole = {line.front(), line.back(), Piece::There};
  size_t far = 0;
  float most = slack;
  for (size_t i = 1; i + 1 < line.size(); ++i)
    if (const float d = ToPiece(line[i], whole); d > most) most = d, far = i;
  if (!far) return {line.front(), line.back()};
  std::vector<FlatPoint> out = Straight({line.begin(), line.begin() + static_cast<ptrdiff_t>(far) + 1}, slack), rest = Straight({line.begin() + static_cast<ptrdiff_t>(far), line.end()}, slack);
  out.insert(out.end(), rest.begin() + 1, rest.end());
  return out;
}

std::vector<std::vector<FlatPoint>> ClosedParts(const std::vector<FlatPoint>& outline, const std::vector<std::array<FlatPoint, 2>>& lines, float reach) {
  if (lines.empty()) return {outline};
  std::vector<std::array<FlatPoint, 2>> all;
  for (size_t i = 0; i < outline.size(); ++i) all.push_back({outline[i], outline[(i + 1) % outline.size()]});
  for (const auto& l : lines) {  // (a little longer: an end that all but meets another line does)
    const FlatPoint way = Unit(Less(l[1], l[0]));
    if (Far(l[0], l[1]) > reach * 0.05f) all.push_back({Add(l[0], way, -reach), Add(l[1], way, reach)});
  }
  std::vector<FlatPoint> at;
  auto point = [&](FlatPoint p) {
    for (size_t i = 0; i < at.size(); ++i)
      if (Far(at[i], p) < reach * 0.15f) return static_cast<int>(i);
    at.push_back(p);
    return static_cast<int>(at.size()) - 1;
  };
  std::vector<std::vector<int>> next;
  auto join = [&](int a, int b) {
    next.resize(at.size());
    if (a == b || std::find(next[static_cast<size_t>(a)].begin(), next[static_cast<size_t>(a)].end(), b) != next[static_cast<size_t>(a)].end()) return;
    next[static_cast<size_t>(a)].push_back(b), next[static_cast<size_t>(b)].push_back(a);
  };
  for (size_t i = 0; i < all.size(); ++i) {
    const FlatPoint d = Less(all[i][1], all[i][0]);
    std::vector<float> cuts = {0, 1};
    for (size_t k = 0; k < all.size(); ++k) {
      if (k == i) continue;
      const FlatPoint e = Less(all[k][1], all[k][0]), o = Less(all[k][0], all[i][0]);
      const float den = Turned(d, e);
      if (std::fabs(den) < 1e-4f * std::hypot(d[0], d[1]) * std::hypot(e[0], e[1])) continue;
      const float t = Turned(o, e) / den, v = Turned(o, d) / den;
      if (t > 0 && t < 1 && v > -1e-4f && v < 1.0001f) cuts.push_back(t);
    }
    std::sort(cuts.begin(), cuts.end());
    int last = point(all[i][0]);
    for (size_t k = 1; k < cuts.size(); ++k) {
      const int now = point(Add(all[i][0], d, cuts[k]));
      join(last, now), last = now;
    }
  }
  next.resize(at.size());
  for (bool more = true; more;) {  // (what ends in the open closes nothing)
    more = false;
    for (size_t i = 0; i < next.size(); ++i)
      if (next[i].size() == 1) {
        auto& other = next[static_cast<size_t>(next[i][0])];
        other.erase(std::find(other.begin(), other.end(), static_cast<int>(i))), next[i].clear(), more = true;
      }
  }
  std::vector<std::array<int, 2>> walked;
  std::vector<std::vector<FlatPoint>> out;
  for (size_t i = 0; i < next.size(); ++i)
    for (const int first : next[i]) {
      int a = static_cast<int>(i), b = first;
      std::vector<FlatPoint> part;
      bool seen = false;
      for (size_t steps = 0; steps < at.size() * 6; ++steps) {  // (round the part on its left: at each corner the first way clockwise from where one came)
        if (std::find(walked.begin(), walked.end(), std::array<int, 2>{a, b}) != walked.end()) {
          seen = steps == 0;
          break;
        }
        walked.push_back({a, b}), part.push_back(at[static_cast<size_t>(a)]);
        const FlatPoint from = Less(at[static_cast<size_t>(a)], at[static_cast<size_t>(b)]);
        int on = a;
        float least = 1e30f;
        for (const int c : next[static_cast<size_t>(b)]) {
          if (c == a) continue;
          const FlatPoint way = Less(at[static_cast<size_t>(c)], at[static_cast<size_t>(b)]);
          float turn = std::atan2(Turned(way, from), Along(way, from));
          if (turn <= 0) turn += 6.2831853f;
          if (turn < least) least = turn, on = c;
        }
        a = b, b = on;
      }
      if (seen || part.size() < 3 || AreaOf(part) <= reach * reach) continue;
      for (bool more = true; more && part.size() > 3;) {  // (the corners that are none)
        more = false;
        for (size_t k = 0; k < part.size(); ++k)
          if (ToPiece(part[k], {part[(k + part.size() - 1) % part.size()], part[(k + 1) % part.size()], Piece::Open}) < reach * 0.12f) {
            part.erase(part.begin() + static_cast<ptrdiff_t>(k)), more = true;
            break;
          }
      }
      out.push_back(std::move(part));
    }
  return out;
}

}  // namespace maptool
