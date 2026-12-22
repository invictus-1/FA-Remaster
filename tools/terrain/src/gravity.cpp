// Step 3: what stands steeper than it can hold comes down. Rock breaks off into loose ground; loose ground slides on until
// it lies at its resting slope. Each point works out what goes to and comes from its neighbours by the same sum, so
// nothing is lost.
#include "steps.h"

namespace terrain {

void Slide(const Json& g, Land* land) {
  if (!g.Flag("on", true)) return;
  const SlideSettings n(g);
  const int rounds = n.rounds;
  const float rest = n.rest, crumble = n.crumble, lost = n.lost;
  const Area a = land->a;
  static const int dx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, dz[8] = {0, 1, 1, 1, 0, -1, -1, -1};
  float len[8];
  for (int k = 0; k < 8; k++) len[k] = float(a.cell * std::sqrt(double(dx[k] * dx[k] + dz[k] * dz[k])));
  const BedTable beds(land->beds, a, [&](float hard) { return n.steepSoft + (n.steepHard - n.steepSoft) * hard * hard; });
  Field out(a), share(a), rock = land->rock, soil = land->soil;
  for (int round = 0; round < rounds; round++) {
    // Rock too steep for its bed: the top of it becomes loose.
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          float r = land->rock.at(i, j), over = 0;
          const float steep = beds.Read(size_t(j) * a.nx + i, r);
          for (int k = 0; k < 8; k++) over = std::max(over, r - land->rock.Near(i + dx[k], j + dz[k]) - steep * len[k]);
          float b = over > 0 ? over * crumble * (1 - land->holding.at(i, j)) : 0;
          rock.at(i, j) = r - b;
          soil.at(i, j) = land->soil.at(i, j) + b * (1 - lost);  // the rest is carried off as dust and by streams
        }
    });
    land->rock.v.swap(rock.v);
    land->soil.v.swap(soil.v);
    // How much loose ground each point gives away.
    auto give = [&](int i, int j, int k, float h) {
      int u = i + dx[k], v = j + dz[k];
      if (u < 0 || v < 0 || u >= a.nx || v >= a.nz) return 0.0f;
      float over = h - land->rock.at(u, v) - land->soil.at(u, v) - rest * len[k];
      return over > 0 ? over * 0.12f : 0.0f;
    };
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          float h = land->rock.at(i, j) + land->soil.at(i, j), sum = 0;
          for (int k = 0; k < 8; k++) sum += give(i, j, k, h);
          float have = land->soil.at(i, j);
          out.at(i, j) = std::min(sum, have);
          share.at(i, j) = sum > have ? have / sum : 1;
        }
    });
    Parallel(a.nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < a.nx; i++) {
          float s = land->soil.at(i, j) - out.at(i, j);
          for (int k = 0; k < 8; k++) {
            int u = i + dx[k], v = j + dz[k];
            if (u < 0 || v < 0 || u >= a.nx || v >= a.nz) continue;
            s += give(u, v, (k + 4) & 7, land->rock.at(u, v) + land->soil.at(u, v)) * share.at(u, v);
          }
          soil.at(i, j) = std::max(0.0f, s);
        }
    });
    land->soil.v.swap(soil.v);
  }
  Even(land->turn, &land->rock);
  Even(land->turn, &land->soil);
}

}  // namespace terrain
