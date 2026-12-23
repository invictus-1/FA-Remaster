// (sound_page.h)
#include "sound_page.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <mutex>
#include <random>

#include "icons.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "sound/device.h"
#include "sound/mixer.h"
#include "sound_desk.h"
#include "widgets.h"

namespace takumi {

using namespace moho::ui::sound;

namespace {

constexpr int kColumns = 420, kBands = 40, kRows = 64;
constexpr float kListWidth = 300, kLowest = 30, kHighest = 20000;  // Hz

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

struct Tone {  // a dot on the tone's curve
  float SoundChain::* level;
  float SoundChain::* hz;
  float low, high;  // Hz
  const char* name;
};
const Tone kTones[] = {{&SoundChain::low, &SoundChain::lowHz, 30, 500, "Low"},
                       {&SoundChain::middle, &SoundChain::middleHz, 150, 3000, "Middle"},
                       {&SoundChain::bite, &SoundChain::biteHz, 800, 10000, "Bite"},
                       {&SoundChain::high, &SoundChain::highHz, 2500, 16000, "High"}};
// What the four do at a pitch, nearly: for the picture.
float ToneAt(const SoundChain& c, float hz) {
  const auto shelf = [hz](float level, float at, float way) { return level / (1 + std::pow(hz / at, 2 * way)); };
  const auto bell = [hz](float level, float at) { return level * std::exp(-std::pow(std::log2(hz / at), 2.0f) * 0.9f); };
  return shelf(c.low, c.lowHz, 1) + bell(c.middle, c.middleHz) + bell(c.bite, c.biteHz) + shelf(c.high, c.highHz, -1);
}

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
  void StartAs(bool isAfter, bool isChange) { after = isAfter, blend_ = isAfter ? 1.0f : 0.0f, change = isChange, only_ = isChange ? 1.0f : 0.0f; }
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
      only_ += ((change ? 1.0f : 0.0f) - only_) * 0.004f;
      for (int ear = 0; ear < 2; ++ear) {
        const float a = Of(*before_, at, ear), b = Of(*after_, at, ear);
        const float v = ((a * (1 - blend_) + b * blend_) * (1 - only_) + (b - a) * only_) * by_;
        out[i * 2 + ear] = static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767);
      }
    }
    place = std::clamp<int64_t>(frame + count - begin_, 0, length_);
  }
  std::atomic<bool> after{true}, change{false}, again{false}, over{false};  // change: only what the two do not share
  std::atomic<int64_t> place{0}, seek{-1};

 private:
  static float Of(const Samples& s, int64_t at, int ear) {
    if (at < 0 || at >= s.frames()) return 0;
    return s.data[static_cast<size_t>(at * s.channels + (s.channels > 1 ? ear : 0))] * s.gain;
  }
  std::mutex mutex_;
  std::shared_ptr<const Samples> before_, after_;
  int64_t length_ = 1, begin_ = 0;
  float by_ = 1, blend_ = 1, only_ = 0;
};

struct Picture {
  std::vector<std::pair<float, float>> shape;  // the lowest and the highest, in kColumns pieces
  std::vector<float> bands;
  std::vector<float> tones;  // Spectrum: kColumns by kRows
  float peak = 0;
};
struct Made {
  std::string wave;
  SoundRecipe recipe;
  bool battle = false;
  SoundVariety variety;
  std::shared_ptr<const Samples> one;  // the take as the game has it
  std::shared_ptr<const Samples> before, after;
  Picture pictures[2];  // both over the longer one's time
  float seconds = 0, heard = 0, cut = 0;  // heard: Difference; cut: CutPeaks of the original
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
  p.tones = Spectrum(s, frames, kColumns, kRows);
  return p;
}

// Several guns at it for some seconds: the same shots in both, the new ones with their variety.
void Battle(const std::vector<SoundDesk::Job>& jobs, Made* m) {
  std::vector<std::shared_ptr<const Samples>> takes[2];
  for (const SoundDesk::Job& j : jobs) {
    takes[0].push_back(&j == &jobs[0] ? m->one : j.Before());
    takes[1].push_back(j.After(takes[0].back()));
  }
  std::mt19937 dice(7);
  const auto random = [&dice](float most) { return std::uniform_real_distribution<float>(-most, most)(dice); };
  struct Shot {
    float at, ear, level, pitch;
    size_t take;
  };
  std::vector<Shot> shots;
  for (int i = 0; i < 22; ++i) {
    Shot x{};
    x.at = 3.5f + random(3.5f), x.ear = random(0.8f), x.level = random(1), x.pitch = random(1), x.take = dice() % jobs.size();
    shots.push_back(x);
  }
  for (int which = 0; which < 2; ++which) {
    auto all = std::make_shared<Samples>();
    all->channels = 2;
    all->data.resize(Mixer::kRate * 10 * 2);
    for (const Shot& x : shots) {
      const Samples& s = *takes[which][x.take];
      const double step = which ? std::exp2(static_cast<double>(x.pitch * m->variety.pitch) / 12) : 1.0;
      const float by = s.gain * 0.4f * (which ? std::pow(10.0f, x.level * m->variety.level / 20) : 1.0f);
      const int64_t from = static_cast<int64_t>(x.at * Mixer::kRate), many = s.channels;
      for (int64_t i = 0; from + i < all->frames(); ++i) {
        const double at = static_cast<double>(i) * step;
        const int64_t k = static_cast<int64_t>(at);
        if (k + 1 >= s.frames()) break;
        const float part = static_cast<float>(at - static_cast<double>(k));
        for (int64_t ear = 0; ear < 2; ++ear) {
          const size_t p = static_cast<size_t>(k * many + std::min(ear, many - 1));
          const float v = s.data[p] * (1 - part) + s.data[p + static_cast<size_t>(many)] * part;
          all->data[static_cast<size_t>((from + i) * 2 + ear)] += v * by * (1 + (ear ? x.ear : -x.ear));
        }
      }
    }
    (which ? m->after : m->before) = all;
  }
}

std::shared_ptr<const Made> Make(std::vector<SoundDesk::Job> jobs, bool battle, SoundVariety variety, std::shared_ptr<const Samples> one) {
  auto m = std::make_shared<Made>();
  m->wave = jobs[0].wave, m->recipe = jobs[0].recipe, m->battle = battle, m->variety = variety;
  m->one = one ? one : jobs[0].Before();
  if (battle) Battle(jobs, m.get());
  else m->before = m->one, m->after = jobs[0].After(m->one);
  const int64_t frames = std::max(m->before->frames(), m->after->frames());
  m->seconds = static_cast<float>(frames) / Mixer::kRate;
  m->pictures[0] = PictureOf(*m->before, frames);
  m->pictures[1] = PictureOf(*m->after, frames);
  m->cut = CutPeaks(*m->one);
  if (m->recipe.Any()) m->heard = Difference(*m->before, *m->after);
  return m;
}

}  // namespace

