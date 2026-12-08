// (sound_page.h)
#include "sound_page.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <mutex>
#include <random>

#include "../../render/bp_reader.h"
#include "../../render/json.h"
#include "../../render/maptool/map_commands.h"
#include "../../render/maptool/map_units.h"
#include "core/vfs.h"
#include "icons.h"
#include "imgui.h"
#include "sound/device.h"
#include "sound/mixer.h"
#include "sound/remaster.h"
#include "sound/xact.h"
#include "widgets.h"

namespace takumi {

using namespace moho::ui::sound;

namespace {

constexpr int kColumns = 420, kBands = 40;
constexpr float kListWidth = 300;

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

struct Value {  // of a chain, as the file names it
  const char* name;
  float SoundChain::* value;
};
constexpr Value kValues[] = {{"clean", &SoundChain::clean}, {"crack", &SoundChain::crack},   {"weight", &SoundChain::weight}, {"weight_hz", &SoundChain::weightHz},
                             {"air", &SoundChain::air},     {"warmth", &SoundChain::warmth}, {"tail", &SoundChain::tail},     {"tail_seconds", &SoundChain::tailSeconds},
                             {"low", &SoundChain::low},     {"middle", &SoundChain::middle}, {"high", &SoundChain::high},     {"louder", &SoundChain::louder}};

struct Recipe {  // to start from
  const char* name;
  const char* tip;
  SoundChain chain;
};
const Recipe kRecipes[] = {
    {"Small gun", "Machine guns, light cannons", {.clean = 0.5f, .crack = 0.6f, .weight = 0.25f, .weightHz = 85, .air = 0.5f, .warmth = 0.15f, .tail = 0.2f, .tailSeconds = 0.7f}},
    {"Cannon", "A tank's gun", {.clean = 0.5f, .crack = 0.6f, .weight = 0.5f, .weightHz = 60, .air = 0.5f, .warmth = 0.2f, .tail = 0.35f, .tailSeconds = 1.3f}},
    {"Big gun", "Battleships, heavy artillery", {.clean = 0.5f, .crack = 0.6f, .weight = 0.7f, .weightHz = 38, .air = 0.5f, .warmth = 0.2f, .tail = 0.45f, .tailSeconds = 2.8f}},
    {"Explosion", "Hits and deaths", {.clean = 0.4f, .crack = 0.35f, .weight = 0.7f, .weightHz = 42, .air = 0.4f, .warmth = 0.3f, .tail = 0.5f, .tailSeconds = 2.4f}},
};

// Both versions at once: one is heard, and the change from one to the other is a short blend.
class PairWave : public WaveData {
 public:
  PairWave() { channels = 2, rate = Mixer::kRate, frames = int64_t{1} << 40; }
  // `pause`: frames of silence before it plays again; `by`: both times this
  void Set(std::shared_ptr<const Samples> before, std::shared_ptr<const Samples> after, int64_t pause, float by) {
    std::lock_guard<std::mutex> lock(mutex_);
    before_ = std::move(before), after_ = std::move(after), by_ = by;
    length_ = std::max<int64_t>(1, std::max(before_->frames(), after_->frames()) + pause);
  }
  void StartAs(bool isAfter) { after = isAfter, blend_ = isAfter ? 1.0f : 0.0f; }
  void Read(int64_t frame, int count, int16_t* out) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (const int64_t to = seek.exchange(-1); to >= 0) begin_ = frame - to;
    const float wanted = after ? 1.0f : 0.0f;
    for (int i = 0; i < count; ++i) {
      int64_t at = frame + i - begin_;
      if (at >= length_ && again) begin_ = frame + i, at = 0;
      if (at < 0) at += length_;  // (the mixer reads a frame or two a second time)
      if (at >= length_) over = true;
      blend_ += (wanted - blend_) * 0.004f;
      for (int ear = 0; ear < 2; ++ear) {
        const float v = (Of(*before_, at, ear) * (1 - blend_) + Of(*after_, at, ear) * blend_) * by_;
        out[i * 2 + ear] = static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767);
      }
    }
    place = std::clamp<int64_t>(frame + count - begin_, 0, length_);
  }
  std::atomic<bool> after{true}, again{false}, over{false};
  std::atomic<int64_t> place{0}, seek{-1};

 private:
  static float Of(const Samples& s, int64_t at, int ear) {
    if (at < 0 || at >= s.frames()) return 0;
    return s.data[static_cast<size_t>(at * s.channels + (s.channels > 1 ? ear : 0))] * s.gain;
  }
  std::mutex mutex_;
  std::shared_ptr<const Samples> before_, after_;
  int64_t length_ = 1, begin_ = 0;
  float by_ = 1, blend_ = 1;
};

