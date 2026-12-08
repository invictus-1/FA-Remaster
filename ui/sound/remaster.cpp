#include "sound/remaster.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace moho::ui::sound {

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kRate = 48000;

float Linear(float decibels) { return std::pow(10.0f, decibels / 20); }

struct Filter {  // a biquad (the usual formulas of R. Bristow-Johnson)
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  float operator()(float x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return static_cast<float>(y);
  }
  void Set(double n0, double n1, double n2, double d0, double d1, double d2) { b0 = n0 / d0, b1 = n1 / d0, b2 = n2 / d0, a1 = d1 / d0, a2 = d2 / d0; }
};
Filter LowPass(float hz, float q = 0.707f) {
  const double w = 2 * kPi * hz / kRate, c = std::cos(w), a = std::sin(w) / (2 * q);
  Filter f;
  f.Set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + a, -2 * c, 1 - a);
  return f;
}
Filter HighPass(float hz, float q = 0.707f) {
  const double w = 2 * kPi * hz / kRate, c = std::cos(w), a = std::sin(w) / (2 * q);
  Filter f;
  f.Set((1 + c) / 2, -1 - c, (1 + c) / 2, 1 + a, -2 * c, 1 - a);
  return f;
}
Filter Bell(float hz, float q, float decibels) {
  const double w = 2 * kPi * hz / kRate, c = std::cos(w), a = std::sin(w) / (2 * q), g = std::pow(10.0, decibels / 40);
  Filter f;
  f.Set(1 + a * g, -2 * c, 1 - a * g, 1 + a / g, -2 * c, 1 - a / g);
  return f;
}
Filter Shelf(float hz, float decibels, bool high) {
  const double g = std::pow(10.0, decibels / 40), w = 2 * kPi * hz / kRate, c = high ? -std::cos(w) : std::cos(w), r = 2 * std::sqrt(g) * std::sin(w) / 2 * std::sqrt(2.0);
  const double s = high ? -1 : 1;
  Filter f;
  f.Set(g * ((g + 1) - (g - 1) * c + r), s * 2 * g * ((g - 1) - (g + 1) * c), g * ((g + 1) - (g - 1) * c - r),
        (g + 1) + (g - 1) * c + r, s * -2 * ((g - 1) + (g + 1) * c), (g + 1) + (g - 1) * c - r);
  return f;
}

struct Follower {  // how strong a signal is now
  float up, down, value = 0;
  Follower(float upMs, float downMs) : up(1 - std::exp(-1000.0f / (upMs * kRate))), down(1 - std::exp(-1000.0f / (downMs * kRate))) {}
  float operator()(float x) {
    x = std::fabs(x);
    return value += (x - value) * (x > value ? up : down);
  }
};

struct Noise {  // the same every time
  uint32_t seed = 0x6d2b79f5u;
  float operator()() {
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    return static_cast<float>(seed) * (2.0f / 4294967296.0f) - 1;
  }
};

float Peak(const std::vector<float>& v) {
  float most = 0;
  for (const float x : v) most = std::max(most, std::fabs(x));
  return most;
}

using Wave = std::vector<std::complex<double>>;
void Fourier(Wave& a, bool back) {  // (as many as a power of two)
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  Wave turn(n / 2);
  for (size_t i = 0; i < n / 2; ++i) turn[i] = std::polar(1.0, (back ? 2 : -2) * 3.14159265358979 * static_cast<double>(i) / static_cast<double>(n));
  for (size_t length = 2; length <= n; length <<= 1)
    for (size_t i = 0; i < n; i += length)
      for (size_t k = 0; k < length / 2; ++k) {
        const std::complex<double> u = a[i + k], v = a[i + k + length / 2] * turn[k * (n / length)];
        a[i + k] = u + v, a[i + k + length / 2] = u - v;
      }
  if (back)
    for (auto& v : a) v /= static_cast<double>(n);
}

struct Start {
  size_t at;
  float strong;  // the loudest just after it
};

