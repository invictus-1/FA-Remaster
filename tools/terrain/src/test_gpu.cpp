// "terrain test settings.json [--threads n] [--dxc path] [--only same,twice,lost,lake,heap,beds,race] [--times]": the card against the
// processor, and what must hold for both. Each test is run once more with a planted fault and has to fail then. Ends with 1 when
// a test fails, or when a planted fault passes.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "gpu.h"

namespace terrain {
namespace {

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Differ { double most = 0, mean = 0; };
Differ Compare(const Field& a, const Field& b) {
  Differ d;
  for (size_t i = 0; i < a.v.size(); i++) { const double e = std::fabs(double(a.v[i]) - b.v[i]); d.most = std::max(d.most, e); d.mean += e; }
  d.mean /= double(a.v.size());
  return d;
}
bool Same(const Land& a, const Land& b) {
  const size_t n = a.rock.v.size() * 4;
  return !std::memcmp(a.rock.v.data(), b.rock.v.data(), n) && !std::memcmp(a.soil.v.data(), b.soil.v.data(), n) && !std::memcmp(a.stream.v.data(), b.stream.v.data(), n);
}
double Sum(const Field& f) { double s = 0; for (float v : f.v) s += v; return s; }

Json With(const Json& base, std::initializer_list<std::pair<const char*, double>> words) {
  Json j = base;
  j.kind = Json::kObject;
  auto set = [&](const char* name, Json v) {
    for (auto& f : j.fields) if (f.first == name) { f.second = v; return; }
    j.fields.emplace_back(name, v);
  };
  for (auto& w : words) { Json v; v.kind = Json::kNumber; v.number = w.second; set(w.first, v); }
  return j;
}

Land Plain(int n, double cell) {
  Land l;
  l.a = {0, 0, cell, n, n};
  l.water = -1000;
  for (Field* f : {&l.rock, &l.soil, &l.aim, &l.holding, &l.flow, &l.wear, &l.drop, &l.stream}) *f = Field(l.a);
  l.least = Field(l.a, -1e9f); l.most = Field(l.a, 1e9f);
  l.sea = Grid<uint8_t>(l.a);
  return l;
}

struct Tester {
  Gpu& gpu;
  const Json& root;
  uint32_t seed;
  int bad = 0;
  static const Json& Nothing() { static const Json none = [] { Json j; j.kind = Json::kObject; return j; }(); return none; }
  const Json& Part(const char* n) const { const Json* j = root.Find(n); return j ? *j : Nothing(); }

  // `test` prints its numbers and says whether they are good. Then the same with `from` changed to `to` in the card's programs.
  template <class F>
  void Try(const char* name, const char* from, const char* to, const F& test) {
    const bool good = test();
    std::printf("  %-4s %s\n", good ? "ok" : "BAD", name);
    if (!good) bad++;
    if (!from) return;
    gpu.faultFrom = from; gpu.faultTo = to; gpu.faults = 0;
    std::printf("  planted: \"%s\" -> \"%s\"\n", from, to);
    const bool passed = test();
    gpu.faultFrom.clear();
    if (!gpu.faults) { std::printf("  BAD  the fault was not planted\n"); bad++; }
    else if (passed) { std::printf("  BAD  the planted fault was not noticed\n"); bad++; }
    else std::printf("  ok   the planted fault was noticed\n");
    std::fflush(stdout);
  }