struct SoundPage::Impl {
  const moho::Vfs* vfs = nullptr;
  std::string work;
  const std::vector<maptool::UnitKind>* units = nullptr;
  bool aloud = true;
  std::function<void(const std::string&)>* say = nullptr;
  SoundDesk* desk = nullptr;  // (Open)

  std::string unit, chosen;
  std::vector<std::string> group;  // what a change goes to, the chosen one among them
  std::vector<SoundDesk::Use> uses;
  int how = 0, kind = 0;  // This unit, All sounds; which of all
  char search[64] = "", note[400] = "", name[40] = "", source[200] = "", find[64] = "";
  std::string sourceOf;
  int take = 0;
  SoundRecipe copied;
  bool hasCopy = false, dragging = false;
  int tab = 0, layer = -1, adding = -1;  // Shape, Layers, Keep; the chosen layer; what is added: made, the game's, our own
  int toneHeld = -1, layerHeld = -1;     // by the mouse
  int spot = -1;                         // the chosen one
  bool drawing = false;                  // a new one, from drawnFrom on
  ImVec2 drawnFrom;
  bool layerEnd = false;
  float held = 0;

  Mixer mixer;
  std::unique_ptr<OutputDevice> device;
  std::shared_ptr<PairWave> playing;
  int voice = 0;
  double quietSince = 0;
  bool after = true, change = false, again = false, battle = false, wanted = false;  // change: only what is new is heard; wanted: to be played once it is made
  bool tones = false;                                                                  // the two shapes show their tones
  ImTextureData tonesPicture;                                                          // both, one under the other
  const Made* tonesOf = nullptr;
  std::future<std::shared_ptr<const Made>> making;
  std::shared_ptr<const Made> made;

  struct {
    bool on = false, swapped = false, heardB = false;  // swapped: A is the new one
    int ours = 0, theirs = 0;
  } blind;

  const SoundDesk::Sound* Now() const { return desk ? desk->Find(chosen) : nullptr; }
  const SoundDesk::Take& TakeOf(const SoundDesk::Sound& c) const { return c.takes[static_cast<size_t>(take)]; }
  bool Heard(const SoundDesk::Sound& c) const { return made && made->wave == TakeOf(c).Key() && made->battle == battle; }  // (what is chosen is made)
  SoundBook::Sound WordsOf(const std::string& key) const {
    const auto at = desk->Book().sounds.find(key);
    return at == desk->Book().sounds.end() ? SoundBook::Sound() : at->second;
  }

  // One drag is one step of undo.
  template <class F>
  void Change(const F& edit, bool done) {
    after = true;
    if (desk->Change(group, edit, dragging)) dragging = true;
    if (done) EndChange();
  }
  void EndChange() {
    if (dragging) desk->Keep();
    dragging = false;
  }
  void Back(bool isUndo) {
    if (dragging || !desk) return;
    const std::vector<std::string> sounds = isUndo ? desk->Undo() : desk->Redo();
    if (!sounds.empty() && std::find(sounds.begin(), sounds.end(), chosen) == sounds.end()) Choose(sounds[0], false);
  }

  // --- playing ---

  bool HearsAfter() const { return blind.on ? blind.heardB != blind.swapped : after; }
  // Once a frame: what is chosen is made, on a thread; what was made is taken.
  void Work() {
    if (dragging && !ImGui::IsMouseDown(0)) EndChange();
    const SoundDesk::Sound* c = Now();
    if (making.valid() && making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      tonesOf = nullptr;
      made = making.get();
      if (c && Heard(*c)) {
        if (playing) Give();
        else if (wanted) Start();
      }
    }
    if (c && !making.valid()) {
      const SoundDesk::Take& t = TakeOf(*c);
      const SoundVariety variety = battle ? WordsOf(c->key).variety : SoundVariety();
      if (!Heard(*c) || !(made->recipe == desk->RecipeOf(t)) || !(made->variety == variety)) {
        std::vector<SoundDesk::Job> jobs{desk->JobOf(t)};
        if (battle)
          for (const SoundDesk::Take& other : c->takes)
            if (other.Key() != t.Key()) jobs.push_back(desk->JobOf(other));
        making = std::async(std::launch::async, Make, std::move(jobs), battle, variety, made && made->wave == t.Key() ? made->one : nullptr);
      }
    }
    if (playing) {
      playing->after = HearsAfter();
      playing->change = change && !blind.on;
      playing->again = again;
      if (playing->over) Stop();
      quietSince = ImGui::GetTime();
    } else if (device && ImGui::GetTime() > quietSince + 20) {
      device.reset();
    }
  }
  void Give() {
    const float most = std::max({made->pictures[0].peak, made->pictures[1].peak, 0.01f});
    playing->Set(made->before, made->after, TakeOf(*Now()).loops && !battle ? 0 : Mixer::kRate * 2 / 5, std::min(1.0f, 0.97f / most));
  }
  void Start() {
    Stop();
    const SoundDesk::Sound* c = Now();
    wanted = c && !Heard(*c);  // (Work)
    if (!c || wanted) return;
    if (!device && aloud) device = OpenOutputDevice(&mixer);
    if (!device) device = OpenSilentDevice(&mixer);
    playing = std::make_shared<PairWave>();
    playing->StartAs(HearsAfter(), change && !blind.on);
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
    EndChange();
    group = {cue};
    if (chosen != cue) {
      Stop();
      chosen = cue;
      take = 0, layer = adding = spot = -1, name[0] = 0;
      if (blind.on) blind.on = again = false;
      std::snprintf(note, sizeof note, "%s", WordsOf(cue).note.c_str());
    }
    if (play) Start();
  }
  void ChooseAlso(const std::string& cue) {  // or away with it
    if (chosen.empty()) return Choose(cue);
    std::vector<std::string> all = group;
    const auto at = std::find(all.begin(), all.end(), cue);
    if (at == all.end()) all.push_back(cue);
    else if (all.size() > 1) all.erase(at);
    if (std::find(all.begin(), all.end(), chosen) == all.end()) Choose(all[0], false);
    group = all;
  }

  // --- the list ---

