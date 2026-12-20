#include "core/crash.h"

#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "core/backtrace.h"
#include "core/build_stamp.h"
#include "core/log.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#endif

namespace moho {

volatile int64_t g_crashTick = -1;
constinit thread_local CrashPlace g_crashPlace;

namespace {

CrashLuaReader g_luaReader = nullptr;
void (*g_beforeReport)() = nullptr;

[[maybe_unused]] volatile long g_inCrash = 0;  // a fault inside the handler: the process just ends

void Line(const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
void Line(const char* fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  LogEmergency(buf);
}

void TickText(char* out, size_t n) {
  if (g_crashTick >= 0) std::snprintf(out, n, "tick %lld", static_cast<long long>(g_crashTick));
  else std::snprintf(out, n, "tick ?");
}

// A string of the place, copied with each page checked first ("?" when it cannot be read).
const char* SafeText(const char* s, char* out, size_t n) {
  size_t i = 0;
  for (; s && i + 1 < n; ++i) {
    if ((i == 0 || (reinterpret_cast<uintptr_t>(s + i) & 4095) == 0) && !CrashReadable(s + i, 1)) break;
    if (!s[i]) break;
    out[i] = s[i];
  }
  out[i] = 0;
  return i ? out : "?";
}

void ScriptLine(const char* text) { Line("crash: script %s", text); }

// The faulting thread's place (CrashPlace), after the frames and the build: what it reads is checked first, and a
// fault in here ends the process with the lines above already in the log.
void PlaceLines() {
  const CrashPlace& p = g_crashPlace;
  char a[128], b[128], c[128];
  Line("crash: stage %s", p.stage ? SafeText(p.stage, a, sizeof a) : "none");
  if (p.entity)
    Line("crash: entity 0x%08x (%s)%s%s", p.entity, p.blueprint ? SafeText(p.blueprint, b, sizeof b) : "no blueprint",
         p.callback ? ", callback " : "", p.callback ? SafeText(p.callback, c, sizeof c) : "");
  else if (p.callback)
    Line("crash: callback %s", SafeText(p.callback, c, sizeof c));
  LogFlush();
  if (g_luaReader) {
    if (p.lua) {
      Line("crash: script frames of the Lua thread being resumed (%p):", p.lua);
      g_luaReader(p.lua, 12, ScriptLine);
    }
    if (p.luaMain && p.luaMain != p.lua) {
      Line("crash: script frames of the beat's Lua state (%p):", p.luaMain);
      g_luaReader(p.luaMain, 12, ScriptLine);
    }
    LogFlush();
  }
}

// The host's call (CrashSetBeforeReport), after every line above is flushed.
void BeforeReport() {
  if (!g_beforeReport) return;
  g_beforeReport();
  LogFlush();
}

#if defined(_WIN32)

// The crash report's parts (CrashSetReport), all made ready before any crash: the handler allocates nothing.
wchar_t g_dumpFileW[1024] = L"";
char g_dumpFile[1024] = "";
wchar_t g_logFileW[1024] = L"";
bool g_messageBox = false;
// dbghelp's MiniDumpWriteDump and user32's MessageBoxW, found at CrashSetReport (no link dependency on either)
using DumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
using BoxFn = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
DumpFn g_writeDump = nullptr;
BoxFn g_box = nullptr;

#pragma pack(push, 4)
struct DumpExceptionInfo {  // dbghelp.h's MINIDUMP_EXCEPTION_INFORMATION (packed to 4 there)
  DWORD threadId;
  EXCEPTION_POINTERS* pointers;
  BOOL clientPointers;
};
#pragma pack(pop)

// The dump and the window, after the crash's lines are in the log. `ep` is null for an abort.
void Report(EXCEPTION_POINTERS* ep) {
  bool dumped = false;
  if (g_writeDump && g_dumpFileW[0]) {
    HANDLE f = CreateFileW(g_dumpFileW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      DumpExceptionInfo info{GetCurrentThreadId(), ep, FALSE};
      // 0x1000 MiniDumpWithThreadInfo. What it holds (read from two dumps with a parser, 2026-11-17): every thread's
      // registers and its WHOLE stack (its memory list is the stacks: 178 KB in a running game), 256 bytes of code
      // around each instruction pointer, 4 bytes of each module's header, Windows' shared system page (0x7ffe0000),
      // the module list and system information. No heap. Not 0x40 MiniDumpWithIndirectlyReferencedMemory (until
      // 2026-11-15): the memory the stacks point at held the process's environment block whenever a stack pointed
      // into it, so the player's environment values (passwords, keys) went into the file (found by the ui's report
      // test; Chris: the smaller dump). What can still be private: text a function keeps in a local buffer on a stack
      // (a path, a log line) and the install's folder in the module list: remaster_report (ui/user/report.cpp) masks
      // the user's and the PC's names and environment entries before it zips a dump; the window sends players there.
      dumped = g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), f, 0x1000, ep ? &info : nullptr, nullptr, nullptr) != 0;
      CloseHandle(f);
    }
    if (dumped) Line("crash: dump written to %s", g_dumpFile);
    else Line("crash: the dump %s could not be written", g_dumpFile);
    LogFlush();
  }
  if (g_messageBox && g_box) {
    wchar_t text[2600];
    // (2026-11-15, Chris: the window points to the report zip, which holds this log and this dump with the player's
    // names and environment masked, not to the raw files. 2026-11-18: the interface writes that zip by itself at the
    // next start, onto the Desktop, once per crash (ui faf6a772, the option Crash Reports); typing remaster_report
    // still makes one.)
    _snwprintf(text, 2600,
               L"The game has stopped because of a fault in the program.\n\nTo report it: start the game again. It then "
               L"writes one zip with this crash's log%ls, your names hidden, onto your Desktop by itself, and the main "
               L"menu's top-left line names it. Send that zip.\n\n(Options > Interface > Crash Reports turns this off; "
               L"typing  remaster_report <what you were doing>  in the console makes the zip too.)",
               dumped ? L" and memory dump" : L"");
    text[2599] = 0;
    g_box(nullptr, text, L"FA Remastered", 0x10 | 0x10000 | 0x40000);  // MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST
  }
}

const char* ExceptionName(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_INT_OVERFLOW: return "EXCEPTION_INT_OVERFLOW";
    case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_BREAKPOINT: return "EXCEPTION_BREAKPOINT";
    case 0xc0000409: return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xc0000374: return "STATUS_HEAP_CORRUPTION";
    default: return "exception";
  }
}

