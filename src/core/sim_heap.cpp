#include "core/sim_heap.h"

#include "core/hostfs.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#ifdef __APPLE__
#include <cstdlib>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <unistd.h>
extern "C" char** environ;
#endif
#endif

namespace moho::simheap {
namespace {

inline void Relax() {
#if defined(__x86_64__) || defined(_M_X64)
  __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm64__)
  asm volatile("yield" ::: "memory");
#else
  std::this_thread::yield();
#endif
}

constexpr size_t kSpan = 64 * 1024;
constexpr uint32_t kSpans = static_cast<uint32_t>(kReserve / kSpan);
constexpr int kSmallClasses = 64;                // 16, 32, ... 1024
constexpr int kClasses = kSmallClasses + 16;     // then four steps per doubling up to 16384
constexpr size_t kMaxSmall = 16384;
constexpr uint32_t kBins = 64;                   // free runs of 1 .. 63 spans by length, longer ones in bin 0
constexpr size_t kCommitStep = size_t{4} << 20;

enum State : uint8_t { kNone = 0, kSmall, kLarge, kFreeRun };

struct Span {
  void* free;        // freed blocks of this span
  uint32_t used;     // small: blocks handed out
  uint32_t fresh;    // small: blocks never handed out yet start here
  uint32_t next, prev;  // small: the heap's spans with room; a free run: its bin (0: none)
  uint32_t run;      // large / free run: its length, in its first and its last span
  uint8_t cls;
  uint8_t owner;
  State state;
  bool listed;
};
static_assert(sizeof(Span) == 32);

struct Heap {
  uint32_t cur[kClasses];      // the span blocks are taken from
  uint32_t partial[kClasses];  // others with room
  std::atomic<void*> remote;   // blocks freed by other heaps' threads
  char pad[64];
};

struct Header {
  std::atomic<uint32_t> lock;  // the span runs
  uint32_t firstSpan;          // the first span after the bookkeeping
  uint32_t top;                // spans from here on were never used
  uint32_t freeSpans;
  size_t committed;            // bytes from kBase on
  void* roots[kRoots];
  uint32_t bins[kBins];
  Heap heaps[kHeaps];
};

constexpr size_t kTableAt = (sizeof(Header) + kSpan - 1) / kSpan * kSpan;
constexpr size_t kTableSize = size_t{kSpans} * sizeof(Span);

inline Header& H() { return *reinterpret_cast<Header*>(kBase); }
inline Span& S(uint32_t i) { return reinterpret_cast<Span*>(kBase + kTableAt)[i]; }
inline char* At(uint32_t i) { return reinterpret_cast<char*>(kBase + size_t{i} * kSpan); }
inline uint32_t Of(const void* p) { return static_cast<uint32_t>((reinterpret_cast<uintptr_t>(p) - kBase) / kSpan); }

inline size_t ClassSize(int c) {
  if (c < kSmallClasses) return static_cast<size_t>(c + 1) * 16;
  const int d = (c - kSmallClasses) / 4, q = (c - kSmallClasses) % 4;
  return (size_t{1024} << d) + (size_t{256} << d) * (q + 1);
}
inline int ClassOf(size_t n) {  // 1 <= n <= kMaxSmall
  if (n <= 1024) return static_cast<int>((n - 1) / 16);
  const int d = 63 - __builtin_clzll(n - 1) - 10;  // 1024 << d < n <= 2048 << d
  return kSmallClasses + d * 4 + static_cast<int>((n - 1 - (size_t{1024} << d)) / (size_t{256} << d));
}
inline uint32_t Capacity(int c) { return static_cast<uint32_t>(kSpan / ClassSize(c)); }

bool Commit(uintptr_t at, size_t n) {
#ifdef _WIN32
  return VirtualAlloc(reinterpret_cast<void*>(at), n, MEM_COMMIT, PAGE_READWRITE) != nullptr;
#else
  return mprotect(reinterpret_cast<void*>(at), n, PROT_READ | PROT_WRITE) == 0;
#endif
}

struct RunLock {
  RunLock() {
    while (H().lock.exchange(1, std::memory_order_acquire)) Relax();
  }
  ~RunLock() { H().lock.store(0, std::memory_order_release); }
};

void BinAdd(uint32_t at, uint32_t n) {  // (the lock is held)
  Span &a = S(at), &z = S(at + n - 1);
  a.state = z.state = kFreeRun;
  a.run = z.run = n;
  uint32_t& head = H().bins[n < kBins ? n : 0];
  a.prev = 0;
  a.next = head;
  if (head) S(head).prev = at;
  head = at;
  H().freeSpans += n;
}
void BinTake(uint32_t at) {
  Span& a = S(at);
  const uint32_t n = a.run;
  if (a.prev) S(a.prev).next = a.next;
  else H().bins[n < kBins ? n : 0] = a.next;
  if (a.next) S(a.next).prev = a.prev;
  a.state = S(at + n - 1).state = kNone;
  H().freeSpans -= n;
}

uint32_t TakeRun(uint32_t n, State state) {  // 0: out of memory
  RunLock l;
  Header& h = H();
  uint32_t at = 0;
  for (uint32_t b = n; b < kBins && !at; ++b) at = h.bins[b];
  if (!at)
    for (uint32_t i = h.bins[0]; i; i = S(i).next)
      if (S(i).run >= n) { at = i; break; }
  if (at) {
    const uint32_t len = S(at).run;
    BinTake(at);
    if (len > n) BinAdd(at + n, len - n);
  } else {
    if (n > kSpans - h.top) return 0;
    const size_t need = size_t{h.top + n} * kSpan;
    if (need > h.committed) {
      size_t to = (need + kCommitStep - 1) / kCommitStep * kCommitStep;
      if (to > kReserve) to = kReserve;
      if (!Commit(kBase + h.committed, to - h.committed)) return 0;
      h.committed = to;
    }
    at = h.top;
    h.top += n;
  }
  S(at).run = S(at + n - 1).run = n;
  S(at).state = S(at + n - 1).state = state;
  return at;
}

void GiveRun(uint32_t at, uint32_t n) {
  RunLock l;
  Header& h = H();
  S(at).state = S(at + n - 1).state = kNone;
  if (at > h.firstSpan && S(at - 1).state == kFreeRun) {
    const uint32_t k = S(at - 1).run;
    BinTake(at - k);
    at -= k;
    n += k;
  }
  if (at + n < h.top && S(at + n).state == kFreeRun) {
    const uint32_t k = S(at + n).run;
    BinTake(at + n);
    n += k;
  }
  BinAdd(at, n);
}

inline void ListAdd(Heap& h, uint32_t i) {
  Span& s = S(i);
  uint32_t& head = h.partial[s.cls];
  s.prev = 0;
  s.next = head;
  if (head) S(head).prev = i;
  head = i;
  s.listed = true;
}
inline void ListDrop(Heap& h, uint32_t i) {
  Span& s = S(i);
  if (s.prev) S(s.prev).next = s.next;
  else h.partial[s.cls] = s.next;
  if (s.next) S(s.next).prev = s.prev;
  s.listed = false;
}

inline void FreeLocal(Heap& h, uint32_t i, void* p) {
  Span& s = S(i);
  *static_cast<void**>(p) = s.free;
  s.free = p;
  --s.used;
  if (h.cur[s.cls] == i) return;
  if (!s.listed) ListAdd(h, i);
  if (s.used == 0 && (s.next || s.prev)) {  // (empty, and another one has room: give it back)
    ListDrop(h, i);
    GiveRun(i, 1);
  }
}

void TakeRemote(Heap& h) {
  if (!h.remote.load(std::memory_order_relaxed)) return;
  void* p = h.remote.exchange(nullptr, std::memory_order_acquire);
  while (p) {
    void* next = *static_cast<void**>(p);
    FreeLocal(h, Of(p), p);
    p = next;
  }
}

inline void* Pop(Span& s, uint32_t i, int c) {
  if (void* p = s.free) {
    s.free = *static_cast<void**>(p);
    // (the next one's link is read by the next call for this size, and a block freed long ago is in no cache: fetched now)
    __builtin_prefetch(s.free, 1);
    ++s.used;
    return p;
  }
  if (s.fresh < Capacity(c)) {
    ++s.used;
    return At(i) + ClassSize(c) * s.fresh++;
  }
  return nullptr;
}

void* Slow(int heap, int c) {
  Heap& h = H().heaps[heap];
  TakeRemote(h);
  if (uint32_t i = h.cur[c])
    if (void* p = Pop(S(i), i, c)) return p;
  uint32_t i = h.partial[c];
  if (i) {
    ListDrop(h, i);
  } else {
    i = TakeRun(1, kSmall);
    if (!i) return nullptr;
    Span& s = S(i);
    s.free = nullptr;
    s.used = s.fresh = 0;
    s.next = s.prev = 0;
    s.cls = static_cast<uint8_t>(c);
    s.owner = static_cast<uint8_t>(heap);
    s.listed = false;
  }
  h.cur[c] = i;
  return Pop(S(i), i, c);
}

}  // namespace

