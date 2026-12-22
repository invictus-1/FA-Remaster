// Step 5: maps out of what happened, and from them which ground lies where. And the coast, which needs the same measures.
#include "land.h"

namespace terrain {

const char* const Maps::kNames[9] = {"grass", "rock", "rock2", "scree", "dry_grass", "forest_floor", "sand", "pebbles", "snow"};

// Rock breaks along joints into blocks: a number of its own for each, -0.5 to 0.5, with straight edges between them.
static float Block(double x, double z, double wide, uint32_t seed) {
  {  // (a joint is no ruled line)
    const double w = wide / 2.2, bx = 0.16 * wide * Noise(x / w, z / w, seed + 3), bz = 0.16 * wide * Noise(x / w, z / w, seed + 4);
    x += bx, z += bz;
  }
  const double u = (0.92 * x + 0.39 * z) / wide, v = (-0.39 * x + 0.92 * z) / (1.35 * wide);
  const int ci = int(std::floor(u)), cj = int(std::floor(v));
  double best = 1e9;
  float is = 0;
  for (int j = cj - 1; j <= cj + 1; j++)
    for (int i = ci - 1; i <= ci + 1; i++) {
      const double a = std::fabs(i + 0.2 + 0.6 * Hash01(i, j, seed) - u), b = std::fabs(j + 0.2 + 0.6 * Hash01(i, j, seed + 1) - v), d = std::max(a, b) + 0.3 * std::min(a, b);
      if (d < best) best = d, is = Hash01(i, j, seed + 2) - 0.5f;
    }
  return is;
}

// Where high land meets the open sea, the waves cut into it: the face falls in and moves back, the farthest where the rock is weak, and leaves a shelf of
// bare rock a little above and below the water. Points take the waves from both sides and stay bare; coves lie calm and gather a beach. What was hardest stays as stacks.
static void SeaCliffs(const Json& c, uint32_t seed, Land* land) {
  const float amount = float(c.In("cliffs", 0, 0, 1)), reach = float(c.In("cliffs_reach", 13, 1, 60)), step = float(c.In("cliffs_ledges", 6, 1, 40)), sheer = float(c.In("cliffs_steep", 4.6, 1, 20)), stacks = float(c.In("stacks", 0.5, 0, 1));
  if (amount <= 0) return;
  const Area a = land->a;
  const float water = land->water;
  const Turn& turn = land->turn;
  const Field g = land->Ground();
  Grid<uint8_t> sea(a), ground(a);  // the open sea and what hangs together with it; no ponds
  std::vector<int> todo;
  for (size_t i = 0; i < a.size(); i++) if (land->sea.v[i] && g.v[i] <= water) { sea.v[i] = 1; todo.push_back(int(i)); }
  while (!todo.empty()) {
    const int q = todo.back(), x = q % a.nx, z = q / a.nx;
    todo.pop_back();
    const int u[4] = {x + 1, x - 1, x, x}, v[4] = {z, z, z + 1, z - 1};
    for (int k = 0; k < 4; k++)
      if (u[k] >= 0 && v[k] >= 0 && u[k] < a.nx && v[k] < a.nz && !sea.at(u[k], v[k]) && g.at(u[k], v[k]) <= water) { sea.at(u[k], v[k]) = 1; todo.push_back(v[k] * a.nx + u[k]); }
  }
  for (size_t i = 0; i < a.size(); i++) ground.v[i] = !sea.v[i];
  Field toSea = DistanceInside(ground), toLand = DistanceInside(sea);
  Even(turn, &toSea);
  Even(turn, &toLand);
  // How high the land behind the shore stands, and how open the shore lies: read at the shore, and carried inland and out from there.
  Field up(a), dry(a), wet(a), line(a), kept(a);
  for (size_t i = 0; i < a.size(); i++) {
    dry.v[i] = ground.v[i]; wet.v[i] = sea.v[i]; up.v[i] = ground.v[i] ? std::max(0.0f, g.v[i] - water) : 0;
    line.v[i] = std::max(toSea.v[i], toLand.v[i]) < 1.5f * a.cell ? 1.0f : 0.0f;
    kept.v[i] = land->holding.v[i] > 0 ? 1.0f : 0.0f;
  }
  up = Blur(up, 12); dry = Blur(dry, 12); wet = Blur(wet, 22); kept = Blur(kept, 8);
  Field high(a), open(a);
  for (size_t i = 0; i < a.size(); i++) { high.v[i] = line.v[i] * up.v[i] / std::max(1e-3f, dry.v[i]); open.v[i] = line.v[i] * wet.v[i]; }
  {  // near the shore what lies next to it counts; farther in, as far as a face can go back and its ledges reach, a wider mean takes over without a seam
    const double far = 10 + 0.75 * (1.4 * reach + 28);
    const Field h = Blur(high, far), o = Blur(open, far), l = Blur(line, far);
    high = Blur(high, 10); open = Blur(open, 10); line = Blur(line, 10);
    for (size_t i = 0; i < a.size(); i++) { high.v[i] += 0.02f * h.v[i]; open.v[i] += 0.02f * o.v[i]; line.v[i] += 0.02f * l.v[i]; }
  }
  Field strong(a), point(a);
  for (size_t i = 0; i < a.size(); i++) {
    if (line.v[i] < 1e-7f) continue;
    point.v[i] = Smooth(0.42f, 0.52f, open.v[i] / line.v[i]);
    strong.v[i] = std::min(1.0f, amount) * Smooth(4.5f, 9, high.v[i] / line.v[i]) * (1 - Smooth(0.02f, 0.3f, kept.v[i])) * (1 - land->holding.v[i]);
  }
  Even(turn, &strong);  // (these look far around them, on a side where the land ends sooner than on the other too)
  Even(turn, &point);
  land->shelf = Field(a);
  land->cliff = Field(a);
  // A stack: a pillar with steep sides, a few units out from a point.
  auto stack = [&](double x, double z) {
    const double wide = 26;
    const int ci = int(std::floor(x / wide)), cj = int(std::floor(z / wide));
    float most = 0;
    for (int j = cj - 1; j <= cj + 1; j++)
      for (int i = ci - 1; i <= ci + 1; i++) {
        if (Hash01(i, j, seed + 420) > stacks) continue;
        const double px = (i + 0.15 + 0.7 * Hash01(i, j, seed + 421)) * wide, pz = (j + 0.15 + 0.7 * Hash01(i, j, seed + 422)) * wide;
        const int u = int(std::lround((px - a.x0) / a.cell)), v = int(std::lround((pz - a.z0) / a.cell));
        if (u < 0 || v < 0 || u >= a.nx || v >= a.nz || strong.at(u, v) < 0.6f || point.at(u, v) < 0.5f || toLand.at(u, v) > 11 || toSea.at(u, v) > 3) continue;
        const float r = 2.4f + 2.6f * Hash01(i, j, seed + 423), tall = r * (1.5f + 1.3f * Hash01(i, j, seed + 424));
        // Squarish and longer one way, broken along the joints, a flat top that leans with the beds, and a skirt of rubble.
        const double turned = 3.1416 * Hash01(i, j, seed + 429), cx = std::cos(turned), sz = std::sin(turned), ax = std::fabs((x - px) * cx + (z - pz) * sz) / 1.3, bz = std::fabs((z - pz) * cx - (x - px) * sz);
        const float d = float(0.6 * std::max(ax, bz) + 0.4 * std::hypot(ax, bz)) / r + 0.3f * Block(x, z, 2.2, seed + 425) + 0.12f * Noise(x / 3, z / 3, seed + 430);
        const float top = tall * (1 + 0.35f * Block(x, z, 3.1, seed + 426)) + 0.12f * float((x - px) * 0.8 + (z - pz) * 0.6);
        if (d < 1.5f) most = std::max(most, top * (1 - Smooth(0.72f, 1.08f, d)) + 1.1f * (1 - Smooth(0.9f, 1.5f, d)));
      }
    return most;
  };
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const size_t q = size_t(j) * a.nx + i;
        const float by = Smooth(0.08f, 0.4f, strong.v[q]);
        if (by <= 0) continue;
        const double x = a.X(i), z = a.Z(j);
        const float bare = Clamp01(point.v[q] + 0.35f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 13, z / 13, seed + 411, 2); }));
        float now = g.v[q];
        if (sea.v[q]) {
          const float s = turn.Even(x, z, stack);
          if (s > 0.3f) now = std::max(now, water - 0.6f + s);
          land->shelf.v[q] = by * bare * (1 - Smooth(5, 12, toLand.v[q]));
          land->cliff.v[q] = Smooth(0.3f, 0.8f, s);  // (a stack: no beach takes it off again)
        } else {
          const float d = toSea.v[q];
          const float weak = turn.Even(x, z, [&](double x, double z) { return 0.5f + 0.8f * Fbm(x / 34, z / 34, seed + 412, 2); });
          const float cleft = turn.Even(x, z, [&](double x, double z) { return 1 - Smooth(0.0f, 0.17f, std::fabs(Noise(x / 17 + 2 * Noise(x / 40, z / 40, seed + 414), z / 17, seed + 413))); });
          const float edge = turn.Even(x, z, [&](double x, double z) { return 2.0f * Fbm(x / 14, z / 14, seed + 415, 2) + 2.2f * Block(x, z, 6.5, seed + 416) + 0.8f * Block(x, z, 2.6, seed + 428); });
          const float back = strong.v[q] * reach * std::clamp(0.45f + 0.75f * weak, 0.3f, 1.4f) + 4.5f * cleft * strong.v[q];  // how far the face went back
          const float t = d - back + edge;
          // (the shelf stands a little out of the water at the foot of the face and lies under it farther out: there the sea comes up to the rock)
          const float shelf = Mix(0.4f, -0.75f, Smooth(1.5f, 6, -t)) + 0.5f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 4.5, z / 4.5, seed + 417, 3); });
          const float foot = water + Mix(0.05f + 0.13f * d, shelf, bare);
          const float want = foot + sheer * std::max(0.0f, t);
          now = Mix(g.v[q], std::min(g.v[q], want), by);
          // Its beds: the hard ones stand upright, on the soft ones between them lies a ledge. A ledge breaks off here and goes on there.
          const float upTo = 1 - Smooth(back + 14, back + 24, d), over = now - foot;
          if (over > 0.5f && upTo > 0) {
            const float lie = turn.Even(x, z, [&](double x, double z) { return 0.09f * float(x) + 0.05f * float(z) + 2.2f * Fbm(x / 45, z / 45, seed + 418, 2) + 0.5f * Noise(x / 5, z / 5, seed + 427); });
            const float worn = turn.Even(x, z, [&](double x, double z) { return Smooth(-0.45f, 0.1f, Noise(x / 11, z / 11, seed + 419)); });
            auto beds = [&](float h, float thick, float flat) { const float u = (h + lie) / thick, k = std::floor(u); return (k + 0.5f * flat * (u - k) + (1 - 0.5f * flat) * Smooth(flat, 1.0f, u - k)) * thick - lie; };
            const float cut = std::max(beds(now, step, 0.5f), foot);
            now = Mix(now, cut, by * upTo * worn * Smooth(0.5f, 2.5f, over));
          }
          land->shelf.v[q] = by * bare * (1 - Smooth(0, 2, t));
          land->cliff.v[q] = by * (1 - Smooth(back + 8, back + 16, d));
        }
        const float move = now - g.v[q], left = std::max(0.0f, land->soil.v[q] + std::min(0.0f, move));
        if (move == 0) continue;
        const float soil = Mix(left, std::min(left, sea.v[q] ? 0.5f : 0.3f), by * Smooth(0, 0.5f, std::fabs(move)));
        land->rock.v[q] = now - soil;
        land->soil.v[q] = soil;
      }
  });
  {  // What the waves left narrower than about 3.5 units has long fallen: the land is what a disc of that size, moved about below it, can touch. So no thin
    // sheets and no needles; what stands alone has a flat top.
    const Field now = land->Ground();
    const float r = 1.75f;
    std::vector<std::pair<int, int>> disc;
    for (int v = -int(r / a.cell); v <= int(r / a.cell); v++)
      for (int u = -int(r / a.cell); u <= int(r / a.cell); u++) if (std::hypot(u, v) * a.cell <= r + 1e-6) disc.push_back({u, v});
    auto cut = [&](size_t q) { return land->cliff.v[q] > 0 || land->shelf.v[q] > 0; };
    Field low = now;
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++)
          if (float& h = low.at(i, j); cut(size_t(j) * a.nx + i)) for (auto [u, v] : disc) h = std::min(h, now.Near(i + u, j + v));
    });
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          const size_t q = size_t(j) * a.nx + i;
          if (!cut(q)) continue;
          float h = -1e9f;
          for (auto [u, v] : disc) h = std::max(h, low.Near(i + u, j + v));
          const float over = now.v[q] - h - 0.25f;  // (small roughness stays)
          if (over > 0) land->rock.v[q] -= over * std::max(land->cliff.v[q], land->shelf.v[q]);
        }
    });
  }
  land->EvenOut("sea cliffs");
}