// An address as "+0x<offset>" in our image, "<module>+0x<offset>" in another, or the bare address.
void Where(DWORD64 pc, char* out, size_t n) {
  HMODULE mod = nullptr;
  if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCSTR>(pc), &mod) || !mod) {
    std::snprintf(out, n, "0x%016llx", static_cast<unsigned long long>(pc));
    return;
  }
  const unsigned long long off = static_cast<unsigned long long>(pc - reinterpret_cast<DWORD64>(mod));
  if (mod == reinterpret_cast<HMODULE>(&__ImageBase)) {
    std::snprintf(out, n, "+0x%llx", off);
    return;
  }
  char path[MAX_PATH] = "";
  GetModuleFileNameA(mod, path, sizeof path);
  const char* base = path;
  for (const char* p = path; *p; ++p)
    if (*p == '\\' || *p == '/') base = p + 1;
  std::snprintf(out, n, "%s+0x%llx", *base ? base : "?", off);
}

LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;

LONG WINAPI OnException(EXCEPTION_POINTERS* ep) {
  if (InterlockedExchange(&g_inCrash, 1) != 0) return EXCEPTION_CONTINUE_SEARCH;
  LogCrashing();  // (this thread's log writes no longer wait for the log's lock: core/log.h)
  const EXCEPTION_RECORD* er = ep->ExceptionRecord;
  char where[300], tick[40];
  Where(reinterpret_cast<DWORD64>(er->ExceptionAddress), where, sizeof where);
  TickText(tick, sizeof tick);
  if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
    const ULONG_PTR op = er->ExceptionInformation[0];
    Line("crash: %s (0x%08lx) at %s (%s 0x%016llx), %s", ExceptionName(er->ExceptionCode),
         static_cast<unsigned long>(er->ExceptionCode), where, op == 0 ? "reading" : op == 1 ? "writing" : "executing",
         static_cast<unsigned long long>(er->ExceptionInformation[1]), tick);
  } else {
    Line("crash: %s (0x%08lx) at %s, %s", ExceptionName(er->ExceptionCode), static_cast<unsigned long>(er->ExceptionCode),
         where, tick);
  }
