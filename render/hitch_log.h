// [hitches] The hitch log (the viewer's --hitch-log [ms]): what was loaded or made for the first time while the game
// ran - a model, a texture, a pipeline, a remastered tarmac's material, a beat of the simulation that took long - each
// with the processor's time it took, so that a frame that ran long can be named by what it did. The viewer prints, after
// each frame that has notes or ran longer than its threshold, the frame's parts (CpuTimes) and these notes. Off (the
// default): nothing is noted or timed. Notes may come from any thread (kept under a lock; one made off the main thread
// is marked so); a note made inside another's timing (a model's textures inside the model) is indented under it.
#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace render {

int LogPrintf(const char* format, ...);  // (log_print.h; not included here: its macros would reach the headers after this one)

struct HitchLog {
  inline static bool on = false;
  inline static std::thread::id mainThread;  // (set with `on`: the thread the frames are drawn on)
  struct Note {
    std::string what;  // "model ueb0201", "pipeline remastered tarmacs", ...
    double ms = 0;
    int depth = 0;     // how deep inside other timed notes it was made (0: none)
    bool elsewhere = false;  // made off the main thread (the simulation's, a worker's)
  };
  // A timed note: from its making to End (or its destruction). Nothing is built or timed while the log is off.
  class Scope {
   public:
    explicit Scope(const char* kind, std::string_view name = {}) {
      if (!on) return;
      what_ = kind;
      if (!name.empty()) what_.append(" ").append(name);
      start_ = std::chrono::steady_clock::now();
      depth_ = Depth()++;
      live_ = true;
    }
    Scope(const char* kind, const char* name) : Scope(kind, std::string_view(name ? name : "")) {}
    ~Scope() { End(); }
    void Append(const std::string& more) {  // (what it turned out to be: a size, a tier)
      if (live_) what_ += more;
    }
    void End() {
      if (!live_) return;
      live_ = false;
      --Depth();
      Add(std::move(what_), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count(), depth_);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

   private:
    std::string what_;
    std::chrono::steady_clock::time_point start_;
    int depth_ = 0;
    bool live_ = false;
  };
  static void Add(std::string what, double ms, int depth = 0) {
    if (!on) return;
    const bool elsewhere = std::this_thread::get_id() != mainThread;
    std::lock_guard<std::mutex> lock(Mutex());
    Notes().push_back({std::move(what), ms, depth, elsewhere});
  }
  // [waitnames] Off: neither waits nor parts noted (the viewer's own log prints a frame's parts itself, and one block a frame with notes).
  inline static bool names = true;
  // [waitnames] A wait of the frames' thread for something outside it (the card, the system's window queue, a driver's call): noted
  // when it took 10 ms or more, by a fixed name. (2026-12-28: a picture stood still for 2.8 s and its line named nothing.)
  static constexpr double kNamedMs = 10;
  class Wait {
   public:
    explicit Wait(const char* what) : what_(on && names && std::this_thread::get_id() == mainThread ? what : nullptr) {
      if (what_) start_ = std::chrono::steady_clock::now();
    }
    ~Wait() {
      if (!what_) return;
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
      if (ms >= kNamedMs) Add(what_, ms);
    }
    Wait(const Wait&) = delete;
    Wait& operator=(const Wait&) = delete;

   private:
    const char* what_;
    std::chrono::steady_clock::time_point start_;
  };
  // [waitnames] The part of the picture the frames' thread is in from here on (CpuTimes::Part's names; null: none): the one before
  // it noted when it took 10 ms or more, so that a long frame says at least where it stood.
  static void Part(const char* name) {
    if (!on || !names || std::this_thread::get_id() != mainThread) return;
    const char*& part = PartOpen();
    static std::chrono::steady_clock::time_point since;  // (the frames' thread's alone, as the part)
    const auto now = std::chrono::steady_clock::now();
    if (part) {
      const double ms = std::chrono::duration<double, std::milli>(now - since).count();
      if (ms >= kNamedMs) Add(std::string("the picture's part \"") + part + '"', ms);
    }
    part = name;
    since = now;
  }
  static const char* PartNow() { return on && names && std::this_thread::get_id() == mainThread ? PartOpen() : nullptr; }  // (to go back to it)
  // [firstgame] A pipeline somebody waits for (made at once, not in a batch or behind, or waited for while it is being made):
  // one that took 30 ms or more is said in the log, whether the hitch log is on or not, so that a player's log names what stood
  // still in the first game after an update. The first 400 of a run (a game started with nothing kept waits for 80 and more while it
  // loads: a small number would be used up before play), and a line where it stops. Not counted: a batch's own pipelines.
  class Awaited {
   public:
    Awaited(const char* api, const std::string& name, const char* how) : api_(api), how_(how), name_(name), start_(std::chrono::steady_clock::now()) {}
    ~Awaited() {
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
      static std::atomic<int> said{0};
      if (ms < 30) return;
      const int before = said.fetch_add(1);
      if (before == 400) LogPrintf("render: 400 pipelines waited for: the next ones are not named\n");
      if (before >= 400) return;
      LogPrintf("render: %s: the pipeline \"%s\" %s: %.0f ms\n", api_, name_.c_str(), how_, ms);
    }
    Awaited(const Awaited&) = delete;
    Awaited& operator=(const Awaited&) = delete;

   private:
    const char* api_;
    const char* how_;
    const std::string name_;
    const std::chrono::steady_clock::time_point start_;
  };
  // The notes made since the last call, in the order they ended (a note's parts before it); let go of.
  static std::vector<Note> Take() {
    std::lock_guard<std::mutex> lock(Mutex());
    std::vector<Note> out;
    out.swap(Notes());
    return out;
  }

 private:
  static const char*& PartOpen() {
    static const char* part = nullptr;
    return part;
  }
  static int& Depth() {
    thread_local int depth = 0;
    return depth;
  }
  static std::mutex& Mutex() {
    static std::mutex m;
    return m;
  }
  static std::vector<Note>& Notes() {
    static std::vector<Note> n;
    return n;
  }
};

}  // namespace render