  void SameAsProcessor(const Land& land) {
    std::printf("\nCARD AGAINST PROCESSOR, %d x %d, cell %.2f, beds %s. World units.\n", land.a.nx, land.a.nz, land.a.cell, land.beds.on ? "on" : "off");
    // How far two processor runs drift apart when every tenth height begins one last digit higher: what rounding alone does.
    Land nudged = land;
    for (size_t i = 0; i < nudged.rock.v.size(); i++) if (Hash(int(i), 0, 99) % 10 == 0) nudged.rock.v[i] = std::nextafter(nudged.rock.v[i], 1e9f);
    std::vector<Land> reference, control;
    std::vector<WaterState> referenceWater, controlWater;
    const int counts[4] = {1, 10, 100, int(Part("moving_water").Num("steps", 400))};
    for (int n : counts) {
      for (int c = 0; c < 2; c++) {
        Land l = c ? nudged : land;
        WaterState w;
        RunWater(With(Part("moving_water"), {{"steps", double(n)}}), seed, &l, &w);
        (c ? control : reference).push_back(std::move(l));
        (c ? controlWater : referenceWater).push_back(std::move(w));
      }
    }
    Try("moving water: the card stays as near to the processor as the processor to itself after a nudge of one last digit", "* takeSoil * dt", "* takeSoil * 1.001f * dt", [&] {
      bool good = true;
      std::printf("  %5s | %-23s | %-23s | %-23s | %-23s || %s\n", "steps", "rock  largest, mean", "soil", "water", "carried", "control: rock, soil, water");
      for (int c = 0; c < 4; c++) {
        Land l = land;
        WaterState w;
        RunWater(gpu, With(Part("moving_water"), {{"steps", double(counts[c])}}), seed, &l, &w);
        const Differ r = Compare(l.rock, reference[c].rock), s = Compare(l.soil, reference[c].soil), d = Compare(w.depth, referenceWater[c].depth), k = Compare(w.carried, referenceWater[c].carried);
        const Differ r1 = Compare(control[c].rock, reference[c].rock), s1 = Compare(control[c].soil, reference[c].soil), d1 = Compare(controlWater[c].depth, referenceWater[c].depth);
        std::printf("  %5d | %10.2e %10.2e   | %10.2e %10.2e   | %10.2e %10.2e   | %10.2e %10.2e   || %.1e %.1e, %.1e %.1e, %.1e %.1e\n", counts[c], r.most, r.mean, s.most, s.mean, d.most, d.mean, k.most, k.mean, r1.most, r1.mean, s1.most, s1.mean, d1.most, d1.mean);
        // (twice the control's mean: rounding differs at every point and step, the control began with one nudge)
        good = good && r.mean <= 2 * r1.mean + 1e-7 && s.mean <= 2 * s1.mean + 1e-7 && d.mean <= 2 * d1.mean + 1e-7;
        // While the two still run side by side the largest difference counts too: calm land shows a small fault there first.
        if (c < 3) good = good && r.most <= 2 * r1.most + 1e-6 && s.most <= 2 * s1.most + 1e-6 && d.most <= 2 * d1.most + 1e-6;
      }
      return good;
    });
    // A fair map's rain falls the same at the turned place.
    Land fair = land;
    fair.turn.on = true;
    fair.turn.x = 0.5 * (land.a.X(0) + land.a.X(land.a.nx - 1)); fair.turn.z = 0.5 * (land.a.Z(0) + land.a.Z(land.a.nz - 1));
    const Json ten = With(Part("moving_water"), {{"steps", 10}});
    Land fairReference = fair;
    WaterState fairWater;
    RunWater(ten, seed, &fairReference, &fairWater);
    Try("a fair map (rain the same at the turned place), 10 steps: water within 0.00001 of the processor", "int(nx) - 1 - i", "int(nx) - i", [&] {
      Land l = fair;
      WaterState w;
      RunWater(gpu, ten, seed, &l, &w);
      const Differ d = Compare(w.depth, fairWater.depth), r = Compare(l.rock, fairReference.rock);
      std::printf("  water %.2e largest, %.2e mean; rock %.2e, %.2e\n", d.most, d.mean, r.most, r.mean);
      return d.most < 1e-5 && r.most < 1e-5;
    });
    std::vector<Land> slid;
    const int rounds[3] = {1, 10, int(Part("gravity").Num("rounds", 60))};
    for (int n : rounds) { slid.push_back(land); Slide(With(Part("gravity"), {{"rounds", double(n)}}), &slid.back()); }
    Try("gravity: within 0.001 of the processor", "over * 0.12f", "over * 0.121f", [&] {
      bool good = true;
      for (int c = 0; c < 3; c++) {
        Land l = land;
        Slide(gpu, With(Part("gravity"), {{"rounds", double(rounds[c])}}), &l);
        const Differ r = Compare(l.rock, slid[c].rock), s = Compare(l.soil, slid[c].soil);
        std::printf("  %5d rounds: rock %.2e largest, %.2e mean; soil %.2e, %.2e\n", rounds[c], r.most, r.mean, s.most, s.mean);
        good = good && r.most < 1e-3 && s.most < 1e-3;
      }
      return good;
    });
  }

