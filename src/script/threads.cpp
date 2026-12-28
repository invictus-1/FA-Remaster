#include "script/threads.h"
#include "core/sim_heap.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "core/crash.h"
#include "core/log.h"
#include "core/profile.h"
#include "core/trace.h"
#include "script/script_state.h"
#include "script/script_handle.h"

extern "C" {
extern void (*lua_gpg_resume_error_hook)(lua_State* L, int status);
}

namespace moho {
namespace {

// The registry key of the state's scheduler: a fixed string (an address key hashes differently each run, ASLR).
const char* const kSchedKey = "moho64.scheduler";
// traceback captured when a coroutine fails; one per OS thread, since the sim's and the interface's schedulers
// may run on different threads (an interface host may tick the sim on a worker)
thread_local simheap::Kept<std::string> tl_threadError;
std::string& ThreadError() { return tl_threadError.Get(); }

// Build "message\nstack traceback:\n\t..." from the failing coroutine before it unwinds.
void OnResumeError(lua_State* co, int) {
  const char* msg = lua_isstring(co, -1) ? lua_tostring(co, -1) : "(error object is not a string)";
  ThreadError() = msg;
  ThreadError() += "\nstack traceback:";
  lua_Debug ar;
  for (int level = 0; lua_getstack(co, level, &ar); ++level) {
    lua_getinfo(co, "Snl", &ar);
    ThreadError() += "\n        ";
    ThreadError() += ar.short_src;
    if (ar.currentline > 0) ThreadError() += "(" + std::to_string(ar.currentline) + ")";
    ThreadError() += ": in ";
    if (ar.name) ThreadError() += std::string("function `") + ar.name + "'";
    else if (*ar.what == 'm') ThreadError() += "main chunk";
    else if (*ar.what == 'C') ThreadError() += "?";
    else ThreadError() += "function <" + std::string(ar.short_src) + ":" + std::to_string(ar.linedefined) + ">";
  }
}

int l_ForkThread(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  if (!s) return luaL_error(L, "ForkThread: no thread scheduler in this state");
  luaL_checktype(L, 1, LUA_TFUNCTION);
  if (lua_gettop(L) > 1000) return luaL_error(L, "ForkThread: too many arguments");  // (a stack holds 2,048 values: Fork's room)
  s->Fork(L, 1, lua_gettop(L) - 1);
  return 1;
}

int l_KillThread(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  lua_State* co = lua_tothread(L, 1);
  if (!s || !co) return 0;
  // exe 0x4ca060: the thread's tasks are dropped (0x409190) and the call returns. A thread that kills itself
  // (a trash bag holding its own thread, destroyed from inside it) keeps running until it next yields, and is
  // never resumed: the Monkeylord's ambient-effect thread still draws its random wait after its own clean-up.
  s->Kill(co);
  return 0;
}

int l_CurrentThread(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  lua_State* co = s ? s->Current() : nullptr;
  if (!co || co != L) {
    lua_pushnil(L);
    return 1;
  }
  s->PushCurrent(L);
  return 1;
}

int l_SuspendCurrentThread(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  if (!s || s->Current() != L) return luaL_error(L, "SuspendCurrentThread: not called from a thread");
  s->SuspendCurrent();
  return lua_yield(L, 0);
}

int l_ResumeThread(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  lua_State* co = lua_tothread(L, 1);
  if (s && co) s->Resume(co);
  return 0;
}

// WaitFor(event): wait until an engine event (economy event, ...) is signalled. Objects that are
// not events yet (manipulators, effects: no animation in the headless sim) end the wait at the
// next tick.
int l_WaitFor(lua_State* L) {
  ThreadScheduler* s = ThreadScheduler::From(L);
  if (!s || s->Current() != L) return luaL_error(L, "WaitFor: not called from a thread");
  ScriptObject* o = GetObject(L, 1);
  if (o && o->EventState() == 1) return 0;
  if (o && o->EventState() == 0) {
    lua_rawgetcobject(L, 1);  // (the table's box: GetObject above read the object through it)
    void** box = static_cast<void**>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    lua_pushvalue(L, 1);
    s->WaitCurrentOn(luaL_ref(L, LUA_REGISTRYINDEX), box);
    lua_settop(L, 0);
    lua_pushnumber(L, 2);
    return lua_yield(L, 1);
  }
  lua_settop(L, 0);
  lua_pushnumber(L, 2);  // = WaitTicks(2): resume next tick
  return lua_yield(L, 1);
}

}  // namespace

ThreadScheduler::~ThreadScheduler() {
  for (auto& t : threads_) Release(t);
}

ThreadScheduler* ThreadScheduler::From(lua_State* L) {
  lua_gpg_rawgetstr(L, LUA_REGISTRYINDEX, kSchedKey);
  auto* s = static_cast<ThreadScheduler*>(lua_touserdata(L, -1));
  lua_pop(L, 1);
  return s;
}

namespace {
// MOHO64_PROFILE: a forked function's kind for the Lua timer and its file:line label, worked out once per function
// (by its chunk name's address and its first line, the name checked against its text: a chunk name made again at an old
// one's address is not taken for it). It was worked out at every fork (a std::string of the chunk name, lower-cased,
// searched three times; ~2.5 us a fork, ~7 s of a profiled B1 hour that an unprofiled game does not spend). The labels
// live for the run (never erased), so a thread keeps a pointer to its own.
struct ForkKind {
  std::string source;                  // the chunk name as given (checked against the next fork's)
  int kind = -1;
  const std::string* label = nullptr;  // "thread <short_src>:<linedefined>"
};
struct ForkKey {
  const char* source;
  int line;
  bool operator==(const ForkKey& o) const { return source == o.source && line == o.line; }
};
struct ForkKeyHash {
  size_t operator()(const ForkKey& k) const {
    return std::hash<const void*>()(k.source) ^ (static_cast<size_t>(k.line) * 0x9e3779b97f4a7c15ull);
  }
};
std::unordered_map<ForkKey, ForkKind, ForkKeyHash> g_forkKinds;
std::unordered_set<std::string> g_forkLabels;
std::mutex g_forkMutex;  // (both: think spaces fork at the same time, sim/think.h)
}  // namespace

void ThreadScheduler::Fork(lua_State* caller, int fn, int nargs) {
  int profSource = -1;
  const std::string* profLabel = nullptr;
  const void* traceZone = nullptr;
  // MOHO64_PROFILE: the thread's kind for the Lua timer, from its function's chunk name (and in the profiler build,
  // core/trace.h, the zone its resumes are timed as: "AI thread <file>:<line>" for AI code, "thread ..." for the rest)
  if (prof::On() || trace::kBuild) {
    lua_Debug ar;
    lua_pushvalue(caller, fn);
    if (lua_getinfo(caller, ">S", &ar) && ar.source) {
      const simheap::Scope outside(-1);  // (the table outlives the game: core/sim_heap.h)
      const std::lock_guard<std::mutex> one(g_forkMutex);
      ForkKind& k = g_forkKinds[ForkKey{ar.source, ar.linedefined}];
      if (k.kind < 0 || k.source != ar.source) {
        k.source = ar.source;
        std::string s = ar.source;
        // (lower case, and '/' for '\\': a chunk read from the host's disk is named by its host path)
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return c == '\\' ? '/' : static_cast<char>(std::tolower(c)); });
        auto has = [&](const char* key) { return s.find(key) != std::string::npos; };
        k.kind = has("/ai/") || has("aibrain") || has("platoon") ? prof::kThreadAI
                 : has("unit") || has("weapon") || has("projectile") || has("effect") ? prof::kThreadUnit
                                                                                       : prof::kThreadOther;
        k.label = &*g_forkLabels.insert(std::string("thread ") + ar.short_src + ":" + std::to_string(ar.linedefined)).first;
      }
      profSource = k.kind;
      if (prof::Hitch()) profLabel = k.label;
#if defined(TRACY_ENABLE)
      traceZone = trace::PlaceFor(k.label->c_str(), k.kind == prof::kThreadAI ? "AI " : "",
                                  k.kind == prof::kThreadAI ? 0xc0392bu : k.kind == prof::kThreadUnit ? 0xd4a017u : 0x8e44adu);
#endif
    }
  }
  lua_State* co = lua_newthread(caller);  // pushed on caller
  prof::InstallLuaHooks(co);  // (MOHO64_PROFILE_LUASAMPLE / _LUACALLS only: Lua 5.0's threads inherit no hook)
  lua_pushvalue(caller, -1);
  int ref = luaL_ref(caller, LUA_REGISTRYINDEX);
  // A new thread is given LUA_MINSTACK (20) slots (lua_newthread: stack_init); the function and its arguments go
  // there before the first resume, so a fork with more than 19 arguments pushed past it. (Room for 37 is there
  // already, so this moves ci->top only and allocates nothing below that.)
  lua_checkstack(co, nargs + 1);
  for (int i = 0; i <= nargs; ++i) {
    lua_pushvalue(caller, fn + i);
    lua_xmove(caller, co, 1);
  }
  Thread t;
  t.co = co;
  t.ref = ref;
  t.pendingArgs = nargs;
  t.profSource = profSource;
  t.profLabel = profLabel;
  t.traceZone = traceZone;
  // A new thread runs in the next pass over the threads: a thread forked by a running thread runs
  // later in the same pass, after the threads already due (probe v7: forked at 1603 from a thread,
  // first runs at 1603 after its parent yields; the exe's CTaskThread joins the stage's list
  // ahead of the pass position). Forked between passes (engine callbacks) it runs in the next pass.
  t.wakeTick = current_ ? tick_ : tick_ + 1;
  // ForkThread 0x4c9d80 makes the CTaskThread at once (0x4c9e8f -> 0x409050, linked at the stage's new end,
  // 0x4090b0-0x4090bb), and an event's signal links a thread waiting on it at that same end at the moment of the
  // signal (CTaskEvent::EventSetSignaled 0x406d90, 0x406dfc-0x406e07), e.g. a rotator reaching its target speed in
  // its unit's beat (CRotateManipulator::MoveManipulator 0x643b75). Ours finds the signalled events only when
  // WakeSignalled looks, so the threads whose event has been signalled by now go to the end before the new one
  // does. Seen: Economy 4776, an Aeon mass fabricator's rotator (uab1104_script.lua:87 WaitFor) stopped in the
  // fab's beat, then an Othuy's beam, made later, forked its ScorchThread in its OnImpact; at 4777 the original
  // ran the fab's thread first (its Random(120, 300) before the scorch's Random()), ours after: the fab drew
  // another number for its Goal and its next turn came at 4889 instead of 4885.
  WakeSignalled();
  threads_.push_back(t);
  byCo_[co] = std::prev(threads_.end());
}

