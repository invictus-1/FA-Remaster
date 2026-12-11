// (line_maker.h) The Cybran's: a border inside the plate's edge, its corners cut; traces along the plate that step sideways at a shallow angle and
// run on, side by side; trapezoid tabs on the border; cuts at a steep angle, leaning one way on each side of the first trace; some of them in
// threes; broad bands beside them; slot rows and grilles; or a web of cells in their place. Every line but a band and a slot ends on another one
// or on the plate's edge, none cross. Borders differ from plate to plate: left out, open on a side, some corners cut. The angles: the originals' lines measured on their
// models (opus55/renderer.md, 2026-12-10): along and across, then 25 to 35 and 60 to 65 degrees. The motifs: visuals/line_study.
// The Aeon's (AeonWork): no border, lines along the plate's long sides, short ones to its edge, brackets, long curves, marks; or a maze.
// The Seraphim's (SeraWork): rings in rings and pointed ovals, lines that step, fork and end on them, on the edge or in a small ring; one line with dots down a narrow plate.
// The UEF's (UefWork): the same border, then the plate divided by straight lines along and across, in three with the outer two alike or in two, a
// divider stepping at 45 degrees at times; its panels plain, framed, hatched, ribbed, with a framed vent or with broad slots.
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
  float round = 0;  // (a path ends on what is this near to its end: a ring of many short pieces)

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
    for (size_t i = 0; i < all.size(); ++i) first[i] = ToPiece(path.front(), all[i]) < on + round, last[i] = ToPiece(path.back(), all[i]) < on + round;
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

// The UEF's, within the border: a plate divided straight along and across into rectangular panels (sometimes the dividing line steps aside at 45
// degrees), the same on both sides of its middle where it can be, and a few of the panels filled: a frame with cut corners, two or three hatches,
// a row of ribs, a framed vent, broad slots. The rest stay plain. Nothing else slants (its originals' lines: 97 of 100 lie along or across).
struct UefWork {
  const LineRule& rule;
  Net& net;
  Dice& dice;
  float cell, gap;
  std::function<void(std::vector<FlatPoint>, float, bool)> keep;  // (line, times the gap, it ends on others)
  std::function<void()> group;
  int ribs = 0, vents = 0, slots = 0, work = 0, broad = 0;  // (broad: so many rows of broad slots at most)

  using Shape = std::vector<FlatPoint>;
  static void Box(const Shape& p, float b[4]) {
    b[0] = b[2] = 1e30f, b[1] = b[3] = -1e30f;
    for (const FlatPoint& q : p) b[0] = std::min(b[0], q[0]), b[1] = std::max(b[1], q[0]), b[2] = std::min(b[2], q[1]), b[3] = std::max(b[3], q[1]);
  }
  // Where a line along an axis (0: x = at, 1: y = at) lies within a shape: from, to, in pairs.
  static std::vector<float> Meets(const Shape& p, int axis, float at) {
    std::vector<float> out;
    const size_t a = static_cast<size_t>(axis), b = 1 - a;
    for (size_t i = 0; i < p.size(); ++i) {
      const FlatPoint x = p[i], y = p[(i + 1) % p.size()];
      if ((x[a] > at) != (y[a] > at)) out.push_back(x[b] + (y[b] - x[b]) * (at - x[a]) / (y[a] - x[a]));
    }
    std::sort(out.begin(), out.end());
    return out;
  }
  bool OpenSide(FlatPoint a, FlatPoint b) const {  // (the plate's middle: the other half goes on there)
    const float near = gap * 0.05f;
    return std::any_of(net.all.begin(), net.all.end(), [&](const Piece& s) { return s.kind == Piece::Open && ToPiece(a, s) < near && ToPiece(b, s) < near; });
  }
  // The shape drawn in by so much, its corners cut. Empty: too narrow. A side on the plate's middle stays where it is; `from`: the line begins after it.
  Shape Inner(const Shape& p, float by, float corner, size_t* from) const {
    size_t side = p.size();
    for (size_t i = 0; i < p.size(); ++i)
      if (Far(p[i], p[(i + 1) % p.size()]) > gap && OpenSide(p[i], p[(i + 1) % p.size()])) side = i;
    Shape whole = p;
    FlatPoint n{};
    float c = 0;
    if (side < p.size()) {  // (both halves, then this one of it)
      const FlatPoint a = p[side], way = Unit(Less(p[(side + 1) % p.size()], a));
      n = {way[1], -way[0]}, c = Along(n, a);  // (outward)
      whole.clear();
      for (size_t i = 1; i <= p.size(); ++i) whole.push_back(p[(side + i) % p.size()]);
      for (size_t i = p.size() - 1; i-- > 1;) whole.push_back(Add(whole[i], n, (c - Along(n, whole[i])) * 2));
    }
    Shape in = RoomFor(whole, by);
    if (in.size() < 3) return {};
    in = DrawnIn(in, by);
    Shape cut;
    for (size_t i = 0; i < in.size(); ++i) {
      const FlatPoint q = in[i], a = in[(i + in.size() - 1) % in.size()], b = in[(i + 1) % in.size()];
      const float l = std::min({corner, Far(a, q) * 0.34f, Far(b, q) * 0.34f});
      if (l < gap * 1.2f || Turned(Less(q, a), Less(b, q)) <= 0 || Along(Unit(Less(q, a)), Unit(Less(b, q))) > 0.5f) cut.push_back(q);
      else cut.push_back(Add(q, Unit(Less(a, q)), l)), cut.push_back(Add(q, Unit(Less(b, q)), l));
    }
    *from = cut.size();
    if (side == p.size()) return cut;
    cut = CutOff(cut, n[0], n[1], c);
    for (size_t i = 0; i < cut.size(); ++i)
      if (std::fabs(Along(n, cut[i]) - c) < gap * 0.02f && std::fabs(Along(n, cut[(i + 1) % cut.size()]) - c) < gap * 0.02f) *from = i + 1;
    return cut;
  }
  static Shape Loop(const Shape& p, size_t from) {
    Shape out;
    if (from == p.size()) out = p, out.push_back(p.front());
    else
      for (size_t i = 0; i < p.size(); ++i) out.push_back(p[(from + i) % p.size()]);
    return out;
  }
  bool Draw(const Shape& path, float room, Piece::Kind kind = Piece::Tab, bool ends = true) {
    if (path.size() < 2 || net.Clear(path, room * 1.5f) < room * 0.8f) return false;
    net.Lay(path, kind), keep(path, 1, ends);
    return true;
  }

  // Bars side by side across the long way of a shape. `broad`: a few wide ones.
  bool Bars(const Shape& p, float off, float broad, int least, int most, bool on) {
    float b[4];
    Box(p, b);
    const size_t axis = b[1] - b[0] >= b[3] - b[2] ? 0 : 1;
    const float from = b[axis * 2], to = b[axis * 2 + 1], pitch = std::max(gap * (broad > 1 ? broad + 2.6f : 3.4f), cell * (on ? 0.2f : 0.14f)), room = to - from - off * 2;
    const bool open = OpenEnd(p, axis, from), far = OpenEnd(p, axis, to);  // (beside the plate's middle: half a step from it)
    const int count = std::min(static_cast<int>(room / pitch) + 1, most);
    if (count < least) return false;
    const float run = pitch * static_cast<float>(count - 1), begin = open ? from + pitch * 0.5f : far ? to - pitch * 0.5f - run : (from + to - run) * 0.5f;
    std::vector<Shape> bars;
    float longest = 0;
    for (int i = 0; i < count; ++i) {
      const float at = begin + pitch * static_cast<float>(i);
      const std::vector<float> meets = Meets(p, static_cast<int>(axis), at);
      if (meets.size() != 2) continue;
      const bool low = OpenEnd(p, 1 - axis, meets[0]), high = OpenEnd(p, 1 - axis, meets[1]);
      const float a = meets[0] + (on || low ? 0 : off), c = meets[1] - (on || high ? 0 : off);
      if (c - a < gap * 3.5f) continue;
      longest = std::max(longest, c - a);
      bars.push_back(axis ? Shape{{a, at}, {c, at}} : Shape{{at, a}, {at, c}});
    }
    std::erase_if(bars, [&](const Shape& s) { return Far(s[0], s[1]) < longest * 0.5f || net.Clear(s, on ? gap * 2.5f : 0) < gap * (broad * 0.5f + 1.2f); });
    if (static_cast<int>(bars.size()) < least) return false;
    group();
    for (const Shape& s : bars) net.Lay(s, Piece::Slots), keep(s, broad > 1 ? broad : on ? 1.0f : 1.25f, on);
    return true;
  }
  bool OpenEnd(const Shape& p, size_t axis, float at) const {
    for (size_t i = 0; i < p.size(); ++i)
      if (const FlatPoint a = p[i], c = p[(i + 1) % p.size()]; std::fabs(a[axis] - at) < gap * 0.05f && std::fabs(c[axis] - at) < gap * 0.05f && Far(a, c) > gap && OpenSide(a, c)) return true;
    return false;
  }

  // What a panel is filled with. `with`: dice of its own, the same for the two on each side of the middle.
  void Fill(const Shape& p, Dice with) {
    float b[4];
    Box(p, b);
    const float w = b[1] - b[0], h = b[3] - b[2], area = AreaOf(p), low = std::min(w, h), high = std::max(w, h), off = std::max(cell * 0.14f, gap * 3), corner = std::min(low * 0.13f, cell * 0.2f) * rule.corners;
    if (p.size() < 3 || low < gap * 9 || area < w * h * 0.35f) return;
    const bool panels = rule.pattern == "panels", full = rule.pattern == "full";
    const float pick = with(), big = area / (cell * cell), plain = 0.46f - 0.3f * std::clamp(rule.density, 0.0f, 1.0f) - (big > 5 ? 0.2f : 0.0f);
    if (pick < plain) return;
    const float kind = with();
    if (!panels && ribs < (full ? rule.slots * 2 : 8) && kind < (full ? 0.34f : 1.0f) && high > gap * 14) {
      const bool on = with() < 0.35f;
      if (Bars(p, off, 1, 4, on ? 9 : 14, on)) {
        ++ribs;
        return;
      }
    }
    if (full && vents < rule.grilles && kind > 0.82f && low > gap * 16) {  // (a vent: a frame and its ribs)
      size_t from = 0;
      const Shape in = Inner(p, off, corner, &from);
      if (in.size() > 2 && Draw(Loop(in, from), gap * 2)) {
        ++vents, Bars(in, gap * 3, 1, 3, 16, false);
        return;
      }
    }
    if (full && slots < broad && kind > 0.7f && big < 5 && low > gap * 12) {
      if (Bars(p, off * 1.4f, std::clamp(cell * 0.1f / gap, 2.0f, 4.0f), 2, 3, false)) {
        ++slots;
        return;
      }
    }
    if (kind > 0.34f && kind < 0.56f && high > low * 1.25f && low > gap * 12) {  // (hatches side by side)
      const size_t axis = w >= h ? 0 : 1;
      const int count = high > low * 2.6f ? 3 : 2;
      const float from = b[axis * 2] + off * 0.5f, step = (high - off) / static_cast<float>(count);
      bool any = false;
      for (int i = 0; i < count; ++i) {
        const float a = from + step * static_cast<float>(i);
        Shape part = axis ? CutOff(CutOff(p, 0, -1, -a), 0, 1, a + step) : CutOff(CutOff(p, -1, 0, -a), 1, 0, a + step);
        size_t begin = 0;
        const Shape in = part.size() > 2 ? Inner(part, std::max(off * 0.5f, gap * 1.6f), corner * 0.7f, &begin) : Shape();
        if (in.size() > 2 && AreaOf(in) > gap * gap * 30) any |= Draw(Loop(in, begin), gap * 2);
      }
      if (any) return;
    }
    size_t from = 0;
    const Shape in = Inner(p, off, corner, &from);
    if (in.size() < 3 || AreaOf(in) < area * 0.25f || !Draw(Loop(in, from), gap * 2)) return;
    if (full && big > 2.5f && vents < rule.grilles * 2 && with() < 0.5f) {  // (a large one is not left empty: ribs in one end of it)
      float c[4];
      Box(in, c);
      const size_t axis = c[1] - c[0] >= c[3] - c[2] ? 0 : 1;
      const float span = (c[axis * 2 + 1] - c[axis * 2]) * 0.4f, side = with() < 0.5f ? 1.0f : -1.0f, at = side > 0 ? c[axis * 2 + 1] - span : c[axis * 2] + span;
      const Shape end = axis ? CutOff(in, 0, -side, -side * at) : CutOff(in, -side, 0, -side * at);
      if (end.size() > 2 && Bars(end, gap * 3, 1, 4, 12, false)) ++vents;
    }
  }

