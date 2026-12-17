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
#elif defined(__APPLE__)
#include <pthread/qos.h>
#include <sys/sysctl.h>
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
#endif
  return c;
}

const Caches& Get() {
  static const Caches c = Read();
  return c;
}

#ifdef __APPLE__
int ApplePerfCores() {
  int n = 0;
  size_t sz = sizeof(n);
  if (sysctlbyname("hw.perflevel0.logicalcpu", &n, &sz, nullptr, 0) == 0 && n > 0) return n;
  return 0;
}
#endif

bool Pin(bool highPriority = true) {
#ifdef _WIN32
  (void)highPriority;
  const Caches& c = Get();
  if (!c.bigMask) return false;
  GROUP_AFFINITY ga;
  std::memset(&ga, 0, sizeof ga);
  ga.Group = 0;
  ga.Mask = static_cast<KAFFINITY>(c.bigMask);
  return SetThreadGroupAffinity(GetCurrentThread(), &ga, nullptr) != 0;
#elif defined(__APPLE__)
  // Keep simulation and worker threads on Apple Silicon P-cores via QoS class.
  const qos_class_t qos = highPriority ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_USER_INITIATED;
  return pthread_set_qos_class_self_np(qos, 0) == 0;
#else
  (void)highPriority;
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
#ifdef __APPLE__
  if (const int p = ApplePerfCores(); p > 0) {
    g_unset.store(Mode::kAll, std::memory_order_relaxed);
    return std::min(p, kThreads);
  }
#endif
  // (a large L3 over fewer cores than that: the workers stay free, or all of them would share those few)
  if (Get().bigCores >= kThreads) g_unset.store(Mode::kAll, std::memory_order_relaxed);
  return std::min(static_cast<int>(std::thread::hardware_concurrency()), kThreads);
}

uint64_t BigCacheMask() { return Get().bigMask; }
int BigCacheCount() { return Get().bigCount; }

bool PinSimThread() { return ModeFromEnvironment() != Mode::kOff && Pin(true); }
bool PinWorkerThread() { return ModeFromEnvironment() == Mode::kAll && Pin(false); }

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