#if defined(_M_X64) || defined(__x86_64__)
  // The faulting thread's own frames, unwound from the exception's context with the image's unwind tables (.pdata):
  // frame 0 is the faulting instruction, the others return addresses.
  CONTEXT ctx = *ep->ContextRecord;
  for (int i = 0; i < 64 && ctx.Rip; ++i) {
    Where(ctx.Rip, where, sizeof where);
    Line("crash: frame %d %s", i, where);
    DWORD64 imageBase = 0;
    PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
    if (fn) {
      void* handlerData = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
    } else {  // a leaf function, or a jump to a bad address: the return address is at the stack's top
      if (IsBadReadPtr(reinterpret_cast<const void*>(ctx.Rsp), sizeof(DWORD64))) break;
      ctx.Rip = *reinterpret_cast<const DWORD64*>(ctx.Rsp);
      ctx.Rsp += sizeof(DWORD64);
    }
  }
#else
  void* fr[48];
  const int n = CaptureFrames(fr, 48);
  for (int i = 0; i < n; ++i) Line("crash: frame %d +0x%llx", i, static_cast<unsigned long long>(ImageOffset(fr[i])));
#endif
  Line("crash: build %s", BuildStamp());
  LogFlush();
  PlaceLines();
  BeforeReport();
  Report(ep);
  InterlockedExchange(&g_inCrash, 0);
  return g_previous ? g_previous(ep) : EXCEPTION_CONTINUE_SEARCH;
}

void OnAbort(int) {
  if (InterlockedExchange(&g_inCrash, 1) != 0) return;
  LogCrashing();  // (this thread's log writes no longer wait for the log's lock: core/log.h)
  char tick[40];
  TickText(tick, sizeof tick);
  Line("crash: abort, %s", tick);
  void* fr[48];
  const int n = CaptureFrames(fr, 48);
  for (int i = 0; i < n; ++i) Line("crash: frame %d +0x%llx", i, static_cast<unsigned long long>(ImageOffset(fr[i])));
  Line("crash: build %s", BuildStamp());
  LogFlush();
  PlaceLines();
  BeforeReport();
  Report(nullptr);
}

#elif defined(__linux__)

alignas(16) char g_altStack[64 * 1024];
int g_probe[2] = {-1, -1};  // CrashReadable's pipe: a write from memory that cannot be read fails with EFAULT

// ---- every thread's frames (CrashThreadFrames)

constexpr int kAskSlots = 256, kAskFrames = 64;
enum : uint32_t { kAsked = 1, kWriting = 2, kAnswered = 3 };  // a slot's state: the call's number * 4 + one of these
struct AskSlot {
  std::atomic<uint32_t> state{0};
  int tid = 0, n = 0;
  void* pc = nullptr;
  void* fr[kAskFrames];
};
AskSlot g_ask[kAskSlots];
std::atomic<uint32_t> g_askCall{0};
std::atomic<bool> g_askBusy{false};
int AskSignal() { return SIGRTMIN + 9; }

