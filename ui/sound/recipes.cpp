#include "sound/recipes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../../render/json.h"

namespace moho::ui::sound {

using render::JsonValue;

const std::vector<NamedValue<SoundChain>>& ChainValues() {
  using C = SoundChain;
  static const std::vector<NamedValue<SoundChain>> all = {
      {"pitch", &C::pitch, -24, 24, "semitones; higher is also shorter"},
      {"cut_start", &C::cutStart, 0, 60, "seconds cut off at the start (not of a loop)"},
      {"cut_end", &C::cutEnd, 0, 60, "seconds cut off at the end (not of a loop)"},
      {"fade_out", &C::fadeOut, 0, 60, "seconds (not of a loop)"},
      {"clean", &C::clean, 0, 1, "the hiss between and after what sounds goes"},
      {"peaks", &C::peaks, 0, 1, "tops that were cut off when it was recorded come back: more punch; nothing where none were (sound_measure's cut_peaks)"},
      {"hit", &C::hit, -24, 12, "decibels of what strikes in it"},
      {"tone", &C::tone, -24, 12, "decibels of what rings, hums or sings in it"},
      {"grain", &C::grain, -24, 12, "decibels of the rest: rush, rubble, hiss"},
      {"tight", &C::tight, 0, 1, "the recording dies away sooner after each start"},
      {"low", &C::low, -18, 18, "decibels below low_hz"},
      {"low_hz", &C::lowHz, 30, 500, "where low ends"},
      {"middle", &C::middle, -18, 18, "decibels round middle_hz"},
      {"middle_hz", &C::middleHz, 150, 3000, "where middle is"},
      {"bite", &C::bite, -18, 18, "decibels round bite_hz"},
      {"bite_hz", &C::biteHz, 800, 10000, "where bite is"},
      {"high", &C::high, -18, 18, "decibels above high_hz"},
      {"high_hz", &C::highHz, 2500, 16000, "where high begins"},
      {"warmth", &C::warmth, 0, 1, "a soft overdrive"},
      {"snap", &C::snap, -1, 1, "every start stands out in its upper half, from what the recording holds; below 0 softer"},
      {"detail", &C::detail, 0, 1, "what is quiet in its upper half comes up"},
      {"smooth", &C::smooth, 0, 1, "single sharp tones that stick out above 1,500 Hz go down"},
      {"spark", &C::spark, 0, 1, "overtones of its middle, above 5,000 Hz: a dull recording gets a top that belongs to it"},
      {"crack", &C::crack, 0, 1, "the first moment of each start harder"},
      {"crack_length", &C::crackLength, 0.2f, 5, "times: below 1 sharper, above 1 fuller"},
      {"weight", &C::weight, 0, 1, "a deep thump under each start"},
      {"weight_hz", &C::weightHz, 20, 160, "how deep that thump is"},
      {"air", &C::air, 0, 1, "a new top above 9,000 Hz that follows the sound"},
      {"tail", &C::tail, 0, 1, "an echo of open land behind it"},
      {"tail_seconds", &C::tailSeconds, 0.1f, 10, "how long that echo rolls on"},
      {"tail_tone", &C::tailTone, 0, 1, "the echo: 0 dull, 1 bright"},
      {"strength", &C::strength, 0, 3, "times all of these but pitch, cuts, fade, peaks, spots and louder; 1 as they are"},
      {"louder", &C::louder, -18, 18, "decibels against the original; at 0 both are equally loud"},
  };
  return all;
}
const std::vector<NamedValue<SoundLayer>>& LayerValues() {
  using L = SoundLayer;
  static const std::vector<NamedValue<SoundLayer>> all = {
      {"level", &L::level, -48, 18, "decibels against the original"},
      {"at", &L::at, 0, 60, "seconds after the original's start"},
      {"pitch", &L::pitch, -36, 36, "semitones"},
      {"skip", &L::skip, 0, 60, "seconds of it left out at its start"},
      {"length", &L::length, 0, 30, "seconds, 0: all of it"},
      {"fade_in", &L::fadeIn, 0, 30, "seconds"},
      {"fade_out", &L::fadeOut, 0, 30, "seconds"},
      {"low_cut", &L::lowCut, 20, 20000, "Hz: nothing of it below"},
      {"high_cut", &L::highCut, 20, 20000, "Hz: nothing of it above"},
  };
  return all;
}
const std::vector<NamedValue<SoundSpot>>& SpotValues() {
  using S = SoundSpot;
  static const std::vector<NamedValue<SoundSpot>> all = {
      {"from", &S::from, 0, 60, "seconds"}, {"to", &S::to, 0, 60, "seconds"}, {"low", &S::low, 0, 24000, "Hz"}, {"high", &S::high, 0, 24000, "Hz"}, {"level", &S::level, -48, 18, "decibels"},
  };
  return all;
}

namespace {

std::string Quoted(const std::string& s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\', out += c;
    else if (c == '\n') out += "\\n";
    else if (static_cast<unsigned char>(c) < 32) out += ' ';
    else out += c;
  }
  return out + "\"";
}
std::string Number(float v) {
  char text[32];
  std::snprintf(text, sizeof text, "%.5g", static_cast<double>(v));
  return text;
}
template <class T>
std::string Values(const T& x, const std::vector<NamedValue<T>>& names) {
  std::string out;
  const T plain;
  for (const NamedValue<T>& n : names)
    if (x.*n.value != plain.*n.value) out += (out.empty() ? "" : ", ") + Quoted(n.name) + ": " + Number(x.*n.value);
  return out;
}
// 1: it was one of them, 0: it is none, -1: a wrong value
template <class T>
int Take(const std::string& name, const JsonValue& v, const std::vector<NamedValue<T>>& names, T* x, std::string* why) {
  for (const NamedValue<T>& n : names) {
    if (name != n.name) continue;
    if (v.kind != JsonValue::Number || !(v.number >= static_cast<double>(n.low) - 1e-6 && v.number <= static_cast<double>(n.high) + 1e-6)) {
      *why = name + " is a number from " + Number(n.low) + " to " + Number(n.high);
      return -1;
    }
    x->*n.value = static_cast<float>(v.number);
    return 1;
  }
  return 0;
}

}  // namespace