void ThreadScheduler::PushCurrent(lua_State* L) {
  if (current_ && current_->ref != LUA_NOREF) lua_rawgeti(L, LUA_REGISTRYINDEX, current_->ref);
  else lua_pushnil(L);
}

void ThreadScheduler::Release(Thread& t) {
  if (t.inWaiters) {
    t.inWaiters = false;
    for (size_t i = 0; i < waiters_.size(); ++i)
      if (waiters_[i] == &t) {
        waiters_[i] = waiters_.back();
        waiters_.pop_back();
        break;
      }
  }
  if (t.ref != LUA_NOREF) luaL_unref(L_, LUA_REGISTRYINDEX, t.ref);
  t.ref = LUA_NOREF;
  if (t.waitRef != LUA_NOREF) luaL_unref(L_, LUA_REGISTRYINDEX, t.waitRef);
  t.waitRef = LUA_NOREF;
}

void ThreadScheduler::WaitCurrentOn(int ref, void** box) {
  if (!current_) return;
  if (current_->waitRef != LUA_NOREF) luaL_unref(L_, LUA_REGISTRYINDEX, current_->waitRef);
  current_->waitRef = ref;
  current_->waitBox = box;
  current_->waitEpoch = ObjectRebinds();
  current_->waitSeq = ++waitCount_;
  current_->woken = false;
  if (!current_->inWaiters) {
    current_->inWaiters = true;
    waiters_.push_back(current_);
  }
}

