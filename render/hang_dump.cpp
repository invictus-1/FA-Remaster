#include "hang_dump.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// (after windows.h)
#include <dbghelp.h>
#include <tlhelp32.h>
#endif
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

std::atomic<int64_t> gBeat{0};

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

#ifdef _WIN32
// dbghelp's functions, found when first wanted
using SymInitializeFn = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
using SymSetOptionsFn = DWORD(WINAPI*)(DWORD);
using StackWalk64Fn = BOOL(WINAPI*)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID, PREAD_PROCESS_MEMORY_ROUTINE64, PFUNCTION_TABLE_ACCESS_ROUTINE64,
                                     PGET_MODULE_BASE_ROUTINE64, PTRANSLATE_ADDRESS_ROUTINE64);
using SymFromAddrFn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
using SymGetLineFromAddr64Fn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD, PIMAGEHLP_LINE64);

// A thread's lines, gathered into a fixed room and printed in one piece ([stalldump] once every thread runs again: nothing
// that takes a lock, the heap's, dbghelp's or the log's, is done while one is held; Dump below).
char gHeld[40 * 1024];
size_t gHeldUsed = 0;
void Held(const char* format, ...) {
  if (gHeldUsed + 1 >= sizeof gHeld) return;
  va_list args;
  va_start(args, format);
  const int n = std::vsnprintf(gHeld + gHeldUsed, sizeof gHeld - gHeldUsed, format, args);
  va_end(args);
  if (n > 0) gHeldUsed = std::min(gHeldUsed + static_cast<size_t>(n), sizeof gHeld - 1);
}

