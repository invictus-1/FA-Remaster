// The night lamps' two rules over all the lamps of a frame (World::FlushLamps), apart from the world so that they can be
// tried alone: which lamps the crowded squares of ground allow, and what each hull glow keeps where glows lie over each other.
#pragma once

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define LAMP_RULES_SSE 1
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "flat_map.h"

namespace render {

// [nightlight] A small square of ground takes one unit's beams, one beam of each of the next three units, and two other
// lamps. `order`: the lamps' places in `lamps` (its low 29 bits), in the order they are asked; a unit's own lamps lie
// together there and do not cut each other. `squares`: lamps lit per square, beams in the low 16 bits, others above.
template <class Lamp>
void AllowLamps(const std::vector<Lamp>& lamps, const std::vector<uint64_t>& order, FlatMap<uint32_t>* squares, std::vector<uint8_t>* allowed) {
  constexpr uint64_t kPlace = (uint64_t{1} << 29) - 1;
  auto at = [&](size_t k) { return static_cast<size_t>(order[k] & kPlace); };
  allowed->assign(lamps.size(), 1);
  for (size_t i = 0; i < order.size();) {
    size_t j = i;
    while (j < order.size() && lamps[at(j)].unit == lamps[at(i)].unit) ++j;
    uint64_t taken[16];
    bool takenBeam[16];
    size_t takenCount = 0;
    for (size_t k = i; k < j; ++k) {
      const Lamp& l = lamps[at(k)];
      const uint32_t* found = squares->Find(l.square);
      const uint32_t count = found ? *found : 0;
      const uint32_t beamUnits = count & 0xffffu, others = count >> 16;
      if (l.beam) {
        bool ownHere = false;
        for (size_t t = 0; t < takenCount; ++t) ownHere = ownHere || (takenBeam[t] && taken[t] == l.square);
        if (beamUnits >= 4 || (beamUnits >= 1 && ownHere)) {
          (*allowed)[at(k)] = 0;
          continue;
        }
      } else if (others >= 2) {
        (*allowed)[at(k)] = 0;
        continue;
      }
      if (takenCount < 16) {
        taken[takenCount] = l.square;
        takenBeam[takenCount++] = l.beam;
      }
    }
    for (size_t t = 0; t < takenCount; ++t) {
      // (a beam's square is counted once for the unit, however many of its beams lie in it)
      bool counted = false;
      for (size_t u = 0; takenBeam[t] && u < t; ++u) counted = counted || (takenBeam[u] && taken[u] == taken[t]);
      if (!counted) *squares->Make(taken[t]).first += takenBeam[t] ? 1u : 0x10000u;
    }
    i = j;
  }
}

// [hullglow] Each hull glow's share where glows lie over each other: every glow laid on a grid of small squares as the
// shaders fade a light (lighting.h: 1 at its middle, nothing at its reach), and each glow given 1 / n of 1 + ln(n) of
// itself, n the glows' worth lying where it stands (itself included: alone, n is 1 and it stays as it was). Sixteen glows
// on one place light it as 3.8 of them, not 16; two a reach apart do not touch each other.
// [buildingglow] A structure's glow under the structures' rule (`building`) counts only the structures' glows lying where
// it stands (a second grid of theirs alone) and takes its share to the power `buildingPower`.
class GlowShares {
 public:
  struct Glow {
    float x, z, radius, weight;  // (radius and weight over 0)
    bool building;
    uint32_t lamp;  // the caller's
  };
  std::vector<Glow> glows;