// In each asked thread. An answer that comes after its call gave up finds another state and writes nothing.
void OnAsk(int, siginfo_t* si, void* uc) {
  if (si->si_code != SI_QUEUE || si->si_pid != getpid()) return;
  const int keep = errno;
  const uintptr_t v = reinterpret_cast<uintptr_t>(si->si_value.sival_ptr);
  AskSlot& s = g_ask[v % kAskSlots];
  uint32_t want = static_cast<uint32_t>(v / kAskSlots) * 4 + kAsked;
  if (s.state.compare_exchange_strong(want, want - kAsked + kWriting)) {
    s.pc = nullptr;
#if defined(__x86_64__)
    if (uc) s.pc = reinterpret_cast<void*>(static_cast<ucontext_t*>(uc)->uc_mcontext.gregs[REG_RIP]);
#endif
    s.n = CaptureFrames(s.fr, kAskFrames);
    s.state.store(want - kAsked + kAnswered);
  }
  errno = keep;
}

// The first line of a /proc file, its end cut; "" when it cannot be read. (Plain system calls: no lock, no heap.)
void ProcLine(const char* path, char* out, size_t n) {
  out[0] = 0;
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  const ssize_t k = read(fd, out, n - 1);
  close(fd);
  out[k > 0 ? k : 0] = 0;
  out[std::strcspn(out, "\n")] = 0;
}

struct Module {
  uintptr_t from, to, base;
  char name[56];
};
Module g_modules[512];
int g_moduleCount = 0;

// The executable ranges of /proc/self/maps, each with its file's name and the address its library is loaded at: where the
// file's first byte stands (a code range's own offset is no help with every linker: the address may run ahead of it).
void ReadModules() {
  g_moduleCount = 0;
  const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  static char buf[4096], text[1024];
  static char firstPath[1024];
  uintptr_t firstAt = 0;
  firstPath[0] = 0;
  size_t len = 0;
  for (ssize_t k; (k = read(fd, buf, sizeof buf)) > 0;)
    for (ssize_t i = 0; i < k; ++i) {
      if (buf[i] != '\n') {
        if (len < sizeof text - 1) text[len++] = buf[i];
        continue;
      }
      text[len] = 0;
      len = 0;
      unsigned long from, to, off;
      char perm[8];
      int at = 0;
      if (std::sscanf(text, "%lx-%lx %7s %lx %*s %*s %n", &from, &to, perm, &off, &at) < 4) continue;
      const char* path = at ? text + at : "";
      if (off == 0 && *path && std::strcmp(path, firstPath) != 0) firstAt = from, std::snprintf(firstPath, sizeof firstPath, "%s", path);
      if (perm[2] != 'x' || g_moduleCount == 512) continue;
      Module& m = g_modules[g_moduleCount++];
      const char* slash = std::strrchr(path, '/');
      m.from = from, m.to = to, m.base = *path && std::strcmp(path, firstPath) == 0 ? firstAt : from - off;
      std::snprintf(m.name, sizeof m.name, "%s", *path ? (slash ? slash + 1 : path) : "no file");
    }
  close(fd);
}

extern "C" char etext;  // (the linker's: the end of our program's code)
void Where(const void* p, char* out, size_t n) {
  const uintptr_t a = reinterpret_cast<uintptr_t>(p);
  if (p >= &__executable_start && p < &etext) {
    std::snprintf(out, n, "+0x%llx", static_cast<unsigned long long>(ImageOffset(p)));
    return;
  }
  for (int i = 0; i < g_moduleCount; ++i)
    if (a >= g_modules[i].from && a < g_modules[i].to) {
      std::snprintf(out, n, "%s+0x%llx", g_modules[i].name, static_cast<unsigned long long>(a - g_modules[i].base));
      return;
    }
  std::snprintf(out, n, "0x%llx (no module)", static_cast<unsigned long long>(a));
}

long long NowMs() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000ll + t.tv_nsec / 1000000;
}

