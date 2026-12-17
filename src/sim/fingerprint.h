// The per-beat fingerprint (MOHO64_FINGERPRINT=<file>): one text line per beat with a hash of the simulation's
// state after that beat and one hash per part of it, so that two copies of one game can be compared beat by beat
// (tools/twocopies.py, docs/two-copies.md). Multiplayer in this game is lockstep: every player's machine runs the
// whole simulation from the same orders, so two copies fed the same orders must stay identical on every beat;
// whatever depends on the copy itself (an address, a hash of one, memory never written, the clock, a thread's
// timing, the order a folder lists its files in) breaks that, and the first beat whose line differs names it.
//
// It only reads the state, and nothing reads it back: on or off, every result of the simulation is the same. Off
// (the default) it costs one test of a null pointer per beat in the host; on, about 1 ms a beat in the 13 test
// replays and 5 ms in an eight-army game on a map with 34,000 props (the props are most of it).
//
// The file (text, one line per beat; with a peer, flushed every beat):
//   # moho64 fingerprint 1 seed <seed> armies <n>
//   <beat> <tick> <total> <part>=<hash> <part>=<hash> ...
//   # end <beats>                      (the run ended normally)
//   # differs <beat>                   (the peer's line of that beat differs: see below)
// <beat> counts every beat the host ran, paused ones included (0 = right after Start); <tick> is the game tick.
// Hashes are 64-bit, in hex. Floats are hashed by their bits; every part is hashed in entity-id order (or, where
// there is no id, in an order the simulation itself keeps: creation, army index), never in a container's or an
// address's order. The parts:
//   rng      the sim's random stream: the session seed and the number of draws (the stream is MT19937 seeded once
//            and every draw goes through Sim::NextUInt32, so the two give its whole state)
//   sim      the sim's own: the path searches waiting their turn (unit ids, in order), the next command id, the
//            command source, the pause, the playable rect, the numbers of live commands (not the focus army: in a
//            multiplayer game each player's copy looks through its own)
//   lua      (last, and not a hash) <KB>:<KB>:<serial>: the sim state's Lua heap and its collector threshold
//            (lua_getgccount / lua_getgcthreshold) and the serial its next table, userdata, function or thread
//            takes (lua_getnextserial: how many it has made). Kept out of <total> and of the peer check: copies
//            that look through different armies make different Sync tables, and a log line may land in one
//            copy only, so these may differ between two copies whose games do not (docs/two-copies.md)
//   a<N>     army N (1-based): its economy, statistics, unit cap and count, alliances, platoons and squads
//   u<N>     army N's units: id, blueprint, position, orientation, health, build fraction, layer, states, flags,
//            motion velocity, command queue and rally queue, weapons' targets and clocks, economy figures, recon
//   proj     projectiles: id, blueprint, army, position, orientation, velocity, target, damage, expiry, bounces
//   props    props: id, blueprint, position, orientation, health, build (reclaim) fraction
//   ents     every other entity (shields, beams, blips, the scripts' own): id, kind, position, orientation, health
// <total> hashes every part's hash (lua's is not one).
//
// Two copies running at once can check each other as they go (MOHO64_FINGERPRINT_PEER=<the other copy's file>):
// after writing its own line, a copy waits for the peer's line of the same beat (up to
// MOHO64_FINGERPRINT_WAIT seconds, default 600, of the peer writing nothing) and compares the two. At the first
// beat they differ, both copies write the full state of that beat beside their file (<file>.detail: one line per
// army, unit, projectile, prop and entity, floats with 9 digits, which give a float's exact value) and stop. A
// peer that has ended (# end) is not waited for. MOHO64_FINGERPRINT_DETAIL=<beat>[,<beat>...] writes the same
// listing at the beats named, to <file>.detail.<beat> (one copy alone, e.g. a divergence that repeats from run to
// run).
#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace moho {

class RecordFile;
class Sim;
class Prop;

class Fingerprint {
 public:
  // From the environment (see above); nullptr when MOHO64_FINGERPRINT is not set. The file is MOHO64_FINGERPRINT
  // + suffix (moho64 --together: ".2" for its second copy).
  static std::unique_ptr<Fingerprint> FromEnvironment(const std::string& suffix = std::string());
  ~Fingerprint();
  // The state after beat `beat` (0: after Start). False: the peer's line of this beat differs (the detail is
  // written; the host should stop).
  bool Beat(const Sim& sim, uint32_t beat);
  // The run ended after `beats` beats.
  void End(uint32_t beats);
  // The line Beat writes for the state after beat `beat`, made without a Fingerprint (no MOHO64_FINGERPRINT needed;
  // the props are sorted afresh, so a call costs a little more than Beat's): sim/lockstep.h LockstepDigest.
  static std::string StateLine(const Sim& sim, uint32_t beat);
  // The full listing of the state after beat `beat` (armies, units, projectiles, props, ...) written to `path`, headed
  // by `why`: what MOHO64_FINGERPRINT_DETAIL writes; also for a network game's desync (ui request 51).
  static void WriteDetail(const Sim& sim, uint32_t beat, const std::string& path, const char* why);

