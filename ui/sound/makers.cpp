// The made sounds (remaster.h): a boom, sparks, falling pieces and so on, from noise and tones alone, to be laid under or over
// a sound of the game. Nothing of anybody's recordings is in them. The same every time.
#include <algorithm>
#include <cmath>

#include "sound/remaster.h"

namespace moho::ui::sound {

namespace {

constexpr float kRate = 48000, kTurn = 6.2831853f;

struct Dice {
  uint32_t seed = 0x2545f491u;
  float operator()() {  // 0 to 1
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    return static_cast<float>(seed) / 4294967296.0f;
  }
  float Noise() { return (*this)() * 2 - 1; }
};

struct Band {  // what lies round `hz` (a state variable filter): wide (q 0.5) to ringing (q 30)
  float low = 0, band = 0, high = 0;
  void operator()(float x, float hz, float q) {
    const float g = std::tan(kTurn / 2 * std::clamp(hz, 10.0f, 20000.0f) / kRate), k = 1 / q, a = 1 / (1 + g * (g + k));
    const float v3 = x - s2, v1 = a * s1 + g * a * v3, v2 = s2 + g * v1;
    s1 = 2 * v1 - s1, s2 = 2 * v2 - s2;
    band = v1 * k, low = v2, high = x - k * v1 - v2;
  }

