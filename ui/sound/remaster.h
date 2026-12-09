// A sound of the game made anew from its own samples and a few values (ours: the original plays its files as they are).
// The values are a recipe: the game's files are only read, and what comes out is never kept in the repository or shipped.
// The game's waves are nearly all mono at 32,000 samples a second, so nothing above 16,000 Hz is in them: `air` makes it.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace moho::ui::sound {

struct Samples {
  int channels = 1, rate = 48000;
  std::vector<float> data;  // channels interleaved, at most 1
  float gain = 1;           // to be played this much louder (the samples themselves stay below 1)
  int64_t frames() const { return static_cast<int64_t>(data.size()) / channels; }
};

struct SoundChain {  // 0: without that step. From 0 to 1 but where a unit is named.
  // the recording itself
  float pitch = 0;                      // semitones: higher is also shorter
  float cutStart = 0, cutEnd = 0;       // seconds left out (not of a loop)
  float fadeOut = 0;                    // seconds (not of a loop)
  float clean = 0;                      // the hiss between and after what sounds goes
  float peaks = 0;                      // tops that were cut off when it was recorded come back (nothing where none were)
  float hit = 0, tone = 0, grain = 0;   // decibels of its three parts: what strikes, what rings or hums, and the rest
  float tight = 0;                      // it dies away sooner after each start
  float low = 0, middle = 0, bite = 0, high = 0;  // decibels
  float lowHz = 140, middleHz = 600, biteHz = 2800, highHz = 7000;
  float warmth = 0;                     // a soft overdrive
  float snap = 0;                       // every start in its upper half stands out, from what the recording holds (-1: softer)
  float detail = 0;                     // what is quiet in its upper half comes up, so more of it is heard
  float smooth = 0;                     // single tones that stick out sharply in its upper half go down
  float spark = 0;                      // overtones of its middle: a dull recording gets a top that belongs to it
  // what is made to it
  float crack = 0, crackLength = 1;     // the first moment harder; the length: times (shorter is sharper)
  float weight = 0, weightHz = 55;      // a deep thump under each start, and how deep
  float air = 0;                        // a new top: hiss and sizzle that follow the sound
  float tail = 0, tailSeconds = 1.2f;   // an echo of open land behind it
  float tailTone = 0.5f;                // 0 dull, 1 bright
  float strength = 1;                   // all of the above but pitch, cuts and fade, times this
  float louder = 0;                     // decibels against the original: without it the two are equally loud
  bool operator==(const SoundChain&) const = default;
  bool Any() const;  // does it change anything?
};

struct SoundLayer {  // another sound, with it
  std::string from;   // "uelweapon#6": a wave of the game; "made:boom": one of MadeSounds(); "own:name": a recording of ours
  bool on = true;
  float level = -6;   // decibels against the original
  float at = 0;       // seconds after its start
  float pitch = 0;    // semitones
  float skip = 0;     // seconds of it left out at its start
  float length = 0;   // seconds, 0: all of it (one that is made is made that long)
  float fadeIn = 0, fadeOut = 0;         // seconds
  float lowCut = 20, highCut = 20000;    // Hz: nothing below, nothing above
  bool operator==(const SoundLayer&) const = default;
};

struct SoundSpot {  // a place in the recording, in time and in pitch, louder or quieter
  float from = 0, to = 0;         // seconds (after the cut and at the new pitch)
  float low = 60, high = 20000;   // Hz
  float level = 0;                // decibels
  bool operator==(const SoundSpot&) const = default;
};

struct SoundRecipe {
  SoundChain chain;
  std::vector<SoundLayer> layers;
  std::vector<SoundSpot> spots;
  bool operator==(const SoundRecipe&) const = default;
  bool Any() const;
};

// (makers.cpp) The sounds that are made from nothing but numbers.
struct MadeSound {
  const char *id, *name, *what;
  float seconds;  // how long without a length
};
const std::vector<MadeSound>& MadeSounds();
Samples MakeSound(const std::string& id, float seconds);  // no samples: there is none of that id

// The wave as it is, at 48,000 samples a second.
Samples Plain(const int16_t* data, int channels, int rate, int64_t frames);
Samples AtOurRate(const std::vector<float>& data, int channels, int rate);
// Where a layer's samples come from: a game's wave or a recording, by SoundLayer::from (never "made:").
using LayerSource = std::function<std::shared_ptr<const Samples>(const std::string& from)>;
// By the recipe. `loops`: it plays round and round, so its end goes over into its start. A layer that is not there is left out.
Samples Remaster(const Samples& plain, const SoundRecipe& recipe, bool loops, const LayerSource& source);
// How loud it is heard, in decibels: the loudest 0.4 s of it, weighted as the ear does (ITU-R BS.1770's filter). `gain` is in it.
float Loudness(const Samples& s);
// How much of a difference is heard between the two, 0 to about 100: both as the ear takes them, in 24 bands and steps of 10 ms.
// The same place in both is compared, so a sound that was cut or is at another pitch reads as very different.
float Difference(const Samples& before, const Samples& after);
// How much of it stands against a ceiling, its tops cut off there: 0 none, 1 and more a lot.
float CutPeaks(const Samples& s);
// Its energy over time: `columns` from start to `frames`, each of `rows` bands from 60 to 20,000 Hz (the lowest first), in decibels.
std::vector<float> Spectrum(const Samples& s, int64_t frames, int columns, int rows);
// All the energy in it (as if within a second) in `bands` bands from 30 to 20,000 Hz, each as wide to the ear, in decibels.
std::vector<float> Bands(const Samples& s, int bands);

}  // namespace moho::ui::sound