// The object behind a waiting thread's event: GetObject of the table its registry reference holds. While no table
// has been bound a second time since the thread began to wait (ObjectRebinds), that table's `_c_object` is still the
// box it had then, and the box holds the object or nullptr once it is destroyed (UnbindLua): read through it, without
// the registry and the table (WakeSignalled looks at every waiter at every ForkThread: ~35 ns each that way, 23 ms of
// the 500 ms beat in which a whole army was handed over in Chris's game 2, 10375 forks against ~62 waiters).
ScriptObject* ThreadScheduler::WaitObject(const Thread& t) {
  if (t.waitBox && t.waitEpoch == ObjectRebinds()) return static_cast<ScriptObject*>(*t.waitBox);
  lua_rawgeti(L_, LUA_REGISTRYINDEX, t.waitRef);
  ScriptObject* o = GetObject(L_, -1);
  lua_pop(L_, 1);
  return o;
}

bool ThreadScheduler::StillWaiting(Thread& t) {
  if (t.waitRef == LUA_NOREF) return false;
  ScriptObject* o = WaitObject(t);
  if (o && o->EventState() == 0) return true;
  luaL_unref(L_, LUA_REGISTRYINDEX, t.waitRef);
  t.waitRef = LUA_NOREF;
  return false;
}

bool ThreadScheduler::Kill(lua_State* co) {
  const auto it = byCo_.find(co);
  if (it == byCo_.end()) return false;
  it->second->dead = true;
  return true;
}

