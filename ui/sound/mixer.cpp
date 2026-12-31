#include "sound/mixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace moho::ui::sound {
namespace {
float Linear(float decibels) { return decibels <= -95.0f ? 0.0f : Power(10.0f, decibels / 20.0f); }
const int kEnvelopeFrames = 64;  // what the curves give is worked out this often, straight between
}  // namespace

float TimeCurves::Decibels(float attackMs, float releasingMs) const {
  float decibels = 0;
  for (const Curve& c : attack) decibels += c.At(attackMs);
  if (releasingMs >= 0)
    for (const Curve& c : release) decibels += c.At(releasingMs);
  return decibels;
}

void MemoryWave::Read(int64_t frame, int count, int16_t* out) {
  int64_t have = std::max<int64_t>(0, std::min<int64_t>(count, frames - frame));
  if (frame < 0) have = 0;
  if (have > 0) std::memcpy(out, samples.data() + frame * channels, static_cast<size_t>(have * channels) * sizeof(int16_t));
  if (have < count) std::memset(out + have * channels, 0, static_cast<size_t>((count - have) * channels) * sizeof(int16_t));
}

void MappedWave::Read(int64_t frame, int count, int16_t* out) {
  int64_t have = std::max<int64_t>(0, std::min<int64_t>(count, frames - frame));
  if (frame < 0) have = 0;
  if (have > 0) std::memcpy(out, bytes() + frame * channels * 2, static_cast<size_t>(have * channels) * sizeof(int16_t));
  if (have < count) std::memset(out + have * channels, 0, static_cast<size_t>((count - have) * channels) * sizeof(int16_t));
}

FileWave::FileWave(const std::string& hostPath, uint64_t offset) : offset_(offset) { file_ = std::fopen(hostPath.c_str(), "rb"); }
FileWave::~FileWave() {
  if (file_) std::fclose(file_);
}

void FileWave::Read(int64_t frame, int count, int16_t* out) {
  for (int done = 0; done < count;) {
    int64_t at = frame + done;
    if (!file_ || at < 0 || at >= frames) {
      std::memset(out + done * channels, 0, static_cast<size_t>((count - done) * channels) * sizeof(int16_t));
      return;
    }
    if (at < bufferFrame_ || at >= bufferFrame_ + bufferFrames_) {
      // Half a second from here on. (The file's samples are little-endian 16 bits, as ours.)
      int64_t want = std::min<int64_t>(rate / 2, frames - at);
      buffer_.resize(static_cast<size_t>(want * channels));
#ifdef _WIN32
      _fseeki64(file_, static_cast<long long>(offset_ + static_cast<uint64_t>(at) * channels * 2), SEEK_SET);
#else
      fseeko(file_, static_cast<off_t>(offset_ + static_cast<uint64_t>(at) * channels * 2), SEEK_SET);
#endif
      size_t got = std::fread(buffer_.data(), sizeof(int16_t) * channels, static_cast<size_t>(want), file_);
      if (got < static_cast<size_t>(want))
        std::memset(buffer_.data() + got * channels, 0, (static_cast<size_t>(want) - got) * channels * sizeof(int16_t));
      bufferFrame_ = at, bufferFrames_ = want;
    }
    int64_t n = std::min<int64_t>(count - done, bufferFrame_ + bufferFrames_ - at);
    std::memcpy(out + done * channels, buffer_.data() + (at - bufferFrame_) * channels, static_cast<size_t>(n * channels) * sizeof(int16_t));
    done += static_cast<int>(n);
  }
}

Mixer::Voice* Mixer::Find(int voice) {
  auto it = std::lower_bound(voices_.begin(), voices_.end(), voice, [](const Voice& v, int id) { return v.id < id; });
  return it != voices_.end() && it->id == voice ? &*it : nullptr;
}

template <typename Pred>
void Mixer::EraseIf(Pred pred) {
  auto keep = std::remove_if(voices_.begin(), voices_.end(), pred);
  if (keep == voices_.end()) return;
  gone_.fetch_add(static_cast<uint64_t>(voices_.end() - keep), std::memory_order_release);
  voices_.erase(keep, voices_.end());
}

int Mixer::Add(std::shared_ptr<WaveData> wave, float gain, float pitch, int loops, int category, int delayMs, int sound, int cue) {
  if (!wave || wave->frames <= 0 || wave->channels < 1) return 0;
  Voice v;
  v.wave = std::move(wave);
  v.gain = gain;
  v.step = static_cast<double>(v.wave->rate) / kRate * std::max(0.05f, pitch);
  v.loops = loops;
  v.category = category;
  v.cue = cue;
  v.delay = static_cast<int64_t>(delayMs) * kRate / 1000;
  std::lock_guard<std::mutex> lock(mutex_);
  v.id = nextId_++;
  v.sound = sound ? sound : v.id;
  voices_.push_back(std::move(v));
  return voices_.back().id;
}

