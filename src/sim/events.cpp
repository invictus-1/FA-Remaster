// The game's list of what happened (sim/events.h): the debugger's step D, the engine's half.
#include "sim/events.h"

#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <utility>

#include "core/build_stamp.h"
#include "core/log.h"
#include "sim/blueprints.h"
#include "sim/sim.h"
#include "sim/units.h"

namespace moho {

namespace {

const char* const kKindNames[] = {"made", "done", "lost", "given", "army_out", "launched", "long_beat", "warning",
                                  "note", "end"};

// A field as the file holds it: a tab in front, no tab or line break inside.
void Field(std::string* line, const std::string& s) {
  line->push_back('\t');
  for (char c : s) line->push_back(c == '\t' || c == '\n' || c == '\r' ? ' ' : c);
}
void FieldF(std::string* line, const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
void FieldF(std::string* line, const char* fmt, ...) {
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  Field(line, buf);
}
std::string BpName(const Entity* e) { return e && e->blueprint ? e->blueprint->id : std::string("-"); }
int ArmyNo(const Entity* e) { return e && e->army ? e->army->index : 0; }

}  // namespace

std::unique_ptr<GameEvents> GameEvents::Write(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    Logf(LogLevel::Warning, "moho64: cannot open the events file %s", path.c_str());
    return nullptr;
  }
  auto g = std::unique_ptr<GameEvents>(new GameEvents);
  g->out_ = f;
  LogTallyKeep();  // (the warnings' kinds: counting only, the log is the same)
  return g;
}

std::unique_ptr<GameEvents> GameEvents::FromEnvironment(const std::string& suffix) {
  const char* w = std::getenv("MOHO64_EVENTS");
  if (!w || !*w) return nullptr;
  auto g = Write(std::string(w) + suffix);
  if (g) Logf(LogLevel::Info, "moho64: the game's events to %s%s", w, suffix.c_str());
  return g;
}

GameEvents::~GameEvents() {
  if (sim_ && sim_->events == this) sim_->events = nullptr;
  if (out_) std::fclose(out_);
}

void GameEvents::Attach(Sim& sim) {
  sim_ = &sim;
  sim.events = this;
}

void GameEvents::Add(Kind kind, uint32_t id, std::string line) {
  Pending p;
  p.kind = kind;
  p.id = id;
  p.line = std::move(line);
  std::lock_guard<std::mutex> lock(mutex_);
  pending_.push_back(std::move(p));
}

void GameEvents::Header(const Sim& sim) {
  if (headerDone_) return;
  headerDone_ = true;
  std::string line = "# moho64 events 1";
  Field(&line, BuildStamp());
  FieldF(&line, "seed %u", sim.sessionSeed());
  FieldF(&line, "armies %zu", sim.armies().size());
  line.push_back('\n');
  std::fputs(line.c_str(), out_);
}

// The events noted so far, in the fixed order: tick (a note's own; the others' the one given), kind, first id, text.
void GameEvents::WriteOut(uint32_t tick) {
  std::vector<Pending> v;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    v.swap(pending_);
  }
  for (Pending& p : v)
    if (!p.hasTick) p.tick = tick;
  std::sort(v.begin(), v.end(), [](const Pending& a, const Pending& b) {
    if (a.tick != b.tick) return a.tick < b.tick;
    if (a.kind != b.kind) return a.kind < b.kind;
    if (a.id != b.id) return a.id < b.id;
    return a.line < b.line;
  });
  char head[32];
  for (const Pending& p : v) {
    std::snprintf(head, sizeof head, "%u\t%s", p.tick, kKindNames[p.kind]);
    std::fputs(head, out_);
    std::fputs(p.line.c_str(), out_);
    std::fputc('\n', out_);
  }
}

void GameEvents::Beat(const Sim& sim, double beatMs) {
  if (!out_ || ended_) return;
  const uint32_t tick = sim.tick();
  Header(sim);
  if (beatMs >= kLongBeatMs) {
    std::string line;
    FieldF(&line, "%.1f", beatMs);
    // its longest stages, at most three, each a tenth of the beat or more: "threads 41.0" (Sim::LastBeatStages; the
    // stages are the simulation's own share of the beat, so they need not add up to what the host measured)
    int listed = 0;
    for (const auto& [name, ms] : sim.LastBeatStages()) {
      if (listed == 3 || ms < 0.1 * beatMs) break;
      FieldF(&line, "%s %.1f", name, ms);
      ++listed;
    }
    Add(kLongBeat, 0, std::move(line));
  }
  // the kinds of warning and error that came for the first time (the count is kept by message; one that is new since
  // the last beat is listed with its count now)
  for (const LogTallyEntry& e : LogTallyEntries()) {
    if (!warned_.insert(e.message).second) continue;
    std::string line;
    Field(&line, e.error ? "error" : "warning");
    FieldF(&line, "%d", e.count);
    Field(&line, e.message);
    Add(kWarning, 0, std::move(line));
  }
  WriteOut(tick);
  if (tick % 10 == 0) std::fflush(out_);
}