bool ThreadScheduler::Resume(lua_State* co) {
  const auto it = byCo_.find(co);
  if (it == byCo_.end()) return false;
  Thread& t = *it->second;
  // ResumeThread 0x4cac10 sets the thread's wait count to 0 whatever it waits for (0x4cad17: CTaskThread+0x14),
  // and only a suspended one (+0x18) is linked back into the stage's list (0x4cad1e..0x4cad45). So a thread sitting
  // out WaitTicks runs in the next pass over the threads: in this one if the pass has not reached it yet, as a
  // thread forked now would. Seen: MP1 18466, the third yes of army 5's team recall vote (FAF Recall.lua,
  // SetRecallVote -> ArmyVoteRecall) resumes the voting thread, which waits out VoteTime; the original recalls the
  // team's commanders at 18467 (every order of armies 0 and 2 cleared there); ours woke it only when the wait ran out.
  // (A thread waiting on an event, WaitFor, is left to its event here.)
  if (!t.suspended) {
    if (!t.dead && t.waitRef == LUA_NOREF) {
      const uint32_t due = current_ ? tick_ : tick_ + 1;
      if (t.wakeTick > due) t.wakeTick = due;
    }
    return false;
  }
  t.suspended = false;
  t.wakeTick = tick_ + 1;
  return true;
}

