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

// Any size, by Lanczos' filter (`cubic`: a cubic one), the colour carried times the alpha.
Picture Resized(const Picture& a, int w, int h, bool cubic);
void Soften(Picture* p, float sigma);
// What a blur of `sigma` takes away put on top again, `share` of it, where it is more than `least` of 255.
void Sharpen(Picture* p, float sigma, float share, float least);
// The colours alone, all by one factor, as bright as `like`.
void MatchColour(Picture* p, const Picture& like);
// Strands in the light: straight ones at an angle (a second one: the right half's), or along the picture's own shapes (`reach` > 0,
// the shapes taken from a blur of `blur`). They show where the light passes `from`, whole at `from` + `over`; in the alpha too
// where the picture's mean alpha is below `alphaBelow`.
struct Strands {
  float gain = 0, strength = 0.18f, from = 0.04f, over = 0.25f, alphaBelow = 0;
  float angle[2] = {0, 0};
  bool halves = false;
  int reach = 0;
  float blur = 0;
};
void Strand(Picture* p, const Strands& s, uint32_t seed);
// A strip in a faction's colour. `tint`: every colour gets the hue, its strength at least tint x sat; else each keeps `keep` of its
// distance from the hue `from`, at most `limit`.
struct Hue {
  bool tint = false;
  float hue = 0, sat = 0, satGain = 1, valueGain = 1, tintShare = 0, from = 0, keep = 0, limit = 0, satExtra = 1;
};
void Recolour(Picture* p, const Hue& c);
// A ship's trail in the air: the mean across, swelling a little along its way.
Picture Contrail(const Picture& a, int side);
// A beam that repeats along its length, twice as fine, with threads.
Picture Beam(const Picture& a, uint32_t seed);
// A shot's light trail of our own: from `a` only where its light runs, how strong it is and its colour.
Picture Trail(const Picture& a, uint32_t seed);
// The game's channels with ours: each of `channels` "own.r" ... "game.a", "max" (the brighter red) or "curve" (the green, steeper).
bool Merge(Picture* game, const Picture* own, const std::string (&channels)[4]);
// `p` times fine relief of ours (its red and green together one fine number), each channel's mean and spread as `like`'s.
void Relief(Picture* p, const Picture& like, const Picture& colour, const Picture& alpha, float gain);
// A scorch mark or crater, 2048 a side: the game's alpha and brightness give the shape, a scanned ground (CC0) of 683 pixels its
// colour and (red and green together) height. The colours, or `normals`.
struct Scorch {
  int down = 0, right = 0;  // how far the scan is moved
  bool bowl = false, relative = false, normals = false;
};
Picture ScorchMark(const Picture& a, const Picture& ground, const Picture& height, const Scorch& s, uint32_t seed);

// How the smaller sizes are made: each half the one before. Without more their colours are simply the mean; `Weighed`: by the
// alpha; `Held`: that, and each at least `factor` as bright as the whole (or as the game's own of that width, if more); `Game`:
// that, and each as bright as the game's own of that size on the screen, times `factor`.
struct Sizes {
  enum Kind { Mean, Weighed, Held, Game } kind = Mean;
  float factor = 1;
  int cells = 1;               // (sixteen pictures in one: 4 a side)
  int gameWidth = 0, gameSide = 0;
  std::vector<double> light;   // the light of each size of the game's own
};
// The file: "rgba8", "bc3", "bc5", "bc7", "bc7srgb", with `mips` levels.
bool ToDds(const Picture& p, const std::string& format, int mips, uint32_t seed, std::string* out, const Sizes& sizes = {});

}  // namespace moho::ui::cards
