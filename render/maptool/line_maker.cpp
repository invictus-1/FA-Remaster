// (line_maker.h) The Cybran's: a border inside the plate's edge, its corners cut; traces along the plate that step sideways at a shallow angle and
// run on, side by side; trapezoid tabs on the border; cuts at a steep angle, leaning one way on each side of the first trace; some of them in
// threes; broad bands beside them. Every line but a band ends on another one, none cross. The angles: the originals' lines measured on their
// models (opus55/renderer.md, 2026-12-10): along and across, then 25 to 35 and 60 to 65 degrees. The motifs: visuals/line_study.
#include "line_maker.h"

#include <algorithm>
#include <cmath>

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
  enum Kind { Border, Trace, Tab, Cut, There, Open } kind;  // (Open: the middle of a plate made as a half: lines end on it, nothing is drawn there)
};

float ToPiece(FlatPoint p, const Piece& s) {
  const FlatPoint d = Less(s.b, s.a);
  const float t = std::clamp(Along(Less(p, s.a), d) / std::max(Along(d, d), 1e-20f), 0.0f, 1.0f);
  return Far(p, Add(s.a, d, t));
}

struct Net {
  std::vector<Piece> all;
  std::vector<FlatPoint> room;

  bool Inside(FlatPoint p) const {
    bool in = false;
    for (size_t i = 0, j = room.size() - 1; i < room.size(); j = i++)
      if ((room[i][1] > p[1]) != (room[j][1] > p[1]) && p[0] < (room[j][0] - room[i][0]) * (p[1] - room[i][1]) / (room[j][1] - room[i][1]) + room[i][0]) in = !in;
    return in;
  }
  // The first piece met from p that way. `steep`: the sine of the angle it is met at.
  float Shoot(FlatPoint p, FlatPoint way, float* steep = nullptr, float from = 1e-5f) const {
    float best = 1e30f;
    for (const Piece& s : all) {
      const FlatPoint e = Less(s.b, s.a);
      const float den = Turned(way, e);
      if (std::fabs(den) < 1e-12f) continue;
      const FlatPoint o = Less(s.a, p);
      const float t = Turned(o, e) / den, u = Turned(o, way) / den;
      if (t > from && t < best && u >= -1e-4f && u <= 1.0001f) {
        best = t;
        if (steep) *steep = std::fabs(den) / std::max(std::hypot(e[0], e[1]), 1e-12f);
      }
    }
    return best;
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
          if (!(first[n] && at < ends) && !(last[n] && at > total - ends)) least = std::min(least, ToPiece(p, all[n]));
      }
      gone += l;
    }
    return least;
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
  }
  box(whole, u, b);
  if (b[3] - b[2] > b[1] - b[0]) u = {-u[1], u[0]}, box(whole, u, b);
  if (u[0] < -1e-4f || (std::fabs(u[0]) <= 1e-4f && u[1] < 0)) u = {-u[0], -u[1]};  // (the same way for a plate however it was wound)

  const float longSide = b[1] - b[0], area = AreaOf(whole), wide = area / std::max(longSide, 1e-9f);
  float cell = plate.unit * (0.16f * std::pow(0.2f, density));  // (how large the parts between lines are to be)
  if (plate.picked) cell = std::min(cell, wide * (0.95f - 0.6f * density));
  cell = std::max(cell, gap * 5);
  const float in = rule.inset > 0 ? std::max(std::min(rule.inset, wide * 0.25f), gap * 1.5f) : std::clamp(wide * 0.09f, gap * 2.0f, std::max(cell * 0.3f, gap * 2.0f));
  if (wide < in * 2 + gap * 3 || longSide < in * 2 + gap * 6) return out;
  std::vector<FlatPoint> room = DrawnIn(RoomFor(plate.outline, in), in);
  if (room.size() < 3) return out;
  if (plate.halved) room = CutOff(room, plate.middle[0], plate.middle[1], plate.middle[2]);
  if (room.size() < 3 || AreaOf(room) < area * 0.25f) return out;
  auto open = [&](FlatPoint p) { return plate.halved && std::fabs(p[0] * plate.middle[0] + p[1] * plate.middle[1] - plate.middle[2]) < plate.unit * 1e-4f; };

  // the border, its sharp corners cut
  std::vector<FlatPoint> rim;
  for (size_t i = 0; i < room.size(); ++i) {
    const FlatPoint p = room[i], a = room[(i + room.size() - 1) % room.size()], c = room[(i + 1) % room.size()];
    const float la = Far(a, p), lc = Far(c, p), turn = Along(Unit(Less(p, a)), Unit(Less(c, p)));
    const float by = std::min({cell * 0.28f, la * 0.22f, lc * 0.22f}) * rule.corners;
    if (open(p) || Turned(Less(p, a), Less(c, p)) <= 0 || turn > 0.45f || by < gap * 1.5f) rim.push_back(p);
    else rim.push_back(Add(p, Unit(Less(a, p)), by)), rim.push_back(Add(p, Unit(Less(c, p)), by));
  }
  std::vector<bool> middle(rim.size());  // (the edge from there on is the middle's)
  for (size_t i = 0; i < rim.size(); ++i) middle[i] = open(rim[i]) && open(rim[(i + 1) % rim.size()]);

  Net net;
  net.room = Spun(rim, u);
  for (size_t i = 0; i < rim.size(); ++i) net.all.push_back({net.room[i], net.room[(i + 1) % rim.size()], middle[i] ? Piece::Open : Piece::Border});
  for (const auto& t : plate.there) {
    const std::vector<FlatPoint> s = Spun({t[0], t[1]}, u);
    if (net.Inside(s[0]) || net.Inside(s[1]) || net.Inside(Add(s[0], Less(s[1], s[0]), 0.5f))) net.all.push_back({s[0], s[1], Piece::There});
  }
  auto keep = [&](const std::vector<FlatPoint>& path, float times) {
    MadeLine line{{}, times};
    for (const FlatPoint& p : path) line.at.push_back({p[0] * u[0] - p[1] * u[1], p[0] * u[1] + p[1] * u[0]});
    out.push_back(std::move(line));
  };
  // (where a line of one's own already runs along the edge no second one is laid beside it)
  auto doubled = [&](FlatPoint p, FlatPoint way) {
    return std::any_of(net.all.begin(), net.all.end(), [&](const Piece& s) { return s.kind == Piece::There && ToPiece(p, s) < in * 0.8f + gap * 2 && std::fabs(Turned(Unit(Less(s.b, s.a)), way)) < 0.35f; });
  };
  auto border = [&](const std::vector<FlatPoint>& loop, const std::vector<bool>& not_) {
    const size_t n = loop.size();
    std::vector<std::vector<FlatPoint>> runs;
    bool going = false;
    for (size_t i = 0; i < n; ++i) {
      const FlatPoint a = loop[i], c = loop[(i + 1) % n], way = Unit(Less(c, a));
      const int parts = plate.there.empty() ? 1 : std::clamp(static_cast<int>(Far(a, c) / (gap * 4)) + 1, 1, 100);
      for (int k = 0; k < parts; ++k) {
        auto at = [&](int j) { return Add(a, Less(c, a), static_cast<float>(j) / static_cast<float>(parts)); };
        if (not_[i] || doubled(at(k), way) || doubled(at(k + 1), way)) {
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
  if (rule.border > 0) border(net.room, middle);
  if (rule.border > 1) {  // (and a second one inside it: the lines end on that one)
    const float by = gap * 3.2f;
    std::vector<FlatPoint> inner = DrawnIn(RoomFor(plate.outline, in + by), in + by);
    if (plate.halved && inner.size() > 2) inner = CutOff(inner, plate.middle[0], plate.middle[1], plate.middle[2]);
    if (inner.size() > 2 && AreaOf(inner) > area * 0.2f) {
      std::vector<bool> none(inner.size());
      for (size_t i = 0; i < inner.size(); ++i) none[i] = open(inner[i]) && open(inner[(i + 1) % inner.size()]);
      const std::vector<FlatPoint> spun = Spun(inner, u);
      border(spun, none);
      std::erase_if(net.all, [](const Piece& s) { return s.kind == Piece::Border || s.kind == Piece::Open; });
      net.room = spun;
      for (size_t i = 0; i < spun.size(); ++i) net.all.push_back({spun[i], spun[(i + 1) % spun.size()], none[i] ? Piece::Open : Piece::Border});
    }
  }
  if (rule.pattern == "border") return out;
  const size_t rimmed = out.size();

  float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
  for (const FlatPoint& p : net.room)
    for (size_t k = 0; k < 2; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
  const float L = high[0] - low[0], W = high[1] - low[1], across = AreaOf(net.room) / std::max(L, 1e-9f);
  const float shallow = std::clamp(rule.angle, 10.0f, 80.0f) * kDegree, steep = std::clamp(rule.cut, 20.0f, 90.0f) * kDegree;
  const bool traces = rule.pattern != "cuts", cuts = rule.pattern != "traces";
  const float apart = std::max(cell * 0.28f, gap * 3);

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
        std::erase_if(parts, [&](const auto& part) { return net.Clear(part, apart * 1.6f) < apart * 0.75f; });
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
      for (size_t i = 0; i < net.all.size(); ++i) sum[i + 1] = sum[i] + (net.all[i].kind == Piece::Open ? 0.0f : Far(net.all[i].a, net.all[i].b));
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
          if (net.Clear(path, std::min(beside * 2, (ahead + back) * 0.45f)) < beside * 0.8f) break;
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
  int bands = rule.bands;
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
    net.Lay(best, Piece::Cut), keep(best, times), --bands;
  }
  float length = 0;
  for (size_t i = rimmed; i < out.size(); ++i)
    for (size_t k = 1; k < out[i].at.size(); ++k) length += Far(out[i].at[k - 1], out[i].at[k]);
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

}  // namespace maptool
