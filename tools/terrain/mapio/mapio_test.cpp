// The map output's tests.   mapio_test <maps folder>            writes TX_CHART, TX_TEST, TX_PLAIN, TX_FAULT and TX_BIG there and checks them (exit code 1: something failed)
//                           mapio_test check <maps folder> <name>  what the engine says of any map folder
//
// TX_TEST (512 cells, water at 20, open ground at 25), every place known by the formulas below:
//   a cone, tip at (128, 120), 100 high (its tip at 125), radius 90              a ramp x 250..330, from 25 at z 210 up to 55 at z 60, flat to z 30
//   a beach: 1 in 10 down from z 380, the waterline at z 430, steeper from z 480  nine stripes of ground at z 240..340, layer 0 in the west to 8 in the east
//   round bumps, 1.6 high, 16 apart, x 370..498: at z 40..88 in the HEIGHTS, at z 104..152 the same ones in the NORMAL MAP only, at z 168..216
//   in the normal map only an eighth as large (2 apart: finer than the heights could be)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>

#include "core/hostfs.h"
#include "mapio.h"
#include "sim/scmap_file.h"
#include "sim/terrain.h"

using terrain::GameMap;

static int bad = 0;
static void Check(bool ok, const std::string& what) {
  printf("  %s  %s\n", ok ? "ok    " : "FAILED", what.c_str());
  if (!ok) ++bad;
}

static moho::ScmapFile Read(const std::string& folder, const std::string& name) {
  moho::ScmapFile f;
  std::string why;
  const auto data = moho::hostfs::ReadFile(folder + "/" + name + "/" + name + ".scmap");
  if (!data || !f.Read(*data, &why)) Check(false, name + " read again: " + (data ? why : "no such file"));
  return f;
}

static int Print(const std::string& folder, const std::string& name) {
  terrain::MapReport r;
  std::string why;
  if (!terrain::CheckGameMap(folder, name, &r, &why)) return printf("%s: %s\n", name.c_str(), why.c_str()), -1;
  printf("%s: %d cells, heights %.4f to %.4f; land units %.1f, amphibious %.1f, hover %.1f, ships %.1f %% of all cells\n", name.c_str(), r.cells, r.lowest, r.highest, r.land, r.amphibious,
         r.hover, r.naval);
  printf("  dry land %.1f %% of the map; %.1f %% of it crossable, %.1f %% in the largest piece; %d faults, %zu findings\n", r.dry, r.dryCrossable, r.largestPiece, r.faults, r.findings.size());
  for (const std::string& f : r.findings) printf("  %s\n", f.c_str());
  return r.faults;
}

static double Domes(double x, double z, double apart, double radius, double high) {
  const double u = std::remainder(x, apart), v = std::remainder(z, apart), q = (u * u + v * v) / (radius * radius);
  return q < 1 ? high * (1 - q) * (1 - q) : 0;
}

static double Land(double x, double z, bool light) {
  if (z >= 480) return std::max(15 - 0.35 * (z - 480), 3.0);
  if (z >= 380) return 25 - 0.1 * (z - 380);
  if (const double r = std::hypot(x - 128, z - 120); r < 90) return 25 + 100 * (1 - r / 90);
  if (x >= 250 && x <= 330 && z >= 30 && z <= 210) return 25 + 0.2 * (210 - std::max(z, 60.0));
  if (x >= 370 && x <= 498) {
    if (z >= 40 && z <= 88) return 25 + Domes(x, z, 16, 6, 1.6);
    if (light && z >= 104 && z <= 152) return 25 + Domes(x, z, 16, 6, 1.6);
    if (light && z >= 168 && z <= 216) return 25 + Domes(x, z, 2, 0.75, 0.2);
  }
  return 25;
}