// One ear's sound without its tail.
void Shape(std::vector<float>& x, const SoundChain& c) {
  const size_t n = x.size();
  const float peak = std::max(Peak(x), 1e-4f);
  if (c.clean > 0) {  // what is near the quietest tenth of it goes down
    const size_t piece = kRate / 100;
    std::vector<float> levels;
    for (size_t i = 0; i + piece <= n; i += piece) {
      float sum = 0;
      for (size_t k = i; k < i + piece; ++k) sum += x[k] * x[k];
      if (const float rms = std::sqrt(sum / static_cast<float>(piece)); rms > 1e-5f) levels.push_back(rms);
    }
    if (levels.size() > 4) {
      std::nth_element(levels.begin(), levels.begin() + static_cast<long>(levels.size() / 10), levels.end());
      const float floor = std::min(levels[levels.size() / 10] * 2, peak * 0.03f);
      Follower level(2, 60);
      for (float& s : x) {
        const float now = level(s) / std::max(floor, 1e-6f);
        if (now < 1) s *= std::pow(std::max(now, 0.05f), c.clean * 1.5f);
      }
    }
  }
  if (c.low != 0 || c.middle != 0 || c.bite != 0 || c.high != 0) {
    Filter low = Shelf(c.lowHz, c.low, false), middle = Bell(c.middleHz, 0.8f, c.middle), bite = Bell(c.biteHz, 0.8f, c.bite), high = Shelf(c.highHz, c.high, true);
    for (float& s : x) s = high(bite(middle(low(s))));
  }
  if (c.warmth > 0) {
    const float by = (1 + 4 * c.warmth) / std::max(Peak(x), 1e-4f), top = peak / std::tanh(1 + 4 * c.warmth);
    for (float& s : x) s = std::tanh(s * by) * top;
  }
  // The starts in it: where it grows suddenly
  std::vector<Start> starts;
  {
    Follower quick(0.3f, 25), slow(18, 120);
    size_t free = 0;
    for (size_t i = 0; i < n; ++i) {
      const float q = quick(x[i]), s = slow(x[i]);
      if (i < free || q < peak * 0.25f || q < 2.5f * s) continue;
      float most = 0;
      for (size_t k = i; k < std::min(n, i + kRate / 25); ++k) most = std::max(most, std::fabs(x[k]));
      starts.push_back({i - std::min(i, static_cast<size_t>(kRate / 1000)), most});
      free = i + kRate / 8;
    }
  }
  if (c.tight > 0 && !starts.empty()) {
    size_t next = 0;
    for (size_t i = starts[0].at; i < n; ++i) {
      if (next + 1 < starts.size() && i >= starts[next + 1].at) ++next;
      const float t = static_cast<float>(i - starts[next].at) / kRate;
      x[i] *= std::exp(-std::max(0.0f, t - 0.03f) * c.tight * 9);
    }
  }
  if (c.air > 0) {  // noise over what the recording holds, falling as the top of it does and going sooner
    Filter band = HighPass(3000), band2 = LowPass(8000), top = HighPass(9000), slope = LowPass(11000, 0.5f);
    Follower level(0.5f, 15), longer(40, 200);
    Noise noise;
    for (size_t i = 0; i < n; ++i) {
      const float now = level(band2(band(x[i]))), most = std::max(longer(now), 1e-5f);
      x[i] += slope(top(noise())) * now * std::clamp(now / most, 0.35f, 2.0f) * c.air * 2.2f;
    }
  }
  if (c.crack > 0) {
    const float longer = std::clamp(c.crackLength, 0.2f, 5.0f);
    std::vector<float> more(n, 1.0f);  // the first moments louder than the rest
    Noise noise;
    for (const Start& s : starts) {
      for (size_t k = s.at; k < std::min(n, s.at + kRate / 2); ++k) {
        const float t = static_cast<float>(k - s.at) / kRate;
        more[k] = std::max(more[k], 1 + c.crack * (1.3f * std::exp(-t / (0.012f * longer)) + 0.9f * std::exp(-t / (0.07f * longer))));
      }
    }
    for (size_t i = 0; i < n; ++i) x[i] *= more[i];
    for (const Start& s : starts) {  // and a snap of its own
      Filter high = HighPass(1200), dull = LowPass(12000);
      for (size_t k = s.at; k < std::min(n, s.at + kRate / 10); ++k) {
        const float t = static_cast<float>(k - s.at) / kRate;
        x[k] += dull(high(noise())) * s.strong * c.crack * (1.5f * std::exp(-t / (0.0015f * longer)) + 0.35f * std::exp(-t / (0.014f * longer))) * std::min(1.0f, t / 0.0002f);
      }
    }
  }
  if (c.weight > 0)
    for (const Start& s : starts) {  // from above down to its own depth
      float phase = 0;
      const float length = 9 / c.weightHz;  // (deeper: longer)
      const size_t end = std::min(n, s.at + static_cast<size_t>(kRate * length * 5));
      for (size_t k = s.at; k < end; ++k) {
        const float t = static_cast<float>(k - s.at) / kRate;
        phase += 2 * kPi * c.weightHz * (1 + 2.0f * std::exp(-t / 0.025f)) / kRate;
        x[k] += std::sin(phase) * s.strong * c.weight * 2.6f * std::exp(-t / length) * std::min(1.0f, static_cast<float>(end - k) / (kRate * 0.02f));
      }
    }
}