  void SoundRow(const SoundDesk::Sound& c, const std::string& label) {
    const int stars = WordsOf(c.key).stars;
    std::string right = stars ? std::to_string(stars) + " of 5" : "";
    if (desk->Changed(c)) right += right.empty() ? "New" : ", new";
    if (Row(c.key.c_str(), label, right, std::find(group.begin(), group.end(), c.key) != group.end())) {
      if (ImGui::GetIO().KeyCtrl) ChooseAlso(c.key);
      else Choose(c.key);
    }
    Tip(c.name + (c.takes.size() > 1 ? ", " + std::to_string(c.takes.size()) + " takes" : "") + ". Ctrl and a click takes several at once.");
  }
  bool OfKind(const SoundDesk::Sound& c) const {
    const auto in = [&c](const char* part) { return c.bank.find(part) != std::string::npos; };
    if (kind == 1) return in("weapon");
    if (kind == 2) return in("destroy") || in("explosion") || in("impact");
    if (kind == 3) return in("interface") || in("select");
    return kind == 0 || desk->Changed(c) || desk->Book().sounds.count(c.key) != 0;
  }
  void List(float most) {
    BeginPanel("##sounds", ImVec2(S(kEdge), S(kRailTop)), kListWidth, how == 0 ? 0 : most / look.scale, 14, ImVec2(0, 0), most);
    const char* ways[] = {"This unit", "All sounds"};
    Choice("##ways", ways, 2, &how);
    Gap(10);
    if (how == 0) {
      if (uses.empty()) Hint(unit.empty() ? "Choose a unit at the top left to hear its sounds." : "This unit has no sounds of its own.");
      std::string part;
      for (const SoundDesk::Use& u : uses) {
        if (u.group != part) Heading((part = u.group).c_str());
        SoundRow(*desk->Find(u.sound), u.label);
      }
      EndPanel();
      return;
    }
    Search("##search", search, sizeof search, "Unit, weapon or name");
    Gap(8);
    const char* kinds[] = {"All", "Guns", "Booms", "Menu", "New"};
    Choice("##kinds", kinds, 5, &kind);
    Gap(8);
    std::vector<const SoundDesk::Sound*> shown;
    const std::string words = Lower(search);
    for (const auto& [key, c] : desk->Sounds())
      if (OfKind(c) && SoundDesk::Fits(c, words)) shown.push_back(&c);
    const bool takeAll = shown.size() > 1 && shown.size() <= 60;  // (more than that are not meant)
    ImGui::BeginChild("##allsounds", ImVec2(0, takeAll ? -S(42) : 0));
    for (size_t i = 0; i < std::min<size_t>(shown.size(), 200); ++i) SoundRow(*shown[i], shown[i]->label);
    if (shown.empty()) Hint(kind == 4 ? "Nothing changed or rated yet." : "No sound by that name.");
    if (shown.size() > 200) Hint(("And " + std::to_string(shown.size() - 200) + " more: search for them.").c_str());
    ImGui::EndChild();
    if (takeAll) {
      Gap(8);
      if (Button(("Take all " + std::to_string(shown.size())).c_str(), {.width = -1})) {
        Choose(shown[0]->key, false);
        for (size_t i = 1; i < shown.size(); ++i) group.push_back(shown[i]->key);
      }
      Tip("What you change is then set on all of them");
    }
    EndPanel();
  }

  // --- the player ---

  static void DrawShape(ImDrawList* list, ImVec2 at, ImVec2 is, const Picture& p, float most, ImU32 colour) {
    const float y = at.y + is.y / 2, each = is.x / kColumns;
    for (int i = 0; i < kColumns; ++i) {
      const auto& [low, high] = p.shape[static_cast<size_t>(i)];
      const float x = at.x + each * static_cast<float>(i);
      list->AddRectFilled(ImVec2(x, y - std::max(high / most * is.y / 2, S(0.5f))), ImVec2(x + each, y - std::min(low / most * is.y / 2, -S(0.5f))), colour);
    }
  }
  // Their tones over time, deep at the bottom: the brighter, the stronger. White, so that the theme's colour can be laid on it.
  void PaintTones() {
    if (tonesOf == made.get()) return;
    tonesOf = made.get();
    if (!tonesPicture.Pixels) {
      tonesPicture.Create(ImTextureFormat_RGBA32, kColumns, kRows * 2);
      ImGui::RegisterUserTexture(&tonesPicture);
    } else if (tonesPicture.Status == ImTextureStatus_OK) {
      const ImTextureRect all{0, 0, kColumns, kRows * 2};
      tonesPicture.Updates.resize(0);
      tonesPicture.Updates.push_back(all);
      tonesPicture.UpdateRect = all;
      tonesPicture.SetStatus(ImTextureStatus_WantUpdates);
    }
    const float most = std::max(*std::max_element(made->pictures[0].tones.begin(), made->pictures[0].tones.end()), -80.0f) + 3;
    for (int i = 0; i < 2; ++i)
      for (int x = 0; x < kColumns; ++x)
        for (int y = 0; y < kRows; ++y) {
          const float strong = std::clamp(1 + (made->pictures[i].tones[static_cast<size_t>(x * kRows + kRows - 1 - y)] - most) / 66, 0.0f, 1.0f);
          *reinterpret_cast<ImU32*>(tonesPicture.GetPixelsAt(x, y + i * kRows)) = IM_COL32(255, 255, 255, static_cast<int>(strong * strong * 255));
        }
  }
  // The places in the tones picture that are louder or quieter: a drag draws one, a click chooses it. True: the mouse is theirs.
  bool DrawSpots(const SoundDesk::Sound& c, ImVec2 at, float wide, float tall, bool pressed, bool active) {
    const SoundRecipe now = desk->RecipeOf(TakeOf(c));
    if (spot >= static_cast<int>(now.spots.size())) spot = -1;
    ImDrawList* list = ImGui::GetWindowDrawList();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float below = at.y + tall + S(8), seconds = std::max(made->seconds, 0.02f), all = std::log(20000.0f / 60);  // (both pictures show them)
    const auto y = [&](float hz) { return S(3) + (tall - S(6)) * (1 - std::clamp(std::log(std::max(hz, 1.0f) / 60) / all, 0.0f, 1.0f)); };
    const auto x = [&](float t) { return at.x + wide * std::clamp(t / seconds, 0.0f, 1.0f); };
    const float top = mouse.y >= below - S(4) ? below : at.y, my = mouse.y - top;
    int under = -1;
    for (int i = 0; i < static_cast<int>(now.spots.size()); ++i) {
      const SoundSpot& s = now.spots[static_cast<size_t>(i)];
      if (mouse.x >= x(s.from) && mouse.x <= x(s.to) && my >= y(s.high) && my <= y(s.low)) under = i;
      const ImVec2 a(x(s.from), below + y(s.high)), b(x(s.to), below + y(s.low));
      list->AddRectFilled(a, b, Faded(look.theme->accent, i == spot ? 0.22f : 0.1f), S(3));
      list->AddRect(a, b, i == spot ? look.theme->text : Ink(0.5f), S(3), S(1.5f));
    }
    if (pressed) drawnFrom = mouse, drawing = false;
    if (active && (std::fabs(mouse.x - drawnFrom.x) > S(6) && std::fabs(mouse.y - drawnFrom.y) > S(4))) drawing = true;
    const float from = drawnFrom.y >= below - S(4) ? below : at.y;
    const float y0 = std::clamp(drawnFrom.y - from, S(3), tall - S(3)), y1 = std::clamp(mouse.y - from, S(3), tall - S(3));
    const float x0 = std::clamp(std::min(drawnFrom.x, mouse.x), at.x, at.x + wide), x1 = std::clamp(std::max(drawnFrom.x, mouse.x), at.x, at.x + wide);
    if (drawing && active) list->AddRect(ImVec2(x0, from + std::min(y0, y1)), ImVec2(x1, from + std::max(y0, y1)), look.theme->text, S(3), S(1.5f));
    if (ImGui::IsItemDeactivated()) {
      if (drawing && now.spots.size() < 32) {
        const auto hz = [&](float v) { return 60 * std::exp(all * (1 - (v - S(3)) / (tall - S(6)))); };
        SoundSpot s{(x0 - at.x) / wide * seconds, (x1 - at.x) / wide * seconds, hz(std::max(y0, y1)), hz(std::min(y0, y1)), -9};
        if (s.low < 70) s.low = 0;
        if (s.high > 19000) s.high = 24000;
        spot = static_cast<int>(now.spots.size()), tab = 0;
        Change([&s](SoundRecipe& r) { r.spots.push_back(s); }, true);
        if (!playing) Start();
      } else if (!drawing) {
        spot = under;
        if (under >= 0) tab = 0;
      }
      drawing = false;
    }
    return drawing || under >= 0;
  }
  void RemoveSpot() {
    if (spot >= 0) Change([i = static_cast<size_t>(spot)](SoundRecipe& r) { if (i < r.spots.size()) r.spots.erase(r.spots.begin() + static_cast<std::ptrdiff_t>(i)); }, true);
    spot = -1;
  }
  float LayerSeconds(const SoundLayer& l) {
    for (const MadeSound& m : MadeSounds())
      if (l.from == "made:" + std::string(m.id)) return l.length > 0 ? l.length : m.seconds;
    float all = 0;
    if (const auto there = desk->LayerOf(l.from)) all = std::max(0.0f, static_cast<float>(there->frames()) / Mixer::kRate - l.skip) / std::exp2(l.pitch / 12);
    return l.length > 0 ? std::min(l.length, all) : all;
  }
  // The layers under the two shapes: each a bar that is moved, and made longer or shorter at its end.
  void Lanes(const SoundDesk::Sound& c, float wide, float each) {
    const SoundRecipe now = desk->RecipeOf(TakeOf(c));
    const ImVec2 at = ImGui::GetCursorScreenPos(), mouse = ImGui::GetIO().MousePos;
    ImDrawList* list = ImGui::GetWindowDrawList();
    const int count = static_cast<int>(now.layers.size());
    ImGui::InvisibleButton("##lanes", ImVec2(wide, each * static_cast<float>(count)));
    Known("##lanes");
    const bool pressed = ImGui::IsItemActivated(), over = ImGui::IsItemHovered();
    if (!ImGui::IsItemActive()) layerHeld = -1;
    const float seconds = std::max(made->seconds, 0.05f);
    for (int i = 0; i < count; ++i) {
      const SoundLayer& l = now.layers[static_cast<size_t>(i)];
      const ImVec2 a(at.x + wide * std::min(l.at / seconds, 0.98f), at.y + each * static_cast<float>(i) + S(2));
      const ImVec2 b(std::min(at.x + wide, std::max(a.x + S(14), at.x + wide * (l.at + LayerSeconds(l)) / seconds)), a.y + each - S(4));
      const bool here = over && mouse.x >= a.x - S(4) && mouse.x <= b.x + S(4) && mouse.y >= a.y && mouse.y < b.y, end = here && mouse.x > b.x - S(7);
      if (end || (layerHeld == i && layerEnd)) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if (pressed && here) layerHeld = layer = i, layerEnd = end, held = mouse.x - (end ? b.x : a.x), tab = 1, adding = -1;
      list->AddRectFilled(a, b, i == layer ? look.theme->soft : Ink(here ? 0.16f : 0.1f), S(6));
      if (i == layer) list->AddRect(a, b, look.theme->accent, S(6));
      PutText(list, ImVec2(a.x + S(8), (a.y + b.y) / 2), desk->LayerName(l.from), kTiny, l.on ? look.theme->text : look.theme->quiet, false, kLeft, std::max(S(10), at.x + wide - a.x - S(12)));
    }
    if (layerHeld < 0 || layerHeld >= count || ImGui::GetIO().MouseDelta.x == 0) return;
    const float place = std::clamp((mouse.x - held - at.x) / wide, 0.0f, 1.0f) * seconds;
    Change([place, i = static_cast<size_t>(layerHeld), end = layerEnd](SoundRecipe& r) {
      if (i >= r.layers.size()) return;
      if (end) r.layers[i].length = std::clamp(place - r.layers[i].at, 0.02f, 30.0f);
      else r.layers[i].at = place;
    }, false);
  }

