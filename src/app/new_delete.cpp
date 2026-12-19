// The engine's own C++ objects on mimalloc: the global operator new and delete (all forms: sized, aligned, nothrow)
// replaced by mimalloc's own header (MIT, the same v2.1.7 that is the Lua heap's allocator). Without it, new and delete
// went through the C runtime's malloc into the Windows heap (ntdll). Speed only: on B1 (2026-10-30, sampled) those
// calls were ~1.1% of the beat time, on B3-16k ~0.4%.
//
// The simulation computes nothing from where its objects lie (audit 2026-10-30): the one container ordered by pointer,
// UnitCommand::units (a std::set<Unit*>), is copied and sorted by unit id wherever its order matters, and its other uses
// are membership tests; the maps keyed by a blueprint pointer are only looked up; Lua hashes its own objects by serial.
// tools/twocopies.py's MOHO64_LAYOUT_SHIFT (main.cpp ShiftLayout) is the test that keeps it so.
//
// Only in the engine's program (moho64; tools/build_zig.py and CMakeLists.txt add this file to it alone): the
// viewer's and the interface's builds, which compile src/core, src/script and src/sim themselves, keep the C
// runtime's new and delete unless they add it too.
//
// A thread that works in the game's own block of memory (core/sim_heap.h, docs/save-load.md) takes its memory there;
// delete goes by the address, so either kind may be freed anywhere.
//
// Not on macOS. With these operators in the program, the creation of its first window ended in abort() inside
// CoreText (2026-12-11, a Mac on Apple Silicon: TOpenTypeMorph::ShapeGlyphs freed a pointer libmalloc had not
// allocated, as macOS's crash report of that run says), and the same program linked without this file opened its
// window and ran. Which allocation crossed between the two allocators was not traced down; until it is, a Mac
// builds this file to nothing and uses the C++ library's own new and delete.
// A game cannot be saved on a Mac (sim/saved_game.h, CanSaveGame answers no) for two reasons: without these operators the
// simulation's objects do not go into the game's own block of memory, and simheap::Open does not get that block there
// at all (a player's log, an M5 Pro: "the game's block of memory is taken").
// (Found and tried on a Mac by axisrow, pull request 17.)
#if defined(__APPLE__)
#if MOHO64_MIMALLOC
#include <mimalloc.h>
static const bool noReclaimOnFree = (mi_option_set_default(mi_option_abandoned_reclaim_on_free, 0), true);
#endif
#include <cstdlib>
#include <new>

#include "core/sim_heap.h"

using moho::simheap::Contains;
using moho::simheap::tl_heap;

// On macOS, CoreText and other system frameworks can cross-free C++ allocations through libmalloc, so outside the
// simulation heap we delegate to system malloc/posix_memalign/free instead of mimalloc (Lua still uses mimalloc).
static inline void* SysAlloc(std::size_t n) noexcept { return std::malloc(n ? n : 1); }
static inline void* SysAllocAligned(std::size_t n, std::size_t al) noexcept {
  const std::size_t a = al < sizeof(void*) ? sizeof(void*) : al;
  void* p = nullptr;
  return posix_memalign(&p, a, n ? n : 1) == 0 ? p : nullptr;
}
static inline void* New(std::size_t n) {
  if (void* p = tl_heap < 0 ? SysAlloc(n) : moho::simheap::Alloc(tl_heap, n)) return p;
  throw std::bad_alloc();
}
static inline void* NewAligned(std::size_t n, std::align_val_t al) {
  const std::size_t a = static_cast<std::size_t>(al);
  if (void* p = tl_heap < 0 ? SysAllocAligned(n, a) : moho::simheap::Alloc(tl_heap, n, a)) return p;
  throw std::bad_alloc();
}
static inline void Delete(void* p) noexcept {
  if (!p) return;
  if (Contains(p)) moho::simheap::Free(tl_heap, p);
  else std::free(p);
}

