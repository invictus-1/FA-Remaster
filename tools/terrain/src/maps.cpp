// Step 5: maps out of what happened, and from them which ground lies where. And the coast, which needs the same measures.
#include "land.h"

namespace terrain {

const char* const Maps::kNames[9] = {"grass", "rock", "rock2", "scree", "dry_grass", "forest_floor", "sand", "pebbles", "snow"};

void ShapeCoast(const Json& c, uint32_t seed, Land* land) {
  if (!c.Flag("on", true)) return;
  land->KeepAll();  // (what the rain washed off the ground kept for armies comes back first, so that the shore is drawn where it stays)
  const Area a = land->a;
  const float water = land->water;
  const float beach = float(c.Num("beach", 9)), rise = float(c.Num("beach_rise", 0.11)), deep = float(c.Num("deep", 13)), falls = float(c.Num("falls", 0.22));
  Field g = land->Ground();
  {  // the waves round off what is small along a low shore
    const Field soft = Blur(g, c.Num("round", 4)), broad = Blur(g, 14);
    for (size_t i = 0; i < a.size(); i++) {
      const float k = (1 - Smooth(0.8f, 3.5f, std::fabs(g.v[i] - water))) * (1 - Smooth(5, 16, broad.v[i] - water)) * (1 - land->holding.v[i]);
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
        const float low = 1 - Smooth(4, 14, broad.v[q] - water);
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
  Even(land->turn, &land->rock);
  Even(land->turn, &land->soil);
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
  const float w = land.water, bands = float(s.Num("bands", 0)), arms = float(s.Num("arms", 0));  // bands: the softer beds in the second rock's colour; arms: traces of old river arms in the level ground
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
        take(4, std::max(0.8f * arm, 0.34f * Smooth(-0.1f, 0.6f, 0.6f * Fbm(x / 7, z / 7, seed + 515, 3) + 0.7f * Fbm(x / 27, z / 27, seed + 518, 3)) * (1 - high)));
        const float moist = 0.6f * std::exp(-river.v[q] / 40) * (1 - Smooth(0.2f, 0.5f, slope)) - 0.32f * Smooth(45, 150, river.v[q]), knoll = 0.4f * Smooth(-1.5f, 5, g.v[q] - country.v[q]) - 0.1f, dune = 0.35f * (1 - Smooth(sandTo + 1, sandTo + 3.2f, over));
        take(4, std::max(high, 0.75f * Smooth(0.05f, 0.75f, dryness + 0.35f * n + 0.3f * Fbm(x / 170, z / 170, seed + 504, 3) + meadows * Fbm(x / 58, z / 58, seed + 519, 4) + 0.9f * (slope - 0.3f) - 0.35f * shade + knoll + dune - moist)));
        take(5, 0.5f * Smooth(0.18f, 0.6f, -n - 0.05f * m->hollow.v[q]) * (1 - high));
        m->share[0].v[q] += left;
      }
  });
}

}  // namespace terrain
