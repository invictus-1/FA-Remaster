// The interface's last events: see events.h.
#include "user/events.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "core/crash.h"
#include "core/log.h"
#include "core/trace.h"
#include "script/script_state.h"
#include "user/bindings.h"
#include "user/freeze_dump.h"

namespace moho::ui {
namespace {

constexpr size_t kRingSize = 400;  // (ours: about the last few minutes of a busy player's clicks and keys)
constexpr size_t kTextLimit = 200;

std::mutex g_lock;
std::deque<InterfaceEvent> g_ring;
const auto g_start = std::chrono::steady_clock::now();

int l_Events(lua_State* L) {
  const size_t count = lua_isnumber(L, 1) ? static_cast<size_t>(lua_tonumber(L, 1)) : kRingSize;
  const std::vector<InterfaceEvent> list = LastEvents(count);
  lua_newtable(L);
  for (size_t i = 0; i < list.size(); ++i) {
    lua_newtable(L);
    lua_pushstring(L, "seconds");
    lua_pushnumber(L, list[i].seconds);
    lua_rawset(L, -3);
    lua_pushstring(L, "kind");
    lua_pushstring(L, list[i].kind.c_str());
    lua_rawset(L, -3);
    lua_pushstring(L, "text");
    lua_pushstring(L, list[i].text.c_str());
    lua_rawset(L, -3);
    lua_pushstring(L, "times");
    lua_pushnumber(L, list[i].times);
    lua_rawset(L, -3);
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  return 1;
}

}  // namespace

void NoteEvent(const char* kind, const std::string& text) {
  InterfaceEvent e;
  e.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
  e.kind = kind ? kind : "?";
  e.text = text.size() > kTextLimit ? text.substr(0, kTextLimit) + "..." : text;
  for (char& c : e.text)
    if (c == '\n' || c == '\r') c = ' ';  // (one line each in the log)
  // Each event also goes into the log as it happens (the Fable lead's check, 2026-11-17: the ring alone was written
  // only on demand and at an orderly end, so the log of a run that CRASHED, the one a report is made for, held none
  // of what the player did before the fault; a crash handler that walks the ring could fault a second time, a line
  // already in the log cannot). A repeat is counted on its entry and written again only at 2, 4, 8, ... times, so a
  // script that runs one command every frame costs a handful of lines. The line is written after the ring's lock is
  // let go (the log has its own).
  int times = 1;
  {
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_ring.empty() && g_ring.back().kind == e.kind && g_ring.back().text == e.text) {
      times = ++g_ring.back().times;
    } else {
      g_ring.push_back(e);
      while (g_ring.size() > kRingSize) g_ring.pop_front();
    }
  }
  if (times == 1) Logf(LogLevel::Info, "moho64ui: event %9.3f %-7s %s", e.seconds, e.kind.c_str(), e.text.c_str());
  else if ((times & (times - 1)) == 0) Logf(LogLevel::Info, "moho64ui: event %9.3f %-7s %s (%d times so far)", e.seconds, e.kind.c_str(), e.text.c_str(), times);
  else return;
  LogFlush();  // (to its disk at once: what the player did last is what a frozen or killed run's log is read for)
}

// The log written out to its disk once a second (the engine's log keeps its lines in the C library's buffer until
// that is full or a crash flushes it: a run that froze and was ended by the player, or lost its power, left a log
// that stopped up to a buffer short of the end). A thread of its own, from the log's opening to the program's orderly
// end; LogFlush takes no lock it waits for.
namespace {
std::atomic<bool> g_keeping{false};
std::thread g_keeper;
// (the freeze watch, events.h) the last frame's beginning in nanoseconds since g_start, 0 while no main loop runs
std::atomic<long long> g_frameAt{0};
std::atomic<const char*> g_framePart{"?"};
std::atomic<unsigned long> g_frameThread{0};  // (the main loop's thread, for the freeze's dump: user/freeze_dump.h)
// (the beats' part: the running beat's beginning in nanoseconds since g_start, 0 while none runs; its number; its thread)
std::atomic<long long> g_beatAt{0};
std::atomic<long long> g_beatNumber{0};
std::atomic<unsigned long> g_beatThread{0};
constexpr int kStallsSaid = 20;
constexpr int kFreezeDumps = 3;  // (a run's freeze dumps at most: each is written over the one before)

// The dump of the standing program (user/freeze_dump.h), once the main loop has stood for twice the watch's time: a
// second run of this program writes it from outside, and its frames come into the log (the keeper's thread only).
void DumpFreeze(double gap) {
  static int dumps = 0;
  static double lastAt = -1e9;
  if (FreezeDumpFile().empty() || dumps >= kFreezeDumps) return;
#ifdef __linux__
  if (dumps >= 1) return;  // (each thread is asked by a signal there, which a library's wait may notice: once a run)
#endif
  if (const char* off = std::getenv("MOHO64UI_FREEZE_DUMP"); off && off[0] == '0') return;
  // (the frames' watch and the beats' watch see the same standing within a moment of each other where the beats run
  // on the main loop's thread, or the main loop waits for the beat: one dump for it)
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
  if (now - lastAt < 5.0) return;
  lastAt = now;
  ++dumps;
  // (a beat that runs for five seconds already is named in the dump, its thread first)
  const long long beatAt = g_beatAt.load();
  const unsigned long beatThread = beatAt != 0 && now - beatAt / 1e9 >= 5.0 ? g_beatThread.load() : 0;
#ifdef __linux__
  // (the threads' lines without memory of ours, as a crash's: a thread that stands may hold the allocator's lock)
  const unsigned long frameThread = g_frameThread.load();
  Logf(LogLevel::Info, "moho64ui: freeze: every thread's frames, after %.0f s without a frame (the main loop is thread %lu%s%s; places in the image, a crash's kind)",
       gap, frameThread, beatThread ? ", the standing beat's thread " : "", beatThread ? std::to_string(beatThread).c_str() : "");
  LogFlush();
  auto line = [](const char* text, void*) {
    char whole[512];
    std::snprintf(whole, sizeof whole, "moho64ui: freeze: %s", text);
    LogEmergency(whole);
  };
  if (!CrashThreadFrames(line, nullptr, static_cast<int>(beatThread ? beatThread : frameThread), 2000))
    Logf(LogLevel::Warning, "moho64ui: freeze: the threads' frames could not be asked for");
  LogFlush();
#else
  std::string why;
  std::vector<std::string> lines;
  unsigned long long bytes = 0;
  const auto began = std::chrono::steady_clock::now();
  const bool written = WriteFreezeDump(g_frameThread.load(), beatThread, &why, &lines, &bytes);
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
  if (!written) {
    Logf(LogLevel::Warning, "moho64ui: freeze: no dump of the standing program (%s)", why.c_str());
  } else {
    Logf(LogLevel::Info, "moho64ui: freeze: dump written to %s (%llu bytes, in %.1f s, after %.0f s without a frame; the frames below are places in the image, a crash's kind)",
         FreezeDumpFile().c_str(), bytes, took, gap);
    (void)gap;
    for (const std::string& line : lines) Logf(LogLevel::Info, "moho64ui: freeze: %s", line.c_str());
  }
  LogFlush();
#endif
}

double FreezeSeconds() {
  const char* v = std::getenv("MOHO64UI_FREEZE_SECONDS");
  const double s = v ? std::atof(v) : 0;
  return s >= 0.5 ? s : 5.0;
}

// One look of the beats' part of the watch (the keeper's thread only).
void WatchBeats() {
  static const double limit = FreezeSeconds() * 2;
  static long long saidAt = 0;      // (the beat that was said to stand: its beginning; 0: none)
  static long long saidNumber = 0;
  static int said = 0;
  const long long at = g_beatAt.load();
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
  if (saidAt != 0 && at != saidAt) {  // (it came back)
    Logf(LogLevel::Info, "moho64ui: the simulation's beat %lld finished after all, %.1f s after it began", saidNumber, now - saidAt / 1e9);
    LogFlush();
    saidAt = 0;
  }
  if (at == 0 || saidAt != 0 || now - at / 1e9 < limit || said >= kStallsSaid) return;
  saidAt = at, saidNumber = g_beatNumber.load(), ++said;
  LogCrashing();  // (as WatchFrames)
  const long long frameAt = g_frameAt.load();
  const bool framesGo = frameAt != 0 && now - frameAt / 1e9 < 1.0;
  // (the stage of the beat that began last: the engine's word, core/trace.h g_beatStage, its batch 187; "" before any)
  const char* stage = g_beatStage.load(std::memory_order_relaxed);
  Logf(LogLevel::Warning, "moho64ui: freeze: the simulation's beat %lld has not finished for %.0f s (%s; the stage that began last: %s)", saidNumber,
       now - at / 1e9, framesGo ? "frames go on" : "no frames either", stage && *stage ? stage : "none yet");
  LogFlush();
  DumpFreeze(now - at / 1e9);
}

// What the shader compiler has done and whether it is at work now (events.h: the shaders' part). False: no way to ask.
std::atomic<void (*)(int*, int*, int*)> g_shaderProbe{nullptr};
bool ShaderWork(int* compiled, int* fromCache, int* compiling) {
  *compiled = *fromCache = *compiling = 0;
  static const bool test = [] {
    const char* v = std::getenv("MOHO64UI_SHADER_WORK_TEST");
    return v && v[0] == '1';
  }();
  if (test) return *compiling = 1, true;
  auto probe = g_shaderProbe.load();
  if (!probe) return false;
  probe(compiled, fromCache, compiling);
  return true;
}

// (a match's first frames still to come, this one among them: NoteFirstFrames; the main loop's thread writes it)
std::atomic<int> g_firstFrames{0};

// One look of the watch (the keeper's thread only).
void WatchFrames() {
  static const double limit = FreezeSeconds();
  static long long stalledAt = 0;  // (the frame the main loop stands in, once that was said; 0: none)
  static double nextSay = 0;
  static int said = 0;
  static bool dumped = false;  // (this time without frames has its dump)
  static int shadersBefore = 0;  // (shaders compiled when frames last went by)
  static int shadersAtLook = 0;  // (and at the watch's last line of this standing)
  const long long at = g_frameAt.load();
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
  if (stalledAt != 0 && at != stalledAt) {  // (it went on: the next frame began, or the loop was left)
    if (said <= kStallsSaid) {
      if (at != 0) Logf(LogLevel::Info, "moho64ui: frames again, after %.1f s without one", (at - stalledAt) / 1e9);
      else Logf(LogLevel::Info, "moho64ui: the main loop went on and ended, after %.1f s without a frame", now - stalledAt / 1e9);
      LogFlush();
    }
    stalledAt = 0;
  }
  if (at == 0) return;
  const double gap = now - at / 1e9;
  const char* part = g_framePart.load();
  int compiled = 0, fromCache = 0, compiling = 0;
  const bool asked = ShaderWork(&compiled, &fromCache, &compiling);
  if (gap < 0.5) shadersBefore = compiled;
  // ("; shaders are being compiled: ..." when the compiler worked since `since`, for a line's end; "" otherwise)
  auto shaders = [&](int since) -> std::string {
    if (!asked || (compiling == 0 && compiled == since)) return "";
    return "; shaders are being compiled: " + std::to_string(compiled - shadersBefore) + " since the frame began, " + std::to_string(compiling) + " at work";
  };
  if (stalledAt == 0 && gap >= limit) {
    stalledAt = at, nextSay = limit * 2, dumped = false;
    // (a thread that stands may stand with the log's lock held: from here on this thread's lines only try it and are
    // written all the same, as the crash handler's; before 2026-12-20 the watch stood at its first line then, on every system)
    LogCrashing();
    const std::string work = shaders(shadersBefore);
    shadersAtLook = compiled;
    if (++said <= kStallsSaid) {
      Logf(LogLevel::Info, "moho64ui: no frame for %.0f s, since second %.1f of the run (the main loop is in: %s)%s", limit, at / 1e9, part ? part : "?", work.c_str());
      LogFlush();
    }
  } else if (stalledAt != 0 && gap >= nextSay) {
    const std::string work = shaders(shadersAtLook);
    shadersAtLook = compiled;
    if (said <= kStallsSaid) {
      Logf(LogLevel::Info, "moho64ui: still no frame after %.0f s (the main loop is in: %s)%s", gap, part ? part : "?", work.c_str());
      LogFlush();
    }
    nextSay *= 2;
    // (at twice the watch's time, 10 s; while shaders are being compiled the program works: no dump, and one at a
    // later look that finds nothing compiled since the look before)
    // (and in a match's first frames not before a minute: the driver may be making what it needs once per PC)
    if (!dumped && work.empty() && (g_firstFrames.load() == 0 || gap >= limit * 12)) dumped = true, DumpFreeze(gap);
  }
}
}  // namespace

void NoteFirstFrames() { g_firstFrames.store(5); }

void NoteFrame() {
  if (const int left = g_firstFrames.load(); left > 0) g_firstFrames.store(left - 1);
  const long long at = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_start).count();
  g_frameAt.store(at > 0 ? at : 1);
  if (g_frameThread.load(std::memory_order_relaxed) == 0) g_frameThread.store(ThisThreadNumber());
  // (MOHO64UI_FREEZE_TEST=<frame>:<seconds>: the main loop sleeps at that frame, for the watch's test)
  struct Test {
    int frame = -1;
    double seconds = 0;
    Test() {
      if (const char* v = std::getenv("MOHO64UI_FREEZE_TEST"))
        if (const char* colon = std::strchr(v, ':')) frame = std::atoi(v), seconds = std::atof(colon + 1);
    }
  };
  static const Test test;
  static int frame = 0;
  if (test.frame >= 0 && ++frame == test.frame) {
    FramePartScope part("MOHO64UI_FREEZE_TEST's sleep");
    std::this_thread::sleep_for(std::chrono::duration<double>(test.seconds));
  }
}

