// The sim's worker pool: see workers.h.
#include "core/workers.h"

#include "core/sim_heap.h"

#include "core/placement.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "core/backtrace.h"
#include "core/crash.h"
#include "core/fpenv.h"
#include "core/log.h"
#include "core/profile.h"
#include "script/lua.hpp"

extern "C" {
// third_party/lua/lstate.h lua_lock: this thread's "a task runs here" flag (defined in lapi.c), read inline by every
// Lua API entry (lapi.c's lua_gpg_task_used_lua stops the program when a task broke the rule)
#if defined(_MSC_VER) && !defined(__clang__)
extern __declspec(thread) int lua_gpg_in_task;
#else
extern __thread int lua_gpg_in_task;
#endif
extern void (*lua_gpg_task_used_hook)(lua_State* L);  // (MOHO64_PAR_LUACHECK=log)
}

namespace moho {

namespace {
// The most threads a pool has. A game in its own block of memory (core/sim_heap.h) gives every thread of the pool a heap
// of its own, simheap::kSimThreadHeap + its number: a pool larger than the block's heaps would work past them.
constexpr int kMostThreads = 128;
static_assert(simheap::kSimThreadHeap + kMostThreads <= simheap::kHeaps, "a heap of the block for every thread of the pool");
thread_local int t_threads = 0;  // ThreadsOverride (0: none)

// A ParallelFor task runs on this thread (lua_gpg_in_task, lstate.h): every Lua API entry tests it inline.
struct TaskScope {
  int was;
  TaskScope() : was(lua_gpg_in_task) { lua_gpg_in_task = 1; }
  ~TaskScope() { lua_gpg_in_task = was; }
};

uint64_t SplitMix(uint64_t& s) {
  uint64_t z = (s += 0x9e3779b97f4a7c15ull);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

inline void CpuRelax() {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  asm volatile("yield");
#else
  std::this_thread::yield();
#endif
}

double Ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

ThreadsOverride::ThreadsOverride(int n) : was_(t_threads) {
  if (n > 0) t_threads = std::clamp(n, 1, kMostThreads);
}
ThreadsOverride::~ThreadsOverride() { t_threads = was_; }

bool InParallelTask() { return lua_gpg_in_task != 0; }

void NoteLazyFillInTask(const char* what) {
  static std::mutex m;
  static std::vector<const char*> said;
  std::lock_guard<std::mutex> lock(m);
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  for (const char* s : said)
    if (s == what) return;
  said.push_back(what);
  std::fprintf(stderr, "moho64: a shared cache was filled inside a parallel task: %s\n", what);
}

int ThreadsFromEnvironment() {
  if (t_threads > 0) return t_threads;
  const char* v = std::getenv("MOHO64_THREADS");
  if (!v || !*v) return 1;
  int n = std::strcmp(v, "cores") == 0 ? 0 : std::atoi(v);
  if (n <= 0) n = static_cast<int>(std::thread::hardware_concurrency());
  return std::clamp(n, 1, kMostThreads);
}

namespace {
// MOHO64_PAR_LUACHECK=log (with MOHO64_PAR_CHECK): a task's Lua call is logged, once per chain of callers (image
// offsets, innermost first, for llvm-symbolizer), and goes on, instead of stopping the program at the first: the audit
// of what a stage still runs in Lua before it may go to the pool. Only the order check runs tasks on the calling
// thread, so the call itself is safe there.
void LogTaskLua(lua_State*) {
  static std::mutex m;
  static std::vector<uint64_t> seen;
  void* fr[24];
  const int n = CaptureFrames(fr, 24);
  uint64_t h = 1469598103934665603ull;
  for (int i = 2; i < n && i < 12; ++i) h = (h ^ ImageOffset(fr[i])) * 1099511628211ull;
  std::lock_guard<std::mutex> lock(m);
  if (std::find(seen.begin(), seen.end(), h) != seen.end()) return;
  const simheap::Scope outside(-1);  // (a list that outlives the game: core/sim_heap.h)
  seen.push_back(h);
  std::string line = "moho64: a parallel task called the Lua API at";
  char b[32];
  for (int i = 2; i < n && i < 22; ++i) {
    std::snprintf(b, sizeof b, " +0x%llx", static_cast<unsigned long long>(ImageOffset(fr[i])));
    line += b;
  }
  std::fprintf(stderr, "%s\n", line.c_str());
}
}  // namespace

ParCheck ParCheckFromEnvironment() {
  ParCheck c;
  const char* v = std::getenv("MOHO64_PAR_CHECK");
  if (!v || !*v) return c;
  if (const char* l = std::getenv("MOHO64_PAR_LUACHECK"); l && std::strcmp(l, "log") == 0)
    lua_gpg_task_used_hook = LogTaskLua;
  if (std::strncmp(v, "shuffle", 7) == 0) {
    c.mode = ParCheck::kShuffle;
    if (v[7] == ':') c.seed = std::strtoull(v + 8, nullptr, 0);
  } else if (std::strcmp(v, "reverse") == 0) {
    c.mode = ParCheck::kReverse;
  }
  return c;
}

void ParallelStats::Add(const char* stage, double wallMs, double busyMs, double longestMs, int threads) {
  for (Stage* a : {&run[stage], &beat[stage]}) {
    ++a->calls;
    a->wallMs += wallMs;
    a->busyMs += busyMs;
    a->longestMs = std::max(a->longestMs, longestMs);
    a->waitMs += std::max(0.0, wallMs * threads - busyMs);
    a->threads = threads;
  }
  runWallMs += wallMs;
}

std::string ParallelStats::BeatLines(uint32_t tick, double beatMs) const {
  if (beat.empty()) return "";
  std::string r;
  char b[256];
  double par = 0;
  for (const auto& [name, a] : beat) {
    std::snprintf(b, sizeof b, "\nprofile hitch tick %u parallel %s: %llu call(s), wall %.2f ms, busy %.2f ms, longest task %.3f ms",
                  tick, name.c_str(), static_cast<unsigned long long>(a.calls), a.wallMs, a.busyMs, a.longestMs);
    r += b;
    par += a.wallMs;
  }
  std::snprintf(b, sizeof b, "\nprofile hitch tick %u serial share %.1f%%", tick, beatMs > 0 ? 100.0 * (beatMs - par) / beatMs : 100.0);
  return r + b;
}

std::string ParallelStats::Summary(double tickMs) const {
  if (run.empty()) return "";
  std::string r;
  char b[320];
  for (const auto& [name, a] : run) {
    std::snprintf(b, sizeof b,
                  "profile: parallel %-20s %8llu calls, wall %8.2f s, busy %8.2f s (%.2f x on %d threads), longest task "
                  "%.3f ms, waiting %.2f s\n",
                  name.c_str(), static_cast<unsigned long long>(a.calls), a.wallMs / 1000.0, a.busyMs / 1000.0,
                  a.wallMs > 0 ? a.busyMs / a.wallMs : 0.0, a.threads, a.longestMs, a.waitMs / 1000.0);
    r += b;
  }
  std::snprintf(b, sizeof b, "profile: serial share of the beats %.1f%% (parallel stages %.2f s of the tick time %.2f s)\n",
                tickMs > 0 ? 100.0 * (tickMs - runWallMs) / tickMs : 100.0, runWallMs / 1000.0, tickMs / 1000.0);
  return r + b;
}

// (core/placement.h: in MOHO64_PLACE=all the pool takes at most the big-cache processors' count, and each worker pins
// itself there; the results do not depend on the pool's size, docs/multicore.md 1)
WorkerPool::WorkerPool(int threads, ParCheck check) : threads_(std::clamp(place::PoolThreads(threads), 1, kMostThreads)), check_(check) {
  stats_.resize(static_cast<size_t>(threads_));
  if (check_.mode != ParCheck::kOff) return;  // (the order check runs every task on the calling thread)
  seats_.reset(new Seat[static_cast<size_t>(threads_)]);
  workers_.reserve(static_cast<size_t>(threads_ - 1));
  for (int i = 1; i < threads_; ++i) workers_.emplace_back([this, i] { WorkerMain(i); });
}

WorkerPool::~WorkerPool() {
  // Only the workers that were made are woken and joined: with the order check on (MOHO64_PAR_CHECK) the pool keeps
  // its slot count but makes no worker and no seat (seats_ is null), and walking 1..threads_ - 1 there locked a seat
  // that does not exist (a crash at exit with MOHO64_THREADS=32 and shuffle / reverse). Every worker is joined
  // before the members it uses (seats_, mutex_, done_) go with the pool.
  quit_.store(true, std::memory_order_release);
  for (size_t i = 1; i <= workers_.size(); ++i) {
    { std::lock_guard<std::mutex> g(seats_[i].m); }  // (taken and let go: a worker between its test and its wait sees quit_)
    seats_[i].cv.notify_one();
  }
  for (std::thread& t : workers_) t.join();
}

// A worker sleeps on its own seat until a job takes it: job_ word = (generation << 16) | helpers, and a job takes the
// workers 1..helpers (the first ones, so the same few stay warm); the others are not woken. A helper of job g always
// sees g: g + 1 is published only after every helper of g has finished (running_ == 0).
void WorkerPool::WorkerMain(int index) {
  MOHO_THREAD_NAME(("worker " + std::to_string(index)).c_str());  // (the profiler build's timeline)
  place::PinWorkerThread();
  CrashGuardThread();
  uint64_t seenGen = 0;
  Seat& seat = seats_[static_cast<size_t>(index)];
  for (;;) {
    uint64_t w = 0;
    {
      std::unique_lock<std::mutex> g(seat.m);
      seat.cv.wait(g, [&] {
        w = jobWord_.load(std::memory_order_acquire);
        // (not for a job, or not yet, that has fewer helpers: RunBeside wakes its later ones by the same job's word)
        return quit_.load(std::memory_order_acquire) || ((w >> 16) != seenGen && index <= static_cast<int>(w & 0xffff));
      });
    }
    if (quit_.load(std::memory_order_acquire)) return;
    seenGen = w >> 16;
    RunChunks(index, timedJob_);
    if (running_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      std::lock_guard<std::mutex> g(mutex_);
      done_.notify_one();
    }
  }
}

// firsts: takes the job's long items before the short ones (RunBeside: a worker; the calling thread only at the end)
void WorkerPool::RunChunks(int worker, bool timed, bool firsts) {
  SimFpScope fp;  // (every task in the sim's floating-point state, core/fpenv.h)
  TaskScope task;
  struct Place {  // the job's stage is this thread's place for a crash's lines (core/crash.h) while it runs chunks
    const char* prev = g_crashPlace.stage;
    explicit Place(const char* s) { g_crashPlace.stage = s; }
    ~Place() { g_crashPlace.stage = prev; }
  } place(job_.stage);
  struct Channel {  // the job's log channel is this thread's while it runs chunks (core/log.h: another sim's warnings
                    // stay out of the game's count on the workers too)
    int prev = LogTallyChannelNow();
    explicit Channel(int c) { LogTallyChannel(c); }
    ~Channel() { LogTallyChannel(prev); }
  } channel(job_.channel);
  simheap::Scope heap(job_.block ? simheap::kSimThreadHeap + worker : -1);
  WorkerStats& st = stats_[static_cast<size_t>(worker)];
  while (firsts && job_.first) {
    const size_t i = nextFirst_.fetch_add(1, std::memory_order_relaxed);
    if (i >= job_.firsts) break;
    const double t0 = timed ? Ms() : 0;
    job_.first(job_.ctx, i, i + 1, worker);
    if (!timed) continue;
    const double d = Ms() - t0;
    st.busyMs += d;
    st.longestMs = std::max(st.longestMs, d);
  }
  const size_t chunks = chunksNow_.load(std::memory_order_acquire);
  if (chunks == 0) return;  // (RunBeside: none, or none ready yet; no number is taken then)
  for (;;) {
    const size_t c = nextChunk_.fetch_add(1, std::memory_order_relaxed);
    if (c >= chunks) return;
    const size_t b = c * job_.grain, e = std::min(job_.count, b + job_.grain);
#if defined(TRACY_ENABLE)
    const TracyCZoneCtx zone = ___tracy_emit_zone_begin(job_.chunkZone, job_.chunkZone != nullptr);
    struct End {
      TracyCZoneCtx z;
      ~End() { ___tracy_emit_zone_end(z); }
    } end{zone};
#endif
    if (!timed) {
      job_.fn(job_.ctx, b, e, worker);
      if (job_.first) chunksLeft_.fetch_sub(1, std::memory_order_release);
      continue;
    }
    const double t0 = Ms();
    job_.fn(job_.ctx, b, e, worker);
    if (job_.first) chunksLeft_.fetch_sub(1, std::memory_order_release);
    const double d = Ms() - t0;
    st.busyMs += d;
    st.longestMs = std::max(st.longestMs, d);
  }
}

void WorkerPool::RunChecked(const char*, size_t count, Fn fn, void* ctx) {
  if (order_.size() < count) order_.resize(count);
  for (size_t i = 0; i < count; ++i) order_[i] = check_.mode == ParCheck::kReverse ? count - 1 - i : i;
  if (check_.mode == ParCheck::kShuffle) {  // Fisher-Yates, a new shuffle at each call
    uint64_t s = check_.seed ^ (++calls_ * 0x2545f4914f6cdd1dull);
    for (size_t i = count; i > 1; --i) std::swap(order_[i - 1], order_[static_cast<size_t>(SplitMix(s) % i)]);
  }
  SimFpScope fp;
  TaskScope task;
  MOHO_ZONE("parallel stage (order check)");
  for (size_t k = 0; k < count; ++k) fn(ctx, order_[k], order_[k] + 1, static_cast<int>(k % static_cast<size_t>(threads_)));
}

void WorkerPool::Run(const char* stage, size_t count, size_t grain, Fn fn, void* ctx) {
  if (count == 0) return;
  if (InParallelTask()) {  // (a stage from inside a stage would overwrite the pool's job: a bug, never quietly)
    fprintf(stderr, "moho64: the parallel stage \"%s\" was started inside \"%s\"\n", stage, job_.stage ? job_.stage : "?");
    abort();
  }
  if (grain == 0) grain = 1;
  struct Place {  // the calling thread's place for a crash's lines (core/crash.h) while the stage runs
    const char* prev = g_crashPlace.stage;
    explicit Place(const char* s) { g_crashPlace.stage = s; }
    ~Place() { g_crashPlace.stage = prev; }
  } place(stage);
#if defined(TRACY_ENABLE)
  // (the profiler build: the call's zone, named by its stage; the places are made once per stage name)
  const bool traced = trace::Connected();
  const TracyCZoneCtx callZone = ___tracy_emit_zone_begin(traced ? trace::PlaceFor(stage, "parallel ", 0x2e8b57) : nullptr, traced);
  struct EndCall {
    TracyCZoneCtx z;
    ~EndCall() { ___tracy_emit_zone_end(z); }
  } endCall{callZone};
  const ___tracy_source_location_data* chunkZone = traced ? trace::PlaceFor(stage, "", 0x66cdaa) : nullptr;
#endif
  const bool timed = prof::On();  // (the profiler's parallel view: the call's wall time, busy time, longest task)
  const double t0 = timed ? Ms() : 0;
  if (check_.mode != ParCheck::kOff) {
    RunChecked(stage, count, fn, ctx);
    if (timed) {
      const double w = Ms() - t0;
      parallel_->Add(stage, w, w, w, 1);
    }
    return;
  }
  if (threads_ == 1 || count <= grain) {  // (one chunk, or no workers: on the calling thread, as the serial code)
    {
      TaskScope task;
#if defined(TRACY_ENABLE)
      const TracyCZoneCtx zone = ___tracy_emit_zone_begin(chunkZone, traced);
      struct End {
        TracyCZoneCtx z;
        ~End() { ___tracy_emit_zone_end(z); }
      } end{zone};
#endif
      fn(ctx, 0, count, 0);
    }
    if (timed) {
      const double w = Ms() - t0;
      parallel_->Add(stage, w, w, w, 1);
    }
    return;
  }
  if (timed)
    for (WorkerStats& s : stats_) s = WorkerStats{};
  job_ = Job{fn, ctx, count, grain, (count + grain - 1) / grain};
  job_.stage = stage;
  job_.channel = LogTallyChannelNow();
  job_.block = simheap::tl_heap >= 0;
#if defined(TRACY_ENABLE)
  job_.chunkZone = chunkZone;
#endif
  nextChunk_.store(0, std::memory_order_relaxed);
  chunksNow_.store(job_.chunks, std::memory_order_relaxed);  // (StartJob's word publishes it)
  // Only as many workers as the job has chunks beyond the calling thread's first are woken, each on its own seat
  // (waking all of them, on one mutex, cost about 0.1 ms a call with 31 workers: more than a small stage's work).
  StartJob(static_cast<int>(std::min<size_t>(static_cast<size_t>(threads_ - 1), job_.chunks - 1)), timed);
  RunChunks(0, timed);  // (the calling thread is worker 0)
  WaitHelpers();
  if (timed) {
    double busy = 0, longest = 0;
    for (const WorkerStats& s : stats_) busy += s.busyMs, longest = std::max(longest, s.longestMs);
    parallel_->Add(stage, Ms() - t0, busy, longest, threads_);
  }
}

// Wakes workers 1 to helpers for job_, which is written, as are the counters it is claimed by.
void WorkerPool::StartJob(int helpers, bool timed) {
  timedJob_ = timed;
  running_.store(helpers, std::memory_order_relaxed);
  jobWord_.store((++generation_ << 16) | static_cast<uint64_t>(helpers), std::memory_order_release);
  for (int i = 1; i <= helpers; ++i) {
    { std::lock_guard<std::mutex> g(seats_[static_cast<size_t>(i)].m); }
    seats_[static_cast<size_t>(i)].cv.notify_one();
  }
}

// Wakes workers from + 1 to to for the job that runs (RunBeside: what they take is ready).
void WorkerPool::MoreHelpers(int from, int to) {
  if (to <= from) return;
  running_.fetch_add(to - from, std::memory_order_relaxed);
  jobWord_.store((generation_ << 16) | static_cast<uint64_t>(to), std::memory_order_release);
  for (int i = from + 1; i <= to; ++i) {
    { std::lock_guard<std::mutex> g(seats_[static_cast<size_t>(i)].m); }
    seats_[static_cast<size_t>(i)].cv.notify_one();
  }
}

// The calling thread has nothing else to do: it watches the count for a while (about 0.2 ms), then sleeps.
void WorkerPool::WaitHelpers() {
  if (running_.load(std::memory_order_acquire) == 0) return;
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(200);
  for (unsigned k = 1; running_.load(std::memory_order_acquire) != 0; ++k) {
    CpuRelax();
    if ((k & 255) == 0 && std::chrono::steady_clock::now() > until) {
      std::unique_lock<std::mutex> g(mutex_);
      done_.wait(g, [&] { return running_.load(std::memory_order_acquire) == 0; });
      break;
    }
  }
}

void WorkerPool::RunBeside(const char* stage, size_t firsts, size_t (*ready)(void*), Fn first, Fn item, void (*after)(void*), void* ctx) {
  if (InParallelTask()) {  // (as Run)
    fprintf(stderr, "moho64: the parallel stage \"%s\" was started inside \"%s\"\n", stage, job_.stage ? job_.stage : "?");
    abort();
  }
  const bool timed = prof::On();
  const double t0 = timed ? Ms() : 0;
  const auto prepare = [&] {
    TaskScope task;
    return ready(ctx);
  };
  const auto follow = [&] {  // (marked as a task: nothing in it starts a stage of its own, no Lua call in it goes unseen)
    TaskScope task;
    after(ctx);
  };
  if (check_.mode != ParCheck::kOff) {  // (the order check: what is made ready, the short items and what follows run BEFORE the long items, which shows one that reads it)
    const size_t count = prepare();
    if (count) RunChecked(stage, count, item, ctx);
    follow();
    if (firsts) RunChecked(stage, firsts, first, ctx);
  } else if (threads_ == 1) {
    {
      TaskScope task;
      for (size_t i = 0; i < firsts; ++i) first(ctx, i, i + 1, 0);
    }
    const size_t count = prepare();
    {
      TaskScope task;
      for (size_t i = 0; i < count; ++i) item(ctx, i, i + 1, 0);
    }
    follow();
  } else {
    const char* const place = g_crashPlace.stage;  // (the calling thread's place for a crash's lines, as in Run)
    g_crashPlace.stage = stage;
    if (timed)
      for (WorkerStats& s : stats_) s = WorkerStats{};
    job_ = Job{item, ctx, 0, 1, 0};
    job_.first = first;
    job_.firsts = firsts;
    job_.stage = stage;
    job_.channel = LogTallyChannelNow();
    job_.block = simheap::tl_heap >= 0;
    nextChunk_.store(0, std::memory_order_relaxed);
    nextFirst_.store(0, std::memory_order_relaxed);
    chunksNow_.store(0, std::memory_order_relaxed);
    const int longs = static_cast<int>(std::min<size_t>(static_cast<size_t>(threads_ - 1), firsts));
    StartJob(longs, timed);  // (one worker for each long item, as far as there are; the others when the short ones are ready)
    const double p0 = timed ? Ms() : 0;
    const size_t count = prepare();
    if (timed) stats_[0].busyMs += Ms() - p0;
    if (count) {
      job_.count = job_.chunks = count;  // (read by the workers only behind chunksNow_)
      chunksLeft_.store(count, std::memory_order_relaxed);
      chunksNow_.store(count, std::memory_order_release);
      MoreHelpers(longs, static_cast<int>(std::min<size_t>(static_cast<size_t>(threads_ - 1), static_cast<size_t>(longs) + count - 1)));
      RunChunks(0, timed, false);
    }
    while (chunksLeft_.load(std::memory_order_acquire) != 0) CpuRelax();  // (short ones: the last are nearly done)
    const double a0 = timed ? Ms() : 0;
    follow();
    if (timed) stats_[0].busyMs += Ms() - a0;
    RunChunks(0, timed);  // (a long one no worker has taken yet)
    WaitHelpers();
    g_crashPlace.stage = place;
    if (timed) {
      double busy = 0, longest = 0;
      for (const WorkerStats& s : stats_) busy += s.busyMs, longest = std::max(longest, s.longestMs);
      parallel_->Add(stage, Ms() - t0, busy, longest, threads_);
    }
    return;
  }
  if (timed) {
    const double w = Ms() - t0;
    parallel_->Add(stage, w, w, w, 1);
  }
}

bool WorkerPool::SelfTest() {
  constexpr size_t kN = 200003;
  auto item = [](size_t i) {  // an integer and a float result per item (the float one: libm and SSE in the task's state)
    const uint64_t a = (static_cast<uint64_t>(i) * 2654435761ull) ^ (i >> 3);
    const float f = std::sin(static_cast<float>(i) * 0.001f) * 3.7f + std::sqrt(static_cast<float>(i)) / 7.0f;
    return std::pair<uint64_t, float>{a, f};
  };
  uint64_t want = 0;
  std::vector<float> wantF(kN);
  for (size_t i = 0; i < kN; ++i) {
    const auto [a, f] = item(i);
    want += a;
    wantF[i] = f;
  }
  bool ok = true;
  const ParCheck saved = check_;
  const ParCheck modes[3] = {saved, ParCheck{ParCheck::kShuffle, 7}, ParCheck{ParCheck::kReverse, 0}};
  for (int m = 0; m < 3; ++m) {
    check_ = modes[m];
    std::vector<uint64_t> partial(static_cast<size_t>(threads_), 0);
    std::vector<uint8_t> seen(kN, 0);
    std::vector<float> got(kN, 0.0f);
    std::atomic<int> fpBad{0}, slotBad{0};
    FpState firstBad;
    const FpState want0 = SimFpState();
    const double t0 = Ms();
    static const char* const kStages[] = {"selftest", "selftest-shuffle", "selftest-reverse"};  // (one stage per mode)
    ParallelFor(kStages[m == 0 ? saved.mode : modes[m].mode], kN, 1000, [&](size_t b, size_t e, int w) {
      const FpState s = GetFpState();
      // (the control bits only: MXCSR's low six bits are the exceptions raised so far, e.g. an inexact result)
      if ((s.mxcsr & ~0x3fu) != (want0.mxcsr & ~0x3fu) || s.x87cw != want0.x87cw) {
        if (fpBad.fetch_add(1) == 0) firstBad = s;
      }
      if (w < 0 || w >= threads_) {
        slotBad.fetch_add(1);
        return;
      }
      for (size_t i = b; i < e; ++i) {
        const auto [a, f] = item(i);
        partial[static_cast<size_t>(w)] += a;
        ++seen[i];
        got[i] = f;
      }
    });
    const double ms = Ms() - t0;
    uint64_t sum = 0;
    for (uint64_t p : partial) sum += p;
    size_t twice = 0, never = 0, floatsOff = 0;
    for (size_t i = 0; i < kN; ++i) {
      if (seen[i] == 0) ++never;
      if (seen[i] > 1) ++twice;
      if (std::memcmp(&got[i], &wantF[i], sizeof(float)) != 0) ++floatsOff;
    }
    const bool good = sum == want && !never && !twice && !floatsOff && !fpBad && !slotBad;
    ok = ok && good;
    static const char* const kModes[] = {"off", "shuffle", "reverse"};
    Logf(LogLevel::Info,
         "workers: self-test, %d thread(s), order check %s: %s in %.2f ms (sum %s, items never %zu / twice %zu, floats "
         "differing %zu, tasks outside the sim's fp state %d%s, bad slots %d)",
         threads_, kModes[modes[m].mode], good ? "ok" : "FAILED", ms, sum == want ? "right" : "WRONG", never, twice,
         floatsOff, fpBad.load(),
         fpBad ? (" (the first: mxcsr " + std::to_string(firstBad.mxcsr) + ", x87 " + std::to_string(firstBad.x87cw) + ")").c_str()
               : "",
         slotBad.load());
  }
  // RunBeside: every long and every short item once, what follows only after the last short one, all of it done at its return
  for (int m = 0; m < 3; ++m) {
    check_ = modes[m];
    int bad = 0;
    for (size_t round = 0; round < 3000; ++round) {
      const size_t longs = round % 4, shorts = (round / 4) % 7;
      std::atomic<int> l[4] = {}, s[7] = {}, done{0};
      int after = 0, early = 0, ready = 0;
      ParallelForBeside("selftest-beside", longs, [&](size_t i) { l[i].fetch_add(1); }, [&] {
        for (size_t k = 0; k < (round % 5) * 200; ++k) done.fetch_add(0);  // (the long items are through before, or after)
        ready = 7;
        return shorts;
      }, [&](size_t i, int w) {
        if (w < 0 || w >= threads_ || ready != 7) early = 1;
        s[i].fetch_add(1);
        done.fetch_add(1);
      }, [&] {
        ++after;
        if (done.load() != static_cast<int>(shorts)) early = 1;
      });
      for (size_t i = 0; i < 4; ++i) bad += l[i].load() != (i < longs ? 1 : 0);
      for (size_t i = 0; i < 7; ++i) bad += s[i].load() != (i < shorts ? 1 : 0);
      bad += after != 1 || ready != 7 || early;
    }
    ok = ok && !bad;
    Logf(LogLevel::Info, "workers: self-test, %d thread(s), order check %d, two kinds side by side: %s", threads_, static_cast<int>(check_.mode), bad ? "FAILED" : "ok");
  }
  check_ = saved;
  // MOHO64_WORKERS_SELFTEST_LUA=1: a task that calls the Lua API, which must stop the program (when the pool has
  // workers or the order check is on; see lua_gpg_task_used_lua)
  if (std::getenv("MOHO64_WORKERS_SELFTEST_LUA")) {
    if (threads_ <= 1 && check_.mode == ParCheck::kOff) {
      Logf(LogLevel::Info, "workers: self-test: one thread and no order check: no task runs apart, nothing to test");
      return ok;
    }
    lua_State* L = lua_open();
    Logf(LogLevel::Info, "workers: self-test: a task now calls the Lua API; the program must stop here");
    // (an API call that takes the state's lock: the getters that only read the stack, lua_gettop or lua_type, take
    // none in Lua 5.0, so the check sees every call that changes a state, not every read)
    ParallelFor("selftest-lua", 4, 1, [&](size_t, size_t, int) {
      lua_pushnil(L);
      lua_settop(L, 0);
    });
    Logf(LogLevel::Error, "workers: self-test: the Lua call in a task was NOT stopped");
    lua_close(L);
    ok = false;
  }
  return ok;
}

}  // namespace moho