// The land's answer: a few separate echoes, and behind them many that grow darker. Another one for each ear.
std::vector<float> Tail(const std::vector<float>& x, size_t length, const SoundChain& c, int ear) {
  const float seconds = std::max(0.1f, c.tailSeconds);
  const size_t answer = static_cast<size_t>(kRate * seconds);
  size_t n = 1;
  while (n < x.size() + answer) n <<= 1;
  Wave a(n), b(n);
  for (size_t i = 0; i < x.size(); ++i) a[i] = x[i];
  Noise noise;
  noise.seed += static_cast<uint32_t>(ear) * 7919u;
  float dark = 0, darker = 0, sum = 0;
  for (size_t i = 0; i < answer; ++i) {
    const float t = static_cast<float>(i) / kRate, part = t / seconds;
    const float open = 1 - std::exp(-2 * kPi * (300 + 5500 * std::exp(-5 * part)) * std::exp2((c.tailTone - 0.5f) * 3.2f) / kRate);
    dark += (noise() - dark) * open, darker += (dark - darker) * open;
    const float v = darker / std::sqrt(open) * std::exp(-6.9f * part) * std::min(1.0f, t / (0.06f * seconds));
    b[i] = v, sum += v * v;
  }
  const float by = 0.5f / std::sqrt(std::max(sum, 1e-9f));
  for (size_t i = 0; i < answer; ++i) b[i] *= by;
  const float places[2][4] = {{0.052f, 0.094f, 0.171f, 0.262f}, {0.061f, 0.083f, 0.187f, 0.243f}};
  for (int e = 0; e < 4; ++e) {  // (each a soft bump some samples wide: an echo is duller than the sound)
    const int wide = 6 + 8 * e;
    for (int k = -wide; k <= wide; ++k) {
      const int64_t at = static_cast<int64_t>(places[ear][e] * seconds * kRate) + k;
      if (at >= 0 && at < static_cast<int64_t>(answer)) b[static_cast<size_t>(at)] += 0.30 * std::pow(0.7, e) * (0.5 + 0.5 * std::cos(kPi * static_cast<float>(k) / static_cast<float>(wide + 1))) / (wide + 1);
    }
  }
  Fourier(a, false), Fourier(b, false);
  for (size_t i = 0; i < n; ++i) a[i] *= b[i];
  Fourier(a, true);
  std::vector<float> out(length);
  Filter thin = HighPass(35);
  for (size_t i = 0; i < std::min(length, n); ++i) out[i] = thin(static_cast<float>(a[i].real()));
  return out;
}

int64_t Frames(float seconds) { return static_cast<int64_t>(std::max(0.0f, seconds) * kRate); }

