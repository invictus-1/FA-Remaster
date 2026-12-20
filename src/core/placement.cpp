// core/placement.h: the sim's threads on the processors of the largest last-level cache.
#include "core/placement.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>

#include <string>
#endif

namespace moho::place {
namespace {

struct Caches {
  uint64_t bigMask = 0;  // the largest L3's processors (0: no such half)
  int bigCount = 0;
  int bigCores = 0;      // the physical cores among them
  int l3s = 0;           // the L3 caches seen
  uint64_t bigKB = 0, smallKB = 0;
};

#ifdef __linux__
// One line of a file below /sys/devices/system/cpu, "" where there is none. MOHO64_PLACE_SYS names another folder (tests).
std::string SysLine(int cpu, const char* file) {
  static const char* const root = std::getenv("MOHO64_PLACE_SYS");
  char path[512], line[256] = "";
  std::snprintf(path, sizeof path, "%s/cpu%d/%s", root && *root ? root : "/sys/devices/system/cpu", cpu, file);
  if (std::FILE* f = std::fopen(path, "r")) {
    if (!std::fgets(line, sizeof line, f)) line[0] = 0;
    std::fclose(f);
  }
  std::string s = line;
  while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
  return s;
}

// "0-7,16-23" as a mask; false where a processor past the 64th is named.
bool MaskOfList(const std::string& list, uint64_t* mask) {
  *mask = 0;
  for (const char* p = list.c_str(); *p;) {
    char* end;
    const long a = std::strtol(p, &end, 10);
    if (end == p) return false;
    long b = a;
    if (*end == '-') {
      p = end + 1;
      b = std::strtol(p, &end, 10);
      if (end == p) return false;
    }
    if (a < 0 || b < a || b > 63) return false;
    for (long i = a; i <= b; ++i) *mask |= 1ull << i;
    p = *end == ',' ? end + 1 : end;
    if (*end && *end != ',') return false;
  }
  return *mask != 0;
}

// The processors this program was allowed when it first asked (taskset, a container): never left.
uint64_t Allowed() {
  static const uint64_t m = [] {
    cpu_set_t set;
    CPU_ZERO(&set);
    uint64_t v = 0;
    if (sched_getaffinity(0, sizeof set, &set) == 0)
      for (int i = 0; i < CPU_SETSIZE; ++i)
        if (CPU_ISSET(i, &set)) {
          if (i > 63) return uint64_t{0};  // (a mask here holds 64: no choice is made on a larger machine)
          v |= 1ull << i;
        }
    return v;
  }();
  return m;
}

bool KeepTo(uint64_t mask) {  // the calling thread
  cpu_set_t set;
  CPU_ZERO(&set);
  for (int i = 0; i < 64; ++i)
    if (mask >> i & 1) CPU_SET(i, &set);
  return sched_setaffinity(0, sizeof set, &set) == 0;
}
#endif

Caches Read() {
  Caches c;
#ifdef _WIN32
  DWORD len = 0;
  GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
  if (len == 0) return c;
  std::vector<unsigned char> buf(len);
  auto* first = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data());
  if (!GetLogicalProcessorInformationEx(RelationCache, first, &len)) return c;
  uint64_t big = 0, small = ~0ull, mask = 0;
  bool otherGroup = false;
  for (DWORD at = 0; at < len;) {
    auto* e = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + at);
    if (e->Relationship == RelationCache && e->Cache.Level == 3 && e->Cache.Type != CacheInstruction) {
      ++c.l3s;
      if (e->Cache.GroupMask.Group != 0) otherGroup = true;
      const uint64_t size = e->Cache.CacheSize, m = static_cast<uint64_t>(e->Cache.GroupMask.Mask);
      if (size > big) big = size, mask = m;
      else if (size == big) mask |= m;
      if (size < small) small = size;
    }
    at += e->Size;
  }
  c.bigKB = big >> 10;
  c.smallKB = c.l3s ? small >> 10 : 0;
  // (only when the L3s differ in size: on a processor with one size every core is as good as another)
  if (c.l3s >= 2 && big > small && !otherGroup && mask) {
    c.bigMask = mask;
    for (uint64_t m = mask; m; m &= m - 1) ++c.bigCount;
    len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    buf.assign(len, 0);
    auto* cores = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data());
    if (len && GetLogicalProcessorInformationEx(RelationProcessorCore, cores, &len))
      for (DWORD at = 0; at < len;) {
        auto* e = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + at);
        if (e->Processor.GroupMask[0].Group == 0 && (static_cast<uint64_t>(e->Processor.GroupMask[0].Mask) & mask)) ++c.bigCores;
        at += e->Size;
      }
  }
#elif defined(__linux__)
  uint64_t big = 0, small = ~0ull, mask = 0, seen = 0;
  for (int cpu = 0; cpu < 64; ++cpu) {
    if (seen >> cpu & 1) continue;  // (its L3 is counted)
    for (int i = 0; i < 8; ++i) {
      char file[64];
      std::snprintf(file, sizeof file, "cache/index%d/level", i);
      const std::string level = SysLine(cpu, file);
      if (level.empty()) break;
      if (level != "3") continue;
      std::snprintf(file, sizeof file, "cache/index%d/shared_cpu_list", i);
      uint64_t m;
      if (!MaskOfList(SysLine(cpu, file), &m)) return c;  // (more than 64 processors, or a form not known: no choice made)
      std::snprintf(file, sizeof file, "cache/index%d/size", i);
      const uint64_t size = std::strtoull(SysLine(cpu, file).c_str(), nullptr, 10);  // "98304K"
      ++c.l3s;
      seen |= m;
      if (size > big) big = size, mask = m;
      else if (size == big) mask |= m;
      if (size < small) small = size;
      break;
    }
  }
  c.bigKB = big;
  c.smallKB = c.l3s ? small : 0;
  mask &= Allowed();
  if (c.l3s >= 2 && big > small && mask) {
    c.bigMask = mask;
    uint64_t cores = 0;  // (a core = the first of its threads)
    for (int cpu = 0; cpu < 64; ++cpu)
      if (mask >> cpu & 1) {
        ++c.bigCount;
        uint64_t threads;
        if (!MaskOfList(SysLine(cpu, "topology/thread_siblings_list"), &threads)) threads = 1ull << cpu;
        cores |= threads & (~threads + 1);
      }
    for (uint64_t m = cores; m; m &= m - 1) ++c.bigCores;
  }