void ShapeCoast(const Json& c, uint32_t seed, Land* land) {
  if (!c.Flag("on", true)) return;
  land->KeepAll();  // (what the rain washed off the ground kept for armies comes back first, so that the shore is drawn where it stays)
  const Area a = land->a;
  const float water = land->water;
  const float beach = float(c.Num("beach", 9)), rise = float(c.Num("beach_rise", 0.11)), deep = float(c.Num("deep", 13)), falls = float(c.Num("falls", 0.22));
  SeaCliffs(c, seed, land);
  const bool cut = !land->cliff.v.empty();
  Field g = land->Ground();
  {  // the waves round off what is small along a low shore
    const Field soft = Blur(g, c.Num("round", 4)), broad = Blur(g, 14);
    for (size_t i = 0; i < a.size(); i++) {
      const float k = (1 - Smooth(0.8f, 3.5f, std::fabs(g.v[i] - water))) * (1 - Smooth(5, 16, broad.v[i] - water)) * (1 - land->holding.v[i]) * (cut ? 1 - std::max(land->cliff.v[i], land->shelf.v[i]) : 1);
      const float now = Mix(g.v[i], soft.v[i], k), by = now - g.v[i];
      const float soil = std::max(0.0f, land->soil.v[i] + by);
      land->rock.v[i] += by - (soil - land->soil.v[i]);
      land->soil.v[i] = soil;
    }
    land->KeepAll();  // (rounding must not push the rim of kept ground under water)
    g = land->Ground();
  }
  Grid<uint8_t> dry(a), wet(a);
  for (size_t i = 0; i < a.size(); i++) { dry.v[i] = g.v[i] > water; wet.v[i] = !dry.v[i]; }
  Field onLand = DistanceInside(dry), atSea = DistanceInside(wet);
  Field broad = Blur(g, 14);
  Field kept(a);  // near ground kept for armies, its faint rim counted in full
  for (size_t i = 0; i < a.size(); i++) kept.v[i] = land->holding.v[i] > 0 ? 1.0f : 0.0f;
  kept = Blur(kept, 8);
  {  // no crease in the sea floor halfway between two shores
    const Field soft = Blur(atSea, 12);
    for (size_t i = 0; i < a.size(); i++) atSea.v[i] = Mix(atSea.v[i], soft.v[i], Smooth(4, 24, atSea.v[i]));
  }
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const size_t q = size_t(j) * a.nx + i;
        const double x = a.X(i), z = a.Z(j);
        const float free = 1 - land->holding.v[q];
        // Low shores get sand, high ones stay rock.
        const float low = (1 - Smooth(4, 14, broad.v[q] - water)) * (cut ? 1 - land->cliff.v[q] : 1);
        const float width = beach * (1 + 0.5f * land->turn.Even(x, z, [&](double x, double z) { return Noise(x / 45, z / 45, seed + 401); }));
        if (dry.v[q]) {
          const float d = onLand.v[q];
          const float flat = water + rise * d;
          const float k = low * (1 - Smooth(width * 0.7f, width * 1.8f, d)) * free;
          const float want = Mix(g.v[q], std::min(g.v[q], flat + 0.15f), k);
          float cut = g.v[q] - want;
          const float soil = std::min(cut, land->soil.v[q]);
          land->soil.v[q] -= soil;
          land->rock.v[q] -= cut - soil;
          if (k > 0.3f) { land->rock.v[q] -= 0.4f; land->soil.v[q] += 0.4f; }
        } else {
          const float d = atSea.v[q];
          const float gentle = d < width * 1.4f ? rise * d : rise * width * 1.4f + falls * (d - width * 1.4f);
          const float steep = 0.75f * d;
          float down = Mix(steep, gentle, low);
          down = deep * (1 - std::exp(-down / deep)) * (1 + 0.12f * land->turn.Even(x, z, [&](double x, double z) { return Fbm(x / 60, z / 60, seed + 402, 4); }));
          const float bed = water - down;
          const float t = std::min(1.0f, d / 6);
          float now = Mix(std::min(g.v[q], water - 0.05f), bed, t);
          const float wade = std::max(low, Smooth(0.03f, 0.2f, kept.v[q]));  // no step under water where armies wade ashore
          if (wade > 0) now = std::max(now, Mix(now, water - 0.05f - std::min(0.35f * std::max(0.0f, d - 0.5f), 0.2f + rise * d), wade * (1 - Smooth(12, 24, d))));
          land->rock.v[q] = now - 0.5f;
          land->soil.v[q] = 0.5f;
        }
      }
  });
  land->EvenOut("coast");
}