static GameMap TestLand(int cells, int maskSize) {  // (larger than 512: the same land in its north-west corner, sea floor and grass on)
  GameMap m;
  m.name = "TX_TEST", m.title = "Test land", m.description = "Plain ground with known answers.";
  m.cells = cells, m.water = 20;
  for (int z = 0; z <= cells; ++z)
    for (int x = 0; x <= cells; ++x) m.heights.push_back(static_cast<float>(Land(x, z, false)));
  m.normalSize = 4096;
  for (int j = 0; j < 4096; ++j)
    for (int i = 0; i < 4096; ++i) {
      const double x = (i + 0.5) * cells / 4096, z = (j + 0.5) * cells / 4096, e = 0.01;
      const double dx = (Land(x + e, z, true) - Land(x - e, z, true)) / (2 * e), dz = (Land(x, z + e, true) - Land(x, z - e, true)) / (2 * e);
      const double l = std::sqrt(dx * dx + dz * dz + 1);
      m.nx.push_back(static_cast<float>(-dx / l)), m.nz.push_back(static_cast<float>(-dz / l));
    }
  m.maskSize = maskSize;
  for (auto& k : m.masks) k.assign(static_cast<size_t>(maskSize) * maskSize, 0);
  for (int j = 0; j < maskSize; ++j)
    for (int i = 0; i < maskSize; ++i) {
      const double x = (i + 0.5) * cells / maskSize, z = (j + 0.5) * cells / maskSize, r = std::hypot(x - 128, z - 120);
      const int layer = z >= 240 && z < 340 ? std::min(static_cast<int>(x * 9 / 512), 8) : z > 390 ? 4 : r < 25 ? 8 : r < 75 ? 0 : r < 95 ? 2 : x > 355 && z < 225 ? 4 : x >= 250 && x <= 330 && z < 210 ? 6 : 7;
      if (layer) m.masks[layer - 1][static_cast<size_t>(j) * maskSize + i] = 255;
    }
  m.starts = {{30, 225}, {470, 360}};
  m.mass = {{24, 219}, {36, 231}, {464, 354}, {476, 366}, {290, 45}};
  m.hydrocarbon = {{200, 225}, {300, 360}};
  return m;
}

