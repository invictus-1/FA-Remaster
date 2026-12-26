#include "textures.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

#include "core/vfs.h"
#include "dds.h"
#include "hitch_log.h"  // [hitches]
#include "jobs.h"
#include "linalg.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

gfx::Texture Solid(gfx::Device* device, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  const uint8_t pixel[4] = {r, g, b, a};
  gfx::TextureDesc d;
  d.width = d.height = 1;
  d.format = gfx::Format::RGBA8;
  d.data = pixel;
  d.dataSize = 4;
  return device->CreateTexture(d);
}

// Leaves out the `drop` largest sizes of a one-layer texture larger than 256 whose file has the
// smaller ones (the texture detail setting): the image then starts at the next size down.
void DropLargest(DdsImage* image, int drop) {
  if (drop <= 0 || image->layers != 1 || image->cube) return;
  const bool blocks = gfx::IsBlockCompressed(image->format);
  const size_t unit = static_cast<size_t>(gfx::BytesPerPixelOrBlock(image->format));
  if (!unit) return;
  size_t skip = 0;
  int k = 0;
  while (k < drop && image->mips - k > 1 && std::max(image->width >> k, image->height >> k) > 256) {
    const size_t w = static_cast<size_t>(std::max(1, image->width >> k)), h = static_cast<size_t>(std::max(1, image->height >> k));
    skip += (blocks ? (w + 3) / 4 * ((h + 3) / 4) : w * h) * unit;
    ++k;
  }
  if (!k || skip >= image->dataSize) return;
  image->data += skip;
  image->dataSize -= skip;
  image->width = std::max(1, image->width >> k);
  image->height = std::max(1, image->height >> k);
  image->mips -= k;
}

// [texcap] How many of its largest sizes to leave out: the detail setting's, or as many as bring its larger side down to
// `cap` (0: no cap), whichever is more.
int DropCount(const DdsImage& image, int detail, int cap) {
  int over = 0;
  if (cap > 0)
    while ((std::max(image.width, image.height) >> over) > cap) ++over;
  return std::max(detail, over);
}

// [partread] A streamed texture's small levels read alone: a kind's five 4K pictures are 22 MB each, of which a streamed one is
// made from the last 0.35 (Chris, 2026-12-25: 33 to 138 MB read in the frame a kind was first seen, 13 to 62 ms). What is read is
// put together as a picture file of its own, its sizes the small ones', marked in the header's unused words: made as it is, and
// known as one whose full size is another (Streamed).
constexpr std::string_view kSmallMark = "FARSMALL";
constexpr size_t kSmallMarkAt = 32;  // (the first of the header's eleven unused words)
bool SmallPart(std::string_view file) { return file.size() > 128 && file.compare(kSmallMarkAt, kSmallMark.size(), kSmallMark) == 0; }

// How many levels DropLargest leaves out of a picture of these sizes when asked for `drop`.
int LevelsLeftOut(int width, int height, int mips, int drop) {
  int k = 0;
  while (k < drop && mips - k > 1 && std::max(width >> k, height >> k) > 256) ++k;
  return k;
}

// The small picture out of a file's first bytes and its last ones; none where the file is not what it takes: a flat picture whose
// levels follow one another to the very end, smaller at `streamCap` than its full size here is.
std::optional<std::string> SmallOf(const std::string& head, const std::string& tail, uint64_t fileSize, int detail, int cap, int streamCap) {
  auto word = [&](size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, head.data() + at, 4);
    return v;
  };
  if (head.size() < 148 || head.compare(0, 4, "DDS ") != 0) return std::nullopt;
  const uint32_t w = word(16), h = word(12), levels = word(28);
  if (!w || !h || w > 16384 || h > 16384 || levels < 2 || levels > 15) return std::nullopt;
  DdsImage sizes;
  sizes.width = static_cast<int>(w), sizes.height = static_cast<int>(h), sizes.mips = static_cast<int>(levels);
  const int k = LevelsLeftOut(sizes.width, sizes.height, sizes.mips, DropCount(sizes, detail, streamCap));
  if (k == LevelsLeftOut(sizes.width, sizes.height, sizes.mips, DropCount(sizes, detail, cap))) return std::nullopt;  // (not streamed: whole)
  const size_t header = head.compare(84, 4, "DX10") == 0 ? 148 : 128;
  std::string out = head.substr(0, header);
  const uint32_t smallW = std::max(w >> k, 1u), smallH = std::max(h >> k, 1u), smallLevels = levels - static_cast<uint32_t>(k);
  std::memcpy(out.data() + 12, &smallH, 4);
  std::memcpy(out.data() + 16, &smallW, 4);
  std::memcpy(out.data() + 28, &smallLevels, 4);
  std::memcpy(out.data() + kSmallMarkAt, kSmallMark.data(), kSmallMark.size());
  out += tail;  // (more than it needs yet: ParseDds says how much that is)
  DdsImage image;
  std::string error;
  if (!ParseDds(out, &image, &error) || image.cube || image.layers != 1 || !image.converted.empty() || image.mips != static_cast<int>(smallLevels))
    return std::nullopt;
  const size_t unit = static_cast<size_t>(gfx::BytesPerPixelOrBlock(image.format));
  const bool blocks = gfx::IsBlockCompressed(image.format);
  uint64_t whole = 0;
  for (uint32_t m = 0; m < levels; ++m) {
    const uint64_t x = std::max(w >> m, 1u), y = std::max(h >> m, 1u);
    whole += (blocks ? (x + 3) / 4 * ((y + 3) / 4) : x * y) * unit;
  }
  const size_t need = image.dataSize;
  if (header + whole != fileSize || need > tail.size()) return std::nullopt;
  out.erase(header, tail.size() - need);
  return out;
}

// A file's own bytes, all of them. The mark is ours alone: one that a file brings along itself is blanked, or its whole size would
// be made as if it were the small part.
std::optional<std::string> ReadWhole(const moho::Vfs& vfs, const std::string& key) {
  auto file = vfs.ReadFile(key);
  if (file && SmallPart(*file)) std::fill_n(file->begin() + kSmallMarkAt, kSmallMark.size(), '\0');
  return file;
}