  void Table(const Land& land) {
    std::printf("\nTHE BEDS' TABLE against Beds::Hard, at every point's height and 0.37 below\n");
    for (double shift : {0.0, 0.05}) {
      const BedTable t(land.beds, land.a, [](float h) { return h; });
      double most = 0, sum = 0;
      for (int j = 0; j < land.a.nz; j++)
        for (int i = 0; i < land.a.nx; i++)
          for (int k = 0; k < 2; k++) {
            const size_t q = size_t(j) * land.a.nx + i;
            const float h = land.rock.v[q] - 0.37f * k;
            const double e = std::fabs(t.Read(q, float(h + shift)) - land.beds.Hard(land.a.X(i), land.a.Z(j), h));
            most = std::max(most, e);
            sum += e / (2.0 * land.a.size());
          }
      const bool good = most < 2e-3;
      std::printf("  hardness differs by %.1e at most, %.1e in the mean%s\n", most, sum, shift > 0 ? "  (planted: the table read 0.05 units too high)" : "");
      if (shift == 0 ? !good : good) bad++;
      std::printf("  %s\n", shift == 0 ? (good ? "ok" : "BAD") : (good ? "BAD  the planted fault was not noticed" : "ok   the planted fault was noticed"));
    }
  }

  void Twice(const Land& land) {
    std::printf("\nNINE TIMES ON THE SAME CARD\n");
    Try("water and gravity: the same bytes, whatever the portions' size", "rock2[q] = r;\n  soil2[q] = l;", "rock2[q] = rock[q] = r;\n  soil2[q] = soil[q] = l;", [&] {
      // Nine times, with other portions each time: a race may come out the same once or twice by luck.
      static const double share[9] = {1, 0.31, 0.7, 0.13, 1, 0.5, 0.21, 0.85, 0.4};
      Land first;
      int other = 0;
      const int runs = gpu.faultFrom.empty() ? 9 : 100;  // (with the planted race: until it shows, it is luck when)
      const double portion = gpu.portion;
      int k = 0;
      for (; k < runs && !(runs > 9 && other); k++) {
        gpu.portion = portion * share[k % 9];
        WaterState w;
        Land l = land;
        RunWater(gpu, With(Part("moving_water"), {}), seed, &l, &w);
        Slide(gpu, Part("gravity"), &l);
        if (k) other += !Same(first, l); else first = std::move(l);
      }
      gpu.portion = portion;
      std::printf("  %d repeats, %d of them different\n", k - 1, other);
      return !other;
    });
  }

  // Ground carved = ground laid down + what the water carries at the end above ground that is held (that is dropped) .
  bool Balance(const char* who, const Land& before, const Land& after, const WaterState& w) {
    double change = 0, moved = 0, rockGone = 0, gone = 0;
    for (size_t i = 0; i < before.a.size(); i++) {
      const double r = double(after.rock.v[i]) - before.rock.v[i], s = double(after.soil.v[i]) - before.soil.v[i];
      change += r + s; moved += 0.5 * std::fabs(r + s); rockGone -= r;
      gone += double(w.carried.v[i]) * before.holding.v[i];
    }
    const double wrong = change + gone;
    std::printf("  %-22s rock carved %.4f, ground moved %.4f; still carried over held ground (dropped) %.5f; unaccounted %+.6f = %.4f %% of what moved\n", who, rockGone, moved, gone, wrong, 100 * wrong / std::max(1e-9, moved));
    return std::fabs(wrong) < 1e-3 * moved;
  }
  void NothingLost(const Land& land) {
    std::printf("\nNOTHING LOST. Sums over all points of heights, in double (times the cell's area: volume).\n");
    {
      Land l = land;
      WaterState w;
      RunWater(With(Part("moving_water"), {}), seed, &l, &w);
      if (!Balance("processor", land, l, w)) { std::printf("  BAD\n"); bad++; }
    }
    Try("moving water loses less than 0.1 % of what it moves", "c += loose + solid;", "c += loose + 0.98f * solid;", [&] {
      Land l = land;
      WaterState w;
      RunWater(gpu, With(Part("moving_water"), {}), seed, &l, &w);
      return Balance("card", land, l, w);
    });
    {  // where the small gain comes from: a height of 100 cannot give less than its last digit, 0.0000076
      gpu.faultFrom = "r -= solid;\n    c += loose + solid;"; gpu.faultTo = "r -= solid; c += h - (r + l);"; gpu.faults = 0;
      Land l = land;
      WaterState w;
      RunWater(gpu, With(Part("moving_water"), {}), seed, &l, &w);
      gpu.faultFrom.clear();
      std::printf("  for information, carving that hands over only what the rounded heights really lost (%d change):\n", gpu.faults);
      Balance("card", land, l, w);
    }
    const double lost = Part("gravity").Num("lost", 0.35);
    auto slid = [&](const char* who, const Land& l) {
      const double rock = Sum(land.rock) - Sum(l.rock), soil = Sum(l.soil) - Sum(land.soil), wrong = soil - (1 - lost) * rock;
      std::printf("  %-22s rock broken off %.4f, of it %.2f meant to be lost as dust; unaccounted %+.6f = %.4f %%\n", who, rock, lost, wrong, 100 * wrong / std::max(1e-9, rock));
      return std::fabs(wrong) < 1e-3 * rock;
    };
    { Land l = land; Slide(Part("gravity"), &l); if (!slid("processor", l)) { std::printf("  BAD\n"); bad++; } }
    Try("gravity loses less than 0.1 % of what breaks off", "gives[q] = min(sum, have);", "gives[q] = sum;", [&] { Land l = land; Slide(gpu, Part("gravity"), &l); return slid("card", l); });
  }

