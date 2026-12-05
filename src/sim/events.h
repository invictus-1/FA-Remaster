// The game's list of what happened (the debugger's step D, Chris 2026-11-28): the simulation writes its events as
// data into a small side file beside the replay as they happen, so that a report carries the list without a second
// play, and the interface shows it as a list one can search and click on the replay's timeline. Orders are not
// events here: the replay itself holds every order.
//
// It only reads the state, as the fingerprints do (sim/fingerprint.h): the sim holds one pointer to the list
// (Sim::events, set by Attach), and at each native place where a fact comes into being one line
// `if (sim.events) sim.events->...(...)` hands over what the code there already has. No Lua is called, no field of
// the sim is written, no random number is drawn: on or off, every result of the simulation is the same. Off (the
// default) it costs one test of a null pointer at each of those places.
//
// The file (text, UTF-8, one event a line, tab-separated; flushed once a second of game time):
//   # moho64 events 1<TAB><build stamp (core/build_stamp.h)><TAB>seed <n><TAB>armies <n>
//   <tick><TAB><kind><TAB><field><TAB><field>...
//   # end <tick>                       (the game ended in order)
// <tick> is the game tick (Sim::tick()) after the beat the event happened in (0: the setup, before the first beat).
// Ids in hex with 0x as the logs write them, numbers plain, positions as "x z" with one decimal, armies 1-based as
// Lua counts them (0: none). Within one tick the lines are in a fixed order, by kind in the order below, then by the
// first id, then by the line's text, so that two runs of one game write the same bytes whatever the worker threads
// did (but for long_beat, which is the clock's).
//   made      unit id, blueprint, army, builder id (0x0 none), "x z"   a unit comes into being (Sim::CreateUnit's end:
//             also a transferred unit's new body, builder none, and an upgrade, whose builder is the old unit)
//   done      unit id, blueprint, army                                 its construction finished (Materialize: the
//             fraction reached 1, right before OnStopBeingBuilt; a unit made complete has no done)
//   lost      unit id, blueprint, army, killer id, killer blueprint, killer army, "x z", built fraction (two decimals),
//             "killed" or "destroyed"
//             the unit was killed (KillUnit, Entity::dead set: the killer is the instigator the kill was given, 0x0,
//             "-" and 0 when none; a self-destruct is a kill without one) or destroyed without a kill
//             (Sim::ProcessDestroyQueue: an upgrade's old body, a reclaimed or cancelled construction, a script's
//             Destroy; killer none). A unit given to another army has no lost: its given stands for it
//   given     old unit id, new unit id, blueprint, from army, to army   a unit changed army (TransferUnit; the new
//             body has its own made line)
//   army_out  army, its name                                           the army is out of the game (the scripts'
//             SetArmyOutOfGame, the first time for that army)
//   launched  unit id, blueprint, army, "nuke" or "tactical", "x z"    a Nuke or Tactical order fires its missile
//             (the fire-at task asks its weapon to fire, CUnitFireAtTask state 2); "x z" the order's target
//   long_beat ms (one decimal), then up to three "stage ms"            a beat took kLongBeatMs or more (as the
//             host measured it), with its longest stages that took a tenth of it or more, longest first (the
//             profiler's stage names: threads = the scripts' threads, entitypass, navigators+paths, weapons, ...)
//   warning   "error" or "warning", the count so far, the message's kind   a kind of warning or error came for the
//             first time (core/log.h LogTallyEntries; Write switches the count on with LogTallyKeep), the setup's
//             at tick 0
//   note      kind, text                                               the host's own (Note: e.g. "parting", the
//             game fingerprint's verdict when a compared replay parts)
//   end       (none)                                                   End, before the # end line
// A field never holds a tab or a line break (they are written as spaces).
#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace moho {

class Sim;
class Army;
class Entity;
class Unit;
struct Vec3;

class GameEvents {
 public:
  static constexpr double kLongBeatMs = 50.0;  // a beat this long or longer is a long_beat
  // Writes `path` while a game is played or replayed. nullptr: the file cannot be opened.
  static std::unique_ptr<GameEvents> Write(const std::string& path);
  // MOHO64_EVENTS=<file> (+ suffix: moho64 --together's ".2"); nullptr when it is not set.
  static std::unique_ptr<GameEvents> FromEnvironment(const std::string& suffix = std::string());
  ~GameEvents();
  // The sim starts noting its events into this list (Sim::events = this). Before Start (the setup's units are then
  // listed at tick 0) or right after.
  void Attach(Sim& sim);
  // After Start and after every beat, on the sim's thread: the events noted since the last call, sorted, written
  // at the sim's tick now. beatMs: how long the beat took as the host measured it, a long_beat at kLongBeatMs or
  // more; 0 when there is no beat to time or the host did not time it (the call right after Start, a paused beat;
  // moho64 times its beats only when the list is written): then no long_beat, whatever the beat took.
  void Beat(const Sim& sim, double beatMs);
  // An event of the host's own, written with the next Beat (or End) in the tick it names.
  void Note(uint32_t tick, const char* kind, const std::string& text);
  // What was written so far is on disk after this (else once a second of game time).
  void Flush();
  // The game ended in order: what is left, the end event and the end line; the sim's pointer let go.
  void End(const Sim& sim);

  // What the file holds, for the interface: one per event line, in the file's order. A file cut short (a crash's)
  // is read up to its last whole line. build: the stamp of the build that wrote it. False: no such file, or not one
  // of these.
  struct Event {
    uint32_t tick = 0;
    std::string kind;
    std::vector<std::string> fields;
  };
  static bool Read(const std::string& path, std::vector<Event>* out, std::string* build = nullptr);

  // The sim's own (through Sim::events; each copies what it is handed, at once: a dead unit's fields are gone later).
  void UnitMade(const Unit& u, const Unit* builder);  // Sim::CreateUnit's end
  void UnitDone(const Unit& u);                        // Materialize: construction finished
  void UnitLost(const Unit& u, const Entity* killer, bool killed);  // KillUnit (killed; killer: its instigator),
                                                                    // ProcessDestroyQueue (destroyed, no killer)
  void UnitGiven(const Unit& from, const Unit& to);   // TransferUnit
  void ArmyOut(const Army& a);                         // SetArmyOutOfGame
  void Launched(const Unit& u, bool nuke, const Vec3& target);  // the fire-at task's launch

 private:
  GameEvents() = default;
  enum Kind : uint8_t { kMade, kDone, kLost, kGiven, kArmyOut, kLaunched, kLongBeat, kWarning, kNote, kEnd };
  struct Pending {
    uint32_t tick = 0;  // (only a Note's: the others take the tick of the Beat that writes them)
    bool hasTick = false;
    Kind kind = kMade;
    uint32_t id = 0;     // (the first id, for the order within a tick)
    std::string line;    // the fields after the kind, each with its tab in front
  };
  void Add(Kind kind, uint32_t id, std::string line);
  void WriteOut(uint32_t tick);
  void Header(const Sim& sim);
  std::mutex mutex_;  // (the hooks: every one runs on the sim's thread today; the lock keeps it so if one moves)
  std::vector<Pending> pending_;
  std::set<uint32_t> givenAway_;  // old bodies of given units, until their destroy (which then is no lost)
  std::set<std::string> warned_;  // the kinds of warning already listed
  FILE* out_ = nullptr;
  Sim* sim_ = nullptr;
  bool headerDone_ = false;
  bool ended_ = false;  // (End came: nothing more is written)
};

}  // namespace moho