bool ReadRecipe(const JsonValue& v, SoundRecipe* recipe, std::string* why) {
  SoundRecipe r = *recipe;
  for (const auto& [name, value] : v.members) {
    if (name == "layers") {
      if (value.kind != JsonValue::Array) return *why = "layers is a list", false;
      r.layers.clear();
      for (const JsonValue& item : value.items) {
        SoundLayer l;
        for (const auto& [part, x] : item.members) {
          if (part == "from") l.from = x.text;
          else if (part == "on") l.on = x.boolean;
          else if (const int got = Take(part, x, LayerValues(), &l, why); got <= 0) return got ? false : (*why = "a layer has no value " + part, false);
        }
        if (l.from.empty()) return *why = "a layer needs its from", false;
        r.layers.push_back(std::move(l));
      }
    } else if (name == "spots") {
      if (value.kind != JsonValue::Array || value.items.size() > 32) return *why = "spots is a list of at most 32", false;
      r.spots.clear();
      for (const JsonValue& item : value.items) {
        SoundSpot s;
        for (const auto& [part, x] : item.members)
          if (const int got = Take(part, x, SpotValues(), &s, why); got <= 0) return got ? false : (*why = "a spot has no value " + part, false);
        if (!(s.to > s.from && s.high > s.low)) return *why = "a spot needs from below to and low below high", false;
        r.spots.push_back(s);
      }
    } else if (const int got = Take(name, value, ChainValues(), &r.chain, why); got <= 0) {
      return got ? false : (*why = "there is no value " + name, false);
    }
  }
  *recipe = std::move(r);
  return true;
}

