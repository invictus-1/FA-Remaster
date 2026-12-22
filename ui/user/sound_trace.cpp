#include "user/sound_trace.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>

#include "core/log.h"
#include "core/vfs.h"
#include "sound/sound_system.h"
#include "sound/xact.h"

namespace moho::ui::sound {
namespace {
// What of a call each kind holds: its two texts, and how many of its numbers.
bool HasTexts(int kind) {
  return kind == SoundCall::Play || kind == SoundCall::PlayAt || kind == SoundCall::SetLoop || kind == SoundCall::Volume || kind == SoundCall::Pause ||
         kind == SoundCall::Language;
}
size_t Floats(int kind) {
  switch (kind) {
    case SoundCall::Update: case SoundCall::Volume: return 1;
    case SoundCall::Listener: return 10;
    case SoundCall::PlayAt: case SoundCall::SetLoop: case SoundCall::MoveLoop: return 3;
    default: return 0;
  }
}
void Text(std::FILE* f, const std::string& s) {
  const uint8_t n = static_cast<uint8_t>(std::min<size_t>(s.size(), 255));
  std::fwrite(&n, 1, 1, f);
  std::fwrite(s.data(), 1, n, f);
}
bool Text(std::FILE* f, std::string* s) {
  uint8_t n = 0;
  if (std::fread(&n, 1, 1, f) != 1) return false;
  s->resize(n);
  return std::fread(s->data(), 1, n, f) == n;
}
struct Hash {  // (FNV-1a)
  uint64_t h = 14695981039346656037ull;
  void Add(const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
};
}  // namespace

const char* SoundCallName(int kind) {
  static const char* const names[SoundCall::kKinds] = {"Play", "Duck", "Update", "Start", "Stop", "StopAll", "Volume", "Pause", "ResumeAll", "Listener", "PlayAt", "SetLoop", "MoveLoop", "StopWorld", "WorldEnabled", "Language"};
  return kind >= 0 && kind < SoundCall::kKinds ? names[kind] : "?";
}

void WriteCall(std::FILE* f, const SoundCall& c) {
  std::fwrite(&c.kind, 1, 1, f);
  std::fwrite(&c.number, 4, 1, f);
  const uint8_t flag = static_cast<uint8_t>(c.flag);
  std::fwrite(&flag, 1, 1, f);
  if (HasTexts(c.kind)) Text(f, c.a), Text(f, c.b);
  if (const size_t n = Floats(c.kind)) std::fwrite(c.f.data(), sizeof(float), n, f);
}

bool ReadCalls(const std::string& file, std::vector<SoundCall>* out) {
  std::FILE* f = std::fopen(file.c_str(), "rb");
  if (!f) return false;
  std::setvbuf(f, nullptr, _IOFBF, 1 << 20);
  for (;;) {
    SoundCall c;
    uint8_t flag = 0;
    if (std::fread(&c.kind, 1, 1, f) != 1 || c.kind >= SoundCall::kKinds || std::fread(&c.number, 4, 1, f) != 1 || std::fread(&flag, 1, 1, f) != 1) break;
    c.flag = flag;
    if (HasTexts(c.kind) && (!Text(f, &c.a) || !Text(f, &c.b))) break;
    if (const size_t n = Floats(c.kind); n && std::fread(c.f.data(), sizeof(float), n, f) != n) break;
    out->push_back(std::move(c));
  }
  std::fclose(f);
  return true;
}

std::vector<SoundCall> RandomCalls(const Vfs* vfs, uint32_t seed, int frames) {
  uint32_t state = seed * 2654435761u + 1;
  auto next = [&state](uint32_t n) {
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return n ? state % n : 0u;
  };
  auto real = [&next](float from, float to) { return from + (to - from) * static_cast<float>(next(10001)) / 10000.0f; };
  // every cue of the game's banks, in order
  std::vector<std::pair<std::string, std::string>> cues;
  const bool voices = seed >= 100;
  for (const std::string& path : vfs->FindFiles("/sounds", "*.xsb")) {
    const size_t slash = path.find_last_of('/');
    const std::string folder = Vfs::Normalize(path.substr(0, slash));
    if (folder != Vfs::Normalize("/sounds") && !(voices && folder == Vfs::Normalize("/sounds/voice/us"))) continue;
    auto data = vfs->ReadFile(path);
    SoundBankInfo info;
    std::string error;
    if (!data || !ParseSoundBank(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &info, &error)) continue;
    const std::string bank = path.substr(slash + 1, path.size() - slash - 5);
    for (const auto& [name, cue] : info.cues) cues.emplace_back(bank, name);
  }
  std::vector<SoundCall> out;
  if (cues.empty()) return out;
  std::vector<std::string> categories;
  if (auto data = vfs->ReadFile("/sounds/supcom.xgs")) {
    std::vector<Category> all;
    ParseGlobalSettings(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &all);
    for (const Category& c : all) categories.push_back(c.name);
  }
  // (few cues at a time, so that their categories fill up and the oldest is pushed out)
  std::vector<size_t> few(24);
  for (size_t& i : few) i = next(static_cast<uint32_t>(cues.size()));
  int32_t given = 0;  // (as the recording counts them: PlayCalls takes them by this number)
  float eye[3] = {256, 90, 256}, focus[3] = {256, 20, 230};
  auto place = [&](SoundCall* c) { c->f[0] = focus[0] + real(-90, 90), c->f[1] = real(0, 40), c->f[2] = focus[2] + real(-90, 90); };
  auto cue = [&](SoundCall* c) {
    const auto& [bank, name] = cues[few[next(static_cast<uint32_t>(few.size()))]];
    c->a = bank, c->b = name;
  };
  for (int frame = 0; frame < frames; ++frame) {
    if (next(20) == 0) few[next(static_cast<uint32_t>(few.size()))] = next(static_cast<uint32_t>(cues.size()));
    if (next(40) == 0) focus[0] += real(-60, 60), focus[2] += real(-60, 60), eye[0] = focus[0], eye[1] = real(20, 260), eye[2] = focus[2] + real(0, 80);
    SoundCall l;
    l.kind = SoundCall::Listener;
    for (size_t i = 0; i < 3; ++i) l.f[i] = eye[i], l.f[3 + i] = focus[i];
    l.f[6] = 1, l.f[9] = eye[1] * 1.6f;
    out.push_back(l);
    if (voices && frame % 37 == 36) {  // (there and back: the voices' banks are let go of each time)
      SoundCall c;
      c.kind = SoundCall::Language, c.a = frame % 74 == 36 ? "none" : "us";
      out.push_back(c);
    }
    for (uint32_t n = next(frame % 4 == 0 ? 60 : 6); n > 0; --n) {
      SoundCall c;
      const uint32_t what = next(1000);
      if (what < 420) c.kind = SoundCall::PlayAt, cue(&c), place(&c);
      else if (what < 500) c.kind = SoundCall::Play, c.flag = next(6) == 0, cue(&c), c.number = ++given;
      else if (what < 620) c.kind = SoundCall::SetLoop, c.number = static_cast<int32_t>(next(80)), cue(&c), place(&c);
      else if (what < 660) c.kind = SoundCall::SetLoop, c.number = static_cast<int32_t>(next(80)), place(&c);  // (ended)
      else if (what < 860) c.kind = SoundCall::MoveLoop, c.number = static_cast<int32_t>(next(90)), place(&c);
      else if (what < 950) c.kind = SoundCall::Stop, c.number = static_cast<int32_t>(next(static_cast<uint32_t>(given) + 2)), c.flag = next(2);
      else if (what < 965) c.kind = SoundCall::Start, c.number = static_cast<int32_t>(next(static_cast<uint32_t>(given) + 2));
      else if (what < 975) c.kind = SoundCall::Duck, c.number = static_cast<int32_t>(next(static_cast<uint32_t>(given) + 2));
      else if (what < 985 && !categories.empty()) c.kind = SoundCall::Volume, c.a = categories[next(static_cast<uint32_t>(categories.size()))], c.f[0] = real(0, 1.2f);
      else if (what < 994 && !categories.empty()) c.kind = SoundCall::Pause, c.a = categories[next(static_cast<uint32_t>(categories.size()))], c.flag = next(3) == 0;
      else if (what < 996) c.kind = SoundCall::ResumeAll;
      else if (what < 998) c.kind = SoundCall::WorldEnabled, c.number = next(3) != 0;
      else if (next(4) == 0) c.kind = next(2) ? SoundCall::StopAll : SoundCall::StopWorld;
      else continue;
      out.push_back(std::move(c));
    }
    SoundCall u;
    u.kind = SoundCall::Update;
    u.f[0] = real(0.002f, 0.06f);
    out.push_back(u);
  }
  return out;
}

TraceResult PlayCalls(const Vfs* vfs, const std::vector<SoundCall>& calls, const TraceWay& way) {
  using Clock = std::chrono::steady_clock;
  TraceResult r;
  SoundSystem s(vfs);
  if (way.ground) s.SetGround(way.ground), s.SetPlace(true);
  std::FILE* out = way.file.empty() ? nullptr : std::fopen(way.file.c_str(), "ab");
  double at = 0;  // seconds played
  std::map<int32_t, int> handles;  // the list's numbers, as given here
  auto handle = [&handles](int32_t n) {
    auto it = handles.find(n);
    return it == handles.end() ? -1 : it->second;
  };
  Hash hash;
  std::vector<int16_t> mixed;
  double frameMs = 0;
  for (size_t i = 0; i < calls.size();) {
    const int kind = calls[i].kind;
    size_t end = i + 1;
    while (kind != SoundCall::Update && end < calls.size() && calls[end].kind == kind) ++end;
    // (moves one after the other by rising entity go in one batch, as a beat's do; the others by themselves)
    std::vector<std::vector<SoundSystem::LoopMove>> batches;
    if (kind == SoundCall::MoveLoop)
      for (size_t k = i; k < end; ++k) {
        const uint32_t entity = static_cast<uint32_t>(calls[k].number);
        if (batches.empty() || batches.back().back().entity >= entity) batches.emplace_back();
        batches.back().push_back({entity, {calls[k].f[0], calls[k].f[1], calls[k].f[2]}});
      }
    const auto t0 = Clock::now();
    for (const auto& batch : batches) s.MoveLoops(batch);
    for (size_t k = i; k < end; ++k) {
      const SoundCall& c = calls[k];
      int answer = 0;
      switch (kind) {
        case SoundCall::Play: answer = handles[c.number] = s.Play(c.a, c.b, c.flag != 0); break;
        case SoundCall::Duck: s.Duck(std::max(0, handle(c.number))); break;
        case SoundCall::Update: s.Update(c.f[0]); break;
        case SoundCall::Start: s.Start(handle(c.number)); break;
        case SoundCall::Stop: s.Stop(handle(c.number), c.flag != 0); answer = s.Playing(handle(c.number)); break;
        case SoundCall::StopAll: s.StopAll(); break;
        case SoundCall::Volume: answer = s.SetVolume(c.a, c.f[0]); break;
        case SoundCall::Pause: answer = s.Pause(c.a, c.flag != 0); break;
        case SoundCall::ResumeAll: answer = s.ResumeAll(); break;
        case SoundCall::Listener: s.SetListener(&c.f[0], &c.f[3], &c.f[6], c.f[9]); break;
        case SoundCall::PlayAt: answer = s.PlayAt(c.a, c.b, &c.f[0]); break;
        case SoundCall::SetLoop: s.SetLoop(static_cast<uint32_t>(c.number), c.a, c.b, &c.f[0]); break;
        case SoundCall::MoveLoop: break;  // (above)
        case SoundCall::StopWorld: s.StopWorld(); break;
        case SoundCall::Language: s.SetLanguage(c.a); break;
        case SoundCall::WorldEnabled: s.SetWorldEnabled(c.number != 0); break;
        default: break;
      }
      hash.Add(&answer, sizeof answer);
    }
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    const size_t of = static_cast<size_t>(kind);
    r.ms[of] += ms, r.count[of] += static_cast<int>(end - i), r.calls += static_cast<int>(end - i);
    frameMs += ms;
    i = end;
    if (kind != SoundCall::Update) continue;
    ++r.frames;
    r.longestFrameMs = std::max(r.longestFrameMs, frameMs), frameMs = 0;
    const int voices = s.mixer().Voices();
    r.mostVoices = std::max(r.mostVoices, voices), r.voicesSum += voices;
    const int frames = std::min(int{Mixer::kRate}, std::max(1, static_cast<int>(calls[end - 1].f[0] * Mixer::kRate)));
    mixed.resize(static_cast<size_t>(frames) * 2);
    const auto tm = Clock::now();
    s.mixer().Mix(mixed.data(), frames);
    r.mixMs += std::chrono::duration<double, std::milli>(Clock::now() - tm).count();
    hash.Add(mixed.data(), mixed.size() * sizeof(int16_t));
    if (out && at >= way.fromSeconds && at < way.fromSeconds + way.seconds) std::fwrite(mixed.data(), sizeof(int16_t), mixed.size(), out);
    at += static_cast<double>(frames) / Mixer::kRate;
  }
  if (out) std::fclose(out);
  const int last[3] = {s.played(), s.worldPlayed(), s.mixer().Voices()};
  hash.Add(last, sizeof last);
  r.samples = hash.h;
  return r;
}

}  // namespace moho::ui::sound
