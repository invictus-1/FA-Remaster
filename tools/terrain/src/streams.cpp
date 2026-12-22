// Running water: the rivers' lines out of the drainage, their beds dug into the finished ground, and the water itself as ribbons for the renderer.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <stdexcept>

#include "land.h"

namespace terrain {

namespace {

double Lateral(const Turn& turn, double x, double z, uint32_t seed, double wave) {
  return turn.Even(x, z, [&](double x, double z) { return Noise(x / wave, z / wave, seed); });
}

// Evenly spaced points along a line, a unit apart.
void Even1(std::vector<RiverPoint>* line) {
  std::vector<RiverPoint> out;
  double left = 0;
  for (size_t i = 0; i + 1 < line->size(); i++) {
    const RiverPoint &p = (*line)[i], &q = (*line)[i + 1];
    const double d = std::hypot(q.x - p.x, q.z - p.z);
    while (left < d) {
      const double t = left / d;
      out.push_back({p.x + (q.x - p.x) * t, p.z + (q.z - p.z) * t, p.y + float(t) * (q.y - p.y), p.half + float(t) * (q.half - p.half), 0});
      left += 1;
    }
    left -= d;
  }
  if (!line->empty()) out.push_back(line->back());
  line->swap(out);
}

void Soften(std::vector<RiverPoint>* line, int rounds) {
  auto& l = *line;
  for (int r = 0; r < rounds; r++) {
    std::vector<RiverPoint> was = l;
    for (size_t i = 1; i + 1 < l.size(); i++) {
      l[i].x = 0.5 * was[i].x + 0.25 * (was[i - 1].x + was[i + 1].x);
      l[i].z = 0.5 * was[i].z + 0.25 * (was[i - 1].z + was[i + 1].z);
      l[i].half = 0.5f * was[i].half + 0.25f * (was[i - 1].half + was[i + 1].half);
    }
  }
}

}  // namespace

std::vector<River> FindRivers(const Json& s, uint32_t seed, const Land& all, const Land* window) {
  std::vector<River> rivers;
  if (!s.Flag("on", true)) return rivers;
  const double from = s.Num("from", 9000), wide = s.Num("wide", 0.014), most = s.Num("widest", 4.6), least = s.Num("narrowest", 1);
  const double bends = s.In("bends", 30, 0, 200), wander = s.Num("wander", 1), shortest = s.Num("shortest", 50), sunk = s.Num("sunk", 0.45);
  if (least > most) throw std::runtime_error("settings: streams.narrowest is more than streams.widest");
  const Area& a = all.a;
  const size_t n = a.size();
  if (all.way.size() != n) return rivers;
  auto is = [&](int c) { return all.flow.v[c] >= from && !all.sea.v[c]; };
  std::vector<int> best(n, -1);  // the largest river that comes in here
  std::vector<int> begin;        // lowest points: of the main rivers first
  for (size_t c = 0; c < n; c++) {
    if (!is(int(c))) continue;
    const int to = all.way[c];
    if (to < 0 || !is(to)) begin.push_back(int(c));
    else if (best[to] < 0 || all.flow.v[c] > all.flow.v[best[to]]) best[to] = int(c);
  }
  for (size_t c = 0; c < n; c++) if (is(int(c)) && all.way[c] >= 0 && is(all.way[c]) && best[all.way[c]] != int(c)) begin.push_back(int(c));
  std::stable_sort(begin.begin(), begin.end(), [&](int p, int q) { return all.flow.v[p] > all.flow.v[q]; });  // the largest first: the others end in them
  const Field ground = all.Ground(), fine = window ? window->Ground() : Field();
  auto inWindow = [&](double x, double z, double room) {
    if (!window) return false;
    const Area& w = window->a;
    return x > w.x0 + room && z > w.z0 + room && x < w.X(w.nx - 1) - room && z < w.Z(w.nz - 1) - room;
  };
  // The rivers made so far, by place: a later one ends where it reaches one of them.
  std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> made;
  auto nearest = [&](double x, double z, double within, std::pair<int, int>* which) {
    double best2 = within * within;
    bool found = false;
    for (int v = int(std::floor((z - within) / 8)); v <= int(std::floor((z + within) / 8)); v++)
      for (int u = int(std::floor((x - within) / 8)); u <= int(std::floor((x + within) / 8)); u++) {
        const auto cell = made.find({u, v});
        if (cell == made.end()) continue;
        for (auto& o : cell->second) {
          const RiverPoint& p = rivers[size_t(o.first)].points[size_t(o.second)];
          const double d = (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z);
          if (d < best2) { best2 = d; *which = o; found = true; }
        }
      }
    return found;
  };
  for (int c0 : begin) {
    River r;
    auto add = [&](int c) {
      RiverPoint p{a.X(c % a.nx), a.Z(c / a.nx), 0, float(std::clamp(wide * std::sqrt(double(all.flow.v[c])), least, most)), 0};
      if (inWindow(p.x, p.z, 30)) {  // the finer land's own valley floor is a little beside
        const Area& w = window->a;
        const int i = int(std::lround((p.x - w.x0) / w.cell)), j = int(std::lround((p.z - w.z0) / w.cell)), reach = int(9 / w.cell);
        double top = from * 0.3;
        for (int v = -reach; v <= reach; v++)
          for (int u = -reach; u <= reach; u++) {
            const double d = std::hypot(double(u), double(v)) / reach;
            if (d > 1) continue;
            const double q = std::min(double(window->flow.at(i + u, j + v)), 1.2 * all.flow.v[c]) * (1 - 0.6 * d);
            if (q > top) { top = q; p.x = w.X(i + u); p.z = w.Z(j + v); }
          }
      }
      r.points.push_back(p);
    };
    // Below its lowest point: into the larger river, or a little out to sea.
    int down = all.way[c0];
    const bool joins = down >= 0 && is(down);
    std::vector<int> tail;
    for (int k = 0; k < (joins ? 1 : 12) && down >= 0; k++) { tail.push_back(down); down = all.way[down]; }
    std::vector<int> cells(tail.rbegin(), tail.rend());
    for (int c = c0; c >= 0; c = best[c]) cells.push_back(c);
    for (size_t k = cells.size(); k-- > 0;) add(cells[k]);  // from the spring down
    for (size_t k = 1; k < r.points.size(); k++) r.points[k].half = std::max(r.points[k].half, r.points[k - 1].half);
    if (joins) r.points.back().half = r.points[r.points.size() - 2].half;
    Soften(&r.points, 6);
    Even1(&r.points);
    if (r.points.size() < shortest) continue;
    auto at = [&](double x, double z) { return inWindow(x, z, 4) ? Sample(fine, x, z) : Sample(ground, x, z); };
    {  // on open level land it lies in long bends: the way downhill alone runs straight there, along the points' rows
      auto& l = r.points;
      std::vector<double> open(l.size(), 0);
      const std::vector<RiverPoint> was = l;
      auto across = [&](size_t i, double* tx, double* tz) {
        const RiverPoint &p = was[i < 4 ? 0 : i - 4], &q = was[std::min(was.size() - 1, i + 4)];
        const double len = std::max(1e-6, std::hypot(q.x - p.x, q.z - p.z));
        *tx = (q.x - p.x) / len; *tz = (q.z - p.z) / len;
      };
      for (size_t i = 0; i < l.size(); i++) {
        double tx, tz;
        across(i, &tx, &tz);
        const float here = at(was[i].x, was[i].z);
        float rise = 0;
        for (double d : {-17.0, -9.0, 9.0, 17.0}) rise = std::max(rise, std::fabs(at(was[i].x - tz * d, was[i].z + tx * d) - here));
        open[i] = (1 - Smooth(1.2f, 3.2f, rise)) * Smooth(0, 24, float(std::min(i, l.size() - 1 - i))) *
                  Smooth(12, float(12 + 1.5 * bends), float(std::min(std::min(was[i].x - a.x0, was[i].z - a.z0), std::min(a.X(a.nx - 1) - was[i].x, a.Z(a.nz - 1) - was[i].z))));  // (and not out over the rim)
      }
      for (int round = 0; round < 60; round++) {
        const std::vector<double> o = open;
        for (size_t i = 1; i + 1 < o.size(); i++) open[i] = std::min(open[i], 0.5 * o[i] + 0.25 * (o[i - 1] + o[i + 1]));
      }
      for (int round = 0; round < 500; round++) {  // (corners first)
        const std::vector<RiverPoint> o = l;
        for (size_t i = 1; i + 1 < l.size(); i++) {
          l[i].x = 0.5 * open[i] * (0.5 * (o[i - 1].x + o[i + 1].x) - o[i].x) + o[i].x;
          l[i].z = 0.5 * open[i] * (0.5 * (o[i - 1].z + o[i + 1].z) - o[i].z) + o[i].z;
        }
      }
      const std::vector<RiverPoint> round = l;
      for (size_t i = 0; i < l.size(); i++) {
        double tx, tz;
        across(i, &tx, &tz);
        const double by = wander * bends * open[i] * (Lateral(all.turn, round[i].x, round[i].z, seed + 813, 74) + 0.45 * Lateral(all.turn, round[i].x, round[i].z, seed + 814, 37));
        l[i].x += -tz * by;
        l[i].z += tx * by;
      }
      Even1(&l);
    }
    {  // where it is flat, a river wanders
      auto& l = r.points;
      const std::vector<RiverPoint> was = l;
      for (size_t i = 2; i + 2 < l.size(); i++) {
        const double tx = was[i + 2].x - was[i - 2].x, tz = was[i + 2].z - was[i - 2].z, len = std::max(1e-6, std::hypot(tx, tz));
        const size_t i0 = i < 12 ? 0 : i - 12, i1 = std::min(l.size() - 1, i + 12);
        const float fall = std::fabs(at(was[i0].x, was[i0].z) - at(was[i1].x, was[i1].z)) / float(i1 - i0);
        const double ends = Smooth(0, 25, float(std::min(i, l.size() - 1 - i)));
        const double by = wander * ends * (1 - Smooth(0.04f, 0.16f, fall)) * (3.2 * was[i].half * Lateral(all.turn, was[i].x, was[i].z, seed + 811, 26 + 5 * was[i].half) + 1.2 * Lateral(all.turn, was[i].x, was[i].z, seed + 812, 13));
        l[i].x += -tz / len * by;
        l[i].z += tx / len * by;
      }
    }
    Soften(&r.points, 10);
    Even1(&r.points);
    auto& l = r.points;
    // Where it comes to a river that is there already it ends, in the middle of that one's water.
    std::pair<int, int> into{-1, -1};
    for (size_t i = 8; i < l.size() && into.first < 0; i++) {
      std::pair<int, int> o;
      if (nearest(l[i].x, l[i].z, 12, &o)) {
        const RiverPoint& p = rivers[size_t(o.first)].points[size_t(o.second)];
        if (std::hypot(p.x - l[i].x, p.z - l[i].z) < 0.8 * p.half + 0.8 * l[i].half) { into = o; l.resize(i + 1); }
      }
    }
    if (into.first < 0 && joins) nearest(l.back().x, l.back().z, 40, &into);
    if (into.first >= 0) {
      const RiverPoint& p = rivers[size_t(into.first)].points[size_t(std::min<size_t>(size_t(into.second) + 3, rivers[size_t(into.first)].points.size() - 1))];  // (a little downstream: they meet at an angle)
      const double dx = p.x - l.back().x, dz = p.z - l.back().z, over = std::max(14.0, 3 * std::hypot(dx, dz));
      for (size_t i = 0; i < l.size(); i++) {
        const double k = 1 - Smooth(0, float(over), float(l.size() - 1 - i));
        l[i].x += dx * k;
        l[i].z += dz * k;
      }
      Even1(&l);
      if (l.size() < shortest * 0.6) continue;
    }
    // The water's level: a little under the ground beside it, never rising downstream.
    float level = 1e9f;
    for (auto& p : l) {
      level = std::min(level, at(p.x, p.z) - float(sunk));
      p.y = std::max(level, all.water);
    }
    for (int round = 0; round < 30; round++) {
      std::vector<RiverPoint> was = l;
      for (size_t i = 1; i + 1 < l.size(); i++) l[i].y = 0.5f * was[i].y + 0.25f * (was[i - 1].y + was[i + 1].y);
    }
    if (into.first >= 0) {  // down to the other's level
      const RiverPoint& p = rivers[size_t(into.first)].points[size_t(into.second)];
      for (size_t i = 0; i < l.size(); i++) l[i].y = p.y + std::max(0.0f, l[i].y - p.y) * Smooth(0, 16, float(l.size() - 1 - i));
      for (size_t i = 0; i < l.size(); i++) l[i].half = std::min(l[i].half, Mix(p.half * 0.85f, 1e3f, Smooth(0, 40, float(l.size() - 1 - i))));
    }
    for (size_t i = 0; i < l.size(); i++) {
      const size_t i0 = i < 3 ? 0 : i - 3, i1 = std::min(l.size() - 1, i + 3);
      const float fall = (l[i0].y - l[i1].y) / float(std::max<size_t>(1, i1 - i0));
      l[i].white = Smooth(0.16f, 0.5f, fall);
      l[i].half *= 1 - 0.35f * Smooth(0.12f, 0.45f, fall);
      l[i].half *= 0.35f + 0.65f * Smooth(0, 30, float(i));  // (a spring is small)
    }
    for (size_t i = 0; i < l.size(); i++) made[{int(std::floor(l[i].x / 8)), int(std::floor(l[i].z / 8))}].push_back({int(rivers.size()), int(i)});
    rivers.push_back(std::move(r));
  }
  return rivers;
}

void DigRivers(const Json& s, const std::vector<River>& rivers, Land* land) {
  const float deepest = float(s.Num("deepest", 1.3)), bars = float(s.Num("bars", 1));  // bars: how much more gravel lies inside a bend than outside
  land->EvenOut("kept ground");  // (streams or none)
  if (rivers.empty()) return;
  const Area& a = land->a;
  Field g = land->Ground(), near(a, 1e9f), cap(a, 1e9f), low(a, -1e9f), inner(a), grown(a, 1);  // grown: 0 at the spring, 1 where the stream has its bed
  for (auto& r : rivers) {
    size_t sea = 0;  // from here on it runs in the sea: its bed goes over into the sea's floor
    while (sea < r.points.size() && r.points[sea].y > land->water + 0.04f) sea++;
    for (size_t n = 0; n < r.points.size(); n++) {
      const RiverPoint& p = r.points[n];
      const float half = std::max(p.half * 1.08f, float(1.6 * a.cell));
      const float young = Smooth(3, 48, float(n));
      const float full = std::clamp(0.34f * half, 0.5f, deepest), ford = land->holding.v.empty() ? 0 : Smooth(0, 0.5f, Sample(land->holding, p.x, p.z));  // (across kept ground a ford that units can wade)
      const float deep = Mix(full, std::min(full, 0.16f * half), ford) * (0.3f + 0.7f * young) * (n < sea ? 1 : 1 - Smooth(0, float(r.points.size() - sea), float(n - sea)));  // (never narrower than the points can show)
      const double dug = 2.4 * half + 3, reach = 3.8 * half + 3;
      // Toward the middle of the bend it runs in here, by how sharp that bend is: 1 at most.
      double bx = 0, bz = 0;
      {
        size_t b = n, f = n;
        while (b > 0 && std::hypot(r.points[b].x - p.x, r.points[b].z - p.z) < 3 * half) b--;
        while (f + 1 < r.points.size() && std::hypot(r.points[f].x - p.x, r.points[f].z - p.z) < 3 * half) f++;
        if (b < n && f > n) {
          bx = 0.5 * (r.points[b].x + r.points[f].x) - p.x, bz = 0.5 * (r.points[b].z + r.points[f].z) - p.z;
          const double by = std::hypot(bx, bz), k = by > 1e-6 ? Smooth(0.08f, 0.8f, float(by / half)) / by : 0;
          bx *= k, bz *= k;
        }
      }
      const int i0 = std::max(0, int(std::ceil((p.x - reach - a.x0) / a.cell))), i1 = std::min(a.nx - 1, int(std::floor((p.x + reach - a.x0) / a.cell)));
      const int j0 = std::max(0, int(std::ceil((p.z - reach - a.z0) / a.cell))), j1 = std::min(a.nz - 1, int(std::floor((p.z + reach - a.z0) / a.cell)));
      for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
          const float d = float(std::hypot(a.X(i) - p.x, a.Z(j) - p.z)), e = d / half;
          const size_t q = size_t(j) * a.nx + i;
          const float in = float(((a.X(i) - p.x) * bx + (a.Z(j) - p.z) * bz) / std::max(d, half));  // 1: on the inner bank, -1: on the outer
          if (d < dug) cap.v[q] = std::min(cap.v[q], e < 1 ? p.y - deep * (1 - e * e) * (1 - 0.35f * bars * in) : p.y + 0.14f * std::min(1.0f, d - half) + 0.42f * std::max(0.0f, d - half - 1));
          if (e < near.v[q]) { near.v[q] = e; inner.v[q] = in; grown.v[q] = young; low.v[q] = e > 1.02f && e < 1.6f && n < sea && g.v[q] > land->water + 0.05f ? p.y + 0.10f : -1e9f; }
        }
    }
  }
  Grid<uint8_t> atSea = land->sea;
  if (const Turn& t = land->turn; t.on) {  // a fair map: both beds are dug on both sides (averaging the two would lift their floors); outside, each its own
    const Field cap0 = cap, near0 = near, low0 = low, inner0 = inner, grown0 = grown;
    for (int j = 0; j < a.nz; j++)
      for (int i = 0; i < a.nx; i++) {
        const float free = t.Free(a.X(i), a.Z(j));
        const int u = int(std::lround((2 * t.x - a.X(i) - a.x0) / a.cell)), v = int(std::lround((2 * t.z - a.Z(j) - a.z0) / a.cell));
        if (free >= 1 || u < 0 || v < 0 || u >= a.nx || v >= a.nz) continue;
        if (free <= 0) atSea.at(i, j) = land->sea.at(i, j) && land->sea.at(u, v);
        cap.at(i, j) = std::min(cap0.at(i, j), cap0.at(u, v) + 60 * free);
        if (near0.at(u, v) + 60 * free < near0.at(i, j)) { near.at(i, j) = near0.at(u, v) + 60 * free; low.at(i, j) = low0.at(u, v), inner.at(i, j) = inner0.at(u, v), grown.at(i, j) = grown0.at(u, v); }
        else if (near0.at(u, v) + 60 * free == near0.at(i, j)) low.at(i, j) = std::max(low0.at(i, j), low0.at(u, v)), inner.at(i, j) = 0.5f * (inner0.at(i, j) + inner0.at(u, v)), grown.at(i, j) = std::max(grown0.at(i, j), grown0.at(u, v));
      }
  }
  if (land->bed.v.empty()) land->bed = Field(a);
  for (size_t q = 0; q < a.size(); q++) {
    if (near.v[q] > 1e8f) continue;
    if (atSea.v[q]) {  // (only deeper, and only where the river runs)
      if (near.v[q] < 1 && cap.v[q] < g.v[q]) land->rock.v[q] += cap.v[q] - g.v[q];
      continue;
    }
    const float want = std::max(std::min(g.v[q], cap.v[q]), std::min(low.v[q], g.v[q] + 1.5f)), by = (want - g.v[q]) * (want < g.v[q] || near.v[q] < 1.2f ? 1 : 1 - land->holding.v[q]);  // (the players' ground stays, but for the bed itself and its banks: a shallow ford)
    const float soil = std::max(0.0f, land->soil.v[q] + by);
    land->rock.v[q] += by - (soil - land->soil.v[q]);
    land->soil.v[q] = soil;
    const double x = a.X(int(q % a.nx)), z = a.Z(int(q / a.nx));  // gravel: wide in one place, hardly any in the next
    const float bank = 1.7f + bars * (inner.v[q] > 0 ? 1.5f : 0.75f) * inner.v[q] + 0.6f * land->turn.Even(x, z, [](double x, double z) { return Fbm(x / 34, z / 34, 77, 2) + 0.22f * Noise(x / 8, z / 8, 78); });
    const float patchy = Smooth(0.2f, 0.8f, grown.v[q] + 0.3f * land->turn.Even(x, z, [](double x, double z) { return Noise(x / 5, z / 5, 79); }));  // (from the spring down more and more gravel)
    land->bed.v[q] = std::max(land->bed.v[q], 2 * patchy * (1 - Smooth(std::max(0.9f, bank - 0.5f), std::max(1.15f, bank + 0.35f), near.v[q])));
  }
  land->dug = Field(a);
  for (size_t q = 0; q < a.size(); q++) land->dug.v[q] = std::fabs(land->Height(q) - g.v[q]);
}