  // Each glow's share, in their order; false (nothing written) with fewer than two glows.
  bool Work(float buildingPower, std::vector<float>* shares) {
    if (glows.size() < 2) return false;
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    bool buildings = false;
    for (const Glow& g : glows) {
      x0 = std::min(x0, g.x - g.radius), x1 = std::max(x1, g.x + g.radius);
      z0 = std::min(z0, g.z - g.radius), z1 = std::max(z1, g.z + g.radius);
      buildings = buildings || g.building;
    }
    // (squares of two world units, larger where the glows spread over more than 512 of them)
    // ([glowsteady] fixed to the world: a power of two times two units, its corners on multiples of it. Laid from the
    // glows' own extent, the squares slid with every unit that moved at the edge and changed size with the extent, and each
    // glow's share, read at its square, jumped from frame to frame: the glows pulsed)
    float cell = 2;
    while (cell < std::max(x1 - x0, z1 - z0) / 512) cell *= 2;
    x0 = std::floor(x0 / cell) * cell;
    z0 = std::floor(z0 / cell) * cell;
    const int cols = static_cast<int>((x1 - x0) / cell) + 1, rows = static_cast<int>((z1 - z0) / cell) + 1;
    // (three squares more a row: four are summed at a time, and those past a glow's last add nothing)
    const size_t stride = static_cast<size_t>(cols) + 3;
    field_.assign(stride * static_cast<size_t>(rows), 0.0f);
    if (buildings) buildingField_.assign(field_.size(), 0.0f);
#ifdef LAMP_RULES_SSE
    const __m128 one = _mm_set1_ps(1), four = _mm_set1_ps(4), half = _mm_set1_ps(0.5f), cells = _mm_set1_ps(cell), left = _mm_set1_ps(x0);
#endif
    for (const Glow& g : glows) {
      const int a = std::max(static_cast<int>((g.x - g.radius - x0) / cell), 0), b = std::min(static_cast<int>((g.x + g.radius - x0) / cell), cols - 1);
      const int c = std::max(static_cast<int>((g.z - g.radius - z0) / cell), 0), d = std::min(static_cast<int>((g.z + g.radius - z0) / cell), rows - 1);
      const float per = 1 / (g.radius * g.radius);
#ifdef LAMP_RULES_SSE
      const __m128 inv = _mm_set1_ps(per), weight = _mm_set1_ps(g.weight), middle = _mm_set1_ps(g.x);
#endif
      for (int z = c; z <= d; ++z) {
        const float dz = z0 + (static_cast<float>(z) + 0.5f) * cell - g.z;
        float* row = &field_[static_cast<size_t>(z) * stride];
        float* buildingRow = g.building ? &buildingField_[static_cast<size_t>(z) * stride] : nullptr;
#ifdef LAMP_RULES_SSE
        const __m128 dz2 = _mm_set1_ps(dz * dz);
        for (int x = a; x <= b; x += 4) {
          const __m128 at = _mm_cvtepi32_ps(_mm_add_epi32(_mm_set1_epi32(x), _mm_setr_epi32(0, 1, 2, 3)));
          const __m128 dx = _mm_sub_ps(_mm_add_ps(left, _mm_mul_ps(_mm_add_ps(at, half), cells)), middle);
          const __m128 far2 = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(dx, dx), dz2), inv), less = _mm_sub_ps(one, far2);
          const __m128 faded = _mm_div_ps(_mm_mul_ps(less, less), _mm_add_ps(one, _mm_mul_ps(four, far2)));
          const __m128 here = _mm_mul_ps(weight, _mm_and_ps(_mm_cmplt_ps(far2, one), faded));
          _mm_storeu_ps(row + x, _mm_add_ps(_mm_loadu_ps(row + x), here));
          if (buildingRow) _mm_storeu_ps(buildingRow + x, _mm_add_ps(_mm_loadu_ps(buildingRow + x), here));
        }
#else  // (the same one by one)
        for (int x = a; x <= b; ++x) {
          const float dx = x0 + (static_cast<float>(x) + 0.5f) * cell - g.x, here = g.weight * Fade((dx * dx + dz * dz) * per);
          row[x] += here;
          if (buildingRow) buildingRow[x] += here;
        }
#endif
      }
    }
    shares->assign(glows.size(), 1.0f);
    for (size_t i = 0; i < glows.size(); ++i) {
      const Glow& g = glows[i];
      // (where it stands, less what its own square's middle took of it short of its full 1: alone, n is its own weight)
      const int x = std::clamp(static_cast<int>((g.x - x0) / cell), 0, cols - 1), z = std::clamp(static_cast<int>((g.z - z0) / cell), 0, rows - 1);
      const float dx = x0 + (static_cast<float>(x) + 0.5f) * cell - g.x, dz = z0 + (static_cast<float>(z) + 0.5f) * cell - g.z;
      const std::vector<float>& field = g.building ? buildingField_ : field_;
      const float n = field[static_cast<size_t>(z) * stride + static_cast<size_t>(x)] +
                      g.weight * (1 - Fade((dx * dx + dz * dz) / (g.radius * g.radius)));
      if (n > 1) (*shares)[i] = (1 + std::log(n)) / n;
      if (g.building && n > 1) (*shares)[i] = std::pow((*shares)[i], buildingPower);
    }
    return true;
  }

 private:
  static float Fade(float far2) { return far2 >= 1 ? 0.0f : (1 - far2) * (1 - far2) / (1 + 4 * far2); }

  std::vector<float> field_;          // how many glows' worth of light lies on each square
  std::vector<float> buildingField_;  // the same, of the structures' glows alone
};

}  // namespace render

#undef LAMP_RULES_SSE
