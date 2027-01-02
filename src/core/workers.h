// The sim's worker pool (docs/multicore.md 2, step 0): a fixed set of threads made once per Sim, and one entry point
// for every parallel stage, ParallelFor, over an index range.
//
// MOHO64_THREADS=<n> sets the pool's size: 1 (the default) makes no thread at all, and ParallelFor calls its task once
// over the whole range on the calling thread, which is today's behaviour exactly; n > 1 makes n - 1 workers, and the
// calling thread works with them; "cores" (or 0) takes the machine's hardware threads.
//
// MOHO64_PAR_CHECK=shuffle[:<seed>] | reverse: the order check without threads. ParallelFor then runs the range one
// item at a time on the calling thread, in a shuffled order (a fixed seed by default, and a different shuffle at each
// call) or in reverse, and gives each item a worker index that cycles through the pool's slots. A stage whose
// result depends on its task order, or on which slot's scratch an item uses, shows it in the fingerprints at once.
//
// The rules a task keeps (multicore.md 1): it reads only state nothing writes during its stage, writes only its own
// items and its worker's scratch, allocates nothing on a hot path, and never touches a Lua state. While a task runs,
// a Lua API call that takes the state's lock (every call that changes a state; Lua 5.0's getters that only read the
// stack, lua_gettop or lua_type, take none) aborts the program with a message (lua_lock's test of this thread's
// lua_gpg_in_task, third_party/lua/lstate.h), whether the task runs on a worker or, with the order check, on the
// calling thread. Every task on a worker runs in
// the sim's floating-point state (core/fpenv.h); one on the calling thread runs in the caller's, which every sim
// entry has set already.
//
// Under MOHO64_PROFILE each call's wall time, its tasks' summed busy time and its longest task go to the pool's
// ParallelStats, named by the stage: the profiler's parallel view (sim.cpp PhaseTimer prints it).
//
// In the profiler build (core/trace.h) every call but RunBeside's is a zone "parallel <stage>" on the calling thread, each chunk a
// zone "<stage>" on the thread that ran it, and the workers are named "worker <n>" in the timeline.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/trace.h"

namespace moho {

struct ParCheck {
  enum Mode { kOff, kShuffle, kReverse };
  Mode mode = kOff;
  uint64_t seed = 0x5eed;
};

int ThreadsFromEnvironment();       // MOHO64_THREADS (at least 1; 1 when unset), or this thread's ThreadsOverride
// While it lives, the pools made on this thread take n threads in place of MOHO64_THREADS (n <= 0: no override):
// moho64 --together runs its second copy's sim with its own count.
class ThreadsOverride {
 public:
  explicit ThreadsOverride(int n);
  ~ThreadsOverride();
  ThreadsOverride(const ThreadsOverride&) = delete;
  ThreadsOverride& operator=(const ThreadsOverride&) = delete;

 private:
  int was_;
};
ParCheck ParCheckFromEnvironment();  // MOHO64_PAR_CHECK
// A ParallelFor task runs on this thread now (on a worker, or on the calling thread inside ParallelFor): work that could
// split itself over the pool (a path grid's build) does not start another stage from inside one.
bool InParallelTask();
// A lazily made shared cache filled inside a parallel task: said once per site (stderr), as a bug. The stages that run
// on the pool make such caches before (parallel mode step 4.6's race hunt: a cache filled by its first reader is the
// write neither the order check nor the write trap sees).
void NoteLazyFillInTask(const char* what);

// The profiler's parallel view (MOHO64_PROFILE; docs/multicore.md 2), one per pool and so one per Sim (multicore
// step 1: no process-wide state). Per stage: its calls, its wall time, its tasks' summed busy time, the speed-up
// busy / wall, its longest task, and the time workers waited (threads x wall - busy); and the serial share of the
// beats' time, the part no stage runs in parallel, which limits the speed-up. Written by the pool's calling thread
// only. Measuring only: nothing of the simulation reads it.
struct ParallelStats {
  struct Stage {
    uint64_t calls = 0;
    double wallMs = 0, busyMs = 0, longestMs = 0, waitMs = 0;
    int threads = 1;
  };
  std::map<std::string, Stage> run, beat;  // the whole run's; the beat's (cleared by EndBeat)
  double runWallMs = 0;

  void Add(const char* stage, double wallMs, double busyMs, double longestMs, int threads);
  std::string BeatLines(uint32_t tick, double beatMs) const;  // a hitch beat's lines ("\nprofile hitch tick ..."; "" when none ran)
  void EndBeat() { beat.clear(); }
  std::string Summary(double tickMs) const;  // the run summary's lines ("" when no stage ran)
};

class WorkerPool {
 public:
  explicit WorkerPool(int threads = 1, ParCheck check = {});
  ~WorkerPool();
  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  // The worker slots a task's index runs over (1 without workers): callers size their per-worker scratch by it.
  int Threads() const { return threads_; }
  ParCheck Check() const { return check_; }
  // The parallel view's numbers (MOHO64_PROFILE); shared, so that a profiler may outlive the pool.
  const std::shared_ptr<ParallelStats>& Stats() const { return parallel_; }