void Mixer::Start(int voice) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (Voice* v = Find(voice)) v->started = true;
}

bool Mixer::Where(int voice, std::string* wave, double* seconds) {
  std::lock_guard<std::mutex> lock(mutex_);
  const Voice* v = Find(voice);
  if (!v || !v->wave || v->releasing >= 0 || v->fadeStep > 0) return false;
  *wave = v->wave->name, *seconds = v->position / v->wave->rate;
  return true;
}

void Mixer::SetWhere(int voice, double seconds) {
  std::lock_guard<std::mutex> lock(mutex_);
  Voice* v = Find(voice);
  if (!v || !v->wave || v->started || !(seconds >= 0) || seconds > 1e6) return;
  v->position = std::fmod(seconds * v->wave->rate, static_cast<double>(v->wave->frames));
  v->delay = 0;
}

void Mixer::SetTimeCurves(int voice, std::shared_ptr<const TimeCurves> curves) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (Voice* v = Find(voice)) {
    v->curves = std::move(curves);
    v->envelope = v->curves ? Linear(v->curves->Decibels(v->curves->attackFromMs, -1)) : 1.0f;
    v->envelopeLeft = 0;
  }
}

void Mixer::Stop(int voice, bool immediate) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    Voice* v = Find(voice);
    if (v && !immediate && v->curves && v->curves->releaseMs > 0 && v->started && v->delay <= 0) {
      if (v->releasing < 0) v->releasing = 0, v->envelopeLeft = 0;  // its release, by its curves
      return;
    }
  }
  FadeOut(voice, immediate ? 5.0f : 100.0f);
}

void Mixer::FadeOut(int voice, float ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  Voice* v = Find(voice);
  if (!v) return;
  if (!v->started || v->delay > 0) {
    EraseIf([voice](const Voice& one) { return one.id == voice; });  // it never sounded
    return;
  }
  v->fadeStep = std::max(v->fadeStep, 1.0f / (kRate * std::max(0.005f, ms / 1000.0f)));
}

void Mixer::FadeOutSound(int sound, float ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  const float step = 1.0f / (kRate * std::max(0.005f, ms / 1000.0f));
  EraseIf([sound](const Voice& v) { return v.sound == sound && (!v.started || v.delay > 0); });  // they never sounded
  for (Voice& v : voices_)
    if (v.sound == sound) v.fadeStep = std::max(v.fadeStep, step);
}

// What a voice's curves give `ahead` frames from now.
float Mixer::EnvelopeAt(const Voice& v, int64_t ahead) const {
  const float ms = 1000.0f / kRate;
  return Linear(v.curves->Decibels(v.curves->attackFromMs + static_cast<float>(v.sounded + ahead) * ms,
                                   v.releasing < 0 ? -1.0f : static_cast<float>(v.releasing + ahead) * ms));
}

void Mixer::StopAll() {
  std::lock_guard<std::mutex> lock(mutex_);
  for (Voice& v : voices_) v.fadeStep = 1.0f / (kRate * 0.005f);
  EraseIf([](const Voice& v) { return !v.started || v.delay > 0; });
  place_.Hush();
}

void Mixer::Place(int voice, float left, float right) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (Voice* v = Find(voice)) v->left = left, v->right = right;
}

void Mixer::PlaceAll(std::vector<Placing>* placings) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (Placing& p : *placings) {
    Voice* v = Find(p.voice);
    p.alive = v != nullptr;
    if (v) v->left = p.left, v->right = p.right, v->place.under = p.under;
  }
}

void Mixer::SetPlaceOn(bool on) {
  std::lock_guard<std::mutex> lock(mutex_);
  place_.SetOn(on);
}
void Mixer::SetRoom(const Room& room) {
  std::lock_guard<std::mutex> lock(mutex_);
  place_.SetRoom(room);
}
void Mixer::SetVoicePlace(int voice, const VoicePlace& place) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (Voice* v = Find(voice)) {
    if (!v->started) v->roomNow = place.room * (1 - 0.6f * place.under), v->underNow = place.under;  // (one that sounds already is brought there)
    v->world = true, v->place = place;
  }
}
void Mixer::HushPlace() {
  std::lock_guard<std::mutex> lock(mutex_);
  place_.Hush();
}
bool Mixer::PlaceActive() {
  std::lock_guard<std::mutex> lock(mutex_);
  return place_.Active();
}

void Mixer::ForgetEnded(std::map<int, std::vector<int>>* sounds) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = sounds->begin(); it != sounds->end();) {
    bool alive = false;
    for (int voice : it->second) alive = alive || Find(voice) != nullptr;
    it = alive ? std::next(it) : sounds->erase(it);
  }
}