  void Lake() {
    std::printf("\nA LAKE, 129 x 129, a bumpy basin, no rain, no drying, nothing carried: filled to one level (400 steps), and pushed up at one side by 1 (4000 steps)\n");
    Land land = Plain(129, 1);
    WaterState full;
    full.depth = Field(land.a);
    for (int j = 0; j < 129; j++)
      for (int i = 0; i < 129; i++) {
        const float r = std::hypot(float(i - 64), float(j - 64)), h = 10 + 0.004f * r * r + 1.5f * Noise(i / 9.0, j / 9.0, 5);
        land.rock.at(i, j) = h; land.soil.at(i, j) = 0.5f;
        full.depth.at(i, j) = std::max(0.0f, 18 - land.rock.at(i, j) - 0.5f);
      }
    const Json s = With(Nothing(), {{"rain", 0}, {"dry", 0}, {"carry", 0}, {"steps", 400}}), longer = With(s, {{"steps", 4000}});
    WaterState pushed = full;
    for (int j = 0; j < 129; j++) for (int i = 0; i < 129; i++) if (full.depth.at(i, j) > 0) pushed.depth.at(i, j) = std::max(0.0f, full.depth.at(i, j) + (i - 64) / 64.0f);
    auto level = [&](const char* who, const Land& l, const WaterState& begin, const WaterState& w) {
      double off = 0, ground = 0, volume = 0, mean = 0;
      int wet = 0;
      auto top = [&](size_t i) { return double(l.rock.v[i]) + l.soil.v[i] + w.depth.v[i]; };
      for (size_t i = 0; i < l.a.size(); i++) if (full.depth.v[i] > 0.5f) { mean += top(i); wet++; }
      mean /= wet;
      for (size_t i = 0; i < l.a.size(); i++) {
        if (full.depth.v[i] > 0.5f) off = std::max(off, std::fabs(top(i) - mean));
        ground = std::max(ground, std::fabs(double(l.rock.v[i]) + l.soil.v[i] - land.rock.v[i] - land.soil.v[i]));
        volume += double(w.depth.v[i]) - begin.depth.v[i];
      }
      std::printf("  %-10s surface at %.4f, off its level by %.1e at most; ground changed by %.1e at most, water lost %.1e of %.1f\n", who, mean, off, ground, -volume, Sum(begin.depth));
      return off < 1e-3 && ground < 1e-3;
    };
    for (bool push : {false, true}) { const WaterState& b = push ? pushed : full; Land l = land; WaterState w = b; RunWater(push ? longer : s, seed, &l, &w); if (!level("processor", l, b, w)) { std::printf("  BAD\n"); bad++; } }
    Try("stays level, and becomes level again, within 0.001", "- soil[o] - d[o]));", "- soil[o] - 0.99f * d[o]));", [&] {
      bool good = true;
      for (bool push : {false, true}) { const WaterState& b = push ? pushed : full; Land l = land; WaterState w = b; RunWater(gpu, push ? longer : s, seed, &l, &w); good = level("card", l, b, w) && good; }
      return good;
    });
  }