void ThreadScheduler::Step(Thread& t) {
  // set once for the process (the sim's and the interface's schedulers may run on different threads)
  static const bool hooked = (lua_gpg_resume_error_hook = OnResumeError, true);
  (void)hooked;
  Thread* prev = current_;
  current_ = &t;
  int nargs = t.started ? 0 : t.pendingArgs;
  t.started = true;
  ThreadError().clear();
  if (t.profSource >= 0) prof::NextSource(t.profSource);  // (MOHO64_PROFILE only)
  if (prof::Hitch() && t.profLabel) prof::NextLabel(*t.profLabel);
#if defined(TRACY_ENABLE)
  const TracyCZoneCtx zone = ___tracy_emit_zone_begin(static_cast<const ___tracy_source_location_data*>(t.traceZone),
                                                      t.traceZone != nullptr);
#endif
  void* const crashLuaPrev = g_crashPlace.lua;  // (a crash inside lists this thread's Lua frames: core/crash.h)
  g_crashPlace.lua = t.co;
  int rc = lua_resume(t.co, nargs);
  g_crashPlace.lua = crashLuaPrev;
#if defined(TRACY_ENABLE)
  ___tracy_emit_zone_end(zone);
#endif
  current_ = prev;
  if (rc != 0) {
    if (ThreadError().empty())  // an error that did not pass luaG_errormsg (memory, ...)
      ThreadError() = lua_isstring(t.co, -1) ? lua_tostring(t.co, -1) : "(error object is not a string)";
    // CLuaTask::Execute 0x4c9700 logs the failed resume with Warnf: "Error running lua script: %s" (0xe09354), or,
    // when the thread was destroyed during this run (the flag the task points at, ebp-0x11), "Error running lua
    // script from destroyed thread: %s" (0xe09320). Step runs only live threads, so t.dead here = killed itself.
    ThreadError().insert(0, t.dead ? "Error running lua script from destroyed thread: " : "Error running lua script: ");
    for (size_t a = 0, b; a <= ThreadError().size(); a = b + 1) {
      b = ThreadError().find('\n', a);
      if (b == std::string::npos) b = ThreadError().size();
      LogWrite(LogLevel::Warning, ThreadError().substr(a, b - a));
    }
    t.dead = true;
    return;
  }
  lua_Debug ar;
  if (lua_getstack(t.co, 0, &ar) == 0) {  // returned: no active frame
    t.dead = true;
    return;
  }
  if (t.dead || t.suspended) {
    lua_settop(t.co, 0);
    return;
  }
  // coroutine.yield(n) / WaitTicks(n): resume n-1 ticks later, at least the next tick (the
  // original: WaitTicks(1) +1, WaitTicks(5) +4, WaitSeconds(1) = WaitTicks(11) +10).
  // yield() without a number suspends the thread for good.
  if (lua_gettop(t.co) < 1 || !lua_isnumber(t.co, 1)) {
    lua_settop(t.co, 0);
    t.suspended = true;
    return;
  }
  double n = lua_tonumber(t.co, 1);
  lua_settop(t.co, 0);
  // yield(0) / WaitTicks(0): the task runs again at once, in the same dispatch. The count is an integer: a
  // fraction below 1 is 0 too (seen: FAF's Projectile.RetargetThread does WaitTicks(0.5) and the original has
  // already set the new lifetime in the Lua pass in which that thread first runs)
  // (a number outside the int range, WaitTicks(math.huge), is undefined to cast: it waits as long as an int can;
  // a NaN counts as 0)
  const int ticks = n != n ? 0 : n >= 2147483647.0 ? 2147483647 : n <= -2147483648.0 ? -2147483647 - 1 : static_cast<int>(n);
  if (ticks <= 0) {
    t.wakeTick = tick_;
    t.again = true;
    return;
  }
  int wait = ticks - 1;
  if (wait < 1) wait = 1;
  t.wakeTick = tick_ + static_cast<uint32_t>(wait);
}

// WaitFor in the original (0x4ca910) puts a CWaitForTask on the thread; its Execute 0x4ca660 takes the thread off
// the stage's run list while the event is not signalled (0x406e20 / 0x4093e0: the stage's second list), and the
// event's wake 0x409420 links it in again at the END of the run list. So a thread that really waited runs after
// every thread that was in the list when its event fired, from then on. Seen: a sinking ship's animation thread
// (WaitFor(sinkAnim), then StopSink = true) was made before the unit's DeathThread, whose SeabedWatcher looks at
// StopSink every beat; in the original the watcher runs first in the beat after the animation's end and sees the
// flag one beat later, so the wreck is destroyed a beat later than a fixed order makes it.
void ThreadScheduler::WakeSignalled() {
  if (threads_.empty()) return;
  {  // (a quick look first: the walk below moves only a waiting thread whose event is signalled or gone)
    bool any = false;
    for (size_t i = 0; i < waiters_.size();) {
      Thread* w = waiters_[i];
      if (w->waitRef == LUA_NOREF) {  // (no longer waiting)
        w->inWaiters = false;
        waiters_[i] = waiters_.back();
        waiters_.pop_back();
        continue;
      }
      if (!any && !w->dead && w != current_ && !w->woken) {
        ScriptObject* o = WaitObject(*w);
        any = !(o && o->EventState() == 0);  // = !StillWaiting, without its clean-up
      }
      ++i;
    }
    if (!any) return;
  }
  const auto last = std::prev(threads_.end());
  for (auto it = threads_.begin();;) {
    const bool atLast = it == last;
    const auto next = std::next(it);
    Thread& t = *it;
    if (!t.dead && t.waitRef != LUA_NOREF && !t.woken && &t != current_ && !StillWaiting(t) && !atLast)
      threads_.splice(threads_.end(), threads_, it);
    if (atLast) break;
    it = next;
  }
}