void OnSignal(int sig, siginfo_t* si, void* uc) {
  static std::atomic<int> crashed{0};
  const int me = CrashThisThread();
  int none = 0;
  if (!crashed.compare_exchange_strong(none, me)) {
    // Another thread faulted while the first writes its report: it waits here, so that the report and the host's last
    // writes are finished (the process then ends under it), 10 s at most. The first thread's own second fault ends it now.
    if (none != me)
      for (const long long until = NowMs() + 10000; NowMs() < until;) {
        const timespec ms{0, 20000000};
        nanosleep(&ms, nullptr);
      }
    std::signal(sig, SIG_DFL);
    return;
  }
  LogCrashing();  // (this thread's log writes no longer wait for the log's lock: core/log.h)
  char tick[40];
  TickText(tick, sizeof tick);
  unsigned long long pc = 0;
#if defined(__x86_64__)
  if (uc) pc = static_cast<unsigned long long>(static_cast<ucontext_t*>(uc)->uc_mcontext.gregs[REG_RIP]);
#endif
  Line("crash: signal %d (%s) at +0x%llx (address %p), %s", sig, strsignal(sig),
       pc ? static_cast<unsigned long long>(ImageOffset(reinterpret_cast<const void*>(pc))) : 0ull,
       si ? si->si_addr : nullptr, tick);
  // (from the handler: the first frames are the handler's and the signal trampoline's, then the faulting ones)
  void* fr[64];
  const int n = CaptureFrames(fr, 64);
  for (int i = 0; i < n; ++i) Line("crash: frame %d +0x%llx", i, static_cast<unsigned long long>(ImageOffset(fr[i])));
  Line("crash: build %s", BuildStamp());
  LogFlush();
  PlaceLines();
  BeforeReport();
  // (after the host's last writes, which matter more)
  if (!CrashThreadFrames([](const char* text, void*) { Line("crash: %s", text); }, nullptr, CrashThisThread(), 1000))
    Line("crash: the threads are not listed (a listing was at work already, or another library took its signal)");
  LogFlush();
  // returning re-runs the fault (or abort re-raises), now with the default action
  std::signal(sig, SIG_DFL);
}

#endif

}  // namespace

void CrashSetReport(const char* logFile, const char* dumpFile, bool messageBox) {
#if defined(_WIN32)
  g_logFileW[0] = 0;
  if (logFile && logFile[0]) MultiByteToWideChar(CP_UTF8, 0, logFile, -1, g_logFileW, 1024);
  g_logFileW[1023] = 0;
  std::snprintf(g_dumpFile, sizeof g_dumpFile, "%s", dumpFile ? dumpFile : "");
  g_dumpFileW[0] = 0;
  if (g_dumpFile[0]) MultiByteToWideChar(CP_UTF8, 0, g_dumpFile, -1, g_dumpFileW, 1024);
  g_dumpFileW[1023] = 0;
  if (g_dumpFileW[0] && !g_writeDump)
    if (HMODULE m = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))  // (System32 only: no planted copy)
      g_writeDump = reinterpret_cast<DumpFn>(reinterpret_cast<void*>(GetProcAddress(m, "MiniDumpWriteDump")));
  g_messageBox = messageBox;
  if (messageBox && !g_box)
    if (HMODULE m = LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
      g_box = reinterpret_cast<BoxFn>(reinterpret_cast<void*>(GetProcAddress(m, "MessageBoxW")));
#else
  (void)logFile;
  (void)dumpFile;
  (void)messageBox;
#endif
}

#if defined(__linux__)
namespace {
// A thread's own alternate stack, given back when the thread ends.
struct ThreadStack {
  void* at = nullptr;
  static constexpr size_t kSize = 64 * 1024;
  ~ThreadStack() {
    if (!at) return;
    stack_t off{};
    off.ss_flags = SS_DISABLE;
    sigaltstack(&off, nullptr);
    munmap(at, kSize);
  }
};
}  // namespace
#endif