// [stalldump] dbghelp's functions, loaded and its symbols readied once, on the watch's thread before any thread is held (the
// first lookup reads the whole .pdb: never while a thread that may hold the heap stands)
struct Help {
  bool ok = false;
  SymFromAddrFn name = nullptr;
  SymGetLineFromAddr64Fn line = nullptr;
  PGET_MODULE_BASE_ROUTINE64 base = nullptr;
  BOOL(WINAPI* refresh)(HANDLE) = nullptr;
};
Help& Symbols() {
  static Help h = [] {
    Help r;
    HMODULE help = LoadLibraryExA("dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);  // (System32 only: dbghelp is no KnownDLL, a copy beside the exe would load)
    if (!help) {
      fprintf(stderr, "render: hang dump: no dbghelp.dll\n");
      return r;
    }
    auto init = reinterpret_cast<SymInitializeFn>(GetProcAddress(help, "SymInitialize"));
    auto options = reinterpret_cast<SymSetOptionsFn>(GetProcAddress(help, "SymSetOptions"));
    r.name = reinterpret_cast<SymFromAddrFn>(GetProcAddress(help, "SymFromAddr"));
    r.line = reinterpret_cast<SymGetLineFromAddr64Fn>(GetProcAddress(help, "SymGetLineFromAddr64"));
    r.base = reinterpret_cast<PGET_MODULE_BASE_ROUTINE64>(GetProcAddress(help, "SymGetModuleBase64"));
    r.refresh = reinterpret_cast<BOOL(WINAPI*)(HANDLE)>(GetProcAddress(help, "SymRefreshModuleList"));
    if (!init || !options || !r.name || !r.line || !r.base) return r;
    options(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    // (the exe's own folder searched for its .pdb)
    char path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (char* cut = std::strrchr(path, '\\')) *cut = 0;
    r.ok = init(GetCurrentProcess(), path, TRUE) != 0;
    if (!r.ok) fprintf(stderr, "render: hang dump: dbghelp could not start (error %lu; Tracy's own?): frames by module and place only\n", GetLastError());
    return r;
  }();
  return h;
}

// [stalldump] A held thread's return addresses, and nothing else: while it is held only the unwinding (the image's own unwind
// tables: RtlLookupFunctionEntry, RtlVirtualUnwind) and stores into this fixed room; no heap, no dbghelp, no print, so that a
// thread held with the heap's or the loader's lock taken cannot make the dump wait for it. Named once all run again.
// [stalldump] The hold is bounded: unwinding may, rarely, wait on the loader's lock (a thread held while it loads a library
// holds it); a rescuer thread lets a thread held longer than kHoldMost go, so that a stall cannot turn into a hang. Whoever takes
// gHolding first resumes it; the dump waits for the rescuer's resume before it closes the handle.
// (Every atomic here keeps the default, sequentially consistent order: the handshake's proof rests on it; relaxing any of them,
// gRescuing's above all, lets the dump close a handle the rescuer is about to resume.)
std::atomic<HANDLE> gHolding{nullptr};
std::atomic<int64_t> gHeldSince{0};
std::atomic<bool> gRescuing{false};
std::atomic<int> gRescued{0};
constexpr int64_t kHoldMost = 500;
std::atomic<bool> gWatchOver{false};  // (the dumps all used: the rescuer ends too)
void Rescuer() {
  while (!gWatchOver.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // (gRescuing first, then the handle: a dump that has taken its handle back and then sees gRescuing unset knows this
    // look comes after, and finds no handle or the next thread's, whose own time gHeldSince, stored before it, says)
    gRescuing.store(true);
    HANDLE h = gHolding.load();
    if (h && Now() - gHeldSince.load() >= kHoldMost && gHolding.compare_exchange_strong(h, nullptr)) {
      ResumeThread(h);
      gRescued.fetch_add(1);
    }
    gRescuing.store(false);
  }
}

struct Taken {
  DWORD id = 0;
  int count = 0;
  bool rescued = false;  // (let go by the rescuer: its frames may be cut short)
  DWORD64 pc[40];
};
Taken gTaken[256];

// (`held`: the hold's handle; once the rescuer has let the thread go, gHolding is no longer it, and its stack, running again, is
// not read any further)
int Unwind(CONTEXT c, DWORD64* pcs, int most, HANDLE held) {
  int n = 0;
#if defined(_M_X64) || defined(__x86_64__)
  while (n < most && c.Rip && gHolding.load() == held) {
    pcs[n++] = c.Rip;
    DWORD64 image = 0;
    PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
    if (!f) {
      if (n > 1) break;  // (only the innermost may be a leaf without unwind data: its return address on the stack's top)
      c.Rip = *reinterpret_cast<const DWORD64*>(c.Rsp);
      c.Rsp += 8;
      continue;
    }
    PVOID handler = nullptr;
    DWORD64 frame = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, f, &c, &handler, &frame, nullptr);
  }
#else
  (void)c, (void)pcs, (void)most, (void)held;
#endif
  return n;
}

void Dump() {
  Help& h = Symbols();  // (without dbghelp: the frames by module and place alone, for symbolize_hang.py)
  HANDLE process = GetCurrentProcess();
  const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
  int threads = 0;
  {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te{};
    te.dwSize = sizeof te;
    int left = 0;
    for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te)) {
      if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
      if (threads >= 256) {
        ++left;
        continue;
      }
      HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
      if (!t) continue;
      if (SuspendThread(t) != static_cast<DWORD>(-1)) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        Taken& k = gTaken[threads];
        k.id = te.th32ThreadID;
        gHeldSince.store(Now());
        gHolding.store(t);
        k.count = GetThreadContext(t, &c) ? Unwind(c, k.pc, 40, t) : 0;
        HANDLE mine = t;
        k.rescued = !gHolding.compare_exchange_strong(mine, nullptr);
        if (!k.rescued) ResumeThread(t);
        while (gRescuing.load()) std::this_thread::yield();  // (the rescuer done with the handle)
        ++threads;
      }
      CloseHandle(t);
    }
    CloseHandle(snap);
    if (left) fprintf(stderr, "render: hang dump: %d threads more, not shown\n", left);
  }
  // (all run again: now the names, and the print)
  if (h.ok && h.refresh) h.refresh(process);  // (modules loaded since the last dump)
  for (int i = 0; i < threads; ++i) {
    const Taken& k = gTaken[i];
    gHeldUsed = 0;
    gHeld[0] = 0;
    Held("render: hang dump: thread %lu%s\n", k.id, k.rescued ? " (held too long, let go: frames may be cut short)" : "");
    for (int j = 0; j < k.count; ++j) {
      // (a return address points past its call: looked up one byte back, so that the line is the call's)
      const DWORD64 at = j > 0 ? k.pc[j] - 1 : k.pc[j];
      char buffer[sizeof(SYMBOL_INFO) + 256] = {};
      auto* s = reinterpret_cast<SYMBOL_INFO*>(buffer);
      s->SizeOfStruct = sizeof(SYMBOL_INFO);
      s->MaxNameLen = 255;
      DWORD64 off = 0;
      IMAGEHLP_LINE64 l{};
      l.SizeOfStruct = sizeof l;
      DWORD loff = 0;
      const bool named = h.ok && h.name(process, at, &off, s) != 0;
      const bool lined = h.ok && h.line(process, at, &loff, &l) != 0;
      // (unnamed: its module and its place in it, for a symbolizer afterwards)
      char module[MAX_PATH] = "?";
      HMODULE found = nullptr;
      DWORD64 mod = h.ok ? h.base(process, k.pc[j]) : 0;
      if (!mod && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCSTR>(k.pc[j]), &found))
        mod = reinterpret_cast<DWORD64>(found);
      if (mod) GetModuleFileNameA(reinterpret_cast<HMODULE>(mod), module, MAX_PATH);
      Held("    %s%s%s:%lu  [%s+0x%llx]\n", named ? s->Name : "?", lined ? " " : "", lined ? l.FileName : "", lined ? l.LineNumber : 0ul,
           std::strrchr(module, '\\') ? std::strrchr(module, '\\') + 1 : module, static_cast<unsigned long long>(k.pc[j] - mod));
    }
    if (gHeldUsed) fprintf(stderr, "%s%s", gHeld, gHeld[gHeldUsed - 1] == '\n' ? "" : "\n");
  }
  std::fflush(stderr);
}
#else
void Dump() {}
#endif

}  // namespace