  // A line straight through a shape (axis 0: at x = at); false: it would come too near another one.
  bool Divide(const Shape& p, int axis, float at) {
    const std::vector<float> m = Meets(p, axis, at);
    if (m.size() < 2 || m.size() % 2) return false;
    std::vector<Shape> lines;
    for (size_t i = 0; i + 1 < m.size(); i += 2) lines.push_back(axis ? Shape{{m[i], at}, {m[i + 1], at}} : Shape{{at, m[i]}, {at, m[i + 1]}});
    const float near = std::max(cell * 0.24f, gap * 3);
    for (const Shape& l : lines)
      if (net.Clear(l, std::min(near * 1.6f, Far(l[0], l[1]) * 0.4f)) < near || net.Grazes(l[0], l[1]) || net.Grazes(l[1], l[0])) return false;
    for (const Shape& l : lines) net.Lay(l, Piece::Cut), keep(l, 1, true);
    return true;
  }
  static Shape Side(const Shape& p, int axis, float at, bool more) {
    const float s = more ? -1.0f : 1.0f;
    return axis ? CutOff(p, 0, s, s * at) : CutOff(p, s, 0, s * at);
  }

  // `with`: the dice this part and its likeness on the other side of the middle share; `flip`: it is that likeness (its places run the other way).
  void Part(const Shape& p, int depth, Dice with, bool flip) {
    if (p.size() < 3 || ++work > 200) return;
    float b[4];
    Box(p, b);
    const float w = b[1] - b[0], h = b[3] - b[2], area = AreaOf(p);
    const float most = cell * (rule.pattern == "ribs" ? 2.6f : 2.1f);
    if (area < gap * gap * 60) return;
    if (depth > 6 || (w < most * 1.15f && h < most * 1.15f) || area < cell * cell * 2) return Fill(p, with);
    for (int tries = 0; tries < 6; ++tries) {
      const int axis = (w >= h) != (tries > 3) ? 0 : 1;  // (across its longer way)
      const float from = b[axis * 2], l = axis ? h : w, over = axis ? w : h;
      const bool open = OpenEnd(p, static_cast<size_t>(axis), from), far = OpenEnd(p, static_cast<size_t>(axis), from + l);
      const float least = std::max(cell * 0.6f, gap * 10), how = with();
      if (l < least * 2) continue;
      if (how < 0.55f && !open && !far && l > least * 3.2f) {  // (in three, the outer two alike)
        const float side = std::clamp(l * with.In(0.18f, 0.34f), least, l / 3);
        const float a = from + side, c = from + l - side;
        // now and then a panel line that steps aside between two others
        if (axis == 1 && over > cell * 3 && with() < 0.4f && Stepped(p, b, a, c, with)) return;
        if (!Divide(p, axis, a)) continue;
        const bool both = Divide(p, axis, c);
        const Dice outer{with.state ^ 0x51ED270Bu}, inner{with.state ^ 0x2545F491u};
        Part(Side(p, axis, a, false), depth + 1, outer, axis ? flip : false);
        if (both) Part(Side(Side(p, axis, a, true), axis, c, false), depth + 1, inner, flip), Part(Side(p, axis, c, true), depth + 1, outer, axis ? flip : true);
        else Part(Side(p, axis, a, true), depth + 1, inner, flip);
        return;
      }
      static constexpr float kShares[] = {0.5f, 0.38f, 0.62f, 0.33f, 0.67f, 0.28f, 0.72f};
      float share = kShares[std::min<size_t>(static_cast<size_t>(with() * 7), 6)];
      if (flip && axis == 0) share = 1 - share;
      const float at = from + std::clamp(l * share, least, l - least);
      if (!Divide(p, axis, at)) continue;
      const Dice one{with.state ^ 0x51ED270Bu}, two{with.state ^ 0x2545F491u};
      const bool turned = flip && axis == 0;
      Part(Side(p, axis, at, false), depth + 1, turned ? two : one, flip), Part(Side(p, axis, at, true), depth + 1, turned ? one : two, flip);
      return;
    }
    Fill(p, with);
  }
  // Two lines along a wide part, nearer to its edges on one end and stepping in at 45 degrees (as far as `angle` says).
  bool Stepped(const Shape& p, const float b[4], float a, float c, Dice& with) {
    const float w = b[1] - b[0], by = std::min((c - a) * 0.2f, cell * 0.5f), run = by / std::tan(std::clamp(rule.angle, 10.0f, 80.0f) * kDegree);
    if (by < gap * 5 || run > w * 0.3f) return false;
    const bool left = with() < 0.5f;
    const float x = b[0] + w * with.In(0.36f, 0.64f), begin = x - run * 0.5f, end = x + run * 0.5f;
    const float al = left ? a : a + by, ar = left ? a + by : a, cl = left ? c : c - by, cr = left ? c - by : c;
    auto edge = [&](float y, bool high) {
      const std::vector<float> m = Meets(p, 1, y);
      return m.size() == 2 ? m[high ? 1 : 0] : 1e30f;
    };
    const Shape low = {{edge(al, false), al}, {begin, al}, {end, ar}, {edge(ar, true), ar}}, high = {{edge(cl, false), cl}, {begin, cl}, {end, cr}, {edge(cr, true), cr}};
    const float near = std::max(cell * 0.24f, gap * 3);
    for (const Shape* l : {&low, &high})
      for (const FlatPoint& q : *l)
        if (std::fabs(q[0]) > 1e29f) return false;
    if (low[0][0] > begin || low[3][0] < end || high[0][0] > begin || high[3][0] < end) return false;
    if (net.Clear(low, near * 1.6f) < near || net.Clear(high, near * 1.6f) < near || net.Grazes(low[0], low[1]) || net.Grazes(low[3], low[2]) || net.Grazes(high[0], high[1]) || net.Grazes(high[3], high[2])) return false;
    net.Lay(low, Piece::Cut), keep(low, 1, true), net.Lay(high, Piece::Cut), keep(high, 1, true);
    const Dice one{with.state ^ 0x51ED270Bu}, two{with.state ^ 0x2545F491u}, three{with.state ^ 0x9E3779B9u}, four{with.state ^ 0x7F4A7C15u};
    for (int side = 0; side < 2; ++side) {
      const Shape half = Side(p, 0, side ? end : begin, side == 1);
      const float u = side ? ar : al, v = side ? cr : cl;
      Part(Side(half, 1, u, false), 3, side ? two : one, false), Part(Side(half, 1, v, true), 3, side ? two : one, false);
      Part(Side(Side(half, 1, u, true), 1, v, false), 3, side ? four : three, false);
    }
    return true;
  }
};

// One try at a plate. `full`: how full of lines it is inside its border, 1 as its density asks for.
// The Aeon's: plates mostly smooth. A line follows a long side of the plate, round its bends, and steps aside at 45 degrees now and then; short
// lines run from it to the edge, some of them in pairs; open brackets with cut corners stand on an edge or on such a line; a long curve sweeps
// over a large plate; two or three thick short marks, or dots in a row, beside a step. No border. `circuit`: the maze on its dark parts, lines that
// turn square and at 45 degrees until they meet another.
struct AeonWork {
  const LineRule& rule;
  Net& net;
  Dice& dice;
  float cell, gap;
  std::function<void(std::vector<FlatPoint>, float, bool)> keep;  // (line, times the gap, it ends on others)
  std::function<void()> group;
  std::function<size_t(size_t)> back = {};  // (how many lines there are; those after the so-manieth go)
  float drawn = 0;
  static constexpr float kFull = 0.95f;  // (so much line on a plate of a cell's size, at density's own cell)

  using Shape = std::vector<FlatPoint>;
  struct Side {  // a run of the plate's edge that bends little
    Shape at, in;                // places, the way inward at each
    std::vector<float> gone;     // how far along
    float Long() const { return gone.back(); }
    FlatPoint Place(float s, float off, FlatPoint* inward = nullptr) const {
      size_t i = 1;
      while (i + 1 < gone.size() && gone[i] < s) ++i;
      const float t = (s - gone[i - 1]) / std::max(gone[i] - gone[i - 1], 1e-9f), k = std::clamp(t, 0.0f, 1.0f);
      const FlatPoint n = Unit(Add(in[i - 1], Less(in[i], in[i - 1]), k));
      if (inward) *inward = n;
      return Add(Add(at[i - 1], Less(at[i], at[i - 1]), t), n, off);
    }
  };
  struct Step {  // where a line along a side is how far from it
    float s, off;
  };
  struct Run {
    size_t side;
    std::vector<Step> steps;
  };
  std::vector<Side> sides, inner;  // (inner: a half's, along the plate's middle)
  std::vector<Run> runs;

