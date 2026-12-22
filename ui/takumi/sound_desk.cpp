// (sound_desk.h)
#include "sound_desk.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../../render/bp_reader.h"
#include "../../render/maptool/map_units.h"
#include "core/log.h"
#include "core/vfs.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <shellapi.h>

namespace takumi {

using namespace moho::ui::sound;

namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
// "UISelection" -> "UI selection", "Cannon_Sgl" -> "Cannon sgl"
std::string Words(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]), next = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
    const bool afterCapital = i && std::isupper(static_cast<unsigned char>(s[i - 1]));
    if (c == '_') {
      if (!out.empty() && out.back() != ' ') out += ' ';
    } else if (!out.empty() && std::isupper(c) && (!afterCapital || std::islower(next))) {
      if (out.back() != ' ') out += ' ';
      out += static_cast<char>(std::islower(next) ? std::tolower(c) : c);
    } else {
      out += static_cast<char>(c);
    }
  }
  if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

// The sound files' short forms, written out.
std::string Plainly(const std::string& name) {
  const std::pair<const char*, const char*> longer[] = {{"sgl", "single"}, {"dbl", "double"}, {"tri", "triple"}, {"lrg", "large"}, {"lgt", "light"}, {"exp", "experimental"}, {"sml", "small"}, {"med", "medium"}};
  std::string out;
  const std::string words = Words(name);
  for (size_t at = 0; at < words.size();) {
    const size_t end = std::min(words.find(' ', at), words.size());
    std::string word = words.substr(at, end - at);
    for (const auto& [from, to] : longer)
      if (Lower(word) == from) word = to;
    out += (out.empty() ? "" : " ") + word;
    at = end + 1;
  }
  return out;
}