bool Mixer::PlaceOf(int voice, float* left, float* right) {
  std::lock_guard<std::mutex> lock(mutex_);
  const Voice* v = Find(voice);
  if (!v) return false;
  *left = v->left, *right = v->right;
  return true;
}

bool Mixer::Alive(int voice) {
  std::lock_guard<std::mutex> lock(mutex_);
  return Find(voice) != nullptr;
}

bool Mixer::Ready(int voice) {
  std::lock_guard<std::mutex> lock(mutex_);
  const Voice* v = Find(voice);
  return !v || !v->wave || v->wave->Ready();
}

// (The voices lie in the order they were added and a sound's voices are added together, so a sound's number, its
// first voice's, never goes down along the list: a new number is a new sound.)
int Mixer::CountOf(int category, int* oldest, int* voices) {
  std::lock_guard<std::mutex> lock(mutex_);
  int n = 0, last = 0, count = 0;
  if (oldest) *oldest = 0;
  for (const Voice& v : voices_) {
    if (v.category != category || v.fadeStep > 0 || v.releasing >= 0) continue;
    ++count;
    if (v.sound == last) continue;
    last = v.sound;
    if (n++ == 0 && oldest) *oldest = v.sound;
  }
  if (voices) *voices = count;
  return n;
}

int Mixer::CountOfCue(int cue, bool quietest, int* goes) {
  std::lock_guard<std::mutex> lock(mutex_);
  int n = 0, last = 0;
  float least = 0;
  if (goes) *goes = 0;
  for (const Voice& v : voices_) {
    if (v.cue != cue || v.sound == last || !v.started || v.fadeStep > 0 || v.releasing >= 0) continue;
    last = v.sound;
    const float loud = v.gain * std::max(v.left, v.right);
    if (goes && (n == 0 || (quietest && loud < least))) *goes = v.sound, least = loud;
    ++n;
  }
  return n;
}

int Mixer::Voices() {
  std::lock_guard<std::mutex> lock(mutex_);
  return static_cast<int>(voices_.size());
}

std::string Mixer::Describe() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out;
  char line[160];
  for (const Voice& v : voices_) {
    size_t cat = static_cast<size_t>(v.category);
    float c = v.category >= 0 && cat < gains_.size() ? gains_[cat] : 1.0f;
    std::snprintf(line, sizeof line, "voice %d category %d own %.3f category's %.3f place %.3f %.3f loops %d at %.1f of %.1f s%s", v.id,
                  v.category, v.gain, c, v.left, v.right, v.loops, v.position / v.wave->rate, static_cast<double>(v.wave->frames) / v.wave->rate,
                  v.started ? "" : " (waiting)");
    out += line;
    if (v.curves) {  // what its curves by time give now, and how far into its release it is
      std::snprintf(line, sizeof line, " curves %.3f", v.envelope);
      out += line;
      if (v.releasing >= 0) {
        std::snprintf(line, sizeof line, " releasing %.0f of %.0f ms", static_cast<double>(v.releasing) * 1000.0 / kRate,
                      static_cast<double>(v.curves->releaseMs));
        out += line;
      }
    }
    out += "\n";
  }
  return out;
}

void Mixer::SetCategories(const std::vector<float>& gains, const std::vector<bool>& paused) {
  std::lock_guard<std::mutex> lock(mutex_);
  gains_ = gains;
  paused_ = paused;
}

void Mixer::Mix(int16_t* out, int frames) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!place_.Active()) MixPiece(out, frames);
  else
    for (int at = 0; at < frames; at += PlaceMixer::kMost) MixPiece(out + at * 2, std::min(int{PlaceMixer::kMost}, frames - at));
  const bool muted = muted_;
  if (!muted && heard_ >= 1) return;
  const float step = muted ? -100.0f / kRate : 100.0f / kRate;
  for (int i = 0; i < frames; ++i) {
    heard_ = std::max(0.0f, std::min(1.0f, heard_ + step));
    out[i * 2] = static_cast<int16_t>(out[i * 2] * heard_);
    out[i * 2 + 1] = static_cast<int16_t>(out[i * 2 + 1] * heard_);
  }
}

