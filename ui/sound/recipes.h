// The book of recipes (sounds.json): for each of the game's waves how it is made anew (remaster.h), for each sound its variety,
// and what Takumi keeps beside them. A recipe knows the wave it was made for by a hash: another wave in its place is left alone.
#pragma once
#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "sound/remaster.h"

namespace render {
struct JsonValue;
}

namespace moho::ui::sound {

template <class T>
struct NamedValue {  // of a chain or a layer, as the file and Takumi's commands name it
  const char* name;
  float T::* value;
  float low, high;
  const char* what;
};
const std::vector<NamedValue<SoundChain>>& ChainValues();
const std::vector<NamedValue<SoundLayer>>& LayerValues();
const std::vector<NamedValue<SoundSpot>>& SpotValues();

struct SoundVariety {  // each playing a little different, up to this much either way
  float pitch = 0;     // semitones
  float level = 0;     // decibels
  bool operator==(const SoundVariety&) const = default;
};

struct SoundBook {
  struct Wave {
    SoundRecipe recipe;
    std::string source;  // WaveHash of the wave it was made for
  };
  struct Sound {
    SoundVariety variety;
    int stars = 0;
    std::string note;
    std::vector<std::pair<std::string, SoundRecipe>> versions;  // kept by name
    bool Empty() const { return variety == SoundVariety() && !stars && note.empty() && versions.empty(); }
  };
  std::map<std::string, Wave> waves;           // "uelweapon#6"
  std::map<std::string, Sound> sounds;         // "uelweapon/uel0201_cannon_sgl"
  std::map<std::string, SoundRecipe> recipes;  // Takumi's own ones to start from, by name
  std::map<std::string, std::string> own;      // our recordings: where each is from and its licence

  bool Read(const std::string& text);  // false: not such a file (and nothing is changed)
  std::string Text() const;
};

// Only what `v` names is changed; "layers", "spots": all of them anew. False with why: a name that is none, or a value out of its range.
bool ReadRecipe(const render::JsonValue& v, SoundRecipe* recipe, std::string* why);
std::string RecipeText(const SoundRecipe& recipe);  // {...}, what is as it is by itself left out
// The file of our recording that a layer's "own:name" means, in the folder "sounds" of `folder`; "": the name is a path, or none.
std::string OwnFile(const std::string& folder, const std::string& from);
std::string WaveHash(const void* data, size_t bytes);
// A .wav file (16, 24 or 32 bits, or floats; one or two channels), at 48,000 samples a second.
bool ReadWav(const std::string& bytes, Samples* out, std::string* why);
std::string WavFile(const Samples& s);  // 16 bits; what is over the top is cut

}  // namespace moho::ui::sound
