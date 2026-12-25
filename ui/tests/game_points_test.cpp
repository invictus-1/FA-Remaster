// game_points_test.cpp - models that hold points of the game's own, put together while they are read (app/game_points.h).
//   game_points_test <folder>: <folder>/list.txt names a case on each line, "made whole", files that game_models.py wrote
//   beside it; <folder>/game holds the game's models (below units/), <folder>/other others in their place, <folder>/root a unit's folder.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>
#include <vector>

#include "app/game_points.h"

using namespace moho;

static int g_bad = 0;
static void Check(const std::string& what, bool ok) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  g_bad += !ok;
}
static std::string Slurp(const std::string& f) {
  std::ifstream in(f, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const std::string dir = argv[1];
  Vfs vfs, faf, none;
  Check("mounted", vfs.Mount(dir + "/game", "/") && faf.Mount(dir + "/other", "/") && faf.Mount(dir + "/game", "/") && vfs.Mount(dir, "/preview") && faf.Mount(dir, "/preview") && none.Mount(dir, "/preview"));
  std::istringstream list(Slurp(dir + "/list.txt"));
  std::vector<std::pair<std::string, std::string>> cases;
  for (std::string made, whole; list >> made >> whole;) cases.emplace_back(made, whole);
  Check("there are cases", !cases.empty());
  Check("without a filler such a file is given as it lies there", vfs.ReadFile("/preview/" + cases[0].first)->substr(0, 8) == "FARPART1");
  for (Vfs* v : {&vfs, &faf, &none}) ui::FillPointsIn(v);
  for (const auto& [made, whole] : cases) {
    const std::string want = Slurp(dir + "/" + whole);
    const auto a = vfs.ReadFile("/preview/" + made), b = faf.ReadFile("/preview/" + made);
    Check(made + ": byte for byte, also with other versions before the game's", !want.empty() && a && *a == want && b && *b == want);
    Check(made + ": nothing without the game's models", !none.ReadFile("/preview/" + made));
  }
  Check("such a file at any other place is not put together", vfs.Mount(dir + "/made", "/units/uel0201") && !vfs.ReadFile("/units/uel0201/" + cases[0].first.substr(5)));
  {
    int right = 0;
    std::vector<std::thread> threads;
    std::vector<int> got(8);
    const std::string want = Slurp(dir + "/" + cases[0].second);
    for (int t = 0; t < 8; ++t) threads.emplace_back([&, t] { for (int i = 0; i < 20; ++i) got[static_cast<size_t>(t)] += vfs.ReadFile("/preview/" + cases[0].first) == want; });
    for (std::thread& t : threads) t.join();
    for (const int n : got) right += n;
    Check("read by eight threads at once", right == 160);
  }
  for (const auto& [made, whole] : cases) {  // damaged ones: refused or the right file, and no crash (cases with moves and without; that nothing is
                                             // read past an end is seen only by a build with -fsanitize=address,undefined)
    const std::string good = Slurp(dir + "/" + made);
    const auto read = [&](const ui::PointsBase& b) {
      return vfs.ReadVersion(b.path, b.size, b.crc).value_or(std::string());
    };
    std::string why;
    const std::string want = Slurp(dir + "/" + whole);
    Check(made + ", damaged: the whole one", ui::FillPoints(good, read, &why).has_value());
    int taken = 0;
    for (size_t n = 0; n < good.size(); n += 1 + n / 60) taken += ui::FillPoints(std::string_view(good).substr(0, n), read, &why).has_value();
    Check("cut short anywhere: refused", taken == 0);
    uint32_t seed = 7;
    for (int i = 0; i < 2000; ++i) {
      std::string b = good;
      seed = seed * 1664525 + 1013904223;
      const size_t at = 8 + (i % 2 ? (seed >> 8) % 900 : (seed >> 8) % (b.size() - 12));
      const uint32_t v = i % 3 == 0 ? 0xFFFFFFFFu : i % 3 == 1 ? seed : 0x7FFFFFFFu;
      if (std::memcmp(&b[at], &v, 4) == 0) continue;
      std::memcpy(&b[at], &v, 4);
      const auto got = ui::FillPoints(b, read, &why);
      taken += got && *got != want;  // (a number nobody uses may be changed: the file is still right)
    }
    Check("numbers changed at 2,000 places: refused or still right", taken == 0);
  }
  const auto a = ui::UnitsWithoutPoints(vfs, dir + "/root"), b = ui::UnitsWithoutPoints(faf, dir + "/root"), c = ui::UnitsWithoutPoints(none, dir + "/root");
  Check("a unit whose models are here stays, one that needs another is left out, one with a broken list too", a == b && a == std::vector<std::string>{"bad1", "lack1"});
  Check("without the game's models all are left out", c.size() == 3);
  std::printf("game_points_test: %d failed\n", g_bad);
  return g_bad ? 1 : 0;
}
