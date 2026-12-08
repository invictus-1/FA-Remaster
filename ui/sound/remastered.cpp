#include "sound/remastered.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>

#include "core/hostfs.h"
#include "core/log.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace moho::ui::sound {

namespace {

constexpr char kEnding[] = ".farsound";
constexpr char kWay[] = "way 1";  // another number whenever remaster.cpp or makers.cpp sound different: all is made again

std::filesystem::path PathOf(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }

struct Head {  // of a file of what is made; 16 bit samples after it
  char what[8] = {'F', 'A', 'R', 'S', 'N', 'D', '1', 0};
  int32_t channels = 1;
  float gain = 1;
  int64_t frames = 0;
};

bool Open(const std::string& path, RemasteredSounds::Made* made) {
  const std::shared_ptr<const MappedFile> file = MappedFile::Open(path);
  Head h;
  if (!file || file->size() < sizeof h) return false;
  std::memcpy(&h, file->data(), sizeof h);
  if (std::memcmp(h.what, Head().what, sizeof h.what) != 0 || h.channels < 1 || h.channels > 2 || h.frames < 1 || !(h.gain > 0 && h.gain < 100)) return false;
  const size_t bytes = file->size() - sizeof h;
  if (static_cast<uint64_t>(h.frames) != bytes / (2 * static_cast<size_t>(h.channels))) return false;
  made->wave = std::make_shared<MappedWave>(file, sizeof h, bytes);
  made->wave->channels = h.channels, made->wave->rate = Mixer::kRate, made->wave->frames = h.frames;
  made->gain = h.gain;
  return true;
}

std::string FileOf(const Samples& s) {
  Head h;
  h.channels = s.channels, h.gain = s.gain, h.frames = s.frames();
  std::string out(sizeof h + s.data.size() * 2, 0);
  std::memcpy(out.data(), &h, sizeof h);
  for (size_t i = 0; i < s.data.size(); ++i) {
    const int16_t v = static_cast<int16_t>(std::lround(std::clamp(s.data[i], -1.0f, 1.0f) * 32767));
    std::memcpy(out.data() + sizeof h + i * 2, &v, 2);
  }
  return out;
}

}  // namespace

RemasteredSounds::RemasteredSounds(Place place, std::map<std::string, Bank> banks, std::map<std::string, bool> loops)
    : place_(std::move(place)), banks_(std::move(banks)), loops_(std::move(loops)), thread_([this] { Run(); }) {}

RemasteredSounds::~RemasteredSounds() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    quit_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void RemasteredSounds::Run() {
#if defined(_WIN32)
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
  int64_t seen = -1;
  while (!quit_) {
    const auto stat = hostfs::Stat(place_.book);
    const int64_t now = stat ? stat->writeTime : 0;
    // (its time is in whole seconds: one changed within the last second is read again)
    const bool fresh = now != seen || std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()) - now < 2;
    seen = now;
    if (fresh) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        busy_ = true;
      }
      if (ReadBook()) MakeAll();
    }
    std::unique_lock<std::mutex> lock(mutex_);
    busy_ = false;
    done_.notify_all();
    if (!place_.watch) return;
    wake_.wait_for(lock, std::chrono::milliseconds(700), [this] { return quit_.load(); });
  }
}

// False: it is the one read already, or cannot be read (then all stays as it was).
bool RemasteredSounds::ReadBook() {
  std::string text = hostfs::ReadFile(place_.book).value_or("");
  if (text.empty() || text == text_) return false;
  SoundBook book;
  if (!book.Read(text)) {
    Logf(LogLevel::Warning, "moho64ui: sound: the book of remastered sounds %s cannot be read", place_.book.c_str());
    return false;
  }
  text_ = std::move(text);
  book_ = std::move(book);
  std::lock_guard<std::mutex> lock(mutex_);
  variety_.clear();
  for (const auto& [name, s] : book_.sounds)
    if (!(s.variety == SoundVariety())) variety_[name] = s.variety;
  for (auto it = ready_.begin(); it != ready_.end();) it = book_.waves.count(it->first) ? std::next(it) : ready_.erase(it);
  return true;
}

const WaveEntry* RemasteredSounds::EntryOf(const std::string& wave, const Bank** bank) const {
  const size_t mark = wave.find('#');
  const auto at = banks_.find(wave.substr(0, mark));
  if (mark == std::string::npos || at == banks_.end()) return nullptr;
  const size_t index = static_cast<size_t>(std::strtoul(wave.c_str() + mark + 1, nullptr, 10));
  if (index >= at->second.info.entries.size()) return nullptr;
  const WaveEntry& e = at->second.info.entries[index];
  if (e.tag != 0 || e.bits != 16 || e.channels < 1 || e.channels > 2 || e.rate < 1000 || e.length < 64 || e.offset + e.length > at->second.file->size()) return nullptr;
  *bank = &at->second;
  return &e;
}

