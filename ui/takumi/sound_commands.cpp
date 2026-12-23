// (sound_commands.h)
#include "sound_commands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "../../render/maptool/map_commands.h"
#include "sound_desk.h"

namespace takumi {

using namespace moho::ui::sound;
using maptool::Quoted;
using render::JsonValue;

namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string Number(double v, int digits) {
  char text[48];
  std::snprintf(text, sizeof text, "%.*f", digits, std::isfinite(v) ? v : 0.0);
  return text;
}
void Put(std::string* list, const std::string& item) { *list += (list->empty() ? "" : ",") + item; }

// The sounds a value names; none and why when one is not there.
std::vector<std::string> Named(const SoundDesk& desk, const JsonValue& v, std::string* why) {
  std::vector<std::string> out;
  std::vector<std::string> names;
  if (v.kind == JsonValue::String) names.push_back(v.text);
  for (const JsonValue& i : v.items) names.push_back(i.text);
  for (const std::string& n : names) {
    if (!desk.Find(Lower(n))) return *why = "there is no sound \"" + n + "\"; sound_list finds them (bank/name)", std::vector<std::string>();
    out.push_back(Lower(n));
  }
  if (out.empty()) *why = "no sound named";
  return out;
}

std::string Told(const SoundDesk& desk, const SoundDesk::Sound& s) {
  std::string takes;
  bool same = true;
  const SoundRecipe first = desk.RecipeOf(s.takes.front());
  for (const SoundDesk::Take& t : s.takes) {
    Put(&takes, Quoted(t.Key()));
    same = same && desk.RecipeOf(t) == first;
  }
  std::string out = "{\"sound\":" + Quoted(s.key) + ",\"label\":" + Quoted(s.label) + ",\"takes\":[" + takes + "],\"loops\":" + (s.takes.front().loops ? "true" : "false") + ",\"recipe\":" + RecipeText(first);
  if (!same) out += ",\"takes_differ\":true";
  if (const auto at = desk.Book().sounds.find(s.key); at != desk.Book().sounds.end()) {
    const SoundBook::Sound& b = at->second;
    if (!(b.variety == SoundVariety())) out += ",\"variety_pitch\":" + Number(b.variety.pitch, 2) + ",\"variety_level\":" + Number(b.variety.level, 2);
    if (b.stars) out += ",\"stars\":" + std::to_string(b.stars);
    if (!b.note.empty()) out += ",\"note\":" + Quoted(b.note);
    std::string versions;
    for (const auto& [name, r] : b.versions) Put(&versions, Quoted(name));
    if (!versions.empty()) out += ",\"versions\":[" + versions + "]";
  }
  return out + "}";
}
std::string Told(const SoundDesk& desk, const std::vector<std::string>& sounds) {
  std::string list;
  for (const std::string& s : sounds)
    if (const SoundDesk::Sound* there = desk.Find(s)) Put(&list, Told(desk, *there));
  return "{\"sounds\":[" + list + "]}";
}

// What can be said of a sound without hearing it.
std::string Measured(const Samples& s) {
  constexpr int kBands = 12, kPieces = 20;
  float peak = 0;
  for (const float x : s.data) peak = std::max(peak, std::fabs(x) * s.gain);
  std::string bands, course;
  for (const float b : Bands(s, kBands)) Put(&bands, Number(b, 1));
  const size_t piece = std::max<size_t>(1, (s.data.size() + kPieces - 1) / kPieces);
  for (size_t at = 0; at < s.data.size(); at += piece) {
    double sum = 0;
    const size_t end = std::min(at + piece, s.data.size());
    for (size_t i = at; i < end; ++i) sum += static_cast<double>(s.data[i]) * s.data[i];
    Put(&course, Number(std::max(-90.0, 10 * std::log10(sum / static_cast<double>(end - at) * s.gain * s.gain + 1e-12)), 1));
  }
  return "{\"seconds\":" + Number(static_cast<double>(s.frames()) / s.rate, 3) + ",\"loudness\":" + Number(Loudness(s), 1) + ",\"peak_db\":" + Number(20 * std::log10(peak + 1e-6), 1) + ",\"bands\":[" + bands + "],\"course\":[" + course + "]}";
}

std::string FileName(std::string s) {
  for (char& c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') c = '_';
  return s;
}

}  // namespace

void AddSoundCommands(maptool::MapCommands* commands, const moho::Vfs* vfs, const std::string& work) {
  const auto desk = [commands, vfs, work]() -> SoundDesk& { return SoundDesk::Of(vfs, work, commands->UnitsThere()); };
  // (one take of a sound: values sound and take)
  const auto takeOf = [](SoundDesk& d, const JsonValue& v, const SoundDesk::Sound** sound, std::string* why) -> const SoundDesk::Take* {
    const std::vector<std::string> one = Named(d, v["sound"], why);
    if (one.empty()) return nullptr;
    *sound = d.Find(one.front());
    const size_t n = static_cast<size_t>(v["take"].NumberOr(1));
    if (n > (*sound)->takes.size()) return *why = "it has " + std::to_string((*sound)->takes.size()) + " takes", nullptr;
    return &(*sound)->takes[n - 1];
  };
  const maptool::Value sounds{"sounds", "names", true, 0, 0, "bank/name as sound_list gives it, one or several: the same is done to each"};
  const maptool::Value sound{"sound", "text", true, 0, 0, "bank/name as sound_list gives it"};
  const maptool::Value take{"take", "number", false, 1, 100, "which of its takes; the game plays one of them at random (1)"};
  std::vector<maptool::OutsideCommand> all;

  all.push_back({"sound_list", "Finds the game's sounds: a unit's (weapons, shots, the unit itself), or by words.",
                 {{"unit", "text", false, 0, 0, "a unit's id, such as uel0201"},
                  {"words", "text", false, 0, 0, "each of them must be in the sound's name, its unit's or its bank's, such as: striker cannon"},
                  {"changed", "yesno", false, 0, 0, "only those with a recipe (no)"},
                  {"count", "number", false, 1, 500, "at most so many (60)"}},
                 [desk](const JsonValue& v, std::string* json, std::string*) {
                   SoundDesk& d = desk();
                   const std::string words = Lower(v["words"].StringOr("")), unit = Lower(v["unit"].StringOr(""));
                   const int most = static_cast<int>(v["count"].NumberOr(60));
                   std::string list;
                   int found = 0;
                   const auto add = [&](const SoundDesk::Sound& s, const std::string& use) {
                     if (!SoundDesk::Fits(s, words) || (v["changed"].boolean && !d.Changed(s)) || found++ >= most) return;
                     Put(&list, "{\"sound\":" + Quoted(s.key) + ",\"label\":" + Quoted(s.label) + (use.empty() ? "" : ",\"use\":" + Quoted(use)) + ",\"takes\":" + std::to_string(s.takes.size()) + (d.Changed(s) ? ",\"changed\":true}" : "}"));
                   };
                   if (!unit.empty()) {
                     for (const SoundDesk::Use& u : d.UsesOf(unit)) add(*d.Find(u.sound), u.group + ": " + u.label);
                   } else {
                     for (const auto& [key, s] : d.Sounds()) add(s, "");
                   }
                   *json = "{\"found\":" + std::to_string(found) + ",\"sounds\":[" + list + "]}";
                   return true;
                 }});
  all.push_back({"sound_get", "Sounds' recipes (what is not in one is as the original), variety, stars, note and kept versions.", {sounds}, [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const std::vector<std::string> named = Named(d, v["sounds"], why);
                   *json = Told(d, named);
                   return !named.empty();
                 }});
  all.push_back({"sound_parts", "What a layer can be made of besides the game's own waves: the made sounds and our recordings with their source and licence; and the recipes to start from.", {}, [desk](const JsonValue&, std::string* json, std::string*) {
                   SoundDesk& d = desk();
                   std::string made, own, starts;
                   for (const MadeSound& m : MadeSounds()) Put(&made, "{\"from\":" + Quoted("made:" + std::string(m.id)) + ",\"what\":" + Quoted(m.what) + ",\"seconds\":" + Number(m.seconds, 2) + "}");
                   for (const std::string& o : d.OwnSounds()) {
                     const auto said = d.Book().own.find(o);
                     Put(&own, "{\"from\":" + Quoted("own:" + o) + ",\"licence\":" + Quoted(said == d.Book().own.end() ? "" : said->second) + "}");
                   }
                   for (const SoundStart& s : SoundStarts()) Put(&starts, "{\"name\":" + Quoted(s.name) + ",\"recipe\":" + RecipeText({s.chain, {}, {}}) + "}");
                   for (const auto& [name, r] : d.Book().recipes) Put(&starts, "{\"name\":" + Quoted(name) + ",\"recipe\":" + RecipeText(r) + "}");
                   *json = "{\"made\":[" + made + "],\"own\":[" + own + "],\"starts\":[" + starts + "]}";
                   return true;
                 }});

  std::vector<maptool::Value> set = {sounds,
                                     {"original", "yesno", false, 0, 0, "everything as the original first: no values, no layers (no)"},
                                     {"start", "text", false, 0, 0, "a recipe of sound_parts first, by its name"},
                                     {"like", "text", false, 0, 0, "another sound's recipe first, with its layers"}};
  for (const NamedValue<SoundChain>& c : ChainValues()) set.push_back({c.name, "number", false, c.low, c.high, c.what});
  set.push_back({"variety_pitch", "number", false, 0, 12, "each playing up to so many semitones higher or lower; in no undo"});
  set.push_back({"variety_level", "number", false, 0, 12, "each playing up to so many decibels louder or quieter; in no undo"});
  set.push_back({"note", "text", false, 0, 0, "its note on the page; in no undo"});
  all.push_back({"sound_set", "Changes how sounds are made from the original; what is not given stays. One step of the sounds' undo; kept at once. Measure before and after with sound_measure. Answers as sound_get.", set,
                 [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const std::vector<std::string> named = Named(d, v["sounds"], why);
                   if (named.empty()) return false;
                   SoundRecipe first;
                   bool whole = v["original"].boolean;
                   if (const std::string start = v["start"].StringOr(""); !start.empty()) {
                     const auto own = d.Book().recipes.find(start);
                     whole = own != d.Book().recipes.end();
                     if (whole) first = own->second;
                     for (const SoundStart& s : SoundStarts())
                       if (!whole && start == s.name) whole = true, first = {s.chain, {}, {}};
                     if (!whole) return *why = "there is no recipe \"" + start + "\"; sound_parts lists them", false;
                   }
                   if (v["like"].kind == JsonValue::String) {
                     const std::vector<std::string> other = Named(d, v["like"], why);
                     if (other.empty()) return false;
                     whole = true, first = d.RecipeOf(d.Find(other.front())->takes.front());
                   }
                   d.Change(named, [&](SoundRecipe& r) {
                     if (whole) r = first;
                     for (const NamedValue<SoundChain>& c : ChainValues()) r.chain.*c.value = static_cast<float>(v[c.name].NumberOr(r.chain.*c.value));
                   });
                   if (v["variety_pitch"].kind == JsonValue::Number || v["variety_level"].kind == JsonValue::Number || v["note"].kind == JsonValue::String) {
                     for (const std::string& s : named)
                       d.Say(s, [&](SoundBook::Sound& b) {
                         b.variety.pitch = static_cast<float>(v["variety_pitch"].NumberOr(b.variety.pitch));
                         b.variety.level = static_cast<float>(v["variety_level"].NumberOr(b.variety.level));
                         b.note = v["note"].StringOr(b.note);
                       }, false);
                     d.Keep();
                   }
                   *json = Told(d, named);
                   return true;
                 }});

  std::vector<maptool::Value> layer = {sounds,
                                       {"layer", "number", false, 1, 100, "which one of the recipe's layers, the first is 1; without it a new one"},
                                       {"from", "text", false, 0, 0, "what it is: made:boom, own:name, or a wave of the game such as uelweapon#6 (sound_get's takes)"},
                                       {"on", "yesno", false, 0, 0, "heard (yes)"},
                                       {"remove", "yesno", false, 0, 0, "away with it (no)"}};
  for (const NamedValue<SoundLayer>& l : LayerValues()) layer.push_back({l.name, "number", false, l.low, l.high, l.what});
  all.push_back({"sound_layer", "Adds, changes or removes a layer: another sound played with the original as a part of it. One step of the sounds' undo; kept at once. Answers as sound_get.", layer,
                 [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const std::vector<std::string> named = Named(d, v["sounds"], why);
                   if (named.empty()) return false;
                   const size_t n = static_cast<size_t>(v["layer"].NumberOr(0));
                   const std::string given = v["from"].StringOr(""), from = given.compare(0, 4, "own:") == 0 ? given : Lower(given);
                   if (!n && from.empty()) return *why = "a new layer needs its from", false;
                   if (!n && v["remove"].boolean) return *why = "remove needs its layer", false;
                   const bool made = std::any_of(MadeSounds().begin(), MadeSounds().end(), [&from](const MadeSound& m) { return from == "made:" + std::string(m.id); });
                   if (!from.empty() && !made && !d.LayerOf(from)) return *why = "there is no \"" + given + "\"; sound_parts lists what there is", false;
                   for (const std::string& s : named)
                     for (const SoundDesk::Take& t : d.Find(s)->takes)
                       if (n > d.RecipeOf(t).layers.size()) return *why = s + " has " + std::to_string(d.RecipeOf(t).layers.size()) + " layers", false;
                   d.Change(named, [&](SoundRecipe& r) {
                     if (v["remove"].boolean) return void(r.layers.erase(r.layers.begin() + static_cast<std::ptrdiff_t>(n - 1)));
                     if (!n) r.layers.emplace_back();
                     SoundLayer& l = n ? r.layers[n - 1] : r.layers.back();
                     if (!from.empty()) l.from = from;
                     if (v["on"].kind == JsonValue::Bool) l.on = v["on"].boolean;
                     for (const NamedValue<SoundLayer>& x : LayerValues()) l.*x.value = static_cast<float>(v[x.name].NumberOr(l.*x.value));
                   });
                   *json = Told(d, named);
                   return true;
                 }});
  std::vector<maptool::Value> spot = {sounds, {"spot", "number", false, 1, 32, "which one of the recipe's spots, the first is 1; without it a new one"}, {"remove", "yesno", false, 0, 0, "away with it (no)"}};
  for (const NamedValue<SoundSpot>& s : SpotValues()) spot.push_back({s.name, "number", false, s.low, s.high, s.what});
  all.push_back({"sound_spot", "Adds, changes or removes a spot: a place in the recording, from one time to another and from a low tone to a high one, that becomes louder or quieter. One step of the sounds' undo; kept at once. Answers as sound_get.", spot,
                 [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const std::vector<std::string> named = Named(d, v["sounds"], why);
                   if (named.empty()) return false;
                   const size_t n = static_cast<size_t>(v["spot"].NumberOr(0));
                   if (!n && v["remove"].boolean) return *why = "remove needs its spot", false;
                   const auto put = [&v](SoundSpot s) {
                     for (const NamedValue<SoundSpot>& x : SpotValues()) s.*x.value = static_cast<float>(v[x.name].NumberOr(s.*x.value));
                     return s;
                   };
                   for (const std::string& name : named)
                     for (const SoundDesk::Take& t : d.Find(name)->takes) {
                       const std::vector<SoundSpot> has = d.RecipeOf(t).spots;
                       if (n > has.size() || (!n && has.size() >= 32)) return *why = name + " has " + std::to_string(has.size()) + " spots", false;
                       if (const SoundSpot s = put(n ? has[n - 1] : SoundSpot()); !v["remove"].boolean && !(s.to > s.from && s.high > s.low)) return *why = "a spot needs from below to and low below high", false;
                     }
                   d.Change(named, [&](SoundRecipe& r) {
                     if (v["remove"].boolean) return void(r.spots.erase(r.spots.begin() + static_cast<std::ptrdiff_t>(n - 1)));
                     if (n) r.spots[n - 1] = put(r.spots[n - 1]);
                     else r.spots.push_back(put(SoundSpot()));
                   });
                   *json = Told(d, named);
                   return true;
                 }});
  all.push_back({"sound_version", "Keeps a sound's recipe as it is now under a name, or puts a kept one back (one step of undo). Answers as sound_get.",
                 {sound, {"name", "text", true, 0, 0, "the version's name; one of that name is written over"}, {"put", "yesno", false, 0, 0, "back to that version (no: keep it)"}},
                 [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const std::vector<std::string> named = Named(d, v["sound"], why);
                   if (named.empty()) return false;
                   const std::string name = v["name"].text;
                   if (name.empty()) return *why = "it needs a name", false;
                   const SoundRecipe now = d.RecipeOf(d.Find(named.front())->takes.front());
                   const auto of = [&name](std::vector<std::pair<std::string, SoundRecipe>>& list) { return std::find_if(list.begin(), list.end(), [&name](const auto& x) { return x.first == name; }); };
                   if (v["put"].boolean) {
                     const auto book = d.Book().sounds.find(named.front());
                     std::vector<std::pair<std::string, SoundRecipe>> kept;
                     if (book != d.Book().sounds.end()) kept = book->second.versions;
                     const auto at = of(kept);
                     if (at == kept.end()) return *why = "it has no version \"" + name + "\"", false;
                     d.Change(named, [&at](SoundRecipe& r) { r = at->second; });
                   } else {
                     d.Say(named.front(), [&](SoundBook::Sound& b) {
                       if (const auto at = of(b.versions); at != b.versions.end()) at->second = now;
                       else b.versions.emplace_back(name, now);
                     });
                   }
                   *json = Told(d, named);
                   return true;
                 }});
  all.push_back({"sound_measure",
                 "One take, before (the original) and after: seconds, loudness (as the ear weighs it), peak_db (over 0 the game's mixer may have to hold it down), bands (decibels in 12 bands from 30 to 20,000 Hz, each as wide to the ear; band_hz their middles) and "
                 "course (decibels in 20 pieces from its start to its end). heard: how much of a difference the ear gets, 0 none, about 100 another sound. cut_peaks: how much of the original was cut off at its top when it was made, 0 none, 1 a lot (sound_set's peaks brings it back).",
                 {sound, take}, [desk, takeOf](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const SoundDesk::Sound* s = nullptr;
                   const SoundDesk::Take* t = takeOf(d, v, &s, why);
                   if (!t) return false;
                   const SoundDesk::Job job = d.JobOf(*t);
                   const auto before = job.Before(), after = job.After(before);
                   std::string hz;
                   for (int i = 0; i < 12; ++i) Put(&hz, Number(30 * std::pow(20000 / 30.0, (i + 0.5) / 12), 0));
                   *json = "{\"take\":" + Quoted(t->Key()) + ",\"band_hz\":[" + hz + "],\"before\":" + Measured(*before) + ",\"after\":" + Measured(*after) + ",\"heard\":" + Number(Difference(*before, *after), 1) + ",\"cut_peaks\":" + Number(CutPeaks(*before), 2) + "}";
                   return true;
                 }});
  all.push_back({"sound_wav", "Writes one take before and after as two .wav files into the tool's shots folder, to listen to. They hold the game's recording: never for a repository or a release.", {sound, take},
                 [desk, takeOf, work](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   const SoundDesk::Sound* s = nullptr;
                   const SoundDesk::Take* t = takeOf(d, v, &s, why);
                   if (!t) return false;
                   const SoundDesk::Job job = d.JobOf(*t);
                   const auto before = job.Before(), after = job.After(before);
                   std::error_code wrong;
                   std::filesystem::create_directories(work + "/shots", wrong);
                   for (const bool is : {false, true}) {
                     const std::string file = work + "/shots/sound_" + FileName(s->key + "_" + std::to_string(t - s->takes.data() + 1)) + (is ? "_after.wav" : "_before.wav");
                     std::ofstream out(file, std::ios::binary);
                     out << WavFile(is ? *after : *before);
                     if (!out.flush()) return *why = "could not write " + file, false;
                     *json += (is ? ",\"after\":" : "{\"before\":") + Quoted(file) + (is ? "}" : "");
                   }
                   return true;
                 }});
  all.push_back({"sound_undo", "Takes the last change of sounds back; the map's undo has none of them. Answers as sound_get for the sounds that changed.", {{"redo", "yesno", false, 0, 0, "forward again instead (no)"}},
                 [desk](const JsonValue& v, std::string* json, std::string* why) {
                   SoundDesk& d = desk();
                   if (!(v["redo"].boolean ? d.CanRedo() : d.CanUndo())) return *why = "there is nothing to take back", false;
                   *json = Told(d, v["redo"].boolean ? d.Redo() : d.Undo());
                   return true;
                 }});
  commands->Add(std::move(all));
}

}  // namespace takumi
