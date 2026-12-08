// (ours) The game's sounds made anew on the player's own PC by the book of recipes (recipes.h, Takumi's Sound page): on a thread of
// its own, from the player's own wave banks; until one is made, and where the book has none, the original plays. What is made is
// kept in a folder under a name that says its recipe, its wave and its layers, so it is made once. A wave that is not the one its
// recipe was made for (another version, a mod) is left as it is.
#pragma once
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "sound/mixer.h"
#include "sound/recipes.h"

namespace moho::ui::sound {

class RemasteredSounds {
 public:
  struct Bank {
    std::shared_ptr<const MappedFile> file;
    WaveBankInfo info;
  };
  struct Place {
    std::string book;         // sounds.json; our recordings lie in "sounds" beside it
    std::string made;         // the folder of what is made
    bool watch = false;       // the book is read again whenever it changes (Takumi open beside the game)
  };
  // `banks` by name, lower case; `loops`: the waves ("uel#3") that play round and round.
  RemasteredSounds(Place place, std::map<std::string, Bank> banks, std::map<std::string, bool> loops);
  ~RemasteredSounds();

  struct Made {
    std::shared_ptr<MappedWave> wave;
    float gain = 1;  // to be played this much louder
  };
  bool Find(const std::string& wave, Made* made) const;        // false: the original
  SoundVariety VarietyOf(const std::string& sound) const;      // "uelweapon/uel0201_cannon_sgl"
  void Wait();  // (tests: until the book as it is now is made)
  struct Counts {
    int ready = 0, made = 0, strange = 0;  // playable; of them made by this run; left alone, as the wave is another one
  };
  Counts counts() const;

 private:
  void Run();
  bool ReadBook();
  void MakeAll();
  std::shared_ptr<const Samples> Layer(const std::string& from, std::string* hash);
  const WaveEntry* EntryOf(const std::string& wave, const Bank** bank) const;

  const Place place_;
  const std::map<std::string, Bank> banks_;
  const std::map<std::string, bool> loops_;
  SoundBook book_;    // (the thread's)
  std::string text_;  // the book as it was read last
  mutable std::mutex mutex_;
  std::condition_variable wake_, done_;
  std::map<std::string, Made> ready_;
  std::map<std::string, SoundVariety> variety_;
  Counts counts_;
  bool busy_ = true;
  std::atomic<bool> quit_{false};
  std::thread thread_;
};

}  // namespace moho::ui::sound