  // Deep at the left, high at the right: what both hold, and the tone's four dots.
  void Tones(const SoundDesk::Sound& c, ImVec2 a, ImVec2 b) {
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(a, b, Ink(0.035f), S(kRoundInside));
    const float left = a.x + S(12), wide = b.x - a.x - S(24), top = a.y + S(20), high = b.y - a.y - S(44), middle = top + high / 2;
    const char* marks[] = {"Deep", "Middle", "High"};
    const Align aligns[] = {kLeft, kMiddle, kRight};
    for (int i = 0; i < 3; ++i) PutText(list, ImVec2(left + wide * static_cast<float>(i) / 2, b.y - S(11)), marks[i], kTiny, look.theme->quiet, false, aligns[i]);
    if (blind.on || !Heard(c)) return;
    const float loudest = *std::max_element(made->pictures[0].bands.begin(), made->pictures[0].bands.end()) + 6;
    ImVec2 line[kBands];
    for (int i = 0; i < 2; ++i) {
      for (int k = 0; k < kBands; ++k)
        line[k] = ImVec2(left + wide * static_cast<float>(k) / (kBands - 1), top + high * std::clamp((loudest - made->pictures[i].bands[static_cast<size_t>(k)]) / 60, 0.0f, 1.0f));
      list->AddPolyline(line, kBands, i ? look.theme->accent : Ink(0.45f), S(i ? 2.0f : 1.5f));
    }
    const SoundChain now = desk->RecipeOf(TakeOf(c)).chain;
    const float all = std::log(kHighest / kLowest);
    const auto x = [&](float hz) { return left + wide * std::log(hz / kLowest) / all; };
    const auto y = [&](float level) { return middle - level / 18 * high / 2; };
    const auto dot = [&](int i) { return ImVec2(x(now.*kTones[i].hz), y(now.*kTones[i].level)); };
    list->AddLine(ImVec2(left, middle), ImVec2(left + wide, middle), Ink(0.12f), S(1));
    for (int k = 0; k < kBands; ++k) {
      const float hz = kLowest * std::exp(all * static_cast<float>(k) / (kBands - 1));
      line[k] = ImVec2(x(hz), std::clamp(y(ToneAt(now, hz)), top, top + high));
    }
    list->AddPolyline(line, kBands, Faded(look.theme->text, 0.55f), S(1.2f));
    const ImVec2 mouse = ImGui::GetIO().MousePos, back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(a);
    ImGui::InvisibleButton("##tones", ImVec2(b.x - a.x, b.y - a.y));
    Known("##tones");
    if (!ImGui::IsItemActive()) toneHeld = -1;
    int nearest = -1;
    float closest = S(14) * S(14);
    for (int i = 0; i < 4 && ImGui::IsItemHovered(); ++i) {
      const ImVec2 p = dot(i);
      const float off = (mouse.x - p.x) * (mouse.x - p.x) + (mouse.y - p.y) * (mouse.y - p.y);
      if (off < closest) closest = off, nearest = i;
    }
    if (ImGui::IsItemActivated()) toneHeld = nearest;
    const bool twice = nearest >= 0 && ImGui::IsMouseDoubleClicked(0);
    for (int i = 0; i < 4; ++i) {
      const bool on = i == toneHeld || (toneHeld < 0 && i == nearest);
      list->AddCircleFilled(dot(i), S(on ? 7 : 5.5f), look.theme->panel);
      list->AddCircle(dot(i), S(on ? 7 : 5.5f), now.*kTones[i].level != 0 || on ? look.theme->accent : look.theme->quiet, 0, S(2));
      if (!on) continue;
      char text[64];
      std::snprintf(text, sizeof text, "%s  %.0f Hz  %+.1f dB", kTones[i].name, static_cast<double>(now.*kTones[i].hz), static_cast<double>(now.*kTones[i].level));
      PutText(list, ImVec2((a.x + b.x) / 2, a.y + S(11)), text, kTiny, look.theme->text, false, kMiddle);
    }
    const int t = twice ? nearest : toneHeld;
    if (t >= 0 && (twice || ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0)) {
      const SoundChain plain;
      const float hz = twice ? plain.*kTones[t].hz : std::clamp(kLowest * std::exp(all * (mouse.x - left) / wide), kTones[t].low, kTones[t].high);
      float level = twice ? 0 : std::clamp((middle - mouse.y) / (high / 2) * 18, -18.0f, 18.0f);
      if (std::fabs(level) < 0.4f) level = 0;
      Change([=](SoundRecipe& r) { r.chain.*kTones[t].hz = hz, r.chain.*kTones[t].level = level; }, twice);
      if (twice) toneHeld = -1;
    }
    ImGui::SetCursorScreenPos(back);
  }