  void Heap() {
    std::printf("\nA SAND HEAP, 129 x 129, a cone of loose ground at 1.5 rise over run on flat rock, 8000 rounds, resting slope 0.66\n");
    Land land = Plain(129, 1);
    for (int j = 0; j < 129; j++) for (int i = 0; i < 129; i++) land.soil.at(i, j) = std::max(0.0f, 40 - 1.5f * std::hypot(float(i - 64), float(j - 64)));
    const Json s = With(Nothing(), {{"rounds", 8000}});
    auto rests = [&](const char* who, const Land& l) {
      double most = 0, flank = 0;
      int n = 0;
      for (int j = 1; j < 128; j++)
        for (int i = 1; i < 128; i++) {
          const float h = l.soil.at(i, j), r = std::hypot(float(i - 64), float(j - 64));
          if (h <= 0.01f) continue;
          double steepest = 0;
          for (int v = -1; v <= 1; v++) for (int u = -1; u <= 1; u++) if (u || v) steepest = std::max(steepest, (h - l.soil.at(i + u, j + v)) / std::hypot(double(u), double(v)));
          most = std::max(most, steepest);
          if (r > 8 && h > 3) { flank += steepest; n++; }
        }
      flank /= std::max(1, n);
      const double lost = Sum(land.soil) - Sum(l.soil);
      std::printf("  %-10s steepest %.4f, flank's mean %.4f, soil lost %.2e of %.1f, highest %.2f\n", who, most, flank, lost, Sum(land.soil), double(l.soil.at(64, 64)));
      return most < 0.66 * 1.02 && flank > 0.66 * 0.95 && std::fabs(lost) < 1e-3 * Sum(land.soil);
    };
    { Land l = land; Slide(s, &l); if (!rests("processor", l)) { std::printf("  BAD\n"); bad++; } }
    Try("ends at its resting slope (2 %), nothing lost", "return (k & 1) ? slant : cell;", "return 0.9f * ((k & 1) ? slant : cell);", [&] { Land l = land; Slide(gpu, s, &l); return rests("card", l); });
  }

  // The processor with several threads, four times; and a fair map is the same turned round, to the last digit but the sum's.
  void Race(const Land& land) {
    std::printf("\nTHE PROCESSOR FOUR TIMES, %d threads (moving water)\n", Threads());
    Land l[4] = {land, land, land, land};
    for (Land& k : l) RunWater(With(Part("moving_water"), {}), seed, &k);
    int same = 0;
    for (int k = 1; k < 4; k++) same += Same(l[0], l[k]);
    std::printf("  %d of 3 repeats the same bytes\n  %s\n", same, same == 3 ? "ok" : "BAD");
    if (same != 3) bad++;
  }