// A picture's file as it will be made (`streamCap` > 0: small, where its full size is larger): the whole of it, or its small part.
std::optional<std::string> ReadPicture(const moho::Vfs& vfs, const std::string& key, int detail, int cap, int streamCap) {
  if (streamCap > 0) {
    // (the levels up to `streamCap` across at a byte a pixel, as BC7, BC5 and BC3 have it; what takes more is read whole)
    const uint64_t tail = static_cast<uint64_t>(streamCap) * static_cast<uint64_t>(streamCap) * 4 / 3 + 256;
    const auto info = vfs.GetFileInfo(key);
    if (info && !info->isFolder && info->size > tail * 3) {
      if (info->isReadOnly) {  // (in an archive: unpacked whole in any case, so once, and the small part cut out of that)
        auto whole = ReadWhole(vfs, key);
        if (whole && whole->size() == info->size)
          if (auto small = SmallOf(whole->substr(0, 148), whole->substr(static_cast<size_t>(info->size - tail)), info->size, detail, cap, streamCap)) return small;
        return whole;
      }
      const auto parts = vfs.ReadParts(key, {{0, 148}, {info->size - tail, tail}});
      if (parts && parts->size() == 2 && (*parts)[1].size() == tail)  // (shorter: the file has changed since it was listed)
        if (auto small = SmallOf((*parts)[0], (*parts)[1], info->size, detail, cap, streamCap)) return small;
    }
  }
  return ReadWhole(vfs, key);
}

// [seasons] The bytes of a texture's largest levels, for as many levels as it takes to come down to `width` (0: it
// cannot: not that much larger by whole levels, or its file lacks them); `levels` how many that is.
size_t BytesAbove(const DdsImage& image, int width, int* levels) {
  *levels = 0;
  const size_t unit = static_cast<size_t>(gfx::BytesPerPixelOrBlock(image.format));
  if (!unit || image.layers != 1 || image.cube) return 0;
  const bool blocks = gfx::IsBlockCompressed(image.format);
  size_t skip = 0;
  int k = 0;
  while ((image.width >> k) > width && image.mips - k > 1) {
    const size_t w = static_cast<size_t>(std::max(1, image.width >> k)), h = static_cast<size_t>(std::max(1, image.height >> k));
    skip += (blocks ? (w + 3) / 4 * ((h + 3) / 4) : w * h) * unit;
    ++k;
  }
  if ((image.width >> k) != width || skip >= image.dataSize) return 0;
  *levels = k;
  return skip;
}

}  // namespace

std::shared_mutex& FilesLock() {
  static std::shared_mutex lock;
  return lock;
}

TextureCache::TextureCache(gfx::Device* device, const moho::Vfs* vfs) : device_(device), vfs_(vfs) {
  white_ = Solid(device, 255, 255, 255, 255);
  black_ = Solid(device, 0, 0, 0, 0);
  flatNormal_ = Solid(device, 128, 128, 255, 128);
  uint8_t faces[6 * 4];
  for (int i = 0; i < 6; ++i) {
    faces[i * 4] = 110;
    faces[i * 4 + 1] = 130;
    faces[i * 4 + 2] = 150;
    faces[i * 4 + 3] = 255;
  }
  gfx::TextureDesc cube;
  cube.width = cube.height = 1;
  cube.layers = 6;
  cube.cube = true;
  cube.format = gfx::Format::RGBA8;
  cube.data = faces;
  cube.dataSize = sizeof faces;
  greyCube_ = device->CreateTexture(cube);
}

// [hitches] FetchLater's files: a queue read one after another by a thread of its own; what was read waits in `ready`
// until ReadFile takes it, what cannot be read is kept in `failed`.
struct TextureCache::Later {
  std::mutex mutex;
  std::condition_variable wake, done;
  std::deque<std::string> queue;
  std::string reading;  // (the file being read now)
  std::unordered_map<std::string, std::string> ready;
  std::unordered_set<std::string> failed;
  std::unordered_set<std::string> taken;  // (read and taken by a ReadFile since, or read by another instead)
  bool stop = false;
  std::thread thread;
  bool Knows(const std::string& key) const {
    return ready.count(key) || failed.count(key) || reading == key || std::find(queue.begin(), queue.end(), key) != queue.end();
  }
  void Run(const moho::Vfs* vfs) {
    std::unique_lock<std::mutex> lock(mutex);
    for (;;) {
      wake.wait(lock, [&] { return stop || !queue.empty(); });
      if (stop) return;
      reading = std::move(queue.front());
      queue.pop_front();
      const std::string key = reading;
      lock.unlock();
      // (the engine's file layer opens a file of its own for each read: reads may run beside the main thread's, as Fetch's)
      std::optional<std::string> bytes;
      {
        const std::shared_lock<std::shared_mutex> files(FilesLock());  // [landmaker]
        if (vfs->Exists(key)) bytes = ReadWhole(*vfs, key);
      }
      lock.lock();
      if (bytes) ready.emplace(key, std::move(*bytes));
      else failed.insert(key);
      reading.clear();
      done.notify_all();
    }
  }
  // The bytes of a file asked for (waiting while it is being read); none where it was never asked for, cannot be read,
  // or is still queued (taken out of the queue: the caller reads it itself).
  std::optional<std::string> Take(const std::string& key) {
    std::unique_lock<std::mutex> lock(mutex);
    done.wait(lock, [&] { return reading != key; });
    auto it = ready.find(key);
    if (it != ready.end()) {
      std::optional<std::string> out(std::move(it->second));
      ready.erase(it);
      taken.insert(key);
      return out;
    }
    auto q = std::find(queue.begin(), queue.end(), key);
    if (q != queue.end()) {
      queue.erase(q);
      taken.insert(key);  // (read by the caller instead)
    }
    return std::nullopt;
  }
};

