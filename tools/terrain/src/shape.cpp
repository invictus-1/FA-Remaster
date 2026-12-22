// Step 1: the hand shape. Ridges, valleys and level ground are drawn as paths; noise only breaks their straightness.
#include "land.h"

#include <cstdio>
#include <stdexcept>

namespace terrain {
namespace {
struct Path {
  std::vector<double> x, z, h, w;
  void Read(const Json& j, double width) {
    for (auto& p : j.list) {
      auto n = p.Numbers();
      if (n.size() < 3) throw std::runtime_error("settings: a path's point is [x, z, height] or [x, z, height, width]");
      const_cast<Json&>(p).used = true;
      x.push_back(n[0]); z.push_back(n[1]); h.push_back(n[2]); w.push_back(n.size() > 3 ? n[3] : width);
    }
    if (x.size() < 2) throw std::runtime_error("settings: a path needs two points");
  }
  // Distance to the path; its height and width there.
  double Near(double px, double pz, double* height, double* width) const {
    double best = 1e30;
    for (size_t i = 0; i + 1 < x.size(); i++) {
      double dx = x[i + 1] - x[i], dz = z[i + 1] - z[i];
      double t = std::clamp(((px - x[i]) * dx + (pz - z[i]) * dz) / std::max(1e-9, dx * dx + dz * dz), 0.0, 1.0);
      double d = std::hypot(px - x[i] - t * dx, pz - z[i] - t * dz);
      if (d < best) { best = d; *height = h[i] + t * (h[i + 1] - h[i]); *width = w[i] + t * (w[i + 1] - w[i]); }
    }
    return best;
  }
};
bool InPolygon(const std::vector<double>& p, double x, double z) {
  bool in = false;
  size_t n = p.size() / 2;
  for (size_t i = 0, j = n - 1; i < n; j = i++) {
    double xi = p[2 * i], zi = p[2 * i + 1], xj = p[2 * j], zj = p[2 * j + 1];
    if ((zi > z) != (zj > z) && x < (xj - xi) * (z - zi) / (zj - zi) + xi) in = !in;
  }
  return in;
}
}  // namespace

void MakeShape(const Json& s, const Area& a, uint32_t seed, const Turn& turn, Land* land) {
  land->a = a;
  land->turn = turn;
  const double low = s.Num("low", 10);          // how high plain land wants to be
  const double rough = s.Num("rough", 0.35);    // how much noise the wish has, a share of it
  const double roughWidth = s.Num("rough_width", 120);
  const double bend = s.Num("bend", 22), bendWidth = s.Num("bend_width", 90);
  const double scale = s.Num("height_scale", 1);
  const double contrast = s.Num("contrast", 0), contrastAt = s.Num("contrast_at", 75);  // the high rises faster, the low slower, than drawn
  const double behind = s.Num("behind", 1), behindFrom = s.Num("behind_from", 0), behindTo = s.Num("behind_to", 350);  // the wish of the land outside the map, a share of it, reached so far from the edge
  // Mountains that grow toward the map's edge and beyond it: "edge": {"higher": 0.7, "steeper": 0.3, "from": 150, "to": 10} (so far inside the edge it begins and is whole).
  const Json* edge = s.Find("edge");
  const double higher = edge ? edge->Num("higher", 0) : 0, steeper = edge ? edge->Num("steeper", 0) : 0, edgeFrom = edge ? edge->Num("from", 150) : 0, edgeTo = edge ? edge->Num("to", 10) : 0;
  const double capes = s.Num("capes", 34), shore = s.Num("shore", 20);  // land that wants to be this high stands out of the sea; how ragged the shore is
  const double levelBand = s.Num("level_band", 0.4), wayBand = s.Num("way_band", 1.2), apron = s.Num("apron", 0.13), bank = s.Num("bank", 0.42), bankFree = s.Num("bank_free", 70);  // bank: how fast land may rise from a base; twice as fast bank_free away, and so on

  // Open country: [x, z, half length, half width, turned, how much of the land's relief stays there].
  struct Open { double x, z, rx, rz, turn, stay; };
  std::vector<Open> opens;
  if (const Json* j = s.Find("open"))
    for (auto& p : j->list) {
      auto n = p.Numbers();
      if (n.size() != 6) throw std::runtime_error("settings: open country is [x, z, half length, half width, turned, what stays]");
      if (!(n[2] > 0 && n[3] > 0)) throw std::runtime_error("settings: open country needs a half length and a half width over 0");
      opens.push_back({n[0], n[1], n[2], n[3], n[4] * 0.017453293, n[5]});
      if (turn.on) { Open o = opens.back(); o.x = 2 * turn.x - o.x; o.z = 2 * turn.z - o.z; opens.push_back(o); }
    }
  std::vector<std::vector<double>> seas, isles;  // isles: land in the sea, its outline drawn as the sea's is
  if (const Json* j = s.Find("sea")) for (auto& p : j->list) seas.push_back(p.Numbers());
  if (const Json* j = s.Find("islands"); j && j->kind != Json::kList) throw std::runtime_error("settings: shape.islands is a list of outlines");
  if (const Json* j = s.Find("islands")) for (auto& p : j->list) isles.push_back(p.Numbers());
  for (auto* all : {&seas, &isles})
    for (auto& p : *all) if (p.size() < 6 || p.size() % 2) throw std::runtime_error("settings: shape.sea and shape.islands are outlines, [x, z, x, z, ...], three places at least");
  std::vector<Path> ridges, valleys, ways;
  if (turn.on) {
    for (auto* all : {&seas, &isles}) {
      const size_t n = all->size();
      for (size_t k = 0; k < n; k++) {
        auto p = (*all)[k];
        for (size_t i = 0; i + 1 < p.size(); i += 2) { p[i] = 2 * turn.x - p[i]; p[i + 1] = 2 * turn.z - p[i + 1]; }
        all->push_back(p);
      }
    }
  }
  auto both = [&](std::vector<Path>* paths) {  // everything drawn once stands twice on a fair map
    if (!turn.on) return;
    const size_t n = paths->size();
    for (size_t k = 0; k < n; k++) {
      Path p = (*paths)[k];
      for (auto& x : p.x) x = 2 * turn.x - x;
      for (auto& z : p.z) z = 2 * turn.z - z;
      paths->push_back(p);
    }
  };
  if (const Json* j = s.Find("ridges")) for (auto& p : j->list) { ridges.emplace_back(); ridges.back().Read(p, 100); }
  if (const Json* j = s.Find("valleys")) for (auto& p : j->list) { valleys.emplace_back(); valleys.back().Read(p, 30); }
  if (const Json* j = s.Find("ways")) for (auto& p : j->list) { ways.emplace_back(); ways.back().Read(p, 14); }
  struct Level { double x, z, h, rx, rz, turn; };
  std::vector<Level> levels;
  if (const Json* j = s.Find("levels"))
    for (auto& p : j->list) {
      auto n = p.Numbers();
      if (n.size() != 6) throw std::runtime_error("settings: level ground is [x, z, height, radius along, radius across, turn in degrees]");
      if (!(n[3] > 0 && n[4] > 0)) throw std::runtime_error("settings: level ground needs a half length and a half width over 0");
      levels.push_back({n[0], n[1], n[2], n[3], n[4], n[5] * 0.017453293});
    }

  both(&ridges); both(&valleys); both(&ways);
  if (turn.on) {
    const size_t n = levels.size();
    for (size_t k = 0; k < n; k++) { Level l = levels[k]; l.x = 2 * turn.x - l.x; l.z = 2 * turn.z - l.z; levels.push_back(l); }
  }
  auto fbm = [&](double x, double z, double w, double ox, double oz, uint32_t n, int o) { return Fbm(x / w + ox, z / w + oz, seed + n, o); };

  land->aim = Field(a);
  land->least = Field(a, -1e9f);
  land->most = Field(a, 1e9f);
  land->holding = Field(a);
  land->steeper = steeper != 0 ? Field(a, 1) : Field();
  land->sea = Grid<uint8_t>(a);
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const double x = a.X(i), z = a.Z(j);
        // Places are looked up a little beside themselves, so that no drawn line stays straight.
        const double bx = x + bend * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, bendWidth, 0, 0, 11, 4); }),
                     bz = z + bend * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, bendWidth, 40, -7, 12, 4); });
        double want = low, h = 0, w = 1;
        for (auto& r : ridges) {
          double d = r.Near(bx, bz, &h, &w);
          double k = std::max(0.0, 1 - d / w);
          k = std::pow(k, 1.7) * (1.35 - 0.35 * k);  // concave flanks, a crest that is not a needle
          double v = low + (h * scale - low) * k;
          double m = std::max(want, v), n = std::min(want, v);
          want = m + 0.18 * n * k;  // where two ridges meet the land is higher than either
        }
        for (auto& r : valleys) {
          double d = r.Near(bx, bz, &h, &w);
          double k = std::exp(-(d / w) * (d / w));
          want = want * (1 - k) + std::min(want, h) * k;
        }
        const double n = turn.Even(bx, bz, [&](double x, double z) {
          return 0.65f * Ridged(x / roughWidth, z / roughWidth, seed + 21, 5) + 0.35f * (0.5f + 0.5f * fbm(x, z, roughWidth * 0.4, 0, 0, 22, 4));
        });
        want *= 1 - rough + 2 * rough * n;

        if (behind != 1) {
          const double out = std::max(std::fabs(x - turn.x), std::fabs(z - turn.z)) - turn.half;
          want *= Mix(1, float(behind), Smooth(float(behindFrom), float(behindTo), float(out)));
        }
        if (edge) {
          const double in = turn.half - std::max(std::fabs(x - turn.x), std::fabs(z - turn.z));
          const float g = 1 - Smooth(float(edgeTo), float(edgeFrom), float(in));
          want *= 1 + higher * g * Smooth(35, 80, float(want));  // (mountains only: the valleys and shores there stay)
          if (steeper != 0) land->steeper.at(i, j) = 1 + float(steeper) * g;
        }
        for (auto& o : opens) {
          const double u = ((bx - o.x) * std::cos(o.turn) + (bz - o.z) * std::sin(o.turn)) / o.rx, v = (-(bx - o.x) * std::sin(o.turn) + (bz - o.z) * std::cos(o.turn)) / o.rz;
          want *= Mix(1, float(o.stay), 1 - Smooth(0.55f, 1.25f, float(std::sqrt(u * u + v * v))));
        }
        double hold = 0, near = 0, lo = -1e9, hi = 1e9;
        const double ex = x + 11 * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, 34, 0, 0, 31, 4); }),
                     ez = z + 11 * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, 34, 9, 31, 32, 4); });
        auto ask = [&](double d, double height, double band, double reach) {
          const double out = std::max(0.0, d);
          lo = std::max(lo, height - band - apron * out);
          hi = std::min(hi, height + band + bank * out * (1 + out / bankFree));
          hold = std::max(hold, 1.0 - Smooth(0, 9, float(d)));
          near = std::max(near, 1.0 - Smooth(0, float(reach), float(d)));
        };
        for (auto& l : levels) {
          const double u = ((ex - l.x) * std::cos(l.turn) + (ez - l.z) * std::sin(l.turn)) / l.rx, v = (-(ex - l.x) * std::sin(l.turn) + (ez - l.z) * std::cos(l.turn)) / l.rz;
          ask((std::sqrt(u * u + v * v) - 1) * std::min(l.rx, l.rz), l.h, levelBand, 60);
        }
        for (auto& r : ways) {
          const double d = r.Near(ex, ez, &h, &w) - w / 2;
          ask(d, h, wayBand, 30);
        }
        want *= 1 - 0.6 * near;  // no wall of rock right beside a base
        bool sea = false;
        const double sx = bx + shore * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, 52, 3, 5, 41, 5); }),
                     sz = bz + shore * turn.Odd(x, z, [&](double x, double z) { return fbm(x, z, 52, -8, 21, 42, 5); });
        for (auto& p : seas) sea = sea || InPolygon(p, sx, sz);
        for (auto& p : isles) sea = sea && !InPolygon(p, sx, sz);
        sea = sea && want < capes && hold <= 0;
        land->sea.at(i, j) = sea;
        land->aim.at(i, j) = sea ? 0 : float(std::max(0.5, contrast > 0 ? want * std::pow(std::max(want, 1.0) / contrastAt, contrast) : want));
        land->least.at(i, j) = float(lo);
        land->most.at(i, j) = float(hi);
        land->holding.at(i, j) = float(hold);
      }
  });
  if (const double beach = s.Num("shore_rise", 0.16); beach > 0) {  // ground kept for armies comes down to the sea as a beach, not as a step
    Grid<uint8_t> dry(a);
    for (size_t i = 0; i < a.size(); i++) dry.v[i] = !land->sea.v[i];
    const Field d = DistanceInside(dry);
    for (size_t i = 0; i < a.size(); i++) {
      const float line = land->water + 0.2f + float(beach) * d.v[i];
      if (land->least.v[i] > line) land->least.v[i] = Mix(line, land->least.v[i], land->holding.v[i]);
    }
  }
  Even(land->turn, &land->least);  // (what the steps hold on to, exactly the same on both sides)
  Even(land->turn, &land->most);
  Even(land->turn, &land->holding);
  land->rock = land->aim;
  land->soil = Field(a);
  land->flow = Field(a);
  land->wear = Field(a);
  land->drop = Field(a);
  land->stream = Field(a);
}