void AddDecor(const std::string& path, const std::vector<DecorProp>& props) {
  std::vector<std::string> names;
  std::string entries;
  uint32_t count = 0;
  if (FILE* f = std::fopen(path.c_str(), "rb")) {  // what is there already stays
    std::string had;
    char part[65536];
    for (size_t n; (n = std::fread(part, 1, sizeof part, f)) > 0;) had.append(part, n);
    std::fclose(f);
    uint32_t head[3];
    if (had.size() < 20 || std::memcmp(had.data(), "MDECOR1", 8) != 0) throw std::runtime_error("not a scenery file: " + path);
    std::memcpy(head, had.data() + 8, 12);
    size_t at = 20;
    for (uint32_t i = 0; i < head[1]; i++) {
      uint16_t l;
      if (at + 2 > had.size()) throw std::runtime_error("a scenery file cut short");
      std::memcpy(&l, had.data() + at, 2);
      names.push_back(had.substr(at + 2, l));
      at += 2 + l;
    }
    if (at + size_t(head[2]) * 64 != had.size()) throw std::runtime_error("a scenery file of the wrong size");
    entries = had.substr(at);
    count = head[2];
  }
  for (auto& p : props) {
    uint32_t kind = 0;
    while (kind < names.size() && names[kind] != p.blueprint) kind++;
    if (kind == names.size()) names.push_back(p.blueprint);
    const float v[15] = {p.x, p.y, p.z, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1};
    entries.append(reinterpret_cast<const char*>(&kind), 4);
    entries.append(reinterpret_cast<const char*>(v), sizeof v);
    count++;
  }
  const uint32_t head[3] = {1, uint32_t(names.size()), count};
  std::string all("MDECOR1\0", 8);
  all.append(reinterpret_cast<const char*>(head), sizeof head);
  for (auto& n : names) {
    const uint16_t l = uint16_t(n.size());
    all.append(reinterpret_cast<const char*>(&l), 2);
    all += n;
  }
  all += entries;
  WriteWhole(path, all.data(), all.size());
}