// At another speed (`step` of its frames for each new one), by a windowed sinc; get(i): its samples, channels interleaved.
template <class Get>
std::vector<float> Resampled(const Get& get, int channels, int64_t frames, double step) {
  const int64_t length = std::max<int64_t>(1, static_cast<int64_t>(static_cast<double>(frames) / step + 1e-6));
  std::vector<float> out(static_cast<size_t>(length * channels));
  if (step == 1) {
    for (size_t i = 0; i < out.size(); ++i) out[i] = get(static_cast<int64_t>(i));
    return out;
  }
  constexpr int kHalf = 16;
  const double cut = std::min(1.0, 1 / step);  // (faster: what the new rate cannot hold goes)
  for (int64_t i = 0; i < length; ++i) {
    const double at = static_cast<double>(i) * step;
    const int64_t first = static_cast<int64_t>(std::floor(at)) - kHalf + 1;
    double weights[2 * kHalf];
    for (int k = 0; k < 2 * kHalf; ++k) {
      const double d = at - static_cast<double>(first + k), p = 3.14159265358979 * d;
      const double sinc = std::fabs(d) < 1e-9 ? cut : std::sin(p * cut) / p;
      weights[k] = sinc * (0.5 + 0.5 * std::cos(p / kHalf));
    }
    for (int c = 0; c < channels; ++c) {
      double sum = 0;
      for (int k = 0; k < 2 * kHalf; ++k)
        if (const int64_t f = first + k; f >= 0 && f < frames) sum += weights[k] * get(f * channels + c);
      out[static_cast<size_t>(i * channels + c)] = static_cast<float>(sum);
    }
  }
  return out;
}
void Pitch(Samples& s, float semitones) {
  if (semitones != 0) s.data = Resampled([&s](int64_t i) { return s.data[static_cast<size_t>(i)]; }, s.channels, s.frames(), std::exp2(static_cast<double>(std::clamp(semitones, -36.0f, 36.0f)) / 12));
}
void Fade(Samples& s, float in, float out) {
  const int64_t n = s.frames(), first = std::min(n, Frames(in)), last = std::min(n, Frames(out));
  for (int64_t i = 0; i < n; ++i) {
    float by = 1;
    if (i < first) by *= static_cast<float>(i) / static_cast<float>(first);
    if (n - 1 - i < last) by *= static_cast<float>(n - 1 - i) / static_cast<float>(last);
    if (by < 1)
      for (int c = 0; c < s.channels; ++c) s.data[static_cast<size_t>(i * s.channels + c)] *= by * by * (3 - 2 * by);
  }
}

// A layer by its own values, but for its loudness.
Samples LayerSound(const SoundLayer& l, const LayerSource& source) {
  Samples s;
  const bool made = l.from.compare(0, 5, "made:") == 0;
  const float speed = std::exp2(std::clamp(l.pitch, -36.0f, 36.0f) / 12);
  if (made) {
    float seconds = l.length;
    for (const MadeSound& m : MadeSounds())
      if (seconds <= 0 && l.from.compare(5, std::string::npos, m.id) == 0) seconds = m.seconds;
    s = MakeSound(l.from.substr(5), std::min(seconds, 30.0f) * speed + std::max(0.0f, l.skip));
  } else if (const std::shared_ptr<const Samples> there = source ? source(l.from) : nullptr) {
    s = *there;
  }
  if (s.data.empty()) return s;
  const int64_t from = std::min(s.frames(), Frames(l.skip));
  s.data.erase(s.data.begin(), s.data.begin() + static_cast<std::ptrdiff_t>(from * s.channels));
  if (s.data.empty()) return s;
  Pitch(s, l.pitch);
  float out = l.fadeOut;
  if (l.length > 0 && s.frames() > Frames(l.length)) s.data.resize(static_cast<size_t>(std::max<int64_t>(1, Frames(l.length)) * s.channels)), out = std::max(out, 0.005f);
  Fade(s, std::max(l.fadeIn, l.skip > 0 ? 0.002f : 0), out);
  for (int c = 0; c < s.channels; ++c) {
    Filter low[2] = {HighPass(std::max(l.lowCut, 10.0f)), HighPass(std::max(l.lowCut, 10.0f))}, high[2] = {LowPass(std::min(l.highCut, 22000.0f)), LowPass(std::min(l.highCut, 22000.0f))};
    for (size_t i = static_cast<size_t>(c); i < s.data.size(); i += static_cast<size_t>(s.channels)) {
      if (l.lowCut > 20) s.data[i] = low[1](low[0](s.data[i]));
      if (l.highCut < 20000) s.data[i] = high[1](high[0](s.data[i]));
    }
  }
  return s;
}

}  // namespace

Samples Plain(const int16_t* data, int channels, int rate, int64_t frames) {
  Samples s;
  s.channels = channels;
  s.data = Resampled([data](int64_t i) { return static_cast<float>(data[i]) / 32768; }, channels, frames, static_cast<double>(rate) / kRate);
  return s;
}

Samples AtOurRate(const std::vector<float>& data, int channels, int rate) {
  Samples s;
  s.channels = channels;
  s.data = Resampled([&data](int64_t i) { return data[static_cast<size_t>(i)]; }, channels, static_cast<int64_t>(data.size()) / channels, static_cast<double>(rate) / kRate);
  return s;
}

