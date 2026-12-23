// The game's sounds and how they are made anew, without a window: what Takumi's Sound page (sound_page.h) and the tool's sound
// commands (sound_commands.h) both work on. The game's files are only read. Everything set is kept at once in <work>/sounds.json;
// our own recordings lie in <work>/sounds. One thread.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "sound/mapped_file.h"
#include "sound/recipes.h"
#include "sound/xact.h"

namespace moho {
class Vfs;
}
namespace maptool {
struct UnitKind;
}

namespace takumi {

struct SoundStart {  // a recipe to start from
  const char* name;
  const char* tip;
  moho::ui::sound::SoundChain chain;
};
const std::vector<SoundStart>& SoundStarts();

class SoundDesk {
 public:
  using Samples = moho::ui::sound::Samples;
  using Recipe = moho::ui::sound::SoundRecipe;

  struct Take {
    std::string bank;  // lower case
    int wave = 0;
    bool loops = false;
    std::string Key() const { return bank + "#" + std::to_string(wave); }
  };
  struct Sound {
    std::string key, name, bank;  // "uelweapon/uel0201_cannon_sgl"; as the file writes it; its bank, lower case
    std::string label;            // "Striker, cannon single"
    std::string all;              // what a search looks through
    std::vector<Take> takes;
  };
  struct Use {  // a sound of a unit
    std::string group, label, sound;
  };

  // The one desk of this program; the first call makes it and reads the banks.
  static SoundDesk& Of(const moho::Vfs* vfs, const std::string& work, const std::vector<maptool::UnitKind>& units);

  const std::map<std::string, Sound>& Sounds() const { return sounds_; }
  const Sound* Find(const std::string& key) const;
  std::vector<Use> UsesOf(const std::string& unit) const;  // its blueprint's, and its shots'
  static bool Fits(const Sound& s, const std::string& words);  // each of the words is somewhere in it (lower case)
  bool Changed(const Sound& s) const;

  const moho::ui::sound::SoundBook& Book() const { return book_; }
  Recipe RecipeOf(const Take& t) const;
  // `change` is put to every take of every one of these sounds: one step of undo. `again`: part of the step before (a drag).
  // False: it changed nothing.
  bool Change(const std::vector<std::string>& sounds, const std::function<void(Recipe&)>& change, bool again = false);
  // Stars, note, variety, versions. Not in the steps of undo. `keep` false: Keep() is the caller's, once (a drag, several sounds).
  void Say(const std::string& sound, const std::function<void(moho::ui::sound::SoundBook::Sound&)>& change, bool keep = true);
  void KeepRecipe(const std::string& name, const Recipe* recipe);  // null: away with it
  void Keep() const;  // (after a drag; the others keep by themselves)
  bool CanUndo() const { return !undo_.empty(); }
  bool CanRedo() const { return !redo_.empty(); }
  std::vector<std::string> Undo() { return Back(undo_, redo_, true); }  // the sounds that changed
  std::vector<std::string> Redo() { return Back(redo_, undo_, false); }

  // What a thread needs to make a take: it may outlive a change on the desk.
  struct Job {
    std::shared_ptr<const moho::ui::sound::MappedFile> file;
    moho::ui::sound::WaveEntry entry;
    std::string wave;
    bool loops = false;
    Recipe recipe;
    std::map<std::string, std::shared_ptr<const Samples>> layers;
    std::shared_ptr<const Samples> Before() const;
    std::shared_ptr<const Samples> After(const std::shared_ptr<const Samples>& before) const;
  };
  Job JobOf(const Take& t, const Recipe* recipe = nullptr);  // null: the one it has

  // A game's wave or a recording of ours, as it is. Null: not there.
  std::shared_ptr<const Samples> LayerOf(const std::string& from);

  void ShowOwnFolder() const;  // in the Explorer
  std::string OwnFolder() const { return work_ + "/sounds"; }
  std::vector<std::string> OwnSounds() const;  // the .wav files there, without their ending
  void OwnFrom(const std::string& name, const std::string& from);  // where it is from and its licence
  std::string LayerName(const std::string& from) const;  // "Boom", "Striker, cannon single"

 private:
  struct Bank {
    std::shared_ptr<const moho::ui::sound::MappedFile> file;
    moho::ui::sound::WaveBankInfo info;
  };
  struct Step {
    std::vector<std::string> sounds;
    std::map<std::string, Recipe> before, after;  // by wave
  };
  const Bank* Waves(const std::string& name, const std::map<std::string, std::string>& files);
  void AddUses(const void* audio, const std::string& group, const std::string& label, std::vector<Use>* uses) const;
  std::string HashOf(const std::string& wave);
  void Put(const std::map<std::string, Recipe>& recipes);
  std::vector<std::string> Back(std::vector<Step>& from, std::vector<Step>& to, bool isUndo);

  const moho::Vfs* vfs_ = nullptr;
  std::string work_;
  std::map<std::string, Bank> banks_;
  std::map<std::string, Sound> sounds_;
  std::map<std::string, std::string> byWave_;  // a wave's first sound
  std::map<std::string, std::shared_ptr<const Samples>> layers_;  // read already
  moho::ui::sound::SoundBook book_;
  bool noKeep_ = false;  // (sounds.json is there, cannot be read, and no copy of it could be made: never written over)
  std::vector<Step> undo_, redo_;
};

}  // namespace takumi