  void Player() {
    const SoundDesk::Sound* c = Now();
    if (!c) return;
    const bool there = Heard(*c);
    const ImVec2 window = ImGui::GetIO().DisplaySize;
    BeginPanel("##player", ImVec2(S(kEdge + kListWidth + 12), window.y - S(kEdge)), std::max(420.0f, window.x / look.scale - 2 * kEdge - kListWidth - kSideWidth - 24), 0, 14, ImVec2(0, 1));
    const float room = ImGui::GetContentRegionAvail().x, bandsWide = room > S(760) ? S(290) : 0, wide = room - (bandsWide > 0 ? bandsWide + S(16) : 0), tall = S(64), both = tall * 2 + S(8);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* list = ImGui::GetWindowDrawList();
    if (bandsWide > 0) Tones(*c, ImVec2(at.x + wide + S(16), at.y), ImVec2(at.x + wide + S(16) + bandsWide, at.y + both));
    ImGui::SetCursorScreenPos(at);
    ImGui::InvisibleButton("##place", ImVec2(wide, both));
    Known("##place");
    const bool spots = there && tones && !blind.on && !battle, pressed = ImGui::IsItemActivated(), active = ImGui::IsItemActive(), left = ImGui::IsItemDeactivated();
    if (there && (spots ? left && !drawing : active && (pressed || ImGui::GetIO().MouseDelta.x != 0))) {  // (with spots a drag draws one)
      if (!playing) Start();
      playing->seek = static_cast<int64_t>(std::clamp((ImGui::GetIO().MousePos.x - at.x) / wide, 0.0f, 0.999f) * made->seconds * Mixer::kRate);
    }
    const char* names[] = {"Before", "After", "Change"};
    const char* letters[] = {"A", "B"};
    if (there && tones && !blind.on) PaintTones();
    for (int i = 0; i < 2; ++i) {
      const ImVec2 a(at.x, at.y + static_cast<float>(i) * (tall + S(8)));
      const bool on = (blind.on ? blind.heardB : after) == (i == 1) && (blind.on || !change);
      list->AddRectFilled(a, ImVec2(a.x + wide, a.y + tall), Ink(on ? 0.07f : 0.035f), S(kRoundInside));
      if (blind.on) PutText(list, ImVec2(a.x + wide / 2, a.y + tall / 2), "Hidden until you pick", kSmall, look.theme->quiet, false, kMiddle);
      else if (there && tones) list->AddImage(tonesPicture.GetTexRef(), ImVec2(a.x, a.y + S(3)), ImVec2(a.x + wide, a.y + tall - S(3)), ImVec2(0, static_cast<float>(i) / 2), ImVec2(1, static_cast<float>(i + 1) / 2), on ? look.theme->accent : Ink(0.6f));
      else if (there) DrawShape(list, ImVec2(a.x, a.y + S(3)), ImVec2(wide, tall - S(6)), made->pictures[i], std::max({made->pictures[0].peak, made->pictures[1].peak, 0.01f}), on ? look.theme->accent : Ink(0.3f));
      const char* word = blind.on ? letters[i] : names[i];
      list->AddRectFilled(ImVec2(a.x + wide - S(18) - TextSize(word, kTiny).x, a.y + S(3)), ImVec2(a.x + wide - S(3), a.y + S(21)), look.theme->panel, S(6));
      PutText(list, ImVec2(a.x + wide - S(10), a.y + S(12)), word, kTiny, on ? look.theme->chosen : look.theme->quiet, false, kRight);
    }
    if (spots) DrawSpots(*c, at, wide, tall, pressed, active);
    float under = at.y + both;
    if (there && !blind.on && !battle && !desk->RecipeOf(TakeOf(*c)).layers.empty()) {
      Gap(6);
      Lanes(*c, wide, S(24));
      under = ImGui::GetItemRectMax().y;
    }
    if (playing && there) {
      const float x = at.x + wide * std::min(static_cast<float>(playing->place) / (std::max(made->seconds, 0.01f) * Mixer::kRate), 1.0f);
      list->AddLine(ImVec2(x, at.y), ImVec2(x, under), look.theme->text, S(1.5f));
    }
    Gap(10);
    const float y = ImGui::GetCursorPosY(), line = ImGui::GetCursorScreenPos().y;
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
    next(4);
    if (IconButton("##battle", icon::kWeapons, "As in a battle: many of them at once", !blind.on, battle)) battle = !battle, Start();
    next(4);
    if (IconButton("##showtones", icon::kTones, "Its tones over time: high at the top, strong is bright. Drag a box on it to make that place quieter or louder.", !blind.on, tones)) tones = !tones;
    next(12);
    ImGui::BeginChild("##which", ImVec2(S(blind.on ? 170.0f : 240.0f), S(34)));
    int heard = blind.on ? blind.heardB : change ? 2 : after;
    if (Choice("##heard", blind.on ? letters : names, blind.on ? 2 : 3, &heard)) {
      if (blind.on) blind.heardB = heard == 1;
      else change = heard == 2, after = heard > 0;
    }
    ImGui::EndChild();
    Tip("The B key changes it while it plays. Both are equally loud. Change: only what is new or gone.");
    next(12);
    if (!blind.on) {
      if (Button("Blind test", {.enabled = there && made->recipe.Any()})) {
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
      char text[64];
      const char* words = made->heard < 3 ? "hardly heard" : made->heard < 5 ? "gentle" : made->heard < 15 ? "clear" : "strong";
      if (made->recipe.Any() && !battle && !blind.on) std::snprintf(text, sizeof text, "Change %.0f, %s    %.1f s", static_cast<double>(made->heard), words, static_cast<double>(made->seconds));
      else std::snprintf(text, sizeof text, "%.1f s", static_cast<double>(made->seconds));
      PutText(list, ImVec2(at.x + room, line + S(16)), text, kSmall, look.theme->quiet, false, kRight);
    }
    EndPanel();
  }

  // --- the side ---

  void Side() {
    const SoundDesk::Sound* c = Now();
    if (!c) {
      Title("Sound", "Choose a sound at the left. It plays at once.");
      if (!desk || desk->Sounds().empty()) Hint("The game's sounds were not found.");
      return;
    }
    ImGui::PushID(c->key.c_str());
    if (group.size() > 1) Title((std::to_string(group.size()) + " sounds").c_str(), ("You hear: " + c->label + ". What you move is set on all of them.").c_str());
    else Title(c->label.c_str(), "Every change is kept at once.");
    Gap(12);
    const char* tabs[] = {"Shape", "Layers", "Keep"};
    Choice("##tabs", tabs, 3, &tab);
    if (tab == 0) Shape(*c);
    else if (tab == 1) Layers(*c);
    else Kept(*c);
    ImGui::PopID();
  }

  void Put(const SoundRecipe& r) {
    Change([&r](SoundRecipe& x) { x = r; }, true);
    Start();
  }

  void Shape(const SoundDesk::Sound& c) {
    if (const int count = std::min(6, static_cast<int>(c.takes.size())); count > 1) {
      Heading("Takes");
      const char* names[] = {"1", "2", "3", "4", "5", "6"};
      if (Choice("##takes", names, count, &take)) Start();
      Tip("The game plays one of them at random. Changes go to all of them.");
    }
    SoundRecipe now = desk->RecipeOf(TakeOf(c));
    Heading("Start from");
    const float room = ImGui::GetContentRegionAvail().x / look.scale;
    int n = 0;
    const auto place = [&n] {
      if (n % 2) ImGui::SameLine(0, S(8));
      else if (n) Gap(8);
      ++n;
    };
    for (const SoundStart& s : SoundStarts()) {
      place();
      if (Button(s.name, {.on = now.chain == s.chain, .width = (room - 8) / 2})) {
        Change([&s](SoundRecipe& r) { r.chain = s.chain; }, true);
        Start();
      }
      Tip(s.tip);
    }
    for (const auto& [own, r] : desk->Book().recipes) {
      place();
      if (Button(own.c_str(), {.on = now == r, .width = (room - 8) / 2})) Put(SoundRecipe(r));
      Tip("Your own, with its layers");
    }
    if (spot >= 0 && spot < static_cast<int>(now.spots.size())) {
      Heading("The box you chose");
      SoundSpot& s = now.spots[static_cast<size_t>(spot)];
      const Slid slid = Slider("Its loudness", &s.level, -36, 12, {.unit = "dB", .digits = 1});
      if (slid.changed) Change([i = static_cast<size_t>(spot), level = s.level](SoundRecipe& r) { if (i < r.spots.size()) r.spots[i].level = level; }, false);
      if (slid.done) EndChange();
      Gap(4);
      if (Button("Remove it", {.width = room})) RemoveSpot();
      Tip("The Delete key does it too");
    }
    auto slide = [&](const char* label, float SoundChain::* v, float low, float high, SliderLook how, const char* tip) {
      how.plain = SoundChain().*v;
      const Slid s = Slider(label, &(now.chain.*v), low, high, how);
      if (*tip) Tip(tip);
      if (s.changed) Change([v, value = now.chain.*v](SoundRecipe& r) { r.chain.*v = value; }, false);
      if (s.done) EndChange();
    };
    const SliderLook share{.unit = "%", .as = 100}, decibels{.unit = "dB", .digits = 1}, seconds{.unit = "s", .digits = 2, .bySquare = true};
    const float lasts = made && made->one ? std::clamp(static_cast<float>(made->one->frames()) / Mixer::kRate, 0.1f, 20.0f) : 2;
    if (now.chain.Any()) {
      Gap(14);
      slide("Strength", &SoundChain::strength, 0, 2, share, "Less or more of everything below, at once");
    }
    if (now.chain.peaks > 0 || (made && made->wave == TakeOf(c).Key() && made->cut > 0)) {
      Heading("Repair");
      slide("Restore peaks", &SoundChain::peaks, 0, 1, share, "The tops of this recording were cut off when it was made. This brings them back: more punch.");
    }
    Heading("Punch");
    slide("Snap", &SoundChain::snap, -1, 1, share, "Every start stands out, made of the recording itself. Below 0 is softer.");
    slide("Crack", &SoundChain::crack, 0, 1, share, "The first moment harder");
    if (now.chain.crack > 0) slide("How full", &SoundChain::crackLength, 0.2f, 4, share, "Less is sharper, more is fuller");
    slide("Weight", &SoundChain::weight, 0, 1, share, "A deep thump under it");
    if (now.chain.weight > 0) slide("How deep", &SoundChain::weightHz, 25, 120, {.unit = "Hz"}, "Lower is bigger");
    Heading("Clarity");
    slide("Detail", &SoundChain::detail, 0, 1, share, "Brings up the fine, quiet parts");
    slide("Sparkle", &SoundChain::spark, 0, 1, share, "Overtones made of the recording itself, for a dull one");
    slide("Smooth", &SoundChain::smooth, 0, 1, share, "Takes down single tones that whistle or sting");
    slide("Air", &SoundChain::air, 0, 1, share, "The highest tones, which the game's files do not have");
    slide("Tight", &SoundChain::tight, 0, 1, share, "Dies away sooner: shorter, drier, clearer");
    slide("Clean", &SoundChain::clean, 0, 1, share, "Takes out the hiss");
    slide("Warmth", &SoundChain::warmth, 0, 1, share, "Thicker, a little rough");
    Heading("Its parts");
    slide("Hits", &SoundChain::hit, -24, 12, decibels, "What strikes: the bang, the clank, the click");
    slide("Ringing", &SoundChain::tone, -24, 12, decibels, "What rings, hums or sings");
    slide("Grain", &SoundChain::grain, -24, 12, decibels, "The rest: rush, rubble, hiss");
    Heading("Space");
    slide("Echo", &SoundChain::tail, 0, 1, share, "Open land answering");
    if (now.chain.tail > 0) {
      slide("How long", &SoundChain::tailSeconds, 0.2f, 6, {.unit = "s", .digits = 1}, "How long it rolls on");
      slide("How bright", &SoundChain::tailTone, 0, 1, share, "Dull is far and soft, bright is near and hard");
    }
    Heading("Tone");
    for (const Tone& t : kTones) slide(t.name, t.level, -18, 18, decibels, "Or drag its dot on the curve below, which also moves it deeper or higher");
    Heading("The recording");
    slide("Pitch", &SoundChain::pitch, -12, 12, {.digits = 1}, "In half tones. Lower is bigger and longer.");
    if (!TakeOf(c).loops) {
      slide("Cut the start", &SoundChain::cutStart, 0, lasts * 0.9f, seconds, "");
      slide("Cut the end", &SoundChain::cutEnd, 0, lasts * 0.9f, seconds, "");
      slide("Fade out", &SoundChain::fadeOut, 0, lasts, seconds, "");
    }
    slide("Louder", &SoundChain::louder, -12, 12, decibels, "Than the original. At 0 both are equally loud.");
    Gap(6);
    const float third = (room - 16) / 3;
    if (Button("Copy", {.enabled = now.Any(), .width = third})) copied = now, hasCopy = true;
    Tip("All of this with its layers, for another sound");
    ImGui::SameLine(0, S(8));
    if (Button("Paste", {.enabled = hasCopy, .width = third})) Put(copied);
    ImGui::SameLine(0, S(8));
    if (Button("Reset", {.enabled = !(now == SoundRecipe()), .width = third})) Change([](SoundRecipe& r) { r = SoundRecipe(); }, true);
    Tip("Back to the original");
  }

  void AddLayer(const std::string& what) {
    SoundLayer l;
    l.from = what;
    Change([&l](SoundRecipe& r) { r.layers.push_back(l); }, true);
    layer = static_cast<int>(desk->RecipeOf(TakeOf(*Now())).layers.size()) - 1;
    adding = -1;
    Start();
  }
  // False: the list is another one now.
  bool LayerRow(const SoundLayer& l, int i, float room) {
    const float y = ImGui::GetCursorPosY();
    const size_t at = static_cast<size_t>(i);
    char level[16];
    std::snprintf(level, sizeof level, "%+.0f dB", static_cast<double>(l.level));
    ImGui::BeginChild("##row", ImVec2(S(room - 76), S(34)));
    if (Row("##layer", desk->LayerName(l.from), level, i == layer && adding < 0)) layer = i, adding = -1;
    ImGui::EndChild();
    ImGui::SameLine(0, S(6));
    ImGui::SetCursorPosY(y);
    if (IconButton("##on", l.on ? icon::kLook : icon::kHidden, l.on ? "Leave it out" : "Let it play", true, false, 34)) {
      Change([at](SoundRecipe& r) {
        if (at < r.layers.size()) r.layers[at].on = !r.layers[at].on;
      }, true);
      return false;
    }
    ImGui::SameLine(0, S(2));
    ImGui::SetCursorPosY(y);
    if (IconButton("##gone", icon::kClose, "Take it away", true, false, 34)) {
      Change([at](SoundRecipe& r) {
        if (at < r.layers.size()) r.layers.erase(r.layers.begin() + static_cast<std::ptrdiff_t>(at));
      }, true);
      layer = -1;
      return false;
    }
    return true;
  }
  void LayerValuesOf(SoundLayer l) {
    auto slide = [&](const char* label, float SoundLayer::* v, float low, float high, SliderLook how, const char* tip) {
      how.plain = SoundLayer().*v;
      const Slid s = Slider(label, &(l.*v), low, high, how);
      if (*tip) Tip(tip);
      if (s.changed)
        Change([v, value = l.*v, at = static_cast<size_t>(layer)](SoundRecipe& r) {
          if (at < r.layers.size()) r.layers[at].*v = value;
        }, false);
      if (s.done) EndChange();
    };
    const SliderLook seconds{.unit = "s", .digits = 2, .bySquare = true};
    Heading(desk->LayerName(l.from).c_str());
    slide("Level", &SoundLayer::level, -36, 12, {.unit = "dB", .digits = 1}, "Against the original: at 0 it is as loud");
    slide("Starts after", &SoundLayer::at, 0, 5, seconds, "Or drag its bar under the two shapes");
    slide("Pitch", &SoundLayer::pitch, -24, 24, {.digits = 1}, "In half tones. Lower is bigger.");
    slide("Length", &SoundLayer::length, 0, 10, seconds, "0 is all of it");
    slide("Fade in", &SoundLayer::fadeIn, 0, 3, seconds, "");
    slide("Fade out", &SoundLayer::fadeOut, 0, 5, seconds, "");
    if (l.from.compare(0, 5, "made:") != 0) slide("Skip", &SoundLayer::skip, 0, 5, seconds, "Leaves out its start");
    slide("Nothing below", &SoundLayer::lowCut, 20, 8000, {.unit = "Hz", .bySquare = true}, "Keeps its deep part out of the way");
    slide("Nothing above", &SoundLayer::highCut, 100, 20000, {.unit = "Hz", .bySquare = true}, "Makes it duller");
    if (l.from.compare(0, 4, "own:") != 0) return;
    const std::string own = l.from.substr(4);
    if (sourceOf != own) {
      const auto said = desk->Book().own.find(sourceOf = own);
      std::snprintf(source, sizeof source, "%s", said == desk->Book().own.end() ? "" : said->second.c_str());
    }
    Heading("Where it is from, and its licence");
    Search("##source", source, sizeof source, "Recorded by us, or a page", false);
    if (ImGui::IsItemDeactivatedAfterEdit()) desk->OwnFrom(own, source);
  }
  void Layers(const SoundDesk::Sound& c) {
    const SoundRecipe now = desk->RecipeOf(TakeOf(c));
    const int count = static_cast<int>(now.layers.size());
    const float room = ImGui::GetContentRegionAvail().x / look.scale;
    Heading("Laid over it");
    if (!count && adding < 0) adding = 0;
    if (!count) Hint("Nothing yet. A layer is another sound played with this one: a boom under it, sparks after it.");
    for (int i = 0; i < count; ++i) {
      ImGui::PushID(i);
      const bool same = LayerRow(now.layers[static_cast<size_t>(i)], i, room);
      ImGui::PopID();
      if (!same) return;
    }
    if (layer >= 0 && layer < count && adding < 0) {
      ImGui::PushID(layer + 100);
      LayerValuesOf(now.layers[static_cast<size_t>(layer)]);
      ImGui::PopID();
    }
    Heading("Add a layer");
    const char* kinds[] = {"Made", "The game's", "Our own"};
    Choice("##kinds", kinds, 3, &adding);
    Gap(8);
    if (adding == 0) {
      int n = 0;
      for (const MadeSound& m : MadeSounds()) {
        if (n % 2) ImGui::SameLine(0, S(8));
        else if (n) Gap(8);
        ++n;
        if (Button(m.name, {.width = (room - 8) / 2})) AddLayer("made:" + std::string(m.id));
        Tip(m.what);
      }
    } else if (adding == 1) {
      Search("##find", find, sizeof find, "Another sound of the game");
      Gap(6);
      const std::string words = Lower(find);
      int n = 0;
      if (words.size() > 1)
        for (const auto& [key, s] : desk->Sounds()) {
          if (n >= 12 || key == c.key || !SoundDesk::Fits(s, words)) continue;
          ++n;
          if (!Row(key.c_str(), s.label, "", false)) continue;
          AddLayer(s.takes[0].Key());
          break;
        }
      if (!n && words.size() > 1) Hint("No sound by that name.");
    } else if (adding == 2) {
      for (const std::string& own : desk->OwnSounds()) {
        const auto said = desk->Book().own.find(own);
        const bool known = said != desk->Book().own.end();
        if (Row(own.c_str(), own, known ? "" : "No source", false)) AddLayer("own:" + own);
        Tip(known ? said->second : "Choose it, then write down where it is from");
      }
      Hint("Put .wav files into the folder: only ones we may give away with the game.");
      Gap(6);
      if (Button("Open the folder", {.width = -1})) desk->ShowOwnFolder();
    }
  }

  void Kept(const SoundDesk::Sound& c) {
    SoundBook::Sound words = WordsOf(c.key);
    const float room = ImGui::GetContentRegionAvail().x / look.scale;
    Heading("Your verdict");
    const char* stars[] = {"None", "1", "2", "3", "4", "5"};
    if (Choice("##stars", stars, 6, &words.stars)) desk->Say(c.key, [&words](SoundBook::Sound& s) { s.stars = words.stars; });
    Gap(8);
    Search("##note", note, sizeof note, "A note", false);
    if (ImGui::IsItemDeactivatedAfterEdit()) desk->Say(c.key, [this](SoundBook::Sound& s) { s.note = note; });
    Heading("Every shot a little different");
    const auto vary = [&](const char* label, float SoundVariety::* v, float most, const SliderLook& how, const char* tip) {
      const Slid s = Slider(label, &(words.variety.*v), 0, most, how);
      Tip(tip);
      if (!s.changed && !s.done) return;
      for (const std::string& key : group) desk->Say(key, [&words, v](SoundBook::Sound& x) { x.variety.*v = words.variety.*v; }, false);
      if (s.done) desk->Keep();
    };
    vary("Pitch", &SoundVariety::pitch, 3, {.digits = 1}, "Up to so many half tones higher or lower. The battle button lets you hear it.");
    vary("Loudness", &SoundVariety::level, 6, {.unit = "dB", .digits = 1}, "Up to so much louder or quieter");
    Heading("Versions");
    const SoundRecipe now = desk->RecipeOf(TakeOf(c));
    for (size_t i = 0; i < words.versions.size(); ++i) {
      const auto& [version, r] = words.versions[i];
      ImGui::PushID(static_cast<int>(i));
      const float y = ImGui::GetCursorPosY();
      ImGui::BeginChild("##row", ImVec2(S(room - 40), S(34)));
      if (Row("##version", version, "", r == now)) Put(r);
      ImGui::EndChild();
      ImGui::SameLine(0, S(6));
      ImGui::SetCursorPosY(y);
      const bool gone = IconButton("##gone", icon::kClose, "Take it away", true, false, 34);
      ImGui::PopID();
      if (!gone) continue;
      desk->Say(c.key, [i](SoundBook::Sound& s) { s.versions.erase(s.versions.begin() + static_cast<std::ptrdiff_t>(i)); });
      break;
    }
    if (words.versions.empty()) Hint("Keep the sound as it is now, try something else, and come back with a click.");
    Gap(6);
    Search("##name", name, sizeof name, "A name", false);
    Gap(8);
    if (Button("Keep it here", {.enabled = now.Any(), .width = (room - 8) / 2})) {
      const std::string called = name[0] ? name : "Version " + std::to_string(words.versions.size() + 1);
      desk->Say(c.key, [&](SoundBook::Sound& s) {
        const auto at = std::find_if(s.versions.begin(), s.versions.end(), [&called](const auto& v) { return v.first == called; });
        if (at == s.versions.end()) s.versions.emplace_back(called, now);
        else at->second = now;
      });
      name[0] = 0;
    }
    Tip("With this sound");
    ImGui::SameLine(0, S(8));
    if (Button("As a start", {.enabled = now.Any() && name[0], .width = (room - 8) / 2})) {
      desk->KeepRecipe(name, &now);
      (*say)("\"" + std::string(name) + "\" is now under Shape, Start from.");
      name[0] = 0;
    }
    Tip("For every sound, under Shape, Start from. It needs a name.");
    if (desk->Book().recipes.empty()) return;
    Heading("Your own starts");
    for (const auto& [recipe, r] : desk->Book().recipes)
      if (Row(("##own" + recipe).c_str(), recipe, "Take away", false)) {
        desk->KeepRecipe(std::string(recipe), nullptr);
        break;
      }
  }
};

SoundPage::SoundPage(const moho::Vfs* vfs, const std::string& work, const std::vector<maptool::UnitKind>* units, bool aloud) : impl_(new Impl) {
  impl_->vfs = vfs;
  impl_->work = work;
  impl_->units = units;
  impl_->aloud = aloud;
  impl_->say = &say;
}
SoundPage::~SoundPage() {
  if (impl_->tonesPicture.Pixels && ImGui::GetCurrentContext()) ImGui::UnregisterUserTexture(&impl_->tonesPicture);
}

void SoundPage::Open(const std::string& unit) {
  if (!impl_->desk) impl_->desk = &SoundDesk::Of(impl_->vfs, impl_->work, *impl_->units);
  if (unit == impl_->unit && !unit.empty()) return;
  impl_->how = unit.empty() ? 1 : 0;
  impl_->unit = unit;
  impl_->uses = impl_->desk->UsesOf(unit);
}
void SoundPage::Leave() {
  impl_->EndChange();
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
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) impl_->RemoveSpot();
  if (ImGui::IsKeyPressed(ImGuiKey_B, false)) {
    impl_->change = false;
    bool& which = impl_->blind.on ? impl_->blind.heardB : impl_->after;
    which = !which;
  }
}
bool SoundPage::After() const { return impl_->after; }
void SoundPage::SetAfter(bool after) {
  if (impl_->blind.on) impl_->blind.on = impl_->again = false;
  impl_->change = false;
  impl_->after = after;
}
bool SoundPage::CanUndo() const { return impl_->desk && impl_->desk->CanUndo(); }
bool SoundPage::CanRedo() const { return impl_->desk && impl_->desk->CanRedo(); }
void SoundPage::Undo() { impl_->Back(true); }
void SoundPage::Redo() { impl_->Back(false); }

}  // namespace takumi