bool Open() {
  ++g_blocks;
  void* want = reinterpret_cast<void*>(kBase);
#ifdef _WIN32
  if (VirtualAlloc(want, kReserve, MEM_RESERVE, PAGE_READWRITE) != want) return false;
#elif defined(__APPLE__)
  // macOS ignores MAP_NORESERVE and rejects Linux's MAP_FIXED_NOREPLACE (0x100000); pass want as a hint and verify.
  void* got = mmap(want, kReserve, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (got != want) {
    if (got != MAP_FAILED) munmap(got, kReserve);
    return false;
  }
#else
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
  void* got = mmap(want, kReserve, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
  if (got != want) {
    if (got != MAP_FAILED) munmap(got, kReserve);
    return false;
  }
#endif
  const size_t head = (kTableAt + kTableSize + kSpan - 1) / kSpan * kSpan;
  if (!Commit(kBase, head)) {
    Close();
    return false;
  }
  H().firstSpan = H().top = static_cast<uint32_t>(head / kSpan);  // (fresh memory is zero: the rest is right as it is)
  H().committed = head;
  return true;
}

void Close() {
  ++g_blocks;
#ifdef _WIN32
  VirtualFree(reinterpret_cast<void*>(kBase), 0, MEM_RELEASE);
#else
  munmap(reinterpret_cast<void*>(kBase), kReserve);
#endif
}

void EnsureFixedBase(int /*argc*/, char** argv) {
#ifdef __APPLE__
  // Saved games snapshot raw memory and check &Built matches across runs. On Apple Silicon, ld64 ignores -no_pie,
  // so re-exec once with XNU's _POSIX_SPAWN_DISABLE_ASLR (0x0100) to get a zero slide.
  if (std::getenv("MOHO64_KEEP_ASLR")) return;
  if (_dyld_get_image_vmaddr_slide(0) == 0) {
    unsetenv("MOHO64_NO_ASLR_DONE");
    return;
  }
  if (std::getenv("MOHO64_NO_ASLR_DONE")) {
    unsetenv("MOHO64_NO_ASLR_DONE");
    return;
  }
  char buf[4096];
  uint32_t size = sizeof(buf);
  if (_NSGetExecutablePath(buf, &size) != 0) return;
  posix_spawnattr_t attr;
  if (posix_spawnattr_init(&attr) != 0) return;
  constexpr short kDisableAslr = 0x0100;
  posix_spawnattr_setflags(&attr, static_cast<short>(POSIX_SPAWN_SETEXEC | kDisableAslr));
  setenv("MOHO64_NO_ASLR_DONE", "1", 1);
  posix_spawn(nullptr, buf, nullptr, &attr, argv, environ);
  posix_spawnattr_destroy(&attr);
  unsetenv("MOHO64_NO_ASLR_DONE");
  std::fprintf(stderr, "moho64: warning: could not disable ASLR for fixed-base saves (slide=%#lx)\n",
               static_cast<unsigned long>(_dyld_get_image_vmaddr_slide(0)));
#else
  (void)argv;
#endif
}

bool IsFixedBase() {
#ifdef __APPLE__
  return _dyld_get_image_vmaddr_slide(0) == 0;
#else
  return true;
#endif
}

void* Alloc(int heap, size_t size, size_t align) {
  if (size == 0) size = 1;
  if (size <= kMaxSmall) {
    int c = ClassOf(size);
    if (align > 16)
      while (c < kClasses && ClassSize(c) % align) ++c;
    if (c < kClasses) {
      if (const uint32_t i = H().heaps[heap].cur[c])
        if (void* p = Pop(S(i), i, c)) return p;
      return Slow(heap, c);
    }
  }
  if (size > kReserve) return nullptr;
  const uint32_t i = TakeRun(static_cast<uint32_t>((size + kSpan - 1) / kSpan), kLarge);
  return i ? At(i) : nullptr;
}

void Free(int heap, void* p) {
  if (!p) return;
  const uint32_t i = Of(p);
  Span& s = S(i);
  if (s.state == kLarge) return GiveRun(i, s.run);
  if (s.owner == heap) return FreeLocal(H().heaps[heap], i, p);
  std::atomic<void*>& r = H().heaps[s.owner].remote;
  void* was = r.load(std::memory_order_relaxed);
  do *static_cast<void**>(p) = was;
  while (!r.compare_exchange_weak(was, p, std::memory_order_release, std::memory_order_relaxed));
}

size_t UsableSize(const void* p) {
  const Span& s = S(Of(p));
  return s.state == kLarge ? size_t{s.run} * kSpan : ClassSize(s.cls);
}

void* Realloc(int heap, void* p, size_t size) {
  if (!p) return Alloc(heap, size);
  const size_t have = UsableSize(p);
  if (size <= have && size >= have / 2) return p;
  void* q = Alloc(heap, size);
  if (!q) return nullptr;
  std::memcpy(q, p, size < have ? size : have);
  Free(heap, p);
  return q;
}

void SetRoot(int i, void* p) { H().roots[i] = p; }
void* Root(int i) { return H().roots[i]; }

// ---- the file --------------------------------------------------------------------------------
//
// FileHead, the host's text, the parts' table (PartHead each), the seal, then the parts' packed bytes. Part 0 is the
// Header and the span table; every other part is up to kPartSpans spans: a small span gives its blocks in use (with a bit
// for every block when some are free), a large block its memory. The seal is the keyed hash of all that stands before it,
// and the table holds every part's hash, so the seal covers the whole file.

namespace {

constexpr uint32_t kPartSpans = 256;
struct FileHead {
  char magic[8];
  uint64_t code;   // where this program's code lies
  uint64_t built;  // Built()
  uint32_t top, firstSpan;
  uint32_t parts, text;  // how many parts; the host's text in bytes
};
struct PartHead {
  uint64_t size, packed;
  pack::Digest hash;  // of the packed bytes
};
static_assert(sizeof(FileHead) == 40 && sizeof(PartHead) == 48);

FILE* OpenFile(const std::filesystem::path& path, bool write) {
#ifdef _WIN32
  return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
  return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
}
struct Closer {
  void operator()(FILE* f) const { std::fclose(f); }
};
using File = std::unique_ptr<FILE, Closer>;

// Which build this is: the hash of the program's own file (0: it cannot be read). The linker's time stamp is no measure
// (it can be the same for two builds), nor is one source file's date.
uint64_t Built() {
  static const uint64_t built = [] {
    uint64_t h = 0;
    const File f(OpenFile(hostfs::ProgramFile(), false));
    if (!f) return h;
    pack::Sha256 sum;
    std::vector<uint8_t> buf(1 << 20);
    size_t all = 0;
    for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), f.get())) > 0; all += n) sum.Add(buf.data(), n);
    if (!all || std::ferror(f.get())) return h;
    const pack::Digest d = sum.Done();
    std::memcpy(&h, d.data(), sizeof h);
    return h;
  }();
  return built;
}
FileHead Mine() {
  FileHead f{};
  std::memcpy(f.magic, "FARSIM2", 8);
  f.code = reinterpret_cast<uint64_t>(&Built);
  f.built = Built();
  return f;
}