void* operator new(std::size_t n) { return New(n); }
void* operator new[](std::size_t n) { return New(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  return tl_heap < 0 ? SysAlloc(n) : moho::simheap::Alloc(tl_heap, n);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  return tl_heap < 0 ? SysAlloc(n) : moho::simheap::Alloc(tl_heap, n);
}
void* operator new(std::size_t n, std::align_val_t al) { return NewAligned(n, al); }
void* operator new[](std::size_t n, std::align_val_t al) { return NewAligned(n, al); }
void* operator new(std::size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
  const std::size_t a = static_cast<std::size_t>(al);
  return tl_heap < 0 ? SysAllocAligned(n, a) : moho::simheap::Alloc(tl_heap, n, a);
}
void* operator new[](std::size_t n, std::align_val_t al, const std::nothrow_t& t) noexcept { return operator new(n, al, t); }

void operator delete(void* p) noexcept { Delete(p); }
void operator delete[](void* p) noexcept { Delete(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete(void* p, std::size_t) noexcept { Delete(p); }
void operator delete[](void* p, std::size_t) noexcept { Delete(p); }
void operator delete(void* p, std::align_val_t) noexcept { Delete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { Delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { Delete(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { Delete(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { Delete(p); }
#elif MOHO64_MIMALLOC
#include <mimalloc.h>

#include <new>

#include "core/sim_heap.h"

using moho::simheap::Contains;
using moho::simheap::tl_heap;

static inline void* New(std::size_t n) {
  if (tl_heap < 0) return mi_new(n);
  if (void* p = moho::simheap::Alloc(tl_heap, n)) return p;
  throw std::bad_alloc();
}
static inline void* NewAligned(std::size_t n, std::align_val_t al) {
  if (tl_heap < 0) return mi_new_aligned(n, static_cast<std::size_t>(al));
  if (void* p = moho::simheap::Alloc(tl_heap, n, static_cast<std::size_t>(al))) return p;
  throw std::bad_alloc();
}
static inline void Delete(void* p) noexcept {
  if (Contains(p)) moho::simheap::Free(tl_heap, p);
  else mi_free(p);
}

// What a thread frees while it ends stays out of its hands. mimalloc gives an ending thread's memory back in a callback
// that Windows runs before the thread's own thread_local objects are destroyed; a free from such an object then found its
// memory without an owner, took it for the thread once more (abandoned_reclaim_on_free) and made the thread a new heap
// that nobody closes: 3 to 13 GB held by threads long gone, 8 s after a load (the ui's finding, 2026-12-17; private
// memory 20 s after the same start: 6.7 to 16.4 GB, without it 6.0 to 6.3). MIMALLOC_ABANDONED_RECLAIM_ON_FREE in the
// environment still decides.
static const bool noReclaimOnFree = (mi_option_set_default(mi_option_abandoned_reclaim_on_free, 0), true);

void* operator new(std::size_t n) { return New(n); }
void* operator new[](std::size_t n) { return New(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  return tl_heap < 0 ? mi_new_nothrow(n) : moho::simheap::Alloc(tl_heap, n);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  return tl_heap < 0 ? mi_new_nothrow(n) : moho::simheap::Alloc(tl_heap, n);
}
void* operator new(std::size_t n, std::align_val_t al) { return NewAligned(n, al); }
void* operator new[](std::size_t n, std::align_val_t al) { return NewAligned(n, al); }
void* operator new(std::size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
  const std::size_t a = static_cast<std::size_t>(al);
  return tl_heap < 0 ? mi_new_aligned_nothrow(n, a) : moho::simheap::Alloc(tl_heap, n, a);
}
void* operator new[](std::size_t n, std::align_val_t al, const std::nothrow_t& t) noexcept { return operator new(n, al, t); }

void operator delete(void* p) noexcept { Delete(p); }
void operator delete[](void* p) noexcept { Delete(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete(void* p, std::size_t) noexcept { Delete(p); }
void operator delete[](void* p, std::size_t) noexcept { Delete(p); }
void operator delete(void* p, std::align_val_t) noexcept { Delete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { Delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { Delete(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { Delete(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { Delete(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { Delete(p); }
#endif