std::string RecipeText(const SoundRecipe& recipe) {
  std::string out = Values(recipe.chain, ChainValues());
  if (!recipe.layers.empty()) {
    out += out.empty() ? "\"layers\": [" : ", \"layers\": [";
    for (const SoundLayer& l : recipe.layers) {
      const std::string values = Values(l, LayerValues());
      out += (&l == &recipe.layers[0] ? "{\"from\": " : ", {\"from\": ") + Quoted(l.from) + (l.on ? "" : ", \"on\": false") + (values.empty() ? "" : ", ") + values + "}";
    }
    out += "]";
  }
  if (!recipe.spots.empty()) {
    out += out.empty() ? "\"spots\": [" : ", \"spots\": [";
    for (const SoundSpot& s : recipe.spots) out += (&s == &recipe.spots[0] ? "{" : ", {") + Values(s, SpotValues()) + "}";
    out += "]";
  }
  return "{" + out + "}";
}

bool SoundBook::Read(const std::string& text) {
  JsonValue v;
  std::string why;
  if (!render::ReadJson(text, &v, &why) || v["waves"].kind != JsonValue::Object) return false;
  *this = SoundBook();
  // (a value this build does not know, or out of its range: that one is left out, the rest is taken)
  const auto recipe = [&why](const JsonValue& from) {
    SoundRecipe r;
    for (const auto& member : from.members) {
      JsonValue one;
      one.kind = JsonValue::Object;
      one.members.push_back(member);
      ReadRecipe(one, &r, &why);
    }
    return r;
  };
  for (const auto& [wave, values] : v["waves"].members) waves[wave] = {recipe(values), values["source"].StringOr("")};
  for (const auto& [name, values] : v["sounds"].members) {
    Sound& s = sounds[name];
    s.variety.pitch = std::clamp(static_cast<float>(values["vary_pitch"].NumberOr(0)), 0.0f, 12.0f);
    s.variety.level = std::clamp(static_cast<float>(values["vary_level"].NumberOr(0)), 0.0f, 12.0f);
    s.stars = std::clamp(static_cast<int>(values["stars"].NumberOr(0)), 0, 5);
    s.note = values["note"].StringOr("");
    for (const auto& [version, x] : values["versions"].members) s.versions.emplace_back(version, recipe(x));
  }
  for (const auto& [name, values] : v["recipes"].members) recipes[name] = recipe(values);
  for (const auto& [name, from] : v["own"].members) own[name] = from.StringOr("");
  return true;
}

std::string SoundBook::Text() const {
  std::string out = "{\"waves\": {";
  const char* comma = "\n";
  const auto next = [&](const std::string& name) {
    out += comma + ("  " + Quoted(name)) + ": ";
    comma = ",\n";
  };
  for (const auto& [name, w] : waves) {
    std::string text = RecipeText(w.recipe);
    if (!w.source.empty()) text.insert(1, "\"source\": " + Quoted(w.source) + (text.size() > 2 ? ", " : ""));
    next(name);
    out += text;
  }
  out += "},\n\"sounds\": {", comma = "\n";
  for (const auto& [name, s] : sounds) {
    if (s.Empty()) continue;
    next(name);
    out += "{\"stars\": " + std::to_string(s.stars) + ", \"note\": " + Quoted(s.note);
    if (s.variety.pitch > 0) out += ", \"vary_pitch\": " + Number(s.variety.pitch);
    if (s.variety.level > 0) out += ", \"vary_level\": " + Number(s.variety.level);
    if (!s.versions.empty()) {
      out += ", \"versions\": {";
      for (const auto& x : s.versions) out += (&x == &s.versions[0] ? "" : ", ") + Quoted(x.first) + ": " + RecipeText(x.second);
      out += "}";
    }
    out += "}";
  }
  out += "},\n\"recipes\": {", comma = "\n";
  for (const auto& [name, r] : recipes) next(name), out += RecipeText(r);
  out += "},\n\"own\": {", comma = "\n";
  for (const auto& [name, from] : own) next(name), out += Quoted(from);
  return out + "}}\n";
}