struct Picture {
  std::vector<std::pair<float, float>> shape;  // the lowest and the highest, in kColumns pieces
  std::vector<float> bands;
  float peak = 0;
};
struct Made {
  std::string wave;
  SoundChain chain;
  std::shared_ptr<const Samples> before, after;
  Picture pictures[2];  // both over the longer one's time
  float seconds = 0;
};

Picture PictureOf(const Samples& s, int64_t frames) {
  Picture p;
  p.shape.resize(kColumns);
  for (int i = 0; i < kColumns; ++i) {
    const int64_t from = frames * i / kColumns, to = std::min(s.frames(), std::max(from + 1, frames * (i + 1) / kColumns));
    auto& [low, high] = p.shape[static_cast<size_t>(i)];
    for (int64_t k = from * s.channels; k < to * s.channels; ++k) {
      const float v = s.data[static_cast<size_t>(k)] * s.gain;
      low = std::min(low, v), high = std::max(high, v);
    }
    p.peak = std::max({p.peak, high, -low});
  }
  p.bands = Bands(s, kBands);
  return p;
}

std::shared_ptr<const Made> Make(std::shared_ptr<const MappedFile> file, WaveEntry x, std::string wave, SoundChain chain, bool loops, std::shared_ptr<const Samples> before) {
  auto m = std::make_shared<Made>();
  m->wave = std::move(wave), m->chain = chain;
  m->before = before ? before : std::make_shared<const Samples>(Plain(reinterpret_cast<const int16_t*>(file->data() + x.offset), x.channels, x.rate, x.length / static_cast<uint32_t>(2 * x.channels)));
  m->after = chain.Any() ? std::make_shared<const Samples>(Remaster(*m->before, chain, loops)) : m->before;
  const int64_t frames = std::max(m->before->frames(), m->after->frames());
  m->seconds = static_cast<float>(frames) / Mixer::kRate;
  m->pictures[0] = PictureOf(*m->before, frames);
  m->pictures[1] = PictureOf(*m->after, frames);
  return m;
}

}  // namespace

struct SoundPage::Impl {
  const moho::Vfs* vfs = nullptr;
  std::string work;
  const std::vector<maptool::UnitKind>* units = nullptr;
  bool aloud = true;
  std::function<void(const std::string&)>* say = nullptr;

  struct WaveBank {
    std::shared_ptr<const MappedFile> file;
    WaveBankInfo info;
  };
  struct Take {
    std::string bank;  // lower case
    int wave = 0;
    bool loops = false;
    std::string Key() const { return bank + "#" + std::to_string(wave); }
  };
  struct Cue {
    std::string key, name, bank;  // "uelweapon/uel0201_cannon_sgl"; as the file writes it; its bank, lower case
    std::string label;            // "Striker, cannon single"
    std::string all;              // what a search looks through
    std::vector<Take> takes;
  };
  std::map<std::string, WaveBank> waveBanks;
  std::map<std::string, Cue> cues;
  bool read = false;

  struct Verdict {
    int stars = 0;
    std::string note;
  };
  std::map<std::string, SoundChain> chains;  // by wave
  std::map<std::string, Verdict> verdicts;   // by cue

  struct Step {  // of undo: the waves' chains before and after
    std::string cue;
    std::map<std::string, SoundChain> before, after;
  };
  std::vector<Step> undo, redo;
  bool dragging = false;

  std::string unit, chosen;
  struct Use {  // a sound of the unit
    std::string group, label, cue;
  };
  std::vector<Use> uses;
  int how = 0, kind = 0;  // This unit, All sounds; which of all
  char search[64] = "", note[400] = "";
  int take = 0;
  SoundChain copied;
  bool hasCopy = false;

  Mixer mixer;
  std::unique_ptr<OutputDevice> device;
  std::shared_ptr<PairWave> playing;
  int voice = 0;
  double quietSince = 0;
  bool after = true, again = false, wanted = false;  // wanted: to be played once it is made
  std::future<std::shared_ptr<const Made>> making;
  std::shared_ptr<const Made> made;

  struct {
    bool on = false, swapped = false, heardB = false;  // swapped: A is the new one
    int ours = 0, theirs = 0;
  } blind;

  // --- the game's sounds ---

