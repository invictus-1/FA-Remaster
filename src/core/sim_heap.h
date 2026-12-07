// The game's own block of memory (docs/save-load.md): address space reserved at one fixed address, with a size-class
// allocator whose bookkeeping lies in the block itself, so that the block written to a file and put back at the same
// address is the same heap again.
//
// Heaps: an allocation names one (0 .. kHeaps - 1). At any time one thread at most works in a heap; Free may be called
// from any thread with the heap that thread works in: a block of another heap is handed back to its owner, which takes
// it in when it next runs out of room. Blocks are 16-byte aligned (more on request, up to 4096).
#pragma once
#include <cstddef>
#include <cstdint>

namespace moho::simheap {

constexpr uintptr_t kBase = 0x200000000000;        // (free in every 64-bit Windows and Linux process we start)
constexpr size_t kReserve = size_t{64} << 30;      // address space only; memory is taken as the block grows
constexpr int kHeaps = 130;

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
inline thread_local int tl_heap = -1;
class Scope {
 public:
  explicit Scope(int heap) : was_(tl_heap) { tl_heap = heap; }
  ~Scope() { tl_heap = was_; }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

 private:
  int was_;
};
void HookLua();  // the Lua states made inside a Scope live in the block from now on

// The block as a file: what is in use, as it lies (nobody may be working in the block; Scope closed or idle). Read puts
// it back into a process that has not opened the block: false, with the reason, when the file is not one, is another
// program's (its code lies elsewhere or it was built at another time) or cannot be read. Roots: where the host finds
// its objects again.
constexpr int kRoots = 8;
void SetRoot(int i, void* p);
void* Root(int i);
bool Write(const char* path, const char** why);
bool Read(const char* path, const char** why);

struct Stats {
  size_t spans = 0;      // 64 KB each: handed out to the heaps or to large blocks
  size_t freeSpans = 0;  // given back, waiting to be used again
};
Stats GetStats();
// Walks the whole bookkeeping (a check for tests, nobody may be allocating): false with a line on stderr when broken.
bool Verify();

}  // namespace moho::simheap
