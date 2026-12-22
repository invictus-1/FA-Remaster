// terrain: makes land from a settings file.
//   terrain run settings.json --out folder [--threads 8] [--set rivers.top=200 ...]
#include <algorithm>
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
#include "known_words.h"  // (made by build.py)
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

// A word no step ever asks for is a typing mistake: said at once. (One that stands in the wrong part is found at the end: Unused.)
static void Known(const Json& j, const std::string& path) {
  if (path == "pictures.views.") return;  // (names of one's own)
  for (auto& f : j.fields) {
    if (std::none_of(std::begin(kWords), std::end(kWords), [&](const char* w) { return f.first == w; })) throw std::runtime_error("settings: nobody knows \"" + path + f.first + "\"");
    Known(f.second, path + f.first + ".");
  }
}

// A part's rectangle of land, with sound numbers.
static Area Window(const Json& j, double from, double to, double cell) {
  Area a;
  a.x0 = j.Num("x0", from); a.z0 = j.Num("z0", from); a.cell = j.In("cell", cell, 0.125, 64);
  const double w = (j.Num("x1", to) - a.x0) / a.cell, h = (j.Num("z1", to) - a.z0) / a.cell;
  if (!(w >= 16 && h >= 16 && w <= 8192 && h <= 8192)) throw std::runtime_error("settings: an area is 16 to 8192 cells wide and deep (x0, z0, x1, z1, cell)");
  a.nx = int(std::lround(w)) + 1; a.nz = int(std::lround(h)) + 1;
  return a;
}