// Some of the places, spread over all of them.
static void Tell(std::string* where, const char* what, double x, double z, double by) {
  if (!where || where->size() > 700) return;
  char t[80];
  std::snprintf(t, sizeof t, " %s %.0f,%.0f by %.2f;", what, x, z, by);
  *where += t;
}

size_t Land::Disputed(float* most_, std::string* where) const {
  size_t n = 0;
  float worst = 0;
  for (size_t i = 0; i < holding.v.size(); i++)
    if (const float by = least.v[i] - most.v[i]; holding.v[i] >= 1 && by > 0.2f && (worst = std::max(worst, by), n++ % 40 == 0)) Tell(where, "asked for at two heights", a.X(int(i % a.nx)), a.Z(int(i / a.nx)), by);
  if (most_) *most_ = worst;
  return n;
}

size_t Land::NotAsked(const std::vector<float>& heights, double x0, double z0, int cells, size_t* looked, Fords* fords, std::string* where) const {
  size_t n = 0;
  if (looked) *looked = 0;
  if (holding.v.empty()) return n;
  for (int z = 0; z <= cells; z++)
    for (int x = 0; x <= cells; x++) {
      const double u = (x0 + x - a.x0) / a.cell, v = (z0 + z - a.z0) / a.cell;
      const int i = int(std::lround(u)), j = int(std::lround(v));
      if (std::fabs(u - i) > 1e-6 || std::fabs(v - j) > 1e-6 || i < 0 || j < 0 || i >= a.nx || j >= a.nz) continue;  // (between the land's points)
      const size_t q = size_t(j) * a.nx + i;
      if (holding.v[q] < 1) continue;
      if (looked) ++*looked;
      const float h = heights[size_t(z) * (cells + 1) + x], by = h - Keep(q, h);
      if (std::fabs(by) <= 0.1f) continue;
      if (!dug.v.empty() && std::fabs(by) <= dug.v[q] + 0.02f) {
        if (fords) fords->points++, fords->deepest = std::max(fords->deepest, std::fabs(by));
        continue;
      }
      if (n++ % 40 == 0) Tell(where, "point", x0 + x, z0 + z, by);
    }
  return n;
}

