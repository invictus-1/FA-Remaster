// Checks of every step on a small land, each with a fault put in on purpose that it must find. Prints a line a check; exit 1 when one fails.
#include <cstdio>
#include <cstring>

#include "../src/land.h"

using namespace terrain;

static int bad = 0;
static void Say(const char* what, bool ok, const std::string& more = "") {
  std::printf("%-5s %s%s%s\n", ok ? "ok" : "FAIL", what, more.empty() ? "" : ": ", more.c_str());
  bad += !ok;
}
static std::string N(double v) { char t[40]; std::snprintf(t, sizeof t, "%.5g", v); return t; }

static const char* kSettings = R"({
  "fair": {"x": 64, "z": 64, "half": 64, "let": 40},
  "layers": {"on": true, "beds": [[5,0.3],[3,0.95],[4,0.5]], "dip_x": 0.05, "fold": 5, "fold_width": 90},
  "shape": {"low": 10, "sea": [[-60,46, 36,50, 36,80, -60,84]], "ridges": [[[20,-20,60,60],[40,20,50,50]], [[110,-30,60,60],[120,10,40,40]]], "levels": [[84,34,24,12,10,0]]},
  "rivers": {"top": 60, "cells": [4, 2, 1], "steps": [30, 12, 6], "bed_deep": 0, "floor_from": 400},
  "gravity": {"rounds": 25}, "crags": {}, "moving_water": {"steps": 60}, "gravity_after": {"rounds": 8}, "coast": {}, "ground": {},
  "streams": {"from": 500, "wide": 0.05, "shortest": 12}
})";

struct Made { Land land; Maps maps; std::vector<River> rivers; };
static const Area kArea = {-32, -32, 1, 193, 193};

static uint64_t Print(const Land& l) {  // a number for the whole state
  uint64_t h = 1469598103934665603ull;
  for (const Field* f : {&l.rock, &l.soil, &l.flow, &l.stream})
    for (float v : f->v) { uint32_t b; std::memcpy(&b, &v, 4); h = (h ^ b) * 1099511628211ull; }
  return h;
}
static Made Make(const Json& root, uint32_t seed, std::vector<uint64_t>* after = nullptr) {
  auto done = [&](const Land& l) { if (after) after->push_back(Print(l)); };
  Made m;
  auto part = [&](const char* n) -> const Json& { return *root.Find(n); };
  const Json& f = part("fair");
  m.land.turn = {true, f.Num("x", 0), f.Num("z", 0), f.Num("half", 0), f.Num("let", 0)};
  m.land.beds.Read(root.Find("layers"), seed, m.land.turn);
  CutRivers(root, kArea, nullptr, seed, &m.land, nullptr); done(m.land);
  Slide(part("gravity"), &m.land); done(m.land);
  Crags(part("crags"), seed, &m.land); done(m.land);
  RunWater(part("moving_water"), seed, &m.land); done(m.land);
  Slide(part("gravity_after"), &m.land);
  ShapeCoast(part("coast"), seed, &m.land); done(m.land);
  m.land.KeepAll();
  m.rivers = FindRivers(part("streams"), seed, m.land, nullptr);
  DigRivers(part("streams"), m.rivers, &m.land); done(m.land);
  MakeMaps(part("ground"), seed, m.land, &m.maps);
  return m;
}
static bool Same(const Field& a, const Field& b) { return a.v.size() == b.v.size() && !std::memcmp(a.v.data(), b.v.data(), a.v.size() * 4); }