bool SoundChain::Any() const {
  SoundChain none;  // (what only says how another step is done)
  none.lowHz = lowHz, none.middleHz = middleHz, none.biteHz = biteHz, none.highHz = highHz, none.crackLength = crackLength;
  none.weightHz = weightHz, none.tailSeconds = tailSeconds, none.tailTone = tailTone;
  return !(*this == none);
}
bool SoundRecipe::Any() const {
  return chain.Any() || std::any_of(layers.begin(), layers.end(), [](const SoundLayer& l) { return l.on; });
}

Samples Remaster(const Samples& plain, const SoundRecipe& recipe, bool loops, const LayerSource& source) {
  if (!recipe.Any() || plain.data.empty()) return plain;
  const SoundChain& chain = recipe.chain;
  Samples cut;  // the recording, cut and at its new pitch
  const Samples* first = &plain;
  if (chain.pitch != 0 || (!loops && (chain.cutStart > 0 || chain.cutEnd > 0 || chain.fadeOut > 0))) {
    const int64_t all = plain.frames(), from = loops ? 0 : std::min(all - 1, Frames(chain.cutStart)), to = loops ? all : std::max(from + 1, all - Frames(chain.cutEnd));
    cut.channels = plain.channels;
    cut.data.assign(plain.data.begin() + static_cast<std::ptrdiff_t>(from * plain.channels), plain.data.begin() + static_cast<std::ptrdiff_t>(to * plain.channels));
    Pitch(cut, chain.pitch);
    if (!loops) Fade(cut, chain.cutStart > 0 ? 0.002f : 0, std::max(chain.fadeOut, chain.cutEnd > 0 ? 0.005f : 0));
    first = &cut;
  }
  const size_t n = static_cast<size_t>(first->frames()), in = static_cast<size_t>(first->channels);
  const float loud = Loudness(plain), strong = Peak(plain.data);
  struct Ready {
    Samples sound;
    size_t at;
  };
  std::vector<Ready> layers;
  size_t whole = n;  // how long with its layers
  bool wide = in > 1;
  for (const SoundLayer& l : recipe.layers) {
    if (!l.on) continue;
    Ready x{LayerSound(l, source), static_cast<size_t>(Frames(l.at))};
    if (x.sound.data.empty()) continue;
    // As loud as the original and then its own level, but never a peak of four times the original's
    float by = Linear(std::clamp(loud - Loudness(x.sound), -60.0f, 60.0f));
    by = std::min(by, 4 * strong / std::max(Peak(x.sound.data), 1e-6f)) * Linear(l.level);
    for (float& s : x.sound.data) s *= by;
    whole = std::max(whole, x.at + static_cast<size_t>(x.sound.frames()));
    wide = wide || x.sound.channels > 1;
    layers.push_back(std::move(x));
  }
  // (a loop: its last time round is kept, with the ends of those before in it)
  const size_t behind = (loops ? whole : 0) + (chain.tail > 0 ? static_cast<size_t>(Frames(chain.tailSeconds)) : 0);
  const size_t turns = loops ? 2 + behind / n : 1, length = loops ? n * turns : whole;
  std::vector<std::vector<float>> ears(std::min<size_t>(in, 2), std::vector<float>(loops ? length : n));
  for (size_t e = 0; e < ears.size(); ++e) {
    for (size_t i = 0; i < ears[e].size(); ++i) ears[e][i] = first->data[(i % n) * in + e];
    if (chain.Any()) Shape(ears[e], chain);
    ears[e].resize(length);
  }
  if (ears.size() == 1 && (wide || chain.tail > 0)) ears.push_back(ears[0]);
  for (const Ready& x : layers)
    for (size_t turn = 0; turn < turns; ++turn)
      for (size_t e = 0; e < ears.size(); ++e) {
        const size_t many = static_cast<size_t>(x.sound.channels), from = turn * (loops ? n : 0) + x.at;
        for (size_t i = 0; i < static_cast<size_t>(x.sound.frames()) && from + i < length; ++i) ears[e][from + i] += x.sound.data[i * many + std::min(e, many - 1)];
      }
  if (chain.tail > 0) {
    const size_t to = loops ? length : length + static_cast<size_t>(Frames(chain.tailSeconds));
    for (int e = 0; e < 2; ++e) {
      std::vector<float>& ear = ears[static_cast<size_t>(e)];
      const std::vector<float> tail = Tail(ear, to, chain, e);
      ear.resize(to);
      for (size_t i = 0; i < to; ++i) ear[i] += tail[i] * chain.tail * 1.5f;
    }
  }
  const size_t from = n * (turns - 1);
  Samples out;
  out.channels = static_cast<int>(ears.size());
  out.data.resize((ears[0].size() - from) * ears.size());
  for (size_t e = 0; e < ears.size(); ++e)
    for (size_t i = from; i < ears[e].size(); ++i) out.data[(i - from) * ears.size() + e] = ears[e][i];
  // As loud as the original; a peak more than 12 decibels over the original's is held down
  const float most = std::max(strong, 1e-4f) * Linear(12 + std::max(0.0f, chain.louder));
  const float by = Linear(std::clamp(loud + chain.louder - Loudness(out), -40.0f, 40.0f));
  for (float& s : out.data) {
    s *= by;
    const float a = std::fabs(s) / most;
    if (a > 0.7f) s = std::copysign(most * (0.7f + 0.3f * std::tanh((a - 0.7f) / 0.3f)), s);
  }
  if (const float peak = Peak(out.data); peak > 0.97f) {
    out.gain = peak / 0.97f;
    for (float& s : out.data) s /= out.gain;
  }
  return out;
}