void CrashGuardThread() {
#if defined(__linux__)
  thread_local ThreadStack mine;
  stack_t now{};
  if (mine.at || sigaltstack(nullptr, &now) != 0 || !(now.ss_flags & SS_DISABLE)) return;  // (it has one)
  void* p = mmap(nullptr, ThreadStack::kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED) return;
  stack_t ss{};
  ss.ss_sp = p;
  ss.ss_size = ThreadStack::kSize;
  if (sigaltstack(&ss, nullptr) == 0) mine.at = p;
  else munmap(p, ThreadStack::kSize);
#endif
}

int CrashThisThread() {
#if defined(_WIN32)
  return static_cast<int>(GetCurrentThreadId());
#elif defined(__linux__)
  return static_cast<int>(syscall(SYS_gettid));
#else
  return 0;
#endif
}

bool CrashThreadFrames(void (*line)(const char* text, void* ctx), void* ctx, int first, int timeoutMs) {
#if defined(__linux__)
  struct sigaction now{};
  if (sigaction(AskSignal(), nullptr, &now) != 0 || now.sa_sigaction != OnAsk) return false;  // (never installed, or taken over)
  if (g_askBusy.exchange(true)) return false;
  const uint32_t call = (g_askCall.fetch_add(1) + 1) & 0xffffff;
  const int pid = getpid();
  // the threads, `first` at the front
  static int tids[1024];
  int threads = 0, past = 0;
  if (first > 0) tids[threads++] = first;
  const int dir = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dir >= 0) {
    alignas(8) static char ents[4096];
    for (long k; (k = syscall(SYS_getdents64, dir, ents, sizeof ents)) > 0;)
      for (long at = 0; at < k;) {
        const char* e = ents + at;  // linux_dirent64: inode 8, offset 8, length 2, type 1, name
        unsigned short len;
        std::memcpy(&len, e + 16, sizeof len);
        const int tid = std::atoi(e + 19);
        if (tid > 0 && tid != first) threads < 1024 ? static_cast<void>(tids[threads++] = tid) : static_cast<void>(++past);
        at += len;
      }
    close(dir);
  } else {
    line("the list of the threads cannot be read: only the first one follows", ctx);
  }
  // all asked at once, each with a slot of its own (one that a late answer of an earlier call still writes is passed over)
  static short slotOf[1024];
  int slot = 0;
  for (int i = 0; i < threads; ++i) {
    slotOf[i] = -1;
    while (slot < kAskSlots && g_ask[slot].state.load() % 4 == kWriting) ++slot;
    if (slot == kAskSlots) continue;
    AskSlot& s = g_ask[slot];
    s.tid = tids[i];
    s.state.store(call * 4 + kAsked);
    siginfo_t si{};
    si.si_signo = AskSignal();
    si.si_code = SI_QUEUE;
    si.si_pid = pid;
    si.si_uid = getuid();
    si.si_value.sival_ptr = reinterpret_cast<void*>(static_cast<uintptr_t>(call) * kAskSlots + slot);
    if (syscall(SYS_rt_tgsigqueueinfo, pid, tids[i], AskSignal(), &si) == 0) slotOf[i] = static_cast<short>(slot++);
    else if (errno == ESRCH) tids[i] = 0;  // (it ended meanwhile)
  }
  for (const long long until = NowMs() + timeoutMs; NowMs() < until;) {
    bool all = true;
    for (int i = 0; i < threads && all; ++i) all = slotOf[i] < 0 || g_ask[slotOf[i]].state.load() == call * 4 + kAnswered;
    if (all) break;
    const timespec ms{0, 1000000};
    nanosleep(&ms, nullptr);
  }
  ReadModules();
  char path[64], name[32], where[96], text[256];
  for (int i = 0; i < threads; ++i) {
    const int tid = tids[i];
    if (!tid) continue;
    std::snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    ProcLine(path, name, sizeof name);
    AskSlot* s = slotOf[i] < 0 ? nullptr : &g_ask[slotOf[i]];
    uint32_t asked = call * 4 + kAsked;
    if (!s || s->state.load() != call * 4 + kAnswered) {
      if (s) s->state.compare_exchange_strong(asked, 0);  // (an answer from now on writes nothing)
      char wchan[64], sys[128];
      std::snprintf(path, sizeof path, "/proc/self/task/%d/wchan", tid);
      ProcLine(path, wchan, sizeof wchan);
      std::snprintf(path, sizeof path, "/proc/self/task/%d/syscall", tid);
      ProcLine(path, sys, sizeof sys);
      std::snprintf(text, sizeof text, "thread %d (%s) %s; waits in %s; system call %.60s", tid, name,
                    s ? "gave no answer in time" : "was not asked", wchan[0] && wchan[0] != '0' ? wchan : "?", sys[0] ? sys : "?");
      line(text, ctx);
      continue;
    }
    int from = 0;  // past the handler's own frames: from where the thread was
    for (int k = 0; k < s->n; ++k)
      if (s->fr[k] == s->pc) {
        from = k;
        break;
      }
    int shown = 0;
    if (s->pc && (s->n == 0 || s->fr[from] != s->pc)) {
      Where(s->pc, where, sizeof where);
      std::snprintf(text, sizeof text, "thread %d (%s) frame %d %s", tid, name, shown++, where);
      line(text, ctx);
    }
    for (int k = from; k < s->n; ++k) {
      Where(s->fr[k], where, sizeof where);
      std::snprintf(text, sizeof text, "thread %d (%s) frame %d %s", tid, name, shown++, where);
      line(text, ctx);
    }
  }
  if (past) {
    std::snprintf(text, sizeof text, "%d more threads are not listed", past);
    line(text, ctx);
  }
  g_askBusy.store(false);
  return true;