void MakeMaps(const Json& s, uint32_t seed, const Land& land, Maps* m) {
  const Area a = land.a;
  const Field g = land.Ground();
  const Field wide = Blur(g, 10), calm = Blur(g, 1.6), loose = Blur(land.soil, 0.8), ran = Blur(land.stream, 0.6);
  m->slope = Field(a);
  m->hollow = Field(a);
  m->sun = Field(a);
  for (auto& f : m->share) f = Field(a);
  const float treeLine = float(s.Num("grass_to", 62)), snowFrom = float(s.Num("snow_from", 0)), snowSteep = float(s.Num("snow_steep", 1.0)), dryness = float(s.Num("dry", 0.5)), meadows = float(s.Num("meadows", 0.35)), sandTo = float(s.Num("sand_to", 1.3));
  const float rockFrom = float(s.Num("rock_from", 0.75)), rockAll = float(s.Num("rock_all", 1.05));
  float bedFrom;  // a stream bed is where the most water passed: this share of the land
  {
    std::vector<float> all;
    for (size_t i = 0; i < a.size(); i += 7) if (g.v[i] > land.water + 1) all.push_back(ran.v[i]);
    if (all.empty()) all.push_back(1);
    const size_t at = size_t((1 - s.In("stream_share", 0.035, 0, 1)) * (all.size() - 1));
    std::nth_element(all.begin(), all.begin() + at, all.end());
    bedFrom = std::max(1e-4f, all[at]);
  }
  const float w = land.water, bands = float(s.Num("bands", 0)), arms = float(s.Num("arms", 0)), patches = float(s.In("patches", 0, 0, 1.5));  // patches: what grows on open ground lies in groups, not evenly; bands: the softer beds in the second rock's colour; arms: traces of old river arms in the level ground
  // Grass is green by the rivers and in hollows, dry on knolls, on slopes and behind the beach.
  const Field country = Blur(g, 40);
  Field river(a, 1e6f);
  if (!land.bed.v.empty()) {
    Grid<uint8_t> away(a);
    bool any = false;
    for (size_t i = 0; i < a.size(); i++) { away.v[i] = land.bed.v[i] < 0.5f; any |= !away.v[i]; }
    if (any) river = DistanceInside(away);
  }
  Parallel(a.nz, [&](int from, int to) {
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        const size_t q = size_t(j) * a.nx + i;
        const double x = a.X(i), z = a.Z(j);
        const float ex = (calm.Near(i + 1, j) - calm.Near(i - 1, j)) / float(2 * a.cell), ez = (calm.Near(i, j + 1) - calm.Near(i, j - 1)) / float(2 * a.cell);
        const float slope = std::sqrt(ex * ex + ez * ez);
        m->slope.v[q] = slope;
        m->hollow.v[q] = g.v[q] - wide.v[q];
        // How much sky a place sees: the horizon in 12 directions.
        float open = 0;
        for (int k = 0; k < 12; k++) {
          const float cx = std::cos(k * 0.5235988f), cz = std::sin(k * 0.5235988f);
          float up = 0;
          for (float d = 1.5f; d < 60; d *= 1.55f) {
            const float o = g.Near(i + int(std::lround(cx * d / a.cell)), j + int(std::lround(cz * d / a.cell)));
            up = std::max(up, (o - g.v[q]) / d);
          }
          open += 1 - up / std::sqrt(1 + up * up);
        }
        m->sun.v[q] = open / 12;

        const float over = g.v[q] - w;
        const float wobble = 0.16f * Fbm(x / 9, z / 9, seed + 501, 4) + 0.12f * Fbm(x / 40, z / 40, seed + 502, 3);
        const float n = Fbm(x / 22, z / 22, seed + 503, 4);
        float left = 1;
        auto take = [&](int k, float share) { share = Clamp01(share) * left; m->share[k].v[q] += share; left -= share; };
        const float bare = Smooth(rockFrom, rockAll, slope + wobble - 0.35f * std::min(1.0f, loose.v[q]));
        // By the sea: sand where it is flat, pebbles where it is not.
        if (over < sandTo + 4) {  // (its edge swings wide along the shore and is frayed finely, with tufts of grass in the sand)
          const float shore = 1 - Smooth(sandTo - 0.8f, sandTo + 1.1f, over + 1.1f * Fbm(x / 70, z / 70, seed + 516, 2) + 0.7f * Fbm(x / 5, z / 5, seed + 517, 3));
          const float shelf = land.shelf.v.empty() ? 0 : land.shelf.v[q];
          if (shelf > 0) {  // a shelf the waves keep bare: dark wet rock, stones in its hollows, no sand
            take(2, shelf * Smooth(-0.45f, 0.1f, 0.8f * n + 2 * wobble + 0.35f));
            take(7, shelf);
          }
          take(6, shore * (1 - Smooth(0.3f, 0.5f, slope)));
          take(7, shore * (1 - bare));
        }
        if (snowFrom > 0) {  // it stays on ledges, in hollows and on the shaded side; steep rock shakes it off, the less the higher
          const float up = over + 45 * wobble + 22 * n + 30 * Fbm(x / 70, z / 70, seed + 505, 3) - 1.6f * m->hollow.v[q] + 16 * (ez / std::sqrt(1 + slope * slope)), thick = Smooth(snowFrom, snowFrom + 90, up);
          take(8, Smooth(snowFrom, snowFrom + 22, up) * (1 - Smooth(snowSteep * (0.8f + 0.7f * thick), snowSteep * (1.2f + 1.1f * thick), slope + wobble)));
        }
        // Bare rock: moss where it is low, damp and shaded; crumbled where a bed is soft.
        const float hard = land.beds.Hard(x, z, g.v[q]);
        const float shade = 0.5f + 0.5f * ez / std::sqrt(1 + slope * slope);  // (falls to the north: ez > 0)
        const float moss = (1 - Smooth(22, 55, over + 25 * wobble)) * Smooth(0.35f, 0.8f, 0.45f * shade + 0.35f * (1 - m->sun.v[q]) + 0.45f * n + 0.25f);
        if (!land.cliff.v.empty()) take(2, 0.9f * bare * land.cliff.v[q] * (1 - Smooth(1.0f, 2.8f, over + 4 * wobble)));  // (as far up as the spray keeps it dark)
        take(3, bare * 0.55f * Smooth(0.42f, 0.25f, hard) * (1 - Smooth(1.3f, 1.9f, slope)));
        take(2, bare * std::max(0.8f * moss, bands * Smooth(0.75f, 0.45f, hard + 0.6f * wobble)));
        take(1, bare);
        // Loose stones: below faces, where gravity laid them, and in stream beds.
        take(3, Smooth(0.3f, 1.2f, loose.v[q]) * Smooth(0.42f, 0.6f, slope + wobble));
        if (!land.bed.v.empty()) take(7, 1.2f * Smooth(0.5f, 1.3f, land.bed.v[q] + 0.5f * wobble) * (1 - Smooth(0.45f, 0.8f, slope)));
        take(7, 0.9f * Smooth(bedFrom, bedFrom * 2.5f, ran.v[q]) * Smooth(0.06f, 0.16f, slope) * (1 - Smooth(0.3f, 0.6f, slope)));  // (runnels on slopes; on level ground they are grown over)
        const float high = Smooth(treeLine * 0.65f, treeLine, over + 30 * wobble);
        take(3, high * 0.7f * Smooth(0.25f, 0.5f, slope + wobble));
        float arm = 0;
        if (arms > 0 && slope < 0.25f && over < 30) {  // a river that wandered leaves loops: gravel in their middle, thin dry grass beside it, more of them in some places
          const float wx = 16 * Fbm(x / 60, z / 60, seed + 511, 2), wz = 16 * Fbm(x / 60, z / 60, seed + 512, 2);
          const float lie = Fbm((x + wx) / 88, (z + wz) / 88, seed + 513, 2), keep = Smooth(-0.15f, 0.3f, Fbm(x / 120, z / 120, seed + 514, 2) + 0.35f * n) * (1 - Smooth(0.1f, 0.25f, slope)) * (1 - Smooth(18, 30, over));
          arm = arms * keep * (1 - Smooth(0.012f, 0.05f, std::fabs(lie) + 0.03f * n));
          take(7, 0.5f * arm * Smooth(0.45f, 0.95f, arm + 0.9f * wobble));
        }
        if (patches > 0 && slope < 0.55f) {  // Meadows: swathes along the wind, dark herbs where it is damp, stony places that hardly carry grass. Many in one stretch, none in the next.
          const float open = patches * (1 - Smooth(0.3f, 0.55f, slope)) * (1 - high) * Smooth(sandTo, sandTo + 2, over);
          const float px = float(x) + 13 * Fbm(x / 44, z / 44, seed + 521, 2), pz = float(z) + 13 * Fbm(x / 44, z / 44, seed + 522, 2), damp = std::exp(-river.v[q] / 60);
          auto stretch = [&](double wide, uint32_t k, float from) { return Smooth(from, from + 0.4f, Fbm(x / wide, z / wide, seed + k, 2)); };
          // stony: small, sharp-edged, in companies; its rim is dry
          const float bald = Fbm(px / 11, pz / 11, seed + 523, 4) - 0.43f + 0.14f * stretch(150, 524, 0.0f) - 0.3f * damp;
          take(3, open * 0.38f * Smooth(0, 0.16f, bald + 0.5f * wobble) * stretch(150, 524, 0.0f));
          take(4, open * 0.85f * Smooth(-0.2f, 0.02f, bald) * stretch(150, 524, 0.0f));
          // herbs and moss: dark, soft-edged, where water gathers
          take(5, open * 0.6f * Smooth(0.03f, 0.3f, Fbm(px / 27, pz / 27, seed + 525, 4) + 0.22f * damp) * std::max(stretch(190, 526, -0.15f), 0.8f * damp));
          // swathes of dry grass, three times as long as wide
          const float along = 0.83f * px + 0.56f * pz, over2 = -0.56f * px + 0.83f * pz;
          take(4, open * 0.95f * Smooth(-0.02f, 0.22f, Fbm(along / 62, over2 / 19, seed + 527, 4) - 0.25f * damp) * stretch(170, 528, -0.2f));
        }
        take(4, std::max(0.8f * arm, 0.34f * Smooth(-0.1f, 0.6f, 0.6f * Fbm(x / 7, z / 7, seed + 515, 3) + 0.7f * Fbm(x / 27, z / 27, seed + 518, 3)) * (1 - high)));
        const float moist = 0.6f * std::exp(-river.v[q] / 40) * (1 - Smooth(0.2f, 0.5f, slope)) - 0.32f * Smooth(45, 150, river.v[q]), knoll = 0.4f * Smooth(-1.5f, 5, g.v[q] - country.v[q]) - 0.1f, dune = 0.35f * (1 - Smooth(sandTo + 1, sandTo + 3.2f, over));
        take(4, std::max(high, 0.75f * Smooth(0.05f, 0.75f, dryness + 0.35f * n + 0.3f * Fbm(x / 170, z / 170, seed + 504, 3) + meadows * Fbm(x / 58, z / 58, seed + 519, 4) + 0.9f * (slope - 0.3f) - 0.35f * shade + knoll + dune - moist)));
        take(5, 0.5f * Smooth(0.18f, 0.6f, -n - 0.05f * m->hollow.v[q]) * (1 - high));
        m->share[0].v[q] += left;
      }
  });
}

}  // namespace terrain