std::string FileText(const std::string& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

const std::vector<SoundStart>& SoundStarts() {
  static const std::vector<SoundStart> all = {
      {"Crisp", "As the original, only clearer", {.clean = 0.2f, .bite = 2.4f, .high = 4, .biteHz = 3500, .highHz = 6000, .crack = 0.06f, .crackLength = 0.4f, .air = 0.15f}},
      {"Crisp, gentle", "For what runs on and on, and what is under water", {.bite = 1.2f, .high = 2, .biteHz = 3500, .highHz = 6000}},
      {"Small gun", "Machine guns, light cannons", {.clean = 0.5f, .warmth = 0.15f, .crack = 0.6f, .weight = 0.25f, .weightHz = 85, .air = 0.5f, .tail = 0.2f, .tailSeconds = 0.7f}},
      {"Cannon", "A tank's gun", {.clean = 0.5f, .warmth = 0.2f, .crack = 0.6f, .weight = 0.5f, .weightHz = 60, .air = 0.5f, .tail = 0.35f, .tailSeconds = 1.3f}},
      {"Big gun", "Battleships, heavy artillery", {.clean = 0.5f, .warmth = 0.2f, .crack = 0.6f, .weight = 0.7f, .weightHz = 38, .air = 0.5f, .tail = 0.45f, .tailSeconds = 2.8f}},
      {"Explosion", "Hits and deaths", {.clean = 0.4f, .warmth = 0.3f, .crack = 0.35f, .weight = 0.7f, .weightHz = 42, .air = 0.4f, .tail = 0.5f, .tailSeconds = 2.4f}},
      {"Missile", "Launches", {.clean = 0.4f, .warmth = 0.25f, .crack = 0.3f, .weight = 0.3f, .weightHz = 50, .air = 0.6f, .tail = 0.35f, .tailSeconds = 1.8f}},
      {"Laser", "Beams and bolts", {.clean = 0.5f, .bite = 2, .warmth = 0.1f, .crack = 0.4f, .crackLength = 0.6f, .air = 0.5f, .tail = 0.2f, .tailSeconds = 0.9f}},
  };
  return all;
}

SoundDesk& SoundDesk::Of(const moho::Vfs* vfs, const std::string& work, const std::vector<maptool::UnitKind>& units) {
  static SoundDesk d;
  if (d.vfs_) return d;
  d.vfs_ = vfs, d.work_ = work;
  std::map<std::string, std::string> files;
  for (const std::string& f : d.vfs_->FindFiles("/sounds", "*.xwb"))
    if (f.find('/', 8) == std::string::npos) files[Lower(f.substr(8, f.size() - 12))] = f;
  std::map<std::string, const maptool::UnitKind*> byId;
  for (const maptool::UnitKind& u : units) byId[u.id] = &u;
  for (const std::string& f : d.vfs_->FindFiles("/sounds", "*.xsb")) {
    if (f.find('/', 8) != std::string::npos) continue;  // (the voices)
    const std::string name = Lower(f.substr(8, f.size() - 12));
    if (name == "music" || name == "fmv_bg" || name == "op_briefing") continue;
    const auto data = d.vfs_->ReadFile(f);
    SoundBankInfo bank;
    std::string why;
    if (!data || !ParseSoundBank(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &bank, &why)) continue;
    for (const auto& [id, def] : bank.cues) {
      Sound cue;
      cue.key = name + "/" + id, cue.name = def.name, cue.bank = name;
      for (const int s : def.sounds)
        for (const PlayEvent& e : bank.sounds[static_cast<size_t>(s)].events)
          for (const WaveChoice& w : e.waves) {
            const std::string in = Lower(bank.waveBanks[static_cast<size_t>(w.bank)]);
            const Bank* waves = d.Waves(in, files);
            if (!waves || w.wave < 0 || w.wave >= static_cast<int>(waves->info.entries.size())) continue;
            const WaveEntry& x = waves->info.entries[static_cast<size_t>(w.wave)];
            if (std::any_of(cue.takes.begin(), cue.takes.end(), [&](const Take& t) { return t.bank == in && t.wave == w.wave; })) continue;
            if (x.tag != 0 || x.bits != 16 || x.channels < 1 || x.channels > 2 || x.rate < 1000 || x.offset + x.length > waves->file->size()) continue;
            if (x.length < 64 || x.length / static_cast<uint32_t>(2 * x.channels * x.rate) > 60) continue;
            cue.takes.push_back({in, w.wave, e.loops != 0});
          }
      if (cue.takes.empty()) continue;
      cue.label = Plainly(cue.name);
      const auto u = byId.find(id.substr(0, 7));
      if (u != byId.end() && id.size() > 8) {
        const std::string& name = u->second->name.empty() ? u->second->what : u->second->name;
        if (!name.empty()) cue.label = name + ", " + Lower(Plainly(cue.name.substr(8)));
      }
      cue.all = Lower(cue.name + " " + cue.label + " " + cue.bank + (u != byId.end() ? " " + u->second->what : ""));
      for (const Take& t : cue.takes) d.byWave_.emplace(t.Key(), cue.key);
      d.sounds_[cue.key] = std::move(cue);
    }
  }
  std::error_code none;
  if (!d.book_.Read(FileText(work + "/sounds.json")) && std::filesystem::exists(work + "/sounds.json", none)) {
    // (a book that cannot be read, a slip of a hand in it: set aside, or the next change would write an empty one over it)
    std::error_code wrong;
    std::filesystem::copy_file(work + "/sounds.json", work + "/sounds.json.damaged", std::filesystem::copy_options::overwrite_existing, wrong);
    d.noKeep_ = static_cast<bool>(wrong);
    Logf(LogLevel::Warning, "the sound desk: %s/sounds.json cannot be read: %s", work.c_str(), wrong ? "no copy of it could be made, so nothing is kept of what is changed now" : "a copy of it is kept as sounds.json.damaged");
  }
  for (auto& [wave, w] : d.book_.waves)
    if (w.source.empty()) w.source = d.HashOf(wave);
  return d;
}

const SoundDesk::Bank* SoundDesk::Waves(const std::string& name, const std::map<std::string, std::string>& files) {
  const auto [at, fresh] = banks_.try_emplace(name);
  if (const auto f = files.find(name); fresh && f != files.end()) {
    Bank& bank = at->second;
    const std::string host = vfs_->ChunkName(f->second);
    if (!host.empty()) bank.file = MappedFile::Open(host.substr(1));
    if (!bank.file)
      if (auto data = vfs_->ReadFile(f->second)) bank.file = MappedFile::FromBytes(std::move(*data));
    if (bank.file && !ParseWaveBank(bank.file->data(), bank.file->size(), &bank.info)) bank.file = nullptr;
  }
  return at->second.file ? &at->second : nullptr;
}

const SoundDesk::Sound* SoundDesk::Find(const std::string& key) const {
  const auto at = sounds_.find(key);
  return at == sounds_.end() ? nullptr : &at->second;
}

// What a blueprint's Audio names; a sound that is there already is not added again.
void SoundDesk::AddUses(const void* from, const std::string& group, const std::string& label, std::vector<Use>* uses) const {
  const render::BpValue& audio = *static_cast<const render::BpValue*>(from);
  for (const bool fire : {true, false})  // (the shot itself first)
    for (const auto& [event, sound] : audio.fields) {
      const std::string key = Lower(sound["Bank"].StringOr("") + "/" + sound["Cue"].StringOr(""));
      if ((Lower(event) == "fire") != fire || !sounds_.count(key) || std::any_of(uses->begin(), uses->end(), [&](const Use& u) { return u.sound == key; })) continue;
      uses->push_back({group, label.empty() ? Words(event) : label + (fire ? "" : ", " + Lower(Words(event))), key});
    }
}
std::vector<SoundDesk::Use> SoundDesk::UsesOf(const std::string& id) const {
  std::vector<Use> uses;
  const auto file = id.empty() ? std::nullopt : vfs_->ReadFile("/units/" + id + "/" + id + "_unit.bp");
  render::BpValue bp;
  if (!file || !render::ReadBlueprintFile(*file, &bp)) return uses;
  for (const render::BpValue& w : bp["Weapon"].items) AddUses(&w["Audio"], "Weapons", w["DisplayName"].StringOr(Words(w["Label"].StringOr("Weapon"))), &uses);
  for (const render::BpValue& w : bp["Weapon"].items) {
    const std::string shot = w["ProjectileId"].StringOr("");
    const auto text = shot.empty() ? std::nullopt : vfs_->ReadFile(shot);
    render::BpValue p;
    if (text && render::ReadBlueprintFile(*text, &p)) AddUses(&p["Audio"], "Its shots", w["DisplayName"].StringOr("Shot"), &uses);
  }
  AddUses(&bp["Audio"], "The unit", "", &uses);
  return uses;
}

bool SoundDesk::Fits(const Sound& s, const std::string& words) {
  for (size_t at = 0; at < words.size();) {
    const size_t end = std::min(words.find(' ', at), words.size());
    if (s.all.find(words.substr(at, end - at)) == std::string::npos) return false;
    at = end + 1;
  }
  return true;
}
bool SoundDesk::Changed(const Sound& s) const {
  return std::any_of(s.takes.begin(), s.takes.end(), [this](const Take& t) { return book_.waves.count(t.Key()) != 0; });
}

// --- what is kept ---

void SoundDesk::Keep() const {
  if (noKeep_) return Logf(LogLevel::Warning, "the sound desk: the last change is not kept (sounds.json could not be read at the start)");
  const std::string file = work_ + "/sounds.json";
  {
    std::ofstream out(file + ".new", std::ios::binary);
    out << book_.Text();
    if (!out.flush()) return Logf(LogLevel::Warning, "the sound desk: %s cannot be written: the last change is not kept", file.c_str());
  }
  std::error_code wrong;
  std::filesystem::rename(file + ".new", file, wrong);
  if (wrong) Logf(LogLevel::Warning, "the sound desk: %s cannot be written (%s): the last change is not kept", file.c_str(), wrong.message().c_str());
}
SoundDesk::Recipe SoundDesk::RecipeOf(const Take& t) const {
  const auto at = book_.waves.find(t.Key());
  return at == book_.waves.end() ? Recipe() : at->second.recipe;
}
std::string SoundDesk::HashOf(const std::string& wave) {
  const auto at = byWave_.find(wave);
  if (at == byWave_.end()) return "";
  for (const Take& t : sounds_[at->second].takes) {
    if (t.Key() != wave) continue;
    const Bank& bank = banks_[t.bank];
    const WaveEntry& x = bank.info.entries[static_cast<size_t>(t.wave)];
    return WaveHash(bank.file->data() + x.offset, x.length);
  }
  return "";
}
void SoundDesk::Put(const std::map<std::string, Recipe>& recipes) {
  for (const auto& [wave, r] : recipes) {
    if (r == Recipe()) {
      book_.waves.erase(wave);
      continue;
    }
    SoundBook::Wave& w = book_.waves[wave];
    w.recipe = r;
    if (w.source.empty()) w.source = HashOf(wave);
  }
}
bool SoundDesk::Change(const std::vector<std::string>& sounds, const std::function<void(Recipe&)>& change, bool again) {
  Step step{sounds, {}, {}};
  for (const std::string& key : sounds)
    if (const Sound* s = Find(key))
      for (const Take& t : s->takes) {
        Recipe r = RecipeOf(t);
        step.before.emplace(t.Key(), r);
        change(r);
        step.after.emplace(t.Key(), std::move(r));
      }
  if (step.after == step.before) return false;
  Put(step.after);
  if (again && !undo_.empty() && undo_.back().sounds == sounds) {
    undo_.back().after = std::move(step.after);
    return true;
  }
  undo_.push_back(std::move(step));
  redo_.clear();
  if (!again) Keep();
  return true;
}
std::vector<std::string> SoundDesk::Back(std::vector<Step>& from, std::vector<Step>& to, bool isUndo) {
  if (from.empty()) return {};
  to.push_back(std::move(from.back()));
  from.pop_back();
  Put(isUndo ? to.back().before : to.back().after);
  Keep();
  return to.back().sounds;
}
void SoundDesk::Say(const std::string& sound, const std::function<void(SoundBook::Sound&)>& change) {
  change(book_.sounds[sound]);
  if (book_.sounds[sound].Empty()) book_.sounds.erase(sound);
  Keep();
}
void SoundDesk::KeepRecipe(const std::string& name, const Recipe* recipe) {
  if (recipe) book_.recipes[name] = *recipe;
  else book_.recipes.erase(name);
  Keep();
}

// --- making ---

std::shared_ptr<const Samples> SoundDesk::Job::Before() const {
  return std::make_shared<const Samples>(Plain(reinterpret_cast<const int16_t*>(file->data() + entry.offset), entry.channels, entry.rate, entry.length / static_cast<uint32_t>(2 * entry.channels)));
}
std::shared_ptr<const Samples> SoundDesk::Job::After(const std::shared_ptr<const Samples>& before) const {
  if (!recipe.Any()) return before;
  return std::make_shared<const Samples>(Remaster(*before, recipe, loops, [this](const std::string& from) {
    const auto at = layers.find(from);
    return at == layers.end() ? nullptr : at->second;
  }));
}
SoundDesk::Job SoundDesk::JobOf(const Take& t, const Recipe* recipe) {
  const Bank& bank = banks_[t.bank];
  Job j{bank.file, bank.info.entries[static_cast<size_t>(t.wave)], t.Key(), t.loops, recipe ? *recipe : RecipeOf(t), {}};
  for (const SoundLayer& l : j.recipe.layers)
    if (l.from.compare(0, 5, "made:") != 0 && !j.layers.count(l.from)) j.layers[l.from] = LayerOf(l.from);
  return j;
}
std::shared_ptr<const Samples> SoundDesk::LayerOf(const std::string& from) {
  if (const auto at = layers_.find(from); at != layers_.end()) return at->second;
  std::shared_ptr<const Samples> there;
  if (from.compare(0, 4, "own:") == 0) {
    Samples s;
    std::string why;
    if (ReadWav(FileText(OwnFile(work_, from)), &s, &why)) there = std::make_shared<const Samples>(std::move(s));
  } else if (const auto at = byWave_.find(from); at != byWave_.end()) {
    for (const Take& t : sounds_[at->second].takes)
      if (t.Key() == from) there = JobOf(t).Before();
  }
  if (there) layers_[from] = there;
  return there;
}
void SoundDesk::ShowOwnFolder() const {
  std::error_code wrong;
  std::filesystem::create_directories(OwnFolder(), wrong);
  ShellExecuteW(nullptr, L"open", std::filesystem::absolute(OwnFolder(), wrong).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
std::vector<std::string> SoundDesk::OwnSounds() const {
  std::vector<std::string> out;
  std::error_code wrong;
  for (const auto& f : std::filesystem::directory_iterator(OwnFolder(), wrong))
    if (Lower(f.path().extension().string()) == ".wav") out.push_back(f.path().stem().string());
  std::sort(out.begin(), out.end());
  return out;
}
void SoundDesk::OwnFrom(const std::string& name, const std::string& from) {
  if (from.empty()) book_.own.erase(name);
  else book_.own[name] = from;
  Keep();
}
std::string SoundDesk::LayerName(const std::string& from) const {
  if (from.compare(0, 4, "own:") == 0) return from.substr(4);
  for (const MadeSound& m : MadeSounds())
    if (from == "made:" + std::string(m.id)) return m.name;
  const auto at = byWave_.find(from);
  return at == byWave_.end() ? from : sounds_.at(at->second).label;
}

}  // namespace takumi