  void ReadAll() {
    if (read) return;
    read = true;
    std::map<std::string, std::string> files;
    for (const std::string& f : vfs->FindFiles("/sounds", "*.xwb"))
      if (f.find('/', 8) == std::string::npos) files[Lower(f.substr(8, f.size() - 12))] = f;
    std::map<std::string, const maptool::UnitKind*> byId;
    for (const maptool::UnitKind& u : *units) byId[u.id] = &u;
    for (const std::string& f : vfs->FindFiles("/sounds", "*.xsb")) {
      if (f.find('/', 8) != std::string::npos) continue;  // (the voices)
      const std::string name = Lower(f.substr(8, f.size() - 12));
      if (name == "music" || name == "fmv_bg" || name == "op_briefing") continue;
      const auto data = vfs->ReadFile(f);
      SoundBankInfo bank;
      std::string why;
      if (!data || !ParseSoundBank(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &bank, &why)) continue;
      for (const auto& [id, def] : bank.cues) {
        Cue cue;
        cue.key = name + "/" + id, cue.name = def.name, cue.bank = name;
        for (const int s : def.sounds)
          for (const PlayEvent& e : bank.sounds[static_cast<size_t>(s)].events)
            for (const WaveChoice& w : e.waves) {
              const std::string in = Lower(bank.waveBanks[static_cast<size_t>(w.bank)]);
              const WaveBank* waves = Waves(in, files);
              if (!waves || w.wave < 0 || w.wave >= static_cast<int>(waves->info.entries.size())) continue;
              const WaveEntry& x = waves->info.entries[static_cast<size_t>(w.wave)];
              if (std::any_of(cue.takes.begin(), cue.takes.end(), [&](const Take& t) { return t.bank == in && t.wave == w.wave; })) continue;
              if (x.tag != 0 || x.bits != 16 || x.channels < 1 || x.channels > 2 || x.rate < 1000 || x.offset + x.length > waves->file->size()) continue;
              if (x.length < 64 || x.length / static_cast<uint32_t>(2 * x.channels * x.rate) > 60) continue;
              cue.takes.push_back({in, w.wave, e.loops == 255});
            }
        if (cue.takes.empty()) continue;
        cue.label = Plainly(cue.name);
        const auto u = byId.find(id.substr(0, 7));
        if (u != byId.end() && id.size() > 8) {
          const std::string& name = u->second->name.empty() ? u->second->what : u->second->name;
          if (!name.empty()) cue.label = name + ", " + Lower(Plainly(cue.name.substr(8)));
        }
        cue.all = Lower(cue.name + " " + cue.label + " " + cue.bank + (u != byId.end() ? " " + u->second->what : ""));
        cues[cue.key] = std::move(cue);
      }
    }
    ReadKept();
  }
  const WaveBank* Waves(const std::string& name, const std::map<std::string, std::string>& files) {
    const auto [at, fresh] = waveBanks.try_emplace(name);
    if (const auto f = files.find(name); fresh && f != files.end()) {
      WaveBank& bank = at->second;
      const std::string host = vfs->ChunkName(f->second);
      if (!host.empty()) bank.file = MappedFile::Open(host.substr(1));
      if (!bank.file)
        if (auto data = vfs->ReadFile(f->second)) bank.file = MappedFile::FromBytes(std::move(*data));
      if (bank.file && !ParseWaveBank(bank.file->data(), bank.file->size(), &bank.info)) bank.file = nullptr;
    }
    return at->second.file ? &at->second : nullptr;
  }

  // What a blueprint's Audio names; a cue that is there already is not added again.
  void AddUses(const render::BpValue& audio, const std::string& group, const std::string& label) {
    for (const bool fire : {true, false})  // (the shot itself first)
      for (const auto& [event, sound] : audio.fields) {
        const std::string key = Lower(sound["Bank"].StringOr("") + "/" + sound["Cue"].StringOr(""));
        if ((Lower(event) == "fire") != fire || !cues.count(key) || std::any_of(uses.begin(), uses.end(), [&](const Use& u) { return u.cue == key; })) continue;
        uses.push_back({group, label.empty() ? Words(event) : label + (fire ? "" : ", " + Lower(Words(event))), key});
      }
  }
  void ReadUnit(const std::string& id) {
    unit = id;
    uses.clear();
    const auto file = id.empty() ? std::nullopt : vfs->ReadFile("/units/" + id + "/" + id + "_unit.bp");
    render::BpValue bp;
    if (!file || !render::ReadBlueprintFile(*file, &bp)) return;
    for (const render::BpValue& w : bp["Weapon"].items) AddUses(w["Audio"], "Weapons", w["DisplayName"].StringOr(Words(w["Label"].StringOr("Weapon"))));
    for (const render::BpValue& w : bp["Weapon"].items) {
      const std::string id2 = w["ProjectileId"].StringOr("");
      const auto shot = id2.empty() ? std::nullopt : vfs->ReadFile(id2);
      render::BpValue p;
      if (shot && render::ReadBlueprintFile(*shot, &p)) AddUses(p["Audio"], "Its shots", w["DisplayName"].StringOr("Shot"));
    }
    AddUses(bp["Audio"], "The unit", "");
  }