  static float Length(const Shape& p) {
    float l = 0;
    for (size_t i = 1; i < p.size(); ++i) l += Far(p[i - 1], p[i]);
    return l;
  }
  bool Draw(const Shape& path, float room) {
    if (path.size() < 2 || net.Clear(path, room * 1.5f) < room * 0.8f) return false;
    net.Lay(path, Piece::Tab), keep(path, 1, true), drawn += Length(path);
    return true;
  }
  void FindSides() {
    const Shape& r = net.room;
    const size_t n = r.size();
    auto middle = [&](size_t i) { return net.all[i].kind == Piece::Open; };
    auto sharp = [&](size_t i) {  // (at its i-th corner)
      const size_t b = (i + n - 1) % n;
      return middle(i) != middle(b) || Along(Unit(Less(r[i], r[b])), Unit(Less(r[(i + 1) % n], r[i]))) < 0.8f;
    };
    size_t first = 0;
    while (first < n && !sharp(first)) ++first;
    if (first == n) first = 0;
    for (size_t k = 0; k < n;) {
      const size_t begin = (first + k) % n;
      Side s;
      s.at.push_back(r[begin]);
      do s.at.push_back(r[(first + ++k) % n]);
      while (k < n && !sharp((first + k) % n));
      for (int round = 0; round < 2 && s.at.size() > 2; ++round) {  // (a bend of few corners made round)
        Shape smooth = {s.at.front()};
        for (size_t i = 1; i + 1 < s.at.size(); ++i) smooth.push_back(Add(s.at[i], Less(s.at[i - 1], s.at[i]), 0.25f)), smooth.push_back(Add(s.at[i], Less(s.at[i + 1], s.at[i]), 0.25f));
        smooth.push_back(s.at.back()), s.at = std::move(smooth);
      }
      Shape clean = {s.at.front()};
      for (const FlatPoint& p : s.at)
        if (Far(p, clean.back()) > gap * 0.05f) clean.push_back(p);
      if (clean.size() < 2) continue;
      s.at = std::move(clean), s.gone = {0};
      for (size_t i = 0; i < s.at.size(); ++i) {
        if (i) s.gone.push_back(s.gone.back() + Far(s.at[i - 1], s.at[i]));
        FlatPoint way{};
        if (i) way = Add(way, Unit(Less(s.at[i], s.at[i - 1])));
        if (i + 1 < s.at.size()) way = Add(way, Unit(Less(s.at[i + 1], s.at[i])));
        way = Unit(way), s.in.push_back({-way[1], way[0]});
      }
      (middle(begin) ? inner : sides).push_back(std::move(s));
    }
    std::stable_sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.Long() > b.Long() * 1.001f; });
  }
  float Room(const Side& side, float s) const {  // (how far it is across the plate there)
    FlatPoint n;
    const FlatPoint p = side.Place(s, gap * 0.1f, &n);
    return net.Shoot(p, n, nullptr, gap * 0.2f);
  }
  static float Off(const Run& run, float s) {
    size_t i = 1;
    while (i + 1 < run.steps.size() && run.steps[i].s < s) ++i;
    const Step &a = run.steps[i - 1], &b = run.steps[i];
    return a.off + (b.off - a.off) * std::clamp((s - a.s) / std::max(b.s - a.s, 1e-9f), 0.0f, 1.0f);
  }
  Shape Path(const Run& run) const {
    const Side& side = sides[run.side];
    std::vector<float> places;
    for (const Step& t : run.steps) places.push_back(t.s);
    for (const float g : side.gone)
      if (g > run.steps.front().s && g < run.steps.back().s) places.push_back(g);
    std::sort(places.begin(), places.end());
    Shape out;
    for (const float s : places)
      if (const FlatPoint p = side.Place(s, Off(run, s)); out.empty() || Far(p, out.back()) > gap * 0.1f) out.push_back(p);
    return out;
  }
  // A line along a side. Each end goes on to what it meets, or turns back to its own side by a cut corner.
  bool Follow(size_t which) {
    const Side& side = sides[which];
    const float l = side.Long(), wide = std::min({Room(side, l * 0.3f), Room(side, l * 0.5f), Room(side, l * 0.7f)});
    if (l < cell * 1.2f || wide > 1e20f || wide < gap * 9) return false;
    Run run{which, {}};
    const float most = std::min(wide * 0.46f, cell * 1.5f), least = std::min(std::max({gap * 3.5f, wide * 0.15f, std::min(cell * 0.35f, wide * 0.3f)}), most);
    if (most < gap * 3.5f) return false;
    float off = dice.In(least, least + (most - least) * 0.7f), s = std::min(l * 0.12f, cell * 0.4f) * dice.In(0.4f, 1.4f);
    const float end = l - std::min(l * 0.12f, cell * 0.4f) * dice.In(0.4f, 1.4f);
    run.steps.push_back({s, off});
    const int jogs = std::min(static_cast<int>((end - s) / (cell * 2.2f) * dice.In(0.5f, 1.3f) + 0.5f), 4);
    for (int i = 0; i < jogs; ++i) {
      const float at = s + (end - s) * (static_cast<float>(i) + dice.In(0.35f, 0.65f)) / static_cast<float>(jogs);
      float by = std::max(cell * dice.In(0.16f, 0.38f), gap * 2.5f) * (dice() < 0.5f ? -1.0f : 1.0f);
      if (off + by > most || off + by < least) by = -by;
      if (off + by > most || off + by < least || at + std::fabs(by) > end - gap * 4) continue;
      run.steps.push_back({at, off}), run.steps.push_back({at + std::fabs(by), off + by}), off += by;
    }
    run.steps.push_back({end, off});
    const bool backs[2] = {dice() < 0.45f, dice() < 0.45f};
    if (!Lay(run, backs)) return false;
    // (a side as long as this one wears the same turned over)
    for (size_t k = 0; k < sides.size(); ++k) {
      const float other = sides[k].Long();
      if (k == which || std::fabs(other - l) > l * 0.12f || std::any_of(runs.begin(), runs.end(), [&](const Run& o) { return o.side == k; }) || dice() > 0.85f) continue;
      Run twin{k, {}};
      for (size_t i = run.steps.size(); i-- > 0;) twin.steps.push_back({(l - run.steps[i].s) * other / l, run.steps[i].off});
      const bool turned[2] = {backs[1], backs[0]};
      Lay(twin, turned);
      break;
    }
    return true;
  }
  bool Lay(const Run& run, const bool backs[2]) {
    const Side& side = sides[run.side];
    const float s = run.steps.front().s, end = run.steps.back().s;
    Shape path = Path(run);
    if (path.size() < 2) return false;
    auto finish = [&](bool last) {  // (the end there)
      const float at = last ? end : s, d = last ? run.steps.back().off : run.steps.front().off, cut = std::min(d * 0.5f, cell * 0.3f), on = last ? cut : -cut;
      const bool back = backs[last];
      Shape more;
      if (back) more = {side.Place(at + on, d - cut), side.Place(at + on, 0)};
      else {
        const FlatPoint p = last ? path.back() : path.front(), way = Unit(Less(p, last ? path[path.size() - 2] : path[1]));
        const float far = net.Shoot(p, way);
        if (far > cell * 2.5f) return false;
        more = {Add(p, way, far)};
      }
      if (last) path.insert(path.end(), more.begin(), more.end());
      else path.insert(path.begin(), more.rbegin(), more.rend());
      return true;
    };
    if (!finish(true) || !finish(false) || !Draw(path, gap * 2.6f)) return false;
    runs.push_back(run);
    return true;
  }
  // The same on a strip too narrow for that: near its middle, at most one small step, and lines square off it to an edge.
  bool Slim(size_t which) {
    const Side& side = sides[which];
    const float l = side.Long();
    float wide = 1e30f;
    for (const float t : {0.2f, 0.35f, 0.5f, 0.65f, 0.8f}) wide = std::min(wide, Room(side, l * t));
    if (wide > l * 0.7f || wide < gap * 2.4f) return false;
    const float by = wide * 0.24f * (dice() < 0.5f ? -1.0f : 1.0f), at = l * dice.In(0.3f, 0.6f);
    const bool step = wide > gap * 6.5f && l > wide * 3 && dice() < 0.7f;
    float off = wide * (step ? 0.5f - by / wide * 0.5f : dice.In(0.4f, 0.6f));
    Run run{which, {{l * 0.04f, off}}};
    if (step) run.steps.push_back({at, off}), run.steps.push_back({at + std::fabs(by), off += by});
    run.steps.push_back({l * 0.96f, off});
    Shape path = Path(run);
    if (path.size() < 2) return false;
    for (int last = 0; last < 2; ++last) {
      const FlatPoint p = last ? path.back() : path.front(), way = Unit(Less(p, last ? path[path.size() - 2] : path[1]));
      const float far = net.Shoot(p, way);
      if (far > std::max(wide * 2.5f, l * 0.2f)) return false;
      path.insert(last ? path.end() : path.begin(), Add(p, way, far));
    }
    if (!Draw(path, gap * 1.3f)) return false;
    runs.push_back(run);
    const int ties = std::min(static_cast<int>(l / (wide * 3.5f) * dice.In(0.6f, 1.4f) + 0.5f), 4);
    for (int i = 0; i < ties; ++i) {
      const float s = l * (static_cast<float>(i) + dice.In(0.25f, 0.75f)) / static_cast<float>(ties);
      FlatPoint n;
      const FlatPoint q = side.Place(s, Off(run, s), &n);
      const FlatPoint way = dice() < 0.5f ? n : FlatPoint{-n[0], -n[1]};
      const float far = net.Shoot(q, way, nullptr, gap * 0.3f);
      if (far > wide || far < gap * 1.2f) continue;
      Draw({q, Add(q, way, far)}, gap * 2);
    }
    return true;
  }
  // Straight from a side to what is opposite, where nothing else finds room.
  bool Cut() {
    const Side& side = sides[static_cast<size_t>(dice() * dice() * static_cast<float>(sides.size())) % sides.size()];
    FlatPoint n;
    const FlatPoint p = side.Place(side.Long() * dice.In(0.2f, 0.8f), 0, &n);
    const float far = net.Shoot(p, n, nullptr, gap * 0.2f);
    if (far > 1e20f || far < gap * 1.8f || far > std::max(side.Long() * 2.5f, gap * 8)) return false;
    return Draw({p, Add(p, n, far)}, gap * 2);
  }
  // Straight across the plate from a long side, often two side by side, at times with a step.
  bool Across() {
    const Side& side = sides[static_cast<size_t>(dice() * dice() * static_cast<float>(sides.size())) % sides.size()];
    const float s = side.Long() * dice.In(0.15f, 0.85f);
    FlatPoint n;
    const FlatPoint p = side.Place(s, 0, &n);
    const float far = net.Shoot(p, n, nullptr, gap * 0.2f);
    float b[4] = {1e30f, -1e30f, 1e30f, -1e30f};
    for (const FlatPoint& q : net.room) b[0] = std::min(b[0], q[0]), b[1] = std::max(b[1], q[0]), b[2] = std::min(b[2], q[1]), b[3] = std::max(b[3], q[1]);
    const float wide = AreaOf(net.room) / std::max({b[1] - b[0], b[3] - b[2], 1e-9f});  // (not lengthways)
    if (far > std::min(cell * 5, wide * 2.2f) || far < gap * 5) return false;
    const float at = far * dice.In(0.3f, 0.6f), by = std::min(cell * dice.In(0.2f, 0.4f), far * 0.22f), turn = dice() < 0.5f ? 1.0f : -1.0f;
    const bool step = far > cell && dice() < 0.5f;
    auto line = [&](float shift) {
      const FlatPoint along = {n[1], -n[0]}, a = Add(p, along, shift);
      const float back = net.Shoot(Add(a, n, far * 0.1f), {-n[0], -n[1]});
      const FlatPoint from = Add(Add(a, n, far * 0.1f), n, -back);
      if (back > far * 0.4f) return Shape{};
      if (!step) return Shape{from, Add(a, n, net.Shoot(Add(a, n, far * 0.1f), n) + far * 0.1f)};
      const FlatPoint b = Add(a, n, at - shift * turn * 0.414f), c = Add(Add(b, n, by), along, by * turn);
      const float on = net.Shoot(c, n);
      return on > cell * 5 ? Shape{} : Shape{from, b, c, Add(c, n, on)};
    };
    if (!Draw(line(0), std::max(cell * 0.4f, gap * 3))) return false;
    if (dice() < 0.5f)
      if (const Shape twin = line(std::max(gap * 3.6f, cell * 0.12f) * (dice() < 0.5f ? 1.0f : -1.0f)); twin.size() > 1 && net.Clear(twin, gap * 2) > gap * 2.2f) net.Lay(twin, Piece::Tab), keep(twin, 1, true), drawn += Length(twin) * 0.5f;
    return true;
  }
  // Short ones from such a line to its side, at a step if there is one; some in pairs.
  bool Short() {
    if (runs.empty()) return false;
    const Run& run = runs[static_cast<size_t>(dice() * static_cast<float>(runs.size())) % runs.size()];
    const Side& side = sides[run.side];
    const size_t steps = run.steps.size() - 2;
    const float s = steps && dice() < 0.6f ? run.steps[1 + static_cast<size_t>(dice() * static_cast<float>(steps)) % steps].s : dice.In(run.steps.front().s, run.steps.back().s), off = Off(run, s);
    const bool inner = dice() < 0.35f;  // (across the plate from it)
    FlatPoint n;
    const FlatPoint p = side.Place(s, off, &n);
    const FlatPoint way = inner ? n : FlatPoint{-n[0], -n[1]};
    const float far = net.Shoot(p, way, nullptr, gap * 0.2f);
    if (far > cell * 3.2f || far < gap * 3) return false;
    Shape path = {p, Add(p, way, far)};
    if (inner && far > cell && dice() < 0.65f) {  // (it steps aside on its way)
      const float from = far * dice.In(0.25f, 0.6f), by = std::min(cell * dice.In(0.2f, 0.45f), far * 0.25f);
      const float turn = dice() < 0.5f ? 1.0f : -1.0f;
      const FlatPoint b = Add(p, way, from), c = Add(Add(b, way, by), {-way[1] * turn, way[0] * turn}, by);
      const float on = net.Shoot(c, way);
      if (on > cell * 3.2f) return false;
      path = {p, b, c, Add(c, way, on)};
    }
    if (!Draw(path, std::max(cell * 0.3f, gap * 3))) return false;
    if (path.size() == 2 && dice() < 0.4f) {
      const float by = std::max(gap * 3.4f, cell * 0.11f) * (dice() < 0.5f ? 1.0f : -1.0f);
      if (s + by > run.steps.front().s && s + by < run.steps.back().s) {
        const FlatPoint q = side.Place(s + by, Off(run, s + by));
        if (const float f = net.Shoot(q, way, nullptr, gap * 0.2f); std::fabs(f - far) < cell * 0.3f) {
          const Shape twin = {q, Add(q, way, f)};
          if (net.Clear(twin, gap) > gap * 2.2f) net.Lay(twin, Piece::Tab), keep(twin, 1, true), drawn += f;
        }
      }
    }
    return true;
  }
  // An open bracket with cut corners on a side, or on a line along one, at times a step in its back.
  bool Bracket() {
    const bool onRun = !runs.empty() && dice() < 0.5f;
    const Run* run = onRun ? &runs[static_cast<size_t>(dice() * static_cast<float>(runs.size())) % runs.size()] : nullptr;
    const size_t which = run ? run->side : static_cast<size_t>(dice() * dice() * static_cast<float>(sides.size())) % sides.size();
    const Side& side = sides[which];
    const float from = run ? run->steps.front().s : 0, to = run ? run->steps.back().s : side.Long();
    const bool flat = dice() < (run ? 0.6f : 0.25f);  // (long and low: a second line beside the first)
    const float w = flat ? std::min(cell * dice.In(1.5f, 4.0f), (to - from) * 0.7f) : cell * dice.In(0.7f, 1.7f);
    if (to - from < w * 1.15f || w < gap * 12) return false;
    const float a = dice.In(from, to - w), c = a + w, oa = run ? Off(*run, a) : 0, oc = run ? Off(*run, c) : 0, ob = run ? std::max({oa, oc, Off(*run, (a + c) * 0.5f)}) : 0;
    const float far = std::min(Room(side, a), Room(side, c)), high = ob + std::min(flat ? std::max(cell * dice.In(0.12f, 0.25f), gap * 4) : cell * dice.In(0.35f, 0.8f), (run ? far - ob : far) * 0.6f);
    if (run && (std::fabs(oa - oc) > gap * 0.1f || std::fabs(ob - oa) > gap * 0.1f)) return false;  // (over a step: no)
    if (high - ob < gap * 4) return false;
    const float cut = std::min((high - ob) * dice.In(0.3f, 0.6f), w * 0.25f);
    Run back{which, {{a + cut, high}, {c - cut, high}}};
    if (dice() < 0.35f && w > cell) {
      const float by = cut * 0.8f, at = dice.In(a + cut + by, c - cut - by * 2);
      back.steps = {{a + cut, high}, {at, high}, {at + by, high - by}, {c - cut, high - by}};
    }
    Shape path = Path(back);
    path.insert(path.begin(), side.Place(a, high - cut)), path.insert(path.begin(), side.Place(a, oa));
    const float last = back.steps.back().off;
    path.push_back(side.Place(c, last - cut)), path.push_back(side.Place(c, oc));
    if (last - cut < oc + gap) return false;
    return Draw(path, flat ? gap * 3 : std::max(cell * 0.26f, gap * 3));
  }
  // A long curve from one side to another.
  bool Sweep() {
    if (sides.size() < 2) return false;
    const size_t i = static_cast<size_t>(dice() * static_cast<float>(std::min<size_t>(sides.size(), 3))), k = static_cast<size_t>(dice() * static_cast<float>(sides.size()));
    if (i == k || i >= sides.size() || k >= sides.size()) return false;
    auto curve = [&](float s, float t) {
      FlatPoint n, m;
      const FlatPoint p = sides[i].Place(sides[i].Long() * s, 0, &n), q = sides[k].Place(sides[k].Long() * t, 0, &m);
      const float by = Far(p, q) * 0.42f;
      const FlatPoint a = Add(p, n, by), c = Add(q, m, by);
      Shape out;
      for (int j = 0; j <= 14; ++j) {
        const float x = static_cast<float>(j) / 14, y = 1 - x;
        out.push_back(Add(Add(Add({p[0] * y * y * y, p[1] * y * y * y}, a, 3 * y * y * x), c, 3 * y * x * x), q, x * x * x));
      }
      return out;
    };
    const float s = dice.In(0.2f, 0.8f), t = dice.In(0.2f, 0.8f);
    FlatPoint n, m;
    sides[i].Place(sides[i].Long() * s, 0, &n), sides[k].Place(sides[k].Long() * t, 0, &m);
    if (Along(n, m) < -0.85f) return false;  // (between two that face each other it would be an S)
    const Shape path = curve(s, t);
    if (Length(path) < cell * 2.5f || !Draw(path, std::max(cell * 0.4f, gap * 4))) return false;
    if (dice() < 0.45f) {  // (a second one beside it)
      const float off = std::max(gap * 4, cell * 0.16f);
      for (const float way : {1.0f, -1.0f}) {
        const Shape twin = curve(s + way * off / sides[i].Long(), t - way * off / sides[k].Long());
        if (net.Clear(twin, off * 1.5f) > gap * 2.5f) {
          net.Lay(twin, Piece::Tab), keep(twin, 1, true), drawn += Length(twin);
          break;
        }
      }
    }
    return true;
  }
  // A long line down a plate whose sides have too many corners to follow, bent as the plate is (x: its long way); often a second one beside it.
  bool Stream() {
    float x0 = 1e30f, x1 = -1e30f;
    for (const FlatPoint& q : net.room) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]);
    const float l = x1 - x0, wide = AreaOf(net.room) / std::max(l, 1e-9f);
    if (wide < gap * 7 || l < wide * 2 || l < cell * 2) return false;
    constexpr int kCuts = 33;
    float low[kCuts], high[kCuts];
    for (int i = 0; i < kCuts; ++i) {  // (the plate's widest part at each place along it)
      const float x = x0 + l * (static_cast<float>(i) + 0.5f) / kCuts;
      std::vector<float> at;
      for (size_t k = 0; k < net.room.size(); ++k) {
        const FlatPoint a = net.room[k], b = net.room[(k + 1) % net.room.size()];
        if ((a[0] > x) != (b[0] > x)) at.push_back(a[1] + (b[1] - a[1]) * (x - a[0]) / (b[0] - a[0]));
      }
      std::sort(at.begin(), at.end());
      low[i] = 0, high[i] = -1;
      for (size_t k = 0; k + 1 < at.size(); k += 2)
        if (at[k + 1] - at[k] > high[i] - low[i]) low[i] = at[k], high[i] = at[k + 1];
    }
    const float first = dice.In(0.28f, 0.72f), last = std::clamp(first + dice.In(-0.25f, 0.25f), 0.22f, 0.78f);
    int begin = kCuts, end = -1;  // (where it is wide enough for a line)
    for (int i = 0; i < kCuts; ++i)
      if (high[i] - low[i] > gap * 6) begin = std::min(begin, i), end = i;
    if (end - begin < kCuts / 2) return false;
    auto line = [&](float beside) {
      Shape out;
      for (int i = begin; i <= end; ++i) {
        float y = 0, n = 0;
        for (int k = std::max(begin, i - 4); k <= std::min(end, i + 4); ++k) {  // (round over what the edge does in between)
          const float f = first + (last - first) * static_cast<float>(i) / (kCuts - 1), w = 5.0f - static_cast<float>(std::abs(k - i));
          y += (low[k] + (high[k] - low[k]) * f) * w, n += w;
        }
        y = y / n + beside;
        if (beside != 0 && (y < low[i] + gap * 3 || y > high[i] - gap * 3)) {  // (the second one: only where there is room, in one piece)
          if (out.size() > 8) break;
          out.clear();
          continue;
        }
        out.push_back({x0 + l * (static_cast<float>(i) + 0.5f) / kCuts, y});
      }
      for (int side = 0; side < 2 && out.size() > 5; ++side) {  // (the ends, straight on to what they meet)
        out.erase(side ? out.end() - 2 : out.begin(), side ? out.end() : out.begin() + 2);
        const FlatPoint p = side ? out.back() : out.front(), way = Unit(Less(p, side ? out[out.size() - 3] : out[2]));
        const float far = net.Shoot(p, way);
        if (far > std::max(cell, gap * 10)) return Shape{};
        out.insert(side ? out.end() : out.begin(), Add(p, way, far));
      }
      return out;
    };
    const Shape path = line(0);
    if (path.size() < 6) return false;
    const Shape middle(path.begin() + 1, path.end() - 1);
    if (net.Clear(middle, gap * 2) < gap * 2) return false;  // (its ends may run into a pointed tip)
    net.Lay(path, Piece::Tab), keep(path, 1, true), drawn += Length(path);
    if (dice() < 0.6f)
      for (const float way : {1.0f, -1.0f})
        if (const Shape twin = line(way * std::max(gap * 4, wide * 0.18f)); twin.size() > 8 && net.Clear(Shape(twin.begin() + 1, twin.end() - 1), gap * 2) > gap * 2.5f) {
          net.Lay(twin, Piece::Tab), keep(twin, 1, true), drawn += Length(twin);
          break;
        }
    return true;
  }
  // Two or three thick marks across, or dots in a row, between a line and its side.
  bool Marks() {
    const Run* run = runs.empty() ? nullptr : &runs[static_cast<size_t>(dice() * static_cast<float>(runs.size())) % runs.size()];
    const Side& side = sides[run ? run->side : 0];
    const bool dots = dice() < 0.3f;
    const int count = dots ? 3 + static_cast<int>(dice() * 2) : 2 + static_cast<int>(dice() * 2);
    const float pitch = gap * (dots ? 5.5f : 3.6f), wide = pitch * static_cast<float>(count - 1), s = dice.In(side.Long() * 0.1f, side.Long() * 0.9f - wide), half = dots ? gap * 0.9f : std::clamp(cell * 0.09f, gap * 2.0f, gap * 4.5f);
    const float off = run && s > run->steps.front().s && s < run->steps.back().s ? Off(*run, s) : cell * 0.6f, at = off * 0.5f + (dice() < 0.3f ? off * 0.5f + half + gap * 4 : 0);
    std::vector<Shape> bars;
    for (int i = 0; i < count; ++i) {
      const float x = s + pitch * static_cast<float>(i);
      bars.push_back({side.Place(x, at - half), side.Place(x, at + half)});
      if (net.Clear(bars.back(), 0) < gap * 2.6f) return false;
    }
    group();
    for (const Shape& b : bars) net.Lay(b, Piece::Slots), keep(b, dots ? 1.8f : 1.6f, false);
    return true;
  }
  void Circuit() {
    const float step = std::max(cell * 0.3f, gap * 4);
    const int tries = std::clamp(static_cast<int>(AreaOf(net.room) / (step * step) * 5), 20, 3000);
    static const FlatPoint ways[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    for (int i = 0; i < tries; ++i) {
      const Piece on = net.all[static_cast<size_t>(dice() * static_cast<float>(net.all.size())) % net.all.size()];
      if (on.kind == Piece::Slots || Far(on.a, on.b) < step * 0.5f) continue;
      const FlatPoint p = Add(on.a, Less(on.b, on.a), dice.In(0.1f, 0.9f)), along = Unit(Less(on.b, on.a));
      size_t way = static_cast<size_t>(dice() * 4) % 4;
      if (std::fabs(Turned(along, ways[way])) < 0.5f) way = (way + 1) % 4;
      if (!net.Inside(Add(p, ways[way], gap * 0.5f))) way = (way + 2) % 4;
      Shape path = {p};
      for (int k = 0; k < 6; ++k) {
        const float want = step * dice.In(1.0f, 3.5f), far = net.Shoot(path.back(), ways[way], nullptr, gap * 0.1f);
        if (far < want * 1.35f || k == 5) {
          if (far < step * 5) path.push_back(Add(path.back(), ways[way], far));
          else path.clear();
          break;
        }
        path.push_back(Add(path.back(), ways[way], want));
        const size_t turn = (way + (dice() < 0.5f ? 1 : 3)) % 4;
        if (dice() < 0.4f) {  // (a step aside at 45 degrees, then on the same way; or a square turn)
          const float by = step * 0.5f;
          path.push_back(Add(Add(path.back(), ways[way], by), ways[turn], by));
          if (dice() < 0.4f) way = turn;
        } else way = turn;
      }
      if (path.size() > 1) Draw(path, step * 0.75f);
    }
  }
  void All() {
    if (rule.pattern == "circuit") return Circuit();
    FindSides();
    if (sides.empty()) return;
    const std::string& p = rule.pattern;
    const bool full = p == "full";
    const float area = AreaOf(net.room), want = area / cell * kFull;
    const bool flows = full || p == "flow";
    bool streamed = false;
    auto stream = [&] {
      for (int t = 0; t < 8 && !streamed; ++t) streamed = Stream();
    };
    if (flows) {
      float x0 = 1e30f, x1 = -1e30f;
      for (const FlatPoint& q : net.room) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]);
      if (sides.front().Long() < (x1 - x0) * 0.62f) stream();
    }
    if (flows && !streamed) {
      auto follow = [&](size_t i) {
        for (int t = 0; t < 6; ++t)
          if (Follow(i)) return true;
        return false;
      };
      size_t made = follow(0);  // (the longest; where it is too bent to follow, a line down the plate)
      if (!made) stream();
      for (size_t i = 1; i < sides.size() && !streamed && made < (full ? 2u : 4u) && drawn < want * (full ? 0.75f : 1.4f); ++i) made += follow(i);
      if (runs.empty() && !inner.empty()) {  // (no side long enough: a pair down the plate's middle, one to each half)
        sides.push_back(inner.front());
        if (!follow(sides.size() - 1)) sides.pop_back();
      }
    }
    if (flows && runs.empty()) stream();
    if (flows && !(drawn > 0))
      for (size_t i = 0; i < sides.size() && i < 4 && drawn < want * 0.7f; ++i)
        for (int t = 0; t < 4 && !Slim(i); ++t) {}
    if (full && !(drawn > 0)) {
      const int cuts = 1 + (dice() < 0.5f) + (area > gap * gap * 250);
      for (int t = 0, made = 0; t < 40 && made < cuts; ++t) made += Cut();
    }
    if (full && area > cell * cell * 9 && dice() < 0.3f) Sweep();
    int across = 1 + static_cast<int>(area / (cell * cell * 5));  // (few: many side by side are a ladder)
    for (int i = 0; i < 60 && drawn < want && p != "flow"; ++i) {
      if (p == "sweeps") Sweep();
      else if (p == "brackets") Bracket();
      else if (const float k = dice(); k < 0.34f) Short();
      else if (k < 0.56f) across -= across > 0 && Across();
      else if (k < 0.93f || area < cell * cell * 9) Bracket();
      else Sweep();
    }
    if (!full) return;
    for (int i = 0; i < rule.slots; ++i)
      if (area > cell * cell * 2 && dice() < 0.6f)
        for (int t = 0; t < 12 && !Marks(); ++t) {}
  }
};