void WriteRivers(double x0, double z0, const Json& s, const std::vector<River>& rivers, float water, const std::string& mapFolder, const std::string& name) {
  const std::string textures = s.GamePath("textures", "/maps/SETONS_R/env/props/stream_water"), folder = mapFolder + "/env/props";
  std::filesystem::create_directories(folder);
  const float depth = float(s.Num("clear", 0.25));  // how deep the water looks, of what its width would allow
  std::vector<DecorProp> props;
  double length = 0;
  for (auto& r : rivers) {
    // (without what lies in the sea; one past the shore, so that it runs under it)
    size_t end = 0;
    while (end < r.points.size() && r.points[end].y > water + 0.04f) end++;
    if (end < 12) continue;
    struct Vertex { float p[3], n[3], t[3], b[3], uv0[2], uv1[2]; uint8_t bone[4]; };
    static_assert(sizeof(Vertex) == 68);
    std::vector<Vertex> v;
    std::vector<uint16_t> tri;
    const RiverPoint& o = r.points[end / 2];
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    end = std::min<size_t>(end, 30000);
    for (size_t i = 0; i < end; i++) {
      const RiverPoint &p = r.points[i], &a = r.points[i ? i - 1 : 0], &b = r.points[std::min(i + 1, r.points.size() - 1)];
      double tx = b.x - a.x, tz = b.z - a.z;
      const double len = std::max(1e-6, std::hypot(tx, tz));
      tx /= len; tz /= len;
      for (int side = -1; side <= 1; side += 2) {
        Vertex w{};
        w.p[0] = float(p.x - o.x - tz * side * p.half * 1.04);
        w.p[1] = p.y - o.y + 0.02f;
        w.p[2] = float(p.z - o.z + tx * side * p.half * 1.04);
        w.n[1] = 1;
        w.t[0] = float(-tz); w.t[2] = float(tx);
        w.b[0] = float(tx); w.b[2] = float(tz);
        w.uv0[0] = side < 0 ? 0.0f : 1.0f;
        w.uv0[1] = float(i) / 4;
        w.uv1[0] = end < r.points.size() && r.points[end].y <= water + 0.04f ? depth * Smooth(0, 16, float(end - 1 - i)) : depth;  // (into the sea it thins out)
        w.uv1[1] = 0.85f * p.white;
        for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], w.p[k]); hi[k] = std::max(hi[k], w.p[k]); }
        v.push_back(w);
      }
      if (i) {
        const uint16_t q = uint16_t(2 * (i - 1)), t[12] = {q, uint16_t(q + 2), uint16_t(q + 1), uint16_t(q + 1), uint16_t(q + 2), uint16_t(q + 3), q, uint16_t(q + 1), uint16_t(q + 2), uint16_t(q + 1), uint16_t(q + 3), uint16_t(q + 2)};
        tri.insert(tri.end(), t, t + 12);  // (both faces)
      }
    }
    std::string f(48, '\0');
    f.append(12, '\xC5');
    f.append("NAMEriver", 9);
    f.push_back('\0');
    f.append(6, '\xC5');
    f.append("SKEL", 4);
    const float bone[23] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    const int32_t rest[4] = {64, -1, 0, 0};
    f.append(reinterpret_cast<const char*>(bone), sizeof bone);
    f.append(reinterpret_cast<const char*>(rest), sizeof rest);
    f.append("VTXL", 4);
    const int32_t vertices = int32_t(f.size());
    f.append(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(Vertex));
    while (f.size() % 16 != 12) f.push_back('\xC5');
    f.append("TRIS", 4);
    const int32_t faces = int32_t(f.size());
    f.append(reinterpret_cast<const char*>(tri.data()), tri.size() * 2);
    while (f.size() % 16 != 12) f.push_back('\xC5');
    f.append("INFO", 4);
    const int32_t info = int32_t(f.size());
    f.append("terrain: a river\0", 17);
    const int32_t head[11] = {5, 80, 1, vertices, 0, int32_t(v.size()), faces, int32_t(tri.size()), info, 17, 1};
    std::memcpy(&f[0], "MODL", 4);
    std::memcpy(&f[4], head, sizeof head);
    const std::string own = "river_" + std::to_string(props.size() + 1), base = folder + "/" + own, game = "/maps/" + name + "/env/props/" + own;
    WriteWhole(base + "_lod0.scm", f.data(), f.size());
    std::string text(2048 + 2 * game.size() + 4 * textures.size(), '\0');
    text.resize(size_t(std::snprintf(text.data(), text.size(),
                 "PropBlueprint {\r\n    Categories = {},\r\n    Defense = { Health = 50, MaxHealth = 50 },\r\n    Display = {\r\n        Mesh = {\r\n            IconFadeInZoom = 4,\r\n"
                 "            LODs = {\r\n                {\r\n                    MeshName = '%s_lod0.scm',\r\n                    AlbedoName = '%s_albedo.dds',\r\n                    NormalsName = '%s_normal.dds',\r\n"
                 "                    SpecularName = '%s_spec.dds',\r\n                    SecondaryName = '%s_ao.dds',\r\n                    LODCutoff = 6000,\r\n                    ShaderName = 'StreamWater',\r\n"
                 "                },\r\n            },\r\n        },\r\n        UniformScale = 1,\r\n    },\r\n    Economy = { ReclaimEnergyMax = 0, ReclaimMassMax = 0, ReclaimTime = 5 },\r\n"
                 "    Interface = { HelpText = 'River' },\r\n    Physics = { BlockPath = false },\r\n    SizeX = %.2f,\r\n    SizeY = %.2f,\r\n    SizeZ = %.2f,\r\n}\r\n",
                 game.c_str(), textures.c_str(), textures.c_str(), textures.c_str(), textures.c_str(), hi[0] - lo[0], std::max(0.1f, hi[1] - lo[1]), hi[2] - lo[2])));
    WriteWhole(base + "_prop.bp", text.data(), text.size());
    props.push_back({game + "_prop.bp", float(o.x - x0), o.y, float(o.z - z0)});
    length += double(end);
  }
  AddDecor(mapFolder + "/" + name + "_decor.bin", props);
  std::printf("rivers: %zu with running water, %.1f km (a unit: 1 m)\n", props.size(), length / 1000);
}

}  // namespace terrain
