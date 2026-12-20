// A crash's place in the log. InstallCrashHandler (once, at start-up, after the log file is open) makes a fatal
// fault (an access violation, a stack overflow, an illegal instruction, an abort) write to the log and to stderr
// before the process ends:
//   crash: EXCEPTION_ACCESS_VIOLATION (0xc0000005) at +0x1a2b3c (reading 0x0000000000000010), tick 1234
//   crash: frame 0 +0x1a2b3c
//   crash: frame 1 +0x0f00ba
//   crash: frame 7 ntdll.dll+0x5a2c1
// The frames are the faulting thread's return addresses as offsets in the image (frame 0 is the faulting
// instruction itself), what `llvm-symbolizer --obj=<exe> --relative-address 0x<offset>` takes (with the .pdb beside
// the exe); on Linux `addr2line -e <program>` with the program's own base added (core/backtrace.h). Then the log's buffer is flushed: without it a crash loses the last
// few KB of the log. The process then ends as it would have (the same exit code: 139 / 0xc0000005 in Git Bash).
#pragma once

#include <cstddef>
#include <cstdint>

namespace moho {

void InstallCrashHandler();

// What a crash leaves for the player to send, beside the lines above (Windows; elsewhere this does nothing). Call
// it after InstallCrashHandler, when the log's name is known.
//   dumpFile (UTF-8; "" = none): a crash also writes a small memory dump there (every thread's stack and registers;
//     dbghelp.dll, a part of Windows, loaded here and not at the crash) and says so in the log:
//     "crash: dump written to <file>". It opens in WinDbg or Visual Studio with the build's .pdb.
//   messageBox: a crash then shows one window that names the log file and the dump (for the programs with a
//     window; the headless program never asks for it, a test run must not wait for a click).
// Every crash also names the build: "crash: build <core/build_stamp.h>".
void CrashSetReport(const char* logFile, const char* dumpFile, bool messageBox);

// Linux: gives the calling thread a stack of its own for the crash handler, so that a stack overflow there is reported
// too (InstallCrashHandler does it for its own thread only). Once per thread; the pool's workers and the thread that runs
// the beats call it. Elsewhere it does nothing.
void CrashGuardThread();

// The calling thread's number, as CrashThreadFrames names it (Linux: gettid; Windows: GetCurrentThreadId; else 0).
int CrashThisThread();

// Every thread's return addresses, one line a frame, for a program that stands still or has crashed. Linux only (false
// elsewhere: Windows writes a dump); needs InstallCrashHandler before. Callable from a thread that still runs and from
// the crash handler; it takes no memory from the heap and no lock of ours (an unwinder older than glibc 2.35 takes the
// loader's). `first` is the thread listed first (0: none). `line` must not wait for a lock that a thread standing still
// may hold: LogEmergency, not Logf. For a program that may recover, once and only when it surely stands still.
//   thread 1234 (moho64ui) frame 0 +0x1a2b3c          an offset in our program (core/backtrace.h)
//   thread 1234 (moho64ui) frame 3 libc.so.6+0x98d61   in another module: its own address, as addr2line takes it
//   thread 1240 (vk_worker) gave no answer in time; waits in futex_do_wait; system call 202 ...
// Each thread is asked by a signal, all at once, and answers itself; timeoutMs is the longest wait for all of them
// together. A thread that blocks signals (some drivers' do) never answers. false also while another call is at work.
bool CrashThreadFrames(void (*line)(const char* text, void* ctx), void* ctx, int first, int timeoutMs);

// The beat the crash line names (the running simulation's tick; the host sets it after each beat if it wants it
// named, else "tick ?").
extern volatile int64_t g_crashTick;

// Where the faulting thread was, for a crash's lines after its frames (each thread its own; the program writes it as
// it goes, only a crash reads it; nothing of the simulation reads it):
//   crash: stage entity pass C            the stage of the beat (trace::Lap's names; the entity pass's phases on
//                                         the workers), "none" between stages
//   crash: entity 0x100000ad (uel0401), callback OnStopBeingBuilt
//                                         the entity whose turn or script callback runs (Sim::CallMethod), 0 = none
//   crash: script /lua/sim/unit.lua:812   the Lua frames of the thread being resumed, then of the state's main
//   crash: script /units/.../x_script.lua:40   thread, innermost first (read with every pointer checked first)
struct CrashPlace {
  const char* stage = nullptr;      // a string that outlives the program's run (a literal)
  uint32_t entity = 0;
  const char* blueprint = nullptr;  // the entity's blueprint id (the blueprint store's string, alive all game)
  const char* callback = nullptr;   // the script method the engine called (a literal or the caller's string)
  void* lua = nullptr;              // lua_State* being resumed (script/threads.cpp), else null
  void* luaMain = nullptr;          // lua_State* the thread's beats run on (sim/sim.cpp), else null
};
// (constinit: every other file reads it without the wrapper call an extern thread_local otherwise costs)
extern constinit thread_local CrashPlace g_crashPlace;

// The entity and callback for the length of a scope (Sim::CallMethod, an entity's turn); the one before comes back.
class CrashEntityScope {
 public:
  // (the thread's place looked up once: a scope sits round every unit's turn of every stage, and each look-up of a
  // thread_local costs; batch 167's form took nine, and the original order ran 6 to 7% slower on one thread)
  CrashEntityScope(uint32_t entity, const char* blueprint, const char* callback)
      : place_(&g_crashPlace), prev_entity_(place_->entity), prev_bp_(place_->blueprint), prev_cb_(place_->callback) {
    place_->entity = entity;
    place_->blueprint = blueprint;
    place_->callback = callback;
  }
  ~CrashEntityScope() {
    place_->entity = prev_entity_;
    place_->blueprint = prev_bp_;
    place_->callback = prev_cb_;
  }
  CrashEntityScope(const CrashEntityScope&) = delete;
  CrashEntityScope& operator=(const CrashEntityScope&) = delete;

 private:
  CrashPlace* place_;
  uint32_t prev_entity_;
  const char* prev_bp_;
  const char* prev_cb_;
};

// The reader of a Lua state's frames (script/crash_lua.cpp, so that core needs nothing of Lua): calls `line` once
// a frame ("source:line"), innermost first, at most `max` frames; reads only memory CrashReadable passes.
using CrashLuaReader = void (*)(void* L, int max, void (*line)(const char* text));
void CrashSetLuaReader(CrashLuaReader reader);
// True when [p, p + n) can be read now (for the crash's readers: a crash may come from a broken object).
bool CrashReadable(const void* p, size_t n);

// A host's call at a crash (nullptr = none): once, after the crash's own lines are in the log and flushed, before
// the memory dump and the window. For what the host still holds and the log should have (moho64ui: the renderer's
// half-printed line, render::LogFlush). A fault or a wait inside it can cost the dump, never the crash's lines;
// its own lines are flushed after it.
void CrashSetBeforeReport(void (*fn)());

// For the crash tests only (moho64 --crash-test): the process's environment block (Windows' GetEnvironmentStringsW),
// to be held on the stack at the fault: the dump must not carry what it points to. nullptr elsewhere.
const void* CrashTestEnvironmentBlock();

}  // namespace moho