void HangDumpBeat() { gBeat.store(Now(), std::memory_order_relaxed); }

void HangDumpStart() {
  // ([stalldump] once, whichever thread calls first: the viewer's main, or a game's first frame drawn; the variable read once)
  static const bool once = [] {
    const char* v = std::getenv("MOHO64_HANG_DUMP");
    if (!v) return true;
    // (down to a twentieth of a second, for the frames that stall a moment rather than stop; what cannot be read, 1 s)
    char* end = nullptr;
    double seconds = std::strtod(v, &end);
    if (end == v || !(seconds > 0) || !std::isfinite(seconds)) seconds = 1.0;
    seconds = std::clamp(seconds, 0.05, 3600.0);
    const int64_t wait = static_cast<int64_t>(seconds * 1000);
    // (looked at four times as often as the wait, at most every quarter second; at most kMostDumps dumps a run, so that a game
    // full of slow frames does not fill its log; the time a dump takes is not counted against the next frame: a dump holds
    // every thread in turn, and the frame it delays would otherwise be dumped in its turn)
    const int64_t look = std::clamp<int64_t>(wait / 4, 10, 250);
    constexpr int kMostDumps = 30;
    gBeat.store(Now());
    std::thread([wait, look, seconds]() {
#ifdef _WIN32
      Symbols();  // (readied before any thread is held)
      std::thread(Rescuer).detach();
#endif
      fprintf(stderr, "render: hang dump: on, after %.2f s without a frame, at most %d times\n", seconds, kMostDumps);
      int64_t dumped = -1;  // (the beat the last dump was for: once a stop)
      int64_t dumpEnd = 0;
      int dumps = 0;
      while (dumps < kMostDumps) {
        std::this_thread::sleep_for(std::chrono::milliseconds(look));
        const int64_t beat = gBeat.load(std::memory_order_relaxed);
        if (beat != dumped && Now() - std::max(beat, dumpEnd) > wait) {
          const int64_t begun = Now();
          fprintf(stderr, "render: hang dump: no frame for %.2f s (dump %d of at most %d)\n", static_cast<double>(begun - beat) / 1000, dumps + 1,
                  kMostDumps);
          Dump();
          dumpEnd = Now();
          fprintf(stderr, "render: hang dump: dump %d took %lld ms\n", dumps + 1, static_cast<long long>(dumpEnd - begun));
          dumped = beat;
          ++dumps;
        }
      }
#ifdef _WIN32
      gWatchOver.store(true);
#endif
      fprintf(stderr, "render: hang dump: %d dumps made, the watch ends\n", dumps);
    }).detach();
    return true;
  }();
  (void)once;
}

}  // namespace render