#endif
  return c;
}

const Caches& Get() {
  static const Caches c = Read();
  return c;
}

bool Pin() {
#ifdef _WIN32
  const Caches& c = Get();
  if (!c.bigMask) return false;
  GROUP_AFFINITY ga;
  std::memset(&ga, 0, sizeof ga);
  ga.Group = 0;
  ga.Mask = static_cast<KAFFINITY>(c.bigMask);
  return SetThreadGroupAffinity(GetCurrentThread(), &ga, nullptr) != 0;
#elif defined(__linux__)
  return Get().bigMask && KeepTo(Get().bigMask);
#else
  return false;
#endif
}

std::atomic<Mode> g_unset{Mode::kSim};  // the mode where MOHO64_PLACE says nothing
}  // namespace

Mode ModeFromEnvironment() {
  static const char* const v = std::getenv("MOHO64_PLACE");
  static const Mode m = [] {
    if (!v || !*v || !std::strcmp(v, "sim")) return Mode::kSim;
    if (!std::strcmp(v, "all")) return Mode::kAll;
    return Mode::kOff;  // "off" (and anything else)
  }();
  return v && *v ? m : g_unset.load(std::memory_order_relaxed);
}

int UsePlayerPlacement() {
  constexpr int kThreads = 8;
  // (a large L3 over fewer cores than that: the workers stay free, or all of them would share those few)
  if (Get().bigCores >= kThreads) g_unset.store(Mode::kAll, std::memory_order_relaxed);
  return std::min(static_cast<int>(std::thread::hardware_concurrency()), kThreads);
}

uint64_t BigCacheMask() { return Get().bigMask; }
int BigCacheCount() { return Get().bigCount; }

namespace {
struct SimThread {
  bool asked = false, pinned = false;
#ifdef _WIN32
  GROUP_AFFINITY was;
#elif defined(__linux__)
  cpu_set_t was;
#endif
};
thread_local SimThread t_sim;
}  // namespace

bool PinSimThread() {
  t_sim.asked = true;
  if (t_sim.pinned) return true;
  if (ModeFromEnvironment() == Mode::kOff || !Get().bigMask) return false;
#ifdef _WIN32
  if (!GetThreadGroupAffinity(GetCurrentThread(), &t_sim.was)) return false;
#elif defined(__linux__)
  if (sched_getaffinity(0, sizeof t_sim.was, &t_sim.was) != 0) return false;
#endif
  return t_sim.pinned = Pin();
}

bool SimThreadAsked() { return t_sim.asked; }

void ReleaseThread() {
  if (t_sim.pinned) {
#ifdef _WIN32
    SetThreadGroupAffinity(GetCurrentThread(), &t_sim.was, nullptr);
#elif defined(__linux__)
    sched_setaffinity(0, sizeof t_sim.was, &t_sim.was);
#endif
  }
  t_sim.asked = t_sim.pinned = false;
}

bool PinWorkerThread() {
  if (ModeFromEnvironment() == Mode::kAll) return Pin();
  FreeNewThread();  // (the pinned sim's thread may have made the pool)
  return false;
}

#ifdef __linux__
void FreeNewThread() {
  if (Get().bigMask) KeepTo(Allowed());
}
#endif

int PoolThreads(int n) {
  if (ModeFromEnvironment() == Mode::kAll && BigCacheCount() > 0 && n > BigCacheCount()) return BigCacheCount();
  return n;
}

std::string Describe() {
  const Caches& c = Get();
  const Mode m = ModeFromEnvironment();
  const char* mode = m == Mode::kAll ? "all" : m == Mode::kSim ? "sim" : "off";
  const char* set = std::getenv("MOHO64_PLACE");
  const char* from = set && *set ? "" : " (not set)";
  char b[320];
#ifdef __linux__
  if (!c.bigMask && (c.bigKB == 0 || c.bigKB != c.smallKB))
    std::snprintf(b, sizeof b, "MOHO64_PLACE=%s%s: %s: the threads stay where the system puts them", mode, from,
                  c.bigKB == 0 ? "no L3 cache could be read, or more than 64 processors" : "the largest L3's processors are not among those this program may use");
  else
#endif
  if (!c.bigMask)
    std::snprintf(b, sizeof b, "MOHO64_PLACE=%s%s: %d L3 cache(s) of one size (%llu KB): the threads stay where the system puts them",
                  mode, from, c.l3s, static_cast<unsigned long long>(c.bigKB));
  else
    std::snprintf(b, sizeof b, "MOHO64_PLACE=%s%s: the largest L3 (%llu KB, against %llu KB) serves %d logical processors on %d cores (mask %llx): %s",
                  mode, from, static_cast<unsigned long long>(c.bigKB), static_cast<unsigned long long>(c.smallKB), c.bigCount, c.bigCores,
                  static_cast<unsigned long long>(c.bigMask),
                  m == Mode::kAll ? "the sim's thread and its workers run there" : m == Mode::kSim ? "the sim's thread runs there" : "nothing pinned");
  return b;
}
}  // namespace moho::place