// [spikes] MakeAhead's jobs: asked for on the frames' thread, worked on by two threads of their own (the file, the image, the
// device's PrepareTexture), finished on the frames' thread (MakeAheadStep, or a Get that wants one).
struct TextureCache::Making {
  struct Job {
    std::string key;
    int detail = 0;
    int cap = 0;                       // ([texcap] a unit's texture: its largest side at most; 0 none)
    std::optional<std::string> bytes;  // (what Fetch had read already, handed over when asked)
    Later* fetching = nullptr;         // (FetchLater has it or is reading it: taken from there)
    bool begun = false, done = false;
    bool missing = false;              // (no such file)
    std::string error;                 // (its image could not be read, or the device refused it)
    std::unique_ptr<gfx::Device::Prepared> prepared;
    size_t dataSize = 0;
    int streamCap = 0;          // [texstream] made at this side at most when that is smaller than its full size (0: as ever)
    bool streamed = false;      // (it was: its full size is another)
    int side = 0;               // (its larger side as made)
    int width = 0, height = 0, mips = 0;  // ([texstream] its sizes as made)
    uint32_t upgradeOf = 0;     // [texstream] the full size of this streamed texture (a handle's id), to be swapped in
  };
  mutable std::mutex mutex;
  std::condition_variable wake, done;
  std::deque<Job*> queue, later;                              // (not begun, in the order asked; `later` once `queue` is done)
  std::unordered_map<std::string, std::unique_ptr<Job>> jobs;  // (asked for, not finished)
  std::deque<std::string> order;                              // (the keys in the order asked: finished in it)
  bool stop = false;
  std::vector<std::thread> threads;
  void Run(const moho::Vfs* vfs, gfx::Device* device) {
    std::unique_lock<std::mutex> lock(mutex);
    for (;;) {
      wake.wait(lock, [&] { return stop || !queue.empty() || !later.empty(); });
      if (stop) return;
      std::deque<Job*>& from = queue.empty() ? later : queue;
      Job* job = from.front();
      from.pop_front();
      job->begun = true;
      lock.unlock();
      std::optional<std::string> file = std::move(job->bytes);
      if (!file && job->fetching) file = job->fetching->Take(job->key);
      // ([texstream] a full size's key is marked; its upgradeOf is the frames' thread's alone)
      const std::string path = job->key.compare(0, 6, "\001full ") == 0 ? job->key.substr(6) : job->key;
      if (!file) {
        const std::shared_lock<std::shared_mutex> files(FilesLock());  // [landmaker]
        if (vfs->Exists(path)) file = ReadPicture(*vfs, path, job->detail, job->cap, job->streamCap);  // [partread]
      } else if (SmallPart(*file) && job->streamCap <= 0) {  // [partread] (read small, and streaming switched off since)
        const std::shared_lock<std::shared_mutex> files(FilesLock());
        file = ReadWhole(*vfs, path);
      }
      if (!file) {
        job->missing = true;
      } else {
        DdsImage image;
        if (!ParseDds(*file, &image, &job->error)) {
          if (job->error.empty()) job->error = "not a picture";
        } else {
          const int drop = DropCount(image, job->detail, job->cap);
          if (SmallPart(*file)) {  // [partread] (as small as it is to be)
            job->streamed = true;
          } else if (job->streamCap > 0) {  // [texstream] (smaller than its full size: made small, and said so)
            DdsImage small = image, whole = image;
            DropLargest(&small, DropCount(image, job->detail, job->streamCap));
            DropLargest(&whole, drop);
            job->streamed = small.width != whole.width || small.height != whole.height;
            image = job->streamed ? small : whole;
          } else {
            DropLargest(&image, drop);
          }
          job->side = std::max(image.width, image.height);
          job->width = image.width, job->height = image.height, job->mips = image.mips;
          job->dataSize = image.dataSize;
          job->prepared = device->PrepareTexture(image.Desc());
          if (!job->prepared) job->error = "the device refused it";
        }
      }
      file.reset();
      lock.lock();
      job->done = true;
      done.notify_all();
    }
  }
};

void TextureCache::EnsureMaking() {
  if (making_) return;
  making_ = std::make_unique<Making>();
  Making* m = making_.get();
  const moho::Vfs* vfs = vfs_;
  gfx::Device* device = device_;
  for (int i = 0; i < 2; ++i) m->threads.emplace_back([m, vfs, device] { m->Run(vfs, device); });
}

int TextureCache::StreamCap(const std::string& key) const {  // [texstream]
  if (!streaming || streamLow <= 0 || !UnitTexture(key)) return 0;
  return unitCap > 0 ? std::min(unitCap, streamLow) : streamLow;
}

void TextureCache::MakeAhead(const std::vector<std::string>& paths, bool later) {
  EnsureMaking();
  bool any = false;
  {
    std::lock_guard<std::mutex> lock(making_->mutex);
    for (const std::string& path : paths) {
      std::string key = moho::Vfs::Normalize(path);
      if (key.empty() || cache_.count(key) || making_->jobs.count(key)) continue;
      auto job = std::make_unique<Making::Job>();
      job->key = key;
      job->detail = detail;
      job->cap = UnitTexture(key) ? unitCap : 0;  // [texcap]
      job->streamCap = StreamCap(key);           // [texstream]
      auto fetched = fetched_.find(key);
      if (fetched != fetched_.end()) {  // (read already by Fetch: handed over)
        job->bytes = std::move(fetched->second);
        fetched_.erase(fetched);
      } else if (later_) {
        std::lock_guard<std::mutex> lockLater(later_->mutex);
        if (later_->Knows(key)) job->fetching = later_.get();
      }
      (later ? making_->later : making_->queue).push_back(job.get());
      making_->order.push_back(key);
      making_->jobs.emplace(std::move(key), std::move(job));
      any = true;
    }
  }
  if (any) making_->wake.notify_all();
}

// (a job done: its texture made from what the threads prepared, into the cache; messages as Get's own; the job let go of.
// The caller holds no lock; the job must be done.)
gfx::Texture TextureCache::FinishAhead(const std::string& key) {
  std::unique_ptr<Making::Job> job;
  {
    std::lock_guard<std::mutex> lock(making_->mutex);
    auto it = making_->jobs.find(key);
    if (it == making_->jobs.end() || !it->second->done) return {};
    job = std::move(it->second);
    making_->jobs.erase(it);
  }
  if (job->upgradeOf) {  // [texstream] a streamed texture's full size: swapped in behind its handle, the small one kept
    auto s = streamed_.find(job->upgradeOf);
    gfx::Texture fresh = job->prepared ? device_->FinishTexture(std::move(job->prepared)) : gfx::Texture{};
    // (its id another's since, or the detail setting another: not this one's full size)
    if (s != streamed_.end() && job->key.compare(6, std::string::npos, s->second.key) != 0) s = streamed_.end();
    if (s == streamed_.end() || s->second.full || s->second.pending || job->detail != detail) {  // (another detail: asked again)
      if (fresh) device_->Destroy(fresh);
      if (s != streamed_.end()) s->second.asked = false;
      return {};
    }
    Streamed& e = s->second;
    e.asked = false;
    if (!fresh) {  // (its file or the card would not: not asked for again for 600 frames)
      e.retryAt = streamFrame_ + 600;
      return {};
    }
    e.pending = fresh;
    e.pendingBytes = job->dataSize;
    e.fullW = job->width, e.fullH = job->height, e.fullMips = job->mips;
    if (!SwapUp(job->upgradeOf, e)) pendingSwaps_.push_back(job->upgradeOf);
    return {};
  }
  gfx::Texture t;
  if (job->missing) {
    fprintf(stderr, "render: texture %s: file not found\n", key.c_str());
  } else if (!job->error.empty() && !job->prepared) {
    fprintf(stderr, "render: texture %s: %s\n", key.c_str(), job->error.c_str());
  } else {
    const auto start = std::chrono::steady_clock::now();
    t = device_->FinishTexture(std::move(job->prepared));
    if (HitchLog::on) {  // (one that took long: named, its device's parts under it)
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      if (ms > 1) HitchLog::Add("texture finished " + key, ms, 1);
    }
    if (!t) fprintf(stderr, "render: texture %s: the device refused it\n", key.c_str());
    else bytes += job->dataSize, madeAheadBytes += job->dataSize;
    if (t && job->streamed) {  // [texstream]
      Streamed& e = streamed_[t.id];
      e.key = key;
      e.smallSide = job->side;
      e.smallBytes = job->dataSize;
      ++streamedSmall;
    }
  }
  ++madeAhead;
  cache_.emplace(key, t);
  return t;
}