// The most two turned places differ, on the map.
static double Unfair(const Field& g, const Turn& t) {
  double most = 0;
  for (double z = t.z - t.half; z <= t.z + t.half; z++)
    for (double x = t.x - t.half; x <= t.x + t.half; x++) most = std::max(most, double(std::fabs(Sample(g, x, z) - Sample(g, 2 * t.x - x, 2 * t.z - z))));
  return most;
}
static double Total(const Land& l) { double s = 0; for (size_t i = 0; i < l.a.size(); i++) s += double(l.rock.v[i]) + l.soil.v[i]; return s; }
static double SteepestLoose(const Land& l) {
  double most = 0;
  const Field g = l.Ground();
  for (int j = 0; j < l.a.nz; j++)
    for (int i = 0; i + 1 < l.a.nx; i++) {
      const float d = g.at(i, j) - g.at(i + 1, j);
      if (l.soil.at(d > 0 ? i : i + 1, j) > 0.05f) most = std::max(most, double(std::fabs(d)) / l.a.cell);
    }
  return most;
}
// Water that rises downstream, and dry ground beside a river that lies lower than its water.
static int RiverFaults(const std::vector<River>& rivers, const Land& l) {
  int faults = 0;
  const Field g = l.Ground();
  for (auto& r : rivers)
    for (size_t i = 1; i < r.points.size(); i++) {
      const RiverPoint &p = r.points[i], &q = r.points[i - 1];
      if (p.y > q.y + 1e-3f) faults++;
      if (p.y > l.water + 0.05f && Sample(g, p.x, p.z) > p.y + 0.02f && faults++ % 8 == 0) std::printf("      no bed at %.1f, %.1f (point %zu of %zu): water %.2f, ground %.2f, half %.2f, kept %.2f\n", p.x, p.z, i, r.points.size(), double(p.y), double(Sample(g, p.x, p.z)), double(p.half), double(Sample(l.holding, p.x, p.z)));
    }
  return faults;
}
static Land Flat(float rock, float soil) {
  Land l;
  l.a = {0, 0, 1, 65, 65};
  for (Field* f : {&l.rock, &l.soil, &l.holding, &l.least, &l.most, &l.aim, &l.flow, &l.wear, &l.drop, &l.stream}) *f = Field(l.a);
  std::fill(l.rock.v.begin(), l.rock.v.end(), rock);
  std::fill(l.soil.v.begin(), l.soil.v.end(), soil);
  std::fill(l.least.v.begin(), l.least.v.end(), -1e9f);
  std::fill(l.most.v.begin(), l.most.v.end(), 1e9f);
  l.sea = Grid<uint8_t>(l.a);
  return l;
}