// The spans in use, in pieces: a small span, or up to kPartSpans spans of a large block
struct Piece {
  uint32_t at, n;
  bool small;
};
// False: the span table is damaged (nothing of it may be saved or loaded).
bool PartsOf(uint32_t firstSpan, uint32_t top, std::vector<std::vector<Piece>>* out) {
  std::vector<std::vector<Piece>>& parts = *out;
  parts.clear();
  uint32_t have = kPartSpans;
  auto add = [&](Piece p) {
    if (have + p.n > kPartSpans) {
      parts.emplace_back();
      have = 0;
    }
    parts.back().push_back(p);
    have += p.n;
  };
  for (uint32_t i = firstSpan; i < top;) {
    const Span& s = S(i);
    if (s.state == kSmall) {
      add({i++, 1, true});
      continue;
    }
    if ((s.state != kLarge && s.state != kFreeRun) || !s.run || s.run > top - i) return false;
    if (s.state == kLarge)
      for (uint32_t k = 0; k < s.run; k += kPartSpans) add({i + k, s.run - k < kPartSpans ? s.run - k : kPartSpans, false});
    i += s.run;
  }
  return true;
}

// Runs f(0) .. f(n - 1) on the machine's threads, none of them working in the block
template <class F>
void OnThreads(size_t n, F&& f) {
  std::atomic<size_t> next{0};
  auto work = [&] {
    Scope outside(-1);
    for (size_t i; (i = next.fetch_add(1)) < n;) f(i);
  };
  size_t count = std::thread::hardware_concurrency();
  count = count > 16 ? 16 : count ? count : 1;
  std::vector<std::thread> t;
  for (size_t k = 1; k < count && k < n; ++k) t.emplace_back(work);
  work();
  for (std::thread& x : t) x.join();
}