float Loudness(const Samples& s) {
  const size_t n = static_cast<size_t>(s.frames()), piece = kRate / 10;
  std::vector<double> pieces(n / piece + 1);
  for (int c = 0; c < s.channels; ++c) {
    Filter shelf, cut;  // (its filter at 48,000: the numbers are the recommendation's)
    shelf.Set(1.53512485958697, -2.69169618940638, 1.19839281085285, 1, -1.69065929318241, 0.73248077421585);
    cut.Set(1, -2, 1, 1, -1.99004745483398, 0.99007225036621);
    for (size_t i = 0; i < n; ++i) {
      const float y = cut(shelf(s.data[i * static_cast<size_t>(s.channels) + static_cast<size_t>(c)]));
      pieces[i / piece] += static_cast<double>(y) * y / s.channels;  // (a mono sound comes out of both ears)
    }
  }
  double most = 0;
  for (size_t i = 0; i < pieces.size(); ++i) {
    double sum = 0;
    for (size_t k = i; k < std::min(i + 4, pieces.size()); ++k) sum += pieces[k];
    most = std::max(most, sum);
  }
  return static_cast<float>(10 * std::log10(std::max(most / (4.0 * static_cast<double>(piece)), 1e-12))) + 20 * std::log10(std::max(s.gain, 1e-6f));
}

std::vector<float> Bands(const Samples& s, int bands) {
  constexpr size_t kSize = 4096;
  std::vector<double> power(kSize / 2);
  Wave a(kSize);
  const size_t n = static_cast<size_t>(s.frames());
  for (size_t at = 0; at < std::max<size_t>(n, 1); at += kSize / 2) {
    for (size_t i = 0; i < kSize; ++i) {
      float x = 0;
      if (at + i < n)
        for (int c = 0; c < s.channels; ++c) x += s.data[(at + i) * static_cast<size_t>(s.channels) + static_cast<size_t>(c)] / static_cast<float>(s.channels);
      a[i] = x * s.gain * (0.5f - 0.5f * std::cos(2 * kPi * static_cast<float>(i) / kSize));
    }
    Fourier(a, false);
    for (size_t i = 0; i < kSize / 2; ++i) power[i] += std::norm(a[i]);
  }
  std::vector<float> out(static_cast<size_t>(bands));
  for (int b = 0; b < bands; ++b) {
    const double from = 30 * std::pow(20000.0 / 30, static_cast<double>(b) / bands), to = 30 * std::pow(20000.0 / 30, (b + 1.0) / bands);
    const size_t lo = std::max<size_t>(1, static_cast<size_t>(from * kSize / kRate)), hi = std::max(lo + 1, static_cast<size_t>(to * kSize / kRate));
    double sum = 0;
    for (size_t i = lo; i < std::min(hi, kSize / 2); ++i) sum += power[i];
    out[static_cast<size_t>(b)] = static_cast<float>(10 * std::log10(sum / 47 / (kSize * 0.375 * kSize / 4) + 1e-12));
  }
  return out;
}

}  // namespace moho::ui::sound