int TextureCache::MakeAheadStep(double budgetMs) {
  if (!making_) return 0;
  const auto start = std::chrono::steady_clock::now();
  int finished = 0;
  for (;;) {
    std::string key;
    {
      std::lock_guard<std::mutex> lock(making_->mutex);
      // (the first done in the order asked; one taken by a Get meanwhile is gone from the jobs)
      while (!making_->order.empty() && !making_->jobs.count(making_->order.front())) making_->order.pop_front();
      for (auto it = making_->order.begin(); it != making_->order.end(); ++it) {
        auto job = making_->jobs.find(*it);
        if (job == making_->jobs.end() || !job->second->done) continue;
        key = *it;
        making_->order.erase(it);
        break;
      }
      if (key.empty()) break;
    }
    FinishAhead(key);
    ++finished;
    if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() >= budgetMs) break;
  }
  if (finished && HitchLog::on)
    HitchLog::Add("textures made ahead: " + std::to_string(finished) + " finished, " + std::to_string(AheadLeft()) + " to come",
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
  return finished;
}

bool TextureCache::Ahead(const std::string& path) const {
  if (!making_) return false;
  std::lock_guard<std::mutex> lock(making_->mutex);
  return making_->jobs.count(moho::Vfs::Normalize(path)) > 0;
}

size_t TextureCache::AheadLeft() const {
  if (!making_) return 0;
  std::lock_guard<std::mutex> lock(making_->mutex);
  return making_->jobs.size();
}

TextureCache::~TextureCache() {
  if (streaming && (streamUps || streamedSmall))  // [texstream] (what it did, for a game's log)
    printf("render: texture streaming: %d small at the end, %d full; %zu swapped up, %zu down; %zu still to swap\n", streamedSmall,
           streamedFull, streamUps, streamDowns, pendingSwaps_.size());
  if (making_) {  // [spikes] (its threads stopped first: a job may be taking a file from FetchLater's)
    {
      std::lock_guard<std::mutex> lock(making_->mutex);
      making_->stop = true;
    }
    making_->wake.notify_all();
    for (std::thread& t : making_->threads)
      if (t.joinable()) t.join();
    making_.reset();  // (what was prepared and not finished let go of, while the device is there)
  }
  if (!later_) return;
  {
    std::lock_guard<std::mutex> lock(later_->mutex);
    later_->stop = true;
  }
  later_->wake.notify_all();
  if (later_->thread.joinable()) later_->thread.join();
}

void TextureCache::FetchLater(const std::vector<std::string>& paths) {
  if (!later_) {
    later_ = std::make_unique<Later>();
    Later* later = later_.get();
    const moho::Vfs* vfs = vfs_;
    later_->thread = std::thread([later, vfs] { later->Run(vfs); });
  }
  bool any = false;
  {
    std::lock_guard<std::mutex> lock(later_->mutex);
    for (const std::string& path : paths) {
      std::string key = moho::Vfs::Normalize(path);
      if (key.empty() || cache_.count(key) || fetched_.count(key) || later_->Knows(key) || (making_ && Ahead(key))) continue;  // ([spikes] Ahead)
      later_->taken.erase(key);
      later_->queue.push_back(std::move(key));
      any = true;
    }
  }
  if (any) later_->wake.notify_one();
}

int TextureCache::Arrived(const std::string& path) {
  const std::string key = moho::Vfs::Normalize(path);
  if (cache_.count(key) || fetched_.count(key)) return 1;
  if (!later_) return 0;
  std::lock_guard<std::mutex> lock(later_->mutex);
  return later_->ready.count(key) ? 1 : later_->failed.count(key) ? -1 : later_->taken.count(key) ? 2 : 0;
}

bool TextureCache::Made(const std::string& path) const { return cache_.count(moho::Vfs::Normalize(path)) > 0; }

bool TextureCache::Exists(const std::string& path) const { return vfs_ && vfs_->Exists(moho::Vfs::Normalize(path)); }  // [groundtier]

gfx::Texture TextureCache::FromDds(std::string_view file, const char* what) { return Make(file, what, 0); }

bool TextureCache::UnitTexture(const std::string& path) {  // [texcap]
  return path.rfind("/preview/", 0) == 0 || path.find("/units/") != std::string::npos;
}

gfx::Texture TextureCache::Make(std::string_view file, const char* what, int drop, int cap) {
  DdsImage image;
  std::string error;
  if (!ParseDds(file, &image, &error)) {
    fprintf(stderr, "render: texture %s: %s\n", what, error.c_str());
    return {};
  }
  DropLargest(&image, DropCount(image, drop, cap));
  gfx::Texture t = device_->CreateTexture(image.Desc());
  if (!t) fprintf(stderr, "render: texture %s: the device refused it\n", what);
  else bytes += image.dataSize, sides_[t.id] = {image.width, image.height, image.mips};
  return t;
}

bool TextureCache::Size(gfx::Texture texture, int* width, int* height, int* mips) const {
  const auto at = sides_.find(texture.id);
  if (!texture || at == sides_.end()) return false;
  *width = at->second.width, *height = at->second.height, *mips = at->second.mips;
  return true;
}