  // fn(begin, end, worker) over [0, count) in chunks of `grain` items (at least 1); returns when all are done.
  // `stage` names it in the profiler (a string that lives as long as the program).
  template <class F>
  void ParallelFor(const char* stage, size_t count, size_t grain, F&& fn) {
    Run(stage, count, grain, [](void* c, size_t b, size_t e, int w) { (*static_cast<std::remove_reference_t<F>*>(c))(b, e, w); },
        &fn);
  }
  // Two things at once: `firsts` long items first(i), which the workers take, and beside them count() short ones
  // item(i, worker) with what follows from them, after(): the calling thread runs it once every short item is done, while
  // the long ones may still run. It takes short items itself, and long ones only when nothing else is left for it. after()
  // is no task of the pool but must keep a task's rules towards the long items: they read nothing it writes, it reads
  // nothing they write, it starts no stage and touches no Lua state. Returns when all is done.
  // count(): how many short items there are, asked on the calling thread once the long ones have begun: it may make them
  // ready first (under the same rules as after()).
  template <class A, class N, class B, class C>
  void ParallelForBeside(const char* stage, size_t firsts, A&& first, N&& count, B&& item, C&& after) {
    struct Ctx {
      std::remove_reference_t<A>* a;
      std::remove_reference_t<N>* n;
      std::remove_reference_t<B>* b;
      std::remove_reference_t<C>* c;
    } ctx{&first, &count, &item, &after};
    RunBeside(stage, firsts, [](void* c) -> size_t { return (*static_cast<Ctx*>(c)->n)(); },
              [](void* c, size_t i, size_t, int) { (*static_cast<Ctx*>(c)->a)(i); },
              [](void* c, size_t i, size_t, int w) { (*static_cast<Ctx*>(c)->b)(i, w); },
              [](void* c) { (*static_cast<Ctx*>(c)->c)(); }, &ctx);
  }
  using Fn = void (*)(void* ctx, size_t begin, size_t end, int worker);
  void Run(const char* stage, size_t count, size_t grain, Fn fn, void* ctx);
  void RunBeside(const char* stage, size_t firsts, size_t (*ready)(void*), Fn first, Fn item, void (*after)(void*), void* ctx);

  // A check of the pool itself (moho64 --workers-selftest): every item once, each worker's scratch apart, the sim's
  // floating-point state in every task, and the same sums in every order. Logs what it found; true when all held.
  bool SelfTest();

 private:
  struct Job {
    Fn fn = nullptr;
    void* ctx = nullptr;
    size_t count = 0, grain = 1, chunks = 0;
    const char* stage = nullptr;  // (a worker's place for a crash's lines while it runs the job: core/crash.h)
    Fn first = nullptr;  // (RunBeside: the long items, `firsts` of them, claimed by nextFirst_; fn's are the short ones)
    size_t firsts = 0;
    bool block = false;  // the calling thread works in the game's block of memory (core/sim_heap.h): the workers too
    int channel = 0;  // the calling thread's log channel (core/log.h LogTallyChannel): the workers' for the job
#if defined(TRACY_ENABLE)
    const ___tracy_source_location_data* chunkZone = nullptr;  // (the profiler build: each chunk's zone)
#endif
  };
  struct alignas(64) WorkerStats {
    double busyMs = 0, longestMs = 0;
  };
  void WorkerMain(int index);
  void RunChunks(int worker, bool timed, bool firsts = true);
  void StartJob(int helpers, bool timed);
  void MoreHelpers(int from, int to);
  void WaitHelpers();
  void RunChecked(const char* stage, size_t count, Fn fn, void* ctx);

  int threads_ = 1;
  ParCheck check_;
  std::vector<std::thread> workers_;
  struct alignas(64) Seat {  // a worker's own wake-up
    std::mutex m;
    std::condition_variable cv;
  };
  std::unique_ptr<Seat[]> seats_;      // [threads_] (0 unused: the calling thread)
  std::mutex mutex_;                   // (with done_: the calling thread's wait, after its watch)
  std::condition_variable done_;
  uint64_t generation_ = 0;            // the calling thread's job count
  std::atomic<uint64_t> jobWord_{0};   // (generation << 16) | helpers of the job now
  std::atomic<int> running_{0};        // helpers still in the job
  std::atomic<bool> quit_{false};
  bool timedJob_ = false;  // the job's tasks are timed (MOHO64_PROFILE; written before jobWord_, read after it)
  Job job_;
  std::atomic<size_t> nextChunk_{0}, nextFirst_{0};
  std::atomic<size_t> chunksLeft_{0};  // (RunBeside: short items not done yet)
  std::atomic<size_t> chunksNow_{0};   // the job's chunks, once its items may be taken (RunBeside: 0 until they are ready)
  std::vector<WorkerStats> stats_;
  uint64_t calls_ = 0;          // (the order check's per-call shuffle)
  std::vector<size_t> order_;   // (the order check's items, kept between calls)
  std::shared_ptr<ParallelStats> parallel_ = std::make_shared<ParallelStats>();
};

}  // namespace moho