  // --- what is kept ---

  void ReadKept() {
    std::ifstream in(work + "/sounds.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    render::JsonValue v;
    std::string why;
    if (text.empty() || !render::ReadJson(text, &v, &why)) return;
    for (const auto& [wave, values] : v["waves"].members) {
      SoundChain c;
      for (const Value& k : kValues) c.*k.value = static_cast<float>(values[k.name].NumberOr(static_cast<double>(c.*k.value)));
      chains[wave] = c;
    }
    for (const auto& [cue, values] : v["sounds"].members) verdicts[cue] = {std::clamp(static_cast<int>(values["stars"].NumberOr(0)), 0, 5), values["note"].StringOr("")};
  }
  void Keep() const {
    const std::string file = work + "/sounds.json";
    {
      std::ofstream out(file + ".new", std::ios::binary);
      out << "{\"waves\": {";
      const char* comma = "\n";
      for (const auto& [wave, c] : chains) {
        out << comma << "  " << maptool::Quoted(wave) << ": {";
        const char* between = "";
        for (const Value& k : kValues)
          if (c.*k.value != SoundChain().*k.value) {
            char number[64];
            std::snprintf(number, sizeof number, "%s\"%s\": %.4g", between, k.name, static_cast<double>(c.*k.value));
            out << number;
            between = ", ";
          }
        out << "}";
        comma = ",\n";
      }
      out << "},\n\"sounds\": {";
      comma = "\n";
      for (const auto& [cue, v] : verdicts) {
        if (!v.stars && v.note.empty()) continue;
        out << comma << "  " << maptool::Quoted(cue) << ": {\"stars\": " << v.stars << ", \"note\": " << maptool::Quoted(v.note) << "}";
        comma = ",\n";
      }
      out << "}}\n";
      if (!out.flush()) return;
    }
    std::error_code wrong;
    std::filesystem::rename(file + ".new", file, wrong);
  }

  const Cue* Now() const {
    const auto at = cues.find(chosen);
    return at == cues.end() ? nullptr : &at->second;
  }
  const Take& TakeOf(const Cue& c) const { return c.takes[static_cast<size_t>(take)]; }
  bool Heard(const Cue& c) const { return made && made->wave == TakeOf(c).Key(); }  // (what is chosen is made)
  SoundChain ChainOf(const std::string& wave) const {
    const auto at = chains.find(wave);
    return at == chains.end() ? SoundChain() : at->second;
  }
  bool Changed(const Cue& c) const {
    return std::any_of(c.takes.begin(), c.takes.end(), [this](const Take& t) { return chains.count(t.Key()) != 0; });
  }
  void Put(const std::map<std::string, SoundChain>& values) {
    for (const auto& [wave, c] : values) {
      if (c == SoundChain()) chains.erase(wave);
      else chains[wave] = c;
    }
  }
  // Every take of the sound gets it. One drag is one step of undo.
  void Change(const SoundChain& to, bool done) {
    const Cue* c = Now();
    if (!c) return;
    if (!dragging) {
      Step step{.cue = c->key, .before = {}, .after = {}};
      for (const Take& t : c->takes) step.before[t.Key()] = ChainOf(t.Key());
      undo.push_back(std::move(step));
      redo.clear();
    }
    dragging = true;
    for (const Take& t : c->takes) undo.back().after[t.Key()] = to;
    Put(undo.back().after);
    if (done) EndChange();
  }
  void EndChange() {
    dragging = false;
    if (!undo.empty() && undo.back().before == undo.back().after) undo.pop_back();
    Keep();
  }
  void Back(std::vector<Step>& from, std::vector<Step>& to, bool isUndo) {
    if (from.empty() || dragging) return;
    to.push_back(std::move(from.back()));
    from.pop_back();
    Put(isUndo ? to.back().before : to.back().after);
    if (chosen != to.back().cue) Choose(to.back().cue, false);
    Keep();
  }

  // --- playing ---

  bool HearsAfter() const { return blind.on ? blind.heardB != blind.swapped : after; }
  // Once a frame: what is chosen is made, on a thread; what was made is taken.
  void Work() {
    if (dragging && !ImGui::IsMouseDown(0)) EndChange();
    const Cue* c = Now();
    if (making.valid() && making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      made = making.get();
      if (c && Heard(*c)) {
        if (playing) Give();
        else if (wanted) Start();
      }
    }
    if (c && !making.valid() && (!Heard(*c) || !(made->chain == ChainOf(made->wave)))) {
      const Take& t = TakeOf(*c);
      const WaveBank& bank = waveBanks[t.bank];
      making = std::async(std::launch::async, Make, bank.file, bank.info.entries[static_cast<size_t>(t.wave)], t.Key(), ChainOf(t.Key()), t.loops, Heard(*c) ? made->before : nullptr);
    }
    if (playing) {
      playing->after = HearsAfter();
      playing->again = again;
      if (playing->over) Stop();
      quietSince = ImGui::GetTime();
    } else if (device && ImGui::GetTime() > quietSince + 20) {
      device.reset();
    }
  }
  void Give() {
    const float most = std::max({made->pictures[0].peak, made->pictures[1].peak, 0.01f});
    playing->Set(made->before, made->after, TakeOf(*Now()).loops ? 0 : Mixer::kRate * 2 / 5, std::min(1.0f, 0.97f / most));
  }
  void Start() {
    Stop();
    const Cue* c = Now();
    wanted = c && !Heard(*c);  // (Work)
    if (!c || wanted) return;
    if (!device && aloud) device = OpenOutputDevice(&mixer);
    if (!device) device = OpenSilentDevice(&mixer);
    playing = std::make_shared<PairWave>();
    playing->StartAs(HearsAfter());
    playing->again = again;
    Give();
    voice = mixer.Add(playing, 1, 1, 0, -1, 0);
    mixer.Start(voice);
  }
  void Stop() {
    if (voice) mixer.Stop(voice, true);
    voice = 0;
    playing.reset();
    wanted = false;
  }
  void Choose(const std::string& cue, bool play = true) {
    if (dragging) EndChange();
    if (chosen != cue) {
      Stop();
      chosen = cue;
      take = 0;
      if (blind.on) blind.on = again = false;
      const auto v = verdicts.find(cue);
      std::snprintf(note, sizeof note, "%s", v == verdicts.end() ? "" : v->second.note.c_str());
    }
    if (play) Start();
  }

  // --- the panels ---

  void SoundRow(const Cue& c, const std::string& label) {
    const auto v = verdicts.find(c.key);
    std::string small = v != verdicts.end() && v->second.stars ? std::to_string(v->second.stars) + " of 5" : "";
    if (Changed(c)) small += small.empty() ? "New" : ", new";
    if (Row(c.key.c_str(), label, small, c.key == chosen)) Choose(c.key);
    Tip(c.name + (c.takes.size() > 1 ? ", " + std::to_string(c.takes.size()) + " takes" : ""));
  }
  void List(float most) {
    BeginPanel("##sounds", ImVec2(S(kEdge), S(kRailTop)), kListWidth, how == 0 ? 0 : most / look.scale, 14, ImVec2(0, 0), most);
    const char* ways[] = {"This unit", "All sounds"};
    Choice("##ways", ways, 2, &how);
    Gap(10);
    if (how == 0) {
      if (uses.empty()) Hint(unit.empty() ? "Choose a unit at the top left to hear its sounds." : "This unit has no sounds of its own.");
      std::string group;
      for (const Use& u : uses) {
        if (u.group != group) Heading((group = u.group).c_str());
        SoundRow(cues[u.cue], u.label);
      }
      EndPanel();
      return;
    }
    Search("##search", search, sizeof search, "Unit, weapon or name");
    Gap(8);
    const char* kinds[] = {"All", "Guns", "Booms", "Menu", "New"};
    Choice("##kinds", kinds, 5, &kind);
    Gap(8);
    ImGui::BeginChild("##allsounds", ImVec2(0, 0));
    const std::string words = Lower(search);
    int n = 0, more = 0;
    for (const auto& [key, c] : cues) {
      const auto in = [&c](const char* part) { return c.bank.find(part) != std::string::npos; };
      if ((kind == 1 && !in("weapon")) || (kind == 2 && !in("destroy") && !in("explosion") && !in("impact")) || (kind == 3 && !in("interface") && !in("select"))) continue;
      if (kind == 4 && !Changed(c) && !verdicts.count(key)) continue;
      bool fits = true;
      for (size_t at = 0; at < words.size() && fits;) {
        const size_t end = std::min(words.find(' ', at), words.size());
        fits = c.all.find(words.substr(at, end - at)) != std::string::npos;
        at = end + 1;
      }
      if (!fits || (n >= 200 && ++more)) continue;
      ++n;
      SoundRow(c, c.label);
    }
    if (!n) Hint(kind == 4 ? "Nothing changed or rated yet." : "No sound by that name.");
    if (more) Hint(("And " + std::to_string(more) + " more: search for them.").c_str());
    ImGui::EndChild();
    EndPanel();
  }

  static void DrawShape(ImDrawList* list, ImVec2 at, ImVec2 is, const Picture& p, float most, ImU32 colour) {
    const float y = at.y + is.y / 2, each = is.x / kColumns;
    for (int i = 0; i < kColumns; ++i) {
      const auto& [low, high] = p.shape[static_cast<size_t>(i)];
      const float x = at.x + each * static_cast<float>(i);
      list->AddRectFilled(ImVec2(x, y - std::max(high / most * is.y / 2, S(0.5f))), ImVec2(x + each, y - std::min(low / most * is.y / 2, -S(0.5f))), colour);
    }
  }
  void Player() {
    const Cue* c = Now();
    if (!c) return;
    const bool there = Heard(*c);
    const ImVec2 window = ImGui::GetIO().DisplaySize;
    BeginPanel("##player", ImVec2(S(kEdge + kListWidth + 12), window.y - S(kEdge)), std::max(420.0f, window.x / look.scale - 2 * kEdge - kListWidth - kSideWidth - 24), 0, 14, ImVec2(0, 1));
    const float room = ImGui::GetContentRegionAvail().x, bandsWide = room > S(760) ? S(250) : 0, wide = room - (bandsWide > 0 ? bandsWide + S(16) : 0), tall = S(64), both = tall * 2 + S(8);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImGui::InvisibleButton("##place", ImVec2(wide, both));
    if (ImGui::IsItemActive() && there && (ImGui::IsItemActivated() || ImGui::GetIO().MouseDelta.x != 0)) {
      if (!playing) Start();
      playing->seek = static_cast<int64_t>(std::clamp((ImGui::GetIO().MousePos.x - at.x) / wide, 0.0f, 0.999f) * made->seconds * Mixer::kRate);
    }
    const char* names[] = {"Before", "After"};
    const char* letters[] = {"A", "B"};
    for (int i = 0; i < 2; ++i) {
      const ImVec2 a(at.x, at.y + static_cast<float>(i) * (tall + S(8)));
      const bool on = (blind.on ? blind.heardB : after) == (i == 1);
      list->AddRectFilled(a, ImVec2(a.x + wide, a.y + tall), Ink(on ? 0.07f : 0.035f), S(kRoundInside));
      if (blind.on) PutText(list, ImVec2(a.x + wide / 2, a.y + tall / 2), "Hidden until you pick", kSmall, look.theme->quiet, false, kMiddle);
      else if (there) DrawShape(list, ImVec2(a.x, a.y + S(3)), ImVec2(wide, tall - S(6)), made->pictures[i], std::max({made->pictures[0].peak, made->pictures[1].peak, 0.01f}), on ? look.theme->accent : Ink(0.3f));
      const char* name = blind.on ? letters[i] : names[i];
      list->AddRectFilled(ImVec2(a.x + wide - S(18) - TextSize(name, kTiny).x, a.y + S(3)), ImVec2(a.x + wide - S(3), a.y + S(21)), look.theme->panel, S(6));
      PutText(list, ImVec2(a.x + wide - S(10), a.y + S(12)), name, kTiny, on ? look.theme->chosen : look.theme->quiet, false, kRight);
    }
    if (playing && there) {
      const float x = at.x + wide * std::min(static_cast<float>(playing->place) / (std::max(made->seconds, 0.01f) * Mixer::kRate), 1.0f);
      list->AddLine(ImVec2(x, at.y), ImVec2(x, at.y + both), look.theme->text, S(1.5f));
    }
    if (bandsWide > 0) {  // deep at the left, high at the right
      const ImVec2 a(at.x + wide + S(16), at.y), b(a.x + bandsWide, a.y + both);
      list->AddRectFilled(a, b, Ink(0.035f), S(kRoundInside));
      if (there && !blind.on) {
        const float top = *std::max_element(made->pictures[0].bands.begin(), made->pictures[0].bands.end()) + 6, high = b.y - a.y - S(34);
        for (int i = 0; i < 2; ++i) {
          ImVec2 line[kBands];
          for (int k = 0; k < kBands; ++k)
            line[k] = ImVec2(a.x + S(10) + (bandsWide - S(20)) * static_cast<float>(k) / (kBands - 1), a.y + S(10) + high * std::clamp((top - made->pictures[i].bands[static_cast<size_t>(k)]) / 60, 0.0f, 1.0f));
          list->AddPolyline(line, kBands, i ? look.theme->accent : Ink(0.45f), S(i ? 2.0f : 1.5f));
        }
      }
      const char* marks[] = {"Deep", "Middle", "High"};
      const Align aligns[] = {kLeft, kMiddle, kRight};
      for (int i = 0; i < 3; ++i) PutText(list, ImVec2(a.x + S(10) + (bandsWide - S(20)) * static_cast<float>(i) / 2, b.y - S(11)), marks[i], kTiny, look.theme->quiet, false, aligns[i]);
    }
    Gap(10);
    const float y = ImGui::GetCursorPosY();
    auto next = [y](float gap) {
      ImGui::SameLine(0, S(gap));
      ImGui::SetCursorPosY(y);
    };
    if (IconButton("##play", playing ? icon::kPause : icon::kPlay, playing ? "Stop (Space)" : "Play (Space)")) {
      if (playing) Stop();
      else Start();
    }
    next(4);
    if (IconButton("##again", icon::kLoop, "Again and again", true, again)) again = !again;
    next(12);
    ImGui::BeginChild("##which", ImVec2(S(170), S(34)));
    int heard = (blind.on ? blind.heardB : after) ? 1 : 0;
    if (Choice("##heard", blind.on ? letters : names, 2, &heard)) (blind.on ? blind.heardB : after) = heard == 1;
    ImGui::EndChild();
    Tip("The B key changes it while it plays. Both are equally loud.");
    next(12);
    if (!blind.on) {
      if (Button("Blind test", {.enabled = there && made->chain.Any()})) {
        static std::mt19937 dice(std::random_device{}());
        blind.on = again = true, blind.heardB = false, blind.swapped = dice() & 1;
        Start();
      }
      Tip("Hear both without knowing which is which, then pick the better one");
      if (blind.ours + blind.theirs) {
        next(12);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        PutText(list, ImVec2(p.x, p.y + S(16)), "Picked: new " + std::to_string(blind.ours) + ", original " + std::to_string(blind.theirs), kSmall, look.theme->quiet);
        ImGui::Dummy(ImVec2(S(170), S(32)));
      }
    } else {
      int picked = -1;
      for (int i = 0; i < 2; ++i) {
        if (i) next(4);
        if (Button(i ? "B is better" : "A is better", {.primary = true})) picked = i;
      }
      next(4);
      if (Button("Leave")) blind.on = again = false;
      if (picked >= 0) {
        const bool ours = (picked == 1) != blind.swapped;
        ++(ours ? blind.ours : blind.theirs);
        blind.on = again = false, after = ours;
        (*say)(ours ? "You picked the new one." : "You picked the original.");
      }
    }
    if (there && room > S(700)) {
      char text[32];
      std::snprintf(text, sizeof text, "%.1f s", static_cast<double>(made->seconds));
      PutText(list, ImVec2(at.x + room, at.y + both + S(26)), text, kSmall, look.theme->quiet, false, kRight);
    }
    EndPanel();
  }

  void Side() {
    const Cue* c = Now();
    if (!c) {
      Title("Sound", "Choose a sound at the left. It plays at once.");
      if (cues.empty()) Hint("The game's sounds were not found.");
      return;
    }
    ImGui::PushID(c->key.c_str());
    Title(c->label.c_str(), "The game's own file stays as it is. Every change is kept at once.");
    if (const int count = std::min(6, static_cast<int>(c->takes.size())); count > 1) {
      Heading("Takes");
      const char* names[] = {"1", "2", "3", "4", "5", "6"};
      if (Choice("##takes", names, count, &take)) Start();
      Tip("The game plays one of them at random. Changes go to all of them.");
    }
    SoundChain now = ChainOf(TakeOf(*c).Key());
    Heading("Start from");
    const float room = ImGui::GetContentRegionAvail().x / look.scale;
    for (int i = 0; i < IM_ARRAYSIZE(kRecipes); ++i) {
      if (i % 2) ImGui::SameLine(0, S(8));
      else if (i) Gap(8);
      if (Button(kRecipes[i].name, {.on = now == kRecipes[i].chain, .width = (room - 8) / 2})) Change(now = kRecipes[i].chain, true), after = true, Start();
      Tip(kRecipes[i].tip);
    }
    auto slide = [&](const char* name, float SoundChain::* v, float low, float high, SliderLook how, const char* tip) {
      how.plain = SoundChain().*v;
      const Slid s = Slider(name, &(now.*v), low, high, how);
      if (*tip) Tip(tip);
      if (s.changed) after = true, Change(now, false);
      if (s.done && dragging) EndChange();
    };
    const SliderLook share{.unit = "%", .as = 100}, decibels{.unit = "dB", .digits = 1};
    Heading("Punch");
    slide("Crack", &SoundChain::crack, 0, 1, share, "The first moment harder");
    slide("Weight", &SoundChain::weight, 0, 1, share, "A deep thump under it");
    if (now.weight > 0) slide("How deep", &SoundChain::weightHz, 25, 120, {.unit = "Hz"}, "Lower is bigger");
    Heading("Clarity");
    slide("Air", &SoundChain::air, 0, 1, share, "The highest tones, which the game's files do not have");
    slide("Clean", &SoundChain::clean, 0, 1, share, "Takes out the hiss");
    slide("Warmth", &SoundChain::warmth, 0, 1, share, "Thicker, a little rough");
    Heading("Space");
    slide("Echo", &SoundChain::tail, 0, 1, share, "Open land answering");
    if (now.tail > 0) slide("How long", &SoundChain::tailSeconds, 0.2f, 5, {.unit = "s", .digits = 1}, "How long it rolls on");
    Heading("Tone");
    slide("Low", &SoundChain::low, -12, 12, decibels, "");
    slide("Middle", &SoundChain::middle, -12, 12, decibels, "");
    slide("High", &SoundChain::high, -12, 12, decibels, "");
    slide("Louder", &SoundChain::louder, -12, 12, decibels, "Than the original. At 0 both are equally loud.");
    Gap(6);
    const float third = (room - 16) / 3;
    if (Button("Copy", {.enabled = now.Any(), .width = third})) copied = now, hasCopy = true;
    Tip("These values, for another sound");
    ImGui::SameLine(0, S(8));
    if (Button("Paste", {.enabled = hasCopy, .width = third})) Change(copied, true), after = true, Start();
    ImGui::SameLine(0, S(8));
    if (Button("Reset", {.enabled = !(now == SoundChain()), .width = third})) Change(SoundChain(), true);
    Tip("Back to the original");
    Heading("Your verdict");
    Verdict v;
    if (const auto at = verdicts.find(c->key); at != verdicts.end()) v = at->second;
    const char* stars[] = {"None", "1", "2", "3", "4", "5"};
    bool said = Choice("##stars", stars, 6, &v.stars);
    Gap(8);
    Search("##note", note, sizeof note, "A note", false);
    if (ImGui::IsItemDeactivatedAfterEdit()) v.note = note, said = true;
    if (said) {
      if (v.stars || !v.note.empty()) verdicts[c->key] = v;
      else verdicts.erase(c->key);
      Keep();
    }
    ImGui::PopID();
  }
};

SoundPage::SoundPage(const moho::Vfs* vfs, const std::string& work, const std::vector<maptool::UnitKind>* units, bool aloud) : impl_(new Impl) {
  impl_->vfs = vfs;
  impl_->work = work;
  impl_->units = units;
  impl_->aloud = aloud;
  impl_->say = &say;
}
SoundPage::~SoundPage() = default;

void SoundPage::Open(const std::string& unit) {
  impl_->ReadAll();
  if (unit == impl_->unit && !unit.empty()) return;
  impl_->how = unit.empty() ? 1 : 0;
  impl_->ReadUnit(unit);
}
void SoundPage::Leave() {
  if (impl_->dragging) impl_->EndChange();
  impl_->Stop();
  if (impl_->blind.on) impl_->blind.on = impl_->again = false;
  impl_->device.reset();
}
void SoundPage::List(float most) {
  impl_->Work();
  impl_->List(most);
}
void SoundPage::Player() { impl_->Player(); }
void SoundPage::Side() { impl_->Side(); }
void SoundPage::Keys() {
  if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
    if (impl_->playing) impl_->Stop();
    else impl_->Start();
  }
  if (ImGui::IsKeyPressed(ImGuiKey_B, false)) {
    bool& which = impl_->blind.on ? impl_->blind.heardB : impl_->after;
    which = !which;
  }
}
bool SoundPage::After() const { return impl_->after; }
void SoundPage::SetAfter(bool after) {
  if (impl_->blind.on) impl_->blind.on = impl_->again = false;
  impl_->after = after;
}
bool SoundPage::CanUndo() const { return !impl_->undo.empty(); }
bool SoundPage::CanRedo() const { return !impl_->redo.empty(); }
void SoundPage::Undo() { impl_->Back(impl_->undo, impl_->redo, true); }
void SoundPage::Redo() { impl_->Back(impl_->redo, impl_->undo, false); }

}  // namespace takumi
