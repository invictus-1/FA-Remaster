// The saved games' safety net (docs/save-load.md, part 4; Windows, MOHO64_SAVE_AUDIT=<file>): what in the block points at
// memory a save does not hold, and what outside the block points into it. Eight bytes at a time, so a number or a
// leftover that looks like an address is listed too; the lists are for reading, nothing depends on them.
#include "core/sim_heap.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace moho::simheap {
namespace {

struct Region {
  uintptr_t from, to;
  uintptr_t base;
  DWORD type, protect;
};

std::vector<Region> Regions() {
  std::vector<Region> r;
  MEMORY_BASIC_INFORMATION m;
  for (uintptr_t at = 0x10000; VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof m); at = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize) {
    const uintptr_t from = reinterpret_cast<uintptr_t>(m.BaseAddress);
    if (m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && from - kBase >= kReserve)
      r.push_back({from, from + m.RegionSize, reinterpret_cast<uintptr_t>(m.AllocationBase), m.Type, m.Protect});
  }
  return r;
}
bool Writable(DWORD p) { return (p & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0; }

}  // namespace

void Audit(FILE* out) {
  Scope outside(-1);
  const std::vector<Region> regions = Regions();
  const uintptr_t self = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  auto find = [&](uintptr_t v) -> const Region* {
    auto it = std::upper_bound(regions.begin(), regions.end(), v, [](uintptr_t a, const Region& b) { return a < b.from; });
    return it != regions.begin() && v < (--it)->to ? &*it : nullptr;
  };
  // out of the block: by (the block's heap, its size, the place in it, its first word when that is this program's)
  ULONG_PTR stackLow = 0, stackHigh = 0;
  GetCurrentThreadStackLimits(&stackLow, &stackHigh);
  struct Seen {
    size_t n = 0;
    uintptr_t block = 0, where = 0, value = 0;
  };
  std::map<std::tuple<int, size_t, size_t, uintptr_t, std::string>, Seen> away;
  ForEachUsed([&](int heap, const void* p, size_t size) {
    const uintptr_t* w = static_cast<const uintptr_t*>(p);
    const Region* f = find(w[0]);
    const uintptr_t vt = f && f->base == self ? w[0] - self : 0;
    for (size_t i = 0; i < size / 8; ++i) {
      // (below 4 GB: numbers, and this thread's stack, whose leftovers fill the padding of Lua's values)
      const bool stack = heap != 0 && w[i] - stackLow < stackHigh - stackLow;
      if ((w[i] < 0x100000000ull && !stack) || w[i] - kBase < kReserve) continue;
      const Region* r = find(w[i]);
      if (!r || r->base == self) continue;
      char kind[MAX_PATH + 16] = "memory";
      if (stack) std::strcpy(kind, "this thread's stack");
      if (r->type == MEM_IMAGE) {
        char name[MAX_PATH] = "?";
        GetModuleFileNameA(reinterpret_cast<HMODULE>(r->base), name, sizeof name);
        const char* s = std::strrchr(name, 92);
        std::snprintf(kind, sizeof kind, "module %s", s ? s + 1 : name);
      }
      Seen& s = away[{heap, size, size > 4096 ? 0 : i * 8, vt, kind}];
      if (!s.n++) s.block = reinterpret_cast<uintptr_t>(p), s.where = reinterpret_cast<uintptr_t>(w + i), s.value = w[i];
    }
  });
  std::vector<std::pair<size_t, std::string>> lines;
  for (const auto& [k, s] : away) {
    // what lies there, and the 32 bytes of the block round the word, as text
    auto text = [](uintptr_t at) {
      unsigned char raw[32];
      SIZE_T got = 0;
      ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), raw, sizeof raw, &got);
      std::string r;
      for (size_t i = 0; i < got; ++i) r += raw[i] >= 32 && raw[i] < 127 ? static_cast<char>(raw[i]) : '.';
      return r;
    };
    const std::string there = text(s.value), here = text(std::max(s.block, s.where - 16));
    char t[500];
    std::snprintf(t, sizeof t, "audit out: %zu x heap %d size %zu +%zu first word exe+0x%llx -> %s (0x%llx+%llu: 0x%llx \"%s\" in \"%s\")", s.n,
                  std::get<0>(k), std::get<1>(k), std::get<2>(k), static_cast<unsigned long long>(std::get<3>(k)), std::get<4>(k).c_str(),
                  static_cast<unsigned long long>(s.block), static_cast<unsigned long long>(s.where - s.block),
                  static_cast<unsigned long long>(s.value), there.c_str(), here.c_str());
    lines.emplace_back(s.n, t);
  }
  std::stable_sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (const auto& l : lines) std::fprintf(out, "%s\n", l.second.c_str());
  // into the block: this program's own variables by address; everything else by its region
  std::vector<uintptr_t> copy(8192);
  for (const Region& r : regions) {
    if (!Writable(r.protect) || r.type == MEM_MAPPED) continue;
    size_t n = 0;
    std::string some;
    for (uintptr_t at = r.from; at < r.to; at += copy.size() * 8) {
      SIZE_T got = 0;  // (another thread may give the memory back meanwhile)
      ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), copy.data(), std::min<size_t>(copy.size() * 8, r.to - at), &got);
      for (size_t i = 0; i < got / 8; ++i) {
        if (copy[i] - kBase >= kReserve) continue;
        const unsigned long long where = at + i * 8, v = copy[i];
        if (r.base == self) std::fprintf(out, "audit in: exe+0x%llx = 0x%llx\n", where - self, v);
        else if (++n <= 60 && (n <= 4 || (r.type == MEM_PRIVATE && (v & 0xffffff) != 0))) {
          char t[64];
          std::snprintf(t, sizeof t, " 0x%llx=0x%llx", where, v);
          some += t;
        }
      }
    }
    if (n) std::fprintf(out, "audit in: %zu x %s region 0x%llx (%zu KB):%s\n", n, r.type == MEM_IMAGE ? "module" : "memory",
                        static_cast<unsigned long long>(r.from), (r.to - r.from) / 1024, some.c_str());
  }
}

}  // namespace moho::simheap
#else
namespace moho::simheap {
void Audit(FILE*) {}
}  // namespace moho::simheap
#endif