BeatScope::BeatScope(long long beat) {
  const long long at = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_start).count();
  g_beatNumber.store(beat, std::memory_order_relaxed);
  g_beatThread.store(ThisThreadNumber(), std::memory_order_relaxed);
  g_beatAt.store(at > 0 ? at : 1);
  // (MOHO64UI_BEAT_FREEZE_TEST=<beat>:<seconds>: that beat sleeps so long before it runs, for the watch's test)
  struct Test {
    long long beat = -1;
    double seconds = 0;
    Test() {
      if (const char* v = std::getenv("MOHO64UI_BEAT_FREEZE_TEST"))
        if (const char* colon = std::strchr(v, ':')) beat = std::atoll(v), seconds = std::atof(colon + 1);
    }
  };
  static const Test test;
  if (test.beat >= 0 && beat == test.beat) std::this_thread::sleep_for(std::chrono::duration<double>(test.seconds));
}

BeatScope::~BeatScope() { g_beatAt.store(0); }

void NoteFramePart(const char* part) { g_framePart.store(part); }
const char* FramePart() { return g_framePart.load(); }
void EndFrames() { g_frameAt.store(0); }

void StartLogKeeper() {
  if (g_keeping.exchange(true)) return;
  g_keeper = std::thread([] {
    int ticks = 0;
    while (g_keeping.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      WatchBeats();  // (first: where both see the same standing, the line that names the beat comes before the dump)
      WatchFrames();
      if (++ticks >= 10) ticks = 0, LogFlush();
    }
  });
}

