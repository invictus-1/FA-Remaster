// A sound of the game made anew from its own samples and a few values (ours: the original plays its files as they are).
// The values are a recipe: the game's files are only read, and what comes out is never kept in the repository or shipped.
// The game's waves are nearly all mono at 32,000 samples a second, so nothing above 16,000 Hz is in them: `air` makes it.
#pragma once
#include <cstdint>
#include <vector>

namespace moho::ui::sound {

struct Samples {
  int channels = 1, rate = 48000;
  std::vector<float> data;  // channels interleaved, at most 1
  float gain = 1;           // to be played this much louder (the samples themselves stay below 1)
  int64_t frames() const { return static_cast<int64_t>(data.size()) / channels; }
};

struct SoundChain {  // 0: without that step; all but the decibels and the two with a unit from 0 to 1
  float clean = 0;         // the hiss between and after what sounds
  float crack = 0;         // the first milliseconds harder
  float weight = 0;        // a deep thump under each start
  float weightHz = 55;     // how deep
  float air = 0;           // a new top: hiss and sizzle that follow the sound
  float warmth = 0;        // a soft overdrive
  float tail = 0;          // an echo of open land behind it
  float tailSeconds = 1.2f;
  float low = 0, middle = 0, high = 0;  // decibels
  float louder = 0;                     // decibels against the original: without it the two are equally loud
  bool operator==(const SoundChain&) const = default;
  bool Any() const { return !(*this == SoundChain{.weightHz = weightHz, .tailSeconds = tailSeconds}); }
};

// The wave as it is, at 48,000 samples a second.
Samples Plain(const int16_t* data, int channels, int rate, int64_t frames);
// With the chain. `loops`: it plays round and round, so its end goes over into its start (and it stays as long as it is).
Samples Remaster(const Samples& plain, const SoundChain& chain, bool loops);
// How loud it is heard, in decibels: the loudest 0.4 s of it, weighted as the ear does (ITU-R BS.1770's filter). `gain` is in it.
float Loudness(const Samples& s);
// All the energy in it (as if within a second) in `bands` bands from 30 to 20,000 Hz, each as wide to the ear, in decibels.
std::vector<float> Bands(const Samples& s, int bands);

}  // namespace moho::ui::sound