void Mixer::MixPiece(int16_t* out, int frames) {
  const bool place = place_.Active();
  if (place) place_.Begin(frames);
  sum_.assign(static_cast<size_t>(frames) * 2, 0.0f);
  for (Voice& v : voices_) {
    if (!v.started) continue;
    if (!v.wave->Ready()) {  // (its first part not in memory yet: it starts once it is, a frame or so later)
      if (v.fadeStep > 0 || v.releasing >= 0) v.wave.reset();  // stopped before it sounded
      continue;
    }
    size_t cat = static_cast<size_t>(v.category);
    if (v.category >= 0 && cat < paused_.size() && paused_[cat]) continue;
    float gain = v.gain * (v.category >= 0 && cat < gains_.size() ? gains_[cat] : 1.0f) / 32768.0f;
    int ch = v.wave->channels;
    int at = 0;
    if (v.delay > 0) {
      int64_t wait = std::min<int64_t>(v.delay, frames);
      v.delay -= wait;
      at = static_cast<int>(wait);
    }
    // (through the place's echo: worked out by itself, then handed over; one placed nowhere, a number that is none, not: it
    // would stay in the reverb)
    const bool apart = place && v.world && std::isfinite(v.left + v.right);
    const int from = at;
    if (apart) one_.assign(static_cast<size_t>(frames) * 2, 0.0f);
    float* const to = apart ? one_.data() : sum_.data();
    while (at < frames && v.wave) {
      // As many output frames as fit before the wave's end, from one read of the wave's frames.
      double left = static_cast<double>(v.wave->frames) - v.position;
      int n = static_cast<int>(std::min<double>(frames - at, std::ceil(left / v.step)));
      if (n <= 0) {
        if (v.loops == 0) {
          v.wave.reset();
          break;
        }
        if (v.loops > 0) --v.loops;
        v.position = 0;
        continue;
      }
      int64_t first = static_cast<int64_t>(v.position);
      int need = static_cast<int>(static_cast<int64_t>(v.position + v.step * (n - 1)) - first) + 2;
      piece_.resize(static_cast<size_t>(need * ch));
      v.wave->Read(first, need, piece_.data());
      for (int i = 0; i < n; ++i) {
        double p = v.position + v.step * i - static_cast<double>(first);
        int k = static_cast<int>(p);
        float f = static_cast<float>(p - k);
        const int16_t* s = piece_.data() + static_cast<size_t>(k) * ch;
        float l = s[0] + (s[ch] - s[0]) * f;
        float r = ch > 1 ? s[1] + (s[ch + 1] - s[1]) * f : l;
        float g = gain * v.fade;
        if (v.fadeStep > 0) {
          v.fade -= v.fadeStep;
          if (v.fade <= 0) {
            v.fade = 0;
            g = 0;
          }
        }
        if (v.curves) {
          if (v.envelopeLeft == 0) {
            v.envelopeStep = (EnvelopeAt(v, kEnvelopeFrames) - v.envelope) / kEnvelopeFrames;
            v.envelopeLeft = kEnvelopeFrames;
          }
          g *= v.envelope;
          v.envelope = std::max(0.0f, v.envelope + v.envelopeStep);
          --v.envelopeLeft;
          ++v.sounded;
          // (its release has run its length: it ends, over the few milliseconds of an immediate stop so that
          // nothing clicks, as a track without release curves of its own is still at full loudness then)
          if (v.releasing >= 0 && ++v.releasing >= static_cast<int64_t>(v.curves->releaseMs * kRate / 1000.0f) && v.fadeStep <= 0)
            v.fadeStep = 1.0f / (kRate * 0.005f);
        }
        to[static_cast<size_t>(at + i) * 2] += l * g * v.left;
        to[static_cast<size_t>(at + i) * 2 + 1] += r * g * v.right;
      }
      v.position += v.step * n;
      at += n;
      if ((v.fadeStep > 0 || v.releasing >= 0) && v.fade <= 0) {
        v.wave.reset();
        break;
      }
    }
    if (apart) place_.Add(one_.data(), from, at, v.place, &v.roomNow, &v.underNow);
  }
  if (place) place_.Finish(sum_.data(), frames);
  EraseIf([](const Voice& v) { return !v.wave; });
  // Many sounds at once can add up to more than the output holds (the game's files make its
  // Global category louder than recorded, and a loud select sound over the music goes over).
  // Cutting the tops off is heard as crackle, so the whole is turned down for that moment
  // instead: at once when a frame would go over, back up over a fifth of a second.
  const float kCeiling = 0.98f, kBack = 1.0f / (0.2f * kRate);
  for (int i = 0; i < frames; ++i) {
    float l = sum_[static_cast<size_t>(i) * 2], r = sum_[static_cast<size_t>(i) * 2 + 1];
    float top = std::max(std::fabs(l), std::fabs(r));
    if (top * limit_ > kCeiling) limit_ = kCeiling / top;
    else if (limit_ < 1.0f) limit_ = std::min(1.0f, limit_ + kBack);
    out[i * 2] = static_cast<int16_t>(l * limit_ * 32767.0f);
    out[i * 2 + 1] = static_cast<int16_t>(r * limit_ * 32767.0f);
  }
  framesMixed_ += frames;
}

}  // namespace moho::ui::sound