gfx::Texture TextureCache::Layers(const std::vector<std::string>& paths, std::vector<bool>* present) {
  HitchLog::Scope made("texture set", paths.empty() ? std::string() : paths[0] + " and " + std::to_string(paths.size() - 1) + " more");  // [hitches]
  present->assign(paths.size(), false);
  DdsImage first;
  std::vector<uint8_t> all;
  size_t each = 0;
  bool mixed = false;  // [seasons] (sizes that differed, read at the smallest)
  // [snowhitch] the files read side by side, a group at a time on the cores' jobs (the engine's file layer opens a file of its
  // own for each read), each group laid in before the next is read: the same set, in a third of the time (the ground's set of
  // 23 4k pictures read the first frame of a cold game: 1.0-1.6 s serially)
  const size_t group = static_cast<size_t>(Jobs::Shared().Workers()) + 1;
  std::vector<std::optional<std::string>> files;
  for (size_t i = 0; i < paths.size(); ++i) {
    if (i % group == 0) {
      const size_t n = std::min(group, paths.size() - i);
      files.assign(n, std::nullopt);
      Jobs::Shared().Run(static_cast<int>(n), [&](int k) {
        const std::string& path = paths[i + static_cast<size_t>(k)];
        if (!path.empty()) files[static_cast<size_t>(k)] = vfs_->ReadFile(path);
      });
    }
    if (paths[i].empty()) continue;
    std::optional<std::string>& file = files[i % group];
    DdsImage image;
    std::string error;
    if (!file || !ParseDds(*file, &image, &error) || image.cube) continue;
    DropLargest(&image, detail);
    // [seasons] a set whose sizes differ (a season's material at its 4k tier among 8k ones): read at the smallest's
    // size, the larger ones from that size down where their files hold it (those already laid in cut down as well)
    if (each && image.format == first.format && image.width != first.width && image.width * first.height == image.height * first.width) {
      int levels = 0;
      if (image.width > first.width) {
        const size_t skip = BytesAbove(image, first.width, &levels);
        if (skip) {
          image.data += skip;
          image.dataSize -= skip;
          image.width = first.width;
          image.height = first.height;
          image.mips -= levels;
        }
      } else if (const size_t skip = BytesAbove(first, image.width, &levels); skip && first.dataSize - skip == image.dataSize) {
        std::vector<uint8_t> cut(image.dataSize * paths.size(), 0);
        for (size_t j = 0; j < i; ++j)
          if ((*present)[j]) std::memcpy(cut.data() + image.dataSize * j, all.data() + each * j + skip, image.dataSize);
        all.swap(cut);
        each = image.dataSize;
        first.width = image.width;
        first.height = image.height;
        first.mips -= levels;
        first.dataSize = each;
      }
      mixed = mixed || image.width == first.width;
    }
    // [snowthin] a one-channel picture (BC4) in a set of two-channel ones (BC5): its channel in both (a BC5 block is two BC4
    // blocks, red then green; the levels' blocks in the same order)
    std::vector<uint8_t> widened;
    if (each && first.format == gfx::Format::BC5 && image.format == gfx::Format::BC4 && image.dataSize * 2 == each) {
      widened.resize(each);
      for (size_t b = 0; b + 8 <= image.dataSize; b += 8) {
        std::memcpy(widened.data() + b * 2, image.data + b, 8);
        std::memcpy(widened.data() + b * 2 + 8, image.data + b, 8);
      }
      image.data = widened.data();
      image.dataSize = each;
      image.format = gfx::Format::BC5;
    }
    if (!each) {
      first = image;
      each = image.dataSize;
      all.assign(each * paths.size(), 0);
    } else if (image.width != first.width || image.height != first.height || image.format != first.format || image.mips != first.mips ||
               image.dataSize != each) {
      fprintf(stderr, "render: %s: not of the size and kind of the others of its set; left out\n", paths[i].c_str());
      continue;
    }
    std::memcpy(all.data() + each * i, image.data, each);
    (*present)[i] = true;
  }
  if (!each) return {};
  if (mixed) printf("render: a set of %zu layers of different sizes read at %d pixels, its smallest\n", paths.size(), first.width);
  gfx::TextureDesc td;
  td.width = first.width;
  td.height = first.height;
  td.mips = first.mips;
  td.layers = static_cast<int>(paths.size());
  td.format = first.format;
  td.data = all.data();
  td.dataSize = all.size();
  bytes += all.size();
  return device_->CreateTexture(td);
}

namespace {

// The direction a pixel of a cube map's face looks in (the faces in the order +x, -x, +y, -y, +z,
// -z; u to the right and v down across the face, each -1..1), not of unit length.
Vec3 CubeDirection(int face, float u, float v) {
  switch (face) {
    case 0: return {1, -v, -u};
    case 1: return {-1, -v, u};
    case 2: return {u, 1, v};
    case 3: return {u, -1, -v};
    case 4: return {u, -v, 1};
    default: return {-u, -v, -1};
  }
}

// The sky cube's small levels (faces of 32 pixels and less) made anew, each pixel the light of the
// whole sky as a surface of that level's roughness gathers it about that direction, in place of
// the 2 x 2 averages (which know nothing of the neighbouring faces: the blurriest level was six
// flat colours with hard edges between them). The lighting reads level roughness x 8 for what a
// surface mirrors and level 8 for the light from all sides, so level L is gathered with the lobe
// of roughness L / 8: weight cos^e about the direction, e = (2 / roughness^4 - 2) / 4 and never
// under 1 (the plain cosine of light from all sides). Gathered from the 16 pixel level in linear
// light, each of its pixels by the piece of sky it covers.
void PrefilterSky(std::vector<std::vector<uint8_t>> levels[6], int width) {
  int from = -1;
  for (size_t l = 0; l < levels[0].size(); ++l)
    if ((width >> l) == 16) from = static_cast<int>(l);
  if (from < 1) return;  // (a cube smaller than that: left as it is)
  struct Sample {
    Vec3 direction;
    float light[3];  // linear
    float covers;    // the piece of sky the pixel covers
  };
  std::vector<Sample> sky;
  sky.reserve(6 * 16 * 16);
  for (int f = 0; f < 6; ++f)
    for (int y = 0; y < 16; ++y)
      for (int x = 0; x < 16; ++x) {
        const float u = (static_cast<float>(x) + 0.5f) / 8 - 1, v = (static_cast<float>(y) + 0.5f) / 8 - 1;
        const uint8_t* p = &levels[f][static_cast<size_t>(from)][(static_cast<size_t>(y) * 16 + static_cast<size_t>(x)) * 4];
        Sample s;
        s.direction = Normalize(CubeDirection(f, u, v));
        for (int c = 0; c < 3; ++c) s.light[c] = std::pow(static_cast<float>(p[c]) / 255.0f, 2.2f);
        s.covers = 1 / std::pow(1 + u * u + v * v, 1.5f);
        sky.push_back(s);
      }
  for (size_t l = 0; l < levels[0].size(); ++l) {
    const int size = width >> l;
    if (size > 32 || size < 1) continue;
    const float roughness = std::min(static_cast<float>(l) / 8.0f, 1.0f), a2 = roughness * roughness * roughness * roughness;
    const float e = std::max((2 / std::max(a2, 1e-4f) - 2) * 0.25f, 1.0f);
    for (int f = 0; f < 6; ++f)
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
          const float half = static_cast<float>(size) * 0.5f;
          const Vec3 d = Normalize(CubeDirection(f, (static_cast<float>(x) + 0.5f) / half - 1, (static_cast<float>(y) + 0.5f) / half - 1));
          float sum[3] = {0, 0, 0}, weights = 0;
          for (const Sample& s : sky) {
            const float facing = Dot(d, s.direction);
            if (facing <= 0) continue;
            const float w = (e == 1.0f ? facing : std::pow(facing, e)) * s.covers;
            sum[0] += s.light[0] * w;
            sum[1] += s.light[1] * w;
            sum[2] += s.light[2] * w;
            weights += w;
          }
          uint8_t* q = &levels[f][l][(static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4];
          for (int c = 0; c < 3; ++c)
            q[c] = static_cast<uint8_t>(std::min(std::pow(weights > 0 ? sum[c] / weights : 0.0f, 1 / 2.2f) * 255.0f + 0.5f, 255.0f));
        }
  }
}

}  // namespace