  void Times(const Land& small, const Area& area) {
    std::printf("\nTIMES of 400 steps of moving water and 40 rounds of gravity; processor with 8 threads. Fewer steps scaled up where it says so.\n");
    std::printf("  %-12s | %-28s | %-28s | %s\n", "points", "water: processor, card", "gravity: processor, card", "card: its own clock (water, gravity), longest portion");
    for (int n : {705, 1409, 3073}) {
      Area a = area;
      a.cell = area.cell * (area.nx - 1) / (n - 1); a.nx = a.nz = n;
      Land l;
      l.a = a; l.water = small.water; l.beds = small.beds;
      l.rock = Resample(small.rock, a); l.soil = Resample(small.soil, a); l.holding = Resample(small.holding, a);
      for (auto& v : l.soil.v) v = std::max(0.0f, v);
      for (auto& v : l.holding.v) v = Clamp01(v);
      for (Field* f : {&l.wear, &l.drop, &l.stream}) *f = Field(a);
      const int steps = n == 705 ? 60 : n == 1409 ? 24 : 8, rounds = n == 705 ? 40 : n == 1409 ? 12 : 4;
      double t[4], own[2];
      SetThreads(8);
      // (two lengths, so that what is done once, such as the table, is not multiplied)
      auto line = [&](int some, int all, auto run) { double u = Now(); run(some / 4); double v = Now(); run(some); double w = Now(); const double each = ((w - v) - (v - u)) / (some - some / 4); return (v - u) + each * (all - some / 4); };
      t[0] = line(steps, 400, [&](int k) { Land c = l; RunWater(With(Nothing(), {{"steps", double(k)}}), seed, &c); });
      t[2] = line(rounds, 40, [&](int k) { Land c = l; Slide(With(Nothing(), {{"rounds", double(k)}}), &c); });
      SetThreads(3);
      gpu.longest = 0;
      for (int k = 0; k < 2; k++) {
        Land c = l;
        WaterState w;
        gpu.worked = 0;
        const double u = Now();
        if (k) Slide(gpu, With(Nothing(), {{"rounds", 40}}), &c); else RunWater(gpu, With(Nothing(), {{"steps", 400}}), seed, &c, &w);
        t[k * 2 + 1] = Now() - u;
        own[k] = gpu.worked;
      }
      std::printf("  %5d x %4d | %7.1f s%s  %7.2f s | %7.1f s%s  %7.2f s | %.0f ms, %.0f ms, %.1f ms\n", n, n, t[0], " (scaled)", t[1], t[2], rounds == 40 ? "         " : " (scaled)", t[3], own[0], own[1], gpu.longest);
      std::fflush(stdout);
    }
  }
};
}  // namespace

int TestGpu(int argc, char** argv) {
  if (argc < 3) throw std::runtime_error("terrain test settings.json");
  std::ifstream in(argv[2], std::ios::binary);
  if (!in) throw std::runtime_error(std::string("cannot open ") + argv[2]);
  std::stringstream text;
  text << in.rdbuf();
  const Json root = Json::Parse(text.str());
  std::string dxc, only, why;
  bool times = false;
  for (int i = 3; i < argc; i++) {
    const std::string o = argv[i];
    if (o == "--times") { times = true; continue; }
    if (i + 1 >= argc) throw std::runtime_error(o + " needs a value");
    if (o == "--threads") SetThreads(std::atoi(argv[++i]));
    else if (o == "--dxc") dxc = argv[++i];
    else if (o == "--only") only = argv[++i];
    else throw std::runtime_error("unknown: " + o);
  }
  auto gpu = Gpu::Open(dxc, &why);
  if (!gpu) { std::printf("no test of the card: %s\n", why.c_str()); return 1; }
  std::printf("card: %s\n", gpu->card.c_str());
  const uint32_t seed = uint32_t(root.In("seed", 1, 0, 4294967295.0));
  // The map's corner of the settings: a mountain, a base, a way and a coast, 257 x 257 (for the times: all its land).
  const Area area = times ? Area{640, -320, 1, 705, 705} : Area{768, 64, 1, 257, 257};
  Land land;
  land.water = float(root.Num("water", 17.5));
  land.beds.Read(root.Find("layers"), seed, land.turn);
  // (with the land around it, where the settings have one: the sea may lie outside this window)
  Land beyond;
  Area wide;
  const Json* outside = root.Find("around");
  if (outside) wide = Area{outside->Num("x0", -1024), outside->Num("z0", -1024), outside->Num("cell", 2), 0, 0};
  if (outside) wide.nx = int((outside->Num("x1", 2048) - wide.x0) / wide.cell) + 1, wide.nz = int((outside->Num("z1", 2048) - wide.z0) / wide.cell) + 1;
  CutRivers(root, area, outside ? &wide : nullptr, seed, &land, outside ? &beyond : nullptr);
  Tester t{*gpu, root, seed};
  auto wanted = [&](const char* n) { return !times && (only.empty() || only.find(n) != std::string::npos); };
  if (times) t.Times(land, area);
  if (wanted("beds")) t.Table(land);
  if (wanted("same")) t.SameAsProcessor(land);
  if (wanted("twice")) t.Twice(land);
  if (wanted("lost")) t.NothingLost(land);
  if (wanted("lake")) t.Lake();
  if (wanted("heap")) t.Heap();
  if (wanted("race")) t.Race(land);
  std::printf("\n%s; card busy %.0f ms in %d portions, the longest %.1f ms\n", t.bad ? "NOT GOOD" : "all good", gpu->worked, gpu->portions, gpu->longest);
  return t.bad ? 1 : 0;
}

}  // namespace terrain
