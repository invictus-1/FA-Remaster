// [fxthreads] (checks) A number for a state: FNV-1a over the bytes of its numbers, added one by one (no padding), for the
// checks that two ways of working out a frame leave the same state to the bit (Effects::StateHash, the viewer's
// MOHO64_DEBUG_FXHASH).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "linalg.h"

namespace render {

struct StateHasher {
  uint64_t h = 1469598103934665603ull;
  void Bytes(const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  }
  void Add(float v) { Bytes(&v, sizeof v); }
  void Add(double v) { Bytes(&v, sizeof v); }
  void Add(uint32_t v) { Bytes(&v, sizeof v); }
  void Add(uint64_t v) { Bytes(&v, sizeof v); }
  void Add(int v) { Bytes(&v, sizeof v); }
  void Add(bool v) { Add(static_cast<uint32_t>(v)); }
  void Add(Vec3 v) { Add(v.x), Add(v.y), Add(v.z); }
  void Add(Quat q) { Add(q.x), Add(q.y), Add(q.z), Add(q.w); }
  // [fxtable] a list's things, each by itself: in the list's order, or with MOHO64_DEBUG_FXHASH_ANY set whatever their order
  template <class List, class One>
  void Each(const List& list, One one) {
    static const bool any = std::getenv("MOHO64_DEBUG_FXHASH_ANY") != nullptr;
    uint64_t sum = 0;
    for (const auto& thing : list) {
      if (!any) {
        one(*this, thing);
        continue;
      }
      StateHasher own;
      one(own, thing);
      sum += own.h;
    }
    if (any) Add(sum);
  }
};

}  // namespace render
