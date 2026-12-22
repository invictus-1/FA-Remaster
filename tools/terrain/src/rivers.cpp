// Step 2a: rivers. Land that is being lifted is cut by the water that collects on it: how fast grows with how much land
// drains through a place and with its slope (the "stream power" law). The law's step is solved from the sea upwards, so it
// stays steady with long steps. Written from the published idea (Braun and Willett 2013, and the lifted-mountain use of
// it in Cordonnier and others 2016), no code of others.
#include "land.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <queue>

namespace terrain {
namespace {
constexpr int kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, kDz[8] = {0, 1, 1, 1, 0, -1, -1, -1};

// Which neighbour each point drains to, and an order in which every point comes after the one it drains to. Hollows are
// filled in thought only: their water finds the lowest way out.
struct Drainage {
  std::vector<int> to, order;
  std::vector<float> length, full;  // way to `to`; the height with the hollows filled
};
void Drain(const Area& a, const std::vector<float>& h, const Grid<uint8_t>& outlet, const std::vector<float>& jx, const std::vector<float>& jz, Drainage* d) {
  const size_t n = a.size();
  for (size_t i = 0; i < n; i++) if (!std::isfinite(h[i])) throw std::runtime_error("a height is not a number: a setting is far outside what it is made for");
  d->to.assign(n, -1);
  d->length.assign(n, float(a.cell));
  d->full.assign(n, 1e30f);
  d->order.clear();
  d->order.reserve(n);
  using Item = std::pair<float, int>;
  std::vector<Item> store;
  store.reserve(n / 4);
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open(std::greater<Item>(), std::move(store));
  for (size_t i = 0; i < n; i++)
    if (outlet.v[i]) {
      int x = int(i % a.nx), z = int(i / a.nx);
      d->full[i] = h[i];
      bool edge = false;
      for (int k = 0; k < 8 && !edge; k++) {
        int u = x + kDx[k], v = z + kDz[k];
        edge = u >= 0 && v >= 0 && u < a.nx && v < a.nz && !outlet.at(u, v);
      }
      if (edge) open.push({h[i], int(i)});
      else d->order.push_back(int(i));
    }
  while (!open.empty()) {
    auto [f, i] = open.top();
    open.pop();
    d->order.push_back(i);
    int x = i % a.nx, z = i / a.nx;
    for (int k = 0; k < 8; k++) {
      int u = x + kDx[k], v = z + kDz[k];
      if (u < 0 || v < 0 || u >= a.nx || v >= a.nz) continue;
      int o = v * a.nx + u;
      if (d->full[o] < 1e29f) continue;
      d->full[o] = std::max(h[o], f + 1e-5f);
      d->to[o] = i;  // the way out, unless a steeper one is found below
      open.push({d->full[o], o});
    }
  }
  Parallel(a.nz, [&](int from, int upto) {
    for (int z = from; z < upto; z++)
      for (int x = 0; x < a.nx; x++) {
        int i = z * a.nx + x;
        if (outlet.v[i]) continue;
        auto way = [&](int o, int u, int v) {
          float dx = float((u - x) * a.cell) + jx[o] - jx[i], dz = float((v - z) * a.cell) + jz[o] - jz[i];
          return std::sqrt(dx * dx + dz * dz);
        };
        float best = 0;
        int to = -1;
        for (int k = 0; k < 8; k++) {
          int u = x + kDx[k], v = z + kDz[k];
          if (u < 0 || v < 0 || u >= a.nx || v >= a.nz) continue;
          int o = v * a.nx + u;
          float s = (d->full[i] - d->full[o]) / way(o, u, v);
          if (s > best) { best = s; to = o; }
        }
        if (to >= 0) d->to[i] = to;
        if (d->to[i] >= 0) d->length[i] = way(d->to[i], d->to[i] % a.nx, d->to[i] / a.nx);
      }
  });
}
}  // namespace

namespace {
Area Refine(const Area& like, double cell) {
  Area a = like;
  a.cell = cell;
  a.nx = int(std::lround((like.nx - 1) * like.cell / cell)) + 1;
  a.nz = int(std::lround((like.nz - 1) * like.cell / cell)) + 1;
  return a;
}
}  // namespace

void CutRivers(const Json& root, const Area& area, const Area* around, uint32_t seed, Land* land, Land* aroundLand) {
  static const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  const Json* rj = root.Find("rivers");
  const Json* sj = root.Find("shape");
  const Json& r = rj ? *rj : none;
  const Json& s = sj ? *sj : none;
  const bool on = r.Flag("on", true);
  const double m = r.Num("gather", 0.45), seaRose = r.Num("sea_rose", 9);
  const double k = r.Num("cut", 1), steepSoft = r.Num("steep_soft", 0.62), steepHard = r.Num("steep_hard", 1.5);
  const double floorFrom = r.Num("floor_from", 1500), floorWide = r.Num("floor_wide", 0.16), floorSide = r.Num("floor_side", 1.1);
  const float alpine = float(r.Num("alpine", 0));  // gentle at the foot, steeper towards the summits
  const double high = std::max(20.0, r.Num("alpine_high", 110));
  const double top = r.Num("top", 0);  // the highest summit over the sea; 0: whatever comes
  std::vector<double> cells = {4, 2, 1, 0.5}, steps = {120, 40, 20, 10};
  if (const Json* j = r.Find("cells")) cells = j->Numbers();
  if (const Json* j = r.Find("steps")) steps = j->Numbers();
  if (steps.empty()) throw std::runtime_error("settings: rivers.steps needs a number at least");
  for (double c : steps) if (!(c >= 1 && c <= 1e6)) throw std::runtime_error("settings: rivers.steps are 1 at least");
  for (double c : cells) if (!(c >= 0.125 && c <= 256)) throw std::runtime_error("settings: rivers.cells are 0.125 to 256");
  const double longStep = r.Num("step", 3), creep = r.Num("creep", 0.15);  // creep: soil that moves downhill by itself, square units a step
  const double cracked = r.Num("cracked", 0.45), cracks = r.Num("crack_width", 26);
  const double plainAt = r.Num("plain", 1.2), plainRise = r.Num("plain_rise", 0.022), plainSoft = r.Num("plain_soft", 5);
  const double bedDeep = r.Num("bed_deep", 3.2), bedWide = r.Num("bed_wide", 0.026), bedFrom = r.Num("bed_from", 9000);
  const Beds beds = land->beds;
  const Turn turn = land->turn;
  const float water = land->water;
  const float base = water - float(seaRose);

  // From coarse to fine; the coarse ones over all the land around, when that is given.
  std::vector<Area> run;
  for (double c : cells) {
    if (around && c > around->cell) run.push_back(Refine(*around, c));
    if (!around && c > area.cell) run.push_back(Refine(area, c));
  }
  if (around) {
    run.push_back(*around);
    for (double c : cells) if (c < around->cell && c > area.cell) run.push_back(Refine(area, c));
  }
  run.push_back(area);

  Field h, farShore;  // farShore: how far from the open sea, over all the land around
  Land outer;         // the land around, as it was when the finer window began
  Drainage outerWay;
  double lift = 0.06;
  bool first = true;
  Apart apart;  // (how far the two sides of a fair map had come from each other)
  for (size_t level = 0; level < run.size(); level++) {
    const Area a = run[level];
    const bool window = around && a.nx * a.cell < around->nx * around->cell * 0.999;
    Land t;
    t.water = water;
    MakeShape(s, a, seed, turn, &t);
    if (!on) {
      if (level + 1 < run.size() && !(around && level + 1 < run.size() && a.cell == around->cell)) continue;
      t.beds = beds;
      for (size_t i = 0; i < t.rock.v.size(); i++) t.rock.v[i] = t.sea.v[i] ? base : t.Keep(i, water + t.aim.v[i]);
      if (level + 1 < run.size()) { if (aroundLand) *aroundLand = std::move(t); continue; }
      *land = std::move(t);
      return;
    }
    const size_t n = a.size();
    const double dt = longStep * std::pow(a.cell / run[0].cell, 0.7);  // finer land answers faster
    if (first) {
      h = Field(a);
      for (size_t i = 0; i < n; i++) h.v[i] = base + 0.15f * t.aim.v[i] + 0.5f * turn.Even(a.X(int(i % a.nx)), a.Z(int(i / a.nx)), [&](double x, double z) { return Hash01(int(std::lround(x * 4)), int(std::lround(z * 4)), seed + 3); });
    } else {
      h = Resample(h, a);
      Parallel(a.nz, [&](int from, int to) {  // something for the finer rivers to begin with
        for (int j = from; j < to; j++)
          for (int i = 0; i < a.nx; i++) h.at(i, j) += float(0.25 * a.cell) * turn.Even(a.X(i), a.Z(j), [&](double x, double z) { return Noise(x / (2.2 * a.cell), z / (2.2 * a.cell), seed + 71 + int(level)); });
      });
    }
    // Points sit a little off the lattice, so that no river prefers its eight directions.
    std::vector<float> jx(n), jz(n);
    for (size_t i = 0; i < n; i++) {
      const double x = a.X(int(i % a.nx)), z = a.Z(int(i / a.nx));
      jx[i] = float(a.cell * 0.7) * turn.Odd(x, z, [&](double x, double z) { return Hash01(int(std::lround(x * 4)), int(std::lround(z * 4)), seed + 5) - 0.5f; });
      jz[i] = float(a.cell * 0.7) * turn.Odd(x, z, [&](double x, double z) { return Hash01(int(std::lround(x * 4)), int(std::lround(z * 4)), seed + 6) - 0.5f; });
    }
    std::vector<float> flow(n), hard(n);
    // Rock is not equally sound everywhere: cracked strips fall in and become gullies, sound ones stand as ribs.
    std::vector<float> sound(n);
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          const double x = a.X(i), z = a.Z(j);
          const float v = turn.Even(x, z, [&](double x, double z) {
            const double bx = x + 7 * Noise(x / 24, z / 24, seed + 61), bz = z + 7 * Noise(x / 24, z / 24, seed + 62);
            return 0.6f * (2 * Ridged(bx / cracks, bz / cracks, seed + 63, 3) - 1) + 0.6f * Fbm(bx / (cracks * 0.45), bz / (cracks * 0.45), seed + 64, 3);
          });
          sound[size_t(j) * a.nx + i] = 1 + float(cracked) * v;
        }
    });
    // A window's rim keeps the height of the land around, and the rivers that come in there bring their water.
    Grid<uint8_t> outlet = t.sea;
    if (!window && std::find(outlet.v.begin(), outlet.v.end(), uint8_t(1)) == outlet.v.end())
      throw std::runtime_error("settings: the plan has no sea, and the rivers need one to run to (shape.sea; it may lie outside the map, in the land around)");
    std::vector<float> rim, given, bring;
    if (window) {
      rim.resize(n);
      const Field from = Resample(outer.rock, a);
      given = from.v;
      for (int j = 0; j < a.nz; j++)
        for (int i = 0; i < a.nx; i++) {
          const int in = std::min(std::min(i, j), std::min(a.nx - 1 - i, a.nz - 1 - j));
          rim[size_t(j) * a.nx + i] = 1 - Smooth(20, 90, float(in * a.cell));
          if (in == 0) outlet.at(i, j) = 1;
        }
      bring.assign(n, 0);
      const Area& o = outer.a;
      auto inside = [&](int c) {
        const double x = o.X(c % o.nx), z = o.Z(c / o.nx);
        return x > a.x0 + a.cell && z > a.z0 + a.cell && x < a.X(a.nx - 1) - a.cell && z < a.Z(a.nz - 1) - a.cell;
      };
      for (size_t c = 0; c < o.size(); c++) {
        const int to = outerWay.to[c];
        if (to < 0 || inside(int(c)) || !inside(to) || outer.sea.v[to]) continue;
        const int i = int(std::lround((o.X(to % o.nx) - a.x0) / a.cell)), j = int(std::lround((o.Z(to / o.nx) - a.z0) / a.cell));
        bring[size_t(j) * a.nx + i] += outer.flow.v[c];
      }
    }
    Drainage d;
    size_t which = 0;
    for (size_t q = 0; q < cells.size(); q++) if (cells[q] == a.cell) which = q;
    const int count = int(which < steps.size() ? steps[which] : steps.back());
    for (int step = 0; step < count; step++) {
      for (size_t i = 0; i < n; i++) {
        if (t.sea.v[i]) h.v[i] = base;
        else h.v[i] = t.Keep(i, h.v[i]);
        if (window) h.v[i] = Mix(h.v[i], given[i], rim[i]);
      }
      Drain(a, h.v, outlet, jx, jz, &d);
      std::fill(flow.begin(), flow.end(), float(a.cell * a.cell));
      if (window) for (size_t i = 0; i < n; i++) flow[i] += bring[i];
      for (size_t q = d.order.size(); q-- > 0;) {
        int i = d.order[q];
        if (d.to[i] >= 0) flow[d.to[i]] += flow[i];
      }
      Parallel(a.nz, [&](int from, int to) {
        for (int j = from; j < to; j++)
          for (int i = 0; i < a.nx; i++) hard[size_t(j) * a.nx + i] = beds.Hard(a.X(i), a.Z(j), h.at(i, j));
      });
      for (int i : d.order) {
        int o = d.to[i];
        if (outlet.v[i] || o < 0) continue;
        const float up = float(lift * t.aim.v[i] * dt);
        const float down = h.v[o];
        // Hard rock is cut four times as slowly as soft rock.
        const double f = k * std::pow(double(flow[i]), m) * std::pow(4.0, 0.5 - hard[i]) / sound[i] / d.length[i] * dt;
        float v = h.v[i] + up;
        if (v > down) v = float((v + f * down) / (1 + f));
        const float tall = t.steeper.v.empty() ? 1.0f : t.steeper.v[i];  // (mountains that may grow higher get their steep summits higher up too)
        const float steep = float(steepSoft + (steepHard - steepSoft) * hard[i]) * sound[i] * d.length[i] * (alpine > 0 ? 1 + alpine * (1.2f * Clamp01((h.v[i] - water) / (float(high) * (1 + 2.6f * (tall - 1)))) - 0.35f) : 1.0f) * tall;
        if (v > down + steep) v = down + steep;
        h.v[i] = v;
      }
      if (creep > 0) {
        const int rounds = std::max(1, int(std::ceil(creep / (0.2 * a.cell * a.cell))));
        const float by = float(creep / rounds / (a.cell * a.cell));
        std::vector<float> n2(n);
        for (int q = 0; q < rounds; q++) {
          Parallel(a.nz, [&](int from, int to) {
            for (int j = from; j < to; j++)
              for (int i = 0; i < a.nx; i++) {
                const size_t o = size_t(j) * a.nx + i;
                n2[o] = t.sea.v[o] ? h.v[o] : h.v[o] + by * (h.Near(i + 1, j) + h.Near(i - 1, j) + h.Near(i, j + 1) + h.Near(i, j - 1) - 4 * h.v[o]);
              }
          });
          h.v.swap(n2);
        }
      }
      apart = Even(turn, &h);  // (the last pass counts: each begins from two equal sides, and cuts anew what the one before had mixed)
      if (top > 0 && !window) {  // the lift that brings the highest summit where it was asked for
        float most = base + 1;
        for (size_t i = 0; i < n; i++) if (t.holding.v[i] == 0) most = std::max(most, h.v[i]);
        double by = std::clamp((top - base) / double(most - base), 0.8, 1.25);
        lift *= std::pow(by, 0.35);
        if (level == 0 && step > count / 2) for (size_t i = 0; i < n; i++) if (!t.sea.v[i]) h.v[i] = base + (h.v[i] - base) * float(std::pow(by, 0.35));
      }
      // Valley floors: a river that wanders planes its valley wide, once the land's lines are there.
      if (floorWide > 0 && step + 6 >= count && (count - step) % 2 == 0) {
        // Every river point asks for a floor and sides rising from it; the ground is the lowest of what is asked and what is
        // there. Four sweeps hand the best river point from neighbour to neighbour.
        std::vector<int> river(n, -1);
        std::vector<float> want(n, 1e30f), wide(n);
        Parallel(a.nz, [&](int from, int to) {
          for (int j = from; j < to; j++)
            for (int i = 0; i < a.nx; i++) {
              const size_t q = size_t(j) * a.nx + i;
              wide[q] = float(floorWide * std::sqrt(double(flow[q])) * (1 + 0.5 * turn.Even(a.X(i), a.Z(j), [&](double x, double z) { return Noise(x / 35, z / 35, seed + 81); })));
              if (!t.sea.v[q] && flow[q] > floorFrom) { river[q] = int(q); want[q] = h.v[q]; }
            }
        });
        auto ask = [&](int i, int j, int o) {
          const int c = river[o];
          if (c < 0) return;
          const size_t q = size_t(j) * a.nx + i;
          const double dist = std::hypot(double(i - c % a.nx), double(j - c / a.nx)) * a.cell;
          const float v = float(h.v[c] + 0.03 * dist + floorSide * std::max(0.0, dist - wide[c]));
          if (v < want[q]) { want[q] = v; river[q] = c; }
        };
        for (int round = 0; round < 2; round++) {
          for (int j = 0; j < a.nz; j++)
            for (int k = 0; k < 2; k++)
              for (int e = 0; e < a.nx; e++) {
                const int i = k ? a.nx - 1 - e : e, side = k ? i + 1 : i - 1;
                if (side >= 0 && side < a.nx) ask(i, j, j * a.nx + side);
                if (j && !k) for (int u = std::max(0, i - 1); u <= std::min(a.nx - 1, i + 1); u++) ask(i, j, (j - 1) * a.nx + u);
              }
          for (int j = a.nz - 1; j >= 0; j--)
            for (int k = 0; k < 2; k++)
              for (int e = 0; e < a.nx; e++) {
                const int i = k ? a.nx - 1 - e : e, side = k ? i + 1 : i - 1;
                if (side >= 0 && side < a.nx) ask(i, j, j * a.nx + side);
                if (j + 1 < a.nz && !k) for (int u = std::max(0, i - 1); u <= std::min(a.nx - 1, i + 1); u++) ask(i, j, (j + 1) * a.nx + u);
              }
        }
        for (size_t q = 0; q < n; q++) if (t.holding.v[q] == 0 && !t.sea.v[q]) h.v[q] = std::min(h.v[q], want[q]);
      }
    }
    first = false;
    const bool last = level + 1 == run.size(), aroundDone = around && a.cell == around->cell && !window;
    if (!last && !aroundDone) continue;
    if (aroundDone) {
      outer = t;
      outer.rock = h;
      outer.flow.v = flow;
      outerWay = d;
      Grid<uint8_t> dry(a);
      for (size_t i = 0; i < n; i++) dry.v[i] = !t.sea.v[i];
      farShore = DistanceInside(dry);
    }
    Field g = h;
    if (plainAt > 0) {  // the lowest valleys, drowned when the sea rose, filled up since by what the rivers brought
      Field in;
      if (window) {
        in = Resample(farShore, a);
      } else {
        Grid<uint8_t> dry(a);
        for (size_t i = 0; i < n; i++) dry.v[i] = !t.sea.v[i];
        in = DistanceInside(dry);
      }
      Parallel(a.nz, [&](int from, int to) {
        for (int j = from; j < to; j++)
          for (int i = 0; i < a.nx; i++) {
            const size_t q = size_t(j) * a.nx + i;
            if (t.sea.v[q]) continue;
            const double x = a.X(i), z = a.Z(j);
            const float e = in.v[q];
            const float plain = water - 2.5f + float(plainAt + 2.5) * Smooth(0, 14, e)
                        + float(plainRise) * e * (1 + 0.5f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 70, z / 70, seed + 91, 3); }))
                        + 0.5f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 28, z / 28, seed + 92, 4); });
            const float w = float(plainSoft), u = Clamp01(0.5f + 0.5f * (h.v[q] - plain) / w);  // a soft "the higher of the two"
            const float now = Mix(plain, h.v[q], u) + w * 0.5f * u * (1 - u);
            t.drop.v[q] = std::max(0.0f, now - h.v[q]);
            g.v[q] = t.Keep(q, now);
          }
      });
      t.Note(Even(turn, &g), "valley floors");
    }
    if (bedDeep > 0) {  // the rivers' own beds, through the plain down to the sea
      Field cut(a);
      for (size_t q = 0; q < n; q++) {
        if (flow[q] < bedFrom || t.sea.v[q]) continue;
        const double wide = std::min(12.0, bedWide * std::sqrt(double(flow[q]))), deep = std::min(bedDeep, 0.3 * wide) * Smooth(float(bedFrom), float(bedFrom * 3), flow[q]);  // (never too steep to drive through)
        const int r = int(std::ceil(wide / a.cell)), x = int(q % a.nx), z = int(q / a.nx);
        for (int v = std::max(0, z - r); v <= std::min(a.nz - 1, z + r); v++)
          for (int u = std::max(0, x - r); u <= std::min(a.nx - 1, x + r); u++) {
            const double e = std::hypot(double(u - x), double(v - z)) * a.cell / wide;
            if (e < 1) cut.at(u, v) = std::max(cut.at(u, v), float(deep * (1 - e * e)));
          }
      }
      cut = Blur(cut, 1.2);
      t.Note(Even(turn, &cut), "river beds");
      for (size_t q = 0; q < n; q++) g.v[q] -= cut.v[q] * (1 - t.holding.v[q]);
      t.bed = cut;
    }
    t.beds = beds;
    t.rock = g;
    for (size_t i = 0; i < n; i++) { t.soil.v[i] = std::min(3.0f, t.drop.v[i]); t.rock.v[i] -= t.soil.v[i]; }
    t.flow.v = flow;
    t.way = d.to;
    t.Note(apart, "rivers");
    if (last) *land = std::move(t);
    else if (aroundLand) *aroundLand = std::move(t);
  }
}

}  // namespace terrain
