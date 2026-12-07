#include "core/sim_heap.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace moho::simheap {
namespace {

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
    while (H().lock.exchange(1, std::memory_order_acquire)) __builtin_ia32_pause();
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
  void* want = reinterpret_cast<void*>(kBase);
#ifdef _WIN32
  if (VirtualAlloc(want, kReserve, MEM_RESERVE, PAGE_READWRITE) != want) return false;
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
#ifdef _WIN32
  VirtualFree(reinterpret_cast<void*>(kBase), 0, MEM_RELEASE);
#else
  munmap(reinterpret_cast<void*>(kBase), kReserve);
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

namespace {
struct FileHead {
  char magic[8];
  uint64_t code;   // where this program's code lies
  uint64_t built;  // the program file's own time stamp and size (Windows) or the build's time
  uint32_t top, firstSpan;
};
uint64_t Built() {
#ifdef _WIN32
  const char* m = reinterpret_cast<const char*>(GetModuleHandleW(nullptr));
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(m + reinterpret_cast<const IMAGE_DOS_HEADER*>(m)->e_lfanew);
  return (uint64_t{nt->FileHeader.TimeDateStamp} << 32) ^ nt->OptionalHeader.SizeOfImage ^ nt->OptionalHeader.AddressOfEntryPoint;
#else
  static const char at[] = __DATE__ __TIME__;
  uint64_t h = 1469598103934665603ull;
  for (char c : at) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
  return h;
#endif
}
FileHead Mine() {
  FileHead f{};
  std::memcpy(f.magic, "FARSIM1", 8);
  f.code = reinterpret_cast<uint64_t>(&Built);
  f.built = Built();
  return f;
}
// (whole spans from..to, in pieces fread and fwrite take in one call)
template <class F>
bool Pieces(char* at, size_t n, F&& f) {
  for (size_t k = 0; n; at += k, n -= k) {
    k = n < (size_t{64} << 20) ? n : (size_t{64} << 20);
    if (!f(at, k)) return false;
  }
  return true;
}
template <class F>
bool UsedRuns(F&& f) {  // the spans in use, as runs [from, to)
  const Header& h = H();
  uint32_t from = h.firstSpan;
  for (uint32_t i = h.firstSpan; i < h.top;) {
    const uint32_t n = S(i).state == kSmall ? 1 : S(i).run;
    if (S(i).state == kFreeRun) {
      if (i > from && !f(from, i)) return false;
      from = i + n;
    }
    i += n;
  }
  return h.top == from || f(from, h.top);
}
}  // namespace

bool Write(const char* path, const char** why) {
  FILE* f = std::fopen(path, "wb");
  if (!f) return *why = "the file cannot be made", false;
  FileHead head = Mine();
  head.top = H().top;
  head.firstSpan = H().firstSpan;
  auto put = [&](char* p, size_t n) { return std::fwrite(p, 1, n, f) == n; };
  bool ok = put(reinterpret_cast<char*>(&head), sizeof head) && put(reinterpret_cast<char*>(kBase), sizeof(Header)) &&
            Pieces(reinterpret_cast<char*>(&S(0)), size_t{head.top} * sizeof(Span), put) &&
            UsedRuns([&](uint32_t a, uint32_t b) { return Pieces(At(a), size_t{b - a} * kSpan, put); });
  ok = std::fclose(f) == 0 && ok;
  if (!ok) *why = "the file cannot be written (is the disk full?)";
  return ok;
}

bool Read(const char* path, const char** why) {
  FILE* f = std::fopen(path, "rb");
  if (!f) return *why = "the file cannot be opened", false;
  FileHead head{};
  const FileHead mine = Mine();
  auto get = [&](char* p, size_t n) { return std::fread(p, 1, n, f) == n; };
  *why = nullptr;
  if (!get(reinterpret_cast<char*>(&head), sizeof head) || std::memcmp(head.magic, mine.magic, 8)) *why = "not a saved game";
  else if (head.code != mine.code || head.built != mine.built) *why = "saved by another build of the program";
  else if (!Open()) *why = "the block's address is taken";
  if (*why) return std::fclose(f), false;
  const size_t committed = H().committed;
  bool ok = head.firstSpan == H().firstSpan && head.top >= head.firstSpan && head.top <= kSpans &&
            get(reinterpret_cast<char*>(kBase), sizeof(Header)) && H().top == head.top;
  if (ok) {
    const size_t need = size_t{head.top} * kSpan;
    ok = need <= committed || Commit(kBase + committed, need - committed);
    H().committed = need > committed ? need : committed;
    ok = ok && Pieces(reinterpret_cast<char*>(&S(0)), size_t{head.top} * sizeof(Span), get) &&
         UsedRuns([&](uint32_t a, uint32_t b) { return Pieces(At(a), size_t{b - a} * kSpan, get); });
  }
  std::fclose(f);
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

}  // namespace moho::simheap