static int Run(int argc, char** argv) {
  if (argc < 3 || std::string(argv[1]) != "run") {
    std::puts("terrain run settings.json --out folder [--threads n] [--set part.name=value] [--cpu | --gpu] [--dxc path of dxcompiler.dll]\n"
              "    --coarse: the plan in seconds, four times coarser, without rain and without a map\n"
              "terrain words                 the settings worth a slider, as JSON\n"
              "terrain test settings.json    card against processor (test_gpu.cpp)");
    return 2;
  }
  std::ifstream in(argv[2], std::ios::binary);
  if (!in) throw std::runtime_error(std::string("cannot open ") + argv[2]);
  std::stringstream text;
  text << in.rdbuf();
  Json root = Json::Parse(text.str());
  std::string out = "out", dxc;
  bool card = true, coarse = false;
  for (int i = 3; i < argc; i++) {
    std::string o = argv[i];
    if (o == "--cpu" || o == "--gpu") { card = o == "--gpu"; continue; }
    if (o == "--coarse") { coarse = true; continue; }
    if (i + 1 >= argc) throw std::runtime_error(o + " needs a value");
    if (o == "--out") out = argv[++i];
    else if (o == "--dxc") dxc = argv[++i];
    else if (o == "--threads") SetThreads(std::atoi(argv[++i]));
    else if (o == "--set") Set(&root, argv[++i]);
    else throw std::runtime_error("unknown: " + o);
  }
  Known(root, "");
  if (coarse) {  // a look at the plan: large cells, few steps, no rain, no map
    auto cell = [&](const char* p, double usual) { const Json* j = root.Find(p); return std::to_string(4 * (j ? j->Num("cell", usual) : usual)); };
    Set(&root, "area.cell=" + cell("area", 1));
    if (root.Find("around")) { Set(&root, "around.cell=" + cell("around", 2)); Set(&root, "around.moving_water=false"); }
    Set(&root, "rivers.cells=[16,8]"); Set(&root, "rivers.steps=[100,40]");
    Set(&root, "moving_water.on=false");
  }
  fs::create_directories(out);
  Worker by;  // (card and reason: for run.json)
  by.Choose(card, dxc);
  std::printf("water and gravity by: %s%s%s\n", by.card.c_str(), by.why.empty() ? "" : "; ", by.why.c_str());
  static const Json none = [] { Json j; j.kind = Json::kObject; return j; }();
  auto part = [&](const char* n) -> const Json& { const Json* j = root.Find(n); return j ? *j : none; };
  root.Num("version", 1);
  root.Text("name", "");
  const uint32_t seed = uint32_t(root.In("seed", 1, 0, 4294967295.0));
  Area area;
  {
    const Json& j = part("area");
    area = Window(j, 0, 512, 1);
  }
  Land land;
  land.water = float(root.Num("water", 17.5));
  {  // the map's middle, unless the settings say another: the plan's edge is counted from it also when both sides may differ
    const Json* g = root.Find("game");
    const GameWindow w = g ? CheckGame(*g, area) : GameWindow{area.x0, area.z0, 0};
    land.turn.half = (g ? w.cells : (area.nx - 1) * area.cell) / 2;
    land.turn.x = w.x0 + land.turn.half; land.turn.z = w.z0 + (g ? w.cells : (area.nz - 1) * area.cell) / 2;
  }
  if (const Json* j = root.Find("fair"); j && j->Flag("on", true)) {  // the same land for both sides, turned half round
    land.turn.on = true;
    land.turn.x = j->Num("x", land.turn.x); land.turn.z = j->Num("z", land.turn.z);
    land.turn.half = j->Num("half", land.turn.half); land.turn.let = j->In("let", 140, 11, 1e6);
  }
  land.beds.Read(root.Find("layers"), seed, land.turn);
  Area wide;
  const Json* outside = root.Find("around");
  if (outside) {  // the land beyond the map, in one piece with it
    wide = Window(*outside, -1024, 2048, 2);
    if (wide.nx != wide.nz) throw std::runtime_error("settings: around must be a square (the renderer reads it as one)");
  }
  Land beyond;
  double t = Now();
  const double began = t;
  std::string times;
  size_t step = 0;
  float sofar = 0;
  auto done = [&](const char* what) {
    double n = Now();
    float lo = 1e9f, hi = -1e9f;
    for (size_t i = 0; i < land.rock.v.size(); i++) { float h = land.Height(i); lo = std::min(lo, h); hi = std::max(hi, h); }
    std::printf("%-8s %6.1f s   heights %.1f .. %.1f\n", what, n - t, lo, hi);
    // How far it is, for a program that shows it: by the steps' usual share of the time.
    static const float share[] = {0.14f, 0.36f, 0.005f, 0.001f, 0.42f, 0.002f, 0.001f, 0.006f, 0.004f, 0.004f, 0.03f, 0.03f};
    static const char* const steps[] = {"rivers", "around", "gravity", "crags", "water", "gravity", "coast", "streams", "maps", "woods", "pictures", "game map"};
    while (step < 12) { sofar += share[step]; if (std::string(steps[step++]) == what) break; }
    std::printf("progress %d %%\n", int(std::lround(100 * std::min(1.0f, sofar))));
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
  size_t off = 0, steep = 0;  // is the ground that armies were promised still as asked, and can they cross the streams on it?
  std::string broken;
  land.Promises(&off, nullptr, &broken);
  DigRivers(streams, rivers, &land);
  land.Promises(nullptr, &steep, &broken);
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
    const int w = int(v->In("width", 1600, 16, 16384)), h = int(v->In("height", 900, 16, 16384)), plan = int(v->In("plan", 1100, 16, 16384));
    if (const Json* l = coarse ? nullptr : v->Find("views"))
      for (auto& f : l->fields) {
        f.second.used = true;
        auto n = f.second.Numbers();
        if (n.size() != 5) throw std::runtime_error("settings: a view is [x, z, distance, pitch, heading]");
        DrawView(out + "/" + f.first + ".png", land, &maps, {n[0], n[1], n[2], n[3], n[4]}, w, h, false);
        if (v->Flag("clay", true)) DrawView(out + "/" + f.first + "_clay.png", land, &maps, {n[0], n[1], n[2], n[3], n[4]}, w, h, true);
      }
    if (outside) DrawPlan(out + "/around.png", beyond, &beyondMaps, wide, plan, false);
    DrawPlan(out + "/plan.png", land, &maps, area, plan, false);
    DrawPlan(out + "/plan_clay.png", land, &maps, area, plan, true);
    done("pictures");
  }
  int faults = 0;
  if (const Json* j = coarse ? nullptr : root.Find("game")) {
    DecorMap made;
    const std::string name = j->Text("name", "TX_CORNER"), folder = out + "/maps/" + name;
    WriteGame(*j, out, seed, land, maps, &made);
    faults = made.faults;
    std::printf("kept ground: %zu points not as asked, %zu squares too steep to cross%s%s\n", off, steep, broken.empty() ? "" : ":", broken.c_str());
    faults += off > 0;
    try {
      DecorateMap(scenery, seed, land, maps, made, out + "/maps", name);  // (before the rivers: they are added to its file)
      WriteRivers(made.x0, made.z0, streams, rivers, land.water, folder, name);
      if (outside) WriteSurround(made, folder, name, beyond, beyondMaps, land, maps, &woodsBeyond, scenery, seed);
    } catch (...) { ForgetScenery(folder, name); throw; }
    done("game map");
  }
  Field g = land.Ground();
  WriteWhole(out + "/heights.f32", g.v.data(), g.v.size() * 4);
  // What was made, and from what: the same settings give the same fingerprint.
  {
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
    char line[2048];
    std::snprintf(line, sizeof line, "\"seed\": %u,\n  \"area\": [%g, %g, %g, %g], \"cell\": %g, \"threads\": %d, \"water_and_gravity_by\": \"%s\",\n  \"fingerprint\": \"%016llx\",\n  \"seconds\": %.1f, ",
                  seed, area.x0, area.z0, area.X(area.nx - 1), area.Z(area.nz - 1), area.cell, Threads(), by.card.c_str(), static_cast<unsigned long long>(made), Now() - began);
    char print16[20];
    std::snprintf(print16, sizeof print16, "%016llx", static_cast<unsigned long long>(given));
    const std::string all = "{ \"settings\": \"" + fs::path(argv[2]).generic_string() + "\", \"settings_fingerprint\": \"" + print16 + "\", \"set\": [" + sets + "], " + line + "\"steps\": [" + times + "] }\n";
    WriteWhole(out + "/run.json", all.data(), all.size());
  }
  std::vector<std::string> unused;
  if (!coarse) root.Unused("", &unused);  // (a coarse look skips steps, and their words with them)
  std::erase_if(unused, [&](const std::string& u) {  // (scenery and running water are placed on a map only, the scenery outside on land around only)
    return (!root.Find("game") && (u.rfind("scenery.", 0) == 0 || u == "streams.clear" || u == "streams.textures")) || (!outside && u.rfind("scenery.around", 0) == 0);
  });
  for (auto& u : unused) std::printf("settings: nobody knows \"%s\"\n", u.c_str());
  if (faults) std::printf("the map is written, but its check found %d faults\n", faults);
  return unused.empty() && !faults ? 0 : 1;
}

int main(int argc, char** argv) {
#ifdef _WIN32
  SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#endif
  try {
    if (argc > 1 && std::string(argv[1]) == "test") return TestGpu(argc, argv);
    if (argc > 1 && std::string(argv[1]) == "words") return PrintWords();
    return Run(argc, argv);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "terrain: %s\n", e.what());
    return 1;
  }
}