// CTaskEvent::EventSetSignaled 0x406d90 (read): when an event is signalled, each thread waiting on it is taken off
// the stage's waiting list and linked at the END of its run list there and then (0x406dfc..0x406e07), the event's
// waiters walked from the back ([event+0xc] first), so the thread that began to wait last goes first. The
// manipulators signal in their MoveManipulator, at their place in their unit's beat (rotator 0x643b75, slider
// 0x647488, animator 0x63fb45, ...). WakeSignalled, which moves the signalled waiters in the run order's own order
// at fixed points, put two waiters signalled in one entity stage in the wrong order whenever the run order did
// not already have them in signal order. Seen: MP3, two Cybran radar dish threads (FAF CRadarUnit DishBehavior:
// WaitFor(rotator), then `if Random() < chance then WaitTicks(11)`, chances 0.4 / 0.5 / 0.6) are woken in the
// same beat and draw at 4703; ours ran them in the other order, so they drew each other's numbers. The probe
// (mp3_rand) shows the original's dish that draws at 4765 drawing again at 4827 (no WaitTicks(11)); ours' dish of
// 4765 had waited and drew at 4837, and the random stream went apart at 4827.
// The woken thread is NOT done with its wait: its CWaitForTask is still its top task (Execute 0x4ca660 returned 0),
// and the thread's tick 0x4091f0 runs it again when the thread's turn comes: 0x406e20 tests event+4 afresh, and
// while it is 0 suspends the thread again and hangs a new node on the event. So a thread whose event was signalled
// and then un-signalled before its turn (EventSetSignaled with 0 only writes event+4, 0x406e17) goes on waiting.
// Seen: weapons range cybair, ura0104's EMPCannon (RackSalvoChargeTime 1, RackRecoilDistance 0.2) fires its last
// charged shot at 195 after landing. FAF's IdleState.Main does WaitFor(recoil slider) (WaitForAndDestroyManips);
// the slider reaches its goal in the unit's step (signal, 0x647488); at 196 PlayRackRecoilReturn, forked before,
// runs first and SetGoal(0, 0, 0) un-signals it (0x6475ac); the original's slider then slides back over three
// beats (the aim pitch changes at 198, 199, 200 with the muzzle's place), ours was destroyed at 196.
void ThreadScheduler::Signal(const ScriptObject* o) {
  if (!o || waiters_.empty()) return;
  std::vector<Thread*> hit;
  for (Thread* w : waiters_) {
    // (a woken thread has no node on the event until its turn hangs a new one: a second signal does not move it)
    if (w->dead || w == current_ || w->waitRef == LUA_NOREF || w->woken) continue;
    const ScriptObject* p = WaitObject(*w);
    if (p == o) hit.push_back(w);
  }
  if (hit.empty()) return;
  std::sort(hit.begin(), hit.end(), [](const Thread* a, const Thread* b) { return a->waitSeq > b->waitSeq; });
  for (Thread* w : hit) {
    w->woken = true;  // (WakeSignalled and RunTick leave it where it is now; RunTick tests its event at its turn)
    const auto it = byCo_.find(w->co);  // (a listed thread is in byCo_ under its coroutine, which is its own)
    if (it != byCo_.end()) threads_.splice(threads_.end(), threads_, it->second);
  }
}

