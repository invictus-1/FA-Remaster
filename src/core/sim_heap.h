// The game's own block of memory (docs/save-load.md): address space reserved at one fixed address, with a size-class
// allocator whose bookkeeping lies in the block itself, so that the block written to a file and put back at the same
// address is the same heap again.
//
// Heaps: an allocation names one (0 .. kHeaps - 1). At any time one thread at most works in a heap; Free may be called
// from any thread with the heap that thread works in: a block of another heap is handed back to its owner, which takes
// it in when it next runs out of room. Blocks are 16-byte aligned (more on request, up to 4096).
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <new>
#include <string>

#include "core/pack.h"

namespace moho::simheap {

constexpr uintptr_t kBase = 0x200000000000;        // (free in every 64-bit Windows and Linux process we start)
constexpr size_t kReserve = size_t{64} << 30;      // address space only; memory is taken as the block grows
constexpr int kHeaps = 146;

bool Open();   // reserves the block and makes its bookkeeping; false: the address is taken (nothing changed)
void Close();  // gives everything back: no pointer into the block may be used after it
inline bool Contains(const void* p) { return reinterpret_cast<uintptr_t>(p) - kBase < kReserve; }

void* Alloc(int heap, size_t size, size_t align = 16);  // null: out of memory
void Free(int heap, void* p);                           // (null: nothing)
void* Realloc(int heap, void* p, size_t size);          // (p of any heap; null: the old block stays)
size_t UsableSize(const void* p);

// Where this thread's operator new takes its memory (src/app/new_delete.cpp) and where a Lua state made now goes: -1 =
// the usual allocators, else a heap of the block. Heap 0 is the Lua states'.
constexpr int kLuaHeap = 0, kSimThreadHeap = 1;  // (a pool worker w takes kSimThreadHeap + w)
constexpr int kThinkHeap = 129;                   // (the script state of think space n: kThinkHeap + n, n = 1..16)
inline thread_local int tl_heap = -1;
inline thread_local int tl_luaHeap = kLuaHeap;  // where this thread's Lua takes its memory: a think space's own in its phase
class Scope {
 public:
  explicit Scope(int heap) : was_(tl_heap) { tl_heap = heap; }
  ~Scope() { tl_heap = was_; }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

 private:
  int was_;
};
// What a thread keeps from call to call (a scratch list, a cache): its memory may lie in the block, and a cache's answers
// are the game's. Get gives a new, empty one once the block has been opened, read or closed since; the old one is
// left as it is (its memory went with the block).
//   static thread_local simheap::Kept<std::vector<int>> listKept;
//   std::vector<int>& list = listKept.Get();
inline std::atomic<uint32_t> g_blocks{0};  // raised by Open, Read and Close
template <class T>
class Kept {
 public:
  Kept() : of_(g_blocks.load(std::memory_order_relaxed)) { new (raw_) T(); }
  ~Kept() {
    if (of_ == g_blocks.load(std::memory_order_relaxed)) At()->~T();
  }
  Kept(const Kept&) = delete;
  Kept& operator=(const Kept&) = delete;
  T& Get() {
    const uint32_t now = g_blocks.load(std::memory_order_relaxed);
    if (of_ != now) [[unlikely]] {
      new (raw_) T();
      of_ = now;
    }
    return *At();
  }

 private:
  T* At() { return std::launder(reinterpret_cast<T*>(raw_)); }
  alignas(T) unsigned char raw_[sizeof(T)];
  uint32_t of_;
};
// A table made once for the process, at its first use, which may be inside a Scope: f's result, made outside the block.
template <class F>
auto Outside(F&& f) {
  Scope outside(-1);
  return f();
}
// The game's memory, when `owner` (the Sim, or a part of it) lies in the block and the thread works in none yet: for the
// calls a host makes from its own threads, between beats. A Sim outside the block: nothing changes.
class InGame {
 public:
  explicit InGame(const void* owner) : scope_(tl_heap < 0 && Contains(owner) ? kSimThreadHeap : tl_heap) {}

 private:
  Scope scope_;
};
// A list of the game's given to the host: the host's copy lies in the host's own memory.
template <class V>
V HandOver(V& list) {
  V out;
  if (Contains(&list) && tl_heap < 0) {
    out = list;
    list.clear();
  } else {
    out.swap(list);
  }
  return out;
}
void HookLua();  // the Lua states made inside a Scope live in the block from now on

// The block as a file: what is in use, packed on the machine's threads (nobody may be working in the block; Scope closed
// or idle). A save is memory with function pointers in it, so the file is sealed with a key only this install has, and
// Read proves the seal over all of it before a byte goes into the block: a file changed, damaged or made on another PC
// is refused. Read puts the block back into a process that has not opened it; false, with the reason as a piece of a
// sentence, also when the file is another build's. Write goes beside the old file and then takes its place. The host's
// own text (up to 1 MB) lies in front: ReadText gives it without loading. Roots: where the host finds its objects again.
constexpr int kRoots = 8;
void SetRoot(int i, void* p);
void* Root(int i);
bool Write(const std::filesystem::path& path, const pack::Digest& key, const std::string& text, const char** why);
bool Read(const std::filesystem::path& path, const pack::Digest& key, const char** why);
bool ReadText(const std::filesystem::path& path, const pack::Digest& key, std::string* text, const char** why);
// The whole file read and proved as Read does it, the block left alone (a game may lie in it).
bool Check(const std::filesystem::path& path, const pack::Digest& key, const char** why);

struct Stats {
  size_t spans = 0;      // 64 KB each: handed out to the heaps or to large blocks
  size_t freeSpans = 0;  // given back, waiting to be used again
};
Stats GetStats();
// Walks the whole bookkeeping (a check for tests, nobody may be allocating): false with a line on stderr when broken.
bool Verify();
// Calls f(heap, block, its size) for every block in use (heap -1: a large one); nobody may be allocating.
void ForEachUsed(const std::function<void(int, const void*, size_t)>& f);
void Audit(std::FILE* out);  // core/sim_heap_audit.cpp

}  // namespace moho::simheap