int main(int argc, char** argv) {
  if (argc == 4 && !strcmp(argv[1], "check")) return Print(argv[2], argv[3]) < 0;
  if (argc != 2) return printf("mapio_test <maps folder> | check <maps folder> <name>\n"), 2;
  const std::string folder = argv[1];
  std::string why;
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);

  printf("every 16-bit height, out and in\n");
  GameMap chart;
  chart.name = "TX_CHART", chart.cells = 256, chart.starts = {{128, 128}};
  for (int i = 0; i < 257 * 257; ++i) chart.heights.push_back(static_cast<float>(i % 65536) / 128);
  Check(WriteGameMap(folder, chart, &why), "written " + why);
  moho::ScmapFile f = Read(folder, chart.name);
  auto wrong = [&] {
    std::vector<bool> seen(65536);
    int n = 0, values = 0;
    for (int i = 0; i < 257 * 257; ++i) n += f.heights[i] != i % 65536, seen[f.heights[i]] = true;
    for (bool s : seen) values += s;
    return std::pair(n, values);
  };
  auto [n, values] = wrong();
  Check(n == 0 && values == 65536, std::to_string(n) + " of 66049 samples differ, " + std::to_string(values) + " different values");
  f.heights[40000] ^= 1;
  Check(wrong().first == 1, "a planted fault of 1/128 is found");
  moho::TerrainMap sim;
  if (const auto data = moho::hostfs::ReadFile(folder + "/TX_CHART/TX_CHART.scmap"); data && sim.Load(*data, &why)) {
    int off = 0;
    for (int z = 0; z <= 256; ++z)
      for (int x = 0; x <= 256; ++x) off += sim.HeightAt(x, z) != static_cast<float>((z * 257 + x) % 65536) / 128;
    Check(off == 0, "the simulation's reader: " + std::to_string(off) + " differ");
  } else {
    Check(false, "the simulation's reader: " + why);
  }

  printf("what must be refused\n");
  auto refused = [&](GameMap m, const char* what) {
    std::string said;
    const bool wrote = WriteGameMap(folder, m, &said);
    Check(!wrote, std::string(what) + ": " + said);
  };
  GameMap w = chart;
  w.heights[7] = NAN, refused(w, "a height that is no number");
  w = chart, w.heights[7] = 512, refused(w, "a height of 512");
  w = chart, w.heights.pop_back(), refused(w, "heights of another size");
  w = chart, w.maskSize = 64, w.masks[3].assign(64 * 63, 0), refused(w, "a mask of another size");
  w = chart, w.normalSize = 1, w.nx = {0.9f}, w.nz = {0.9f}, refused(w, "a normal longer than 1");
  w = chart, w.starts.clear(), refused(w, "no start");
  w = chart, w.name = "../x", refused(w, "a name with a path in it");

  printf("the test land\n");
  const GameMap land = TestLand(512, 2048);
  Check(WriteGameMap(folder, land, &why), "written " + why);
  f = Read(folder, land.name);
  auto high = [&](int x, int z) { return f.heights[static_cast<size_t>(z) * 513 + x] / 128.0; };
  Check(high(128, 120) == 125 && high(400, 360) == 25 && high(290, 60) == 55 && high(290, 110) == 45 && high(100, 430) == 20 && high(384, 48) == 26.6015625,
        "the tip 125, open ground 25, the ramp's top 55 and middle 45, the waterline 20, a bump's top 1.6 over the ground");
  auto texel = [](const std::string& dds, int size, double u, double v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(dds.data()) + 128 + (static_cast<size_t>(v * size) * size + static_cast<size_t>(u * size)) * 4;
    return std::array<int, 4>{p[2], p[1], p[0], p[3]};  // r, g, b, a
  };
  bool right = true;
  for (int layer = 0; layer < 9; ++layer) {
    const auto lo = texel(f.maskLow, 2048, (layer + 0.5) / 9, 290.0 / 512), hi = texel(f.maskHigh, 2048, (layer + 0.5) / 9, 290.0 / 512);
    for (int k = 1; k < 9; ++k) right = right && (k < 5 ? lo[k - 1] : hi[k - 5]) == (k == layer ? 255 : layer < 2 ? 128 : 0);
  }
  Check(right, "the stripes' masks: layer k alone 255 in its stripe, all others none: 0, on the two rocks 128");
  bool edges = true;  // (128 beside a texel that has the layer; away from one 128 times the rock's share, as the shader's 2 v - 1 lays the ground)
  size_t beside = 0;
  auto byte = [&](int layer, int x, int z) { return static_cast<uint8_t>((layer < 4 ? f.maskLow : f.maskHigh)[128 + (static_cast<size_t>(z) * 2048 + x) * 4 + (layer % 4 == 3 ? 3 : 2 - layer % 4)]); };
  std::vector<uint8_t> calm(size_t{2048} * 2048);
  for (int z = 0; z < 2048; ++z)
    for (int x = 0; x < 2048; ++x) {
      double share = 1;  // (layer 0 is rock, so is 1; the rest is not)
      for (int k = 0; k < 8; ++k) share += ((k == 0) - share) * (byte(k, x, z) > 128 ? 2 * byte(k, x, z) - 255 : 0) / 255;
      const auto v = static_cast<uint8_t>(128 * share + 0.5);
      calm[static_cast<size_t>(z) * 2048 + x] = v;
    }
  for (const std::string* dds : {&f.maskLow, &f.maskHigh})
    for (int c = 0; c < 4; ++c) {
      auto at = [&](int x, int z) { return static_cast<uint8_t>((*dds)[128 + (static_cast<size_t>(z) * 2048 + x) * 4 + c]); };
      for (int z = 0; z < 2048; ++z)
        for (int x = 0; x < 2048; ++x) {
          if (at(x, z) > 128) continue;
          bool near = false;
          for (int j = std::max(z - 1, 0); j <= std::min(z + 1, 2047); ++j)
            for (int i = std::max(x - 1, 0); i <= std::min(x + 1, 2047); ++i) near = near || at(i, j) > 128;
          edges = edges && at(x, z) == (near ? 128 : calm[static_cast<size_t>(z) * 2048 + x]), beside += near;
        }
    }
  Check(edges && beside > 0, "beside a layer's edge its mask is 128, further off 0, on rock up to 128 (" + std::to_string(beside) + " texels beside one)");
  GameMap mix = chart;  // part rock, worked out by hand: a mask of 128 is stored as 192 and lays (2 * 192 - 255) / 255 = 0.5059 of its layer
  mix.name = "TX_MIX", mix.maskSize = 64, mix.ground[5].kind = "hard";
  for (int k : {2, 4, 6}) mix.masks[k].assign(64 * 64, 0);
  for (int i = 0; i < 64 * 64; ++i) (i % 64 < 32 ? mix.masks[6][i] : mix.masks[4][i]) = 128, mix.masks[2][i] = i % 64 < 32 ? 0 : 255;
  Check(WriteGameMap(folder, mix, &why), "TX_MIX written " + why);
  const moho::ScmapFile x = Read(folder, mix.name);
  const int grass = texel(x.maskHigh, 64, 0.25, 0.5)[3], over = texel(x.maskHigh, 64, 0.75, 0.5)[3];
  Check(grass == 63 && over == 65, "part rock: half grass on rock 63 (" + std::to_string(grass) + "), half rock over scree that covers all 65 (" + std::to_string(over) + ")");
  const auto west = texel(f.normalMaps[0], 4096, 90.0 / 512, 120.0 / 512), north = texel(f.normalMaps[0], 4096, 128.0 / 512, 80.0 / 512);
  const double s = 100.0 / 90, l = std::sqrt(1 + s * s);
  Check(std::abs(west[3] / 127.5 - 1 + s / l) < 0.01 && std::abs(west[1] - 127.5) < 1.6, "the cone's west side leans west: alpha " + std::to_string(west[3]) + ", green " + std::to_string(west[1]));
  Check(std::abs(north[1] / 127.5 - 1 + s / l) < 0.01 && std::abs(north[3] - 127.5) < 1.6, "its north side leans north: alpha " + std::to_string(north[3]) + ", green " + std::to_string(north[1]));
  Check(f.hasWater && f.waterElevation == 20, "the water's level");
  GameMap plain = land;  // the same land, its light made from the heights: beside the analytic one it must agree on even ground
  plain.name = "TX_PLAIN", plain.nx.clear(), plain.nz.clear();
  Check(WriteGameMap(folder, plain, &why), "TX_PLAIN written (the normals made from the heights) " + why);
  const moho::ScmapFile p = Read(folder, plain.name);
  double most = 0;
  for (int j = 0; j < 512; ++j)
    for (int i = 0; i < 512; ++i) {
      const double x = i + 0.5, z = j + 0.5, r = std::hypot(x - 128, z - 120);
      if (!(r > 10 && r < 88) && !(x > 252 && x < 328 && z > 62 && z < 208) && !(z > 382 && z < 478)) continue;  // (not across a crease)
      const auto a = texel(f.normalMaps[0], 4096, x / 512, z / 512), b = texel(p.normalMaps[0], 512, x / 512, z / 512);
      most = std::max({most, std::abs(a[3] - b[3]) / 127.5, std::abs(a[1] - b[1]) / 127.5});
    }
  Check(most < 0.03, "normals from the heights against the formula's on cone, ramp and beach: the most " + std::to_string(most) + " apart");

  printf("the engine's check\n");
  Check(Print(folder, land.name) == 0, "no faults on the test land");
  GameMap fault = land;
  fault.name = "TX_FAULT", fault.starts[1] = {128, 60}, fault.mass.push_back({300, 430});
  Check(WriteGameMap(folder, fault, &why), "written " + why);
  Check(Print(folder, fault.name) == 2, "a start on the cone's side and a mass point on the waterline are found");
  printf("the full size: 1024 cells, masks and normals 4096\n");
  GameMap big = TestLand(1024, 4096);
  big.name = "TX_BIG";
  Check(WriteGameMap(folder, big, &why), "written " + why);
  Print(folder, big.name);
  printf("mapio: %s\n", bad ? "FAILED" : "ok");
  return bad ? 1 : 0;
}