size_t Land::TooSteep(std::string* where) const {
  size_t n = 0;
  if (holding.v.empty()) return n;
  const Field g = Ground();
  const float most_ = float(0.75 * a.cell);
  for (int j = 0; j + 1 < a.nz; j++)
    for (int i = 0; i + 1 < a.nx; i++) {
      const size_t q = size_t(j) * a.nx + i, c[4] = {q, q + 1, q + a.nx, q + a.nx + 1};
      float lo = 1e9f, hi = -1e9f;
      bool ours = true;
      for (size_t k : c) lo = std::min(lo, g.v[k]), hi = std::max(hi, g.v[k]), ours = ours && holding.v[k] >= 1;
      if (ours && hi - lo > most_ && n++ % 12 == 0) Tell(where, "square", a.X(i), a.Z(j), hi - lo);
    }
  return n;
}

size_t Land::KeepAll() {
  size_t moved = 0;
  for (size_t i = 0; i < rock.v.size(); i++) {
    if (sea.v[i]) continue;
    const float h = rock.v[i] + soil.v[i], by = Keep(i, h) - h;
    if (by == 0 || (h + by < water && holding.v[i] <= 0)) continue;  // (drowned land that would not come up stays as the waves left it)
    if (holding.v[i] >= 1) { moved += std::fabs(by) > 0.1f; broughtBy = std::max(broughtBy, std::fabs(by)); }
    const float s = std::max(0.0f, soil.v[i] + by);
    rock.v[i] = h + by - s;
    soil.v[i] = s;
  }
  brought += moved;
  return moved;
}