void StopLogKeeper() {
  if (!g_keeping.exchange(false)) return;
  if (g_keeper.joinable()) g_keeper.join();
}

std::vector<InterfaceEvent> LastEvents(size_t count) {
  std::lock_guard<std::mutex> hold(g_lock);
  const size_t n = count < g_ring.size() ? count : g_ring.size();
  return std::vector<InterfaceEvent>(g_ring.end() - static_cast<std::ptrdiff_t>(n), g_ring.end());
}

void LogLastEvents(const char* why, size_t count) {
  const std::vector<InterfaceEvent> list = LastEvents(count);
  Logf(LogLevel::Info, "moho64ui: the interface's last %zu event(s) (%s; times in seconds since the program started):", list.size(),
       why ? why : "asked");
  for (const InterfaceEvent& e : list) {
    if (e.times > 1) Logf(LogLevel::Info, "moho64ui:   event %9.3f %-7s %s (%d times)", e.seconds, e.kind.c_str(), e.text.c_str(), e.times);
    else Logf(LogLevel::Info, "moho64ui:   event %9.3f %-7s %s", e.seconds, e.kind.c_str(), e.text.c_str());
  }
}

bool& EventsFromKey() {
  static thread_local bool fromKey = false;
  return fromKey;
}

void SetShaderWorkProbe(void (*probe)(int*, int*, int*)) { g_shaderProbe.store(probe); }

namespace {
int l_ShaderWork(lua_State* L) {
  int compiled = 0, fromCache = 0, compiling = 0;
  if (!ShaderWork(&compiled, &fromCache, &compiling)) return lua_pushnil(L), 1;
  lua_newtable(L);
  lua_pushstring(L, "compiled"), lua_pushnumber(L, compiled), lua_settable(L, -3);
  lua_pushstring(L, "fromCache"), lua_pushnumber(L, fromCache), lua_settable(L, -3);
  lua_pushstring(L, "compiling"), lua_pushnumber(L, compiling), lua_settable(L, -3);
  return 1;
}
}  // namespace

void RegisterEventBindings(lua_State* L) {
  SetGlobal(L, "moho64ui_Events", l_Events);
  SetGlobal(L, "moho64ui_ShaderWork", l_ShaderWork);
}

}  // namespace moho::ui