 private:
  float s1 = 0, s2 = 0;
};

float Soft(float x) { return std::tanh(x); }

}  // namespace

const std::vector<MadeSound>& MadeSounds() {
  static const std::vector<MadeSound> all = {
      {"thump", "Thump", "A short deep hit", 0.5f},
      {"boom", "Boom", "A big blast that rolls out", 2.0f},
      {"rumble", "Rumble", "Far thunder", 4.0f},
      {"snap", "Snap", "A hard dry crack", 0.15f},
      {"sizzle", "Sizzle", "Hot air and burning", 1.0f},
      {"crackle", "Crackle", "Sparks and fire", 2.0f},
      {"debris", "Debris", "Pieces that rain down", 2.5f},
      {"metal", "Metal", "A struck plate that rings", 1.5f},
      {"whoosh", "Whoosh", "Something fast going by", 0.9f},
      {"zap", "Zap", "An electric bolt", 0.4f},
      {"beam", "Beam", "A steady hot ray", 2.0f},
      {"charge", "Charge", "Power that builds up", 1.5f},
  };
  return all;
}

Samples MakeSound(const std::string& id, float seconds) {
  Samples s;
  seconds = std::clamp(seconds, 0.02f, 60.0f);
  std::vector<float> x(static_cast<size_t>(seconds * kRate));
  Dice dice;
  Band a, b;
  float phase = 0;
  const auto each = [&x, seconds](auto&& f) {  // f(t in seconds, t of the whole)
    for (size_t i = 0; i < x.size(); ++i) x[i] = f(static_cast<float>(i) / kRate, static_cast<float>(i) / kRate / seconds);
  };
  // Many short ones, thrown at random; `often`: a second, at the start; `one`(where, how strong)
  const auto many = [&](float often, float lasts, auto&& one) {
    for (float t = 0.002f; t < seconds;) {
      const float part = t / seconds;
      one(static_cast<size_t>(t * kRate), (0.15f + 0.85f * std::pow(dice(), 3.0f)) * std::exp(-lasts * part));
      t += -std::log(std::max(dice(), 1e-4f)) / std::max(often * std::exp(-2.5f * part), 3.0f);
    }
  };
  if (id == "thump") {
    each([&](float t, float part) {
      phase += kTurn * (48 + 130 * std::exp(-t / 0.018f)) / kRate;
      return Soft(1.6f * std::sin(phase) * std::exp(-5.5f * part)) * std::min(1.0f, t / 0.0005f);
    });
  } else if (id == "boom") {
    each([&](float t, float part) {
      a(dice.Noise(), 70 + 2600 * std::exp(-t / 0.09f), 0.7f);
      b(dice.Noise(), 55, 0.8f);
      phase += kTurn * (34 + 60 * std::exp(-t / 0.05f)) / kRate;
      return Soft(2.2f * (a.low * 1.4f * std::exp(-8 * part) + b.low * 5 * std::exp(-4.5f * part) * std::min(1.0f, t / 0.05f) + 0.9f * std::sin(phase) * std::exp(-6 * part))) * std::min(1.0f, t / 0.001f);
    });
  } else if (id == "rumble") {
    float slow = 0.5f, to = 0.5f;
    each([&](float, float part) {
      if (dice() < 9 / kRate) to = 0.2f + 0.8f * dice();
      slow += (to - slow) * 0.00012f;
      a(dice.Noise(), 60 + 70 * slow, 0.7f);
      b(a.low, 140, 0.7f);
      return b.low * slow * std::min(1.0f, part / 0.12f) * std::exp(-4.5f * std::max(0.0f, part - 0.12f));
    });
  } else if (id == "snap") {
    each([&](float t, float part) {
      a(dice.Noise(), 2400, 0.6f);
      return a.high * (std::exp(-t / 0.0012f) + 0.25f * std::exp(-6 * part)) * std::min(1.0f, t / 0.0001f);
    });
  } else if (id == "sizzle") {
    float flutter = 0.5f;
    each([&](float t, float part) {
      flutter += ((dice() < 0.5f ? 0.0f : 1.0f) - flutter) * 0.02f;
      a(dice.Noise(), 5200, 0.6f);
      return a.high * (0.3f + 1.4f * flutter) * std::exp(-5.5f * part) * std::min(1.0f, t / 0.004f);
    });
  } else if (id == "crackle") {
    many(90, 3.5f, [&](size_t at, float strong) {
      Band ring;
      const float hz = 1800 + 6500 * dice(), fall = 0.0006f + 0.0025f * dice();
      for (size_t k = 0; k < 900 && at + k < x.size(); ++k) {
        const float t = static_cast<float>(k) / kRate;
        ring(dice.Noise() * std::exp(-t / fall), hz, 2);
        x[at + k] += ring.band * strong;
      }
    });
    for (size_t i = 0; i < x.size(); ++i) {  // and the fire under it
      a(dice.Noise(), 900, 0.6f);
      x[i] += a.band * 0.04f * std::exp(-4 * static_cast<float>(i) / static_cast<float>(x.size()));
    }
  } else if (id == "debris") {
    many(38, 2.5f, [&](size_t at, float strong) {
      Band ring, deep;
      const float size = dice(), hz = 350 + 3200 * (1 - size) * (1 - size), fall = 0.004f + 0.02f * size, q = 2 + 7 * dice();
      for (size_t k = 0; k < 6000 && at + k < x.size(); ++k) {
        const float t = static_cast<float>(k) / kRate, hit = dice.Noise() * std::exp(-t / fall);
        ring(hit, hz, q), deep(hit, 150, 0.8f);
        x[at + k] += (ring.band * 1.6f + deep.low * size) * strong;
      }
    });
  } else if (id == "metal") {
    const float parts[] = {1, 1.51f, 2.32f, 2.93f, 4.07f, 5.41f, 6.79f, 8.21f};
    each([&](float t, float part) {
      float sum = 0;
      for (int i = 0; i < 8; ++i) sum += std::sin(kTurn * 310 * parts[i] * t + static_cast<float>(i)) * std::exp(-part * (4.0f + 1.6f * static_cast<float>(i))) / (1 + 0.35f * static_cast<float>(i));
      a(dice.Noise(), 1500, 0.6f);
      return (sum * 0.5f + a.high * std::exp(-t / 0.004f)) * std::min(1.0f, t / 0.0003f);
    });
  } else if (id == "whoosh") {
    each([&](float, float part) {
      const float near = std::exp(-std::pow((part - 0.45f) / 0.2f, 2.0f));
      a(dice.Noise(), 300 + 1500 * near * (part < 0.45f ? 1.0f : 0.75f), 1.2f);
      return a.band * near;
    });
  } else if (id == "zap") {
    each([&](float t, float part) {
      phase += kTurn * (90 + 2400 * std::exp(-7 * part)) * (1 + 0.25f * dice.Noise()) / kRate;
      a(dice.Noise(), 6000, 0.8f);
      const float saw = std::fmod(phase / kTurn, 1.0f) * 2 - 1;
      return Soft(1.5f * (saw * (0.6f + 0.4f * (dice() < 0.5f)) + 0.5f * a.high)) * std::exp(-5 * part) * std::min(1.0f, t / 0.0005f);
    });
  } else if (id == "beam") {
    each([&](float t, float part) {
      const float slow = 1 + 0.004f * std::sin(kTurn * 5.3f * t);
      float sum = 0;
      for (int i = 1; i <= 9; ++i) sum += std::sin(kTurn * 110 * slow * static_cast<float>(i) * t * (1 + 0.0007f * static_cast<float>(i % 3))) / static_cast<float>(i);
      a(dice.Noise(), 5000 + 1200 * std::sin(kTurn * 7 * t), 1.5f);
      return Soft(sum + 0.7f * a.band) * std::min({1.0f, t / 0.03f, (1 - part) * seconds / 0.05f});
    });
  } else if (id == "charge") {
    each([&](float, float part) {
      const float hz = 70 * std::exp2(3.2f * part * part);
      phase += kTurn * hz / kRate;
      a(dice.Noise(), hz * 12, 3);
      return (Soft(1.5f * (std::sin(phase) + 0.6f * std::sin(2.01f * phase) + 0.4f * std::sin(3.02f * phase))) * 0.6f + a.band * 0.6f) * part * part * std::min(1.0f, (1 - part) * 60);
    });
  } else {
    return s;
  }
  // (what is left at its end fades; none is louder than 0.9)
  const size_t last = std::min<size_t>(x.size(), 480);
  for (size_t i = 0; i < last; ++i) x[x.size() - 1 - i] *= static_cast<float>(i) / static_cast<float>(last);
  float most = 1e-6f;
  for (const float v : x) most = std::max(most, std::fabs(v));
  for (float& v : x) v *= 0.9f / most;
  s.data = std::move(x);
  return s;
}

}  // namespace moho::ui::sound