std::string OwnFile(const std::string& folder, const std::string& from) {
  if (from.compare(0, 4, "own:") != 0 || from.size() < 5 || from.find_first_of("/\\:", 4) != std::string::npos) return "";
  return folder + "/sounds/" + from.substr(4) + ".wav";
}
std::string WaveHash(const void* data, size_t bytes) {  // (FNV-1a, 64 bits)
  uint64_t h = 14695981039346656037ull;
  const unsigned char* p = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < bytes; ++i) h = (h ^ p[i]) * 1099511628211ull;
  char text[24];
  std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(h));
  return text;
}

bool ReadWav(const std::string& bytes, Samples* out, std::string* why) {
  const auto at = [&bytes](size_t i, int n) {  // little end first
    uint32_t v = 0;
    for (int k = 0; k < n; ++k) v |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[i + static_cast<size_t>(k)])) << (8 * k);
    return v;
  };
  *why = "this is no .wav file that can be read: 16, 24 or 32 bits, one or two channels";
  if (bytes.size() < 44 || bytes.compare(0, 4, "RIFF") != 0 || bytes.compare(8, 4, "WAVE") != 0) return false;
  int kind = 0, channels = 0, bits = 0, rate = 0;
  for (size_t i = 12; i + 8 <= bytes.size();) {
    const size_t size = at(i + 4, 4), start = i + 8, there = std::min(size, bytes.size() - start);
    if (bytes.compare(i, 4, "fmt ") == 0 && there >= 16) {
      kind = static_cast<int>(at(start, 2)), channels = static_cast<int>(at(start + 2, 2)), rate = static_cast<int>(at(start + 4, 4)), bits = static_cast<int>(at(start + 14, 2));
      if (kind == 0xFFFE && there >= 26) kind = static_cast<int>(at(start + 24, 2));
    } else if (bytes.compare(i, 4, "data") == 0) {
      const bool whole = kind == 1 && (bits == 16 || bits == 24 || bits == 32), floats = kind == 3 && bits == 32;
      if ((!whole && !floats) || channels < 1 || channels > 2 || rate < 4000 || rate > 400000) return false;
      const size_t each = static_cast<size_t>(bits / 8), n = there / (each * static_cast<size_t>(channels)) * static_cast<size_t>(channels);
      if (n == 0) return false;
      std::vector<float> data(n);
      for (size_t k = 0; k < n; ++k) {
        const uint32_t v = at(start + k * each, static_cast<int>(each));
        if (floats) std::memcpy(&data[k], &v, 4);
        else data[k] = static_cast<float>(static_cast<int32_t>(v << (32 - bits))) / 2147483648.0f;
        if (!(std::fabs(data[k]) <= 64)) data[k] = 0;
      }
      *out = AtOurRate(data, channels, rate);
      return true;
    }
    i = start + size + (size & 1);
  }
  return false;
}

std::string WavFile(const Samples& s) {
  std::string out;
  const auto put = [&out](uint32_t v, int n) {
    for (int k = 0; k < n; ++k) out += static_cast<char>(v >> (8 * k) & 255);
  };
  const uint32_t bytes = static_cast<uint32_t>(s.data.size() * 2), channels = static_cast<uint32_t>(s.channels), rate = static_cast<uint32_t>(s.rate);
  out += "RIFF", put(bytes + 36, 4), out += "WAVEfmt ", put(16, 4), put(1, 2), put(channels, 2), put(rate, 4), put(rate * channels * 2, 4), put(channels * 2, 2), put(16, 2);
  out += "data", put(bytes, 4);
  for (const float v : s.data) put(static_cast<uint32_t>(static_cast<int32_t>(std::clamp(v * s.gain, -1.0f, 1.0f) * 32767)), 2);
  return out;
}

}  // namespace moho::ui::sound