 private:
  std::string Line(const Sim& sim, uint32_t beat) const;
  // The props in id order, sorted again only when the props list no longer holds the same entities in the same order
  // (handles are never given out twice).
  const std::vector<const Prop*>& PropsById(const Sim& sim) const;
  bool PeerLine(uint32_t beat, std::string* line);  // false: the peer ended or went silent
  FILE* out_ = nullptr;
  std::string path_;
  bool headerDone_ = false;
  FILE* peer_ = nullptr;
  std::string peerPath_;
  std::string peerBuf_;  // what was read of the peer's file past its last whole line
  bool peerGone_ = false;
  double waitSeconds_ = 600;
  std::set<uint32_t> detailBeats_;
  uint32_t beats_ = 0;
  double hashSeconds_ = 0;
  mutable double lapSeconds_[7] = {};  // (End's line: the hashing's seconds by stretch, [6] the props' order)
  mutable std::vector<uint32_t> propHandles_;  // (PropsById: the props list's handles when it last sorted)
  mutable std::vector<const Prop*> propsById_;
};

// The game's own fingerprint: the light form, for a game that is PLAYED (the debugger's step A, Chris 2026-11-28:
// every report says by itself whether its record replays to the same game). The full form above hashes every prop
// on every beat (1.7 ms a beat in an AI duel on Seton's Clutch Remastered, 95 % of it the map's 11,748 props); this
// one is made to stay on:
//   - a total every `every`-th game tick (2: a fault is still placed within a fifth of a second), by the game's tick
//     and not the host's beat: a paused beat changes nothing and writes nothing, so a replay, which pauses elsewhere
//     or nowhere, has the same ticks; over the same parts as the full form's, but
//   - of the props only one slice in `propSlices` each total (by their place in the sim's own list, which two copies
//     of one game share; what can change of a prop, not its blueprint's name): a prop that differs is seen within
//     propSlices totals; what a differing prop DOES (reclaim, a blocked square) shows in the units and the economy
//     at once;
//   - units, projectiles and the other entities are summed, not chained (each one's own hash added up), so nothing
//     is sorted, and the units are hashed on the sim's worker pool;
//   - an army's economy and counts in every total, its whole (statistics, platoons) in every 5th; the other
//     entities (shields, beams, radar contacts: thousands in a large game) by slices too, a 32nd of their handles'
//     range in each total, their number in every one (all of them at once was a call of 1 to 5 ms in a late
//     eight-army game: form 1 did that in every 4th total);
//   - the parts' hashes only every `partsEvery` ticks, and per army 64 sums of its units' hashes by unit id
//     (id % 64) every `bucketsEvery` ticks: when a replay parts, the next of each names the parts and the few units.
// It only reads the state, as the full form: on or off, every result of the simulation is the same.
//
// The file (binary, little-endian), given once a second of game time to a thread that writes it (core/record_file.h),
// so that a crash leaves all but the last second and what a busy drive had not taken yet:
//   "M64GFP2" and a zero byte, u32 seed, u32 armies, u32 every, u32 partsEvery, u32 bucketsEvery, u32 propSlices,
//   u32 n and n bytes: the build's stamp (form 1, "M64GFP1", had no stamp; a compare reads both)
//   'T' u32 tick, u64 total
//   'P' u32 tick, u32 n, n x u64        (rng, sim, a1..aN, u0..uN, proj, props, ents: PartName)
//   'B' u32 tick, u32 n, n x 64 x u32   (armies 0..N: the unit sums' low halves)
//   'E' u32 tick                        (the game ended in order)
// About 0.5 MB an hour for the totals and about as much again for parts and sums at the defaults (8 armies).
//
// A replay of the same game compares as it plays (Compare): the first tick whose total differs, then the parts and
// the unit candidates from the file's next 'P' and 'B'. MOHO64_GAMEPRINT=<file> / MOHO64_GAMEPRINT_COMPARE=<file>
// switch it on in moho64 itself (FromEnvironment; MOHO64_GAMEPRINT_EVERY / _PARTS / _BUCKETS / _SLICES the knobs).
class GameFingerprint {
 public:
  struct Options {
    uint32_t every = 2;          // the total every Nth game tick (1: every tick; the coarser forms: 5, 10)
    uint32_t partsEvery = 10;    // the parts' hashes every Nth tick (made a multiple of `every`)
    uint32_t bucketsEvery = 50;  // the units' sums every Nth tick (made a multiple of `every`)
    uint32_t propSlices = 64;    // a 1/Nth of the props in each total (1: all of them, every time)
  };
  struct Verdict {
    enum class Kind { None, Same, Parts } kind = Kind::None;  // (None: nothing compared, e.g. the file has no such ticks)
    uint32_t ticksCompared = 0;        // totals that were compared
    uint32_t tick = 0;                 // Parts: the first tick whose total differs (the fault lies within `every` before it)
    uint32_t every = 1;
    std::vector<std::string> parts;    // Parts: the parts that differ at the file's next 'P' (empty: the file ended first)
    uint32_t partsTick = 0;
    std::vector<uint32_t> units;       // Parts: units in the sums that differ at the file's next 'B' (at most 64 named)
    uint32_t unitsTick = 0;
    uint32_t unitsInAll = 0;           // how many units those sums hold (units.size() when all are named)
    std::string Text() const;          // one line for a log, a box or a README
  };
  // Writes `path` while a game is played. nullptr: the file cannot be opened.
  static std::unique_ptr<GameFingerprint> Write(const std::string& path, const Options& o);
  // Compares a replay with the file a played game wrote (its options are the file's). nullptr: no such file, or
  // not one of these.
  static std::unique_ptr<GameFingerprint> Compare(const std::string& path);
  // MOHO64_GAMEPRINT / MOHO64_GAMEPRINT_COMPARE (+ suffix); nullptr when neither is set.
  static std::unique_ptr<GameFingerprint> FromEnvironment(const std::string& suffix = std::string());
  ~GameFingerprint();
  // After Start and after every beat, on the sim's thread or with the sim at rest (it uses the sim's worker pool: never
  // while a beat runs). A beat that did not advance the game's tick does nothing. A compared replay may start again
  // from an earlier tick with the same object: the file is gone through again (a parting found before stays).
  // A file cut short (a crash's) is compared as far as it goes; the ticks after it are not counted.
  void Beat(const Sim& sim);
  // The game (or the replay) ended in order: the file's end mark; the log's line with the cost and the verdict.
  void End(const Sim& sim);
  const Verdict& verdict() const { return verdict_; }
  // What was made so far is written after this (else once a second of game time); with no Beat running: before a report takes the file
  // in the middle of a game.
  void Flush();
  // (Compare) What the file says of itself: the build that wrote it (core/build_stamp.h; empty for form 1), the
  // game's seed and armies, its `every`, how many totals it holds and its last total's tick, and whether it has its
  // end mark (a game that ended in order) and at which tick. A replay recorded by another build can part for that
  // reason alone: compare `build` with BuildStamp().
  struct File {
    int form = 0;
    std::string build;
    uint32_t seed = 0, armies = 0, every = 1, totals = 0, lastTick = 0;
    bool ended = false;
    uint32_t endTick = 0;
  };
  const File& file() const { return file_; }
  double seconds() const { return seconds_; }  // spent hashing (and comparing) so far
  double longestCall() const { return longest_; }  // the longest single Beat so far, in seconds
  uint32_t ticks() const { return ticks_; }    // totals made so far
  static std::string PartName(size_t index, size_t armies);

 private:
  GameFingerprint() = default;
  struct Made;
  struct Theirs;
  void Make(const Sim& sim, bool parts, bool buckets, Made* out) const;
  Options o_;
  std::unique_ptr<RecordFile> out_;  // (its own thread: a busy drive does not hold the beat)
  std::string given_;               // made and not yet given to it: once every ten ticks, and at Flush and End
  void Give();
  bool comparing_ = false;
  bool started_ = false;
  bool headerDone_ = false;
  int form_ = 2;              // (the file's form: 2 is written, 1 or 2 compared)
  double longest_ = 0;        // (End's line: the longest single call and its tick)
  uint32_t longestTick_ = 0;
  File file_;
  uint32_t lastTick_ = 0;
  uint32_t ticks_ = 0;
  double seconds_ = 0;
  uint32_t armies_ = 0;
  std::shared_ptr<Theirs> theirs_;  // (Compare) the file, by tick
  Verdict verdict_;
  bool wantParts_ = false, wantUnits_ = false;
  mutable double lap_[5] = {};  // (End's line: seconds in rng + sim + armies, units, projectiles, props, other entities)
};

}  // namespace moho
