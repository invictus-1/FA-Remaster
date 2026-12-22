// Step 2b: moving water. Rain falls, runs between neighbouring points through imagined pipes, takes ground along where it
// is fast and lays it down where it slows (Mei and others 2007, with a loose layer over the rock as in Stava and others
// 2008; written from the papers' description). What the water carries goes with the water that leaves a point, so ground is
// neither made nor lost. Every point only reads its neighbours: the order of work does not matter.
#include "steps.h"

namespace terrain {

void RunWater(const Json& w, uint32_t seed, Land* land) { WaterState none; RunWater(w, seed, land, &none); }

void RunWater(const Json& w, uint32_t seed, Land* land, WaterState* state) {
  if (!w.Flag("on", true)) return;
  const Area a = land->a;
  const WaterSettings n(w, a);
  const int steps = n.steps;
  const float dt = n.dt, cell = float(a.cell), g = 9.81f;
  const float rain = n.rain, dry = n.dry, carry = n.carry, takeRock = n.takeRock, takeSoil = n.takeSoil, lay = n.lay, thin = n.thin, deepest = n.deepest;
  const BedTable beds(land->beds, a, [](float hard) { return std::pow(6.0f, 0.5f - hard); });
  Field under(n.noPits ? a : Area());  // how far the lowest neighbour lies under a point
  const int nx = a.nx, nz = a.nz;
  Field d(a), s(a), d2(a), s2(a), vel(a), tilted(a);
  if (state->depth.v.size() == a.size()) d = state->depth;
  if (state->carried.v.size() == a.size()) s = state->carried;
  std::vector<float> f[4], f2[4];  // to the east, south, west, north
  for (int k = 0; k < 4; k++) { f[k].assign(a.size(), 0); f2[k].assign(a.size(), 0); }
  static const int dx[4] = {1, 0, -1, 0}, dz[4] = {0, 1, 0, -1};
  const float sea = land->water;
  const bool even = land->turn.on;  // (a fair map: the area lies round the map's middle)
  Field start = land->Ground();
  for (int step = 0; step < steps; step++) {
    const bool raining = step < steps * 0.8;
    // Water in the pipes.
    Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < nx; i++) {
          const size_t q = size_t(j) * nx + i;
          const float h = land->rock.v[q] + land->soil.v[q] + d.v[q];
          float sum = 0;
          for (int k = 0; k < 4; k++) {
            int u = i + dx[k], v = j + dz[k];
            float r = 0;
            if (u >= 0 && v >= 0 && u < nx && v < nz) {
              const size_t o = size_t(v) * nx + u;
              r = std::max(0.0f, f[k][q] * 0.995f + dt * cell * g * (h - land->rock.v[o] - land->soil.v[o] - d.v[o]));
            }
            f2[k][q] = r;
            sum += r;
          }
          const float have = d.v[q] * cell * cell;
          if (sum * dt > have && sum > 0) for (int k = 0; k < 4; k++) f2[k][q] *= have / (sum * dt);
        }
    });
    for (int k = 0; k < 4; k++) f[k].swap(f2[k]);
    // Depth, and what the water carries along.
    Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < nx; i++) {
          const size_t q = size_t(j) * nx + i;
          float in = 0, bring = 0, out = 0, vx = 0, vz = 0;
          for (int k = 0; k < 4; k++) {
            out += f[k][q];
            int u = i - dx[k], v = j - dz[k];
            float c = 0;
            if (u >= 0 && v >= 0 && u < nx && v < nz) {
              const size_t o = size_t(v) * nx + u;
              c = f[k][o];
              in += c;
              if (d.v[o] > 1e-6f) bring += c * dt / (d.v[o] * cell * cell) * s.v[o];
            }
            vx += dx[k] * (c + f[k][q]) * 0.5f;
            vz += dz[k] * (c + f[k][q]) * 0.5f;
          }
          const float before = d.v[q];
          float now = std::max(0.0f, before + dt * (in - out) / (cell * cell));
          const float keep = before > 1e-6f ? std::max(0.0f, 1 - out * dt / (before * cell * cell)) : 1.0f;
          s2.v[q] = s.v[q] * keep + bring;
          const float mean = std::max(0.02f, 0.5f * (before + now));
          vel.v[q] = std::min(8.0f, std::sqrt(vx * vx + vz * vz) / (cell * mean));
          if (raining) now += dt * rain * (0.6f + 0.8f * (even ? 0.5f * (Hash01(i, j, seed + 900 + step) + Hash01(nx - 1 - i, nz - 1 - j, seed + 900 + step)) : Hash01(i, j, seed + 900 + step)));
          d2.v[q] = now;
        }
    });
    d.v.swap(d2.v);
    s.v.swap(s2.v);
    // How steep it is, before any point changes (its neighbours read it).
    Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < nx; i++) {
          const float ex = (land->rock.Near(i + 1, j) + land->soil.Near(i + 1, j) - land->rock.Near(i - 1, j) - land->soil.Near(i - 1, j)) / (2 * cell);
          const float ez = (land->rock.Near(i, j + 1) + land->soil.Near(i, j + 1) - land->rock.Near(i, j - 1) - land->soil.Near(i, j - 1)) / (2 * cell);
          tilted.at(i, j) = std::sqrt(ex * ex + ez * ez);
        }
    });
    // Take or lay down.
    if (n.noPits) Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < nx; i++) {
          const float h = land->rock.at(i, j) + land->soil.at(i, j);
          float low = h;
          for (int v = -1; v <= 1; v++) for (int u = -1; u <= 1; u++) low = std::min(low, land->rock.Near(i + u, j + v) + land->soil.Near(i + u, j + v));
          under.at(i, j) = h - low;
        }
    });
    Parallel(nz, [&](int from, int to) {
      for (int j = from; j < to; j++)
        for (int i = 0; i < nx; i++) {
          const size_t q = size_t(j) * nx + i;
          const float h = land->rock.v[q] + land->soil.v[q];
          const float free = 1 - land->holding.v[q];
          const float tilt = tilted.v[q], sine = tilt / std::sqrt(1 + tilt * tilt);
          const bool drowned = h < sea - 0.5f;  // the open sea takes what comes
          float can = drowned ? 0 : carry * std::max(n.flat, sine) * vel.v[q] * std::min(d.v[q], deepest) * d.v[q] / std::max(1e-6f, d.v[q] + thin);
          if (n.Shaped() && !drowned) can = n.Shape(can, vel.v[q] * d.v[q]);
          float c = s.v[q];
          if (can > c) {
            float need = can - c;
            const float most = n.noPits ? 0.5f * under.v[q] : 1e9f;  // (carved in this step)
            float soil = std::min(land->soil.v[q], std::min(most, need * takeSoil * dt * 10)) * free;
            land->soil.v[q] -= soil;
            float rock = soil < need ? (need - soil) * takeRock * beds.Read(q, h) * dt * 10 * free : 0;
            if (n.noPits) rock = std::min(rock, std::max(0.0f, most - soil));
            land->rock.v[q] -= rock;
            c += soil + rock;
          } else {
            float down = (c - can) * std::min(1.0f, lay * dt * 10) * free;
            land->soil.v[q] += down;
            c -= down;
          }
          s.v[q] = c;
          land->stream.v[q] += vel.v[q] * d.v[q] * dt;
          d.v[q] *= std::max(0.0f, 1 - dry * dt * 10);
          if (drowned) d.v[q] = std::max(0.0f, sea - h);
        }
    });
    if (n.level > 0) {  // each pair of neighbours works out the same exchange, so nothing is lost
      const float by = n.Creep(a.cell);
      Parallel(nz, [&](int from, int to) {
        for (int j = from; j < to; j++)
          for (int i = 0; i < nx; i++) {
            const size_t q = size_t(j) * nx + i;
            const float l = land->soil.v[q], h = land->rock.v[q] + l, w = std::min(1.0f, d.v[q] / n.kWet) * (1 - land->holding.v[q]);
            float now = l;
            for (int k = 0; k < 4; k++) {
              const int u = i + dx[k], v = j + dz[k];
              if (u < 0 || v < 0 || u >= nx || v >= nz) continue;
              const size_t o = size_t(v) * nx + u;
              const float there = land->soil.v[o], wet = std::min(w, std::min(1.0f, d.v[o] / n.kWet) * (1 - land->holding.v[o]));
              now -= std::clamp((h - land->rock.v[o] - there) * by * wet, -0.25f * there, 0.25f * l);
            }
            s2.v[q] = std::max(0.0f, now);
          }
      });
      land->soil.v.swap(s2.v);
    }
  }
  SettleWater(start, s, land);
  *state = {d, s};
}

void SettleWater(const Field& start, const Field& carried, Land* land) {
  // What is still in the water settles where it is.
  for (size_t q = 0; q < start.v.size(); q++) land->soil.v[q] += carried.v[q] * (1 - land->holding.v[q]);
  Even(land->turn, &land->rock);
  Even(land->turn, &land->soil);
  for (size_t q = 0; q < start.v.size(); q++) {
    const float moved = land->rock.v[q] + land->soil.v[q] - start.v[q];
    if (moved > 0) land->drop.v[q] += moved; else land->wear.v[q] -= moved;
  }
}

}  // namespace terrain