gfx::Texture TextureCache::SkyCube(const std::string& path) {
  if (path.empty()) return greyCube_;
  const std::string key = "sky:" + moho::Vfs::Normalize(path);
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second;
  gfx::Texture result = greyCube_;
  DdsImage image;
  std::string error;
  auto file = vfs_->ReadFile(moho::Vfs::Normalize(path));
  if (!file || !ParseDds(*file, &image, &error) || !image.cube || image.width != image.height) {
    fprintf(stderr, "render: sky cube %s: %s\n", path.c_str(), !file ? "file not found" : error.empty() ? "not a cube map" : error.c_str());
  } else {
    // every face as RGBA, then each level from the one above by averaging 2 x 2 pixels
    std::vector<uint8_t> all, face, next;
    std::vector<std::vector<uint8_t>> levels[6];  // per face, per level
    int mips = 0;
    bool ok = true;
    for (int layer = 0; layer < 6 && ok; ++layer) {
      ok = DecodeRgba(image, layer, &face);
      mips = 0;
      for (int size = image.width; ok && size >= 1; size /= 2, ++mips) {
        levels[layer].push_back(face);
        if (size == 1) {
          ++mips;
          break;
        }
        const int half = size / 2;
        next.resize(static_cast<size_t>(half) * static_cast<size_t>(half) * 4);
        for (int y = 0; y < half; ++y)
          for (int x = 0; x < half; ++x)
            for (int c = 0; c < 4; ++c) {
              const size_t a = (static_cast<size_t>(2 * y) * static_cast<size_t>(size) + static_cast<size_t>(2 * x)) * 4 + static_cast<size_t>(c);
              const size_t row = static_cast<size_t>(size) * 4;
              next[(static_cast<size_t>(y) * static_cast<size_t>(half) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] =
                  static_cast<uint8_t>((face[a] + face[a + 4] + face[a + row] + face[a + row + 4] + 2) / 4);
            }
        face.swap(next);
      }
    }
    if (ok) {
      const auto t0 = std::chrono::steady_clock::now();
      PrefilterSky(levels, image.width);
      printf("render: sky cube %s: its blurred levels gathered in %.0f ms\n", path.c_str(),
             std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    for (int layer = 0; layer < 6 && ok; ++layer)
      for (const std::vector<uint8_t>& level : levels[layer]) all.insert(all.end(), level.begin(), level.end());
    if (ok) {
      gfx::TextureDesc d;
      d.width = d.height = image.width;
      d.mips = mips;
      d.layers = 6;
      d.cube = true;
      d.format = gfx::Format::RGBA8;
      d.data = all.data();
      d.dataSize = all.size();
      gfx::Texture t = device_->CreateTexture(d);
      if (t) result = t;
    } else {
      fprintf(stderr, "render: sky cube %s: its pixel format cannot be decoded\n", path.c_str());
    }
  }
  cache_.emplace(key, result);
  return result;
}

void TextureCache::Fetch(const std::vector<std::string>& paths) {
  std::vector<std::string> wanted;
  std::vector<Making::Job*> held;  // [freshkinds] (for each of `wanted` its job, or none)
  for (const std::string& path : paths) {
    std::string key = moho::Vfs::Normalize(path);
    if (key.empty() || cache_.count(key) || fetched_.count(key) || std::find(wanted.begin(), wanted.end(), key) != wanted.end()) continue;
    // [spikes] One being made ahead is left to its own threads. [freshkinds] One only asked for, not begun, is read here with the
    // others and the bytes handed to its job: a Get takes such a job over and read its file alone on the frames' thread. Its job
    // is out of the queue meanwhile, so that no thread reads the same file beside this.
    Making::Job* job = nullptr;
    if (making_) {
      std::lock_guard<std::mutex> lock(making_->mutex);
      const auto it = making_->jobs.find(key);
      if (it != making_->jobs.end()) {
        if (it->second->begun || it->second->bytes) continue;
        job = it->second.get();
      }
    }
    if (later_) {  // [hitches] (one FetchLater has read or is reading: ReadFile takes it; one still queued is read here)
      std::lock_guard<std::mutex> lock(later_->mutex);
      if (later_->ready.count(key) || later_->reading == key) continue;
      auto q = std::find(later_->queue.begin(), later_->queue.end(), key);
      if (q != later_->queue.end()) {
        later_->queue.erase(q);
        later_->taken.insert(key);  // (read here instead)
      }
    }
    if (job) {
      std::lock_guard<std::mutex> lock(making_->mutex);
      if (job->begun) continue;  // (a thread has taken it since)
      for (std::deque<Making::Job*>* q : {&making_->queue, &making_->later}) q->erase(std::remove(q->begin(), q->end(), job), q->end());
    }
    held.push_back(job);
    wanted.push_back(std::move(key));
  }
  if (wanted.empty()) return;
  HitchLog::Scope made("files read ahead:", std::to_string(wanted.size()));  // [hitches]
  // (the engine's file layer opens a file of its own for each read: reads may run side by side)
  std::vector<std::optional<std::string>> read(wanted.size());
  std::vector<std::pair<int, int>> caps;  // [partread] (each one's largest side as a unit's texture, and as a streamed one)
  for (const std::string& key : wanted) {
    const bool picture = key.size() > 4 && key.compare(key.size() - 4, 4, ".dds") == 0;
    caps.emplace_back(UnitTexture(key) ? unitCap : 0, picture ? StreamCap(key) : 0);
  }
  Jobs::Shared().Run(static_cast<int>(wanted.size()), [&](int i) {
    const std::string& key = wanted[static_cast<size_t>(i)];
    if (vfs_->Exists(key)) read[static_cast<size_t>(i)] = ReadPicture(*vfs_, key, detail, caps[static_cast<size_t>(i)].first, caps[static_cast<size_t>(i)].second);
  });
  if (HitchLog::on) {  // [partread] (how much was read: the time goes by it)
    size_t sum = 0;
    for (const auto& r : read) sum += r ? r->size() : 0;
    char text[48];
    snprintf(text, sizeof text, " (%.1f MB)", static_cast<double>(sum) / 1048576.0);
    made.Append(text);
  }
  bool any = false;
  {  // [freshkinds] (the jobs back in the queue, first in it, with what was read; one whose file is not there finds that out itself)
    std::unique_lock<std::mutex> lock;
    if (making_) lock = std::unique_lock<std::mutex>(making_->mutex);
    for (size_t i = wanted.size(); i-- > 0;) {
      if (!held[i]) continue;
      held[i]->bytes = std::move(read[i]);
      read[i].reset();
      making_->queue.push_front(held[i]);
      any = true;
    }
  }
  if (any) making_->wake.notify_all();
  for (size_t i = 0; i < wanted.size(); ++i)
    if (read[i]) fetched_.emplace(std::move(wanted[i]), std::move(*read[i]));
}

std::optional<std::string> TextureCache::ReadFile(const std::string& path) {
  std::optional<std::string> file = Taken(path);
  if (file && SmallPart(*file)) return ReadWhole(*vfs_, moho::Vfs::Normalize(path));  // [partread] (who asks for a file gets the whole of it)
  return file;
}

std::optional<std::string> TextureCache::Taken(const std::string& path, int smallAt) {
  const std::string key = moho::Vfs::Normalize(path);
  auto it = fetched_.find(key);
  if (it == fetched_.end()) {
    if (later_)  // [hitches] (read ahead without waiting: FetchLater)
      if (std::optional<std::string> got = later_->Take(key)) return got;
    return ReadPicture(*vfs_, key, detail, UnitTexture(key) ? unitCap : 0, smallAt);  // [partread]
  }
  std::optional<std::string> out(std::move(it->second));
  fetched_.erase(it);
  return out;
}

void TextureCache::LetGoFetched(const std::string& path) { fetched_.erase(moho::Vfs::Normalize(path)); }  // [sidefiles]

namespace {
thread_local bool tOptional = false;  // [logsink] (GetOptional: a missing file is information)
}  // namespace

void TextureCache::Drop(const std::string& path) {  // [rocks]
  const std::string key = moho::Vfs::Normalize(path);
  fetched_.erase(key);
  const auto it = cache_.find(key);
  if (it == cache_.end()) return;
  if (it->second) {
    if (const auto sides = sides_.find(it->second.id); sides != sides_.end()) bytes -= std::min(bytes, sides->second.bytes), sides_.erase(sides);
    if (const auto s = streamed_.find(it->second.id); s != streamed_.end()) {  // [texstream] (its other size too)
      if (s->second.other) device_->Destroy(s->second.other);
      if (s->second.pending) device_->Destroy(s->second.pending);
      if (s->second.full) bytes -= std::min(bytes, s->second.fullBytes), --streamedFull;
      else --streamedSmall;
      streamed_.erase(s);  // (a full size still being made finds no record, and is let go of)
    }
    device_->Destroy(it->second);
  }
  cache_.erase(it);
}

gfx::Texture TextureCache::GetOptional(const std::string& path, gfx::Texture fallback) {
  tOptional = true;
  const gfx::Texture t = Get(path, fallback);
  tOptional = false;
  return t;
}

// [texstream] (textures.h) A full size made swapped in, the small one kept; Size() then tells the full one's sizes.
bool TextureCache::SwapUp(uint32_t id, Streamed& e) {
  if (!e.pending || !device_->SwapTextures(gfx::Texture{id}, e.pending)) return false;
  e.other = e.pending;
  e.pending = {};
  e.full = true;
  e.fullBytes = e.pendingBytes;
  bytes += e.pendingBytes;
  if (const auto sd = sides_.find(id); sd != sides_.end() && e.fullW > 0) {
    e.smallW = sd->second.width, e.smallH = sd->second.height, e.smallMips = sd->second.mips;
    sd->second.width = e.fullW, sd->second.height = e.fullH, sd->second.mips = e.fullMips;
  }
  ++streamUps, ++streamedFull, --streamedSmall;
  return true;
}

// [texstream] (textures.h) Its full size asked for: a job of its own on the making threads, ahead of those made ahead (a model
// on screen wants it now); its key the path's with a mark no path has, so that a Get of the path never takes it.
void TextureCache::Want(gfx::Texture texture, float pixels) {
  if (!texture || streamed_.empty()) return;
  auto s = streamed_.find(texture.id);
  if (s == streamed_.end()) return;
  Streamed& e = s->second;
  e.wanted = streamFrame_;
  if (e.full || e.asked || e.pending || streamFrame_ < e.retryAt || pixels * streamMargin <= static_cast<float>(e.smallSide)) return;
  EnsureMaking();
  std::string key = std::string("\001full ") + e.key;
  {
    std::lock_guard<std::mutex> lock(making_->mutex);
    if (auto there = making_->jobs.find(key); there != making_->jobs.end()) {  // (one asked for by a texture of that path let go of since)
      there->second->upgradeOf = texture.id;
      e.asked = true;
      return;
    }
  }
  auto job = std::make_unique<Making::Job>();
  job->key = std::move(key);
  job->detail = detail;
  job->cap = unitCap;  // (a unit's texture: streamed ones are)
  job->upgradeOf = texture.id;
  {
    std::lock_guard<std::mutex> lock(making_->mutex);
    making_->queue.push_front(job.get());
    making_->order.push_front(job->key);
    making_->jobs.emplace(job->key, std::move(job));
  }
  e.asked = true;
  making_->wake.notify_all();
}

void TextureCache::StreamStep(bool shortOfRoom) {
  ++streamFrame_;
  if (streamed_.empty()) return;
  MakeAheadStep(1.0);  // (the full sizes made since: swapped in, in FinishAhead; with what is made ahead as ever)
  for (size_t i = 0; i < pendingSwaps_.size();) {  // (those refused before: tried again)
    const auto s = streamed_.find(pendingSwaps_[i]);
    if (s == streamed_.end() || !s->second.pending || SwapUp(s->first, s->second)) {
      pendingSwaps_[i] = pendingSwaps_.back();
      pendingSwaps_.pop_back();
    } else {
      ++i;
    }
  }
  if (!(shortOfRoom || streamShortTest) || !streamedFull) return;
  // the full ones longest unwanted (two seconds at least, at 60 a second) back to their small size, a few a frame
  constexpr uint64_t kUnwanted = 120;
  constexpr int kMostAFrame = 8;
  std::vector<std::pair<uint64_t, uint32_t>> idle;
  for (const auto& [id, e] : streamed_)
    if (e.full && e.other && e.wanted + kUnwanted < streamFrame_) idle.emplace_back(e.wanted, id);
  if (idle.empty()) return;
  const size_t n = std::min(idle.size(), static_cast<size_t>(kMostAFrame));
  std::partial_sort(idle.begin(), idle.begin() + static_cast<std::ptrdiff_t>(n), idle.end());
  for (size_t i = 0; i < n; ++i) {
    Streamed& e = streamed_[idle[i].second];
    if (!device_->SwapTextures(gfx::Texture{idle[i].second}, e.other)) continue;
    device_->Destroy(e.other);  // (it holds the full size now: let go of once the card is done with it)
    e.other = {};
    e.full = false;
    if (const auto sd = sides_.find(idle[i].second); sd != sides_.end() && e.smallW > 0)
      sd->second.width = e.smallW, sd->second.height = e.smallH, sd->second.mips = e.smallMips;
    bytes -= std::min(bytes, e.fullBytes);
    ++streamDowns, --streamedFull, ++streamedSmall;
  }
}

int TextureCache::SwapTest(int* refused) {  // [texstream]
  int swapped = 0;
  *refused = 0;
  for (auto& [key, t] : cache_) {
    if (!t || streamed_.count(t.id)) continue;  // (a streamed one: its sizes are streaming's)
    const auto file = ReadFile(key);
    if (!file) continue;
    const size_t before = bytes;
    const auto oldSides = sides_.find(t.id);
    const bool hadSides = oldSides != sides_.end();
    const Sides kept = hadSides ? oldSides->second : Sides{};
    // (MOHO64_SWAP_TEST_DROP=<n>: made with n more of its largest sizes left out, so that the swap shows: the test of the test)
    static const int drop = std::getenv("MOHO64_SWAP_TEST_DROP") ? std::atoi(std::getenv("MOHO64_SWAP_TEST_DROP")) : 0;
    const gfx::Texture fresh = Make(*file, key.c_str(), detail + drop, UnitTexture(key) ? unitCap : 0);
    if (!fresh) continue;
    sides_.erase(fresh.id);
    bytes = before;
    if (device_->SwapTextures(t, fresh)) ++swapped;
    else ++*refused;
    if (hadSides) sides_[t.id] = kept;
    device_->Destroy(fresh);
  }
  return swapped;
}

gfx::Texture TextureCache::Get(const std::string& path, gfx::Texture fallback) {
  if (path.empty()) return fallback;
  std::string key = moho::Vfs::Normalize(path);
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second ? it->second : fallback;
  if (making_) {  // [spikes] asked for ahead (MakeAhead): waited for and finished here; one not begun is made here as below
    std::unique_lock<std::mutex> lock(making_->mutex);
    auto job = making_->jobs.find(key);
    if (job != making_->jobs.end() && !job->second->begun) {
      Making::Job* j = job->second.get();
      for (std::deque<Making::Job*>* q : {&making_->queue, &making_->later}) {
        auto at = std::find(q->begin(), q->end(), j);
        if (at != q->end()) q->erase(at);
      }
      std::optional<std::string> given = std::move(j->bytes);
      making_->jobs.erase(job);
      lock.unlock();
      if (given) fetched_.emplace(key, std::move(*given));  // (what it was handed: ReadFile below takes it)
    } else if (job != making_->jobs.end()) {
      HitchLog::Scope waited("texture made ahead, waited for:", key);
      making_->done.wait(lock, [&] { return job->second->done; });
      lock.unlock();
      const gfx::Texture t = FinishAhead(key);
      return t ? t : fallback;
    }
  }
  gfx::Texture t;
  HitchLog::Scope made("texture", key);  // [hitches]
  const size_t before = bytes;
  const auto start = std::chrono::steady_clock::now();
  auto file = Taken(key, StreamCap(key));  // [partread]
  if (file && SmallPart(*file) && StreamCap(key) <= 0) file = ReadWhole(*vfs_, key);  // (read small, and streaming switched off since)
  if (file) {
    const auto read = std::chrono::steady_clock::now();
    const int cap = UnitTexture(key) ? unitCap : 0;  // ([texcap])
    const int small = StreamCap(key);                 // [texstream]
    int side = 0;
    bool streamedNow = false;
    const bool part = SmallPart(*file);  // [partread]
    if (small > 0) {  // (made small when that is smaller than its full size)
      DdsImage image;
      std::string error;
      if (ParseDds(*file, &image, &error)) {
        DdsImage whole = image;
        if (!part) {
          DropLargest(&image, DropCount(image, detail, small));
          DropLargest(&whole, DropCount(whole, detail, cap));
        }
        streamedNow = part || image.width != whole.width || image.height != whole.height;
        side = std::max(image.width, image.height);
      }
    }
    t = part ? Make(*file, key.c_str(), 0) : Make(*file, key.c_str(), detail, streamedNow ? small : cap);
    if (t && streamedNow) {
      Streamed& e = streamed_[t.id];
      e.key = key;
      e.smallSide = side;
      e.smallBytes = bytes - before;
      ++streamedSmall;
    }
    if (const auto sides = t ? sides_.find(t.id) : sides_.end(); sides != sides_.end()) sides->second.bytes = bytes - before;  // [rocks]
    if (HitchLog::on) {  // [hitches] (its size, and how much of its time was reading the file)
      char size[64];
      snprintf(size, sizeof size, " (%.1f MB, read in %.1f ms)", static_cast<double>(bytes - before) / 1048576.0,
               std::chrono::duration<double, std::milli>(read - start).count());
      made.Append(size);
    }
  } else if (tOptional) {
    printf("render: texture %s: not there (optional)\n", key.c_str());
  } else {
    fprintf(stderr, "render: texture %s: file not found\n", key.c_str());
  }
  cache_.emplace(std::move(key), t);
  return t ? t : fallback;
}

}  // namespace render