int main() {
  const Json root = Json::Parse(kSettings);
  SetThreads(1);
  std::vector<uint64_t> one, three;
  Made a = Make(root, 5, &one);
  SetThreads(3);
  Made b = Make(root, 5, &three);
  static const char* const steps[] = {"rivers", "gravity", "crags", "water", "coast", "streams"};
  std::string first;
  for (size_t i = 0; i < one.size() && first.empty(); i++) if (one[i] != three[i]) first = std::string("first differs after ") + steps[i];
  bool same = Same(a.land.rock, b.land.rock) && Same(a.land.soil, b.land.soil);
  for (int k = 0; k < 9; k++) same &= Same(a.maps.share[k], b.maps.share[k]);
  Say("same input, same land and maps, with 1 thread and with 3", same && first.empty(), first);
  Say("  (another seed is found to differ)", !Same(a.land.rock, Make(root, 6).land.rock));

  Field g = a.land.Ground();
  Say("the same turned half round", Unfair(g, a.land.turn) == 0, N(Unfair(g, a.land.turn)));
  g.at(40, 50) += 0.01f;
  Say("  (a point moved by 0.01 is found)", Unfair(g, a.land.turn) > 0.005);

  {
    int out = 0;
    for (size_t i = 0; i < a.land.a.size(); i++) {
      double add = 0;
      for (int k = 0; k < 9; k++) add += a.maps.share[k].v[i];
      out += std::fabs(add - 1) > 1e-3;
    }
    Say("the ground layers add up to one everywhere", out == 0, std::to_string(out) + " points");
  }
  {
    const Json off = Json::Parse(R"({"on": false})");
    Land l = a.land;
    Slide(off, &l); Crags(off, 1, &l); RunWater(off, 1, &l); ShapeCoast(off, 1, &l);
    Say("steps switched off change nothing", Same(l.rock, a.land.rock) && Same(l.soil, a.land.soil));
    Say("no rivers when switched off", FindRivers(off, 1, a.land, nullptr).empty());
  }
  {
    Land l = Flat(20, 0);
    for (int j = 0; j < 65; j++) for (int i = 0; i < 65; i++) l.soil.at(i, j) = std::max(0.0f, 24 - 2.0f * float(std::hypot(i - 32, j - 32)));
    const double before = Total(l);
    Land one = l;
    Slide(Json::Parse(R"({"rounds": 600, "rest": 0.66, "steep_soft": 9, "steep_hard": 9})"), &l);
    Slide(Json::Parse(R"({"rounds": 1, "rest": 0.66, "steep_soft": 9, "steep_hard": 9})"), &one);
    Say("a heap of loose ground comes to rest", SteepestLoose(l) < 0.70, "steepest " + N(SteepestLoose(l)) + ", rest 0.66");
    Say("  (after one round only it is found too steep)", SteepestLoose(one) > 0.70, N(SteepestLoose(one)));
    Say("  and nothing of it is lost", std::fabs(Total(l) - before) < 1e-6 * before, N(Total(l) - before) + " of " + N(before));
  }
  {
    Land l = Flat(30, 0);
    for (int j = 0; j < 65; j++) for (int i = 0; i < 65; i++) l.rock.at(i, j) = 30 + 14 * std::exp(-float((i - 32) * (i - 32) + (j - 32) * (j - 32)) / 160);
    const Land was = l;
    RunWater(Json::Parse(R"({"steps": 300, "rain": 0.03, "thin": 0})"), 1, &l);
    double moved = 0;
    for (size_t i = 0; i < l.a.size(); i++) moved += std::fabs(l.Height(i) - was.Height(i));
    Say("running water moves ground", moved > 1, N(moved) + " units");
    Say("  and neither makes nor loses any", std::fabs(Total(l) - Total(was)) < 0.01 * moved, N(Total(l) - Total(was)));
    l.rock.v[100] += float(0.02 * moved);
    Say("  (ground put in from nowhere is found)", !(std::fabs(Total(l) - Total(was)) < 0.01 * moved));
  }
  {
    size_t points = 0;
    for (auto& r : a.rivers) points += r.points.size();
    const int faults = RiverFaults(a.rivers, a.land);
    Say("rivers run downhill in their beds", !a.rivers.empty() && faults == 0, std::to_string(a.rivers.size()) + " rivers, " + std::to_string(points) + " points, " + std::to_string(faults) + " faults");
    if (!a.rivers.empty()) {
      auto r = a.rivers;
      r[0].points[r[0].points.size() / 2].y += 0.5f;
      Say("  (one point raised is found)", RiverFaults(r, a.land) > faults);
    }
  }
  {
    int out = 0, held = 0, fords = 0, tooDeep = 0;
    for (size_t i = 0; i < b.land.a.size(); i++) {
      const float h = a.land.Height(i);
      if (a.land.holding.v[i] < 1) continue;
      if (a.land.bed.v[i] > 0) { fords++; tooDeep += h < a.land.least.v[i] - 1.7f || h > a.land.most.v[i] + 1.7f; continue; }  // (a stream may cross: a shallow ford)
      held++;
      out += h < a.land.least.v[i] - 1e-3f || h > a.land.most.v[i] + 1e-3f;
    }
    Say("the players' ground is as asked", held > 100 && out == 0, std::to_string(held) + " points, " + std::to_string(out) + " out");
    Say("  and streams cross it as fords only", tooDeep == 0, std::to_string(fords) + " points, " + std::to_string(tooDeep) + " too deep");
  }
  std::printf(bad ? "%d checks FAILED\n" : "all checks ok\n", bad);
  return bad != 0;
}