std::shared_ptr<const Samples> RemasteredSounds::Layer(const std::string& from, std::string* hash) {
  Samples s;
  if (from.compare(0, 4, "own:") == 0) {
    const auto bytes = hostfs::ReadFile(OwnFile(hostfs::CleanPath(place_.book.substr(0, place_.book.find_last_of("/\\") + 1) + "."), from));
    std::string why;
    if (!bytes || !ReadWav(*bytes, &s, &why)) return nullptr;
    *hash = WaveHash(bytes->data(), bytes->size());
  } else {
    const Bank* bank = nullptr;
    const WaveEntry* e = EntryOf(from, &bank);
    if (!e) return nullptr;
    *hash = WaveHash(bank->file->data() + e->offset, e->length);
    s = Plain(reinterpret_cast<const int16_t*>(bank->file->data() + e->offset), e->channels, e->rate, e->length / static_cast<uint32_t>(2 * e->channels));
  }
  return std::make_shared<const Samples>(std::move(s));
}

void RemasteredSounds::MakeAll() {
  const auto t0 = std::chrono::steady_clock::now();
  std::error_code wrong;
  std::filesystem::create_directories(PathOf(place_.made), wrong);
  Counts counts;
  std::set<std::string> kept;
  std::map<std::string, std::pair<std::string, std::shared_ptr<const Samples>>> layers;  // each read once: its hash and samples
  for (const auto& [wave, w] : book_.waves) {
    if (quit_) return;
    const Bank* bank = nullptr;
    const WaveEntry* e = EntryOf(wave, &bank);
    const std::string source = e ? WaveHash(bank->file->data() + e->offset, e->length) : "";
    bool ours = e && (source == w.source || (place_.watch && w.source.empty()));  // (Takumi's own book of its first days says none)
    const auto loop = loops_.find(wave);
    const bool loops = loop != loops_.end() && loop->second;
    std::string name = std::string(kWay) + source + (loops ? " loops " : " ") + RecipeText(w.recipe);
    for (const SoundLayer& l : w.recipe.layers) {
      if (!ours || !l.on || l.from.compare(0, 5, "made:") == 0) continue;
      auto [at, fresh] = layers.try_emplace(l.from);
      if (fresh) at->second.second = Layer(l.from, &at->second.first);
      ours = at->second.second != nullptr;
      name += " " + at->second.first;
    }
    Made made;
    if (ours && w.recipe.Any()) {
      const std::string file = WaveHash(name.data(), name.size()) + kEnding, path = place_.made + "/" + file;
      kept.insert(file);
      if (!Open(path, &made)) {
        const Samples plain = Plain(reinterpret_cast<const int16_t*>(bank->file->data() + e->offset), e->channels, e->rate, e->length / static_cast<uint32_t>(2 * e->channels));
        const std::string bytes = FileOf(Remaster(plain, w.recipe, loops, [&layers](const std::string& from) {
          const auto at = layers.find(from);
          return at == layers.end() ? nullptr : at->second.second;
        }));
        if (hostfs::WriteFile(path + ".new", bytes) && hostfs::RenameOver(path + ".new", path)) Open(path, &made);
        ++counts.made;
      }
    } else if (!ours) {
      ++counts.strange;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (made.wave) ready_[wave] = made, ++counts.ready;
    else ready_.erase(wave);
    counts_ = counts;
  }
  // (what no recipe names any more; one that still plays stays until the next time)
  for (const std::string& file : hostfs::ListDirectory(place_.made))
    if (file.size() > sizeof kEnding && file.compare(file.size() - (sizeof kEnding - 1), std::string::npos, kEnding) == 0 && !kept.count(file)) std::filesystem::remove(PathOf(place_.made + "/" + file), wrong);
  Logf(LogLevel::Info, "moho64ui: sound: %d remastered sounds ready, %d of them made now, %d left alone (their wave is another one), in %.0f ms", counts.ready, counts.made, counts.strange,
       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

bool RemasteredSounds::Find(const std::string& wave, Made* made) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto at = ready_.find(wave);
  if (at == ready_.end()) return false;
  *made = at->second;
  return true;
}
SoundVariety RemasteredSounds::VarietyOf(const std::string& sound) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto at = variety_.find(sound);
  return at == variety_.end() ? SoundVariety() : at->second;
}
void RemasteredSounds::Wait() {
  std::unique_lock<std::mutex> lock(mutex_);
  done_.wait(lock, [this] { return !busy_; });
}
RemasteredSounds::Counts RemasteredSounds::counts() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return counts_;
}

}  // namespace moho::ui::sound