Field Land::Ground() const {
  Field g = rock;
  for (size_t i = 0; i < g.v.size(); i++) g.v[i] += soil.v[i];
  return g;
}

void Beds::Read(const Json* j, uint32_t s, const Turn& t) {
  seed = s;
  turn = t;
  on = j && j->Flag("on", true);
  if (!j) return;
  if (const Json* l = j->Find("beds"))
    for (auto& b : l->list) {
      auto n = b.Numbers();
      if (n.size() != 2) throw std::runtime_error("settings: a bed is [thickness, hardness 0..1]");
      if (!(n[0] > 0)) throw std::runtime_error("settings: a bed needs a thickness over 0");
      beds.push_back({float(n[0]), float(n[1])});
      total += float(n[0]);
    }
  if (on && beds.empty()) throw std::runtime_error("settings: layers are on but there are no beds");
  dipX = j->Num("dip_x", 0); dipZ = j->Num("dip_z", 0);
  fold = j->Num("fold", 0); foldWidth = j->In("fold_width", 300, 1, 1e6);
  soft = float(j->Num("soft", 0.5));
  fine = float(j->Num("fine", 0.3)); fineThick = j->In("fine_thick", 1.6, 0.05, 1000);
  if (const Json* l = j->Find("faults"))
    for (auto& f : l->list) {
      auto n = f.Numbers();
      if (n.size() != 4) throw std::runtime_error("settings: a fault is [x, z, direction in degrees, how far it moved]");
      faults.push_back({n[0], n[1], std::sin(n[2] * 0.017453293), std::cos(n[2] * 0.017453293), n[3]});
      if (turn.on) {
        Fault o = faults.back();
        o.x = 2 * turn.x - o.x; o.z = 2 * turn.z - o.z; o.nx = -o.nx; o.nz = -o.nz;
        faults.push_back(o);
      }
    }
  middle = j->Num("middle", 60);
}
double Beds::Offset(double x, double z) const {
  double s = 0;
  if (turn.on) {  // bent over the middle, so that both halves have the same beds
    const double d = (x - turn.x) * dipX + (z - turn.z) * dipZ, slope = std::hypot(dipX, dipZ);
    const double own = d, both = std::sqrt(d * d + slope * slope * middle * middle);
    s = Mix(float(both), float(own), turn.Free(x, z));
  } else {
    s = dipX * x + dipZ * z;
  }
  if (fold > 0) s += fold * turn.Even(x, z, [&](double x, double z) { return Fbm(x / foldWidth, z / foldWidth, seed + 51, 2); });
  for (auto& f : faults) {
    double side = (x - f.x) * f.nx + (z - f.z) * f.nz + 6 * turn.Even(x, z, [&](double x, double z) { return Noise(x / 40, z / 40, seed + 52); });
    s += f.move * Smooth(-0.7f, 0.7f, float(side));
  }
  return s;
}
int Beds::Bed(double x, double z, double y, float* through) const {
  if (beds.empty()) { if (through) *through = 0.5f; return 0; }
  double s = Stack(x, z, y);
  for (size_t i = 0; i < beds.size(); i++) {
    if (s < beds[i].thick || i + 1 == beds.size()) { if (through) *through = float(s / beds[i].thick); return int(i); }
    s -= beds[i].thick;
  }
  return 0;
}
float Beds::HardAt(double s) const {
  // Every bed is itself made of thin ones, a little harder and softer.
  const float ends = float(std::min(1.0, 2 * std::min(s, total - s)));  // the stack begins again without a step
  const float thin = fine > 0 ? ends * fine * (Noise(s / fineThick, 0.37, seed + 55) + 0.6f * Noise(s / (fineThick * 2.7), 7.7, seed + 56)) : 0;
  const int n = int(beds.size());
  for (int i = 0; i < n; i++) {
    if (s < beds[i].thick || i + 1 == n) {
      float h = beds[i].hard, from = float(s), left = beds[i].thick - float(s);
      if (from < soft) h = Mix(beds[(i + n - 1) % n].hard, h, 0.5f + 0.5f * from / soft);
      else if (left < soft) h = Mix(beds[(i + 1) % n].hard, h, 0.5f + 0.5f * left / soft);
      return Clamp01(h + thin);
    }
    s -= beds[i].thick;
  }
  return 0.5f;
}

}  // namespace terrain
