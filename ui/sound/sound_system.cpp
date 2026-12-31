#include "sound/sound_system.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "core/hostfs.h"
#include "core/log.h"
#include "core/vfs.h"

namespace moho::ui::sound {
namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
float Linear(float decibels) { return decibels <= -95.0f ? 0.0f : Power(10.0f, decibels / 20.0f); }

// Where a file of the game's file system is on disk (the file system names it for scripts'
// error messages: "@" and the path).
// Off Windows that name is the engine's display form (backslashes, small letters), which no file function of the
// system finds: the file as the system has it, found without regard to letter case as every other read of the
// game's files is (hostfs::Resolve). Until 2026-11-14 the name went to mmap and fopen as it was: on Linux every wave
// bank was read whole into the program's own memory (400 MB of them) and the streamed music had no wave ("the cue's
// wave is not there"). Found by the first runs in WSL (ui/tests/sound_banks.lua; docs/ui-platforms.md).
std::string HostPath(const Vfs* vfs, const std::string& vpath) {
  std::string chunk = vfs->ChunkName(vpath);
  if (chunk.empty()) return chunk;
#if defined(_WIN32)
  return chunk.substr(1);
#else
  return hostfs::Resolve(chunk.substr(1));
#endif
}

}  // namespace

SoundSystem::SoundSystem(const Vfs* vfs) : vfs_(vfs) {
  if (const char* rules = std::getenv("MOHO64UI_SOUND_RULES")) {
    limitsOn_ = !std::strstr(rules, "nolimits");
    listenerAbove_ = std::strstr(rules, "listener") != nullptr;
    humsTrimmed_ = !std::strstr(rules, "hums");
  }
  if (auto data = vfs_->ReadFile("/sounds/supcom.xgs")) {
    if (!ParseGlobalSettings(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &categories_))
      Logf(LogLevel::Warning, "moho64ui: sound: /sounds/supcom.xgs is not read (another layout)");
    ParseCurves(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &curves_);
    std::map<std::string, float> variables;
    ParseVariables(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &variables);
    auto length = variables.find("DuckLength");
    duckLength_ = length != variables.end() && variables.count("Duck") ? length->second : 0;  // (0: no duck, as the original without them)
  } else {
    Logf(LogLevel::Info, "moho64ui: sound: no /sounds/supcom.xgs: no sound categories");
  }
  userVolume_.assign(categories_.size(), 1.0f);
  paused_.assign(categories_.size(), false);
  UpdateCategories();
  // The game's banks, as the original's sound manager takes them when it starts (see at LoadFolder).
  const auto t0 = std::chrono::steady_clock::now();
  LoadFolder("/sounds");
  Logf(LogLevel::Info, "moho64ui: sound: %zu sound banks read, %d wave banks mapped (%.0f MB of files), %d streamed, %d read whole, in %.1f ms",
       banks_.size(), banksMapped_, static_cast<double>(bytesMapped_) / (1 << 20), banksStreamed_, banksReadWhole_,
       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

SoundSystem::~SoundSystem() {
  if (trace_) std::fclose(trace_);
  device_.reset();  // its thread first
  {
    std::lock_guard<std::mutex> lock(touchMutex_);
    touchQuit_ = true;
  }
  touchWake_.notify_all();
  if (toucher_.joinable()) toucher_.join();
  if (played_) {
    Logf(LogLevel::Info, "moho64ui: sound: %d cues played, %.1f s of sound mixed", played_,
         static_cast<double>(mixer_.framesMixed()) / Mixer::kRate);
    const BankStats b = bankStats();
    Logf(LogLevel::Info, "moho64ui: sound: %d wave banks mapped (%.0f MB of files), %d streamed, %d read whole (%.1f MB); waves touched: %.1f MB on the thread, %.1f MB here",
         b.mapped, b.mappedMB, b.streamed, b.readWhole, b.readWholeMB, b.touchedMB, b.touchedHereMB);
  }
}

// A bank's file: among the game's sounds, or among the voices of the language.
std::string SoundSystem::Find(const std::string& file) const {
  std::string path = "/sounds/" + file;
  if (vfs_->Exists(path)) return path;
  std::string voice = "/sounds/voice/" + language_ + "/" + file;
  return vfs_->Exists(voice) ? voice : path;
}

// The voices' banks of the language, taken anew (the original makes their engine anew at every call,
// see at LoadFolder; here only when the language is another than the one taken).
void SoundSystem::SetLanguage(const std::string& name) {
  const std::string language = Lower(name);
  if (language == language_ && voicesTaken_) return;
  if (trace_) {  // (written here also when Update sets it, before that Update)
    SoundCall call;
    call.kind = SoundCall::Language, call.a = language;
    WriteCall(trace_, call);
  }
  for (auto it = banks_.begin(); it != banks_.end();) it = it->second->voice ? banks_.erase(it) : std::next(it);
  ++banksTaken_;
  for (auto it = waveBanks_.begin(); it != waveBanks_.end();) it = it->second->voice ? waveBanks_.erase(it) : std::next(it);
  language_ = language;
  voicesTaken_ = true;
  LoadFolder("/sounds/voice/" + language_);
}
void SoundSystem::AskLanguage(const std::string& name) {
  std::lock_guard<std::mutex> lock(askedLock_);
  asked_ = name, languageAsked_ = true;
}
bool SoundSystem::HasLanguage(const std::string& name) const {
  const std::string folder = "/sounds/voice/" + Lower(name);
  return vfs_->IsFolder(folder) || !vfs_->FindFiles(folder, "*").empty();
}

uint32_t SoundSystem::Random() {
  seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
  return seed_;
}

// The banks are taken as the original's sound engine takes them (FA exe): when its sound manager
// starts (CUserSoundManager::CUserSoundManager 0x8aa800, its engine for "/sounds" made at
// 0x8aa8e5), and for the voices when the language is set (AudioSetLanguage 0x8ae070: an engine for
// "/sounds/voice/<language>", 0x8ae171..0x8ae1b2, the old one shut down first). Making an engine
// (AudioEngine::AudioEngine 0x4d9410, at 0x4d96c0, func_LoadSoundPath 0x4da500) goes over every
// *.xwb of its folder (the pattern at 0x4da559), asks each whether it is made for streaming
// (0x4da5cb), and makes it a streaming bank (RWaveBankResStreaming) or one in memory
// (RWaveBankResInMemory, whose Load 0x4dab70 MAPS the file into memory, DISK_MemoryMapFile at
// 0x4dabe6, and hands the mapping to the sound library, its vtable +0x28 at 0x4dac72); then it
// reads every *.xsb (0x4da755). So no bank is ever missing when a cue plays, and no wave's bytes
// are read before a sound plays them; the sound library's own thread then reads them from the
// mapping. Here the same, the banks mapped (MappedFile; where a file cannot be mapped it is read
// whole); a wave's bytes are touched on the sound system's own thread (TouchWave), not on the
// frame. (The original's engine for "/tutorials", 0x8ae1d4, is not made here: no cue of the
// game's scripts was seen to need it.) A bank asked for that was not taken at the start (a voice
// before the language is set) is still looked for at its first use.
void SoundSystem::LoadFolder(const std::string& folder) {
  const std::string prefix = Vfs::Normalize(folder) + "/";
  for (const char* pattern : {"*.xsb", "*.xwb"}) {
    const bool waves = std::strcmp(pattern, "*.xwb") == 0;
    for (const std::string& path : vfs_->FindFiles(folder, pattern)) {
      if (path.compare(0, prefix.size(), prefix) != 0 || path.find('/', prefix.size()) != std::string::npos) continue;
      const std::string key = path.substr(prefix.size(), path.size() - prefix.size() - 4);
      // (one that is not read is forgotten again, without a word: a cue of it then looks for it and
      // says why, as before; the game's XCA..XCS.xsb, with no wave banks of their own, are such)
      if (!waves && !banks_.count(key) && !LoadBank(key, path, true)->ok) banks_.erase(key);
      if (waves && !waveBanks_.count(key) && !LoadWaveBank(key, path, true)->ok) waveBanks_.erase(key);
    }
  }
}

SoundSystem::Bank* SoundSystem::GetBank(const std::string& name) {
  std::string key = Lower(name);
  auto it = banks_.find(key);
  if (it != banks_.end()) return it->second->ok ? it->second.get() : nullptr;
  Bank* bank = LoadBank(key, Find(key + ".xsb"));
  return bank->ok ? bank : nullptr;
}

SoundSystem::Bank* SoundSystem::LoadBank(const std::string& key, const std::string& path, bool quiet) {
  auto& bank = banks_[key];
  bank = std::make_unique<Bank>();
  bank->voice = path.compare(0, 14, "/sounds/voice/") == 0;
  std::string error;
  auto data = vfs_->ReadFile(path);
  if (!data) {
    if (!quiet) Logf(LogLevel::Warning, "moho64ui: sound: no sound bank %s", path.c_str());
    return bank.get();
  }
  if (!ParseSoundBank(reinterpret_cast<const uint8_t*>(data->data()), data->size(), &bank->info, &error)) {
    if (!quiet) Logf(LogLevel::Warning, "moho64ui: sound: %s: %s", path.c_str(), error.c_str());
    return bank.get();
  }
  bank->firstCue = nextCue_, nextCue_ += bank->info.cueCount;
  bank->ok = true;
  return bank.get();
}

SoundSystem::WaveBank* SoundSystem::GetWaveBank(const std::string& name) {
  std::string key = Lower(name);
  auto it = waveBanks_.find(key);
  if (it != waveBanks_.end()) return it->second->ok ? it->second.get() : nullptr;
  WaveBank* bank = LoadWaveBank(key, Find(key + ".xwb"));
  return bank->ok ? bank : nullptr;
}

// A wave bank mapped (see at LoadFolder). One made for streaming is read from its file as it plays,
// as before: when it is larger than 4 MB (a smaller one is held as the others are).
SoundSystem::WaveBank* SoundSystem::LoadWaveBank(const std::string& key, const std::string& path, bool quiet) {
  auto& bank = waveBanks_[key];
  bank = std::make_unique<WaveBank>();
  bank->voice = path.compare(0, 14, "/sounds/voice/") == 0;
  auto info = vfs_->GetFileInfo(path);
  if (!info) {
    if (!quiet) Logf(LogLevel::Warning, "moho64ui: sound: no wave bank %s", path.c_str());
    return bank.get();
  }
  std::string host = HostPath(vfs_, path);
  std::shared_ptr<const MappedFile> file = host.empty() ? nullptr : MappedFile::Open(host);
  if (!file) {  // (not a file of the disk of its own, or no mapping: read whole)
    auto data = vfs_->ReadFile(path);
    if (!data) return bank.get();
    file = MappedFile::FromBytes(std::move(*data));
  }
  if (!ParseWaveBank(file->data(), file->size(), &bank->info)) {
    if (!quiet) Logf(LogLevel::Warning, "moho64ui: sound: %s is not read (another layout)", path.c_str());
    return bank.get();
  }
  if (bank->info.streaming && file->mapped() && file->size() > (4u << 20)) {
    bank->hostPath = host;
    ++banksStreamed_;
  } else {
    if (file->mapped()) ++banksMapped_, bytesMapped_ += static_cast<int64_t>(file->size());
    else ++banksReadWhole_, bytesReadWhole_ += static_cast<int64_t>(file->size());
    bank->file = std::move(file);
  }
  bank->ok = true;
  return bank.get();
}

std::shared_ptr<WaveData> SoundSystem::GetWave(WaveBank* bank, int index) {
  if (index < 0 || index >= static_cast<int>(bank->info.entries.size())) return nullptr;
  const WaveEntry& e = bank->info.entries[static_cast<size_t>(index)];
  // (a rate under 1000 or no samples at all, the review of 2026-11-09, toolkit M6: a damaged or odd bank of a mod. The
  // mixer steps through a wave by its rate; with a rate of 0 or 1 its loop never ended, under the mixer's lock: the
  // game stood still. Such a wave is refused here, said once, and the sound stays silent.)
  if (e.tag != 0 || e.bits != 16 || e.channels < 1 || e.channels > 2 || e.rate < 1000 || e.length < 2u * static_cast<uint32_t>(e.channels)) {
    std::string key = bank->info.name + "#" + std::to_string(index);
    if (!complained_[key])
      Logf(LogLevel::Warning, "moho64ui: sound: wave %s has a format that is not built or is damaged (tag %d, %d bits, %d channels, %d samples a second, %u bytes)",
           key.c_str(), e.tag, e.bits, e.channels, e.rate, e.length);
    complained_[key] = true;
    return nullptr;
  }
  int64_t frames = static_cast<int64_t>(e.length) / (2 * e.channels);
  if (!bank->hostPath.empty()) {  // a stream of its own for every playing
    auto wave = std::make_shared<FileWave>(bank->hostPath, e.offset);
    if (!wave->ok()) return nullptr;
    wave->channels = e.channels, wave->rate = e.rate, wave->frames = frames;
    return wave;
  }
  auto it = bank->waves.find(index);
  if (it != bank->waves.end()) return it->second;
  if (!bank->file || e.offset + e.length > bank->file->size()) return nullptr;
  auto wave = std::make_shared<MappedWave>(bank->file, e.offset, static_cast<size_t>(frames * e.channels * 2));
  wave->channels = e.channels, wave->rate = e.rate, wave->frames = frames;
  bank->waves[index] = wave;
  BringIn(wave);
  return wave;
}

void SoundSystem::BringIn(const std::shared_ptr<MappedWave>& wave) {
  if (!wave->mapped()) {
    wave->SetReady();
  } else if (touchOnThread_) {  // (brought in on the thread; the mixer takes it once its first part is in)
    {
      std::lock_guard<std::mutex> lock(touchMutex_);
      touchQueue_.push_back(wave);
      if (!toucher_.joinable()) toucher_ = std::thread([this] { TouchLoop(); });
    }
    touchWake_.notify_one();
  } else {
    bytesTouchedHere_ += static_cast<int64_t>(TouchWave(*wave));
  }
}

// The banks in memory and which of their waves go round, as they are now, given to the thread that makes the sounds anew.
void SoundSystem::StartRemastered() {
  std::map<std::string, RemasteredSounds::Bank> banks;
  for (const auto& [name, b] : waveBanks_)
    if (b->ok && !b->voice)  // (one that streams is mapped for this thread alone)
      if (auto file = b->file ? b->file : MappedFile::Open(b->hostPath)) banks[name] = {std::move(file), b->info};
  std::map<std::string, bool> loops;
  for (const auto& [name, b] : banks_)
    for (const SoundDef& s : b->info.sounds)
      for (const PlayEvent& e : s.events)
        for (const WaveChoice& w : e.waves)
          if (e.loops != 0 && w.bank >= 0 && w.bank < static_cast<int>(b->info.waveBanks.size())) loops[Lower(b->info.waveBanks[static_cast<size_t>(w.bank)]) + "#" + std::to_string(w.wave)] = true;
  remastered_ = std::make_unique<RemasteredSounds>(remasteredPlace_, std::move(banks), std::move(loops));
}

// A wave's pages brought in from the disk, one read in each 4 KB; ready to be mixed once its first
// 256 KB are in (ours: the mixer reads a few KB at a time, far slower than these come in). Gives
// the bytes touched.
size_t SoundSystem::TouchWave(MappedWave& wave) {
  const volatile uint8_t* p = wave.bytes();
  const size_t n = wave.size(), kPage = 4096, kFirst = 256u << 10;
  unsigned sum = 0;
  for (size_t at = 0; at < n; at += kPage) {
    sum += p[at];
    if (at >= kFirst && !wave.Ready()) wave.SetReady();
  }
  if (n) sum += p[n - 1];
  wave.SetReady();
  static volatile unsigned sink;
  sink = sum;
  return n;
}

void SoundSystem::TouchLoop() {
  for (;;) {
    std::shared_ptr<MappedWave> wave;
    {
      std::unique_lock<std::mutex> lock(touchMutex_);
      touchWake_.wait(lock, [&] { return touchQuit_ || !touchQueue_.empty(); });
      if (touchQuit_) return;
      wave = std::move(touchQueue_.front());
      touchQueue_.pop_front();
      touchBusy_ = true;
    }
    bytesTouched_ += static_cast<int64_t>(TouchWave(*wave));
    {
      std::lock_guard<std::mutex> lock(touchMutex_);
      touchBusy_ = false;
    }
    touchDone_.notify_all();
  }
}

void SoundSystem::WaitForTouches() {
  std::unique_lock<std::mutex> lock(touchMutex_);
  touchDone_.wait(lock, [&] { return touchQueue_.empty() && !touchBusy_; });
}

SoundSystem::BankStats SoundSystem::bankStats() const {
  BankStats b;
  const double mb = 1.0 / (1 << 20);
  b.mapped = banksMapped_, b.streamed = banksStreamed_, b.readWhole = banksReadWhole_;
  b.mappedMB = static_cast<double>(bytesMapped_) * mb, b.readWholeMB = static_cast<double>(bytesReadWhole_) * mb;
  b.touchedMB = static_cast<double>(bytesTouched_.load()) * mb, b.touchedHereMB = static_cast<double>(bytesTouchedHere_) * mb;
  b.longestPlayMs = longestPlayMs_;
  return b;
}

// (SoundIsPrepared: the original's is false while the sound library still prepares the cue,
// 0x8ab400; here while one of its waves is not yet in memory, see TouchWave.)
bool SoundSystem::Prepared(int handle) {
  auto it = handles_.find(handle);
  if (it == handles_.end()) return true;
  for (int v : it->second)
    if (!mixer_.Ready(v)) return false;
  return true;
}

void SoundSystem::StartTrace(const std::string& file) {
  if (!trace_) trace_ = std::fopen(file.c_str(), "wb");
  Logf(LogLevel::Info, "moho64ui: sound: the calls written to %s%s", file.c_str(), trace_ ? "" : ": the file cannot be made");
}

int SoundSystem::Play(const std::string& bankName, const std::string& cueName, bool prepareOnly) {
  Traced t(this, SoundCall::Play);
  const int handle = PlayCue(bankName, cueName, prepareOnly, nullptr);
  if (t.on) t.call.a = bankName, t.call.b = cueName, t.call.flag = prepareOnly, t.call.number = handle;
  return handle;
}

int SoundSystem::PlayFrom(const std::string& bank, const std::string& cue, const std::string& wave, double seconds) {
  fromWave_ = &wave, fromSeconds_ = seconds;
  const int handle = Play(bank, cue);
  fromWave_ = nullptr;
  return handle;
}

bool SoundSystem::Where(int handle, std::string* wave, double* seconds) {
  auto it = handles_.find(handle);
  if (it == handles_.end()) return false;
  for (int v : it->second)
    if (mixer_.Where(v, wave, seconds)) return true;
  return false;
}

// The quietest a world sound is still played at (decibels by its curves alone).
const float kHeardFrom = -60.0f;

// SET BY EAR, NOT READ FROM THE ORIGINAL. The hums of working buildings (the game's sound
// categories "ActiveLoops...": a power generator's crackle, a mass extractor's thump) come out
// far louder here than Chris hears them in the original, by everything that could be read:
// the cue's and the track's volume, the categories down the chain (the game's sound library
// itself was read for this, xactengine2_10.dll: a cue's volume is multiplied by its category's
// and every parent's, each the authored volume times what the game last set, as here), the
// distance and angle curves, the sharing between the ears, the rule for starting. What still
// differs is not found. Chris, 2026-10-13, with ours beside the original: at the zoom where a
// commander is a thumbnail the hums "should be pretty much unheard"; only with the camera
// right at the building "even slightly at all", and then "like 2-3 out of 100. A very very
// subtle noise"; guns are right as they are. So, until the cause is found, for these
// categories only: 16 dB less, and they run only while the camera's eye is within kHumWithin
// of the place it looks at (they end beyond kHumEnds).
// (2026-12-31: one difference was found since, each cue's own limit of copies, see at PlayCue: a base's hums were as many
// times over as it has generators. Whether these are still wanted is to be heard: MOHO64UI_SOUND_RULES=hums is without.)
const float kHumTrim = -16.0f;
const float kHumWithin = 40.0f, kHumEnds = 50.0f;

// How loud a sound of the world is, as read from the original (FA exe):
// - The listener's place is the place it is given with its height 4 lower
//   (AudioEngine::SetListenerTransform, 0x4d9890). "Distance" is from there to the sound (the
//   sound library's own measure, handed on at 0x4d82ca).
// - "Angle" (set for every running sound, 0x8aa57f..0x8aa5e7, and for every sound played once,
//   0x8ac5d1..0x8ac65e): with v from the listener to the sound, a quarter turn less the angle
//   by which v points DOWN, so 0 for a sound straight below the listener, 90 for one level with
//   it, 180 for one straight above. The original takes the arc cosine of v's upward share by a
//   short formula (0x50b710) that is only good for what lies above: for a sound straight below
//   it gives 28 degrees and not 0. That is kept, formula and all: by the game's curve (0 dB at
//   0 and at 180, -6 at 45, -20 at 90) a sound in the middle of the view loses about 4 dB and
//   one off to the side more. (The constant the original takes off the arc cosine is a quarter
//   turn: 0xfb7914, set at start as pi x 0.5, 0xbedc60.)
// - "CameraDistance" is how far the camera's eye is from the place it looks at (0x8ac226: the
//   camera's LODMetric of its own target).
// - A unit's running sound STARTS only while that camera distance is at most 200 and the unit
//   is among those the camera has in view (0x8ac9e4 .. 0x8acbbf, over
//   CameraImpl::GetAllSoundEntitiesInFrustum); once it runs it goes on until its sound is
//   filtered (the place no longer seen, 0x8abba0) or ended. See MayStartLoop.
// The place given to the listener here is the camera's EYE. The original's is another (the call that hands it over,
// CUserSoundManager::Frame 0x8ab7ee..0x8ab869, READ 2026-12-31): straight above the place the camera looks at, as high
// over it as the camera's zoom, however the camera leans. That way is MOHO64UI_SOUND_RULES=listener, off until it is
// heard; how much louder or softer it makes the world is not measured. (For some hours of 2026-10-13 this took the place the camera
// looks at instead: wrong, the camera's height then made no difference, and Chris heard at
// once that it does in the original.)
float SoundSystem::Heard(const std::vector<uint32_t>& curves, const float position[3], float* left, float* right) const {
  if (!listening_) {
    *left = *right = 0;
    return -96.0f;
  }
  float d[3] = {position[0] - ear_[0], position[1] - (ear_[1] - 4.0f), position[2] - ear_[2]};
  float distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  float angle = 180.0f;
  if (distance > 0) {
    const float x = d[1] / distance;
    const float arc = std::sqrt(std::max(0.0f, 1.0f - x)) * (1.5707288f + x * (-0.2121144f + x * (0.0742610f + x * -0.0187293f)));
    angle = (3.14159265f - arc) * 57.29578f;
  }
  float e[3] = {focus_[0] - eye_[0], focus_[1] - eye_[1], focus_[2] - eye_[2]};
  float eyeDistance = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
  float decibels = 0, ducked = 0;
  for (uint32_t offset : curves) {
    auto it = curves_.find(offset);
    if (it == curves_.end() || it->second.parameter != 0) continue;
    if (it->second.variable == "Distance") decibels += it->second.At(distance);
    else if (it->second.variable == "Angle") decibels += it->second.At(angle);
    else if (it->second.variable == "CameraDistance") decibels += it->second.At(eyeDistance);
    else if (it->second.variable == "Duck") ducked += it->second.At(duck_);
  }
  // Between the ears by where it is on screen: at the screen's edge about two thirds to one side. (Ours.)
  // The two ears SHARE the sound: one in the middle has half in each, as a sound placed in the
  // world has in the original (its sound library spreads one channel over the two speakers; the
  // game's own curve for that spreading is flat, 0xf61398, so nothing else is taken off there).
  // INFERRED that the share is half and half, not read: the library is not part of the game's
  // program; Chris, 2026-10-13, hearing ours beside the original with a full share in each ear:
  // "cut it in half and I think we got the og sound".
  const float side = SideOf(position);
  float gain = Linear(decibels + ducked);  // (the duck makes it softer; whether it is heard at all goes by the rest)
  *left = gain * 0.5f * (1.0f - side * 0.65f);
  *right = gain * 0.5f * (1.0f + side * 0.65f);
  return decibels;
}

// (ours) How a sound's place answers it: a running sound only through the reverb (an echo of its start alone would stand by
// itself), one under water too.
VoicePlace SoundSystem::PlaceOf(const float position[3], bool runs) const {
  const PlaceMap map = Map();
  VoicePlace place = EchoesOf(MeasurePlace(map, position), position, eye_, [this](const float at[3]) { return SideOf(at); });
  place.under = UnderWater(map, position);
  if (runs || place.under > 0) place.count = 0;
  if (runs) place.room *= 0.5f;
  return place;
}

float SoundSystem::SideOf(const float position[3]) const {
  const float side = ((position[0] - focus_[0]) * right_[0] + (position[2] - focus_[2]) * right_[2]) / std::max(1.0f, zoom_ * 0.5f);
  return std::max(-1.0f, std::min(1.0f, side));
}

// Each cue's own limit of copies (the .xsb's field; FA exe and the game's sound library, xactengine2_10.dll at its own
// addresses, READ 2026-12-31):
// - The program asks the library to play (0x4d9b6f) and says nothing when the answer is "the limit is reached"
//   (0x8ac70008, 0x4d9b81). The library counts a cue's copies for the whole bank, wherever they are and however softly
//   they sound (0x418e43..0x418e62). A copy counts from its start until it ends or begins to be stopped (0x4090f2;
//   0x408b9b: one in its release counts no more). 255: no limit. (No cue of the game has 0; it would never play.)
// - Full, by the cue's number for that (0x411ebf): 0 the new copy is not played (1805 of the 1879 cues with a limit); 1 it
//   waits (none, nor in the mods looked at: not built, not played here); 2 the first in the library's list of copies goes
//   over the cue's fade out and the new one plays (62: the selections, music, a few clicks; that the first is the oldest
//   is INFERRED); 3 the softest goes (none); 4 the one of the highest priority number goes (12; every sound of the game
//   has 0, so it is the first again: taken as 2); above 4 the new one just plays. The new one's fade in, which goes with
//   2 to 4, is not built: no cue has one.
// - A running sound that is refused leaves its unit without one (0x8abeda), and at every beat each unit in the camera's
//   view without one is tried again (0x8aca1c..0x8acadf). So the next takes over once one that sounds is stopped, and
//   that is when its unit is gone, has another sound, or its place is not seen (0x8ac6a3..0x8ac9be), never because
//   another is nearer. Here the same, tried every frame by rising entity; ours also ends one that cannot be heard any
//   more (UpdateWorld), which makes room sooner.
// And one cue is played once a beat at the most (0x8ac4cd..0x8ac52b, READ): bank and cue are looked for in a list that is
// emptied when the beat's sounds begin (0x8ac1c5), the place does not matter; asked after the check whether the place is
// seen (0x8ac4ae), and written down before the library is asked, so whether that plays it or not. Only the sounds played
// once at a place, not the running ones and not those a script keeps hold of. Here a beat's sounds come between two
// SetListener (several beats in one frame are taken as one: they would begin at the same moment).
// Ours, not the original's, in both: a sound too far to be heard is not played at all, so it takes no copy's place and
// not its cue's turn.
// `ref`: where the caller keeps the cue once found (a running sound is asked for every frame while it cannot be heard).
int SoundSystem::PlayCue(const std::string& bankName, const std::string& cueName, bool prepareOnly, const float* position, CueRef* ref) {
  static const bool log = std::getenv("MOHO64UI_SOUND_LOG") != nullptr;
  struct Timed {  // (the longest a cue's play took here: bankStats)
    SoundSystem* s;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    ~Timed() { s->longestPlayMs_ = std::max(s->longestPlayMs_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); }
  } timed{this};
  auto complain = [&](const char* what) {
    std::string key = Lower(bankName) + "/" + Lower(cueName);
    if (!complained_[key]) Logf(LogLevel::Warning, "moho64ui: sound: %s (bank %s, cue %s)", what, bankName.c_str(), cueName.c_str());
    complained_[key] = true;
    return 0;
  };
  CueRef found;
  if (ref && ref->cue && ref->taken == banksTaken_) {
    found = *ref;
  } else {
    found.bank = GetBank(bankName);
    if (!found.bank) return complain("no such sound bank");
    auto it = found.bank->info.cues.find(Lower(cueName));
    if (it == found.bank->info.cues.end() || it->second.sounds.empty()) return complain("no such cue");
    found.cue = &it->second, found.taken = banksTaken_;
    if (ref) *ref = found;
  }
  const Bank* bank = found.bank;
  const CueDef& cue = *found.cue;
  const int number = found.Number();
  const bool limited = limitsOn_ && cue.limit < 255 && cue.full <= CueDef::LeastPriority;
  // (a running sound never takes another's place, whatever the cue's number says: the one put out would be asked for
  // again in the next frame and put out the next, without end)
  if (limited && (cue.full <= CueDef::Waits || ref) && mixer_.CountOfCue(number, false, nullptr) >= cue.limit) {
    if (ref) fullCues_.push_back(number);
    return 0;
  }

  // One of the cue's sounds, by their weights.
  auto pick = [&](const std::vector<int>& weights) {
    int total = 0;
    for (int w : weights) total += w;
    int r = total > 0 ? static_cast<int>(Random() % static_cast<uint32_t>(total)) : 0;
    for (size_t i = 0; i < weights.size(); ++i) {
      if (r < weights[i]) return i;
      r -= weights[i];
    }
    return static_cast<size_t>(0);
  };
  auto waveName = [&](const WaveChoice& w) {
    return w.bank >= 0 && w.bank < static_cast<int>(bank->info.waveBanks.size()) ? bank->info.waveBanks[static_cast<size_t>(w.bank)] + "#" + std::to_string(w.wave) : std::string();
  };
  int theSound = cue.sounds[pick(cue.weights)];
  bool from = false;  // (PlayFrom, and the cue has that wave: the sound it is in)
  if (fromWave_)
    for (size_t i = 0; i < cue.sounds.size() && !from; ++i)
      for (const PlayEvent& e : bank->info.sounds[static_cast<size_t>(cue.sounds[i])].events)
        for (const WaveChoice& w : e.waves)
          if (!from && Lower(waveName(w)) == Lower(*fromWave_)) theSound = cue.sounds[i], from = true;
  const SoundDef& sound = bank->info.sounds[static_cast<size_t>(theSound)];
  int category = sound.category < static_cast<int>(categories_.size()) ? sound.category : -1;
  // A sound of the world that cannot be heard from here is not played at all.
  float left = 1, right = 1;
  float heard = position ? Heard(sound.curves, position, &left, &right) : 0;
  if (position && log)  // a look at what the world plays and how loud
    Logf(LogLevel::Info, "moho64ui: sound: world %s/%s: %.1f dB by its %d curves, its own %.1f dB, category %s", bankName.c_str(),
         cueName.c_str(), heard, static_cast<int>(sound.curves.size()), sound.volume,
         category >= 0 ? categories_[static_cast<size_t>(category)].name.c_str() : "-");
  if (position && heard < kHeardFrom) return 0;
  if (position && !ref && limitsOn_) {  // (once a beat)
    if (std::find(beatCues_.begin(), beatCues_.end(), number) != beatCues_.end()) return 0;
    beatCues_.push_back(number);
  }

  // A category that is full: the new sound takes the oldest one's place, or is not played. The
  // old one goes over the category's fade out (the music's 200 ms; none: at once). (The new one's
  // fade in is not built: only the Ambient category has one, and it has no limit.)
  // The limit is on the category's SOUNDS, and the oldest sound goes with all of its tracks (until 2026-11-12 the
  // voices were counted, so a category of sounds with two tracks was full at half its limit, and only one voice of
  // the oldest sound went). A category's own sounds only: the sounds of the categories inside it are not counted
  // toward it (whether the sound library counts them there was not read).
  if (category >= 0) {
    const Category& cat = categories_[static_cast<size_t>(category)];
    int oldest = 0;
    if (cat.maxInstances < 255 && mixer_.CountOf(category, &oldest) >= cat.maxInstances) {
      if (!cat.replaceOldest) return 0;
      mixer_.FadeOutSound(oldest, static_cast<float>(cat.fadeOutMs));
    }
  }
  if (int goes = 0; limited && cue.full > CueDef::Waits && mixer_.CountOfCue(number, cue.full == CueDef::Quietest, &goes) >= cue.limit && goes)
    mixer_.FadeOutSound(goes, static_cast<float>(cue.fadeOutMs));

  // The sound's loudness by time (see TimeCurves): its own curves by "AttackTime" and
  // "ReleaseTime" and its tracks'. A soft stop lasts until the furthest end of its TRACKS' release
  // curves (the music's 6.06 s), for all of its tracks; the sound's own release curves count for the
  // loudness but not for the length (FACT reads only the tracks' for it).
  float releaseMs = 0;
  for (const PlayEvent& e : sound.events)
    for (uint32_t offset : e.curves) {
      auto c = curves_.find(offset);
      if (c != curves_.end() && c->second.parameter == 0 && c->second.variable == "ReleaseTime" && !c->second.points.empty())
        releaseMs = std::max(releaseMs, std::floor(c->second.points.back().first));
    }
  auto timeCurves = [&](const PlayEvent& e) -> std::shared_ptr<const TimeCurves> {
    auto t = std::make_shared<TimeCurves>();
    t->releaseMs = releaseMs;
    t->attackFromMs = static_cast<float>(std::max(0, e.timeMs - e.trackStartMs));
    auto add = [&](uint32_t offset) {
      auto c = curves_.find(offset);
      if (c == curves_.end() || c->second.parameter != 0) return;
      if (c->second.variable == "AttackTime") t->attack.push_back(c->second);
      else if (c->second.variable == "ReleaseTime") t->release.push_back(c->second);
    };
    for (uint32_t offset : sound.curves) add(offset);
    for (uint32_t offset : e.curves) add(offset);
    if (t->attack.empty() && t->release.empty() && t->releaseMs <= 0) return nullptr;
    return t;
  };

  const VoicePlace place = position && placeOn_ ? PlaceOf(position, ref != nullptr) : VoicePlace{};  // (ours)

  std::vector<int> voices;
  for (const PlayEvent& e : sound.events) {
    if (e.waves.empty()) continue;
    std::vector<int> weights;
    for (const WaveChoice& w : e.waves) weights.push_back(w.weight);
    size_t chosen = pick(weights);
    for (size_t i = 0; from && i < e.waves.size(); ++i)
      if (Lower(waveName(e.waves[i])) == Lower(*fromWave_)) chosen = i;
    const WaveChoice& choice = e.waves[chosen];
    if (choice.bank < 0 || choice.bank >= static_cast<int>(bank->info.waveBanks.size())) continue;
    WaveBank* waves = GetWaveBank(bank->info.waveBanks[static_cast<size_t>(choice.bank)]);
    if (!waves) continue;
    std::shared_ptr<WaveData> wave;
    float gain = 1;  // (ours: the remastered wave in its place, where there is one)
    if (RemasteredSounds::Made made; remasteredOn_ && remastered_->Find(Lower(bank->info.waveBanks[static_cast<size_t>(choice.bank)]) + "#" + std::to_string(choice.wave), &made)) {
      if (!made.wave->Ready()) BringIn(made.wave);
      wave = made.wave, gain = made.gain;
    } else {
      wave = GetWave(waves, choice.wave);
    }
    if (!wave) continue;
    if (wave->name.empty()) wave->name = waveName(choice);
    auto between = [&](float a, float b) { return a + (b - a) * static_cast<float>(Random() % 1001) / 1000.0f; };
    float decibels = sound.volume + between(e.volumeMin, e.volumeMax);
    float more = 0;  // (ours: the remastered sound's variety, in cents)
    if (remasteredOn_ && e.loops == 0) {
      const SoundVariety v = remastered_->VarietyOf(Lower(bankName) + "/" + Lower(cueName));
      if (v.pitch > 0) more = between(-v.pitch, v.pitch) * 100;
      if (v.level > 0) decibels += between(-v.level, v.level);
    }
    if (position && humsTrimmed_ && IsHumCategory(category)) decibels += kHumTrim;  // (set by ear: see kHumTrim)
    float cents = static_cast<float>(sound.pitch) + between(static_cast<float>(e.pitchMin), static_cast<float>(e.pitchMax));
    int voice = mixer_.Add(wave, Linear(decibels) * gain, Power(2.0f, (cents + more) / 1200.0f), e.loops == 255 ? -1 : e.loops, category, e.timeMs,
                           voices.empty() ? 0 : voices.front(), number);
    if (!voice) continue;
    if (auto t = timeCurves(e)) mixer_.SetTimeCurves(voice, std::move(t));
    if (position) mixer_.Place(voice, left, right);
    if (position && placeOn_) mixer_.SetVoicePlace(voice, place);
    if (from) mixer_.SetWhere(voice, fromSeconds_);
    voices.push_back(voice);
    lastWave_ = waves->info.name + "#" + std::to_string(choice.wave);
  }
  if (voices.empty()) return complain("the cue's wave is not there");
  ++played_;
  // Forget the cues that have ended. (Only when a voice went since the last time: no other cue can have. The count is
  // read before they are gone through, so one that goes meanwhile is looked for again at the next cue.)
  if (const uint64_t gone = mixer_.Gone(); gone != endedAt_) mixer_.ForgetEnded(&handles_), endedAt_ = gone;
  int handle = nextHandle_++;
  handles_[handle] = voices;
  // (With MOHO64UI_SOUND_LOG: every sound that is not of the world, the interface's own, the
  // music and the scripts' PlaySound, by its cue, category and wave.)
  if (!position && log)
    Logf(LogLevel::Info, "moho64ui: sound: plain %s/%s, category %s, %.1f dB, wave %s%s", bankName.c_str(), cueName.c_str(),
         category >= 0 ? categories_[static_cast<size_t>(category)].name.c_str() : "none", sound.volume, lastWave_.c_str(),
         prepareOnly ? " (prepared)" : "");
  // A sound that is not placed in the world but follows the camera's distance (the game's
  // curve by "CameraDistance": the planet's rumble that the game starts with, full from far up
  // and 20 dB less from near) or the duck (the menu's ambient loop) is kept, to be set again as
  // the camera moves and the duck goes.
  if (!position) {
    std::vector<uint32_t> byCamera;
    for (uint32_t offset : sound.curves) {
      auto curve = curves_.find(offset);
      if (curve != curves_.end() && curve->second.parameter == 0 &&
          (curve->second.variable == "CameraDistance" || curve->second.variable == "Duck"))
        byCamera.push_back(offset);
    }
    if (!byCamera.empty()) {
      byCamera_[handle] = byCamera;
      const float g = Linear(ByCamera(byCamera));
      for (int v : voices) mixer_.Place(v, g, g);
    }
  }
  if (position) {
    Placed& p = placed_[handle];
    p.position[0] = position[0], p.position[1] = position[1], p.position[2] = position[2];
    p.curves = sound.curves;
    ++worldPlayed_;
    // (With MOHO64UI_SOUND_LOG: once for each cue, the curves its sound names, to see by what a
    // sound of the world grows quiet.)
    if (const std::string key = log ? "curves " + Lower(bankName) + "/" + Lower(cueName) : std::string(); log && !complained_[key]) {
      complained_[key] = true;
      std::string text;
      for (uint32_t offset : sound.curves) {
        auto c = curves_.find(offset);
        if (c == curves_.end()) {
          text += " [unknown curve]";
          continue;
        }
        text += " [" + c->second.variable + " -> parameter " + std::to_string(c->second.parameter) + ":";
        char point[48];
        for (const auto& xy : c->second.points) {
          std::snprintf(point, sizeof point, " %.0f=%.1f", xy.first, xy.second / 100.0f);
          text += point;
        }
        text += "]";
      }
      Logf(LogLevel::Info, "moho64ui: sound: %s/%s: volume %.1f dB, category %d, curves:%s", bankName.c_str(), cueName.c_str(),
           sound.volume, category, text.empty() ? " none" : text.c_str());
    }
  }
  if (!prepareOnly) Start(handle);
  return handle;
}

void SoundSystem::SetListener(const float eye[3], const float focus[3], const float right[3], float zoom) {
  Traced t(this, SoundCall::Listener);
  if (t.on) {
    for (size_t i = 0; i < 3; ++i) t.call.f[i] = eye[i], t.call.f[3 + i] = focus[i], t.call.f[6 + i] = right[i];
    t.call.f[9] = zoom;
  }
  for (int i = 0; i < 3; ++i) eye_[i] = eye[i], focus_[i] = focus[i], right_[i] = right[i];
  for (int i = 0; i < 3; ++i) ear_[i] = listenerAbove_ ? focus[i] + (i == 1 ? zoom : 0.0f) : eye[i];
  zoom_ = zoom;
  beatCues_.clear();
  listening_ = true;
  if (placeOn_) {
    const PlaceMap map = Map();
    mixer_.SetRoom(RoomOf(MeasurePlace(map, focus_), UnderWater(map, eye_)));
  }
  UpdateWorld();
}

int SoundSystem::PlayAt(const std::string& bank, const std::string& cue, const float position[3]) {
  Traced t(this, SoundCall::PlayAt);
  if (t.on) t.call.a = bank, t.call.b = cue, std::copy(position, position + 3, t.call.f.begin());
  if (!worldOn_) return 0;  // (the world's sounds are switched off: SetWorldEnabled)
  return PlayCue(bank, cue, false, position);
}

void SoundSystem::SetWorldEnabled(bool on) {
  Traced t(this, SoundCall::WorldEnabled);
  t.call.number = on;
  if (on == worldOn_) return;
  worldOn_ = on;
  if (on) return;  // (the running sounds start again from UpdateWorld, where they can be heard)
  for (auto& entry : placed_) Stop(entry.first, true);
  placed_.clear();
  for (Loop& loop : loops_) loop.handle = 0;
}

void SoundSystem::SetLoop(uint32_t entity, const std::string& bank, const std::string& cue, const float position[3]) {
  Traced t(this, SoundCall::SetLoop);
  if (t.on) t.call.number = static_cast<int32_t>(entity), t.call.a = bank, t.call.b = cue, std::copy(position, position + 3, t.call.f.begin());
  const size_t at = LoopAt(entity);
  const bool there = at < loops_.size() && loops_[at].entity == entity;
  if (there && loops_[at].handle) Stop(loops_[at].handle, false);
  const auto place = static_cast<std::ptrdiff_t>(at);
  if (bank.empty() || cue.empty()) {
    if (there) loops_.erase(loops_.begin() + place), loopCues_.erase(loopCues_.begin() + place);
    return;
  }
  if (!there) loops_.insert(loops_.begin() + place, Loop{}), loopCues_.insert(loopCues_.begin() + place, LoopCue{});
  Loop& loop = loops_[at];
  loopCues_[at] = {bank, cue, {}};
  loop.entity = entity, loop.handle = 0;
  loop.position[0] = position[0], loop.position[1] = position[1], loop.position[2] = position[2];
}

void SoundSystem::MoveLoop(uint32_t entity, const float position[3]) {
  MoveLoops({LoopMove{entity, {position[0], position[1], position[2]}}});
}

void SoundSystem::MoveLoops(const std::vector<LoopMove>& moves) {
  if (trace_ && traceDepth_ == 0)
    for (const LoopMove& m : moves) {
      Traced t(this, SoundCall::MoveLoop);
      t.call.number = static_cast<int32_t>(m.entity), std::copy(m.position, m.position + 3, t.call.f.begin());
    }
  size_t at = 0;
  for (const LoopMove& m : moves) {
    if (at < loops_.size() && loops_[at].entity < m.entity) ++at;  // (most often the next one)
    if (at >= loops_.size() || loops_[at].entity != m.entity) at = LoopAt(m.entity);
    if (at >= loops_.size() || loops_[at].entity != m.entity) continue;
    Loop& loop = loops_[at];
    for (int i = 0; i < 3; ++i) loop.position[i] = m.position[i];
    if (!loop.handle) continue;  // (it does not play)
    auto placed = placed_.find(loop.handle);
    if (placed != placed_.end())
      for (int i = 0; i < 3; ++i) placed->second.position[i] = m.position[i];
  }
}

void SoundSystem::StopWorld() {
  Traced t(this, SoundCall::StopWorld);
  for (auto& entry : placed_) Stop(entry.first, true);
  placed_.clear();
  loops_.clear(), loopCues_.clear();
  mixer_.HushPlace();
  goneLoops_ = 0;  // (no running sound is left: the most ever counted stays, for the tests)
  listening_ = false;
  worldOn_ = true;  // (a world ended: the next one's sounds are on, whatever a score screen switched off)
}

// What the game's curves by "CameraDistance" and "Duck" give now (decibels). The camera's
// distance is to the place it looks at (0x8ac226); before a game's camera has said where it is,
// the value the game's settings file starts it with (576.76: about -12 dB by the one curve there is).
float SoundSystem::ByCamera(const std::vector<uint32_t>& curves) const {
  float distance = 576.76f;
  if (listening_) {
    const float e[3] = {focus_[0] - eye_[0], focus_[1] - eye_[1], focus_[2] - eye_[2]};
    distance = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
  }
  float decibels = 0;
  for (uint32_t offset : curves) {
    auto it = curves_.find(offset);
    if (it != curves_.end()) decibels += it->second.At(it->second.variable == "Duck" ? duck_ : distance);
  }
  return decibels;
}

// Every playing sound that follows the camera or the duck, and every playing sound of the world,
// gets its loudness (and its side) again.
// (All the voices are placed under one lock; the sounds with none left are forgotten.)
void SoundSystem::ApplyGains() {
  placings_.clear();
  auto add = [this](int handle, float left, float right, float under = 0) {
    auto voices = handles_.find(handle);
    if (voices == handles_.end()) return;
    for (int v : voices->second) placings_.push_back({v, left, right, false, under});
  };
  const PlaceMap map = placeOn_ ? Map() : PlaceMap{};
  for (const auto& [handle, curves] : byCamera_) {
    const float g = Linear(ByCamera(curves));
    add(handle, g, g);
  }
  for (const auto& [handle, p] : placed_) {
    float left = 1, right = 1;
    Heard(p.curves, p.position, &left, &right);
    add(handle, left, right, UnderWater(map, p.position));
  }
  mixer_.PlaceAll(&placings_);
  // (the same order again, each sound's answers beside each other)
  size_t at = 0;
  auto alive = [this, &at](int handle) {
    auto voices = handles_.find(handle);
    if (voices == handles_.end()) return false;
    bool any = false;
    for (size_t n = voices->second.size(); n > 0; --n) any = placings_[at++].alive || any;
    return any;
  };
  for (auto it = byCamera_.begin(); it != byCamera_.end();) it = alive(it->first) ? std::next(it) : byCamera_.erase(it);
  for (auto it = placed_.begin(); it != placed_.end();) it = alive(it->first) ? std::next(it) : placed_.erase(it);
}

// The sounds' loudness again (ApplyGains); then a running sound of the world that has come into
// hearing starts, one that has gone out of it ends.
void SoundSystem::UpdateWorld() {
  ApplyGains();
  if (!worldOn_) return;  // (switched off: no running sound starts)
  const float e[3] = {focus_[0] - eye_[0], focus_[1] - eye_[1], focus_[2] - eye_[2]};
  const float eyeDistance = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
  fullCues_.clear();
  // (a cue found full is not asked for again in this round: a base has many of one kind)
  auto full = [this](const CueRef& ref) {
    return !fullCues_.empty() && ref.cue && ref.taken == banksTaken_ && std::find(fullCues_.begin(), fullCues_.end(), ref.Number()) != fullCues_.end();
  };
  for (size_t i = 0; i < loops_.size(); ++i) {
    Loop& loop = loops_[i];
    if (loop.hum < 0) loop.hum = IsHumCategory(CategoryOfCue(loopCues_[i].bank, loopCues_[i].cue)) ? 1 : 0;
    auto placed = loop.handle ? placed_.find(loop.handle) : placed_.end();
    if (placed == placed_.end()) {
      const bool may = MayStartLoop(loop.position, eyeDistance) && !(loop.hum == 1 && humsTrimmed_ && eyeDistance > kHumWithin) && !full(loopCues_[i].ref);
      loop.handle = may ? PlayCue(loopCues_[i].bank, loopCues_[i].cue, false, loop.position, &loopCues_[i].ref) : 0;  // 0 while it cannot be heard
      continue;
    }
    float left = 1, right = 1;
    if (Heard(placed->second.curves, loop.position, &left, &right) < kHeardFrom || (loop.hum == 1 && humsTrimmed_ && eyeDistance > kHumEnds)) {
      Stop(loop.handle, false);
      placed_.erase(placed);
      loop.handle = 0;
    }
  }
}

// The category of a cue's first sound (-1: none), and whether a category is one of the game's
// "ActiveLoops...": the hums of working buildings (see kHumTrim).
int SoundSystem::CategoryOfCue(const std::string& bankName, const std::string& cueName) {
  Bank* bank = GetBank(bankName);
  if (!bank) return -1;
  auto it = bank->info.cues.find(Lower(cueName));
  if (it == bank->info.cues.end() || it->second.sounds.empty()) return -1;
  int sound = it->second.sounds[0];
  if (sound < 0 || sound >= static_cast<int>(bank->info.sounds.size())) return -1;
  int category = bank->info.sounds[static_cast<size_t>(sound)].category;
  return category < static_cast<int>(categories_.size()) ? category : -1;
}
bool SoundSystem::IsHumCategory(int category) const {
  return category >= 0 && category < static_cast<int>(categories_.size()) &&
         categories_[static_cast<size_t>(category)].name.compare(0, 11, "ActiveLoops") == 0;
}

// A unit's running sound may start only while the camera is near and has the unit in view (see
// at Heard). "In view" is taken here as within six tenths of the shown width of the place the
// camera looks at: ours, in place of the original's list of what the camera's view holds.
bool SoundSystem::MayStartLoop(const float position[3], float eyeDistance) const {
  if (!listening_ || eyeDistance > 200.0f) return false;
  const float dx = position[0] - focus_[0], dz = position[2] - focus_[2];
  return std::sqrt(dx * dx + dz * dz) <= std::max(1.0f, zoom_ * 0.6f);
}

void SoundSystem::Start(int handle) {
  Traced t(this, SoundCall::Start);
  t.call.number = handle;
  auto it = handles_.find(handle);
  if (it == handles_.end()) return;
  for (int v : it->second) mixer_.Start(v);
}

// Stopped at once, a ducking voice lets go of the duck at once (FA exe 0x8ab471: only one that
// ducked); stopped softly, when its sound has ended (Update).
void SoundSystem::Stop(int handle, bool immediate) {
  Traced t(this, SoundCall::Stop);
  t.call.number = handle, t.call.flag = immediate;
  auto it = handles_.find(handle);
  if (it == handles_.end()) return;
  for (int v : it->second) mixer_.Stop(v, immediate);
  auto ducking = std::find(ducking_.begin(), ducking_.end(), handle);
  if (immediate && ducking != ducking_.end()) ducking_.erase(ducking), PopDuck(false);
}

// Everything stops, and the duck is gone at once (the original's StopAllSounds, 0x8ab624).
void SoundSystem::StopAll() {
  Traced t(this, SoundCall::StopAll);
  mixer_.StopAll();
  ducking_.clear();
  PopDuck(true);
}

void SoundSystem::Duck(int handle) {
  Traced t(this, SoundCall::Duck);
  t.call.number = handle;
  if (!handle) return;
  if (duckCount_ == 0 && duckLength_ > 0) duckState_ = 1, duckTime_ = 0;  // (PushDuck, 0x8ab020: the next frame moves it)
  ++duckCount_;
  ducking_.push_back(handle);
}

// One ducking voice less (PopDuck, 0x8ab070): with the last one the duck comes back over its
// length. `all`: none at once, the duck gone (the original's StopAllSounds and SetVolume).
void SoundSystem::PopDuck(bool all) {
  if (all) {
    duckCount_ = 0, duckState_ = 0;
    if (duck_ != 0) duck_ = 0, ApplyGains();
    return;
  }
  if (duckCount_ == 0) return;
  if (--duckCount_ == 0 && duckLength_ > 0) duckState_ = 2, duckTime_ = 0;
}

// As the original's frame (CUserSoundManager::UpdateDuck 0x8ab670, then its loop over the
// scripts' sounds): the ramp first, straight in time; then the ducking voices that have ended let
// go, so the duck comes back from the next frame. A push while it comes back starts it down again
// from nothing, and a pop while it goes down starts it back from full: so the original.
void SoundSystem::Update(float seconds) {
  Traced t(this, SoundCall::Update);
  t.call.f[0] = seconds;
  beatCues_.clear();
  {
    std::unique_lock<std::mutex> lock(askedLock_);
    if (languageAsked_) {
      const std::string language = std::move(asked_);
      languageAsked_ = false;
      lock.unlock();
      SetLanguage(language);
    }
  }
  remasteredOn_ = remasteredAsked_ && !remasteredPlace_.book.empty();
  if (remasteredOn_ && !remastered_) StartRemastered();
  if (const bool on = placeAsked_ && ground_; on != placeOn_) {
    mixer_.SetPlaceOn(placeOn_ = on);
    if (on)  // (what sounds already: its place, without an echo of the middle of it)
      for (const auto& [handle, p] : placed_)
        if (auto voices = handles_.find(handle); voices != handles_.end())
          for (int v : voices->second) mixer_.SetVoicePlace(v, PlaceOf(p.position, true));
  }
  if (duckState_ != 0) {
    duckTime_ = std::min(duckTime_ + std::max(0.0f, seconds), duckLength_);
    const float v = duckTime_ / duckLength_;
    duck_ = duckState_ == 2 ? 1 - v : v;
    if (duckTime_ >= duckLength_) duckState_ = 0;
    ApplyGains();
  }
  for (auto it = ducking_.begin(); it != ducking_.end();) {
    if (Playing(*it)) {
      ++it;
      continue;
    }
    it = ducking_.erase(it);
    PopDuck(false);
  }
}

bool SoundSystem::Playing(int handle) {
  auto it = handles_.find(handle);
  if (it == handles_.end()) return false;
  for (int v : it->second)
    if (mixer_.Alive(v)) return true;
  return false;
}

bool SoundSystem::Placement(int handle, float* left, float* right) {
  auto it = handles_.find(handle);
  if (it == handles_.end()) return false;
  for (int v : it->second)
    if (mixer_.PlaceOf(v, left, right)) return true;
  return false;
}

int SoundSystem::CategoryByName(const std::string& name) const {
  std::string key = Lower(name);
  for (size_t i = 0; i < categories_.size(); ++i)
    if (Lower(categories_[i].name) == key) return static_cast<int>(i);
  return -1;
}

void SoundSystem::UpdateCategories() {
  std::vector<float> gains(categories_.size(), 1.0f);
  std::vector<bool> paused(categories_.size(), false);
  for (size_t i = 0; i < categories_.size(); ++i) {
    float g = 1;
    bool p = false;
    int guard = 0;
    for (int c = static_cast<int>(i); c >= 0 && c < static_cast<int>(categories_.size()) && guard < 64; c = categories_[static_cast<size_t>(c)].parent, ++guard) {
      g *= Linear(categories_[static_cast<size_t>(c)].volume) * userVolume_[static_cast<size_t>(c)];
      p = p || paused_[static_cast<size_t>(c)];
    }
    gains[i] = g, paused[i] = p;
  }
  mixer_.SetCategories(gains, paused);
}

// (As the original, 0x8aaf60: setting a category's volume ends the duck at once, even for a
// category that is not there; the voices that ducked then let go of nothing.)
bool SoundSystem::SetVolume(const std::string& category, float volume) {
  Traced t(this, SoundCall::Volume);
  if (t.on) t.call.a = category, t.call.f[0] = volume;
  PopDuck(true);
  int c = CategoryByName(category);
  if (c < 0) return false;
  userVolume_[static_cast<size_t>(c)] = std::max(0.0f, volume);
  UpdateCategories();
  return true;
}

bool SoundSystem::GetVolume(const std::string& category, float* volume) const {
  int c = CategoryByName(category);
  if (c < 0) return false;
  *volume = userVolume_[static_cast<size_t>(c)];
  return true;
}

bool SoundSystem::Pause(const std::string& category, bool pause) {
  Traced t(this, SoundCall::Pause);
  if (t.on) t.call.a = category, t.call.flag = pause;
  int c = CategoryByName(category);
  if (c < 0) return false;
  paused_[static_cast<size_t>(c)] = pause;
  UpdateCategories();
  return true;
}

int SoundSystem::ResumeAll() {
  Traced t(this, SoundCall::ResumeAll);
  int n = 0;
  for (size_t i = 0; i < paused_.size(); ++i)
    if (paused_[i]) paused_[i] = false, ++n;
  if (n) UpdateCategories();
  return n;
}

bool SoundSystem::OpenDevice() {
  if (!device_) device_ = OpenOutputDevice(&mixer_);
  return device_ != nullptr;
}

void SoundSystem::RunWithoutDevice() {
  if (!device_) device_ = OpenSilentDevice(&mixer_);
}

std::string SoundSystem::DeviceState() const { return device_ ? device_->State() : std::string(); }

void SoundSystem::CloseDevice() { device_.reset(); }

}  // namespace moho::ui::sound
