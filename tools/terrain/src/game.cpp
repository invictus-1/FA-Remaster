// The land as a map the game opens: a square window of it, through mapio (the engine's own writer).
#include <set>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "decor_models.h"
#include "../mapio/mapio.h"
#include "decor.h"
#include "land.h"

namespace terrain {

GameWindow CheckGame(const Json& g, const Area& a) {
  GameWindow w;
  w.cells = int(g.In("cells", 512, 256, 2048));
  if (w.cells & (w.cells - 1)) throw std::runtime_error("settings: game.cells is 256, 512, 1024 or 2048");
  w.x0 = g.Num("x0", a.x0), w.z0 = g.Num("z0", a.z0);
  if (w.x0 < a.x0 || w.z0 < a.z0 || w.x0 + w.cells > a.X(a.nx - 1) || w.z0 + w.cells > a.Z(a.nz - 1)) throw std::runtime_error("settings: the game's map goes past the area");
  g.In("masks", 2048, 64, 8192);
  g.In("normals", 2048, 64, 8192);
  return w;
}

// game.plants: the colours of the map's own trees, bushes, grass and rocks, as the renderer reads them out of overlay/materials.json beside the map. "" where none
// are named. {"tree": {"brightness": 1.3, "color": [r, g, b], "strength": 0.5, "also": [r, g, b], "also_share": 0.3}}: of a plant what is green, of rocks all of it.
// The renderer tells the kinds by their paths; `models`, `trees` (the scenery's folders): what it would take for something else is named by its own.
static std::string Plants(const Json& g, const std::string& models, const std::string& trees) {
  const Json* l = g.Find("plants");
  std::string text;
  if (!l) return text;
  if (l->kind != Json::kObject) throw std::runtime_error("settings: game.plants is {\"tree\": {...}, ...}");
  auto add = [&](const std::string& name, const std::string& look) { text += (text.empty() ? "" : ",\n  ") + ("\"" + name + "\": {" + look + "}"); };
  std::string rock, bush;
  for (auto& f : l->fields) {
    if (f.first != "tree" && f.first != "bush" && f.first != "grass" && f.first != "rock") throw std::runtime_error("settings: game.plants knows tree, bush, grass and rock");
    const Json& p = f.second;
    if (p.kind != Json::kObject) throw std::runtime_error("settings: game.plants." + f.first + " is {\"brightness\": ..., \"color\": [r, g, b], ...}");
    p.used = true;
    char line[96];
    std::snprintf(line, sizeof line, "\"strength\": %g, \"brightness\": %g, \"part\": \"%s\"", p.In("strength", 1, 0, 1), p.In("brightness", 1, 0, 4), f.first == "rock" ? "all" : "green");
    std::string one = line;
    for (const char* k : {"color", "also"})
      if (const Json* c = p.Find(k)) {
        const auto v = c->Numbers();
        if (v.size() != 3 || std::any_of(v.begin(), v.end(), [](double x) { return !(x >= 0 && x <= 1); })) throw std::runtime_error("settings: a colour in game.plants is three numbers, 0 to 1");
        std::snprintf(line, sizeof line, ", \"%s\": [%g, %g, %g]", k, v[0], v[1], v[2]);
        one += line;
      }
    std::snprintf(line, sizeof line, ", \"also_share\": %g", p.In("also_share", 0, 0, 1));
    one += line;
    if (f.first == "rock") rock = one;
    if (f.first == "bush") bush = one;
    add(f.first, one);
  }
  if (text.empty()) return text;
  std::set<std::string> done;
  for (auto& m : models::kAll) {
    const std::string name = m.name;
    std::string path = (m.ours ? trees : models) + name;
    for (char& c : path) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (!done.insert(path).second) continue;
    if (name.rfind("crag_", 0) == 0 || name.rfind("face_", 0) == 0) add(path, rock.empty() ? "\"strength\": 0" : rock);  // (rock, though it stands in the trees' folder)
    if (name.rfind("heath_", 0) == 0 && !bush.empty()) add(path, bush);
  }
  return text;
}

void CheckPoints(const Json& g, const GameWindow& w, bool fair) {
  const std::string name = g.Name("name", "TX_CORNER");
  if (name.size() > 40 || name.find('-') != name.npos) throw std::runtime_error("settings: game.name may hold letters, digits and _ only, 40 at most");
  for (const char* t : {"title", "description"})
    if (g.Text(t, "").size() > 400) throw std::runtime_error(std::string("settings: game.") + t + " is longer than 400 letters");
  g.Name("mud", "setonsr_mud");
  if (const std::string p = g.Text("planted_fault", ""); !p.empty() && p != "sides" && p != "file" && p != "kept") throw std::runtime_error("settings: game.planted_fault is sides, file or kept");
  if (const Json* l = g.Find("rock_from_the_side"))
    for (double k : l->Numbers()) if (k != std::floor(k) || k < 0 || k > 8) throw std::runtime_error("settings: game.rock_from_the_side is a list of layers, 0 to 8");
  g.In("scenery_lod", 1, 0.25, 8);
  Plants(g, "", "");
  size_t count[3] = {};
  const char* const lists[3] = {"starts", "mass", "hydrocarbon"};
  for (int k = 0; k < 3; k++)
    if (const Json* l = g.Find(lists[k]))
      for (auto& p : l->list) {
        const auto v = p.Numbers();
        if (v.size() != 2) throw std::runtime_error("settings: a place is [x, z]");
        if (!(v[0] >= w.x0 && v[1] >= w.z0 && v[0] < w.x0 + w.cells && v[1] < w.z0 + w.cells)) {
          char t[160];
          std::snprintf(t, sizeof t, "settings: game.%s: %g, %g lies outside the map", lists[k], v[0], v[1]);
          throw std::runtime_error(t);
        }
        count[k] += fair ? 2 : 1;
      }
  if (count[0] < 1 || count[0] > 16) throw std::runtime_error("settings: a map has 1 to 16 starts, this one " + std::to_string(count[0]) + (fair ? " (both sides counted)" : ""));
}

void WriteGame(const Json& g, const Json& scenery, const std::string& folder, uint32_t seed, const Land& land, const Maps& maps, DecorMap* made) {
  GameMap m;
  m.name = g.Text("name", "TX_CORNER");
  m.title = g.Text("title", ""); m.description = g.Text("description", "");  // for the lobby (none: the name)
  const GameWindow w = CheckGame(g, land.a);
  m.cells = w.cells;
  m.water = land.water;
  const double x0 = w.x0, z0 = w.z0;
  const Field ground = land.Ground();
  const int n = m.cells + 1;
  m.heights.resize(size_t(n) * n);
  Parallel(n, [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (int i = 0; i < n; i++) m.heights[size_t(j) * n + i] = std::max(0.0f, SampleSmooth(ground, x0 + i, z0 + j));
  });
  // A fair map: between the land's points the two sides' heights are sums in another order, and may differ in the last bit.
  const bool centred = 2 * (land.turn.x - x0) == m.cells && 2 * (land.turn.z - z0) == m.cells;
  // (planted_fault: for the checks' own test; "sides" before this one, "file" and "kept" after it)
  const std::string planted = g.Text("planted_fault", "");
  const size_t last = m.heights.size() - 1;
  size_t plantAt = 0;
  if (const Json* l = g.Find("starts"); l && !l->list.empty())
    if (const auto v = l->list[0].Numbers(); v.size() == 2) plantAt = size_t(std::clamp(int(v[1] - z0) + 5, 0, m.cells)) * n + std::clamp(int(v[0] - x0) + 5, 0, m.cells);
  if (planted == "sides") m.heights[plantAt] += 1;
  size_t apart = 0;
  float most = 0;
  std::string where;
  if (land.turn.on && centred)
    for (size_t q = 0, e = last; q < e - q; q++) {
      const float by = std::fabs(m.heights[q] - m.heights[e - q]);
      most = std::max(most, by);
      if (by > 0.002f && apart++ < 5) { char t[64]; std::snprintf(t, sizeof t, " %.0f,%.0f by %.3f;", x0 + double(q % n), z0 + double(q / n), double(by)); where += t; }
      m.heights[q] = m.heights[e - q] = 0.5f * (m.heights[q] + m.heights[e - q]);
    }
  if (planted == "file") m.heights[plantAt] += 1;
  if (planted == "kept") m.heights[plantAt] += 3, m.heights[last - plantAt] += 3;
  if (land.turn.on && !centred) std::printf("  note: the game's map does not lie around fair's middle: its two sides are not the same\n");
  // Masks: the game lays layer over layer, so each one's number is its part of itself and all below it.
  static const int order[9] = {1, 2, 3, 7, 6, 5, 4, 0, 8};  // mapio's ground, lowest first, in Maps' numbers
  m.maskSize = int(g.Num("masks", 2048));
  const size_t s = m.maskSize;
  for (auto& k : m.masks) k.resize(s * s);
  Parallel(int(s), [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (size_t i = 0; i < s; i++) {
        const double x = x0 + (i + 0.5) * m.cells / s, z = z0 + (j + 0.5) * m.cells / s;
        float below = Sample(maps.share[order[0]], x, z);
        for (int k = 1; k < 9; k++) {
          const float v = Sample(maps.share[order[k]], x, z);
          below += v;
          m.masks[k - 1][j * s + i] = uint8_t(std::lround(255 * (below > 1e-5f ? v / below : 0)));
        }
      }
  });
  // The light's normals: our finer ground, and in bare rock cracks finer still.
  m.normalSize = int(g.Num("normals", 2048));
  const float rough = float(g.Num("rock_grain", 0.35));
  const size_t t = m.normalSize;
  m.nx.resize(t * t);
  m.nz.resize(t * t);
  const double texel = double(m.cells) / t, e = std::max(texel, land.a.cell * 0.5);
  Parallel(int(t), [&](int a, int b) {
    for (int j = a; j < b; j++)
      for (size_t i = 0; i < t; i++) {
        const double x = x0 + (i + 0.5) * texel, z = z0 + (j + 0.5) * texel;
        const float rock = Sample(maps.share[1], x, z) + Sample(maps.share[2], x, z);
        auto h = [&](double px, double pz) {
          float v = SampleSmooth(ground, px, pz);
          if (rock > 0.05f && rough > 0) v += rock * rough * Fbm(px / 2.1, pz / 2.1, seed + 601, 3);
          return v;
        };
        const float dx = (h(x + e, z) - h(x - e, z)) / float(2 * e), dz = (h(x, z + e) - h(x, z - e)) / float(2 * e);
        const float l = std::sqrt(1 + dx * dx + dz * dz);
        m.nx[j * t + i] = -dx / l;
        m.nz[j * t + i] = -dz / l;
      }
  });
  // A building of one cell stands in that cell's middle: mass and hydrocarbon points too, or what is built there stands beside its point.
  auto points = [&](const char* name, std::vector<GameMap::Point>* to, bool middle) {
    if (const Json* l = g.Find(name))
      for (auto& p : l->list) {
        auto v = p.Numbers();
        if (v.size() != 2) throw std::runtime_error("settings: a place is [x, z]");
        auto put = [&](double x, double z) { to->push_back(middle ? GameMap::Point{float(std::floor(x) + 0.5), float(std::floor(z) + 0.5)} : GameMap::Point{float(x), float(z)}); };
        const double x = v[0] - x0, z = v[1] - z0;
        put(x, z);
        if (land.turn.on) put(2 * (land.turn.x - x0) - (middle ? std::floor(x) + 0.5 : x), 2 * (land.turn.z - z0) - (middle ? std::floor(z) + 0.5 : z));  // the other side's
      }
  };
  points("starts", &m.starts, false);
  points("mass", &m.mass, true);
  points("hydrocarbon", &m.hydrocarbon, true);
  std::string why;
  if (!WriteGameMap(folder, m, &why)) throw std::runtime_error("the map: " + why);
  {  // the renderer reads these layers' pictures from the side on steep faces; from above they are drawn out downward ([] switches it off)
    const Json* l = g.Find("rock_from_the_side");
    const std::vector<double> side = l ? l->Numbers() : std::vector<double>{0, 1};
    const std::string look = folder + "/" + m.name + "/look.json";
    std::string text;
    for (double k : side) text += (text.empty() ? "" : ", ") + std::to_string(int(k));
    if (!text.empty()) text = "\"rock_from_the_side\": [" + text + "]";
    if (g.Find("scenery_lod")) {  // (left out: the renderer goes by the number of the map's props)
      char n[48];
      std::snprintf(n, sizeof n, "%s\"scenery_lod\": %g", text.empty() ? "" : ", ", g.Num("scenery_lod", 1));
      text += n;
    }
    if (!text.empty()) { text = "{ " + text + " }\n"; WriteWhole(look, text.data(), text.size()); }
  }
  if (const std::string plants = Plants(g, scenery.GamePath("models", "/maps/SETONS_R/env/props/"), scenery.GamePath("tree_models", "/maps/TX_SCENERY/env/trees/")); !plants.empty()) {
    const std::string over = folder + "/" + m.name + "/overlay", text = "{\"version\": 1, \"props\": {\n  " + plants + "\n}}\n";
    std::filesystem::create_directories(over);
    WriteWhole(over + "/materials.json", text.data(), text.size());
  }
  {  // which scanned material each layer is: the renderer reads it where its own list does not name the map (one entry of that list, paths in lower case)
    std::string lower = m.name, text = "{\n";
    for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    char line[320];
    for (auto& l : m.ground) {
      if (l.material.empty()) continue;
      std::snprintf(line, sizeof line, "  \"/maps/%s/env/layers/%s_albedo.dds\": {\"material\": \"%s\", \"scale\": %g, \"ground\": \"%s\"},\n", lower.c_str(), l.name.c_str(), l.material.c_str(), double(l.scale), l.kind.c_str());
      text += line;
    }
    text += "  \"mud\": \"" + g.Name("mud", "setonsr_mud") + "\"\n}\n";
    WriteWhole(folder + "/" + m.name + "/ground.json", text.data(), text.size());
  }
  MapReport r;
  if (!CheckGameMap(folder, m.name, &r, &why)) throw std::runtime_error("the map's check: " + why);
  std::printf("map %s: %.1f %% dry, %.1f %% of it crossable, %.1f %% in one piece, %d faults\n", m.name.c_str(), r.dry, r.dryCrossable, r.largestPiece, r.faults);
  for (auto& f : r.findings) std::printf("  %s\n", f.c_str());
  // A fair map: the land itself was the same on both sides, before it was made so to the last bit, and every height in the FILE is the one on the other side.
  size_t uneven = 0;
  if (r.heights.size() != m.heights.size()) throw std::runtime_error("the map's check: the file holds another number of heights");
  if (land.turn.on && centred) {
    for (size_t q = 0; q < r.heights.size() / 2; q++) uneven += r.heights[q] != r.heights[last - q];
    std::printf("both sides: at the ends of the steps, before they were made the same, %.3f apart at most (%s: %zu points by more than 1); at the end %.5f, %zu heights in the file differ\n", double(land.apart.most), land.apartIn, land.apart.points, double(most), uneven);
    if (apart) std::printf("  FAULT  %zu heights of the land differ from the other side's:%s\n", apart, where.c_str());
    if (uneven) std::printf("  FAULT  %zu heights in the file differ from the other side's\n", uneven);
  }
  if (made) {
    made->faults = r.faults + (uneven > 0) + (apart > 0);
    made->x0 = x0; made->z0 = z0; made->cells = m.cells;
    made->heights.resize(r.heights.size());  // (as the map file holds them)
    for (size_t q = 0; q < r.heights.size(); q++) made->heights[q] = float(r.heights[q]) / 128;
    for (auto* l : {&m.starts, &m.mass, &m.hydrocarbon}) for (auto& p : *l) made->points.push_back({p.x, p.z});
  }
}

void WriteSurround(const DecorMap& made, const std::string& folder, const std::string& name, const Land& land, const Maps& maps, const Land& inner, const Maps& innerMaps, const Field* woods, const Json& scenery, uint32_t seed) {
  const Area& a = land.a;
  Field h = land.Ground(), share[9];
  for (int k = 0; k < 9; k++) share[k] = maps.share[k];
  {  // near the map the finer land goes on, so that both are the same at the edge
    const Field fine = inner.Ground();
    const double x0 = made.x0, z0 = made.z0, size = made.cells;
    const Area& f = inner.a;
    const double room = std::min(std::min(x0 - f.x0, z0 - f.z0), std::min(f.X(f.nx - 1) - x0 - size, f.Z(f.nz - 1) - z0 - size)) - 2;
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          const double x = a.X(i), z = a.Z(j);
          const double out = std::max(std::max(x0 - x, x - x0 - size), std::max(z0 - z, z - z0 - size));
          if (out > room || room <= 0) continue;
          const float own = 1 - Smooth(float(room * 0.35), float(room), float(out));
          h.at(i, j) = Mix(h.at(i, j), Sample(fine, x, z), own);
          for (int k = 0; k < 9; k++) share[k].at(i, j) = Mix(share[k].at(i, j), Sample(innerMaps.share[k], x, z), own);
        }
    });
  }
  const size_t n = a.size();
  std::vector<uint8_t> high(n * 2), one(n * 4), two(n * 4), wood(n);
  // Layers by their number in the map: 0 rock_pale, 1 rock, 2 scree, 3 pebbles, 4 sand, 5 forest_floor, 6 grass_dry, 7 grass, 8 snow.
  static const int first[4] = {1, 2, 3, 7}, second[4] = {4, 6, 8, 5};
  static const int mine[9] = {1, 2, 3, 7, 6, 5, 4, 0, 8};
  for (size_t i = 0; i < n; i++) {
    const int v = int(std::clamp(std::lround(double(h.v[i]) * 128), 0L, 65535L));
    high[2 * i] = uint8_t(v >> 8);
    high[2 * i + 1] = uint8_t(v);
    int left = 255;
    auto put = [&](int layer) { const int b = std::min(left, int(std::lround(255 * share[mine[layer]].v[i]))); left -= b; return uint8_t(b); };
    for (int k = 0; k < 4; k++) one[4 * i + k] = put(first[k]);
    for (int k = 0; k < 4; k++) two[4 * i + k] = put(second[k]);
  }
  const std::string base = folder + "/" + name + "_surround";
  if (!WritePng(base + "_heights.png", a.nx, a.nz, 1, high.data(), 16) || !WritePng(base + "_masks.png", a.nx, a.nz, 4, one.data()) || !WritePng(base + "_masks2.png", a.nx, a.nz, 4, two.data()))
    throw std::runtime_error("the surround's pictures cannot be written");
  if (woods && !woods->v.empty()) {
    for (size_t i = 0; i < n; i++) wood[i] = uint8_t(std::lround(255 * Smooth(0.3f, 0.65f, woods->v[i])));
    if (!WritePng(base + "_forest.png", a.nx, a.nz, 1, wood.data())) throw std::runtime_error("the surround's pictures cannot be written");
  }
  const std::string forest = woods && !woods->v.empty() ? "  \"forest\": \"" + name + "_surround_forest.png\", \"forest_floor\": 5, \"forest_colour\": [0.085, 0.145, 0.075],\n" : "";
  // Trees and rock on the land outside, as far as they show.
  const Json* around = scenery.Find("around");
  const bool planted = around && scenery.Flag("on", true) && around->Flag("on", true);
  if (planted) {
    Land out = land;
    Maps outMaps = maps;
    for (int k = 0; k < 9; k++) outMaps.share[k] = share[k];
    DecorMap window;
    const int reach = int(around->Num("reach", 400));
    window.x0 = made.x0 - reach; window.z0 = made.z0 - reach; window.cells = made.cells + 2 * reach;
    if (window.x0 < a.x0 || window.z0 < a.z0 || window.x0 + window.cells > a.X(a.nx - 1) || window.z0 + window.cells > a.Z(a.nz - 1)) throw std::runtime_error("settings: scenery.around.reach goes past the land around");
    window.heights.resize(size_t(window.cells + 1) * (window.cells + 1));
    for (size_t i = 0; i < n; i++) { const float r = float(std::lround(double(h.v[i]) * 128)) / 128; h.v[i] = r; out.rock.v[i] = r - out.soil.v[i]; }  // (as its picture holds them)
    Parallel(window.cells + 1, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i <= window.cells; i++) window.heights[size_t(j) * (window.cells + 1) + i] = Sample(h, window.x0 + i, window.z0 + j);
    });
    DecorateAround(scenery, *around, seed, out, outMaps, window, reach, base + "_decor.bin");
  }
  const std::string trees = planted ? "  \"decor\": \"" + name + "_surround_decor.bin\", \"decor_trees\": [150, " + std::to_string(int(around->Num("reach", 400))) + "],\n" : "";
  std::string text(2048 + 6 * name.size() + forest.size() + trees.size(), '\0');
  text.resize(size_t(std::snprintf(text.data(), text.size(), "{ \"version\": 1, \"map\": \"%s\",\n%s%s  \"near\": { \"heights\": \"%s_surround_heights.png\", \"samples\": %d, \"units_per_sample\": %g, \"origin\": [%g, %g], \"height_scale\": 0.0078125 },\n"
               "  \"water\": { \"level\": %g },\n  \"masks\": { \"file\": \"%s_surround_masks.png\", \"samples\": %d, \"r\": 1, \"g\": 2, \"b\": 3, \"a\": 7, \"rest\": 0 },\n"
               "  \"masks2\": { \"file\": \"%s_surround_masks2.png\", \"samples\": %d, \"r\": 4, \"g\": 6, \"b\": 8, \"a\": 5 } }\n",
               name.c_str(), forest.c_str(), trees.c_str(), name.c_str(), a.nx, a.cell, a.x0, a.z0, double(land.water), name.c_str(), a.nx, name.c_str(), a.nx)));
  WriteWhole(base + ".json", text.data(), text.size());
}

}  // namespace terrain