void Gather(const std::vector<Piece>& part, std::vector<uint8_t>* out) {
  out->clear();
  auto put = [&](const void* p, size_t n) { out->insert(out->end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
  for (const Piece& q : part) {
    const Span& s = S(q.at);
    if (!q.small) {
      put(At(q.at), size_t{q.n} * kSpan);
      continue;
    }
    const size_t size = ClassSize(s.cls);
    if (s.used == s.fresh) {
      put(At(q.at), size * s.fresh);
      continue;
    }
    uint8_t freeBits[kSpan / 16 / 8] = {};
    for (void* p = s.free; p; p = *static_cast<void**>(p)) {
      const size_t k = static_cast<size_t>(static_cast<char*>(p) - At(q.at)) / size;
      freeBits[k / 8] |= static_cast<uint8_t>(1 << (k % 8));
    }
    put(freeBits, (s.fresh + 7) / 8);
    for (uint32_t k = 0; k < s.fresh; ++k)
      if (!(freeBits[k / 8] >> (k % 8) & 1)) put(At(q.at) + size * k, size);
  }
}

bool Scatter(const std::vector<Piece>& part, const std::vector<uint8_t>& in) {
  size_t at = 0;
  auto take = [&](void* p, size_t n) {
    if (n > in.size() - at) return false;
    if (n) std::memcpy(p, in.data() + at, n);
    at += n;
    return true;
  };
  for (const Piece& q : part) {
    Span& s = S(q.at);
    if (!q.small) {
      if (!take(At(q.at), size_t{q.n} * kSpan)) return false;
      continue;
    }
    if (s.cls >= kClasses || s.fresh > Capacity(s.cls) || s.used > s.fresh) return false;
    const size_t size = ClassSize(s.cls);
    s.free = nullptr;
    if (s.used == s.fresh) {
      if (!take(At(q.at), size * s.fresh)) return false;
      continue;
    }
    uint8_t freeBits[kSpan / 16 / 8];
    if (!take(freeBits, (s.fresh + 7) / 8)) return false;
    for (uint32_t k = s.fresh; k-- > 0;) {  // (the free list again, lowest block first)
      if (!(freeBits[k / 8] >> (k % 8) & 1)) continue;
      void* p = At(q.at) + size * k;
      *static_cast<void**>(p) = s.free;
      s.free = p;
    }
    for (uint32_t k = 0; k < s.fresh; ++k)
      if (!(freeBits[k / 8] >> (k % 8) & 1) && !take(At(q.at) + size * k, size)) return false;
  }
  return at == in.size();
}

// The file's part before the packed bytes, as it lies there (the seal after it not included)
struct Front {
  FileHead head{};
  std::string text;
  std::vector<PartHead> table;
  std::vector<uint8_t> Bytes() const {
    std::vector<uint8_t> b(sizeof head + text.size() + table.size() * sizeof(PartHead));
    std::memcpy(b.data(), &head, sizeof head);
    if (!text.empty()) std::memcpy(b.data() + sizeof head, text.data(), text.size());
    if (!table.empty()) std::memcpy(b.data() + sizeof head + text.size(), table.data(), table.size() * sizeof(PartHead));
    return b;
  }
};
constexpr uint32_t kMaxText = 1 << 20, kMaxParts = kSpans / kPartSpans * 2 + 16;

// Reads the front and proves the seal; nothing in it is believed before that but its two counts (limited here)
const char* ReadFront(FILE* f, const pack::Digest& key, Front* out) {
  const FileHead mine = Mine();
  auto get = [&](void* p, size_t n) { return n == 0 || std::fread(p, 1, n, f) == n; };
  FileHead& h = out->head;
  if (!get(&h, sizeof h) || std::memcmp(h.magic, mine.magic, 8)) return "this is not a saved game of this version";
  if (h.text > kMaxText || h.parts > kMaxParts || !h.parts) return "the file is damaged";
  out->text.resize(h.text);
  out->table.resize(h.parts);
  pack::Digest seal;
  if (!get(out->text.data(), h.text) || !get(out->table.data(), h.parts * sizeof(PartHead)) || !get(&seal, sizeof seal))
    return "the file is damaged";
  const std::vector<uint8_t> b = out->Bytes();
  if (!pack::Same(seal, pack::Hmac(key, b.data(), b.size()))) return "the file is damaged, or was saved on another PC";
  if (h.code != mine.code || h.built != mine.built || !mine.built) return "it was saved by another build of the program";
  return nullptr;
}

}  // namespace

bool Write(const std::filesystem::path& path, const pack::Digest& key, const std::string& text, const char** why) {
  Scope outside(-1);  // (what is made here must not land in the block being written)
  *why = "";
  for (int i = 0; i < kHeaps; ++i) TakeRemote(H().heaps[i]);
  Front front;
  front.head = Mine();
  front.head.top = H().top;
  front.head.firstSpan = H().firstSpan;
  // (a damaged table was taken for "no parts" until 2026-12-09: the header alone would have replaced the last good save)
  std::vector<std::vector<Piece>> parts;
  if (!PartsOf(front.head.firstSpan, front.head.top, &parts)) return *why = "the game's memory is out of order, nothing was saved", false;
  if (text.size() > kMaxText || parts.size() + 1 > kMaxParts) return *why = "there is too much to save", false;
  front.head.parts = static_cast<uint32_t>(parts.size() + 1);
  front.head.text = static_cast<uint32_t>(text.size());
  front.text = text;
  front.table.resize(front.head.parts);
  std::vector<std::vector<uint8_t>> packed(front.head.parts);
  std::atomic<bool> noRoom{false};
  OnThreads(packed.size(), [&](size_t i) {
    try {
      std::vector<uint8_t> plain;
      if (i) {
        Gather(parts[i - 1], &plain);
      } else {
        const auto* h = reinterpret_cast<const uint8_t*>(kBase);
        const auto* t = reinterpret_cast<const uint8_t*>(&S(0));
        plain.assign(h, h + sizeof(Header));
        plain.insert(plain.end(), t, t + size_t{front.head.top} * sizeof(Span));
      }
      pack::Pack(plain.data(), plain.size(), &packed[i]);
      packed[i].shrink_to_fit();
      pack::Sha256 sha;
      sha.Add(packed[i].data(), packed[i].size());
      front.table[i] = {plain.size(), packed[i].size(), sha.Done()};
    } catch (const std::bad_alloc&) {
      noRoom = true;
    }
  });
  if (noRoom) return *why = "there is not enough memory", false;
  // beside the old file, then in its place: a save that fails leaves the old one as it was
  std::filesystem::path part = path;
  part += ".part";
  std::error_code ec;
  File f(OpenFile(part, true));
  if (!f) return *why = "the file cannot be made", false;
  auto put = [&](const void* p, size_t n) { return std::fwrite(p, 1, n, f.get()) == n; };
  const std::vector<uint8_t> b = front.Bytes();
  const pack::Digest seal = pack::Hmac(key, b.data(), b.size());
  bool ok = put(b.data(), b.size()) && put(&seal, sizeof seal);
  for (size_t i = 0; ok && i < packed.size(); ++i) ok = put(packed[i].data(), packed[i].size());
  ok = std::fclose(f.release()) == 0 && ok;
  if (ok) std::filesystem::rename(part, path, ec);
  if (ok && !ec) return true;
  std::error_code ignored;
  std::filesystem::remove(part, ignored);
  return *why = "the file cannot be written (is the disk full?)", false;
}

bool ReadText(const std::filesystem::path& path, const pack::Digest& key, std::string* text, const char** why) {
  Scope outside(-1);
  *why = "";
  File f(OpenFile(path, false));
  if (!f) return *why = "the file cannot be opened", false;
  Front front;
  const char* bad = ReadFront(f.get(), key, &front);
  if (bad) return *why = bad, false;
  *text = front.text;
  return true;
}

// The whole file, every part proved; nothing of it goes into the block here
static bool ReadParts(const std::filesystem::path& path, const pack::Digest& key, Front* front,
                      std::vector<std::vector<uint8_t>>* parts, const char** why) {
  *why = "";
  File f(OpenFile(path, false));
  if (!f) return *why = "the file cannot be opened", false;
  if (const char* bad = ReadFront(f.get(), key, front)) return *why = bad, false;
  std::vector<std::vector<uint8_t>>& packed = *parts;
  packed.resize(front->table.size());
  for (size_t i = 0; i < packed.size(); ++i) {
    packed[i].resize(front->table[i].packed);
    if (std::fread(packed[i].data(), 1, packed[i].size(), f.get()) != packed[i].size()) return *why = "the file is damaged", false;
  }
  std::atomic<bool> ok{true};
  OnThreads(packed.size(), [&](size_t i) {
    pack::Sha256 sha;
    sha.Add(packed[i].data(), packed[i].size());
    if (!pack::Same(sha.Done(), front->table[i].hash)) ok = false;
  });
  return ok || (*why = "the file is damaged", false);
}

bool Check(const std::filesystem::path& path, const pack::Digest& key, const char** why) {
  Scope outside(-1);
  Front front;
  std::vector<std::vector<uint8_t>> packed;
  return ReadParts(path, key, &front, &packed, why);
}

bool Read(const std::filesystem::path& path, const pack::Digest& key, const char** why) {
  Scope outside(-1);
  Front front;
  std::vector<std::vector<uint8_t>> packed;
  if (!ReadParts(path, key, &front, &packed, why)) return false;
  std::atomic<bool> ok{true};
  if (!Open()) return *why = "the block's address is taken", false;
  const size_t committed = H().committed;
  const FileHead& head = front.head;
  std::vector<uint8_t> first(front.table[0].size);
  ok = head.firstSpan == H().firstSpan && head.top >= head.firstSpan && head.top <= kSpans &&
       first.size() == sizeof(Header) + size_t{head.top} * sizeof(Span) &&
       pack::Unpack(packed[0].data(), packed[0].size(), first.data(), first.size());
  if (ok) {
    std::memcpy(reinterpret_cast<void*>(kBase), first.data(), sizeof(Header));
    std::memcpy(static_cast<void*>(&S(0)), first.data() + sizeof(Header), size_t{head.top} * sizeof(Span));
    const size_t need = size_t{head.top} * kSpan;
    H().committed = need > committed ? need : committed;
    ok = need <= committed || Commit(kBase + committed, need - committed);
  }
  if (ok) {
    std::vector<std::vector<Piece>> parts;
    if (!PartsOf(head.firstSpan, head.top, &parts) || parts.size() + 1 != packed.size()) ok = false;
    else
      OnThreads(parts.size(), [&](size_t i) {
        try {
          std::vector<uint8_t> plain(front.table[i + 1].size);
          if (!pack::Unpack(packed[i + 1].data(), packed[i + 1].size(), plain.data(), plain.size()) || !Scatter(parts[i], plain))
            ok = false;
          std::vector<uint8_t>().swap(packed[i + 1]);
        } catch (const std::bad_alloc&) {
          ok = false;
        }
      });
  }
  if (!ok) {
    Close();
    *why = "the file is damaged or the memory ran out";
  }
  return ok;
}

Stats GetStats() {
  const Header& h = H();
  return {h.top - h.firstSpan - h.freeSpans, h.freeSpans};
}

bool Verify() {
  Header& h = H();
  auto bad = [](const char* what, uint32_t i) {
    std::fprintf(stderr, "simheap: %s at span %u\n", what, i);
    return false;
  };
  uint32_t freeSeen = 0;
  bool lastFree = false;
  for (uint32_t i = h.firstSpan; i < h.top;) {
    const Span& s = S(i);
    if (s.state == kSmall) {
      const size_t size = ClassSize(s.cls);
      uint32_t n = 0;
      for (void* p = s.free; p; p = *static_cast<void**>(p)) {
        if (Of(p) != i || (static_cast<char*>(p) - At(i)) % size || ++n > s.fresh) return bad("free list", i);
      }
      if (s.used + n != s.fresh) return bad("count", i);
      const bool room = s.free || s.fresh < Capacity(s.cls);
      if (room && !s.listed && h.heaps[s.owner].cur[s.cls] != i) return bad("span with room lost", i);
      lastFree = false;
      ++i;
      continue;
    }
    if ((s.state != kLarge && s.state != kFreeRun) || !s.run || S(i + s.run - 1).run != s.run) return bad("run", i);
    if (s.state == kFreeRun) {
      if (lastFree) return bad("two free runs side by side", i);
      freeSeen += s.run;
    }
    lastFree = s.state == kFreeRun;
    i += s.run;
  }
  return freeSeen == h.freeSpans || bad("free span count", 0);
}

void ForEachUsed(const std::function<void(int, const void*, size_t)>& f) {
  std::vector<bool> isFree;
  for (uint32_t i = H().firstSpan; i < H().top;) {
    const Span& s = S(i);
    if (s.state != kSmall) {
      if (s.state == kLarge) f(-1, At(i), size_t{s.run} * kSpan);
      i += s.run;
      continue;
    }
    const size_t size = ClassSize(s.cls);
    isFree.assign(s.fresh, false);
    for (void* p = s.free; p; p = *static_cast<void**>(p)) isFree[static_cast<size_t>(static_cast<char*>(p) - At(i)) / size] = true;
    for (uint32_t k = 0; k < s.fresh; ++k)
      if (!isFree[k]) f(s.owner, At(i) + size * k, size);
    ++i;
  }
}

}  // namespace moho::simheap
