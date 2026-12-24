// effect_cards.h - the remastered effects' pictures that begin with a picture of the game's own, made on the player's PC (ours).
//
// Those pictures are not ours to give away: a pack brings only how each is made (a recipe: which of the game's pictures, which
// steps, which numbers), and the pictures are made once from the game the player has. This file holds the steps, which are the
// visuals track's own (its cards.py): a picture enlarged with its edges drawn together again, a glow or a trail made clean from
// its own profile, a loop of sixteen pictures from one, a colour strip without steps. The noise in them is our own.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace moho::ui::cards {

// Four channels a pixel, 0 to 1, the colour not multiplied by the alpha.
struct Picture {
  int w = 0, h = 0;
  std::vector<float> v;
  Picture() = default;
  Picture(int width, int height) : w(width), h(height), v(static_cast<size_t>(width) * height * 4) {}
  float* At(int x, int y) { return &v[(static_cast<size_t>(y) * w + x) * 4]; }
  const float* At(int x, int y) const { return &v[(static_cast<size_t>(y) * w + x) * 4]; }
};

Picture FromBytes(const uint8_t* rgba, int w, int h);

// The mean light: the brightest channel times the alpha.
double Light(const Picture& p);
// `p` as bright as `like`, on the whole.
void Match(Picture* p, const Picture& like);

// `times` (2, 4) as large, block steps out, edges drawn together again. `wrap`: it repeats.
Picture Enlarge(const Picture& a, int times, bool wrap);
// Fine detail in the bright parts, of strength `amount`.
void Detail(Picture* p, float amount, uint32_t seed);
// A round glow, `side` pixels, from the mean of each ring.
Picture Radial(const Picture& a, int side);
// A trail, `side` wide and half as high, from the mean of each column.
Picture Column(const Picture& a, int side);
// Sixteen pictures of `a` in motion, four by four, without a seam in time.
struct Motion {
  float swirl = 0, wander = 0, detail = 0, run = 0.42f;
  bool jagged = false;  // (lightning: small quick bends too)
};
Picture Flow(const Picture& a, const Motion& motion, uint32_t seed);
// A colour strip 512 wide, without steps.
Picture Ramp(const Picture& a);
// No larger than `most` pixels a side, by straight lines between the pixels.
Picture Smaller(const Picture& a, int most);

// The file: "rgba8", "bc3", "bc7", "bc7srgb", with `mips` levels.
bool ToDds(const Picture& p, const std::string& format, int mips, uint32_t seed, std::string* out);

}  // namespace moho::ui::cards