void GameEvents::Note(uint32_t tick, const char* kind, const std::string& text) {
  std::string line;
  Field(&line, kind ? kind : "");
  Field(&line, text);
  Pending p;
  p.tick = tick;
  p.hasTick = true;
  p.kind = kNote;
  p.line = std::move(line);
  std::lock_guard<std::mutex> lock(mutex_);
  pending_.push_back(std::move(p));
}

void GameEvents::Flush() {
  if (out_) std::fflush(out_);
}

void GameEvents::End(const Sim& sim) {
  if (!out_ || ended_) return;
  Beat(sim, 0);  // (what came after the last Beat: none in moho64, whose last Beat is right before)
  ended_ = true;
  Add(kEnd, 0, std::string());
  WriteOut(sim.tick());
  std::fprintf(out_, "# end %u\n", sim.tick());
  std::fflush(out_);
  if (sim_ && sim_->events == this) sim_->events = nullptr;
  sim_ = nullptr;
}

bool GameEvents::Read(const std::string& path, std::vector<Event>* out, std::string* build) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  std::string all;
  char buf[65536];
  for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) all.append(buf, n);
  std::fclose(f);
  static const char kHead[] = "# moho64 events 1";
  if (all.compare(0, sizeof kHead - 1, kHead) != 0) return false;
  out->clear();
  size_t p = 0;
  bool first = true;
  while (p < all.size()) {
    const size_t nl = all.find('\n', p);
    if (nl == std::string::npos) break;  // (a line cut short: left out)
    std::string_view line(all.data() + p, nl - p);
    p = nl + 1;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    std::vector<std::string> parts;
    for (size_t a = 0;;) {
      const size_t t = line.find('\t', a);
      parts.emplace_back(line.substr(a, t == std::string_view::npos ? std::string_view::npos : t - a));
      if (t == std::string_view::npos) break;
      a = t + 1;
    }
    if (first) {
      first = false;
      if (build) *build = parts.size() > 1 ? parts[1] : std::string();
      continue;
    }
    if (line.empty() || line[0] == '#') continue;
    if (parts.size() < 2) continue;
    Event e;
    e.tick = static_cast<uint32_t>(std::strtoul(parts[0].c_str(), nullptr, 10));
    e.kind = std::move(parts[1]);
    e.fields.assign(std::make_move_iterator(parts.begin() + 2), std::make_move_iterator(parts.end()));
    out->push_back(std::move(e));
  }
  return true;
}

// ---- the sim's own ----------------------------------------------------------------------------------

void GameEvents::UnitMade(const Unit& u, const Unit* builder) {
  std::string line;
  FieldF(&line, "0x%x", u.id);
  Field(&line, BpName(&u));
  FieldF(&line, "%d", ArmyNo(&u));
  FieldF(&line, "0x%x", builder ? builder->id : 0u);
  FieldF(&line, "%.1f %.1f", u.position.x, u.position.z);
  Add(kMade, u.id, std::move(line));
}

void GameEvents::UnitDone(const Unit& u) {
  std::string line;
  FieldF(&line, "0x%x", u.id);
  Field(&line, BpName(&u));
  FieldF(&line, "%d", ArmyNo(&u));
  Add(kDone, u.id, std::move(line));
}

void GameEvents::UnitLost(const Unit& u, const Entity* killer, bool killed) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (givenAway_.erase(u.id)) return;  // (a given unit's old body: its given line stands for it)
  }
  std::string line;
  FieldF(&line, "0x%x", u.id);
  Field(&line, BpName(&u));
  FieldF(&line, "%d", ArmyNo(&u));
  FieldF(&line, "0x%x", killer ? killer->id : 0u);
  Field(&line, BpName(killer));
  FieldF(&line, "%d", ArmyNo(killer));
  FieldF(&line, "%.1f %.1f", u.position.x, u.position.z);
  FieldF(&line, "%.2f", u.fractionComplete);
  Field(&line, killed ? "killed" : "destroyed");
  Add(kLost, u.id, std::move(line));
}

void GameEvents::UnitGiven(const Unit& from, const Unit& to) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    givenAway_.insert(from.id);
  }
  std::string line;
  FieldF(&line, "0x%x", from.id);
  FieldF(&line, "0x%x", to.id);
  Field(&line, BpName(&from));
  FieldF(&line, "%d", ArmyNo(&from));
  FieldF(&line, "%d", ArmyNo(&to));
  Add(kGiven, from.id, std::move(line));
}

void GameEvents::ArmyOut(const Army& a) {
  std::string line;
  FieldF(&line, "%d", a.index);
  Field(&line, a.name);
  Add(kArmyOut, static_cast<uint32_t>(a.index), std::move(line));
}

void GameEvents::Launched(const Unit& u, bool nuke, const Vec3& target) {
  std::string line;
  FieldF(&line, "0x%x", u.id);
  Field(&line, BpName(&u));
  FieldF(&line, "%d", ArmyNo(&u));
  Field(&line, nuke ? "nuke" : "tactical");
  FieldF(&line, "%.1f %.1f", target.x, target.z);
  Add(kLaunched, u.id, std::move(line));
}

}  // namespace moho
