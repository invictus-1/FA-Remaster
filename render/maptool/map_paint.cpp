// (map_paint.h)
#include "map_paint.h"

#include <algorithm>
#include <cmath>

#include "map_sculpt.h"

namespace maptool {

namespace {

void Copy(render::GroundPaint* paint, const PaintPatch& patch, std::vector<uint8_t>* out, const std::vector<uint8_t>* in) {
  const render::PaintRect& r = patch.rect;
  const size_t across = static_cast<size_t>(r.Across());
  size_t i = 0;
  for (const size_t n : patch.layers)
    for (std::vector<uint8_t>* plane : {&paint->layers[n].value, &paint->layers[n].cover})
      for (int z = r.z0; z <= r.z1; ++z, i += across) {
        const auto row = plane->begin() + static_cast<ptrdiff_t>(static_cast<size_t>(z) * static_cast<size_t>(paint->width) + static_cast<size_t>(r.x0));
        if (out) out->insert(out->end(), row, row + static_cast<ptrdiff_t>(across));
        else std::copy_n(in->begin() + static_cast<ptrdiff_t>(i), across, row);
      }
}

}  // namespace

PaintPatch Paint(render::GroundPaint* paint, const PaintStroke& s) {
  PaintPatch patch;
  const float per = static_cast<float>(paint->per);
  render::PaintRect& r = patch.rect;
  const std::vector<float> away = AwayFromPath(s.points, s.radius, per, 0.5f, paint->width, paint->height, &r.x0, &r.z0, &r.x1, &r.z1);
  if (r.Empty()) return patch;
  for (size_t n = 1; n < paint->layers.size(); ++n) {
    render::GroundPaint::Layer& l = paint->layers[n];
    if (n >= s.there.size() || !s.there[n]) continue;
    if (s.restore ? l.cover.empty() || (s.layer >= 0 && n != static_cast<size_t>(s.layer)) : static_cast<int>(n) < s.layer) continue;
    if (l.cover.empty()) l.value.assign(paint->All().Area(), 0), l.cover = l.value;
    patch.layers.push_back(n);
  }
  Copy(paint, patch, &patch.before, nullptr);
  size_t i = 0;
  for (int z = r.z0; z <= r.z1; ++z)
    for (int x = r.x0; x <= r.x1; ++x, ++i) {
      if (away[i] >= s.radius * s.radius) continue;
      const float px = (static_cast<float>(x) + 0.5f) / per, pz = (static_cast<float>(z) + 0.5f) / per;
      float much = std::clamp((1 - std::sqrt(away[i]) / s.radius) / std::max(1 - s.hardness, 0.001f), 0.0f, 1.0f);
      much *= much * (3 - 2 * much);
      if (s.ragged > 0) {  // (the half-way line pushed in and out, and the fade made as much steeper)
        const float tongue = 1.6f * Bumps(px / s.grain, pz / s.grain, static_cast<uint32_t>(s.seed) * 16, false) * std::min(1.0f, 6 * much * (1 - much));
        much = std::clamp((much + s.ragged * tongue - 0.5f) * (1 + 3 * s.ragged) + 0.5f, 0.0f, 1.0f);
      }
      much *= s.share;
      if (much > 0 && s.where) much *= s.where(px, pz);
      if (much <= 0) continue;
      const size_t at = static_cast<size_t>(z) * static_cast<size_t>(paint->width) + static_cast<size_t>(x);
      bool changed = false;
      for (const size_t n : patch.layers) {
        uint8_t &value = paint->layers[n].value[at], &cover = paint->layers[n].cover[at];
        // (the layer painted goes to all of it, those over it to none; restore: both fade away)
        const float v = static_cast<float>(value) * (1 - much) + (!s.restore && static_cast<int>(n) == s.layer ? 255 * much : 0);
        const float c = static_cast<float>(cover) * (1 - much) + (s.restore ? 0 : 255 * much);
        // (a faint stroke goes on to the end too: never rounded back to where it was)
        auto step = [](float to, uint8_t from) { return static_cast<uint8_t>(to > static_cast<float>(from) ? std::ceil(to - 0.01f) : std::floor(to + 0.01f)); };
        const uint8_t newCover = step(c, cover), newValue = std::min(step(v, value), newCover);
        changed = changed || newCover != cover || newValue != value;
        cover = newCover;
        value = newValue;
      }
      patch.changed += changed;
    }
  Copy(paint, patch, &patch.after, nullptr);
  return patch;
}

void PutPaint(render::GroundPaint* paint, const PaintPatch& patch, bool after) { Copy(paint, patch, nullptr, after ? &patch.after : &patch.before); }

}  // namespace maptool
