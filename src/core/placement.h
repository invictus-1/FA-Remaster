// Where the sim's threads run (only placement: nothing here reads or writes simulation state, so a game plays the
// same beats whatever it chooses).
//
// On a processor whose cores do not all share one size of last-level cache (AMD's X3D parts: Chris's 9950X3D has a
// 96 MB L3 on logical processors 0-15 and a 32 MB L3 on 16-31; a sim on the small-cache half ran about 40% slower,
// memory supcomlab-pc-9950x3d-ccd), the sim's thread and its worker pool can be kept on the processors of the largest
// L3. MOHO64_PLACE (read once):
//   sim                 the sim's thread there, the workers anywhere (the operating system's choice); the default of
//                       every program but a player's game (UsePlayerPlacement below)
//   all                 the sim's thread and the pool's workers on the big-cache processors; the pool takes at most
//                       as many threads as those processors (more would only queue there)
//   off                 nothing pinned (as before 2026-11-03)
// On a processor with one L3 size, or where the cache sizes cannot be read (and on a Mac), every mode leaves the threads
// where the operating system puts them. Linux: the sizes from /sys/devices/system/cpu, never past what the program was
// allowed at its start (taskset); tested with made-up processors only (2026-12-20), no time measured on a real X3D there.
// Measured 2026-11-03 (Chris's big-test game, 32 threads asked, beats 19000-24000 = 30-40 game min, two rounds in
// other orders on a busy PC): off 67.7 / 64.1 ms a beat, all 46.6 / 58.4, sim 53.0 / 48.5. The sim's thread is what
// matters. (With 32 threads. A pool of 8 on the big-cache half, measured 2026-12-15 / 16: UsePlayerPlacement.)
#pragma once

#include <cstdint>
#include <string>

namespace moho::place {

enum class Mode { kOff, kSim, kAll };
Mode ModeFromEnvironment();

// A player's game, set by its host before the first Sim is made (Chris, 2026-12-17): the mode where MOHO64_PLACE is unset
// becomes "all" if the largest L3 serves at least 8 physical cores (else it stays "sim"). The answer is how many threads
// its pool takes where MOHO64_THREADS is unset: 8, or all the machine's when it has fewer (0: unknown). Measured on his
// 9950X3D, quiet, against all 32 threads with "sim" (2026-12-15 / 16): eight M28 armies to beat 30,000 at the same speed,
// a live picture's frames the same, about a third less processor time.
int UsePlayerPlacement();

// The big-cache processors' mask (bit i = logical processor i of group 0) and their count; 0 when there is no such
// half (one L3 size, no information, more than 64 processors, or a Mac).
uint64_t BigCacheMask();
int BigCacheCount();

// Pins the calling thread to the big-cache processors when `mode` asks for its kind of thread (sim: the thread that
// runs the beats; worker: a pool's worker). Returns whether it pinned.
bool PinSimThread();
bool PinWorkerThread();

// Whether PinSimThread was asked on the calling thread since it began or since its last ReleaseThread (Sim::Tick asks
// once per thread). ReleaseThread: the calling thread gets back the placement it had before PinSimThread pinned it, and
// the next beat it runs pins it again; on a thread that was not pinned the placement stays as it is. For a host whose
// other thread runs beats for a while (moho64ui's window thread during a jump on the replay timeline).
bool SimThreadAsked();
void ReleaseThread();

// A pool of n threads under this placement: n, or at most BigCacheCount() in mode "all".
int PoolThreads(int n);

// Called first by a thread that another than the host's own start may have made (the pool's workers do it themselves):
// on Linux a new thread begins with its maker's placement, so one made by the pinned sim's thread would stay on the
// big-cache processors too. On Windows and a Mac a new thread is free, and this does nothing.
#ifdef __linux__
void FreeNewThread();
#else
inline void FreeNewThread() {}
#endif

std::string Describe();  // one line for the log: the caches seen and what the mode does
}  // namespace moho::place