// The Seraphim's: bands in the army's colour, lengthways. Rings one inside the other round a filled middle, pointed ovals the same way, and from
// them lines that run on along the plate, step aside, fork, and end on another, on the edge or in a small ring of their own; a long line beside
// the plate's sides; short ties square between two. No border. `rings`, `ovals`, `veins` (the lines alone).
struct SeraWork : AeonWork {
  static constexpr float kLess = 1.6f;  // (so much line for AeonWork::kFull of it)
  static constexpr int kCuts = 33;
  std::vector<Shape> veins;  // what a fork may start on
  std::vector<Shape> closed;  // rings and ovals (a half's: one arc)
  int nodes = 0;             // the small rings left to give
  float x0 = 0, l = 0, wide = 0, low[kCuts] = {}, high[kCuts] = {};
  bool half = false;

  // A closed shape of two arcs round a place, or where the plate is a half the one arc of it that lies on it.
  Shape Lens(FlatPoint c, FlatPoint t, float a, float h, bool round) const {
    const FlatPoint n = {-t[1], t[0]};
    Shape out;
    const int count = round ? 28 : 20;
    for (int side = 0; side < (half ? 1 : 2); ++side)
      for (int i = side; i <= count; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(count), x = round ? std::cos(u * 3.14159265f) : 1 - 2 * u, y = round ? std::sin(u * 3.14159265f) : 1 - x * x;
        out.push_back(Add(Add(c, t, side ? -x * a : x * a), n, side ? -y * h : y * h));
      }
    return out;
  }
  bool Set(const Shape& s, float room) {
    const Shape inner(s.begin() + 1, s.end() - 1);
    if (net.Clear(half ? inner : s, half ? room : 0) < room) return false;
    net.Lay(s, Piece::Tab), keep(s, 1, true), drawn += Length(s) * 0.6f, closed.push_back(s);
    return true;
  }
  void Disc(FlatPoint c, FlatPoint t, float r) { group(), keep({Add(c, t, -gap * 0.2f), Add(c, t, gap * 0.2f)}, r * 2 / gap, false); }
  // The plate's width at places along it (its widest part there).
  void Measure() {
    float x1 = -1e30f;
    x0 = 1e30f;
    for (const FlatPoint& q : net.room) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]);
    l = x1 - x0, wide = AreaOf(net.room) / std::max(l, 1e-9f);
    for (int i = 0; i < kCuts; ++i) {
      const float x = x0 + l * (static_cast<float>(i) + 0.5f) / kCuts;
      std::vector<float> at;
      for (size_t k = 0; k < net.room.size(); ++k) {
        const FlatPoint a = net.room[k], b = net.room[(k + 1) % net.room.size()];
        if ((a[0] > x) != (b[0] > x)) at.push_back(a[1] + (b[1] - a[1]) * (x - a[0]) / (b[0] - a[0]));
      }
      std::sort(at.begin(), at.end());
      low[i] = 0, high[i] = -1;
      for (size_t k = 0; k + 1 < at.size(); k += 2)
        if (at[k + 1] - at[k] > high[i] - low[i]) low[i] = at[k], high[i] = at[k + 1];
    }
  }
  // A line that way from a place to what it meets, at times stepping aside, at times ending in a small ring.
  bool Vein(FlatPoint p, FlatPoint way, float most) {
    const float far = net.Shoot(p, way, nullptr, gap * 0.2f);
    if (far > 1e20f || far < gap * 5) return false;
    Shape path = {p};
    float gone = 0;
    if (far > cell * 0.7f && dice() < 0.6f) {
      const float at = far * dice.In(0.2f, 0.5f), by = std::clamp(cell * dice.In(0.12f, 0.3f), gap * 2.5f, far * 0.3f), turn = dice() < 0.5f ? 1.0f : -1.0f;
      const FlatPoint side = {-way[1] * turn, way[0] * turn};
      path.push_back(Add(p, way, at)), path.push_back(Add(Add(path.back(), way, by), side, by)), gone = at + by;
      if (!net.Inside(path.back())) path.resize(1), gone = 0;
    }
    const float on = net.Shoot(path.back(), way, nullptr, gap * 0.2f), r = gap * dice.In(2.2f, 3.2f);
    if (on > 1e20f) return false;
    const bool node = nodes > 0 && on > r * 2 + gap * 8 && (on > most || dice() < 0.4f);
    if (!node) {
      if (gone + on > most * 2.5f) return false;
      path.push_back(Add(path.back(), way, on));
      if (!Draw(path, gap * 2.4f)) return false;
      return veins.push_back(path), true;
    }
    const float stop = std::min(on - r - gap * 4, std::max(most, gap * 6)) * dice.In(0.55f, 1.0f);
    if (stop < gap * 5) return false;
    const FlatPoint c = Add(path.back(), way, stop);
    path.push_back(Add(c, way, -r));
    if (net.Clear(path, gap * 4) < gap * 2.4f) return false;
    const bool was = half;
    half = false;
    const bool set = Set(Lens(c, way, r, r, true), gap * 1.8f);
    half = was;
    if (!set) return false;
    net.Lay(path, Piece::Tab), keep(path, 1, true), drawn += Length(path), veins.push_back(path), --nodes;
    return true;
  }
  // Rings (or pointed ovals) one in the other, a filled middle, lines from them along the plate. `s`: how far along it.
  bool Rings(float s, bool round) {
    FlatPoint c, t = {1, 0};
    float room = 0;
    if (half) {
      const Side& m = inner.front();
      FlatPoint n;
      c = m.Place(m.Long() * s, 0, &n), t = {n[1], -n[0]}, room = std::min(net.Shoot(Add(c, n, gap * 0.1f), n), std::min(s, 1 - s) * m.Long());
    } else {
      const int i = std::clamp(static_cast<int>(s * kCuts), 1, kCuts - 2);
      if (high[i] - low[i] < gap * 8) return false;
      c = {x0 + l * (static_cast<float>(i) + 0.5f) / kCuts, (low[i] + high[i]) * 0.5f};
      const FlatPoint before = {x0 + l * (static_cast<float>(i) - 0.5f) / kCuts, (low[i - 1] + high[i - 1]) * 0.5f}, after = {x0 + l * (static_cast<float>(i) + 1.5f) / kCuts, (low[i + 1] + high[i + 1]) * 0.5f};
      if (low[i - 1] < high[i - 1] && low[i + 1] < high[i + 1]) t = Unit(Less(after, before));
      if (std::fabs(t[1]) > 0.8f) t = {1, 0};
      room = (high[i] - low[i]) * 0.5f;
    }
    float h = std::min(room * dice.In(0.45f, 0.72f), cell * (round ? 0.75f : 0.6f)), a = round ? h : std::max(h * dice.In(2.2f, 3.4f), gap * 12);
    if (h < gap * 3.2f) return false;
    bool there = false;
    for (int k = 0; k < 4 && !there; ++k, h *= 0.82f, a *= 0.82f)
      if (h > gap * 3 && (there = Set(Lens(c, t, a, h, round), gap * 2))) break;
    if (!there) return false;
    float in = h;
    for (int k = 0; k < 2 && in > gap * 7; ++k) {  // (those within it)
      const float next = in - std::max(gap * 2.8f, in * dice.In(0.22f, 0.4f));
      if (next < gap * 2.5f) break;
      const float share = next / h;
      Set(Lens(c, t, a * share * (round ? 1.0f : 0.92f), next, round), gap * 1.2f), in = next;
      if (dice() < 0.4f) break;
    }
    if (in > gap * 3.2f && dice() < 0.75f) Disc(c, t, std::min(in * 0.45f, in - gap * 2));
    const FlatPoint n = {-t[1], t[0]};
    if (half) {
      for (const float turn : {0.35f, 0.65f, 0.5f})
        if (dice() < 0.6f) {
          const float w = turn * 3.14159265f, x = std::cos(w), y = std::sin(w);
          const FlatPoint way = {t[0] * x + n[0] * y, t[1] * x + n[1] * y};
          if (round) Vein(Add(c, way, h), way, cell * 1.5f);
        }
      return true;
    }
    for (const float to : {1.0f, -1.0f})
      if (dice() < 0.9f) Vein(Add(c, t, a * to), {t[0] * to, t[1] * to}, cell * 2.5f);
    if (round)
      for (const float to : {1.0f, -1.0f})
        if (dice() < 0.35f) Vein(Add(c, n, h * to), {n[0] * to, n[1] * to}, cell);
    return true;
  }
  // A line lengthways through a place of a wide plate, from what it meets on the one side to what it meets on the other, stepping aside on its way.
  bool Lane() {
    FlatPoint p = {};
    float most = 0;
    for (int t = 0; t < 10; ++t) {  // (of some places the one farthest from all lines, for how wide the plate is there)
      const int i = std::min(static_cast<int>(dice() * kCuts), kCuts - 1);
      const FlatPoint q = {x0 + l * (static_cast<float>(i) + 0.5f) / kCuts, low[i] + (high[i] - low[i]) * dice()};
      float far = high[i] - low[i] < gap * 6 ? 0 : 1e30f;
      for (const Piece& s : net.all) far = std::min(far, ToPiece(q, s));
      if (far < gap * 3) continue;
      if (far /= std::pow(high[i] - low[i], 0.8f); far > most) most = far, p = q;
    }
    if (!(most > 0)) return false;
    const float room = std::max(cell * 0.35f, gap * 3), r = gap * dice.In(2.2f, 3.0f);
    // how far it goes from a place that way; `ring`: it stops there in a small ring (by chance, or where it would run along a side that closes in on it)
    auto end = [&](FlatPoint q, FlatPoint way, bool* ring) {
      float steep = 1, far = net.Shoot(q, way, &steep);
      if (far > 1e20f) return 0.0f;
      *ring = rule.slots > 0 && (steep < 0.6f || (nodes > 0 && far > cell && dice() < 0.4f));
      if (!*ring) return far;
      far -= r * 2 + gap * 3;
      if (steep >= 0.6f) far *= dice.In(0.45f, 0.85f);
      for (; far > cell * 0.3f; far -= gap * 2) {
        const FlatPoint c = Add(q, way, far + r);
        float near = net.Inside(c) ? 1e30f : 0;
        for (const Piece& t : net.all) near = std::min(near, ToPiece(c, t));
        if (near > std::max(r + gap * 2.4f, room * 0.85f)) break;
      }
      return far;
    };
    bool first = false, last = false;
    const float back = end(p, {-1, 0}, &first), by = std::clamp(cell * dice.In(0.2f, 0.5f), gap * 3, gap * 12), turn = dice() < 0.5f ? 1.0f : -1.0f;
    const FlatPoint q = {p[0] + by, p[1] + by * turn};
    if (!net.Inside(q)) return false;
    const float on = end(q, {1, 0}, &last);
    if (back < cell * 0.3f || on < cell * 0.3f || back + on < cell * 1.2f) return false;
    const Shape path = {{p[0] - back, p[1]}, p, q, {q[0] + on, q[1]}};
    if (net.Clear(path, room * 1.5f) < room * 0.8f) return false;
    std::vector<Shape> rings;
    const bool was = half;
    half = false;
    if (first) rings.push_back(Lens({path.front()[0] - r, path.front()[1]}, {1, 0}, r, r, true));
    if (last) rings.push_back(Lens({path.back()[0] + r, path.back()[1]}, {1, 0}, r, r, true));
    const bool free = std::all_of(rings.begin(), rings.end(), [&](const Shape& t) { return net.Clear(t, 0) > gap * 2.2f; });
    if (free)
      for (const Shape& t : rings) Set(t, 0), --nodes;
    half = was;
    if (!free) return false;
    net.Lay(path, Piece::Tab), keep(path, 1, true), drawn += Length(path), veins.push_back(path);
    return true;
  }
  // A line square off the one beside a side, to what it meets there (never two close together).
  bool Tie() {
    if (runs.empty()) return false;
    const Run& run = runs[static_cast<size_t>(dice() * static_cast<float>(runs.size())) % runs.size()];
    const float s = dice.In(run.steps.front().s, run.steps.back().s), to = dice() < 0.5f ? 1.0f : -1.0f;
    FlatPoint n;
    const FlatPoint p = sides[run.side].Place(s, Off(run, s), &n), way = {n[0] * to, n[1] * to};
    const float far = net.Shoot(p, way, nullptr, gap * 0.2f);
    return far < cell * 4 && far > gap * 3 && Draw({p, Add(p, way, far)}, std::max(cell * 0.6f, gap * 6));
  }
  // One line down a narrow plate's middle with a dot at each end.
  bool Middle() {
    int from = 0, to = 0;
    for (int i = 0, begin = 0; i <= kCuts; ++i)
      if (i == kCuts || high[i] - low[i] < gap * 2.2f) {
        if (i - begin > to - from) from = begin, to = i;
        begin = i + 1;
      }
    const int off = std::max(static_cast<int>(static_cast<float>(to - from) * dice.In(0.06f, 0.16f)), 1);
    from += off, to -= off;
    Shape path;
    for (int i = from; i < to; ++i) path.push_back({x0 + l * (static_cast<float>(i) + 0.5f) / kCuts, (low[i] + high[i]) * 0.5f});
    for (int round = 0; round < 8; ++round) {
      const Shape was = path;
      for (size_t i = 1; i + 1 < was.size(); ++i) path[i][1] = (was[i - 1][1] + was[i][1] + was[i + 1][1]) / 3;
    }
    path = Straight(path, gap * 0.15f);
    if (path.size() < 2 || Length(path) < gap * 7 || net.Clear(path, 0) < gap * 0.9f) return false;
    const float r = gap * 1.1f;
    const FlatPoint in = Unit(Less(path[1], path[0])), out = Unit(Less(path.back(), path[path.size() - 2]));
    net.Lay(path, Piece::Tab), group(), keep({Add(path.front(), in, -gap * 0.2f), Add(path.front(), in, gap * 0.2f)}, r * 2 / gap, false), keep({Add(path.back(), out, -gap * 0.2f), Add(path.back(), out, gap * 0.2f)}, r * 2 / gap, false);
    drawn += Length(path), keep(std::move(path), 1, false);
    return true;
  }
  // The longest piece of a path with room beside it; where that is not its end it turns aside into what came too near.
  Shape Roomy(const Shape& path) const {
    const float long_ = Length(path), step = gap * 1.2f, ends = gap * 5;
    const int count = std::clamp(static_cast<int>(long_ / step), 4, 600);
    std::vector<uint8_t> first(net.all.size()), last(net.all.size());
    for (size_t i = 0; i < net.all.size(); ++i) first[i] = ToPiece(path.front(), net.all[i]) < gap * 0.1f + net.round, last[i] = ToPiece(path.back(), net.all[i]) < gap * 0.1f + net.round;
    auto place = [&](float s, size_t* at = nullptr) {
      size_t i = 1;
      while (i + 1 < path.size() && s > Far(path[i - 1], path[i])) s -= Far(path[i - 1], path[i]), ++i;
      if (at) *at = i;
      return Add(path[i - 1], Unit(Less(path[i], path[i - 1])), s);
    };
    int from = 0, to = -1;
    for (int i = 0, begin = 0; i <= count + 1; ++i) {
      bool good = i <= count;
      if (good) {
        const float s = long_ * static_cast<float>(i) / static_cast<float>(count);
        const FlatPoint q = place(s);
        good = (i == 0 || i == count || net.Inside(q));
        for (size_t k = 0; k < net.all.size() && good; ++k)
          if (!(first[k] && s < ends) && !(last[k] && s > long_ - ends)) good = ToPiece(q, net.all[k]) > gap * 3.2f;
      }
      if (good) continue;
      if (i - 1 - begin > to - from) from = begin, to = i - 1;
      begin = i + 1;
    }
    if (to - from < 4) return {};
    if (from == 0 && to == count) return path;
    size_t a = 1, b = 1;
    const FlatPoint start = place(long_ * static_cast<float>(from) / static_cast<float>(count), &a), stop = place(long_ * static_cast<float>(to) / static_cast<float>(count), &b);
    Shape out = {start};
    for (size_t i = a; i < b; ++i) out.push_back(path[i]);
    out.push_back(stop);
    for (int end = 0; end < 2; ++end) {
      if (end ? to == count : from == 0) continue;
      const FlatPoint p = end ? out.back() : out.front(), way = Unit(Less(p, end ? out[out.size() - 2] : out[1])), n = {-way[1], way[0]};
      const float left = net.Shoot(p, n), right = net.Shoot(p, {-n[0], -n[1]}), side = left < right ? 1.0f : -1.0f;
      const FlatPoint slant = Unit({way[0] + n[0] * side, way[1] + n[1] * side});
      const float far = net.Shoot(p, slant);
      if (far > gap * 12) return {};
      const FlatPoint foot = Add(p, slant, far);
      if (std::any_of(net.all.begin(), net.all.end(), [&](const Piece& t) { return t.kind == Piece::Open && ToPiece(foot, t) < gap * 0.1f; })) return {};
      out.insert(end ? out.end() : out.begin(), Add(p, slant, far));
    }
    return out;
  }
  // A long line over a large plate, so far up its width (it draws in with the plate), stepping aside on its way, rings strung on it; what lies there already it ends on and goes on behind.
  int large = 1;  // (so many of their rings are large)
  bool Strand(float share, float between) {
    int from = 0, to = -1;
    for (int i = 0, begin = 0; i <= kCuts; ++i)
      if (i == kCuts || high[i] - low[i] < gap * 8) {
        if (i - begin > to - from + 1) from = begin, to = i - 1;
        begin = i + 1;
      }
    if (to - from < kCuts / 3) return false;
    const float aside = std::min(between * dice.In(0.25f, 0.45f), 0.2f) * (dice() < 0.5f ? -1.0f : 1.0f);
    const int at = dice() < 0.75f ? from + static_cast<int>(static_cast<float>(to - from) * dice.In(0.25f, 0.75f)) : kCuts;
    auto height = [&](int i, float f) {
      float y = 0, n = 0;
      for (int k = std::max(from, i - 4); k <= std::min(to, i + 4); ++k) {
        const float w = 5.0f - static_cast<float>(std::abs(k - i));
        y += (low[k] + (high[k] - low[k]) * f) * w, n += w;
      }
      return y / n;
    };
    auto x = [&](int i) { return x0 + l * (static_cast<float>(i) + 0.5f) / kCuts; };
    Shape before, after;
    for (int i = from; i <= std::min(at, to); ++i) before.push_back({x(i), height(i, share)});
    if (at < to) {
      const FlatPoint b = {x(at), height(at, share + aside)};
      const float by = std::fabs(b[1] - before.back()[1]);
      for (int i = at + 1; i <= to; ++i)
        if (x(i) > b[0] + by + gap * 2) after.push_back({x(i), height(i, share + aside)});
      if (after.size() < 3) return false;
      const FlatPoint way = Unit(Less(after[1], after[0]));
      after.insert(after.begin(), Add(after[0], way, -(after[0][0] - b[0] - by)));
    }
    before = Straight(before, gap * 0.6f);
    if (!after.empty()) after = Straight(after, gap * 0.6f);
    Shape path = std::move(before);
    path.insert(path.end(), after.begin(), after.end());
    if (path.size() < 2) return false;
    for (int last = 0; last < 2; ++last) {
      const FlatPoint p = last ? path.back() : path.front(), way = Unit(Less(p, last ? path[path.size() - 2] : path[1]));
      const float far = net.Shoot(p, way);
      if (far < l * 0.25f) path.insert(last ? path.end() : path.begin(), Add(p, way, far));
    }
    auto free = [&](const Shape& part, float least) {  // (not through a ring)
      const size_t k = part.size() / 2;
      const FlatPoint middle = Add(part[k - 1], Less(part[k], part[k - 1]), 0.5f);
      return std::none_of(closed.begin(), closed.end(), [&](const Shape& o) { return InOutline(o, middle); }) && net.Clear(part, gap * 5) > gap * least;
    };
    bool any = false;
    for (const Shape& part : net.Parts(path, gap * 8)) {
      const Shape whole = Roomy(part);
      if (whole.size() < 2 || !free(whole, 2.4f)) continue;
      const float long_ = Length(whole);
      const size_t kept = back(static_cast<size_t>(-1)), laid = net.all.size(), rings = closed.size();
      const float had = drawn;
      const int strung = rule.slots > 0 ? std::min(static_cast<int>(long_ / (cell * 2.2f) * dice.In(0.3f, 1.2f) + 0.4f), 3) : 0;
      const bool was = half;
      half = false;
      for (int k = 0; k < strung; ++k) {
        float s = long_ * (static_cast<float>(k) + dice.In(0.2f, 0.8f)) / static_cast<float>(strung);
        size_t i = 1;
        while (i + 1 < whole.size() && s > Far(whole[i - 1], whole[i])) s -= Far(whole[i - 1], whole[i]), ++i;
        const FlatPoint d = Unit(Less(whole[i], whole[i - 1])), c = Add(whole[i - 1], d, s);
        const float most = cell * (large-- > 0 ? dice.In(0.6f, 0.9f) : dice.In(0.12f, 0.4f));
        for (const float t : {1.0f, 0.75f, 0.5f, 0.3f}) {
          const float h = std::max(most * t, gap * 2.4f);
          if (!Set(Lens(c, d, h, h, true), gap * 2.4f)) continue;
          float in = h;
          for (int n = 0; n < 2 && in > gap * 6; ++n) {
            const float next = in - std::max(gap * 2.8f, in * dice.In(0.25f, 0.4f));
            if (next < gap * 2.4f) break;
            Set(Lens(c, d, next, next, true), gap * 1.2f), in = next;
          }
          if (in > gap * 3.2f) Disc(c, d, std::min(in * 0.45f, in - gap * 2));
          break;
        }
      }
      half = was;
      const std::vector<Shape> pieces = net.Parts(whole, gap * 4);
      const size_t before = veins.size();
      for (const Shape& piece : pieces)
        if (free(piece, 2.0f) && Draw(piece, gap * 2.4f)) veins.push_back(piece);
      if (veins.size() - before < (closed.size() > rings ? 2u : 1u)) {  // (its rings would stand alone: the line without them)
        back(kept), net.all.resize(laid), closed.resize(rings), veins.resize(before), drawn = had;
        if (!Draw(whole, gap * 2.6f)) continue;
        veins.push_back(whole);
      }
      any = true;
    }
    return any;
  }
  // Off a line at a slant, then on beside it.
  bool Fork() {
    if (veins.empty()) return false;
    const Shape& v = veins[static_cast<size_t>(dice() * static_cast<float>(veins.size())) % veins.size()];
    const size_t i = static_cast<size_t>(dice() * static_cast<float>(v.size() - 1)) % (v.size() - 1);
    const FlatPoint d = Less(v[i + 1], v[i]);
    if (std::hypot(d[0], d[1]) < gap * 8) return false;
    const float to = dice() < 0.5f ? 1.0f : -1.0f, turn = (dice() < 0.5f ? 1.0f : -1.0f) * dice.In(0.6f, 0.85f), by = std::max(cell * dice.In(0.2f, 0.45f), gap * 5);
    const FlatPoint way = Unit({d[0] * to, d[1] * to}), slant = {way[0] * std::cos(turn) - way[1] * std::sin(turn), way[0] * std::sin(turn) + way[1] * std::cos(turn)};
    const FlatPoint p = Add(v[i], d, dice.In(0.15f, 0.85f)), q = Add(p, slant, by);
    if (!net.Inside(q) || net.Shoot(p, slant, nullptr, gap * 0.5f) < by + gap * 2) return false;
    const float on = net.Shoot(q, way);
    if (on > cell * 4 || on < gap * 4) return false;
    const float r = gap * dice.In(2.2f, 3.0f), stop = on * dice.In(0.4f, 0.8f);
    if (nodes > 0 && on > gap * 14 && dice() < 0.5f) {
      const FlatPoint c = Add(q, way, stop);
      const Shape path = {p, q, Add(c, way, -r)};
      if (net.Clear(path, gap * 4) < gap * 2.4f) return false;
      const bool was = half;
      half = false;
      const bool set = Set(Lens(c, way, r, r, true), gap * 1.8f);
      half = was;
      if (!set) return false;
      net.Lay(path, Piece::Tab), keep(path, 1, true), drawn += Length(path), veins.push_back(path), --nodes;
      return true;
    }
    const Shape path = {p, q, Add(q, way, on)};
    if (!Draw(path, gap * 2.6f)) return false;
    return veins.push_back(path), true;
  }
  void All() {
    FindSides();
    if (sides.empty()) return;
    Measure();
    net.round = gap * 2.2f;
    half = !inner.empty(), nodes = rule.slots * 2 + static_cast<int>(AreaOf(net.room) / (cell * cell * 12)) * std::min(rule.slots, 1);
    const std::string& p = rule.pattern;
    const bool full = p == "full";
    const float area = AreaOf(net.room), want = area / cell * kFull * kLess;
    const bool slim = l > (half ? wide * 2 : wide) * 2.2f;
    const bool broad = (full || p == "veins") && area > cell * cell * 4 && (half ? wide * 2 : wide) > gap * 20;
    if (broad) {  // (a large plate: long lines side by side, from its middle out)
      const int many = std::clamp(static_cast<int>(wide / (cell * 0.55f) + 0.5f), 1, 8);
      std::vector<float> at;
      for (int i = 0; i < many; ++i) at.push_back((static_cast<float>(i) + dice.In(0.3f, 0.7f)) / static_cast<float>(many));
      std::stable_sort(at.begin(), at.end(), [&](float a, float b) { return half ? a < b : std::fabs(a - 0.5f) < std::fabs(b - 0.5f); });
      for (const float f : at)
        for (int t = 0; t < 3 && !Strand(f, 1.0f / static_cast<float>(many)); ++t) {}
    }
    if (p != "veins" && !(broad && veins.size() > 2)) {
      const int most = 1 + static_cast<int>(l / (cell * 3.2f));
      int made = 0;
      for (int t = 0; t < 10 && made < (full ? std::min(most, 2) : most * 2); ++t) {
        const bool round = p == "rings" || (p != "ovals" && dice() < (slim ? 0.45f : 0.85f));
        if (full && !t && dice() < (wide < gap * 14 ? 0.5f : 0.15f)) break;  // (some with lines alone)
        made += Rings(!t && !half && l < wide * 1.7f ? 0.5f : dice.In(0.2f, 0.8f), round);  // (a round plate's in its middle)
      }
    }
    if (full || p == "veins") {
      const size_t before = runs.size();
      for (size_t i = 0, made = 0; i < sides.size() && made < 2 && drawn < want * 0.8f; ++i)
        for (int t = 0; t < 5; ++t)
          if (Follow(i)) {
            ++made;
            break;
          }
      for (size_t i = before; i < runs.size(); ++i) veins.push_back(Path(runs[i]));
      if (veins.empty())
        for (int t = 0; t < 8 && !Stream(); ++t) {}
    }
    for (int i = 0; i < 300 && drawn < want; ++i) {
      const float k = dice();
      if (p == "rings" || p == "ovals") {
        if (k < 0.5f) Fork();
      } else if (k < 0.4f) Fork();
      else if (k < 0.8f) Lane();
      else if (k < 0.92f) Tie();
      else if (area > cell * cell * 4) Rings(dice.In(0.1f, 0.9f), dice() < 0.6f);
    }
    if (!(drawn > 0) && !half) Middle();
  }
};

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
  float cell = plate.unit * ((rule.faction == "seraphim" ? 0.1f : 0.16f) * std::pow(0.2f, density));  // (how large the parts between lines are to be)
  if (plate.picked) cell = std::min(cell, (plate.whole > 0 ? plate.whole : wide) * (0.95f - 0.6f * density));
  const float breadth = wide * (plate.halved ? 2.0f : 1.0f);
  if (rule.faction == "aeon" && rule.pattern != "circuit") cell = std::min(cell, breadth * (0.95f - 0.6f * density));  // (their narrow plates have as many lines as the broad ones)
  cell = std::max(cell, gap * 5);
  const bool sera = rule.faction == "seraphim";  // (a line of theirs goes on a narrow plate too)
  const float in = sera && rule.inset <= 0 ? std::clamp(wide * 0.12f, gap * 0.9f, std::max(cell * 0.3f, gap * 2.0f)) : rule.inset > 0 ? std::max(std::min(rule.inset, wide * 0.25f), gap * 1.5f) : std::clamp(wide * 0.09f, gap * (rule.faction == "aeon" && breadth < gap * 12 ? 0.9f : 2.0f), std::max(cell * 0.3f, gap * 2.0f));
  if (rule.faction == "aeon" && rule.pattern == "full" && plate.holes.empty() && plate.there.empty() && breadth < std::max(cell * 2, plate.unit * 0.12f)) {  // (a small round cap has a ring near its edge and nothing more)
    float round = 0;
    for (size_t i = 0; i < plate.outline.size(); ++i) round += Far(plate.outline[i], plate.outline[(i + 1) % plate.outline.size()]);
    const float across = 2 * std::sqrt(AreaOf(plate.outline) / 3.14159265f), from = std::max(across * 0.11f, gap * 1.5f);
    if (AreaOf(plate.outline) * 12.566371f > 0.93f * round * round && across > gap * 7)
      if (std::vector<FlatPoint> ring = DrawnIn(plate.outline, from); ring.size() > 5) {
        for (int k = 0; k < 2 && ring.size() < 24; ++k) {
          std::vector<FlatPoint> smooth;
          for (size_t i = 0; i < ring.size(); ++i) {
            const FlatPoint a = ring[i], d = Less(ring[(i + 1) % ring.size()], a);
            smooth.push_back(Add(a, d, 0.25f)), smooth.push_back(Add(a, d, 0.75f));
          }
          ring = std::move(smooth);
        }
        ring.push_back(ring.front()), out.push_back({std::move(ring), gap});
        return out;
      }
  }
  if (!sera && plate.whole > 0 && breadth < std::max(cell * 0.75f, gap * (rule.faction == "aeon" ? 6.5f : 9.0f))) return out;
  if (wide < in * 2 + gap * (sera ? 1.8f : rule.faction == "aeon" ? 1.5f : 3.0f) || longSide < in * 2 + gap * (rule.faction == "aeon" ? 4.0f : 6.0f)) return out;
  std::vector<FlatPoint> room = DrawnIn(RoomFor(plate.outline, in), in);
  if (rule.faction == "aeon" || rule.faction == "seraphim")  // (small notches in its edge, a row of slots cut into it: without them)
    for (const float slack : {0.5f, 1.0f, 2.0f, 4.0f, 8.0f})
      if (room.size() < 3 || AreaOf(room) < AreaOf(plate.outline) * 0.4f) room = DrawnIn(RoomFor(Smoother(plate.outline, in * slack), in), in);
  if (room.size() < 3) return out;
  if (plate.halved) room = CutOff(room, plate.middle[0], plate.middle[1], plate.middle[2]);
  if (room.size() < 3 || AreaOf(room) < area * 0.25f) return out;
  auto open = [&](FlatPoint p) { return plate.halved && std::fabs(p[0] * plate.middle[0] + p[1] * plate.middle[1] - plate.middle[2]) < plate.unit * 1e-4f; };

  // the border: which sides have one, which of its sharp corners are cut (by dice of its own: the same whatever the density, and at every try)
  Dice rimDice{plate.seed * 2246822519u + static_cast<uint32_t>(rule.seed) * 374761393u};
  const size_t sides = room.size();
  const float middling = std::max(plate.picked ? std::min(plate.unit * 0.0716f, (plate.whole > 0 ? plate.whole : wide) * 0.65f) : plate.unit * 0.0716f, gap * 5);  // (a cell at density 0.5)
  const bool small = AreaOf(room) < middling * middling * 5;
  const bool aeon = rule.faction == "aeon" || rule.faction == "seraphim";
  const float loose = std::clamp(rule.open, 0.0f, 1.0f) * (rule.faction == "uef" ? 0.4f : 1.0f);  // (the UEF's panels are nearly all framed)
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
  if (const float p = rimDice(), none = aeon && rule.pattern != "border" ? loose * 2 : loose * (small ? 0.6f : 0.3f); p < none) bare.assign(sides, true);
  else if (p < none + loose * (small ? 0.8f : 1.1f))
    for (int k = rimDice() < 0.5f && sides > 3 ? 2 : 1; k > 0; --k) bare[std::min(static_cast<size_t>(rimDice() * static_cast<float>(sides)), sides - 1)] = true;
  const float cuts_ = small ? 1 - loose : 1 - loose * 0.5f;  // (so many of its corners)
  std::vector<FlatPoint> rim;
  std::vector<Piece::Kind> kinds;  // (the edge from there on)
  for (size_t i = 0; i < sides; ++i) {
    const size_t before = (i + sides - 1) % sides;
    const FlatPoint p = room[i], a = room[before], c = room[(i + 1) % sides];
    const float la = Far(a, p), lc = Far(c, p), turn = Along(Unit(Less(p, a)), Unit(Less(c, p)));
    const float by = std::min({middling * (rule.faction == "uef" ? 0.2f : 0.28f), la * 0.22f, lc * 0.22f}) * rule.corners * rimDice.In(0.75f, 1.15f), chance = rimDice();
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
  if (rule.faction == "uef") {
    UefWork work{rule, net, dice, cell, gap, [&](std::vector<FlatPoint> path, float times, bool ends) { keep(std::move(path), times, ends); }, [&] { ++group; }};
    for (int i = 0; i < rule.bands; ++i) work.broad += rimDice() < 0.4f;
    work.Part(net.room, 0, Dice{dice.state}, false);
    return tied(), out;
  }
  if (rule.faction == "seraphim") {
    SeraWork work{{rule, net, dice, cell, gap, [&](std::vector<FlatPoint> path, float times, bool ends) { keep(std::move(path), times, ends); }, [&] { ++group; }, [&](size_t n) { return laidAll.resize(std::min(n, laidAll.size())), laidAll.size(); }}};
    work.All();
    *full = work.drawn * cell / std::max(AreaOf(net.room) * AeonWork::kFull * SeraWork::kLess, 1e-12f);
    return tied(), out;
  }
  if (rule.faction == "aeon") {
    AeonWork work{rule, net, dice, cell, gap, [&](std::vector<FlatPoint> path, float times, bool ends) { keep(std::move(path), times, ends); }, [&] { ++group; }};
    work.All();
    if (rule.pattern != "circuit") *full = work.drawn * cell / std::max(AreaOf(net.room) * AeonWork::kFull, 1e-12f);
    return tied(), out;
  }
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

  // what is still wide open: a panel of six sides there, its ends at the steep angle, as large as it may be; three bars in a large one
  if (cuts && rule.pattern == "full") {
    Dice openDice{plate.seed * 3266489917u + static_cast<uint32_t>(rule.seed) * 668265263u + which * 7919u};  // (dice of its own: the other lines stay as they are)
    for (int k = 0; k < 4; ++k) {
      FlatPoint best{};
      float room = cell * 0.58f;
      for (int tries = 0; tries < 500; ++tries) {
        const FlatPoint p = {openDice.In(low[0], high[0]), openDice.In(low[1], high[1])};
        if (!net.Inside(p)) continue;
        float least = 1e30f;
        for (const Piece& s : net.all) least = std::min(least, ToPiece(p, s) * (s.kind == Piece::There ? 0.7f : 1.0f));
        if (least > room) room = least, best = p;
      }
      if (room <= cell * 0.58f) break;
      const float h = room * 0.4f, l = room * 0.8f, in_ = h / std::tan(steep);
      const std::vector<FlatPoint> six = {Add(best, {-l, 0}), Add(best, {in_ - l, -h}), Add(best, {l - in_, -h}), Add(best, {l, 0}), Add(best, {l - in_, h}), Add(best, {in_ - l, h}), Add(best, {-l, 0})};
      if (net.Clear(six, 0) < gap * 3) break;
      net.Lay(six, Piece::Tab), keep(six, 1);
      const float pitch = std::max(h * 0.45f, gap * 3.4f), bar = h - gap * 3.5f;
      if (bar < gap * 3 || openDice() < 0.4f) continue;
      ++group;
      for (int i = -1; i < 2; ++i) keep({Add(best, {pitch * static_cast<float>(i) - bar / std::tan(steep), -bar}), Add(best, {pitch * static_cast<float>(i) + bar / std::tan(steep), bar})}, 1.4f, false);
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
    if (one.empty() && (rule.faction == "seraphim" || rule.faction == "aeon")) full = -9;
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

std::vector<FlatPoint> Smoother(const std::vector<FlatPoint>& p, float slack) {
  size_t a = 0, b = 0;
  float most = -1;
  for (size_t i = 0; i < p.size(); ++i)
    if (const float d = std::hypot(p[i][0] - p[0][0], p[i][1] - p[0][1]); d > most) most = d, a = i;
  most = -1;
  for (size_t i = 0; i < p.size(); ++i)
    if (const float d = std::hypot(p[i][0] - p[a][0], p[i][1] - p[a][1]); d > most) most = d, b = i;
  if (a == b) return p;
  std::vector<FlatPoint> there, back;  // (two places far from each other stay; each way between them by itself)
  for (size_t i = a;; i = (i + 1) % p.size()) {
    there.push_back(p[i]);
    if (i == b) break;
  }
  for (size_t i = b;; i = (i + 1) % p.size()) {
    back.push_back(p[i]);
    if (i == a) break;
  }
  std::vector<FlatPoint> out = Straight(there, slack), rest = Straight(back, slack);
  out.insert(out.end(), rest.begin() + 1, rest.end() - 1);
  return out.size() < 3 ? p : out;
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
