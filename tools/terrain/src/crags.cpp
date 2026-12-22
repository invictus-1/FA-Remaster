// Step 4: rock shows its beds and its cracks. A hard bed stands steep and a soft one lies back, so a slope through them
// becomes risers and treads of the same mean height; cracks push the face in and out sideways. Both only where the
// land is steep enough to be bare rock, and stronger here, weaker there, as in nature.
#include "land.h"

namespace terrain {

void Crags(const Json& c, uint32_t seed, Land* land) {
  if (!c.Flag("on", true)) return;
  const Area a = land->a;
  const float ledge = float(c.Num("ledges", 0.75)), push = float(c.Num("push", 2.2));
  const double width = c.Num("crack_width", 13);
  const float from = float(c.Num("from", 0.45)), full = float(c.Num("full", 0.95));
  const Beds& b = land->beds;
  const Turn& turn = land->turn;
  // How far a height is moved by its place in the stack: the sum of (steeper or flatter than the mean) from the bottom.
  const int kSteps = 1024;
  std::vector<float> move(kSteps + 1, 0.0f);
  if (b.on && ledge > 0) {
    std::vector<float> hard(kSteps);
    double mean = 0;
    for (int i = 0; i < kSteps; i++) { hard[i] = b.HardAt((i + 0.5) * b.total / kSteps); mean += hard[i] / kSteps; }
    double lowest = 1;
    for (float h : hard) lowest = std::min(lowest, double(h));
    double sum = 0, middle = 0;
    for (int i = 0; i < kSteps; i++) {
      sum += (hard[i] - mean) / std::max(0.05, mean - lowest) * ledge * b.total / kSteps;
      move[i + 1] = float(sum);
      middle += sum / kSteps;
    }
    for (auto& m : move) m -= float(middle);
  }
  const Field g = land->Ground(), smooth = Blur(g, 5);
  Field out(a);
  Parallel(a.nz, [&](int f, int t) {
    for (int j = f; j < t; j++)
      for (int i = 0; i < a.nx; i++) {
        const size_t q = size_t(j) * a.nx + i;
        const double x = a.X(i), z = a.Z(j);
        const float ex = (smooth.Near(i + 1, j) - smooth.Near(i - 1, j)) / float(2 * a.cell), ez = (smooth.Near(i, j + 1) - smooth.Near(i, j - 1)) / float(2 * a.cell);
        const float slope = std::sqrt(ex * ex + ez * ez);
        const float bare = Smooth(from, full, slope + 0.15f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 18, z / 18, seed + 301, 3); })) * (1 - land->holding.v[q]);
        float by = 0;
        if (bare > 0) {
          const float strong = 0.75f + 0.45f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 33, z / 33, seed + 302, 3); });
          if (b.on && ledge > 0) {
            const double s = b.Stack(x, z, g.v[q] + 0.9f * turn.Even(x, z, [&](double x, double z) { return Fbm(x / 7, z / 7, seed + 303, 3); })) / b.total * kSteps;
            const int k = std::min(kSteps - 1, int(s));
            by += Mix(move[k], move[k + 1], float(s - k)) * strong;
          }
          // Cracks: sharp lines run in, the rock between them stands out.
          const float crack = turn.Even(x, z, [&](double x, double z) {
            const double bx = x + 3 * Noise(x / 11, z / 11, seed + 304), bz = z + 3 * Noise(x / 11, z / 11, seed + 305);
            float sum = 0, amp = 1, norm = 0;
            double w = width;
            for (int o = 0; o < 5; o++) {
              const float n = std::fabs(Noise(bx / w + 3.1 * o, bz / w - 1.7 * o, seed + 310 + o));
              sum += amp * (std::min(1.0f, 2.2f * n) - 0.55f);  // 0 in the crack, level between
              norm += amp;
              amp *= 0.62f; w *= 0.52;
            }
            return sum / norm;
          });
          by += slope * push * crack * 1.6f * (1.3f - 0.6f * strong);
        }
        if (by > 0) by *= 1 - Smooth(1.0f, 4.0f, g.v[q] - smooth.v[q]);  // a crest does not grow needles
        out.v[q] = by * bare;
      }
  });
  land->Note(Even(turn, &out), "crags");
  for (size_t q = 0; q < a.size(); q++) {
    const float soil = std::max(0.0f, land->soil.v[q] - std::fabs(out.v[q]));
    land->rock.v[q] += out.v[q] + land->soil.v[q] - soil;
    land->soil.v[q] = soil;
  }
  // No needles: a point may stand over the second highest place around it by a little only (a crest has two such places).
  const Field now = land->Ground();
  Parallel(a.nz, [&](int from, int to) {
    static const int dx[8] = {2, 2, 0, -2, -2, -2, 0, 2}, dz[8] = {0, 2, 2, 2, 0, -2, -2, -2};
    for (int j = from; j < to; j++)
      for (int i = 0; i < a.nx; i++) {
        float first = -1e9f, second = -1e9f;
        for (int k = 0; k < 8; k++) {
          const float h = now.Near(i + dx[k], j + dz[k]);
          if (h > first) { second = first; first = h; } else if (h > second) second = h;
        }
        const size_t q = size_t(j) * a.nx + i;
        const float over = now.v[q] - second - float(0.5 * a.cell);
        if (over > 0) land->rock.v[q] -= over;
      }
  });
}

}  // namespace terrain