#else
  (void)line, (void)ctx, (void)first, (void)timeoutMs;
  return false;
#endif
}

void CrashSetLuaReader(CrashLuaReader reader) { g_luaReader = reader; }

void CrashSetBeforeReport(void (*fn)()) { g_beforeReport = fn; }

const void* CrashTestEnvironmentBlock() {
#if defined(_WIN32)
  return GetEnvironmentStringsW();
#else
  return nullptr;
#endif
}

bool CrashReadable(const void* p, size_t n) {
  if (!p) return false;
#if defined(_WIN32)
  return !IsBadReadPtr(p, n);
#elif defined(__linux__)
  if (g_probe[1] < 0) return false;
  const char* s = static_cast<const char*>(p);
  char sink[512];
  while (n) {
    const size_t k = n < sizeof sink ? n : sizeof sink;
    const ssize_t w = write(g_probe[1], s, k);
    if (w > 0) (void)!read(g_probe[0], sink, static_cast<size_t>(w));
    if (w != static_cast<ssize_t>(k)) return false;
    s += k;
    n -= k;
  }
  return true;
#else
  (void)n;
  return false;
#endif
}

void InstallCrashHandler() {
#if defined(_WIN32)
  // room on the stack for the handler after a stack overflow (this thread's; the simulation runs on it)
  ULONG guarantee = 64 * 1024;
  SetThreadStackGuarantee(&guarantee);
  g_previous = SetUnhandledExceptionFilter(OnException);
  std::signal(SIGABRT, OnAbort);
#elif defined(__linux__)
  if (g_probe[0] < 0 && pipe(g_probe) == 0)
    for (int fd : g_probe) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  stack_t ss{};
  ss.ss_sp = g_altStack;
  ss.ss_size = sizeof g_altStack;
  sigaltstack(&ss, nullptr);
  struct sigaction sa{};
  sa.sa_sigaction = OnSignal;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, nullptr);
  void* warm[4];
  CaptureFrames(warm, 4);  // (its first call loads the unwinder's library: not in a handler)
  struct sigaction ask{};
  ask.sa_sigaction = OnAsk;
  ask.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
  sigfillset(&ask.sa_mask);
  for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigdelset(&ask.sa_mask, sig);
  sigaction(AskSignal(), &ask, nullptr);
#endif
}

}  // namespace moho
