// terrain: makes land from a settings file.
//   terrain run settings.json --out folder [--threads 8] [--set rivers.top=200 ...]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

#include "decor.h"
#include "gpu.h"
#include "land.h"

using namespace terrain;
namespace fs = std::filesystem;

static double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// "rivers.top=200": changes one value of the settings, for trying things.
static void Set(Json* root, const std::string& what) {
  size_t eq = what.find('=');
  if (eq == std::string::npos) throw std::runtime_error("--set needs name=value");
  Json* j = root;
  std::stringstream path(what.substr(0, eq));
  std::string part;
  while (std::getline(path, part, '.')) {
    Json* next = nullptr;
    for (auto& f : j->fields) if (f.first == part) next = &f.second;
    if (!next) { j->kind = Json::kObject; j->fields.emplace_back(part, Json()); next = &j->fields.back().second; }
    j = next;
  }
  *j = Json::Parse(what.substr(eq + 1));
}

static int Run(int argc, char** argv) {
  if (argc < 3 || std::string(argv[1]) != "run") {
    std::puts("terrain run settings.json --out folder [--threads n] [--set part.name=value] [--cpu | --gpu] [--dxc path of dxcompiler.dll]\n"
              "terrain test settings.json    card against processor (test_gpu.cpp)");
    return 2;
  }
  std::ifstream in(argv[2], std::ios::binary);
  if (!in) throw std::runtime_error(std::string("cannot open ") + argv[2]);
  std::stringstream text;
  text << in.rdbuf();
  Json root = Json::Parse(text.str());
  std::string out = "out", dxc;
  bool card = true;
  for (int i = 3; i < argc; i++) {
    std::string o = argv[i];
    if (o == "--cpu" || o == "--gpu") { card = o == "--gpu"; continue; }
    if (i + 1 >= argc) throw std::runtime_error(o + " needs a value");
    if (o == "--out") out = argv[++i];
    else if (o == "--dxc") dxc = argv[++i];
    else if (o == "--threads") SetThreads(std::atoi(argv[++i]));
    else if (o == "--set") Set(&root, argv[++i]);
    else throw std::runtime_error("unknown: " + o);
  }
  fs::create_directories(out);
  Worker by;  // (card and reason: for run.json)
  by.Choose(card, dxc);
  std::printf("water and gravity by: %s%s%s\n", by.card.c_str(), by.why.empty() ? "" : "; ", by.why.c_str());
  static const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  auto part = [&](const char* n) -> const Json& { const Json* j = root.Find(n); return j ? *j : none; };
  root.Num("version", 1);
  root.Text("name", "");
  const uint32_t seed = uint32_t(root.Num("seed", 1));
  Area area;
  {
    const Json& j = part("area");
    const double x1 = j.Num("x1", 512), z1 = j.Num("z1", 512);
    area.x0 = j.Num("x0", 0); area.z0 = j.Num("z0", 0); area.cell = j.Num("cell", 1);
    area.nx = int(std::lround((x1 - area.x0) / area.cell)) + 1;
    area.nz = int(std::lround((z1 - area.z0) / area.cell)) + 1;
  }
  Land land;
  land.water = float(root.Num("water", 17.5));
  if (const Json* j = root.Find("fair")) {  // the same land for both sides, turned half round
    land.turn.on = j->Flag("on", true);
    land.turn.x = j->Num("x", 512); land.turn.z = j->Num("z", 512);
    land.turn.half = j->Num("half", 512); land.turn.let = j->Num("let", 140);
  }
  land.beds.Read(root.Find("layers"), seed, land.turn);
  Area wide;
  const Json* outside = root.Find("around");
  if (outside) {  // the land beyond the map, in one piece with it
    wide.x0 = outside->Num("x0", -1024); wide.z0 = outside->Num("z0", -1024); wide.cell = outside->Num("cell", 2);
    wide.nx = int(std::lround((outside->Num("x1", 2048) - wide.x0) / wide.cell)) + 1;
    wide.nz = int(std::lround((outside->Num("z1", 2048) - wide.z0) / wide.cell)) + 1;
  }
  Land beyond;
  double t = Now();
  const double began = t;
  std::string times;
  auto done = [&](const char* what) {
    double n = Now();
    float lo = 1e9f, hi = -1e9f;
    for (size_t i = 0; i < land.rock.v.size(); i++) { float h = land.Height(i); lo = std::min(lo, h); hi = std::max(hi, h); }
    std::printf("%-8s %6.1f s   heights %.1f .. %.1f\n", what, n - t, lo, hi);
    std::fflush(stdout);
    char took[96];
    std::snprintf(took, sizeof took, "%s[\"%s\", %.2f]", times.empty() ? "" : ", ", what, n - t);
    times += took;
    t = n;
  };
  CutRivers(root, area, outside ? &wide : nullptr, seed, &land, &beyond); done("rivers");
  Maps beyondMaps;
  if (outside) {
    Slide(by, part("gravity"), &beyond);
    Crags(part("crags"), seed, &beyond);
    if (outside->Flag("moving_water", true)) { RunWater(by, part("moving_water"), seed, &beyond); Slide(by, part("gravity_after"), &beyond); }
    ShapeCoast(part("coast"), seed, &beyond);
    beyond.KeepAll();
    done("around");
  }
  Slide(by, part("gravity"), &land); done("gravity");
  Crags(part("crags"), seed, &land); done("crags");
  RunWater(by, part("moving_water"), seed, &land); done("water");
  Slide(by, part("gravity_after"), &land); done("gravity");
  ShapeCoast(part("coast"), seed, &land); land.KeepAll(); done("coast");
  const Json& streams = part("streams");
  const std::vector<River> rivers = FindRivers(streams, seed, outside ? beyond : land, outside ? &land : nullptr);
  DigRivers(streams, rivers, &land);
  if (outside) {
    DigRivers(streams, rivers, &beyond);
    MakeMaps(part("ground"), seed, beyond, &beyondMaps);
  }
  done("streams");
  Maps maps;
  MakeMaps(part("ground"), seed, land, &maps); done("maps");
  const Json& scenery = part("scenery");
  WoodFloor(scenery, seed, land, &maps);
  Field woodsBeyond;
  if (outside) WoodFloor(scenery, seed, beyond, &beyondMaps, &woodsBeyond);  // the same woods go on outside
  done("woods");

  if (const Json* v = root.Find("pictures")) {
    const int w = int(v->Num("width", 1600)), h = int(v->Num("height", 900));
    if (const Json* l = v->Find("views"))
      for (auto& f : l->fields) {
        f.second.used = true;
        auto n = f.second.Numbers();
        if (n.size() != 5) throw std::runtime_error("settings: a view is [x, z, distance, pitch, heading]");
        DrawView(out + "/" + f.first + ".png", land, &maps, {n[0], n[1], n[2], n[3], n[4]}, w, h, false);
        if (v->Flag("clay", true)) DrawView(out + "/" + f.first + "_clay.png", land, &maps, {n[0], n[1], n[2], n[3], n[4]}, w, h, true);
      }
    if (outside) DrawPlan(out + "/around.png", beyond, &beyondMaps, wide, int(v->Num("plan", 1100)), false);
    DrawPlan(out + "/plan.png", land, &maps, area, int(v->Num("plan", 1100)), false);
    DrawPlan(out + "/plan_clay.png", land, &maps, area, int(v->Num("plan", 1100)), true);
    done("pictures");
  }
  if (const Json* j = root.Find("game")) {
    DecorMap made;
    WriteGame(*j, out, seed, land, maps, &made);
    const std::string name = j->Text("name", "TX_CORNER"), folder = out + "/maps/" + name;
    std::remove((folder + "/" + name + "_decor.bin").c_str());  // (of an earlier run)
    DecorateMap(scenery, seed, land, maps, made, out + "/maps", name);  // (before the rivers: they are added to its file)
    WriteRivers(*j, streams, rivers, land.water, folder, name);
    if (outside) WriteSurround(*j, folder, name, beyond, beyondMaps, land, maps, &woodsBeyond, scenery, seed);
    done("game map");
  }
  Field g = land.Ground();
  if (FILE* f = std::fopen((out + "/heights.f32").c_str(), "wb")) { std::fwrite(g.v.data(), 4, g.v.size(), f); std::fclose(f); }
  // What was made, and from what: the same settings give the same fingerprint.
  if (FILE* f = std::fopen((out + "/run.json").c_str(), "wb")) {
    auto print = [](uint64_t h, const void* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull; return h; };
    uint64_t made = 1469598103934665603ull;
    const uint64_t given = print(made, text.str().data(), text.str().size());
    made = print(made, g.v.data(), g.v.size() * 4);
    for (auto& s : maps.share) made = print(made, s.v.data(), s.v.size() * 4);
    std::string sets;
    for (int i = 3; i + 1 < argc; i++) if (std::string(argv[i]) == "--set") {
      sets += sets.empty() ? "\"" : ", \"";
      for (char c : std::string(argv[i + 1])) { if (c == '"' || c == '\\') sets += '\\'; sets += c; }
      sets += '"';
    }
    std::fprintf(f, "{ \"settings\": \"%s\", \"settings_fingerprint\": \"%016llx\", \"set\": [%s], \"seed\": %u,\n  \"area\": [%g, %g, %g, %g], \"cell\": %g, \"threads\": %d, \"water_and_gravity_by\": \"%s\",\n"
                 "  \"fingerprint\": \"%016llx\",\n  \"seconds\": %.1f, \"steps\": [%s] }\n",
                 fs::path(argv[2]).generic_string().c_str(), static_cast<unsigned long long>(given), sets.c_str(), seed, area.x0, area.z0, area.X(area.nx - 1), area.Z(area.nz - 1), area.cell, Threads(), by.card.c_str(),
                 static_cast<unsigned long long>(made), Now() - began, times.c_str());
    std::fclose(f);
  }
  std::vector<std::string> unused;
  root.Unused("", &unused);
  for (auto& u : unused) std::printf("settings: nobody knows \"%s\"\n", u.c_str());
  return unused.empty() ? 0 : 1;
}

int main(int argc, char** argv) {
#ifdef _WIN32
  SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#endif
  try {
    if (argc > 1 && std::string(argv[1]) == "test") return TestGpu(argc, argv);
    return Run(argc, argv);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "terrain: %s\n", e.what());
    return 1;
  }
}
