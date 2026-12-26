// The engine's own C++ objects on the game's own block of memory, on macOS (src/app/new_delete.cpp is the one for
// Windows and Linux, and is compiled to nothing on Apple). A saved game is the block written to a file, so every object
// of the simulation has to lie in it (docs/save-load.md): where a thread works in a heap of the block (core/sim_heap.h,
// tl_heap), new takes its memory there, as in that file.
//
// Outside the block the memory is the C runtime's own, not mimalloc's as in that file. With mimalloc's operators in the
// program on a Mac, the creation of its first window ended in abort() inside CoreText (2026-12-11, Apple Silicon:
// TOpenTypeMorph::ShapeGlyphs freed by free() a pointer that new had given it), and the same program without the
// operators opened its window and ran: macOS's own code gives back by free() what it took by new. malloc's pointer is
// free()'s own, so that way is left open.
//
// The block itself is opened by simheap::Open, which on macOS maps its address without a flag Linux has
// (src/core/sim_heap.cpp).
#if defined(__APPLE__)
#include <cstdlib>
#include <new>

#include "core/sim_heap.h"

using moho::simheap::Contains;
using moho::simheap::tl_heap;

static inline void* HeapNew(std::size_t n) {
  return tl_heap < 0 ? std::malloc(n ? n : 1) : moho::simheap::Alloc(tl_heap, n);
}
static inline void* HeapNewAligned(std::size_t n, std::size_t a) {
  if (tl_heap >= 0) return moho::simheap::Alloc(tl_heap, n, a);
  return std::aligned_alloc(a, (n + a - 1) / a * a);  // (aligned_alloc takes a size that is a multiple of the alignment)
}
static inline void HeapDelete(void* p) noexcept {
  if (Contains(p)) moho::simheap::Free(tl_heap, p);
  else std::free(p);
}

void* operator new(std::size_t n) {
  if (void* p = HeapNew(n)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return HeapNew(n); }
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void* operator new(std::size_t n, std::align_val_t al) {
  if (void* p = HeapNewAligned(n, static_cast<std::size_t>(al))) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n, std::align_val_t al) { return operator new(n, al); }
void* operator new(std::size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
  return HeapNewAligned(n, static_cast<std::size_t>(al));
}
void* operator new[](std::size_t n, std::align_val_t al, const std::nothrow_t& t) noexcept { return operator new(n, al, t); }

void operator delete(void* p) noexcept { HeapDelete(p); }
void operator delete[](void* p) noexcept { HeapDelete(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { HeapDelete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { HeapDelete(p); }
void operator delete(void* p, std::size_t) noexcept { HeapDelete(p); }
void operator delete[](void* p, std::size_t) noexcept { HeapDelete(p); }
void operator delete(void* p, std::align_val_t) noexcept { HeapDelete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { HeapDelete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { HeapDelete(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { HeapDelete(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { HeapDelete(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { HeapDelete(p); }
#endif
