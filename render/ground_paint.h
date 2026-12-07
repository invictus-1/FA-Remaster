// [paint] Our own paint over a map's ground layers (the map tool's `paint`), kept beside the map as an overlay's paint.bin: for each
// layer and place how far the map's own mask is covered, and what stands there instead. Nothing of the map's masks is in it. The
// masks with the paint on them take the place of the map's own, so all that reads them follows: the ground, the grass, the dust.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace render {

struct MapData;

struct PaintRect {  // both ends in it; x0 > x1: none
  int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
  bool Empty() const { return x0 > x1 || z0 > z1; }
  int Across() const { return x1 - x0 + 1; }
  size_t Area() const { return Empty() ? 0 : static_cast<size_t>(Across()) * static_cast<size_t>(z1 - z0 + 1); }
  void Take(const PaintRect& r) {
    if (r.Empty()) return;
    *this = Empty() ? r : PaintRect{std::min(x0, r.x0), std::min(z0, r.z0), std::max(x1, r.x1), std::max(z1, r.z1)};
  }
};

struct GroundPaint {
  // Samples: `per` a world unit (two; one on maps over 1024 a side), the first one's middle half a sample from the map's corner.
  int width = 0, height = 0, per = 1;
  // Layers 1 to 8 (by their number; empty: none of it painted). The layer's weight is the map's own x (1 - cover) + value, 255 as 1.
  struct Layer {
    std::vector<uint8_t> value, cover;
  };
  std::array<Layer, 9> layers;

  void Begin(int mapWidth, int mapHeight);  // none of it painted
  bool Empty() const;
  PaintRect All() const { return {0, 0, width - 1, height - 1}; }
  std::string Write() const;
  // Begin first: paint of a map of another size is refused. False with a piece of a sentence, and nothing changed.
  bool Read(std::string_view file, std::string* why);
};

// A map's two masks with paint laid on them, as pixels (red, green, blue, alpha: layers 1 to 4, and 5 to 8).
class PaintedMasks {
 public:
  bool Open() const { return width > 0; }
  void Begin(const MapData& map, const GroundPaint& paint);  // the map's own masks, as fine as the finer of the two
  // Laid anew within these samples; the rectangle of pixels that changed.
  PaintRect Lay(const GroundPaint& paint, const PaintRect& samples);
  std::string Dds(bool second) const;  // one of them as a .dds file

  int width = 0, height = 0;
  std::array<std::vector<uint8_t>, 2> pixels;

 private:
  std::array<std::vector<uint8_t>, 2> own_;
};

}  // namespace render