void ThreadScheduler::KillWaitersOn(const ScriptObject* o) {
  if (!o) return;
  for (Thread* w : waiters_) {
    // (a woken thread is off the event's waiter list already, EventSetSignaled 0x406dfc: it lives on)
    if (w->dead || w->waitRef == LUA_NOREF || w->woken || w == current_) continue;
    if (WaitObject(*w) == o) w->dead = true;
  }
}

void ThreadScheduler::RunTick(uint32_t tick) {
  tick_ = tick;
  WakeSignalled();
  // Threads forked during this pass are appended and run in the same pass.
  // (The next four to run are looked up ahead, so that each one's state, call infos, frames and tables are on their way
  // while the ones before it run (lua_resumeahead): hints, the order and the results are those of the plain walk. A
  // listed thread is freed only at its own turn below, where it leaves `ahead` too.)
  auto scout = threads_.begin();
  Thread* ahead[4] = {};
  size_t nAhead = 0;
  auto leave = [&](const Thread* t) {
    size_t n = 0;
    for (size_t i = 0; i < nAhead; ++i)
      if (ahead[i] != t) ahead[n++] = ahead[i];
    nAhead = n;
  };
  static const bool look = !(std::getenv("MOHO64_THREADS_AHEAD") && !std::strcmp(std::getenv("MOHO64_THREADS_AHEAD"), "0"));
  for (auto it = threads_.begin(); it != threads_.end();) {
    Thread& t = *it;
    if (scout == it) ++scout;
    if (!t.dead && !t.suspended && t.wakeTick <= tick) {
      if (look) {
        leave(&t);
        for (; nAhead < 4 && scout != threads_.end(); ++scout)
          if (!scout->dead && !scout->suspended && scout->wakeTick <= tick) {
            ahead[nAhead++] = &*scout;
            lua_resumeahead(scout->co, 3);
          }
        for (size_t i = 0; i < nAhead && i < 3; ++i)
          if (ahead[i]->started) lua_resumeahead(ahead[i]->co, static_cast<int>(i));
      }
      const bool waited = t.waitRef != LUA_NOREF;
      if (StillWaiting(t)) {
        if (t.woken) {  // (un-signalled since its wake: it waits again, on a new node, 0x406e2d..0x406ebb)
          t.woken = false;
          t.waitSeq = ++waitCount_;
        }
        t.wakeTick = tick + 1;
      } else if (waited && !t.woken && std::next(it) != threads_.end()) {
        // (its event was signalled while this pass runs, by a thread before it: it goes to the pass's end)
        const auto next = std::next(it);
        threads_.splice(threads_.end(), threads_, it);
        it = next;
        continue;
      } else {
        t.woken = false;
        Step(t);
        for (int n = 0; t.again && !t.dead && !t.suspended && n < 100000; ++n) {
          t.again = false;
          if (StillWaiting(t)) {
            t.wakeTick = tick + 1;
            break;
          }
          Step(t);
        }
        t.again = false;
      }
    }
    if (t.dead) {
      if (scout == it) ++scout;  // (it cannot be here now; should a splice ever bring it here, it does not dangle)
      leave(&t);
      Release(t);
      byCo_.erase(t.co);
      it = threads_.erase(it);
    } else {
      ++it;
    }
  }
}

void RegisterThreadBindings(lua_State* L, ThreadScheduler* sched) {
  lua_pushstring(L, kSchedKey);
  lua_pushlightuserdata(L, sched);
  lua_rawset(L, LUA_REGISTRYINDEX);
  lua_register(L, "ForkThread", l_ForkThread);
  lua_register(L, "KillThread", l_KillThread);
  lua_register(L, "CurrentThread", l_CurrentThread);
  lua_register(L, "SuspendCurrentThread", l_SuspendCurrentThread);
  lua_register(L, "ResumeThread", l_ResumeThread);
  lua_register(L, "WaitFor", l_WaitFor);
}

}  // namespace moho
