// moho64 -- milestone 1 host: mount the game data the way the original does, then run the
// rules state (blueprint loading) or compile-check every script.
//
//   moho64 --init <init.lua> [--drive c=/host/dir] [--folder NAME=path] [--mods uids.txt] [--our-mods folder[;folder]]...
//          [--log out.log] [--check-lua] [--rules] [--quiet]
//          [--sim <replay> | --session <game configuration .lua> [--seed N]] [--ticks N] [--view] [--orders file] [--sim-lua file]
//          [--twice | --together [--together-lag N] [--together-threads <n|cores>]] [--focus N]
//          [--then-session <game configuration .lua>]
//          [--net host:<port> | join:<port> [--net-client N] [--net-delay N] [--net-stream-out file]]
//   moho64 --init <init.lua> [--mods uids.txt] [--maps folder] --scan-moments <replay> [--scan-out file] [--ticks N]
//          [--scan-off] [--scan-threads N] [--scan-cancel-at tick] [--scan-mount <folder> <mount point>]...
//          [--scan-skip <folder>]...
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#ifdef MOHO64_CALLGRIND
#include <valgrind/callgrind.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/build_stamp.h"
#include "core/crash.h"
#include "core/hostfs.h"
#include "core/fpenv.h"
#include "core/log.h"
#include "core/profile.h"
#include "core/trace.h"
#include "core/workers.h"
#include "core/vfs.h"
#include "net/beat_exchange_net.h"
#include "script/mount.h"
#include "script/script_state.h"
#include "sim/collision.h"
#include "sim/script_object.h"
#include "sim/army_stats.h"
#include "sim/command_stream.h"
#include "sim/command_writer.h"
#include "sim/describe.h"
#include "sim/events.h"
#include "sim/fingerprint.h"
#include "sim/view_print.h"
#include "sim/intel.h"
#include "sim/lockstep.h"
#include "sim/moments.h"
#include "sim/session.h"
#include "app/host_model.h"
#include "sim/map_check.h"
#include "sim/map_overlay.h"
#include "sim/new_map.h"
#include "sim/saved_game.h"
#include "sim/sim_view.h"
#include "core/sim_heap.h"
#include "sim/sim_snapshot.h"
#include "sim/sim.h"
#include "sim/scmap_file.h"
#include "sim/terrain.h"
#include "sim/units.h"

using namespace moho;

namespace {

// MOHO64_LAYOUT_SHIFT=<n> (tools/twocopies.py gives it to one of its two copies; docs/two-copies.md): before anything
// else, take and keep n rounds of odd-sized blocks of the heaps the engine uses: the C runtime's (malloc), new's (the
// engine's own objects: mimalloc's, src/app/new_delete.cpp, or the C runtime's in a build without it) and the Lua
// heap's (mimalloc, reached through a Lua state of its own that is never closed, so the sim state's own byte count
// and collector are not touched). Every later block then lands at another
// address than in a copy without it, so whatever goes by addresses (Lua's hash of table and userdata keys, a
// container ordered by pointer) shows as a difference between the two copies even if Windows happened to lay both
// processes out alike. Nothing the simulation computes may change with it.
void ShiftLayout(int rounds) {
  static std::vector<void*> kept;
  lua_State* L = lua_open();
  lua_newtable(L);
  int k = 0;
  for (int r = 0; r < rounds; ++r)
    for (size_t size = 1 + r; size < 4096; size += 1 + size / 8) {
      kept.push_back(std::malloc(size));
      kept.push_back(::operator new(size));
      lua_newuserdata(L, size);
      lua_rawseti(L, -2, ++k);
    }
  std::fprintf(stderr, "moho64: layout shifted by %d rounds (%zu blocks in each heap)\n", rounds, kept.size());
}

struct Options {
  std::string init;
  std::string modsFile;
  std::string logFile;
  std::map<std::string, std::string> folders;  // SHGetFolderPath answers
  bool checkLua = false;
  bool rules = false;
  bool quiet = false;
  bool crashTest = false;  // --crash-test: fault on purpose after start-up (tools/paths_test.py reads the report)
  bool crashTestLog = false;  // --crash-test-log: the same fault taken while the log's lock is held (core/log.h)
  std::string replay;   // --sim <replay>: start that session headless
  std::string session;  // --session <file>: start the session a lobby's game configuration describes
  uint32_t seed = 0;    // --seed N: that session's random seed (default: from the clock)
  bool hasSeed = false;
  std::string orders;   // --orders file: orders issued through the command writer at given ticks (testing)
  std::string stream;   // --stream file: with --session, a played game's command stream to play back
  std::vector<std::string> moreMaps;  // --maps folder: mounted at /maps beside the game's own
  bool view = false;    // --view: collect what a host reads (sync tables, armies, units) and log a summary
  int ticks = 0;        // --ticks N: run the sim this many ticks after start-up
  std::string simLua;   // --sim-lua file: a host Lua file run in the sim state after the ticks (debugging)
  std::vector<std::string> exec;  // --exec <lua>: run in a fresh rules state after mounting
  bool twice = false;   // --twice: play the session a second time in the same process (RunTimes)
  // --then-session <file>: after the --session game, a second game from this configuration in the same process (same
  // seed, file system, --ticks and --orders), as the interface plays its next game; its record and fingerprint get
  // ".then". For what one game leaves behind for the next, e.g. our own AI's scripts (src/ai/scripts.h) only in the
  // game that has it.
  std::string thenSession;
  bool together = false;  // --together: two copies of the session at once in the same process (RunTimes)
  int togetherLag = 100;  // --together-lag N: the second copy starts when the first has played N beats
  int togetherThreads = 0;  // --together-threads <n|cores>: the second copy's worker pool (0: as MOHO64_THREADS)
  // --focus N: the army the session looks through from its launch on (1-based; 0 or -1: none, an observer's view),
  // in place of the launch's own (a replay: none; a lobby game: the local player's army). Each player's copy of a
  // multiplayer game runs the simulation with its own focus army (the scripts' Sync and NoteFocusArmyChanged go by
  // it): tools/twocopies.py gives each copy its own to see whether the game stays the same.
  bool hasFocus = false;
  int focus = -1;
  // /map <name or scenario path> [/diff N] [/faction N]: a campaign operation started as the original's command
  // line starts it (FAF SinglePlayerLaunch.StartCommandLineSession -> SetupCampaignSession ->
  // LaunchSinglePlayerSession); --seed N stands in for the original's timer seed
  std::string spMap;
  int spDiff = 2;
  int spFaction = 1;
  // --scan-moments <replay>: the replay timeline's scan (sim/moments.h) run as the interface would run it, on a
  // thread of its own, its moments written as JSON lines (to --scan-out <file>, else stdout) as they come in, then
  // the fight buckets. --scan-off plays the scan's copy without looking (a check: its MOHO64_FINGERPRINT + ".scan"
  // must be the same as the looking one's), --scan-threads N its worker pool (default 1), --scan-cancel-at T sets
  // the cancel flag once the scan reports tick T (a check of the cancel); --ticks N stops it after N ticks.
  // --scan-wait N: a check of ScanArgs::beforeBeat: it sleeps 20 ms before every Nth beat (the lists must be the same).
  // MOHO64_OBSERVE=<file>, with --sim / --session: the moments of the game itself, by a MomentsObserver after each beat,
  // written as --scan-moments writes them (the two files of one replay must be the same); its cost goes to the log.
  // --scan-mount / --scan-skip: ScanArgs::mounts / skipMounts, as moho64ui fills them (its M28 variant).
  std::string scanReplay;
  std::string scanOut;
  bool scanOff = false;
  int scanThreads = 1;
  int scanCancelAt = 0;
  int scanWait = 0;
  std::vector<std::pair<std::string, std::string>> scanMounts;
  std::vector<std::string> scanSkips;
  // --our-mods <folder>: where the engine's own mods are (the repository's mods/, e.g. m28-variant), as moho64ui's
  // option of that name; without it, beside the program or one folder up (MountSessionMods). Repeatable, and each
  // may be a ';' list: a game can name mods from several such folders (the repository's mods/ and the lab's local
  // mod fixes, local_mod_fixes/, which never go into a repository), looked through in the order given.
  std::vector<std::string> ourMods;
  // --net host:<port> | join:<port>: a test of a network game (sim/lockstep.h) over the interface's transport
  // (ui/net/beat_exchange_net.h, its TCP connector on 127.0.0.1): two copies of moho64 play one --session (the same
  // file and --seed), the host as client 0, the other as client 1 (--net-client 1), each speaking for the command
  // source of its own index. Each copy's --orders are its own: they reach every copy through the lockstep instead of
  // going straight into its sim, and run --net-delay beats later (default 5: the original's net_Lag, 500 ms, at
  // normal speed); its "lua" lines still run in its own sim only (they would desync the copies), its "focus" lines
  // are its own by nature. --net-stream-out <file>: every beat's merged orders and an Advance (what --stream plays
  // back; the original's multiplayer replays hold the same: each client's part led by its SetCommandSource).
  // An --orders line "<tick> claim <source> issuegroup ..." / "... issue ..." writes that order as another command
  // source (a test: the lockstep must drop it). MOHO64_NET_CORRUPT_DIGEST=<beat>: this copy's checksum of that beat
  // is changed (a test: both copies must report the desync). MOHO64_NET_EJECT=<client>:<beat>: that client is left
  // out from that beat on (a test: its command sources are terminated).
  std::string netMode;
  uint16_t netPort = 0;
  int netClient = 0;
  int netDelay = 5;
  std::string netStreamOut;
};

// --net: one copy's side of a network game (Options::netMode).
struct NetGame {
  std::unique_ptr<net::NetBeatExchange> ex;
  std::unique_ptr<Lockstep> lockstep;
  uint8_t local = 0, peer = 1;
  uint32_t delay = 5;
  std::FILE* streamOut = nullptr;
  std::string turn, rogue;  // this turn's orders (and the --orders "claim" test's, written as another source)
  std::map<uint32_t, std::string> sentFor;  // beat -> this copy's orders sent for it (the input delay's check)
  uint32_t delayOk = 0, delayWrong = 0, desyncs = 0, corruptAt = 0;
  uint8_t ejectWho = 0;
  uint32_t ejectFrom = 0;  // (MOHO64_NET_EJECT; the transport stops sending to a client once it is ejected, so the
                           // eject is made when that beat comes)
  double waitSeconds = 0;
  ~NetGame() {
    if (streamOut) std::fclose(streamOut);
  }

  // Connects to the other copy (the host listens, the other connects). Once the connection is made the host sends a
  // message of this test's own (100) and waits for the other's first beats before sending any of its own, so that no
  // message of the game is among the events polled here, before the exchange owns the connector.
  static std::unique_ptr<NetGame> Connect(const Options& o) {
    auto g = std::make_unique<NetGame>();
    const bool host = o.netMode == "host";
    g->local = static_cast<uint8_t>(o.netClient);
    g->peer = g->local == 0 ? 1 : 0;
    g->delay = static_cast<uint32_t>(o.netDelay);
    if (!net::NetStartup()) return nullptr;
    auto conn = net::MakeConnector("TCP", host ? o.netPort : 0);
    if (!conn) {
      Logf(LogLevel::Error, "net: cannot open a TCP port");
      return nullptr;
    }
    net::Connector* raw = conn.get();
    const net::Address hostAt{0x7f000001u, o.netPort};
    int id = host ? -1 : raw->Connect(hostAt);
    bool made = false, go = host;
    const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    std::vector<net::ConnEvent> ev;
    while (!(made && go) && std::chrono::steady_clock::now() < stop) {
      ev.clear();
      raw->Poll(&ev);
      for (const auto& e : ev) {
        if (e.kind == net::ConnEvent::Made) {
          made = true;
          id = e.conn;
        } else if (e.kind == net::ConnEvent::Failed && !host) {
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
          id = raw->Connect(hostAt);  // (the host is not listening yet)
        } else if (e.kind == net::ConnEvent::Received && e.msg.type == 100) {
          go = true;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (!made || !go) {
      Logf(LogLevel::Error, "net: no connection to the other copy (port %u)", o.netPort);
      return nullptr;
    }
    g->ex = std::make_unique<net::NetBeatExchange>(std::move(conn), g->local,
                                                   std::vector<net::GameClient>{net::GameClient{g->peer, id}});
    // (client k speaks for command source k: the session's k-th human owner, sim/session.cpp)
    std::vector<LockstepClient> clients{LockstepClient{0, {0}}, LockstepClient{1, {1}}};
    g->lockstep = std::make_unique<Lockstep>(g->ex.get(), g->local, clients, g->delay);
    if (host) {
      raw->Send(id, net::Message{100, std::string()});
      while (g->ex->ReceivedBeats(g->peer) == 0 && std::chrono::steady_clock::now() < stop)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    g->lockstep->Start();
    if (!o.netStreamOut.empty() && !(g->streamOut = std::fopen(o.netStreamOut.c_str(), "wb")))
      Logf(LogLevel::Error, "net: cannot write %s", o.netStreamOut.c_str());
    if (const char* c = getenv("MOHO64_NET_CORRUPT_DIGEST")) g->corruptAt = static_cast<uint32_t>(std::atoi(c));
    // MOHO64_NET_EJECT=<client>:<beat>: that client left out from that beat on (the disconnect dialog's eject; a test
    // of the lockstep terminating its sources)
    if (const char* e = getenv("MOHO64_NET_EJECT"); e && std::strchr(e, ':')) {
      g->ejectWho = static_cast<uint8_t>(std::atoi(e));
      g->ejectFrom = static_cast<uint32_t>(std::atoi(std::strchr(e, ':') + 1));
    }
    Logf(LogLevel::Info, "net: client %d connected to client %d (%s, port %u), input delay %u beats", g->local, g->peer,
         host ? "host" : "joined", o.netPort, g->delay);
    return g;
  }

  // Before a beat: this turn's orders out, then wait for every client's batch of the beat and carry out the merge.
  bool Turn(Sim& sim, std::map<std::string, int>* unhandled) {
    const uint32_t beat = lockstep->nextBeat();
    if (ejectFrom && beat == ejectFrom) {
      ex->Eject(ejectWho, beat);
      Logf(LogLevel::Info, "net: client %d is left out from beat %u on (MOHO64_NET_EJECT)", ejectWho, beat);
    }
    if (!turn.empty()) sentFor[beat + delay] = turn;
    if (!turn.empty() || !rogue.empty()) lockstep->Queue(turn + rogue);
    turn.clear();
    rogue.clear();
    std::string merged;
    const auto t0 = std::chrono::steady_clock::now();
    while (!lockstep->Ready(&merged)) {
      if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(120) || !ex->LostClients().empty()) {
        Logf(LogLevel::Error, "net: beat %u: the other copy's batch never came%s", beat,
             ex->LostClients().empty() ? "" : " (its connection is lost)");
        return false;
      }
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    waitSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (auto it = sentFor.find(beat); it != sentFor.end()) {
      if (merged.find(it->second) != std::string::npos) {
        ++delayOk;
      } else {
        ++delayWrong;
        Logf(LogLevel::Error, "net: beat %u: the orders queued %u beats before are not in its merge", beat, delay);
      }
      sentFor.erase(it);
    }
    if (streamOut) {
      const std::string adv = CommandWriter::AdvanceMessage(1);
      std::fwrite(merged.data(), 1, merged.size(), streamOut);
      std::fwrite(adv.data(), 1, adv.size(), streamOut);
    }
    if (!merged.empty() && !ApplyCommands(sim, merged, unhandled))
      Logf(LogLevel::Error, "net: beat %u: a merged message was malformed", beat);
    return true;
  }

  // After the beat (paused ones too): the checksum every 50 beats, and the peers' compared.
  void After(const Sim& sim, uint32_t beat) {
    std::string digest;
    if (beat % kLockstepChecksumPeriod == 0) {
      digest = LockstepDigest(sim, beat);
      if (beat == corruptAt) {
        digest[0] = static_cast<char>(digest[0] ^ 0x5a);
        Logf(LogLevel::Info, "net: beat %u: our digest is changed on purpose (MOHO64_NET_CORRUPT_DIGEST)", beat);
      }
    }
    lockstep->AfterBeat(digest);
    for (const LockstepDesync& d : lockstep->desyncs()) {
      ++desyncs;
      Logf(LogLevel::Warning, "net: desync: beat %u, client %d's checksum differs from ours", d.beat, d.client);
    }
    lockstep->desyncs().clear();
  }

  // The end: what is still queued for the other copy goes out (Send only queues, the connector's Poll writes), and a
  // summary.
  void End(uint32_t beats) {
    for (int i = 0; i < 300; ++i) {
      ex->ReceivedBeats(peer);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Logf(LogLevel::Info, "net: client %d: %u beats, %u messages rejected, input delay checks %u ok %u wrong, %u desync "
         "report(s), %.2f s waiting for the other copy", local, beats, lockstep->rejected(), delayOk, delayWrong,
         desyncs, waitSeconds);
  }
};

// The game's file system as main mounts it (--together mounts a second one for its second copy).
bool MountGame(const Options& o, Vfs& vfs, std::vector<std::string>* hookDirs) {
  MOHO_ZONE("load: mount the game's files");
  // The game's preferences file (sim/session.h kGamePrefsPath): this run's own, held in memory and mounted before
  // the init file mounts the original's preferences folder at /preferences, so the rules never read the
  // original's Game.prefs (in the lab: the PreGameData of the last game played in FAF); the folder's other files
  // stay visible. No map folder until a session sets its own (RunTimes).
  vfs.MountMemoryFile(kGamePrefsPath, PreGameDataPrefs(""));
  if (!MountFromInitFile(o.init, o.folders, vfs, *hookDirs)) return false;
  // --maps <folder> (may be given more than once): more map folders beside the game's own at /maps, as the
  // interface host has it (a game played there on such a map can then be played back here)
  for (const std::string& folder : o.moreMaps)
    if (!vfs.Mount(folder, "/maps")) Logf(LogLevel::Warning, "moho64: --maps %s: no such folder", folder.c_str());
  return true;
}

// Whether two files hold the same bytes; *at: the first byte they differ at (or the shorter one's length), *line: its
// line (0-based; a fingerprint's line N is beat N).
bool SameBytes(const std::string& a, const std::string& b, long long* at, long long* line) {
  std::FILE* fa = std::fopen(a.c_str(), "rb");
  std::FILE* fb = std::fopen(b.c_str(), "rb");
  bool same = fa && fb;
  long long n = 0;
  *line = 0;
  std::vector<char> ba(1 << 20), bb(1 << 20);
  while (same) {
    const size_t ra = std::fread(ba.data(), 1, ba.size(), fa), rb = std::fread(bb.data(), 1, bb.size(), fb);
    const size_t m = std::min(ra, rb);
    size_t i = 0;
    while (i < m && ba[i] == bb[i]) {
      if (ba[i] == '\n') ++*line;
      ++i;
    }
    n += static_cast<long long>(i);
    if (i < m || ra != rb) same = false;
    else if (ra == 0) break;
  }
  if (fa) std::fclose(fa);
  if (fb) std::fclose(fb);
  *at = n;
  return same;
}

// Compile every .lua file the game can see; report failures.
int CheckLua(Vfs& vfs) {
  ScriptState st(ScriptState::Kind::Rules, &vfs);
  lua_State* L = st.L();
  auto files = vfs.FindFiles("/", "*.lua");
  auto bps = vfs.FindFiles("/", "*.bp");
  files.insert(files.end(), bps.begin(), bps.end());
  int bad = 0;
  for (const auto& f : files) {
    auto src = vfs.ReadFile(f);
    if (!src) continue;
    if (luaL_loadbuffer(L, src->data(), src->size(), vfs.ChunkName(f).c_str()) != 0) {
      ++bad;
      Logf(LogLevel::Warning, "compile error: %s", lua_tostring(L, -1));
    }
    lua_settop(L, 0);
  }
  Logf(LogLevel::Info, "check-lua: %zu files, %d failed to compile", files.size(), bad);
  return bad;
}

int RunRules(Vfs& vfs, const std::vector<std::string>& hookDirs, const std::vector<std::string>& uids) {
  ScriptState st(ScriptState::Kind::Rules, &vfs);
  st.SetHookDirs(hookDirs);
  std::map<std::string, int> counts;
  st.onRegisterBlueprint = [&](lua_State*, const char* kind) { counts[kind]++; };
  SetActiveMods(st, uids);
  bool ok = st.DoScript("/lua/ruleinit.lua");
  std::string summary;
  for (auto& [k, v] : counts) summary += " " + k + "=" + std::to_string(v);
  Logf(LogLevel::Info, "moho64: rules state %s; registered:%s", ok ? "ok" : "FAILED", summary.c_str());
  return ok ? 0 : 1;
}

// --view: what a host that shows the game would have read (sim/sim_view.h, Sim::TakeSync), as log lines.
void LogView(Sim& sim, size_t syncBeats, size_t syncBytes, const std::string& lastSync) {
  Logf(LogLevel::Info, "view: %zu sync tables, %zu bytes in all, the last %zu bytes", syncBeats, syncBytes, lastSync.size());
  {  // factories and their rally queues, as UnitStateView has them at the end of the run
    std::vector<UnitView> units;
    UnitViews(sim, &units);
    size_t factories = 0, withRally = 0;
    std::string sample;
    for (const UnitView& uv : units) {
      UnitStateView s;
      if (!UnitStateOf(sim, uv.id, &s) || !s.hasFactoryQueue) continue;
      ++factories;
      if (s.factoryQueue.empty()) continue;
      ++withRally;
      if (sample.empty()) {
        const CommandView& last = s.factoryQueue.back();
        char b[300];
        std::snprintf(b, sizeof b, "unit %#x %s at %.1f %.1f %.1f: rally queue of %zu, the last type %d at %.1f %.1f %.1f; own queue %zu",
                      uv.id, uv.blueprint.c_str(), uv.position[0], uv.position[1], uv.position[2], s.factoryQueue.size(),
                      last.type, last.position[0], last.position[1], last.position[2], s.queue.size());
        sample = b;
      }
    }
    Logf(LogLevel::Info, "view: %zu units keep a rally queue, %zu of them with something in it", factories, withRally);
    if (!sample.empty()) Logf(LogLevel::Info, "view: %s", sample.c_str());
    std::vector<UnitHiddenBones> hidden;
    HiddenBones(sim, &hidden);
    size_t hiddenBones = 0;
    for (const UnitHiddenBones& h : hidden) hiddenBones += h.bones.size();
    Logf(LogLevel::Info, "view: %zu of %zu units have hidden bones, %zu in all", hidden.size(), units.size(), hiddenBones);
    if (!hidden.empty()) {
      const UnitHiddenBones& h = hidden.front();
      std::string list, bp;
      for (size_t i = 0; i < h.bones.size() && i < 12; ++i) list += " " + std::to_string(h.bones[i]);
      for (const UnitView& uv : units)
        if (uv.id == h.id) bp = uv.blueprint;
      Logf(LogLevel::Info, "view: unit %#x %s hides %zu bones:%s%s", h.id, bp.c_str(), h.bones.size(), list.c_str(),
           h.bones.size() > 12 ? " ..." : "");
    }
  }
  if (!lastSync.empty()) {
    ScriptState st(ScriptState::Kind::User, nullptr);
    lua_State* L = st.L();
    std::string keys;
    if (PushSerializedLua(L, lastSync) && lua_istable(L, -1)) {
      lua_pushnil(L);
      while (lua_next(L, -2)) {
        if (lua_type(L, -2) == LUA_TSTRING) keys += std::string(" ") + lua_tostring(L, -2);
        lua_pop(L, 1);
      }
      Logf(LogLevel::Info, "view: the last sync table's keys:%s", keys.c_str());
    } else {
      Logf(LogLevel::Error, "view: the last sync table does not read back");
    }
  }
  Logf(LogLevel::Info, "view: scenario info %zu bytes, tick %u", sim.sessionScenario.size(), sim.tick());
  for (const ArmyView& a : ArmyViews(sim)) {
    EconomyTotals e = EconomyTotalsOf(sim, a.index);
    Logf(LogLevel::Info,
         "view: army %d %s \"%s\" faction %d%s%s colours %d/%d rgb %d,%d,%d; mass %.1f of %.0f (+%.2f -%.2f), "
         "energy %.1f of %.0f (+%.2f -%.2f)",
         a.index, a.name.c_str(), a.nickname.c_str(), a.faction, a.human ? " human" : "", a.civilian ? " civilian" : "",
         a.armyColor, a.playerColor, a.rgb[0], a.rgb[1], a.rgb[2], e.stored[1], e.maxStorage[1], e.income[1],
         e.lastUseActual[1], e.stored[0], e.maxStorage[0], e.income[0], e.lastUseActual[0]);
    Logf(LogLevel::Info, "view: army %d start %.1f %.1f no-rush %d beats radius %.1f offset %.1f %.1f", a.index, a.start[0],
         a.start[1], a.noRushTicks, a.noRushRadius, a.noRushOffset[0], a.noRushOffset[1]);
  }
  std::vector<UnitView> units;
  UnitViews(sim, &units);
  Logf(LogLevel::Info, "view: %zu units", units.size());
  for (size_t i = 0; i < units.size() && i < 8; ++i) {
    const UnitView& u = units[i];
    Logf(LogLevel::Info, "view: unit %#x %s army %d at %.1f %.1f %.1f health %.0f/%.0f built %.2f queue %d%s%s", u.id,
         u.blueprint.c_str(), u.army, u.position[0], u.position[1], u.position[2], u.health, u.maxHealth,
         u.fractionComplete, u.queueLength, u.selectable ? "" : " unselectable", u.dead ? " dead" : "");
    Logf(LogLevel::Info, "view: unit %#x intel %#x %#x %#x %#x %#x %#x %#x %#x", u.id, u.intel[0], u.intel[1], u.intel[2],
         u.intel[3], u.intel[4], u.intel[5], u.intel[6], u.intel[7]);
  }
  {  // the units' weapons (ui request 37): how many, the shared category sets, and two armed units' weapons
    auto t0 = std::chrono::steady_clock::now();
    std::vector<UnitView> again;
    UnitViews(sim, &again);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    size_t weapons = 0, armed = 0;
    std::map<int, std::string> idOf;  // category index -> a blueprint id, of the units here
    for (const UnitView& u : again) {
      weapons += u.weapons.size();
      armed += !u.weapons.empty();
      idOf.emplace(u.categoryIndex, u.blueprint);
    }
    std::vector<std::vector<uint64_t>> sets;
    CategorySets(sim, 0, &sets);
    Logf(LogLevel::Info, "view: %zu of %zu units carry %zu weapons; %zu category sets; UnitViews took %.3f ms", armed,
         again.size(), weapons, sets.size(), ms);
    for (size_t s = 0; s < sets.size() && s < 10; ++s) {
      size_t members = 0;
      std::string here;
      for (size_t w = 0; w < sets[s].size(); ++w)
        for (int b = 0; b < 64; ++b)
          if ((sets[s][w] >> b) & 1) {
            ++members;
            const int idx = static_cast<int>(w * 64 + b);
            auto it = idOf.find(idx);
            if (it != idOf.end() && here.size() < 60 && CategorySetHas(sim, static_cast<int>(s), idx)) here += " " + it->second;
          }
      Logf(LogLevel::Info, "view: category set %zu: %zu blueprints; of the units here:%s", s, members, here.c_str());
    }
    int shownArmed = 0;
    for (const UnitView& u : again) {
      if (u.weapons.empty() || shownArmed >= 2) continue;
      ++shownArmed;
      std::string list;
      for (const WeaponView& w : u.weapons) {
        char b[120];
        std::snprintf(b, sizeof b, " [layers %#x radius %g..%g disallow %d onlyAllow %d]", w.layerCaps, w.minRadius,
                      w.maxRadius, w.disallow, w.onlyAllow);
        list += b;
      }
      Logf(LogLevel::Info, "view: unit %#x %s category %d layer %d%s: %zu weapons%s", u.id, u.blueprint.c_str(),
           u.categoryIndex, u.layer, u.autoSurfaceMode ? " autosurface" : "", u.weapons.size(), list.c_str());
    }
  }
  // the panels' state of the first three units that have orders, and each army's build restrictions
  int shown = 0;
  for (const UnitView& u : units) {
    if (!u.queueLength || shown >= 3) continue;
    UnitStateView s;
    if (!UnitStateOf(sim, u.id, &s)) continue;
    ++shown;
    std::string q;
    for (const CommandView& c : s.queue) {
      char b[160];
      std::snprintf(b, sizeof b, " [%#x type %d%s%s%s x%d]", c.id, c.type, c.hasPosition ? " pos" : "",
                    c.entity != 0xffffffff ? " entity" : "", c.blueprint.empty() ? "" : (" " + c.blueprint).c_str(), c.count);
      q += b;
    }
    Logf(LogLevel::Info,
         "view: state %#x focus %#x guarded %#x creator %#x fire %d bits %#x%s%s%s%s caps %#x toggles %#x shield %.2f fuel %.2f "
         "silo %d/%d E +%.1f -%.1f M +%.2f -%.2f build rate %.1f queue%s",
         s.id, s.focus, s.guarded, s.creator, s.fireState, s.scriptBits, s.paused ? " paused" : "", s.repeatQueue ? " repeat" : "",
         s.autoMode ? " auto" : "", s.autoSurfaceMode ? " autosurface" : "", s.commandCaps, s.toggleCaps, s.shieldRatio,
         s.fuelRatio, s.tacticalSiloCount, s.nukeSiloCount, s.produced[0], s.consumed[0], s.produced[1], s.consumed[1],
         s.buildRate, q.c_str());
  }
  {  // the units' own names, and what their weapons aim at
    std::vector<std::pair<uint32_t, std::string>> named;
    NamedUnits(sim, &named);
    size_t same = 0, aiming = 0, shownAims = 0;
    std::string list;
    for (const auto& [id, name] : named) {
      UnitStateView s;
      same += UnitStateOf(sim, id, &s) && s.customName == name;
      if (list.size() < 300) list += " '" + name + "'";
    }
    for (const UnitView& u : units) {
      UnitStateView s;
      if (!UnitStateOf(sim, u.id, &s) || s.weaponTarget == 0xffffffff) continue;
      ++aiming;
      const auto t = std::find_if(units.begin(), units.end(), [&](const UnitView& o) { return o.id == s.weaponTarget; });
      if (shownAims++ < 6)
        Logf(LogLevel::Info, "view: %#x %s of army %d aims at %#x %s of army %d", u.id, u.blueprint.c_str(), u.army, s.weaponTarget,
             t == units.end() ? "(gone)" : t->blueprint.c_str(), t == units.end() ? 0 : t->army);
    }
    Logf(LogLevel::Info, "view: %zu units have a name (%zu the same in their state):%s; %zu aim at a unit", named.size(), same, list.c_str(), aiming);
  }
  {  // the scripts' statistics a unit's panel reads (UnitStateView::stats): the first units with veterancy
    int vetShown = 0;
    size_t withStats = 0;
    for (const UnitView& u : units) {
      UnitStateView s;
      if (!UnitStateOf(sim, u.id, &s) || s.stats.empty()) continue;
      ++withStats;
      bool vet = false;
      std::string list;
      for (const auto& [name, value] : s.stats) {
        char b[96];
        std::snprintf(b, sizeof b, " %s=%g", name.c_str(), value);
        list += b;
        vet |= (name == "VetLevel" || name == "VetExperience") && value > 0;
      }
      if (vet && vetShown++ < 5) Logf(LogLevel::Info, "view: stats %#x %s:%s", u.id, u.blueprint.c_str(), list.c_str());
    }
    Logf(LogLevel::Info, "view: %zu units keep script statistics, %d with veterancy", withStats, vetShown);
  }
  for (const ArmyView& a : ArmyViews(sim)) {
    const std::vector<std::string> r = RestrictedBlueprints(sim, a.index);
    if (!r.empty()) Logf(LogLevel::Info, "view: army %d may not build %zu blueprints (first %s)", a.index, r.size(), r.front().c_str());
  }
  {  // a unit's own build restrictions (a commander before its upgrades, a factory before its own)
    size_t with = 0;
    std::string sample;
    for (const UnitView& u : units) {
      const std::vector<std::string> r = UnitRestrictedBlueprints(sim, u.id);
      if (r.empty()) continue;
      if (++with <= 3) {
        char buf[200];
        std::snprintf(buf, sizeof buf, " unit %#x %s: %zu (first %s, may build it %d)", u.id, u.blueprint.c_str(), r.size(),
                      r.front().c_str(), UnitMayBuild(sim, u.id, r.front()) ? 1 : 0);
        sample += buf;
      }
    }
    Logf(LogLevel::Info, "view: %zu units have build restrictions of their own;%s", with, sample.c_str());
  }
  {  // what each army knows of the others' units
    std::vector<UnitView> uv;
    UnitViews(sim, &uv);
    for (const ArmyView& a : ArmyViews(sim)) {
      size_t others = 0, held = 0, seen = 0, radar = 0;
      for (const UnitView& u : uv) {
        if (u.army == a.index) continue;
        const uint32_t r = ReconOf(sim, a.index, u.id);
        if (r == 0xF) continue;  // (an ally's)
        ++others;
        if (r & kReconHeld) ++held;
        if (r & kReconSeenNow) ++seen;
        if (r & (kReconRadar | kReconSonar | kReconOmni)) ++radar;
      }
      if (others)
        Logf(LogLevel::Info, "view: army %d knows of %zu of %zu other units (%zu seen now, %zu on radar, sonar or omni)", a.index,
             held, others, seen, radar);
    }
  }
  {  // the display part of the blueprints
    std::vector<BlueprintDisplay> bd;
    BlueprintDisplays(sim, &bd);
    size_t lods = 0, kinds[3] = {0, 0, 0};
    for (const BlueprintDisplay& d : bd) {
      lods += d.lods.size();
      ++kinds[d.kind];
    }
    Logf(LogLevel::Info, "view: %zu blueprint displays (%zu units, %zu projectiles, %zu props), %zu levels", bd.size(), kinds[0],
         kinds[1], kinds[2], lods);
    for (const BlueprintDisplay& d : bd)
      if (d.kind == 0 && !d.lods.empty()) {
        Logf(LogLevel::Info, "view: %s scale %.3f, %zu levels, first %s / %s / %s cutoff %.0f; icon %s priority %d fade %.0f, selection %.2f x %.2f",
             d.id.c_str(), d.uniformScale, d.lods.size(), d.lods[0].mesh.c_str(), d.lods[0].albedo.c_str(), d.lods[0].shader.c_str(),
             d.lods[0].cutoff, d.icon.c_str(), d.iconSortPriority, d.iconFadeInZoom, d.selectionSizeX, d.selectionSizeZ);
        break;
      }
  }
  // a build preview's question, asked around the first unit: a land factory 10 and 15 to its east
  std::vector<UnitView> uv;
  UnitViews(sim, &uv);
  if (!uv.empty()) {
    for (float dx : {10.1f, 15.1f}) {
      const float at[3] = {uv[0].position[0] + dx, uv[0].position[1], uv[0].position[2] + 5.3f};
      float site[3];
      bool ok = false;
      if (BuildSiteOf(sim, "ueb0101", at, site, &ok))
        Logf(LogLevel::Info, "view: ueb0101 ordered at %.1f %.1f would stand at %.1f %.2f %.1f, can build %d", at[0], at[2],
             site[0], site[1], site[2], ok ? 1 : 0);
    }
  }
}

// --new-map-read <maps folder>: every map in it opened as the map tool opens its own (sim/new_map.h ReadMap); a line each.
// Exit 1 when one made here is refused.
int NewMapReadAll(const std::string& folder) {
  std::error_code ec;
  int read = 0, refused = 0, others = 0;
  std::vector<std::string> names;
  for (const auto& e : std::filesystem::directory_iterator(folder, ec))
    if (e.is_directory(ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  for (const std::string& name : names) {
    NewMap map;
    ScmapFile file;
    std::string why;
    if (ReadMap(folder, name, &map, &file, &why)) {
      ++read;
      continue;
    }
    if (why == "this map was not made here" || why == "there is no such map") {
      ++others;
      continue;
    }
    ++refused;
    printf("new map: %s refused: %s\n", name.c_str(), why.c_str());
  }
  printf("new map: %d read, %d refused, %d not made here\n", read, refused, others);
  return refused ? 1 : 0;
}

// A small map of our own written into a maps folder (test_valley: hills, a lake, two starts), read again, written again,
// and what WriteMap must refuse. The folder stays, to be played: --maps <folder>, /maps/test_valley/test_valley.scmap.
int NewMapSelfTest(const std::string& folder) {
  int bad = 0;
  auto check = [&bad](bool ok, const char* what) {
    if (!ok) ++bad, printf("new map: FAILED: %s\n", what);
  };
  ScmapFile m = EmptyMap(300, 20, 17.5f);
  for (int z = 0; z <= m.height; ++z)
    for (int x = 0; x <= m.width; ++x) {
      auto hill = [&](float cx, float cz, float r, float h) {
        const float d = std::hypot(x - cx, z - cz) / r;
        return d < 1 ? h * (1 - d * d) * (1 - d * d) : 0;
      };
      const float h = 20 + hill(128, 50, 40, 18) + hill(128, 206, 40, 18) - hill(128, 128, 34, 9);
      m.heights[static_cast<size_t>(z) * (m.width + 1) + x] = static_cast<uint16_t>(h / m.heightScale);
    }
  m.props.push_back({"/env/evergreen/props/trees/pine06_s1_prop.bp", {90, 20, 100}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}});
  NewMap n;
  n.name = "test_valley";
  n.title = "Test \"Valley\"";
  n.description = "Made by --new-map-selftest.\nTwo starts \\ one lake.";
  for (float side : {0.0f, 1.0f}) {
    auto at = [&](float x, float z) { return NewMap::Point{side ? 256 - x : x, side ? 256 - z : z}; };
    n.starts.push_back(at(40.5f, 128.5f));
    for (NewMap::Point p : {at(30.5f, 118.5f), at(30.5f, 138.5f), at(50.5f, 118.5f), at(50.5f, 138.5f), at(60.5f, 40.5f), at(60.5f, 216.5f)}) n.mass.push_back(p);
    n.hydrocarbon.push_back(at(24.5f, 160.5f));
  }
  for (const AiMarkerType& t : AiMarkerTypes()) n.aiMarkers.push_back({t.type, {70.5f, 60.5f}});
  const int nodes = static_cast<int>(n.aiMarkers.size());
  for (int i = 0; i < 4; ++i) n.aiMarkers.push_back({"Land Path Node", {40.5f + 50 * i, 100.5f}});
  n.links = {{nodes, nodes + 1}, {nodes + 2, nodes + 1}, {nodes + 3, nodes + 2}, {nodes, nodes + 3}};
  // a village of the civilians, a hostile turret, two tanks beside commander 1, a ship on the lake, an extractor under it, wrecks,
  // and a unit of no mod
  for (int i = 0; i < 4; ++i) n.units.push_back({"uec1301", {110.5f + 8 * static_cast<float>(i), 90.5f}, 0.5f * static_cast<float>(i)});
  n.units.push_back({"UEB2101", {150.5f, 92.5f}, 0, NewMap::kHostile});
  n.units.push_back({"uel0201", {46.5f, 124.5f}, 1.5f, 1});
  n.units.push_back({"uel0201", {46.5f, 130.5f}, 1.5f, 1});
  n.units.push_back({"ues0103", {128.5f, 128.5f}, 0, 2});
  n.units.push_back({"ueb1103", {122.5f, 124.5f}, 0, 2});
  n.units.push_back({"url0303", {100.5f, 150.5f}, 2, NewMap::kNeutral, true});
  n.units.push_back({"ueb0101", {150.5f, 160.5f}, 0, 1, true});
  n.units.push_back({"zzz9999", {100.5f, 170.5f}, 0, 1});
  n.areas = {{"Village", 100, 80, 145, 100}, {"Lake", 100, 100, 156, 156}};
  n.places = {{"Attack_From", {128.5f, 20.5f}}};
  std::string why;
  check(WriteMap(folder, n, m, &why) && WriteMap(folder, n, m, &why), "written, and written again");
  if (bad) printf("new map: %s\n", why.c_str());
  const std::string base = folder + "/test_valley/test_valley";
  const std::optional<std::string> data = hostfs::ReadFile(base + ".scmap"), save = hostfs::ReadFile(base + "_save.lua");
  TerrainMap map;
  check(data && map.Load(*data, &why) && map.width() == 256 && map.props.size() == 1, "the simulation's reader");
  check(save && MapPlaces(*save).size() == n.starts.size() + n.mass.size() + n.hydrocarbon.size() + n.aiMarkers.size() + n.units.size() + n.places.size(), "the markers and units");
  NewMap back;
  ScmapFile backFile;
  check(ReadMap(folder, "test_valley", &back, &backFile, &why) && back.title == n.title && back.description == n.description && back.starts.size() == 2 &&
            back.mass.size() == 12 && back.mass[3].x == n.mass[3].x && back.links.size() == 4 && back.aiMarkers.size() == n.aiMarkers.size() && back.units.size() == n.units.size() && back.areas.size() == 2 && back.areas[1].name == "Lake" && back.places.size() == 1 && backFile.heights == m.heights && backFile.props.size() == 1,
        "opened again");
  check(WriteMap(folder, back, backFile, &why) && hostfs::ReadFile(base + "_save.lua") == save && hostfs::ReadFile(base + ".scmap") == data, "and written the same");
  hostfs::WriteFile(base + "_save.lua", *save + "-- mine\n");
  check(!ReadMap(folder, "test_valley", &back, &backFile, &why), "a _save.lua changed by hand");
  {  // a link to a path node that is not there: refused, and nothing read past the markers
    std::string wrong = *save;
    const char* const key = "['adjacentTo'] = STRING( '";
    const size_t at = wrong.find(key);
    check(at != wrong.npos, "a path node with links in the test map");
    if (at != wrong.npos) wrong.insert(at + std::strlen(key), "LandPN999999 ");
    hostfs::WriteFile(base + "_save.lua", wrong);
    check(!ReadMap(folder, "test_valley", &back, &backFile, &why), "a link to a path node that is not there");
  }
  hostfs::WriteFile(base + "_save.lua", *save);
  check(!ReadMap(folder, "no_such_map", &back, &backFile, &why) && !ReadMap(folder, "../test_valley", &back, &backFile, &why), "no such map");
  {  // the Check view: clean, then one fault of each kind
    bool blocking[256] = {};
    NewMap t = n;
    t.aiMarkers.clear(), t.links.clear();
    check(CheckMap(map, blocking, t).findings.empty(), "nothing to say of a sound map");
    const NewMap read = MarkersOf(*save);
    check(read.starts.size() == 2 && read.starts[1].x == n.starts[1].x && read.mass.size() == 12 && read.aiMarkers.size() == n.aiMarkers.size(), "the markers by kind");
    for (int z = 0; z <= 256; ++z)  // (a wall across the map north of the lake, a tower for start 1)
      for (int x = 0; x <= 256; ++x)
        if ((z >= 80 && z <= 84) || std::max(std::abs(x - 41), std::abs(z - 129)) == 8) map.SetHeightAt(x, z, 40);
    int shore = 128;
    while (map.HeightAt(shore, 128) < 17.5f) ++shore;
    t.mass.push_back({shore + 0.5f, 128.5f});  // 13
    t.mass.push_back({150.5f, 30.5f}), t.mass.push_back({151.5f, 30.5f});  // 14, 15
    t.mass.push_back({0.5f, 100.5f});  // 16
    t.aiMarkers = {{"Naval Area", {30.5f, 30.5f}}, {"Land Path Node", {30.5f, 30.5f}}, {"Land Path Node", {30.5f, 110.5f}}, {"Land Path Node", {90.5f, 110.5f}}};
    t.links = {{2, 3}, {1, 2}};
    const MapCheck c = CheckMap(map, blocking, t);
    auto said = [&c](bool fault, const char* text) {
      return std::any_of(c.findings.begin(), c.findings.end(), [&](const MapCheck::Finding& f) { return f.fault == fault && f.text.find(text) != f.text.npos; });
    };
    check(said(false, "Start 1 is cut off"), "a start cut off");
    check(said(true, "Mass 13 lies half in the water"), "mass on the shore");
    check(said(true, "Mass 15 and 14 are too close"), "mass too close");
    check(said(true, "Mass 16 is too close to the map's edge"), "mass at the edge");
    check(said(false, "Mass 14: no engineer"), "mass behind a wall");
    check(said(true, "Naval Area 1 is not on water"), "a naval area on land");
    check(c.badLinks == std::vector<int>{1} && said(true, "Land Path Node 1 is linked to Land Path Node 2"), "a link through a wall");
    check(c.ways[128 * 256 + 128] == (kWayAmphibious | kWayHover | kWayNaval) && c.ways[40 * 256 + 20] == (kWayLand | kWayAmphibious | kWayHover) && !c.ways[79 * 256 + 20], "who can go where");
    if (bad)
      for (const MapCheck::Finding& f : c.findings) printf("  %d %s\n", f.fault, f.text.c_str());
  }
#ifdef _WIN32
  {  // all of a map's files or none: its .scmap held open (Windows then refuses to replace it), so the save fails at its last file
    auto all = [&base] {
      std::vector<std::optional<std::string>> v;
      for (const char* end : {"_scenario.lua", "_save.lua", ".scmap", "_script.lua"})
        for (const char* more : {"", ".new", ".before", ".before1"}) v.push_back(hostfs::ReadFile(base + end + more));
      return v;
    };
    const auto before = all();
    NewMap other = n;
    other.title = "Another title", other.starts[0].x += 5;  // (so its scenario and its save both differ)
    FILE* held = std::fopen((base + ".scmap").c_str(), "rb");
    check(held && !WriteMap(folder, other, m, &why), "a map whose .scmap is held open");
    check(all() == before && std::count(before.begin(), before.end(), std::nullopt) == 12, "then nothing of it has changed, and nothing is left beside it");
    // a copy from an earlier save that could not be undone stays, through a failed save and a good one
    hostfs::WriteFile(base + "_scenario.lua.before", "the only copy");
    check(held && !WriteMap(folder, other, m, &why) && hostfs::ReadFile(base + "_scenario.lua.before") == "the only copy", "an older copy, after a failed save");
    if (held) std::fclose(held);
    check(WriteMap(folder, n, m, &why) && hostfs::ReadFile(base + "_scenario.lua.before") == "the only copy", "an older copy, after a good one");
    std::error_code gone;
    std::filesystem::remove(base + "_scenario.lua.before", gone);
    check(WriteMap(folder, other, m, &why) && all() != before && WriteMap(folder, n, m, &why) && all() == before, "and written once it is free");
  }
#endif
  for (const char* name : {"come", "comb", "lpta"}) {  // (no device's names: those end in a digit)
    NewMap named = n;
    named.name = name;
    check(WriteMap(folder, named, m, &why), name);
  }
  {  // a version 56 file whose first ground layer has no name: the simulation's reader took 4 bytes too many before it
    ScmapFile bare = m;
    bare.albedo[0].texture.clear();
    std::string bytes;
    TerrainMap t;
    check(bare.Write(&bytes, &why) && t.Load(bytes, &why) && t.width() == 256 && t.props.size() == 1 && t.props[0].position.x == 90, "a map whose first layer has no name");
  }
  auto refused = [&](const NewMap& wrong, const char* what) { check(!WriteMap(folder, wrong, m, &why), what); };
  for (const char* name : {"", "..", "a/b", "a\b", "a b", "con", "LPT1", "com0", "a.b"}) {
    NewMap w = n;
    w.name = name;
    refused(w, name);
  }
  NewMap w = n;
  w.mass[0].x = 300;
  refused(w, "mass outside the map");
  w = n;
  w.links.push_back({0, nodes});
  refused(w, "a link from an expansion");
  w = n;
  w.links.push_back({nodes + 1, nodes});
  refused(w, "a link twice");
  w = n;
  w.aiMarkers[0].type = "Mine' ), x = os.exit()";
  refused(w, "an AI marker of no known kind");
  w = n;
  w.units[0].blueprint = "a' ), os.exit()";
  refused(w, "a unit of no good name");
  w = n;
  w.units[0].army = 3;
  refused(w, "a unit of an army that is not there");
  w = n;
  w.places.push_back(w.places[0]);
  refused(w, "a place twice");
  w = n;
  w.places[0].name = "LandPN18";
  refused(w, "a place with a path node's name");
  w = n;
  w.areas[0].x1 = 20;
  refused(w, "an area inside out");
  w = n;
  w.starts.clear();
  refused(w, "no start");
  w = n;
  w.name = "test_not_ours";  // (a folder somebody else made)
  std::error_code ec;
  const std::filesystem::path other(folder + "/test_not_ours");
  std::filesystem::create_directory(other, ec);
  refused(w, "another's folder");
  std::filesystem::remove(other, ec);  // (only when empty)
  check(!ec, "another's folder stays empty");
  printf("new map: %s\n", bad ? "FAILED" : "ok");
  return bad ? 1 : 0;
}

// What the map tool's Check view would say of a map file (its _save.lua beside it).
int MapCheckPrint(const std::string& file) {
  const std::optional<std::string> data = hostfs::ReadFile(file), save = hostfs::ReadFile(file.substr(0, file.size() < 6 ? 0 : file.size() - 6) + "_save.lua");
  TerrainMap map;
  std::string why = "no such file";
  if (!data || !map.Load(*data, &why)) return printf("map check: %s: %s\n", file.c_str(), why.c_str()), 1;
  bool blocking[256] = {};
  blocking[9] = blocking[230] = true;
  const NewMap n = MarkersOf(save.value_or(""));
  const auto t0 = std::chrono::steady_clock::now();
  const MapCheck c = CheckMap(map, blocking, n);
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  size_t cells[4] = {};
  for (uint8_t w : c.ways)
    for (int k = 0; k < 4; ++k) cells[k] += w >> k & 1;
  const double all = static_cast<double>(c.ways.size()) / 100;
  printf("map check: %s: %d x %d, %.2f s; land %.1f, amphibious %.1f, hover %.1f, naval %.1f %%; %zu starts, %zu mass, %zu hydrocarbon, %zu AI markers; %zu findings\n",
         file.c_str(), c.width, c.height, s, cells[0] / all, cells[1] / all, cells[2] / all, cells[3] / all, n.starts.size(), n.mass.size(),
         n.hydrocarbon.size(), n.aiMarkers.size(), c.findings.size());
  for (const MapCheck::Finding& f : c.findings) printf("  %s (%.1f, %.1f) %s\n", f.fault ? "FAULT" : "note ", f.x, f.z, f.text.c_str());
  return 0;
}

// A map file read whole and written back byte for byte; one prop more, seen by the simulation's reader; cut and damaged
// files refused or read, never a crash.
int ScmapSelfTest(const std::string& file) {
  const std::optional<std::string> data = hostfs::ReadFile(file);
  ScmapFile m, again;
  std::string why, out;
  if (!data || !m.Read(*data, &why)) return printf("scmap: FAILED: %s: %s\n", file.c_str(), data ? why.c_str() : "no such file"), 1;
  int bad = 0;
  auto check = [&](bool ok, const char* what) {
    if (!ok) ++bad, printf("scmap: FAILED: %s: %s\n", file.c_str(), what);
  };
  check(m.Write(&out, &why) && out == *data, "written back byte for byte");
  const size_t props = m.props.size(), end = data->size() - m.rest.size();
  m.props.push_back({"/env/evergreen/props/trees/pine06_s1_prop.bp", {7, 8, 9}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}});
  check(m.Write(&out, &why) && again.Read(out, &why) && again.props.size() == props + 1, "one prop more");
  if (TerrainMap map; m.version != 53) check(map.Load(out, &why) && map.props.size() == props + 1 && map.props.back().position.z == 9, "the simulation's reader");
  m.heights.pop_back();
  out = "kept";
  check(!m.Write(&out, &why) && out == "kept", "heights of another size");
  for (size_t i = 0; i < 40; ++i) check(!again.Read(std::string_view(*data).substr(0, end * i / 40), &why) && again.props.size() == props + 1, "a cut file");
  check(!again.Read(std::string_view(*data).substr(0, end - 1), &why), "the last byte cut");
  if (data->size() < 8000000) {
    std::string hurt = *data;
    uint32_t r = 1;
    for (int i = 0; i < 300; ++i) {
      r = r * 1664525 + 1013904223;
      const size_t at = i < 150 ? hurt.size() - 1 - r % (hurt.size() / 4) : r % hurt.size();
      const char was = std::exchange(hurt[at], static_cast<char>(r >> 24));
      if (again.Read(hurt, &why)) check(again.Write(&out, &why) && out == hurt, "a damaged file that still reads");
      hurt[at] = was;
    }
  }
  printf("scmap: version %d, %d x %d, %zu decals, %zu props, %zu bytes after them: %s: %s\n", m.version, m.width, m.height, m.decals.size(), props,
         m.rest.size(), bad ? "FAILED" : "ok", file.c_str());
  return bad ? 1 : 0;
}

// An overlay of a real map written, read back and read damaged; the walked share of the map for the log.
int MapOverlaySelfTest(const std::string& file) {
  const std::optional<std::string> data = hostfs::ReadFile(file);
  TerrainMap map;
  std::string why;
  if (!data || !map.Load(*data, &why)) return printf("map overlay: the map cannot be read \n"), 1;
  const std::string path = "map_overlay_selftest.bin";
  int bad = 0;
  auto check = [&bad](bool ok, const char* what) {
    if (!ok) ++bad, printf("map overlay: FAILED: %s\n", what);
  };
  const int w = map.width(), h = map.height();
  MapOverlay a, b;
  a.Begin(w, h, map.heightData());
  b.Begin(w, h, map.heightData());
  check(a.empty() && !a.Change(-1, 0, 5) && !a.Change(w + 1, 0, 5), "outside the map");
  check(a.Change(0, 0, 5) && a.Change(w, h, -7) && a.Change(w / 2, h / 2, 300) && a.Change(33, 31, 100000) && a.Change(3, 4, -100000), "changes");
  check(map.heightRow(4)[3] + a.Difference(3, 4) >= 0 && map.heightRow(31)[33] + a.Difference(33, 31) <= 65535, "the range");
  check(a.WriteHeights(path, &why) && b.ReadHeights(path, &why), "written and read");
  auto same = [&] {
    for (int z = 0; z <= h; ++z)
      for (int x = 0; x <= w; ++x)
        if (a.Difference(x, z) != b.Difference(x, z)) return false;
    return true;
  };
  check(same(), "the same differences");
  const std::string good = *hostfs::ReadFile(path);
  auto refused = [&](std::string s, const char* what) {
    hostfs::WriteFile(path, s);
    check(!b.ReadHeights(path, &why) && same(), what);
  };
  refused(good.substr(0, good.size() - 1), "a cut file");
  refused(good.substr(0, 20), "a cut head");
  std::string s = good;
  s[20] ^= 1;
  refused(s, "another map's digest");
  s = good;
  s[52] ^= 1;
  refused(s, "a wrong count");
  s = good;
  s[57] = 127;
  refused(s, "a tile outside the map");
  std::error_code ec;
  std::filesystem::remove(path, ec);
  bool blocking[256] = {};
  blocking[9] = blocking[230] = true;
  for (int margin : {0, 2}) {
    b.protectedVertices = WalkedVertices(map, blocking, margin, 2000);
    size_t n = 0;
    for (uint8_t v : b.protectedVertices) n += v;
    check(b.protectedVertices.size() == static_cast<size_t>(w + 1) * (h + 1), "the mask's size");
    printf("map overlay: %d x %d, margin %d: %.1f %% of the vertices are protected\n", w, h, margin, 100.0 * n / b.protectedVertices.size());
  }
  // the markers, units and props (a _save.lua beside the map)
  if (const std::optional<std::string> save = hostfs::ReadFile(file.substr(0, file.size() - 6) + "_save.lua")) {
    size_t units = 0, before = 0, after = 0;
    const std::vector<MapPlace> places = MapPlaces(*save);
    for (uint8_t v : b.protectedVertices) before += v;
    std::vector<uint8_t> stands(b.protectedVertices.size(), 0);
    for (const MapPlace& p : places) {
      units += p.unit;
      ProtectAround(map, p.x, p.z, p.unit ? 6.0f : 2.0f, &stands);
    }
    for (const TerrainMap::MapProp& p : map.props) ProtectAround(map, p.position.x, p.position.z, 1, &stands);
    size_t under = 0;
    for (size_t i = 0; i < stands.size(); ++i) under += stands[i], b.protectedVertices[i] |= stands[i];
    for (uint8_t v : b.protectedVertices) after += v;
    const double all = b.protectedVertices.size() / 100.0;
    printf("map overlay: %zu markers, %zu units, %zu props stand on %.1f %%; protected %.1f -> %.1f %%\n", places.size() - units, units,
           map.props.size(), under / all, before / all, after / all);
  }
  bool held = true;
  for (int z = 0; z <= h; ++z)
    for (int x = 0; x <= w; ++x) held = held && b.Change(x, z, 1) == !b.protectedVertices[static_cast<size_t>(z) * (w + 1) + x];
  check(held, "protected vertices stay");
  printf("map overlay: %s\n", bad ? "FAILED" : "ok");
  return bad ? 1 : 0;
}

// Run a session headless: `stream` is the replay's bytes (its command stream starts at the header's
// streamOffset), or null for a session launched from a game configuration, which has no commands.
// outSuffix: --together's name for this copy's record and fingerprint; beatsDone: the beats it has played, for the
// other copy to wait on (RunTimes).
// The save test's check of ui request 80. This install's key in its three forms: as it is, and the two 64-byte blocks
// the seal makes of it (RFC 2104: every byte ^ 0x36, ^ 0x5c; their first 32 bytes are looked for). Read without the C
// library's buffer into memory that is not the stack's.
std::vector<uint8_t> KeyForms(const std::string& keyFile) {
  std::vector<uint8_t> forms(96);
  std::FILE* f = std::fopen(keyFile.c_str(), "rb");
  if (!f) return {};
  std::setvbuf(f, nullptr, _IONBF, 0);
  const bool got = std::fread(forms.data(), 1, 32, f) == 32;
  std::fclose(f);
  if (!got) return {};
  for (size_t i = 0; i < 32; ++i) forms[32 + i] = forms[i] ^ 0x36, forms[64 + i] = forms[i] ^ 0x5c;
  return forms;
}
// How often one of them lies in this thread's stack, the part no longer in use included. -1: cannot be told here. It
// calls nothing, so that its own work writes over as little of that part as can be.
[[gnu::noinline]] int KeyOnStack(const std::vector<uint8_t>& forms) {
#ifdef _WIN32
  if (forms.size() != 96) return -1;
  const NT_TIB* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
  const uint8_t* lo = static_cast<const uint8_t*>(tib->StackLimit);
  const uint8_t* hi = static_cast<const uint8_t*>(tib->StackBase);
  const uint8_t* f = forms.data();
  int found = 0;
  for (const uint8_t* p = lo; p + 32 <= hi; ++p)
    for (size_t k = 0; k < 96; k += 32) {
      size_t same = 0;
      while (same < 32 && p[same] == f[k + same]) ++same;
      if (same == 32) ++found;
    }
  return found;
#else
  (void)forms;
  return -1;
#endif
}
// (to see that the search sees: the three forms left in a part of the stack that is given back)
[[gnu::noinline]] void PlantKeyOnStack(const std::vector<uint8_t>& forms) {
  volatile uint8_t left[1024];
  for (size_t i = 0; i < sizeof left; ++i) left[i] = forms.empty() ? 0 : forms[i % forms.size()];
}

// The moments as JSON lines, for --scan-moments and MOHO64_OBSERVE (what the lines hold: RunScan's comment). %.9g: the
// floats exactly, so that two files are the same only when the sums are.
void WriteMoment(std::FILE* f, const Moment& x) {
  char id[32] = "";
  if (x.entity != 0xffffffffu) std::snprintf(id, sizeof id, ",\"id\":\"%#x\"", x.entity);
  std::fprintf(f, "{\"tick\":%d,\"kind\":\"%s\",\"army\":%d,\"pos\":[%.9g,%.9g,%.9g],\"unit\":\"%s\"%s}\n", x.tick,
               MomentKindName(x.kind), x.army, x.pos.x, x.pos.y, x.pos.z, x.unit.c_str(), id);
}
// (the buckets that saw a hit or a death)
void WriteFights(std::FILE* f, const Moments& m) {
  for (size_t a = 0; a < m.fights.size(); ++a)
    for (const FightBucket& b : m.fights[a])
      if (b.hits || b.deaths)
        std::fprintf(f, "{\"fight\":{\"army\":%d,\"tick0\":%d,\"damage\":%.9g,\"hits\":%d,\"deaths\":%d}}\n",
                     a < static_cast<size_t>(m.armies) ? static_cast<int>(a) : -1, b.tick0, b.damage, b.hits, b.deaths);
}

int RunSession(const Options& o, Vfs& vfs, const std::vector<std::string>& hookDirs,
               const std::vector<std::string>& uids, const SessionDescription& session, const std::string* stream_,
               const std::string& outSuffix = std::string(), std::atomic<int>* beatsDone = nullptr) {
  const ReplayHeader* header = &session.header;
  static const std::string none;
  const std::string* data = stream_ ? stream_ : &none;
  // MOHO64_SAVE_AT=<tick>:<file> writes the block after that tick; MOHO64_LOAD=<file> plays on from it (same arguments)
  const char* loadFrom = getenv("MOHO64_LOAD");
  const char* saveAt = getenv("MOHO64_SAVE_AT");
  // MOHO64_SIMHEAP=1 (a trial, docs/save-load.md): the run's memory in the game's own block
  std::optional<simheap::Scope> inBlock;
  const pack::Digest saveKey{};  // (the trial's: no key; a host that saves for a player gives the install's own)
  if (const char* v = getenv("MOHO64_SIMHEAP"); v && *v == '1') {
    const char* why = "the block's address is taken";
    if (!(loadFrom ? simheap::Read(loadFrom, saveKey, &why) : simheap::Open())) {
      Logf(LogLevel::Error, "simheap: %s", why);
      return 1;
    }
    simheap::HookLua();
    inBlock.emplace(simheap::kSimThreadHeap);
  }
  // =2: as a host plays a game (sim/saved_game.h), with a save and a load in the middle: MOHO64_SAVE_AT=<tick>:<file>
  // saves there, ends the game, loads the file and plays on from it (the Sim lies where it lay). The key: <file>.key
  const bool asHost = getenv("MOHO64_SIMHEAP") && !std::strcmp(getenv("MOHO64_SIMHEAP"), "2");
  HostModel hostModel;
  std::unique_ptr<Sim> simOwned;
  if (asHost && loadFrom) {  // (the same, from a file of such a run)
    SaveError why;
    LoadedGame game;
    if (!LoadGame(loadFrom, std::string(loadFrom) + ".key", &vfs, &game, &why)) {
      Logf(LogLevel::Error, "saved game: not loaded: %d %s", static_cast<int>(why.code), why.text.c_str());
      return 1;
    }
    Logf(LogLevel::Info, "saved game: loaded at tick %u", game.sim->tick());
    simOwned = std::move(game.sim);
  } else if (asHost) {
    simOwned = NewGameSim(&vfs, hookDirs, uids);
  } else if (loadFrom) {
    simOwned.reset(static_cast<Sim*>(simheap::Root(0)));
    simOwned->AfterLoad(&vfs);
  } else {
    simOwned = std::make_unique<Sim>(&vfs, hookDirs, uids);
  }
  Sim& sim = *simOwned;
  {
    const simheap::InGame inGame(&sim);  // (a text too long for the string itself lies in the game's block too)
    sim.sessionMods = header->mods;
    sim.recordSuffix = outSuffix;
  }
  auto t0 = std::chrono::steady_clock::now();
  if (!loadFrom && !sim.LoadRules()) return 1;
  auto t1 = std::chrono::steady_clock::now();
  sim.collectPrints = o.view;  // the scripts' print lines, as a console host takes them (before Start: its lines too)
  // MOHO64_SNAPSHOTS=1 (a check, sim/sim_snapshot.h): the sync point's copies an interface reads (placement test,
  // reclaim cursor) made at the end of Start and of every beat, as the interface host has them; the log gets what
  // they cost. The game must play the same with them as without (they only read the simulation): compare
  // MOHO64_RECORD / MOHO64_FINGERPRINT of a run with and one without. =2 also asks after every beat
  // MOHO64_SNAPSHOT_TESTS=<n> (default 200) placement tests and as many reclaim lookups of both the copies and the
  // live calls (BuildSiteOf, ReclaimableAt of sim/sim_view.h) at the same places and logs every answer that differs
  // (the live calls read the simulation's Lua: judge the game by a =1 run, not a =2 one).
  const int snapMode = getenv("MOHO64_SNAPSHOTS") ? std::atoi(getenv("MOHO64_SNAPSHOTS")) : 0;
  sim.keepSnapshots = snapMode > 0;
  // MOHO64_DEBUG_PROPSSEEN=1 (a check, sim/sim_view.h PropsSeen): the wrecks' seen sets kept (Sim::collectPropsSeen)
  // and taken after every beat as a host does; the log gets every entry ("propsseen: tick T wreck ID made|grew
  // armies BITS at X Z; ReconAt seen BITS"), the earliest wrecks, and every 600 ticks what the sets cost. The game
  // must play the same with it as without (view-side only): compare MOHO64_FINGERPRINT of a run with and one
  // without. =2 also checks every tested wreck's answer against ReconAt army by army, a 16 x 16 grid of points
  // likewise at the first 300 ticks and every 100th, and that every wreck's first entry comes with its PropEvents
  // Create in the same beat (PropEvents is taken then too). With MOHO64_SNAPSHOTS=2 the reclaim lookups pass masks.
  const int propsSeenLog = getenv("MOHO64_DEBUG_PROPSSEEN") ? std::atoi(getenv("MOHO64_DEBUG_PROPSSEEN")) : 0;
  if (propsSeenLog > 0) sim.collectPropsSeen = true;
  if (propsSeenLog >= 2) sim.propsSeen.verify = true;
  // MOHO64_EVENTS=<file>: the game's list of what happened (sim/events.h), noted from the setup on (the setup's
  // units at tick 0). Reads only: the game is the same with it as without.
  std::unique_ptr<GameEvents> events = GameEvents::FromEnvironment(outSuffix);
  if (events) events->Attach(sim);
  // MOHO64_OBSERVE=<file> (ui REQUESTS 96): the game's own moments, as the interface gathers them while it plays (the
  // lists are kept from the setup on, as the scan keeps them). MOHO64_OBSERVE_KEEP=N, a check: the lists are taken after
  // every Nth beat only, as a host that plays some beats ahead does (not together with MOHO64_SAVE_AT).
  const char* const observeFile = outSuffix.empty() ? getenv("MOHO64_OBSERVE") : nullptr;
  const int observeKeep = observeFile && getenv("MOHO64_OBSERVE_KEEP") ? std::max(1, std::atoi(getenv("MOHO64_OBSERVE_KEEP"))) : 1;
  if (observeFile) sim.collectHits = sim.collectImpacts = true;
  // MOHO64_VIEWPRINT=<file>: a line per beat with a hash of the effects, sounds, shakes, bones and beams a host would be
  // given (sim/view_print.h), with --view or without. Reads only: the state's fingerprint is the same with it. Its lists
  // are kept from the setup on, as a host keeps them. Not with --view and MOHO64_SAVE_AT as the host's part (the host's
  // model takes the same lists then).
  std::unique_ptr<ViewPrint> viewPrint;
  if (!(saveAt && asHost && o.view)) viewPrint = ViewPrint::FromEnvironment(sim, outSuffix);
  else if (getenv("MOHO64_VIEWPRINT")) Logf(LogLevel::Warning, "moho64: MOHO64_VIEWPRINT is not written with --view and MOHO64_SAVE_AT");
  bool ok = loadFrom || sim.Start(session);
  auto t2 = std::chrono::steady_clock::now();
  Logf(LogLevel::Info, "moho64: sim start-up %s", ok ? "ok" : "FAILED");
#ifdef MOHO64_CALLGRIND
  CALLGRIND_START_INSTRUMENTATION;  // profile build: only the ticks are measured
#endif
  // debugging aid: MOHO64_START_LUA=<host file> runs that Lua in the sim state right after start-up (e.g. to wrap
  // a script function with logging); it changes nothing unless the file does
  if (ok && getenv("MOHO64_START_LUA")) {
    if (auto code = hostfs::ReadFile(getenv("MOHO64_START_LUA"))) sim.RunString(*code, "@moho64_start_lua");
    else Logf(LogLevel::Error, "cannot read %s", getenv("MOHO64_START_LUA"));
  }
  // The command stream (sim/command_stream.cpp): the messages before each Advance are applied, then the beat
  // runs (or, while paused / after EndGame, only its end-of-beat part). --ticks counts game ticks.
  std::unique_ptr<CommandStream> streamOwned;
  if (loadFrom) {
    streamOwned.reset(static_cast<CommandStream*>(simheap::Root(1)));
    if (asHost) {  // (the host's own)
      const CommandStream* kept = streamOwned.release();
      streamOwned = std::make_unique<CommandStream>(*kept);
    }
    streamOwned->SetData(*data);
  } else {
    streamOwned = std::make_unique<CommandStream>(*data, header->streamOffset);
  }
  CommandStream& stream = *streamOwned;
  bool playStream = stream_ && !getenv("MOHO64_NO_STREAM");
  int done = loadFrom ? static_cast<int>(sim.tick()) : 0, paused = 0;
  sim.collectSync = o.view;
  sim.collectEffects = sim.collectSounds = o.view || viewPrint;
  if (asHost) {
    sim.collectCopiedPoses = o.view || viewPrint;
    sim.collectPropsSeen = o.view;
  }
  sim.collectProps = o.view;
  // MOHO64_DEBUG_PROPSSEEN (above): what the host side does with the sets after every beat
  if (propsSeenLog >= 2 && !o.view) sim.collectProps = true;  // (the Create events, for the pairing check)
  struct PropsSeenCheck {
    std::set<uint32_t> known;  // the wrecks listed so far
    size_t made = 0, grew = 0, unpaired = 0, gridPoints = 0, gridMismatches = 0, earliest = 0;
    uint64_t lastBeats = 0, lastMadeSeen = 0;
    double lastTotal = 0, lastMade = 0, lastGather = 0, lastBatch = 0;
  } psc;
  // MOHO64_UPGRADES=1 (ui request 98): every upgrade hand-over (UpgradeHandOvers) taken after each beat as a host does,
  // and logged; the game must play the same with it as without (MOHO64_FINGERPRINT of a run with and one without).
  if (getenv("MOHO64_UPGRADES")) sim.collectUpgrades = true;
  std::vector<std::pair<uint32_t, uint32_t>> handOvers;
  auto takeUpgrades = [&] {
    if (!sim.collectUpgrades) return;
    UpgradeHandOvers(sim, &handOvers);
    for (const auto& h : handOvers)
      Logf(LogLevel::Info, "upgrades: tick %u: %#x -> %#x%s", sim.tick(), h.first, h.second,
           sim.FindEntityById(h.second) ? "" : " (gone too)");
  };
  std::vector<PropSeenView> seenList;
  std::vector<PropEvent> seenPropEvents;
  // MOHO64_DEBUG_FAKES=1 (a check): every 100 beats, for each army that holds any, a jammer's fake blips as a host gets them
  static const bool fakesLog = getenv("MOHO64_DEBUG_FAKES") != nullptr;
  std::vector<FakeBlipView> fakes;
  auto takePropsSeen = [&] {
    for (int a = 1; fakesLog && sim.tick() % 100 == 0 && a <= static_cast<int>(sim.armies().size()); ++a) {
      FakeBlipViews(sim, a, &fakes);
      if (!fakes.empty())
        Logf(LogLevel::Info, "fakes: tick %u: army %d holds %zu; the first: %#x of %#x %s (army %d) at %.2f %.2f, recon %#x", sim.tick(), a,
             fakes.size(), fakes[0].id, fakes[0].source, fakes[0].blueprint.c_str(), fakes[0].army, fakes[0].position[0],
             fakes[0].position[2], fakes[0].recon);
    }
    if (fakesLog)  // ... and, each beat, whose weapon aims at one, as a host gets it
      for (const Unit* e : sim.units())
        if (UnitStateView v; e && e->weaponTargetId && UnitStateOf(sim, e->id, &v) && v.weaponTarget != 0xffffffffu && (v.weaponTarget >> 28) == 3)
          Logf(LogLevel::Info, "fakes: tick %u: unit %#x aims at the false blip %#x", sim.tick(), e->id, v.weaponTarget);
    if (propsSeenLog <= 0 || !sim.collectPropsSeen) return;
    std::set<uint32_t> created;
    if (propsSeenLog >= 2 && !o.view) {
      PropEvents(sim, &seenPropEvents);
      for (const PropEvent& ev : seenPropEvents)
        if (ev.kind == PropEvent::Create) created.insert(ev.id);
    }
    // (a prop id is used again after its prop is gone: a wreck no longer tracked leaves the list of those listed, so
    // that a new wreck under its id is told as made)
    for (auto it = psc.known.begin(); it != psc.known.end();)
      it = PropSeenBy(sim, *it) == 0xffffffffu ? psc.known.erase(it) : std::next(it);
    PropsSeen(sim, &seenList);
    const int n = static_cast<int>(std::min<size_t>(sim.armies().size(), 32));
    for (const PropSeenView& v : seenList) {
      const bool first = psc.known.insert(v.id).second;
      first ? ++psc.made : ++psc.grew;
      const Entity* e = sim.FindEntityById(v.id);
      float at[3] = {0, 0, 0};
      if (e) at[0] = e->position.x, at[1] = e->position.y, at[2] = e->position.z;
      uint32_t recon = 0;  // the seen bit of ReconAt, army by army, at its place now
      for (int a = 1; a <= n; ++a)
        if (ReconAt(sim, a, at) & kReconSeenNow) recon |= 1u << (a - 1);
      if (first && propsSeenLog >= 2 && !o.view && !created.count(v.id) && psc.unpaired++ < 20)
        Logf(LogLevel::Info, "propsseen: tick %u: wreck %#x listed first without a Create event in the same beat", sim.tick(), v.id);
      if (first && psc.earliest++ < 10)
        Logf(LogLevel::Info, "propsseen: tick %u: early wreck %#x %s", sim.tick(), v.id,
             e && e->blueprint ? e->blueprint->id.c_str() : "?");
      Logf(LogLevel::Info, "propsseen: tick %u wreck %#x %s armies %#x at %.2f %.2f; ReconAt seen %#x", sim.tick(), v.id,
           first ? "made" : "grew", v.armies, at[0], at[2], recon);
    }
    if (propsSeenLog >= 2 && sim.map() && (sim.tick() <= 300 || sim.tick() % 100 == 0)) {
      // a 16 x 16 grid of points through the same batch as the wrecks, against ReconAt army by army (also the beat an
      // AIx army sees the whole map)
      std::vector<Vec3> pts;
      for (int z = 0; z < 16; ++z)
        for (int x = 0; x < 16; ++x)
          pts.push_back(Vec3{(x + 0.5f) * sim.map()->width() / 16.0f, 0, (z + 0.5f) * sim.map()->height() / 16.0f});
      std::vector<uint32_t> got;
      ArmiesSeeingPoints(sim, pts, &got);
      uint32_t orBits = 0, full = 0xffffffffu;
      for (size_t i = 0; i < pts.size(); ++i) {
        uint32_t r = 0;
        const float at[3] = {pts[i].x, pts[i].y, pts[i].z};
        for (int a = 1; a <= n; ++a)
          if (ReconAt(sim, a, at) & kReconSeenNow) r |= 1u << (a - 1);
        ++psc.gridPoints;
        orBits |= r;
        full &= r;
        if (r != got[i] && psc.gridMismatches++ < 20)
          Logf(LogLevel::Info, "propsseen: tick %u: grid point %.1f %.1f: batch %#x, ReconAt %#x", sim.tick(), pts[i].x,
               pts[i].z, got[i], r);
      }
      if (full) Logf(LogLevel::Info, "propsseen: tick %u: armies %#x see all 256 grid points", sim.tick(), full);
    }
    const Sim::PropsSeenState& s = sim.propsSeen;
    if (sim.tick() % 600 == 0 && s.beats > psc.lastBeats) {
      const double nb = static_cast<double>(s.beats - psc.lastBeats);
      Logf(LogLevel::Info, "propsseen: tick %u: %.4f ms a beat since the last line (made props %.4f, places %.4f, vision %.4f; "
           "%.1f props made a beat), longest %.4f; %zu wrecks to test, %zu in the table, %zu wreck blueprints, %d armies",
           sim.tick(), (s.totalMs - psc.lastTotal) / nb, (s.madeMs - psc.lastMade) / nb, (s.gatherMs - psc.lastGather) / nb,
           (s.batchMs - psc.lastBatch) / nb, (s.madeSeen - psc.lastMadeSeen) / nb, s.maxMs, s.work.size(), s.armies.size(),
           s.wreckBps.size(), n);
      psc.lastBeats = s.beats;
      psc.lastTotal = s.totalMs;
      psc.lastMade = s.madeMs, psc.lastGather = s.gatherMs, psc.lastBatch = s.batchMs, psc.lastMadeSeen = s.madeSeen;
      // what the test of 5,000 unseen wrecks would cost at this beat with these armies' grids, as PropsSeenBeat does it
      // (each one's entity looked up by handle and its place read, then the vision batch with no army known): 5,000
      // distinct props of the map spread over the props' list stand in for the wrecks (their entities lie apart in
      // memory as wrecks' do), at their own places
      if (sim.map() && !sim.props.empty()) {
        std::vector<uint32_t> handles;
        const size_t np = sim.props.size(), step = std::max<size_t>(1, np / 5000);
        for (size_t i = 0; i < np && handles.size() < 5000; i += step) handles.push_back(sim.props[i]->handle);
        std::vector<Vec3> pts;
        std::vector<uint32_t> none, got;
        pts.reserve(handles.size());
        none.reserve(handles.size());
        const auto b0 = std::chrono::steady_clock::now();
        for (uint32_t h : handles) {
          const Entity* e = sim.FindEntity(h);
          if (!e || e->kind != Entity::Kind::Prop || e->destroyQueued) continue;
          pts.push_back(e->position);
          none.push_back(0);
        }
        const auto b1 = std::chrono::steady_clock::now();
        ArmiesSeeingPoints(sim, pts, &got, &none);
        const auto b2 = std::chrono::steady_clock::now();
        size_t any = 0;
        for (uint32_t g : got) any += g != 0;
        Logf(LogLevel::Info, "propsseen: tick %u: %zu unseen stand-in wrecks: %.4f ms (places %.4f, vision %.4f), %zu seen by some "
             "army", sim.tick(), pts.size(), std::chrono::duration<double, std::milli>(b2 - b0).count(),
             std::chrono::duration<double, std::milli>(b1 - b0).count(), std::chrono::duration<double, std::milli>(b2 - b1).count(), any);
      }
    }
  };
  // MOHO64_HITS=1 (render REQUESTS 36): keep the hits, impacts and health changes (Sim::collectHits, collectImpacts,
  // collectHealth) and take them after every beat as a host does; the log gets the counts, the most in one beat, a
  // few samples and what taking them cost. =2 also logs every event. (--view takes them too.) The game must play
  // the same with them as without: compare MOHO64_FINGERPRINT / MOHO64_RECORD of a run with and one without.
  const int hitsLog = getenv("MOHO64_HITS") ? std::atoi(getenv("MOHO64_HITS")) : 0;
  sim.collectHits = sim.collectImpacts = sim.collectHealth = o.view || hitsLog > 0;
  Moments seenMoments;
  std::unique_ptr<MomentsObserver> momentsObserver;
  double observeMs = 0, observeMost = 0;
  size_t observeBeats = 0;
  bool listsTaken = true;
  if (ok && observeFile) {
    sim.collectHits = sim.collectImpacts = sim.collectHealth = true;
    momentsObserver = std::make_unique<MomentsObserver>(sim, &seenMoments);
  }
  struct HitsSeen {
    size_t n[3] = {0, 0, 0}, most[3] = {0, 0, 0};
    uint32_t mostTick[3] = {0, 0, 0};
    size_t shield = 0, credited = 0, beam = 0, miss = 0, crash = 0, beamImpacts = 0;
    std::map<std::string, size_t> impactTypes, damageTypes;
    std::vector<std::string> samples;
    double seconds = 0;
  } hitsSeen;
  std::vector<HitEvent> hitList;
  std::vector<ImpactEvent> impactList;
  std::vector<HealthEvent> healthList;
  auto takeHits = [&] {
    if (!sim.collectHits) return;
    if (momentsObserver) {  // (before the lists are taken)
      const auto m0 = std::chrono::steady_clock::now();
      momentsObserver->Beat(sim, listsTaken);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m0).count();
      observeMs += ms;
      observeMost = std::max(observeMost, ms);
      ++observeBeats;
      listsTaken = observeBeats % static_cast<size_t>(observeKeep) == 0;
      if (!listsTaken) return;
    }
    const auto h0 = std::chrono::steady_clock::now();
    hitList = sim.TakeHits();
    impactList = sim.TakeImpacts();
    healthList = sim.TakeHealth();
    hitsSeen.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - h0).count();
    const size_t sizes[3] = {hitList.size(), impactList.size(), healthList.size()};
    for (int k = 0; k < 3; ++k) {
      hitsSeen.n[k] += sizes[k];
      if (sizes[k] > hitsSeen.most[k]) {
        hitsSeen.most[k] = sizes[k];
        hitsSeen.mostTick[k] = sim.tick();
      }
    }
    char b[480];
    for (const HitEvent& h : hitList) {
      hitsSeen.shield += h.shield;
      hitsSeen.credited += !h.weapon.empty();
      hitsSeen.beam += h.beam;
      ++hitsSeen.damageTypes[h.damageType];
      std::snprintf(b, sizeof b, "tick %u hit %#x (kind %d%s %#x) by %#x army %d weapon '%s' shell '%s'%s: %.2f %s at %.2f %.2f %.2f r %.2f dir %.3f %.3f %.3f",
                    sim.tick(), h.target, h.targetKind, h.shield ? ", shield" : "", h.shieldId, h.instigator, h.army,
                    h.weapon.c_str(), h.projectile.c_str(), h.beam ? " beam" : "", h.amount, h.damageType.c_str(),
                    h.position[0], h.position[1], h.position[2], h.radius, h.direction[0], h.direction[1], h.direction[2]);
      if (hitsLog >= 2) Logf(LogLevel::Info, "hits: %s", b);
      if (hitsSeen.samples.size() < 6 || (h.shield && hitsSeen.shield == 1) || (h.beam && hitsSeen.beam == 1))
        hitsSeen.samples.push_back(b);
    }
    for (const ImpactEvent& ev : impactList) {
      ++hitsSeen.impactTypes[ev.type];
      hitsSeen.miss += ev.entity == 0xffffffffu;
      hitsSeen.crash += ev.kind == ImpactEvent::Crash;
      hitsSeen.beamImpacts += ev.kind == ImpactEvent::Beam;
      std::snprintf(b, sizeof b, "tick %u impact %s of %s %#x army %d '%s' weapon '%s' on %#x at %.2f %.2f %.2f dir %.3f %.3f %.3f speed %.2f",
                    sim.tick(), ev.type.c_str(), ev.kind == ImpactEvent::Projectile ? "shell" : ev.kind == ImpactEvent::Beam ? "beam" : "crash",
                    ev.source, ev.army, ev.projectile.c_str(), ev.weapon.c_str(), ev.entity, ev.position[0], ev.position[1],
                    ev.position[2], ev.direction[0], ev.direction[1], ev.direction[2], ev.speed);
      if (hitsLog >= 2) Logf(LogLevel::Info, "hits: %s", b);
      if (hitsSeen.samples.size() < 12 || (ev.kind == ImpactEvent::Crash && hitsSeen.crash == 1))
        hitsSeen.samples.push_back(b);
    }
    for (const HealthEvent& ev : healthList) {
      std::snprintf(b, sizeof b, "tick %u health %#x (kind %d) %.4f -> %.4f", sim.tick(), ev.entity, ev.kind, ev.before,
                    ev.fraction);
      if (hitsLog >= 2) Logf(LogLevel::Info, "hits: %s", b);
      if (hitsSeen.samples.size() < 16) hitsSeen.samples.push_back(b);
    }
  };
  size_t propCount[3] = {0, 0, 0}, propMapOnes[3] = {0, 0, 0}, entMax = 0, entShieldMax = 0, unitMeshMax = 0;
  std::string propSample[3], entSample[2], unitMeshSample, carrySample, creatorSample;
  size_t carryMax = 0;
  std::map<std::string, size_t> entMeshes;
  double propSeconds = 0;
  size_t sndCount[3] = {0, 0, 0};
  std::string sndSample[2];
  size_t syncBeats = 0, syncBytes = 0;
  size_t fxCount[3] = {0, 0, 0};
  std::map<std::string, size_t> fxNames;
  std::string fxSample;
  size_t viewMax[4] = {0, 0, 0, 0};
  std::string viewSample[3];
  std::string lastSync;
  // --orders: lines "<tick> issue <command type number> <unit id>[,<unit id>...] [<x> <y> <z> | @<entity id>] [queue]",
  // "<tick> pause", "<tick> resume", "<tick> endgame", "<tick> callback <name>", "<tick> lua <one line of Lua run in
  // the sim state: a test building its case, not an order>", "<tick> focus <army 1-based | -1>" (the interface's
  // focus army request: Sim::RequestFocusArmy), "<tick> debug <army 1-based | -1> <sim console command>" (a
  // DebugCommand: Ctrl-Alt-B is "BlingBling"), "<tick> warp <unit id> <x> <y> <z>" (a WarpEntity with the unit's
  // own orientation: Alt-T); <tick> counts beats, paused ones included, and
  // the order is applied before the beat that follows; all as source 0. '#' starts a comment.
  std::multimap<uint32_t, std::string> orders;
  if (!o.orders.empty()) {
    std::ifstream f(o.orders);
    std::string line;
    while (std::getline(f, line)) {
      if (line.empty() || line[0] == '#') continue;
      size_t sp = line.find(' ');
      if (sp != std::string::npos) orders.insert({static_cast<uint32_t>(std::atoi(line.c_str())), line.substr(sp + 1)});
    }
  }
  CommandWriter writer(o.netMode.empty() ? 0 : o.netClient);
  std::map<std::string, int> ordersUnhandled;
  std::unique_ptr<NetGame> net;  // (--net: made below, before the first beat)
  std::vector<std::pair<std::vector<uint32_t>, std::string>> tracked;  // (issuegroup under MOHO64_PROFILE)
  auto giveOrders = [&] {
    CommandWriter& own = writer;
    auto range = orders.equal_range(static_cast<uint32_t>(done + paused));
    for (auto it = range.first; it != range.second; ++it) {
      char what[32] = "", ids[256] = "", tail[32] = "";
      int type = 0;
      float x = 0, y = 0, z = 0;
      const char* text = it->second.c_str();
      if (std::sscanf(text, "%31s", what) != 1) continue;
      // "<tick> claim <source> <an issue or issuegroup line>": that order written as another command source (--net)
      std::unique_ptr<CommandWriter> claimed;
      std::string claimText;
      if (!std::strcmp(what, "claim")) {
        int src = 0, at = 0;
        if (std::sscanf(text, "%*s %d %n", &src, &at) < 1 || at == 0 || !net) continue;
        claimed = std::make_unique<CommandWriter>(src);
        claimText = text + at;
        text = claimText.c_str();
        if (std::sscanf(text, "%31s", what) != 1) continue;
      }
      CommandWriter& writer = claimed ? *claimed : own;
      if (!std::strcmp(what, "pause")) writer.RequestPause();
      else if (!std::strcmp(what, "resume")) writer.Resume();
      else if (!std::strcmp(what, "endgame")) writer.EndGame();  // one more beat runs, then the game stands
      else if (!std::strcmp(what, "callback") && std::sscanf(text, "%*s %255s", ids) == 1) writer.LuaSimCallback(ids, {}, {});
      else if (!std::strcmp(what, "lua")) sim.RunString(text + 3, "@orders");  // a test's own Lua, straight into the sim state
      else if (!std::strcmp(what, "info")) {  // "<tick> info <unit id> <key> <value>": an info pair, as the interface sends it
        char key[64] = "", value[64] = "";
        unsigned long id = 0;
        if (std::sscanf(text, "%*s %lu %63s %63s", &id, key, value) == 3) writer.ProcessInfoPair(static_cast<uint32_t>(id), key, value);
      }
      else if (!std::strcmp(what, "debug")) {  // "<tick> debug <army, 1-based | -1> <text>": DoSimCommand <text>
        int army = 0, at = 0;
        if (std::sscanf(text, "%*s %d %n", &army, &at) >= 1 && at > 0)
          writer.DebugCommand(text + at, 0, 0, 0, army == -1 ? -1 : army - 1, {});
      }
      else if (!std::strcmp(what, "debugsel")) {  // "<tick> debugsel <army, 1-based> <blueprint> <text>": with those units selected
        int army = 0, at = 0;
        char bp[64] = "";
        if (std::sscanf(text, "%*s %d %63s %n", &army, bp, &at) >= 2 && at > 0) {
          std::vector<uint32_t> units;
          for (const Unit* u : sim.units())
            if (u->army && u->army->index == army && !u->dead && !u->destroyQueued && u->blueprint && !strcasecmp(bp, u->blueprint->id.c_str()))
              units.push_back(u->id);
          std::sort(units.begin(), units.end());
          writer.DebugCommand(text + at, 0, 0, 0, army - 1, units);
        }
      }
      else if (!std::strcmp(what, "warp")) {  // "<tick> warp <unit id> <x> <y> <z>": Alt-T's WarpEntity for one unit
        unsigned long id = 0;
        if (std::sscanf(text, "%*s %lu %f %f %f", &id, &x, &y, &z) == 4) {
          const Entity* e = sim.FindEntityById(static_cast<uint32_t>(id));
          const Quat q = e ? e->orientation : Quat{};
          writer.WarpEntity(static_cast<uint32_t>(id), q.w, q.x, q.y, q.z, x, y, z);
        }
      }
      else if (!std::strcmp(what, "focus")) {  // "<tick> focus <army, 1-based | -1>": the interface's SetFocusArmy
        int army = 0;
        if (std::sscanf(text, "%*s %d", &army) == 1) sim.RequestFocusArmy(army == -1 ? -1 : army - 1);
      }
      else if (!std::strcmp(what, "issuegroup")) {
        // "<tick> issuegroup <type> <army, 1-based> <blueprint | *> <x> <y> <z> [queue]": one order to every unit of the
        // army (of that blueprint) that stands finished, in id order, as a player's selection of them would give it
        // (docs/benchmarks.md B8; under MOHO64_PROFILE its latency is logged, Sim::ProfileTrackOrder)
        char bp[64] = "";
        int army = 0;
        if (std::sscanf(text, "%*s %d %d %63s %f %f %f %31s", &type, &army, bp, &x, &y, &z, tail) < 6) continue;
        std::vector<uint32_t> units;
        for (const Unit* u : sim.units())
          if (u->army && u->army->index == army && !u->dead && !u->destroyQueued && !u->beingBuilt && u->blueprint &&
              (!std::strcmp(bp, "*") || !strcasecmp(bp, u->blueprint->id.c_str())))
            units.push_back(u->id);
        std::sort(units.begin(), units.end());
        StreamIssueData d;
        d.type = type;
        d.target.type = 2;
        d.target.pos = {x, y, z};
        // MOHO64_ORDERS_FORM=<index>: the order with that formation, as a click gives it (E9's measure)
        if (const char* f = getenv("MOHO64_ORDERS_FORM")) d.formIndex = std::atoi(f);
        uint32_t id = writer.IssueCommand(units, d, std::strcmp(tail, "queue") != 0);
        Logf(LogLevel::Info, "orders: tick %u: command %#x type %d for %zu unit(s) of army %d", sim.tick(), id, type,
             units.size(), army);
        char w[96];
        std::snprintf(w, sizeof w, "type %d, %zu units of army %d (%s)", type, units.size(), army, bp);
        tracked.emplace_back(std::move(units), w);
      }
      else if (!std::strcmp(what, "issue")) {
        // (an entity target: "<tick> issue <type> <unit ids> @<entity id> [queue]")
        char at[32] = "";
        const bool onEntity = std::sscanf(text, "%*s %*d %*255s %31s", at) == 1 && at[0] == '@';
        int n = onEntity ? std::sscanf(text, "%*s %d %255s %*s %31s", &type, ids, tail) + 1
                         : std::sscanf(text, "%*s %d %255s %f %f %f %31s", &type, ids, &x, &y, &z, tail);
        if (n < 2) continue;
        std::vector<uint32_t> units;
        for (char* tok = std::strtok(ids, ","); tok; tok = std::strtok(nullptr, ","))
          units.push_back(static_cast<uint32_t>(std::strtoul(tok, nullptr, 0)));
        StreamIssueData d;
        d.type = type;
        if (onEntity) {
          d.target.type = 1;
          d.target.entity = static_cast<uint32_t>(std::strtoul(at + 1, nullptr, 0));
        } else if (n >= 5) {
          d.target.type = 2;
          d.target.pos = {x, y, z};
        }
        if (!std::strncmp(tail, "bp=", 3)) d.blueprint = tail + 3;  // (a Guard of a structure's place: the structure's blueprint)
        uint32_t id = writer.IssueCommand(units, d, std::strcmp(tail, "queue") != 0);
        Logf(LogLevel::Info, "orders: tick %u: command %#x type %d for %zu unit(s)", sim.tick(), id, type, units.size());
      }
      if (claimed) net->rogue += claimed->Take();
    }
    if (net) net->turn += writer.Take();  // (--net: to every copy through the lockstep, NetGame::Turn)
    else if (!writer.empty() && !ApplyCommands(sim, writer.Take(), &ordersUnhandled)) Logf(LogLevel::Error, "orders: a message was malformed");
    for (auto& [ids, w] : tracked) sim.ProfileTrackOrder(ids, w);
    tracked.clear();
  };
  int hostFocus = sim.focusArmy;  // the host's own copy, as the interface keeps one
  auto takeSync = [&] {
    if (sim.focusArmy != hostFocus) {  // the beat's Sync applied a requested focus army
      Logf(LogLevel::Info, "moho64: tick %u: focus army %d -> %d", sim.tick(), hostFocus == -1 ? -1 : hostFocus + 1,
           sim.focusArmy == -1 ? -1 : sim.focusArmy + 1);
      hostFocus = sim.focusArmy;
    }
    for (auto& b : sim.TakeSync()) {
      ++syncBeats;
      syncBytes += b.size();
      // the final score (FAF's score.lua, sent by its game-over listener): which sync table carried it
      if (o.view && b.find("ScoreAccum") != std::string::npos)
        Logf(LogLevel::Info, "view: sync table %zu (tick %u, %zu bytes) carries ScoreAccum%s", syncBeats, sim.tick(), b.size(),
             b.find("StatsToSend") != std::string::npos ? " and StatsToSend" : "");
      // the sources that met a cheat test (Sim::CheatsEnabled): FAF's UserSync.lua prints "<name> is cheating!"
      if (o.view && b.find("Cheaters") != std::string::npos)
        Logf(LogLevel::Info, "view: sync table %zu (tick %u) carries Cheaters", syncBeats, sim.tick());
      lastSync = std::move(b);
    }
    // --view: the print lines since the last take, each as the host's console would get it ([] around it, so that
    // spaces at its ends show)
    if (o.view)
      for (const std::string& line : sim.TakePrints())
        Logf(LogLevel::Info, "view: print tick %u [%s]", sim.tick(), line.c_str());
  };
  // The setup's own Sync (the original's beat 0, made by Start), taken before the first beat as a host does.
  if (ok) {
    takeSync();
    if (o.view) Logf(LogLevel::Info, "view: the setup's sync: %zu table(s), %zu bytes", syncBeats, syncBytes);
  }
  // MOHO64_FINGERPRINT=<file>: a line per beat for comparing two copies of the game (sim/fingerprint.h); beat 0 is
  // the state Start left. With a peer, the first beat the two differ at ends the run.
  std::unique_ptr<Fingerprint> fingerprint = ok ? Fingerprint::FromEnvironment(outSuffix) : nullptr;
  bool diverged = fingerprint && !fingerprint->Beat(sim, static_cast<uint32_t>(done));
  std::vector<EffectEvent> fx;  // the effects and sounds since they were last taken (taking them empties the sim's lists)
  std::vector<SoundEvent> snd;
  auto takeView = [&] {
    if (!o.view && !viewPrint) return;
    EffectEvents(sim, &fx);
    SoundEvents(sim, &snd);
    if (viewPrint) viewPrint->Beat(sim, static_cast<uint32_t>(done + paused), fx, snd);
  };
  if (ok && viewPrint) takeView();
  // MOHO64_GAMEPRINT=<file> / MOHO64_GAMEPRINT_COMPARE=<file>: the game's own fingerprint, the light form a played game
  // keeps and a replay of it compares with (sim/fingerprint.h, GameFingerprint). Reads only.
  std::unique_ptr<GameFingerprint> gamePrint = ok ? GameFingerprint::FromEnvironment(outSuffix) : nullptr;
  if (gamePrint) gamePrint->Beat(sim);
  // The events' list after each beat (and once now, for the setup's); a compared replay whose game fingerprint parts
  // gets one note "parting" with the verdict, at the tick it was found.
  bool partingNoted = false;
  auto noteParting = [&] {
    if (events && gamePrint && !partingNoted && gamePrint->verdict().kind == GameFingerprint::Verdict::Kind::Parts) {
      partingNoted = true;
      events->Note(sim.tick(), "parting", gamePrint->verdict().Text());
    }
  };
  auto eventsBeat = [&](double beatMs) {
    if (!events) return;
    noteParting();
    events->Beat(sim, beatMs);
  };
  eventsBeat(0);
  // MOHO64_ARMY_STATS=<file>: the armies' economy, buildings and army value every MOHO64_ARMY_STATS_EVERY ticks, and
  // their first moments (sim/army_stats.h; tools/procurve.py). Reads only: the game is the same with it as without.
  std::unique_ptr<ArmyStatsLog> armyStats = ok ? ArmyStatsLog::FromEnvironment(sim, outSuffix) : nullptr;
  // MOHO64_VIEW_READS=1 (a check): after every beat the reads of the simulation an interface makes between beats,
  // for every unit at once: UnitStateOf for each, ReclaimableAt at the first units, BuildSiteOf of one more unit
  // blueprint a beat, and once, before the first beat, BlueprintDisplays (the panels, the cursor and the building
  // ghost at their busiest; sim/sim_view.h). The game must play the same with them as without: compare
  // MOHO64_FINGERPRINT, its lua part too, of a run with and one without. The log says in how many beats the reads
  // ran a collection or changed the Lua heap. MOHO64_GC_DUE=<n> makes a collection due after every n-th beat (the
  // collector's threshold set to the heap, lua_gpg_gcdue), in a run with the reads and one without alike, so that
  // the reads meet a due collection whenever wanted.
  struct ViewReads {
    bool on = false;
    int due = 0;
    size_t beats = 0, collected = 0, changed = 0;
    long long bytes = 0;
    std::vector<std::string> unitBps;
    size_t nextBp = 0;
    std::vector<UnitView> kept, keptRecon;  // filled in place beat after beat (the views' memory reused)
    size_t viewsSame = 0, reconSame = 0;
  } vr;
  vr.on = getenv("MOHO64_VIEW_READS") && std::atoi(getenv("MOHO64_VIEW_READS")) > 0;
  vr.due = getenv("MOHO64_GC_DUE") ? std::atoi(getenv("MOHO64_GC_DUE")) : 0;
  auto viewReads = [&](bool first) {
    lua_State* L = sim.L();
    if (!L) return;
    if (vr.due > 0 && !first && sim.tick() % static_cast<uint32_t>(vr.due) == 0) lua_gpg_gcdue(L);
    if (!vr.on) return;
    size_t heap0 = 0, thr0 = 0, heap1 = 0, thr1 = 0;
    lua_gpg_gcbytes(L, &heap0, &thr0);
    if (first) {
      std::vector<BlueprintDisplay> bd;
      BlueprintDisplays(sim, &bd);
      for (const BlueprintDisplay& d : bd)
        if (d.kind == 0) vr.unitBps.push_back(d.id);
    }
    std::vector<UnitView> units;
    UnitViews(sim, &units);
    // The views filled in place into a vector kept from beat to beat must be the fresh ones, field for field; and
    // with an army (each in turn) each view's recon must be ReconOf's answer and everything else the same.
    UnitViews(sim, &vr.kept);
    const int reconArmy = sim.armies().empty() ? 0 : static_cast<int>(sim.tick() % sim.armies().size()) + 1;
    UnitViews(sim, reconArmy, &vr.keptRecon);
    bool same = vr.kept == units && vr.keptRecon.size() == units.size();
    for (size_t i = 0; same && i < units.size(); ++i) {
      UnitView r = vr.keptRecon[i];
      same = r.recon == ReconOf(sim, reconArmy, r.id);
      r.recon = 0;
      same = same && r == units[i];
    }
    if (!same) {
      Logf(LogLevel::Error, "moho64 MOHO64_VIEW_READS: UnitViews filled in place (or with army %d's recon) differs from "
                            "a fresh one at beat %u (%zu units)", reconArmy, sim.tick(), units.size());
      fprintf(stderr, "moho64 MOHO64_VIEW_READS: UnitViews in place differs at beat %u\n", sim.tick());
      abort();
    }
    vr.viewsSame += units.size();
    vr.reconSame += units.size();
    for (const UnitView& u : units) {
      UnitStateView st;
      UnitStateOf(sim, u.id, &st);
    }
    for (size_t i = 0; i < units.size() && i < 8; ++i) {
      ReclaimableView rv;
      ReclaimableAt(sim, units[i].position, 5.0f, &rv);
    }
    if (!units.empty() && !vr.unitBps.empty()) {
      float site[3];
      bool can = false;
      BuildSiteOf(sim, vr.unitBps[vr.nextBp++ % vr.unitBps.size()], units[0].position, site, &can);
    }
    lua_gpg_gcbytes(L, &heap1, &thr1);
    ++vr.beats;
    if (thr1 != thr0) {
      if (vr.collected++ < 10)
        Logf(LogLevel::Info, "view reads: tick %u: a collection ran in the reads (heap %zu -> %zu, threshold %zu -> %zu)",
             sim.tick(), heap0, heap1, thr0, thr1);
    } else if (heap1 != heap0) {
      if (vr.changed++ < 10)
        Logf(LogLevel::Info, "view reads: tick %u: the reads changed the heap by %lld bytes", sim.tick(),
             static_cast<long long>(heap1) - static_cast<long long>(heap0));
      vr.bytes += static_cast<long long>(heap1) - static_cast<long long>(heap0);
    }
  };
  if (ok) viewReads(true);
  struct SnapCheck {
    size_t places = 0, placeDiffs = 0, placeYes = 0, reclaims = 0, reclaimDiffs = 0, reclaimFound = 0;
    size_t rays = 0, rayFound = 0, raySame = 0, rayDiffs = 0;  // ReclaimableOnRay at the places found
    size_t masked = 0, maskedFound = 0, maskHid = 0;  // (with MOHO64_DEBUG_PROPSSEEN: lookups with an army mask)
    double liveMs = 0, snapMs = 0;
    std::vector<const BlueprintInfo*> unitBps;
    std::mt19937 rng{20261103u};  // (the check's own: the game's stream is not touched)
  } sc;
  const int snapTests = getenv("MOHO64_SNAPSHOT_TESTS") ? std::atoi(getenv("MOHO64_SNAPSHOT_TESTS")) : 200;
  if (ok && snapMode >= 2)
    for (int i = 0; i < sim.blueprints().EntityCount(); ++i) {
      const BlueprintInfo* bp = sim.blueprints().ByEntityIndex(i);
      if (bp && bp->kind == BpKind::Unit && sim.blueprints().Find(bp->id) == bp) sc.unitBps.push_back(bp);
    }
  auto checkSnapshots = [&] {
    if (snapMode > 0 && sim.tick() % 3000 == 0) {  // (the cost as the game grows)
      static SyncSnapshots::Costs was;
      const SyncSnapshots::Costs c = sim.snapshots().costs();
      const uint64_t n = c.updates - was.updates;
      if (n)
        Logf(LogLevel::Info, "snapshots: tick %u: %.4f ms a beat since the last line (units %.4f, reclaim %.4f), the last %.4f; "
             "%zu structures, %zu reclaimable props, %zu units",
             sim.tick(), (c.totalMs - was.totalMs) / n, (c.unitsMsTotal - was.unitsMsTotal) / n, (c.reclaimMsTotal - was.reclaimMsTotal) / n,
             c.lastMs, c.structures, c.reclaimables, sim.units().size());
      was = c;
    }
    if (snapMode < 2 || sc.unitBps.empty() || !sim.map()) return;
    auto P = sim.snapshots().Placement();
    auto R = sim.snapshots().Reclaim();
    if (!P || !R) return;
    auto u01 = [&] { return static_cast<float>(sc.rng() & 0xffffff) / 16777216.0f; };
    const float W = static_cast<float>(sim.map()->width()), H = static_cast<float>(sim.map()->height());
    using Clock = std::chrono::steady_clock;
    for (int i = 0; i < snapTests; ++i) {
      const BlueprintInfo* bp = sc.unitBps[sc.rng() % sc.unitBps.size()];
      float x = 0, z = 0;
      const unsigned kind = sc.rng() % 4;
      if (kind == 1 && !sim.deposits.empty()) {
        const ResourceDeposit& d = sim.deposits[sc.rng() % sim.deposits.size()];
        x = (d.x0 + d.x1) * 0.5f + (u01() - 0.5f) * 8, z = (d.z0 + d.z1) * 0.5f + (u01() - 0.5f) * 8;
      } else if (kind >= 2 && !sim.units().empty()) {
        const Unit* u = sim.units()[sc.rng() % sim.units().size()];
        x = u->position.x + (u01() - 0.5f) * 28, z = u->position.z + (u01() - 0.5f) * 28;
      } else {
        x = u01() * (W + 40) - 20, z = u01() * (H + 40) - 20;
      }
      if (sc.rng() % 4 == 0) x = std::floor(x) + 0.5f, z = std::floor(z) + 0.5f;  // (the cursor on a cell's centre)
      const float at[3] = {x, 0, z};
      float s1[3] = {0, 0, 0}, s2[3] = {0, 0, 0};
      bool c1 = false, c2 = false;
      const auto t0 = Clock::now();
      const bool r1 = BuildSiteOf(sim, bp->id, at, s1, &c1);
      const auto t1 = Clock::now();
      PlacementQuery q;
      q.blueprint = bp->id;
      q.position[0] = x, q.position[2] = z;
      const bool r2 = BuildSiteOf(*P, q, s2, &c2);
      const auto t2 = Clock::now();
      sc.liveMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
      sc.snapMs += std::chrono::duration<double, std::milli>(t2 - t1).count();
      ++sc.places;
      sc.placeYes += c1;
      if (r1 != r2 || c1 != c2 || std::memcmp(s1, s2, sizeof s1) != 0) {
        if (sc.placeDiffs++ < 40)
          Logf(LogLevel::Info, "snapshots: tick %u: %s at %.3f %.3f: live %d %d (%.4f %.4f %.4f), copy %d %d (%.4f %.4f %.4f)",
               sim.tick(), bp->id.c_str(), x, z, r1, c1, s1[0], s1[1], s1[2], r2, c2, s2[0], s2[1], s2[2]);
      }
    }
    for (int i = 0; i < snapTests; ++i) {
      float x = 0, z = 0;
      if (sc.rng() % 4 != 0 && !sim.props.empty()) {
        const Prop* p = sim.props[sc.rng() % sim.props.size()];
        x = p->position.x + (u01() - 0.5f) * 12, z = p->position.z + (u01() - 0.5f) * 12;
      } else {
        x = u01() * W, z = u01() * H;
      }
      static const float kWithin[4] = {0.0f, 0.5f, 2.0f, 5.0f};
      const float within = kWithin[sc.rng() % 4];
      const float at[3] = {x, 0, z};
      // (Sim::collectPropsSeen: three lookups in four pass an army mask, one army's or a random set's, and the
      // lookup without it is made too, to count what the mask hid; the draws only while the sets are kept)
      uint32_t mask = 0;
      if (sim.collectPropsSeen && !sim.armies().empty()) {
        const uint32_t na = static_cast<uint32_t>(std::min<size_t>(sim.armies().size(), 32));
        const uint32_t pick = sc.rng() % 4;
        if (pick == 1 || pick == 2) mask = 1u << (sc.rng() % na);
        else if (pick == 3) mask = static_cast<uint32_t>(sc.rng()) & (na >= 32 ? 0xffffffffu : (1u << na) - 1u);
      }
      ReclaimableView a, b;
      const auto t0 = Clock::now();
      const bool r1 = ReclaimableAt(sim, at, within, &a, mask);
      const auto t1 = Clock::now();
      const bool r2 = ReclaimableAt(*R, at, within, &b, mask);
      if (mask) {
        ++sc.masked;
        sc.maskedFound += r1;
        ReclaimableView c;
        if (ReclaimableAt(*R, at, within, &c) && (!r2 || c.id != b.id)) ++sc.maskHid;
      }
      const auto t2 = Clock::now();
      sc.liveMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
      sc.snapMs += std::chrono::duration<double, std::milli>(t2 - t1).count();
      ++sc.reclaims;
      sc.reclaimFound += r1;
      const bool same = r1 == r2 && (!r1 || (a.id == b.id && a.blueprint == b.blueprint &&
                                              std::memcmp(a.position, b.position, sizeof a.position) == 0 &&
                                              a.sizeX == b.sizeX && a.sizeZ == b.sizeZ &&
                                              std::memcmp(a.centre, b.centre, sizeof a.centre) == 0 &&
                                              std::memcmp(a.half, b.half, sizeof a.half) == 0 &&
                                              std::memcmp(a.turn, b.turn, sizeof a.turn) == 0));
      if (r1) {  // (a view from above, tilted, at 0.9 of the way to the found one's edge, over ground 12 lower: the ray must find a prop there, live and copy the same)
        const float tilt = 0.2f + 0.6f * static_cast<float>(sc.reclaims % 7) / 7, away = 30.0f + 10.0f * static_cast<float>(sc.reclaims % 9);
        Vec3 ax[3];
        BoxAxes(Quat{a.turn[0], a.turn[1], a.turn[2], a.turn[3]}, ax);
        const float out = a.half[0] * (sc.reclaims % 2 ? 0.9f : -0.9f);
        const float aim[3] = {a.centre[0] + ax[0].x * out, a.centre[1] + ax[0].y * out, a.centre[2] + ax[0].z * out};
        ReclaimRay ray{{aim[0], aim[1] + away * std::cos(tilt), aim[2] + away * std::sin(tilt)},
                       {0, -std::cos(tilt), -std::sin(tilt)}, 0.002f, away + 12 / std::cos(tilt)};
        ReclaimableView c, d;
        const bool g1 = ReclaimableOnRay(sim, ray, &c, mask), g2 = ReclaimableOnRay(*R, ray, &d, mask);
        ++sc.rays, sc.rayFound += g1, sc.raySame += g1 && c.id == a.id;
        if ((g1 != g2 || (g1 && c.id != d.id)) || !g1) ++sc.rayDiffs;
      }
      if (!same && sc.reclaimDiffs++ < 40)
        Logf(LogLevel::Info,
             "snapshots: tick %u: reclaim at %.3f %.3f within %.1f: live %d %#x %s (%.4f %.4f) %.3f x %.3f, copy %d %#x %s "
             "(%.4f %.4f) %.3f x %.3f",
             sim.tick(), x, z, within, r1, a.id, a.blueprint.c_str(), a.position[0], a.position[2], a.sizeX, a.sizeZ, r2,
             b.id, b.blueprint.c_str(), b.position[0], b.position[2], b.sizeX, b.sizeZ);
    }
  };
  if (ok && !o.netMode.empty() && !(net = NetGame::Connect(o))) ok = false;
  bool streamEnded = false;  // (logged once; MOHO64_PAST_END plays on after it)
  auto endOfStream = [&] {
    if (!streamEnded)
      Logf(LogLevel::Info, "moho64: the replay's command stream ended after %u beats (tick %u)", stream.beats(), sim.tick());
    streamEnded = true;
    return !getenv("MOHO64_PAST_END");
  };
  while (ok && !diverged && done < o.ticks) {
    if (playStream) {
      // A stream whose last message is an Advance is at its end after that beat: no further beat comes from it, as
      // with a stream that ends between beats (seen 2026-11-04: two 6v6 replays ran on to tick 97k / 176k).
      if (stream.AtEnd()) {
        if (endOfStream()) break;
      } else {
        MOHO_ZONE("commands in");
        if (!stream.ApplyUntilAdvance(sim) && endOfStream()) break;
      }
    }
    giveOrders();
    if (net && !net->Turn(sim, &ordersUnhandled)) break;
    if (sim.Paused()) {
      sim.PausedBeat();
      takeSync();
      takeHits();
      takePropsSeen();
      takeUpgrades();
      ++paused;
      if (fingerprint && !fingerprint->Beat(sim, static_cast<uint32_t>(done + paused))) diverged = true;
      if (gamePrint) gamePrint->Beat(sim);
      if (viewPrint) takeView();  // (a paused beat's events are then not in the counts --view logs at the end)
      eventsBeat(0);
      if (net) net->After(sim, static_cast<uint32_t>(done + paused));
      if (diverged || (sim.frozen && (stream.AtEnd() || !playStream))) break;
      continue;
    }
    // (the beat's time, for the events' long_beat: measured only with MOHO64_EVENTS)
    const auto beatStart = events ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    sim.Tick();
    const double beatMs =
        events ? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - beatStart).count() : 0.0;
    takeSync();
    takeHits();
    takePropsSeen();
    takeUpgrades();
    ++done;
    if (beatsDone) beatsDone->store(done, std::memory_order_release);
    MOHO_ZONE_N(afterZone, "host: after the beat");
    if (fingerprint && !fingerprint->Beat(sim, static_cast<uint32_t>(done + paused))) {
      diverged = true;
      break;
    }
    if (saveAt && asHost && o.view && sim.tick() <= static_cast<uint32_t>(std::atoi(saveAt))) hostModel.Take(sim);
    if (saveAt && asHost && std::strchr(saveAt, ':') && sim.tick() == static_cast<uint32_t>(std::atoi(saveAt))) {
      const std::string file = std::strchr(saveAt, ':') + 1, key = file + ".key";
      const auto s0 = std::chrono::steady_clock::now();
      auto secs = [&s0] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - s0).count(); };
      SaveError why;
      LoadedGame game;
      {
        const simheap::InGame inGame(&sim);
        simheap::SetRoot(1, new CommandStream(stream));  // (for MOHO64_LOAD)
      }
      if (!SaveGame(sim, file, key, "text", "data", &why)) {
        Logf(LogLevel::Error, "saved game: not saved: %s", why.text.c_str());
        return 1;
      }
      const double savedS = secs();
      const std::vector<uint8_t> keyForms = KeyForms(key);  // (read here: what reading it leaves in the stack, the checks write over)
      // the whole file proved while the game runs; a copy changed in its middle, or cut, is refused
      const bool good = CheckSavedGame(file, key, &why);
      const double checkS = secs() - savedS;
      std::string copy = hostfs::ReadFile(file).value_or("");
      const std::string bad = file + ".bad";
      copy[copy.size() / 2] ^= 1;
      hostfs::WriteFile(bad, copy);
      SaveError changed, cut;
      const bool passed = CheckSavedGame(bad, key, &changed);
      copy[copy.size() / 2] ^= 1;
      hostfs::WriteFile(bad, std::string_view(copy).substr(0, copy.size() - 1));
      const bool passedCut = CheckSavedGame(bad, key, &cut);
      // (ui request 80) Nothing of the key may lie in this thread's stack behind ReadSavedGame, which reads the key, proves
      // the seal with it and returns at once (the whole file's check goes on to work that writes over what the seal left;
      // with pack::Wipe taken out for a trial, this search found the key once here and not at all behind the checks).
      // MOHO64_SAVE_KEYTEST=plant: one is left there first, to see that the search sees.
      std::string readText;
      SaveError readWhy;
      const bool readOk = ReadSavedGame(file, key, &readText, &readWhy);
      if (const char* v = getenv("MOHO64_SAVE_KEYTEST"); v && !std::strcmp(v, "plant")) PlantKeyOnStack(keyForms);
      const int keyFound = KeyOnStack(keyForms);
      std::error_code ec;
      std::filesystem::remove(bad, ec);
      if (!good || !readOk || readText != "text" || passed || passedCut || changed.code != SaveError::NotOurs || cut.code != SaveError::NotOurs) {
        Logf(LogLevel::Error, "saved game: the check of the whole file FAILED: %d %d %d %s", good, passed, passedCut, why.text.c_str());
        return 1;
      }
      Logf(LogLevel::Info, "saved game: checked in %.2f s; a changed and a cut copy are refused", checkS);
      if (keyFound > 0) {
        Logf(LogLevel::Error, "saved game: the key lies in this thread's stack %d time(s)", keyFound);
        if (!getenv("MOHO64_SAVE_KEYTEST")) return 1;
      } else if (keyFound == 0) {
        Logf(LogLevel::Info, "saved game: nothing of the key lies in this thread's stack");
      }
      const double endS = secs();
      simOwned.reset();
      const double endedS = secs();
      if (!LoadGame(file, key, &vfs, &game, &why) || game.sim.get() != &sim || game.text != "text" || game.data != "data") {
        Logf(LogLevel::Error, "saved game: not loaded: %s", why.text.c_str());
        return 1;
      }
      simOwned = std::move(game.sim);
      size_t news = 0;
      for (const std::string& s : game.sync) news += s.size();
      Logf(LogLevel::Info, "saved game: tick %u: saved in %.2f s, ended in %.2f s, loaded in %.2f s; %zu bytes of news from OnPostLoad",
           sim.tick(), savedS, endedS - endS, secs() - endedS, news);
      if (o.view) {
        HostModel again;
        again.Take(sim);
        const std::string differs = again.Differs(hostModel);
        Logf(LogLevel::Info, "saved game: the host knew %s", hostModel.Counts().c_str());
        Logf(LogLevel::Info, "saved game: told again  %s: %s%s", again.Counts().c_str(), differs.empty() ? "THE SAME" : "DIFFERENT:", differs.c_str());
        for (const auto& [id, e] : hostModel.effects) {
          const auto it = again.effects.find(id);
          if (it != again.effects.end() && it->second == e) continue;
          Logf(LogLevel::Info, "saved game: the first effect that differs: %u %s (%zu calls, told again %zu)", id, e[0].c_str(), e.size(),
               it == again.effects.end() ? size_t{0} : it->second.size());
          break;
        }
      }
    }
    if (saveAt && inBlock && sim.tick() == static_cast<uint32_t>(std::atoi(saveAt)) && std::strchr(saveAt, ':')) {
      const auto s0 = std::chrono::steady_clock::now();
      // MOHO64_SAVE_GC=1: a collection first; the scripts see it (sim/saved_game.cpp SaveGame)
      if (const char* v = getenv("MOHO64_SAVE_GC"); v && *v == '1')
        for (int i = 0; i < 2; ++i) lua_setgcthreshold(sim.L(), 0);  // (the cycle under way ends, then a whole one)
      const double gcS = std::chrono::duration<double>(std::chrono::steady_clock::now() - s0).count();
      sim.BeforeSave();
      simheap::SetRoot(0, &sim);
      simheap::SetRoot(1, &stream);
      if (getenv("MOHO64_SAVE_AUDIT"))
        if (FILE* f = std::fopen(getenv("MOHO64_SAVE_AUDIT"), "w")) {
          simheap::Audit(f);
          std::fclose(f);
        }
      const char* why = "";
      const bool saved = simheap::Write(std::strchr(saveAt, ':') + 1, saveKey, "", &why);
      Logf(LogLevel::Info, "simheap: tick %u saved: %s%s, %zu MB in use, collection %.2f s, %.2f s in all", sim.tick(),
           saved ? "ok" : "FAILED: ", why, simheap::GetStats().spans / 16, gcS, std::chrono::duration<double>(std::chrono::steady_clock::now() - s0).count());
    }
    if (gamePrint) gamePrint->Beat(sim);
    eventsBeat(beatMs);
    if (net) net->After(sim, static_cast<uint32_t>(done + paused));
    if (armyStats) armyStats->Beat(sim, playStream ? &stream : nullptr);
    viewReads(false);
    checkSnapshots();
    // MOHO64_DESCRIBE=<unit id>[,<id>...][@<tick>[-<tick>]][/<every>] (the debugger's step B, sim/describe.h): at the
    // end of the beats asked for, DescribeUnitText of those units goes to the log as "describe:" lines. Ids in decimal
    // or 0x hex; spread<N> names N units spread evenly over the live ones of that beat (a check of the call on many
    // kinds at once). Without a range every <every>-th tick (default 100); with one, every <every>-th tick in it
    // (default every tick). MOHO64_DESCRIBE_TIME=<tick>: at the end of that tick, 10,000 calls over its live units in
    // turn, timed (the call alone, then with the text). Reads only: the game is the same with it as without (compare
    // MOHO64_FINGERPRINT, its lua part too, of a run with and one without).
    {
      struct DescribeAsk {
        bool on = false;
        std::vector<uint32_t> ids;
        size_t spread = 0;
        uint32_t from = 0, to = 0xffffffffu, every = 100;
        long timeAt = -1;
      };
      static const DescribeAsk ask = [] {
        DescribeAsk a;
        if (const char* t = getenv("MOHO64_DESCRIBE_TIME")) a.timeAt = std::atol(t);
        const char* v = getenv("MOHO64_DESCRIBE");
        if (!v || !*v) return a;
        std::string s = v, list = s, range, step;
        const size_t at = s.find('@'), sl = s.find('/');
        list = s.substr(0, std::min(at, sl));
        if (at != std::string::npos) range = s.substr(at + 1, sl == std::string::npos || sl < at ? std::string::npos : sl - at - 1);
        if (sl != std::string::npos) step = s.substr(sl + 1);
        for (size_t p = 0; p < list.size();) {
          size_t q = list.find(',', p);
          if (q == std::string::npos) q = list.size();
          const std::string tok = list.substr(p, q - p);
          if (tok.rfind("spread", 0) == 0) a.spread = static_cast<size_t>(std::strtoul(tok.c_str() + 6, nullptr, 10));
          else if (!tok.empty()) a.ids.push_back(static_cast<uint32_t>(std::strtoul(tok.c_str(), nullptr, 0)));
          p = q + 1;
        }
        if (!range.empty()) {
          a.every = 1;
          const size_t dash = range.find('-');
          a.from = static_cast<uint32_t>(std::strtoul(range.c_str(), nullptr, 10));
          a.to = dash == std::string::npos ? a.from : static_cast<uint32_t>(std::strtoul(range.c_str() + dash + 1, nullptr, 10));
        }
        if (!step.empty()) a.every = std::max<uint32_t>(1, static_cast<uint32_t>(std::strtoul(step.c_str(), nullptr, 10)));
        a.on = !a.ids.empty() || a.spread > 0;
        Logf(LogLevel::Info, "describe: %zu unit(s)%s, ticks %u-%u every %u", a.ids.size(),
             a.spread ? " + a spread over the live ones" : "", a.from, a.to, a.every);
        return a;
      }();
      const uint32_t tick = sim.tick();
      if (ask.on && tick >= ask.from && tick <= ask.to && (tick - ask.from) % ask.every == 0) {
        std::vector<uint32_t> ids = ask.ids;
        const std::vector<Unit*>& live = sim.units();
        for (size_t i = 0; i < ask.spread && !live.empty() && i < live.size(); ++i)
          ids.push_back(live[i * live.size() / std::min(ask.spread, live.size())]->id);
        for (uint32_t id : ids) {
          UnitDescription d;
          if (!DescribeUnit(sim, id, &d)) {
            Logf(LogLevel::Info, "describe: tick %u unit 0x%x: no such unit", tick, id);
            continue;
          }
          const std::string text = DescribeUnitText(d);
          for (size_t p = 0; p < text.size();) {
            size_t q = text.find('\n', p);
            if (q == std::string::npos) q = text.size();
            Logf(LogLevel::Info, "describe: %s", text.substr(p, q - p).c_str());
            p = q + 1;
          }
        }
      }
      if (ask.timeAt >= 0 && tick == static_cast<uint32_t>(ask.timeAt) && !sim.units().empty()) {
        std::vector<uint32_t> ids;
        for (const Unit* u : sim.units()) ids.push_back(u->id);
        constexpr int kCalls = 10000;
        size_t sink = 0;
        UnitDescription d;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i) sink += DescribeUnit(sim, ids[static_cast<size_t>(i) % ids.size()], &d) ? d.commands.size() + 1 : 0;
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i)
          if (DescribeUnit(sim, ids[static_cast<size_t>(i) % ids.size()], &d)) sink += DescribeUnitText(d).size();
        const auto t2 = std::chrono::steady_clock::now();
        const double a = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const double b = std::chrono::duration<double, std::milli>(t2 - t1).count();
        Logf(LogLevel::Info, "describe: timing at tick %u over %zu live units: %d calls %.3f ms (%.3f us a call); with the "
             "text %.3f ms (%.3f us a call) [sink %zu]", tick, ids.size(), kCalls, a, a * 1000.0 / kCalls, b,
             b * 1000.0 / kCalls, sink);
      }
    }
    // MOHO64_DEBUG_RECONGRID=<n> (render REQUESTS 38): at beat 1 and every 600th, for every army and each water
    // kind, ReconGrid's n x n grid against n x n ReconAt calls at the same points (the renderer's sight grid's
    // floats): the cells that differ, and the time of both
    static const int rgCells = getenv("MOHO64_DEBUG_RECONGRID") ? std::atoi(getenv("MOHO64_DEBUG_RECONGRID")) : 0;
    if (rgCells > 0 && sim.map() && (sim.tick() == 1 || sim.tick() % 600 == 0)) {
      const float mw = static_cast<float>(sim.map()->width()), mh = static_cast<float>(sim.map()->height());
      std::vector<uint8_t> grid;
      for (int army = 1; army <= static_cast<int>(sim.armies().size()); ++army)
        for (int water = 0; water <= 2; ++water) {
          const auto t0 = std::chrono::steady_clock::now();
          ReconGrid(sim, army, rgCells, rgCells, &grid, water);
          const auto t1 = std::chrono::steady_clock::now();
          size_t differ = 0, set = 0;
          uint32_t orBits = 0;
          for (int z = 0; z < rgCells; ++z)
            for (int x = 0; x < rgCells; ++x) {
              const float at[3] = {(static_cast<float>(x) + 0.5f) * mw / static_cast<float>(rgCells), 0,
                                   (static_cast<float>(z) + 0.5f) * mh / static_cast<float>(rgCells)};
              const uint32_t r = ReconAt(sim, army, at, water);
              const uint8_t g = grid[static_cast<size_t>(z) * static_cast<size_t>(rgCells) + static_cast<size_t>(x)];
              if (r != g) {
                if (differ++ < 3)
                  Logf(LogLevel::Info, "recongrid: tick %u army %d water %d cell %d,%d: ReconAt %u, ReconGrid %u", sim.tick(),
                       army, water, x, z, r, g);
              }
              set += r != 0;
              orBits |= r;
            }
          const auto t2 = std::chrono::steady_clock::now();
          Logf(LogLevel::Info, "recongrid: tick %u army %d water %d: %d x %d cells, %zu differ (%zu set, bits %#x); ReconGrid %.3f ms, "
               "the calls %.3f ms", sim.tick(), army, water, rgCells, rgCells, differ, set, orBits,
               std::chrono::duration<double, std::milli>(t1 - t0).count(), std::chrono::duration<double, std::milli>(t2 - t1).count());
        }
    }
    // MOHO64_DEBUG_GROUNDSEEN=<n>: GroundSeen (the lobby option FogOfWar "unexplored") against a count of its own: every beat's
    // ReconGrid of every army joined up here. "never in sight" must be 0: a place GroundSeen names that no beat saw; "not
    // yet" are places seen only in the beats between two of the army's turns. Said at every 600th beat.
    static const int gsCells = getenv("MOHO64_DEBUG_GROUNDSEEN") ? std::atoi(getenv("MOHO64_DEBUG_GROUNDSEEN")) : 0;
    if (gsCells > 0 && sim.map()) {
      static std::vector<std::vector<uint8_t>> own;
      own.resize(sim.armies().size());
      std::vector<uint8_t> grid, seen;
      for (size_t a = 0; a < own.size(); ++a) {
        const int army = static_cast<int>(a) + 1;
        ReconGrid(sim, army, gsCells, gsCells, &grid);
        size_t now = 0;
        for (uint8_t g : grid) now += (g & kReconSeenNow) != 0;
        own[a].resize(grid.size(), 0);
        if (now < grid.size())
          for (size_t i = 0; i < grid.size(); ++i) own[a][i] |= (grid[i] & kReconSeenNow) != 0;
        if (sim.tick() % 600) continue;
        const auto t0 = std::chrono::steady_clock::now();
        const bool kept = GroundSeen(sim, army, gsCells, gsCells, &seen);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        size_t both = 0, never = 0, notYet = 0;
        for (size_t i = 0; i < seen.size() && i < own[a].size(); ++i) both += seen[i] && own[a][i], never += seen[i] && !own[a][i], notYet += !seen[i] && own[a][i];
        Logf(LogLevel::Info, "groundseen: tick %u army %d: %s, %zu cells of %zu seen now, %zu ever, %zu never in sight, %zu not yet; %.3f ms",
             sim.tick(), army, kept ? "kept" : "not kept", now, grid.size(), both, never, notYet, ms);
      }
    }
    takeView();
    if (o.view) {  // the live frame's extras: the most seen at one beat, and one sample of each
      std::vector<UnitPose> poses;
      std::vector<ProjectileView> shots;
      std::vector<BeamView> beamViews;
      UnitPoses(sim, &poses);
      ProjectileViews(sim, &shots);
      BeamViews(sim, &beamViews);
      for (const EffectEvent& ev : fx) {
        ++fxCount[ev.kind];
        ++fxNames[ev.name];
        if (fxSample.empty() && ev.kind == EffectEvent::Create && ev.entity != 0xffffffff && ev.bone >= 0) {
          char fb[320];
          std::snprintf(fb, sizeof fb, "tick %u effect %u %s %s army %d on %#x bone %d at %.2f %.2f %.2f turn %.3f %.3f %.3f %.3f",
                        sim.tick(), ev.id, ev.name.c_str(), ev.blueprint.c_str(), ev.army, ev.entity, ev.bone, ev.position[0],
                        ev.position[1], ev.position[2], ev.orientation[0], ev.orientation[1], ev.orientation[2],
                        ev.orientation[3]);
          fxSample = fb;
        }
      }
      static const bool soundLog = getenv("MOHO64_SOUND_LOG") != nullptr;
      for (const SoundEvent& ev : snd) {
        // MOHO64_SOUND_LOG=1 (with --view): every world sound, in the interface host's own words (its
        // MOHOUI64_SOUND_LOG), so that a played-back game can be laid beside the live game's log
        if (soundLog && !ev.cue.empty())
          Logf(LogLevel::Info, "sound: tick %u %s entity %u army %d at %.0f %.0f %.0f: %s/%s", sim.tick(),
               ev.kind == SoundEvent::Play ? "play" : "loop", ev.entity, ev.army, ev.position[0], ev.position[1],
               ev.position[2], ev.bank.c_str(), ev.cue.c_str());
        ++sndCount[ev.kind == SoundEvent::Play ? 0 : (ev.cue.empty() && ev.rumbleCue.empty() ? 2 : 1)];
        if (sndSample[ev.kind].empty() && !ev.cue.empty()) {
          char sb[320];
          std::snprintf(sb, sizeof sb, "tick %u %s %s / %s on %#x (army %d) at %.1f %.1f %.1f", sim.tick(),
                        ev.kind == SoundEvent::Play ? "sound" : "loop", ev.bank.c_str(), ev.cue.c_str(), ev.entity, ev.army,
                        ev.position[0], ev.position[1], ev.position[2]);
          sndSample[ev.kind] = sb;
        }
      }
      {  // scenery and script-made entities
        std::vector<PropEvent> pe;
        const auto t0 = std::chrono::steady_clock::now();
        PropEvents(sim, &pe);
        propSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        for (const PropEvent& ev : pe) {
          ++propCount[ev.kind];
          if (ev.mapIndex >= 0) ++propMapOnes[ev.kind];
          if (propSample[ev.kind].empty()) {
            char pb[400];
            static const char* const kNames[] = {"made", "changed", "gone"};
            std::snprintf(pb, sizeof pb, "tick %u prop %#x %s (map index %d) %s mesh '%s' at %.2f %.2f %.2f quat %.3f %.3f %.3f %.3f scale %.2f",
                          sim.tick(), ev.id, kNames[ev.kind], ev.mapIndex, ev.blueprint.c_str(), ev.mesh.c_str(),
                          ev.position[0], ev.position[1], ev.position[2], ev.orientation[0], ev.orientation[1],
                          ev.orientation[2], ev.orientation[3], ev.scale[0]);
            propSample[ev.kind] = pb;
          }
        }
        std::vector<EntityView> ents;
        EntityViews(sim, &ents);
        size_t sh = 0;
        for (const EntityView& ev : ents) {
          if (ev.shield) ++sh;
          if (entMeshes.size() < 40 || entMeshes.count(ev.mesh)) ++entMeshes[ev.mesh];
          std::string& sample = entSample[ev.shield ? 1 : 0];
          if (sample.empty()) {
            char eb[400];
            std::snprintf(eb, sizeof eb, "tick %u %s %#x mesh '%s' army %d at %.2f %.2f %.2f scale %.2f draw scale %.2f on %#x bone %d viz %d %d %d %d",
                          sim.tick(), ev.shield ? "shield" : "entity", ev.id, ev.mesh.c_str(), ev.army, ev.position[0],
                          ev.position[1], ev.position[2], ev.scale[0], ev.drawScale, ev.parent, ev.parentBone, ev.vizFocus,
                          ev.vizAllies, ev.vizEnemies, ev.vizNeutrals);
            sample = eb;
          }
        }
        entMax = std::max(entMax, ents.size());
        entShieldMax = std::max(entShieldMax, sh);
        {  // the vision casters beside the units (the fog's circles): each new one once
          static std::set<uint32_t> told;
          std::vector<VisionCasterView> casters;
          VisionCasters(sim, &casters);
          for (const VisionCasterView& c : casters)
            if (told.insert(c.id).second)
              Logf(LogLevel::Info, "view: tick %u vision caster %#x army %d at %.1f %.1f radius %.0f%s", sim.tick(), c.id,
                   c.army, c.position[0], c.position[2], c.radius, c.enabled ? "" : " (disabled)");
        }
        std::vector<UnitView> uv;
        UnitViews(sim, &uv);
        size_t withMesh = 0;
        for (const UnitView& v : uv)
          if (!v.mesh.empty()) {
            ++withMesh;
            if (unitMeshSample.empty()) {
              char ub[300];
              std::snprintf(ub, sizeof ub, "tick %u unit %#x %s has mesh '%s' set", sim.tick(), v.id, v.blueprint.c_str(),
                            v.mesh.c_str());
              unitMeshSample = ub;
            }
          }
        unitMeshMax = std::max(unitMeshMax, withMesh);
        // ui 36: the beat with the most units on units (UnitView::attachedUnits, attach order); each child's
        // UnitView::parent must name its carrier
        size_t carried = 0;
        for (const UnitView& v : uv) carried += v.attachedUnits.size();
        if (carried > carryMax) {
          carryMax = carried;
          for (const UnitView& v : uv)
            if (v.attachedUnits.size() > 1 || (carrySample.empty() && !v.attachedUnits.empty())) {
              char cb[200];
              std::snprintf(cb, sizeof cb, "tick %u unit %#x %s carries %zu (of %zu units on units):", sim.tick(), v.id,
                            v.blueprint.c_str(), v.attachedUnits.size(), carried);
              carrySample = cb;
              for (uint32_t c : v.attachedUnits) {
                uint32_t p = 0;
                for (const UnitView& k : uv)
                  if (k.id == c) p = k.parent;
                std::snprintf(cb, sizeof cb, " %#x%s", c, p == v.id ? "" : " (parent differs)");
                carrySample += cb;
              }
              if (v.attachedUnits.size() > 1) break;
            }
        }
        for (const UnitView& v : uv)  // a UEF pod and its station or commander (GetAssistingUnitsList goes by it)
          if (creatorSample.empty() && v.creator != 0xffffffffu &&
              (v.blueprint == "xea3204" || v.blueprint == "uea0001" || v.blueprint == "uea0003")) {
            char cb[160];
            std::snprintf(cb, sizeof cb, "tick %u pod %#x %s: creator %#x, parent %#x", sim.tick(), v.id,
                          v.blueprint.c_str(), v.creator, v.parent);
            creatorSample = cb;
          }
      }
      size_t bones = 0;
      for (const auto& up : poses) bones += up.bones.size();
      char buf[256];
      if (poses.size() > viewMax[0]) {
        viewMax[0] = poses.size();
        viewMax[1] = bones;
        const UnitPose& up = poses.front();
        const BonePose& b = up.bones.front();
        std::snprintf(buf, sizeof buf, "tick %u unit %#x: %zu bones, bone %d at %.3f %.3f %.3f quat %.3f %.3f %.3f %.3f",
                      sim.tick(), up.id, up.bones.size(), b.bone, b.position[0], b.position[1], b.position[2],
                      b.orientation[0], b.orientation[1], b.orientation[2], b.orientation[3]);
        viewSample[0] = buf;
      }
      if (shots.size() > viewMax[2]) {
        viewMax[2] = shots.size();
        const ProjectileView& pv = shots.front();
        std::snprintf(buf, sizeof buf, "tick %u projectile %#x %s army %d at %.1f %.1f %.1f speed %.1f", sim.tick(), pv.id,
                      pv.blueprint.c_str(), pv.army, pv.position[0], pv.position[1], pv.position[2],
                      std::sqrt(pv.velocity[0] * pv.velocity[0] + pv.velocity[1] * pv.velocity[1] +
                                pv.velocity[2] * pv.velocity[2]));
        viewSample[1] = buf;
      }
      if (beamViews.size() > viewMax[3]) {
        viewMax[3] = beamViews.size();
        const BeamView& bv = beamViews.front();
        std::snprintf(buf, sizeof buf, "tick %u beam %#x %s unit %#x from %.1f %.1f %.1f to %.1f %.1f %.1f", sim.tick(),
                      bv.id, bv.blueprint.c_str(), bv.unit, bv.start[0], bv.start[1], bv.start[2], bv.end[0], bv.end[1],
                      bv.end[2]);
        viewSample[2] = buf;
      }
    }
  }
  if (ok && o.view) {
    Logf(LogLevel::Info, "view: most at one beat: %zu posed units (%zu bones), %zu projectiles, %zu beams", viewMax[0],
         viewMax[1], viewMax[2], viewMax[3]);
    for (const std::string& line : viewSample)
      if (!line.empty()) Logf(LogLevel::Info, "view: %s", line.c_str());
    Logf(LogLevel::Info, "view: effect events: %zu made, %zu calls on them, %zu ended", fxCount[0], fxCount[1], fxCount[2]);
    for (const auto& [name, n] : fxNames) Logf(LogLevel::Info, "view:   %s x%zu", name.c_str(), n);
    if (!fxSample.empty()) Logf(LogLevel::Info, "view: %s", fxSample.c_str());
    Logf(LogLevel::Info, "view: sound events: %zu played once, %zu loops set, %zu loops ended", sndCount[0], sndCount[1],
         sndCount[2]);
    for (const std::string& line : sndSample)
      if (!line.empty()) Logf(LogLevel::Info, "view: %s", line.c_str());
    Logf(LogLevel::Info, "view: prop events: %zu made, %zu changed (%zu of the map's), %zu gone (%zu of the map's); "
         "%zu props now; the list took %.3f ms a beat",
         propCount[0], propCount[1], propMapOnes[1], propCount[2], propMapOnes[2], sim.props.size(),
         done ? propSeconds * 1000.0 / done : 0.0);
    for (const std::string& line : propSample)
      if (!line.empty()) Logf(LogLevel::Info, "view: %s", line.c_str());
    Logf(LogLevel::Info, "view: script entities with a mesh: most at one beat %zu (%zu shields); units with a mesh set: %zu",
         entMax, entShieldMax, unitMeshMax);
    for (const auto& [name, n] : entMeshes) Logf(LogLevel::Info, "view:   %s (entity beats %zu)", name.c_str(), n);
    for (const std::string& line : entSample)
      if (!line.empty()) Logf(LogLevel::Info, "view: %s", line.c_str());
    if (!unitMeshSample.empty()) Logf(LogLevel::Info, "view: %s", unitMeshSample.c_str());
    if (!carrySample.empty()) Logf(LogLevel::Info, "view: %s", carrySample.c_str());
    if (!creatorSample.empty()) Logf(LogLevel::Info, "view: %s", creatorSample.c_str());
  }
  if (momentsObserver) {
    if (std::FILE* f = std::fopen(observeFile, "wb")) {
      for (const Moment& x : seenMoments.moments) WriteMoment(f, x);
      WriteFights(f, seenMoments);
      std::fclose(f);
    } else {
      Logf(LogLevel::Error, "moments: cannot write %s", observeFile);
    }
    Logf(LogLevel::Info, "moments: the game itself observed: %zu moments over %zu beats, %.4f ms a beat, at most %.3f ms",
         seenMoments.moments.size(), observeBeats, observeBeats ? observeMs / static_cast<double>(observeBeats) : 0.0, observeMost);
  }
  if (ok && sim.collectHits) {
    Logf(LogLevel::Info, "hits: %zu hits (%zu on shields, %zu credited to a weapon, %zu by beams), %zu impacts (%zu met "
         "nothing, %zu by beams, %zu crashes), %zu health changes; most in one beat: %zu hits (tick %u), %zu impacts "
         "(tick %u), %zu health (tick %u); taking them took %.4f ms a beat",
         hitsSeen.n[0], hitsSeen.shield, hitsSeen.credited, hitsSeen.beam, hitsSeen.n[1], hitsSeen.miss,
         hitsSeen.beamImpacts, hitsSeen.crash, hitsSeen.n[2], hitsSeen.most[0], hitsSeen.mostTick[0], hitsSeen.most[1],
         hitsSeen.mostTick[1], hitsSeen.most[2], hitsSeen.mostTick[2],
         done + paused ? hitsSeen.seconds * 1000.0 / (done + paused) : 0.0);
    for (const auto& [type, n] : hitsSeen.impactTypes) Logf(LogLevel::Info, "hits:   impact '%s' x%zu", type.c_str(), n);
    for (const auto& [type, n] : hitsSeen.damageTypes) Logf(LogLevel::Info, "hits:   damage '%s' x%zu", type.c_str(), n);
    for (const std::string& line : hitsSeen.samples) Logf(LogLevel::Info, "hits: %s", line.c_str());
  }
  if (fingerprint && !diverged) fingerprint->End(static_cast<uint32_t>(done + paused));
  if (gamePrint) gamePrint->End(sim);
  if (viewPrint && ok && !diverged) viewPrint->End(static_cast<uint32_t>(done + paused));
  if (events) {
    noteParting();
    events->End(sim);
  }
  // MOHO64_TALLY=1: the run's warnings and errors by kind with the game ticks they first and last came at (core/log.h,
  // LogTallyEntries: what a report of a played game carries), into the log
  if (const char* t = std::getenv("MOHO64_TALLY"); t && *t && *t != '0') {
    const std::vector<LogTallyEntry> kinds = LogTallyEntries();
    Logf(LogLevel::Info, "tally: %zu kind(s) of warning or error", kinds.size());
    for (const LogTallyEntry& k : kinds)
      Logf(LogLevel::Info, "tally: %d x %s, ticks %d..%d: %s", k.count, k.error ? "error" : "warning", k.firstTick, k.lastTick,
           k.message.c_str());
  }
  if (armyStats) armyStats->End(sim, playStream ? &stream : nullptr, static_cast<uint32_t>(done + paused));
  if (net) net->End(static_cast<uint32_t>(done + paused));
  if (snapMode > 0) {
    const SyncSnapshots::Costs c = sim.snapshots().costs();
    Logf(LogLevel::Info, "snapshots: %llu updates; the first %.2f ms, then %.4f ms a beat on average, the longest %.3f ms; "
         "the last: %zu structures, %zu reclaimable props, %.2f MB placement, %.2f MB reclaim",
         static_cast<unsigned long long>(c.updates), c.firstMs, c.updates > 1 ? (c.totalMs - c.firstMs) / (c.updates - 1) : 0.0,
         c.maxMs, c.structures, c.reclaimables, c.placementBytes / 1048576.0, c.reclaimBytes / 1048576.0);
    Logf(LogLevel::Info, "snapshots: of all their time (%.1f ms): the units %.1f ms, the reclaim copy %.1f ms", c.totalMs,
         c.unitsMsTotal, c.reclaimMsTotal);
    Logf(LogLevel::Info, "snapshots: of the reclaim copy: the walk over the props %.1f ms", c.scanMsTotal);
    Logf(LogLevel::Info, "snapshots: %zu prop changes not noted (MOHO64_SNAPSHOT_CHECK)", c.propsMissed);
    if (snapMode >= 2)
      Logf(LogLevel::Info, "snapshots: %zu placement tests (%zu can build), %zu differ; %zu reclaim lookups (%zu found), %zu "
           "differ; the live calls %.3f ms, the copies' %.3f ms in all", sc.places, sc.placeYes, sc.placeDiffs, sc.reclaims,
           sc.reclaimFound, sc.reclaimDiffs, sc.liveMs, sc.snapMs);
    if (snapMode >= 2)
      Logf(LogLevel::Info, "snapshots: %zu rays at the props found: %zu meet one, %zu the same one, %zu wrong (no prop, or copy and live differ)",
           sc.rays, sc.rayFound, sc.raySame, sc.rayDiffs);
    if (snapMode >= 2 && sim.collectPropsSeen)
      Logf(LogLevel::Info, "snapshots: of the reclaim lookups %zu passed an army mask (%zu found); in %zu the mask passed over "
           "the prop the lookup without it gives", sc.masked, sc.maskedFound, sc.maskHid);
  }
  if (propsSeenLog > 0) {
    const Sim::PropsSeenState& s = sim.propsSeen;
    Logf(LogLevel::Info, "propsseen: %llu beats, %.4f ms a beat on average, the longest %.3f ms; %llu wreck tests; %zu wrecks "
         "listed (%zu entries of grown sets); at the end %zu to test, %zu in the table; %zu wreck blueprints",
         static_cast<unsigned long long>(s.beats), s.beats ? s.totalMs / s.beats : 0.0, s.maxMs,
         static_cast<unsigned long long>(s.tested), psc.made, psc.grew, s.work.size(), s.armies.size(), s.wreckBps.size());
    for (const auto& [bp, yes] : s.wreckBps) Logf(LogLevel::Info, "propsseen: wreck blueprint %s", bp->id.c_str());
    if (propsSeenLog >= 2)
      Logf(LogLevel::Info, "propsseen: check: %llu wreck answers against ReconAt, %llu differ; %zu grid points, %zu differ; "
           "%zu wrecks listed first without their Create event", static_cast<unsigned long long>(s.verified),
           static_cast<unsigned long long>(s.mismatches), psc.gridPoints, psc.gridMismatches, psc.unpaired);
  }
  if (vr.on)
    Logf(LogLevel::Info, "view reads: %zu beats read; a collection ran in the reads of %zu, the heap changed in %zu (%lld bytes); "
                         "UnitViews in place equal to fresh ones for %zu unit views, each view's recon equal to ReconOf's for %zu",
         vr.beats, vr.collected, vr.changed, vr.bytes, vr.viewsSame, vr.reconSame);
  for (auto& [what, n] : ordersUnhandled) Logf(LogLevel::Warning, "orders: %s not carried out (x%d)", what.c_str(), n);
  if (ok && o.view) LogView(sim, syncBeats, syncBytes, lastSync);
  if (stream_ && playStream)
    Logf(LogLevel::Info, "moho64: command stream: %u messages, %u beats (%d paused)%s", stream.messages(),
         stream.beats(), paused, stream.hadError() ? ", with errors" : "");
  for (auto& [what, n] : stream.unhandled())
    Logf(LogLevel::Warning, "moho64: command stream: %s not carried out (x%d)", what.c_str(), n);
  if (stream.dropped())  // (the replay's client, by the game version's rules: sim/command_stream.cpp)
    Logf(LogLevel::Info, "moho64: command stream: %u messages not passed on by the replay's client (game version %d)",
         stream.dropped(), sim.gameVersion);
  if (trace::LayersOn()) {  // MOHO64_LAYERS: the overlay's layer times over the whole run (docs/profiling.md 7)
    std::vector<trace::LayerTime> layers;
    trace::TakeLayers(layers);
    for (const trace::LayerTime& t : layers)
      if (t.count)
        Logf(LogLevel::Info, "moho64: layer %d %-40s %10.1f ms in %7u (mean %.3f, longest %.2f)", static_cast<int>(t.layer),
             t.name, t.ms, t.count, t.ms / t.count, t.maxMs);
  }
#ifdef MOHO64_CALLGRIND
  CALLGRIND_STOP_INSTRUMENTATION;
#endif
  auto t3 = std::chrono::steady_clock::now();
  if (o.ticks) Logf(LogLevel::Info, "moho64: ran %d ticks", done);
  auto secs = [](auto a, auto b) { return std::chrono::duration<double>(b - a).count(); };
  Logf(LogLevel::Info, "moho64: timing: rules %.2f s, sim start-up %.2f s, %d ticks %.2f s (%.2f ms/tick)",
       secs(t0, t1), secs(t1, t2), done, secs(t2, t3), done ? secs(t2, t3) * 1000.0 / done : 0.0);
  if (ok && !o.simLua.empty()) {
    if (auto code = hostfs::ReadFile(o.simLua)) sim.RunString(*code, "@" + o.simLua);
    else Logf(LogLevel::Error, "cannot read %s", o.simLua.c_str());
  }
  ReportStubCalls();
  return diverged ? 3 : ok ? 0 : 1;  // (3: the fingerprint's peer differed)
}

// RunSession, and with --twice a second time after the first Sim is gone, as the interface's Relaunch does: the
// second game must play exactly as the first (no state of the first sim may reach it). It records beside the first
// record (MOHO64_RECORD + ".2"); both records must be the same bytes. A fingerprint likewise goes to
// MOHO64_FINGERPRINT + ".2".
int RunTimes(const Options& o, Vfs& vfs, const std::vector<std::string>& hookDirs, const std::vector<std::string>& uids,
             const SessionDescription& launched, const std::string* stream) {
  SessionDescription session = launched;
  // The session's PreGameData into this run's own Game.prefs (mounted in main before the init file), before the
  // rules load: the map folder whose own blueprints they load, from the session (a replay: its own scenario), as
  // the lobby would have written it (sim/session.h SessionMapFolder)
  const std::string mapFolder = SessionMapFolder(session.header);
  vfs.SetMemoryFile(kGamePrefsPath, PreGameDataPrefs(mapFolder));
  Logf(LogLevel::Info, "moho64: PreGameData.CurrentMapDir '%s'", mapFolder.c_str());
  if (o.hasFocus) {
    session.focusArmy = o.focus >= 1 && o.focus <= static_cast<int>(session.header.armies.size()) ? o.focus - 1 : -1;
    Logf(LogLevel::Info, "moho64: --focus: the session looks through army %d", session.focusArmy == -1 ? -1 : session.focusArmy + 1);
  }
  int rc = 0;
  if (o.together) {
    // --together: two copies of the session at once, each on its own thread with its own file system (mounted
    // again as main does), its record and fingerprint beside the first's (MOHO64_RECORD / MOHO64_FINGERPRINT +
    // ".2", as --twice). --twice plays its second sim after the first is gone, so a variable two sims share passes
    // it; here both are alive and beating at once, which multicore step 1 is about (docs/multicore.md). The second
    // copy starts when the first has played --together-lag beats (default 100), so that the two set and read a
    // variable they share at unrelated moments of their games (two copies in step might hide it; a precaution). No
    // fingerprint peers, then (they would wait for each other): the two copies' files are compared at the end, exit
    // code 4 when they differ, with the first beat they differ at (MOHO64_FINGERPRINT_DETAIL=<beat> then lists it).
    // A shared variable shows only where it changes the game, and a race's beat varies: a steering-stage flag
    // planted shared in a scratch build passed the modded Skirmish to 1500 and was caught on MP2 to 6000 in three
    // runs out of three (beats 1920, 2167, 2757). Each copy is also worth comparing with the game played alone.
    Vfs vfs2;
    std::vector<std::string> hookDirs2;
    if (!MountGame(o, vfs2, &hookDirs2)) return 1;
    vfs2.SetMemoryFile(kGamePrefsPath, PreGameDataPrefs(mapFolder));
    Logf(LogLevel::Info, "moho64: --together: two copies at once");
    // (both copies on threads of their own, from the one RunSession call below: a record keeps the call chain of
    // each draw, Sim::RecorderDraw, so the two records are the same bytes only from the same call site)
    int rcs[2] = {0, 0};
    std::atomic<int> firstBeats{0};
    std::atomic<bool> firstEnded{false};
    // (--together-threads: the second copy's sim makes its worker pool with that many threads, the first's with
    // MOHO64_THREADS: one copy at n = 1 and the other at the machine's cores, docs/multicore.md 1.3)
    auto copy = [&](int k) {
      ThreadsOverride threads(k == 1 ? o.togetherThreads : 0);
      if (k == 1) {
        while (firstBeats.load(std::memory_order_acquire) < o.togetherLag && !firstEnded.load())
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
        Logf(LogLevel::Info, "moho64: --together: the second copy starts (the first at beat %d), %d thread(s)",
             firstBeats.load(), ThreadsFromEnvironment());
      }
      rcs[k] = RunSession(o, k ? vfs2 : vfs, k ? hookDirs2 : hookDirs, uids, session, stream, k ? ".2" : "",
                          k ? nullptr : &firstBeats);
      if (k == 0) firstEnded = true;
    };
    std::thread first(copy, 0), second(copy, 1);
    first.join();
    second.join();
    rc = rcs[0] | rcs[1];
    for (const char* var : {"MOHO64_FINGERPRINT", "MOHO64_VIEWPRINT", "MOHO64_RECORD"})
      if (const char* file = getenv(var); file && *file) {
        long long at = 0, line = 0;
        if (SameBytes(file, std::string(file) + ".2", &at, &line)) {
          Logf(LogLevel::Info, "moho64: --together: %s: the two copies' files are the same (%lld bytes)", var, at);
        } else {
          Logf(LogLevel::Warning, "moho64: --together: %s: the two copies' files differ from byte %lld (line %lld)",
               var, at, line);
          std::fprintf(stderr, "moho64: --together: %s: the two copies' files differ from byte %lld (line %lld)\n",
                       var, at, line);
          rc |= 4;
        }
      }
    return rc;
  }
  for (int run = 0; run < (o.twice ? 2 : 1); ++run) {  // (one call site: the record's call chains stay the same)
    if (run == 1) {
      for (const char* var : {"MOHO64_RECORD", "MOHO64_FINGERPRINT", "MOHO64_VIEWPRINT"})
        if (const char* rec = getenv(var); rec && *rec) {
          const std::string second = std::string(rec) + ".2";
#ifdef _WIN32
          _putenv_s(var, second.c_str());
#else
          setenv(var, second.c_str(), 1);
#endif
        }
      Logf(LogLevel::Info, "moho64: --twice: the second run");
    }
    rc |= RunSession(o, vfs, hookDirs, uids, session, stream);
  }
  return rc;
}

int RunSim(const Options& o, Vfs& vfs, const std::vector<std::string>& hookDirs, const std::vector<std::string>& uids) {
  if (getenv("MOHO64_LAYERS")) trace::SetLayers(true);  // (the overlay's layer times, logged at the end)
  trace::Lap load(trace::Layer::Load);
  MOHO_LAP(load, "load: replay file");
  auto data = hostfs::ReadFile(o.replay);
  if (!data) {
    Logf(LogLevel::Error, "cannot read replay %s", o.replay.c_str());
    return 1;
  }
  std::string err;
  auto header = ReadReplayHeader(*data, &err);
  if (!header) {
    Logf(LogLevel::Error, "%s", err.c_str());
    return 1;
  }
  SessionDescription session;
  session.header = *header;
  session.replay = true;
  load.End();
  return RunTimes(o, vfs, hookDirs, uids, session, &*data);
}

// --session <file>: the game configuration a lobby hands over at Launch (`GameConfig = { ... }`), started the
// way CLobby::LaunchGame starts it (sim/session.h). The mods are the configuration's GameMods unless --mods
// names a list.
// The session's own mods that the init file's folders do not hold: a GameMods entry names its folder in the game's
// file system (`location`, e.g. "/mods/m28-variant"), and the sim takes the mod's hooks from there. moho64ui mounts
// the engine's own mods (the repository's mods/, today m28-variant) before a game starts, so a game played there names
// a location no init file mounts, and its playback here ran without that mod (its hooks missing: Chris's big-test game
// of 2026-11-01, the M28 variant). Each such location whose last part is a folder of the engine's own mods (--our-mods,
// else beside the program or one folder up, as moho64ui looks) with a mod_info.lua is mounted there, before the
// session starts. A location the file system already holds is left as it is (the vault's mods, the original's).
// Returns how many of the session's mods are nowhere: such a game plays without them, which is another game. With a
// fingerprint compare asked for (MOHO64_GAMEPRINT_COMPARE) that is an error and the game does not start: on
// 2026-12-04 Chris's test game, played back without three local mod fixes, "differed" from itself 8,688 beats in, and
// the cause was three warning lines at the start of the log.
int MountSessionMods(const Options& o, Vfs& vfs, const std::vector<std::string>& locations) {
  const char* cmp = getenv("MOHO64_GAMEPRINT_COMPARE");
  const bool compare = cmp && *cmp;
  int missing = 0;
  std::vector<std::string> roots;
  for (const std::string& r : o.ourMods) roots.push_back(r);
  std::string dir = hostfs::ProgramFolder();
  if (dir.empty()) dir = ".";
  roots.push_back(dir + "/mods");
  roots.push_back(dir + "/../mods");
  for (const std::string& loc : locations) {
    if (loc.empty() || vfs.Exists(loc + "/mod_info.lua")) continue;
    const size_t slash = loc.find_last_of('/');
    const std::string name = slash == std::string::npos ? loc : loc.substr(slash + 1);
    if (name.empty() || name == "." || name == "..") continue;
    bool mounted = false;
    for (const std::string& root : roots) {
      const std::string folder = root + "/" + name;
      if (!hostfs::IsFile(folder + "/mod_info.lua")) continue;
      mounted = vfs.Mount(folder, loc);
      Logf(mounted ? LogLevel::Info : LogLevel::Warning, "moho64: the session's mod %s %s %s", loc.c_str(),
           mounted ? "mounted from" : "could not be mounted from", hostfs::DisplayPath(folder).c_str());
      break;
    }
    if (!mounted) {
      ++missing;
      Logf(compare ? LogLevel::Error : LogLevel::Warning,
           "moho64: the session's mod %s is in no mounted folder and not among the engine's own mods: %s (--our-mods "
           "<folder> names where they are)", loc.c_str(),
           compare ? "the game is not started, because without it it cannot be the game its fingerprint is of"
                   : "it plays without it");
    }
  }
  return compare ? missing : 0;
}

// The session a game configuration file describes, and (without --mods) its GameMods' uids into `uids`.
bool LoadGameConfig(const Options& o, const std::string& file, Vfs& vfs, const std::vector<std::string>& hookDirs,
                    SessionDescription* out, std::vector<std::string>* uids) {
  MOHO_ZONE("load: game configuration (session file)");
  SessionDescription& session = *out;
  {
    ScriptState st(ScriptState::Kind::User, &vfs);
    st.SetHookDirs(hookDirs);
    lua_State* L = st.L();
    std::string err;
    if (!PushGameConfigFile(L, file, &err)) {
      Logf(LogLevel::Error, "moho64: %s", err.c_str());
      return false;
    }
    LaunchParams params;
    params.seed = o.hasSeed ? o.seed
                            : static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    if (!SessionFromGameConfig(L, -1, params, &session, &err)) {
      Logf(LogLevel::Error, "moho64: launch failed: %s", err.c_str());
      return false;
    }
    if (o.modsFile.empty()) uids->clear();
    std::vector<std::string> locations;
    lua_getfield(L, -1, "GameMods");
    for (int i = 1; lua_istable(L, -1); ++i) {
      lua_rawgeti(L, -1, i);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        break;
      }
      lua_getfield(L, -1, "uid");
      if (o.modsFile.empty() && lua_isstring(L, -1)) uids->push_back(lua_tostring(L, -1));
      lua_pop(L, 1);
      lua_getfield(L, -1, "location");
      if (lua_isstring(L, -1)) locations.push_back(lua_tostring(L, -1));
      lua_pop(L, 2);
    }
    lua_pop(L, 1);
    if (MountSessionMods(o, vfs, locations) > 0) return false;
  }
  const ReplayHeader& h = session.header;
  Logf(LogLevel::Info, "moho64: session %s: %zu armies, %zu command sources, focus army %d, seed %u, cheats %s",
       h.map.c_str(), h.armies.size(), h.sources.size(), session.focusArmy + 1, h.seed, h.cheats ? "on" : "off");
  return true;
}

int RunGameConfig(const Options& o, Vfs& vfs, const std::vector<std::string>& hookDirs,
                  std::vector<std::string> uids) {
  SessionDescription session;
  if (!LoadGameConfig(o, o.session, vfs, hookDirs, &session, &uids)) return 1;
  // --stream: the orders of a game that was played from this table (the interface host's --replay-out: every
  // batch it applied, an Advance per beat), played back here. The session is still a played one, not a replay.
  if (!o.stream.empty()) {
    const auto bytes = hostfs::ReadFile(o.stream);
    if (!bytes) {
      Logf(LogLevel::Error, "cannot read %s", o.stream.c_str());
      return 1;
    }
    Logf(LogLevel::Info, "moho64: playing the command stream %s (%zu bytes)", o.stream.c_str(), bytes->size());
    return RunTimes(o, vfs, hookDirs, uids, session, &*bytes);
  }
  int rc = RunTimes(o, vfs, hookDirs, uids, session, nullptr);
  if (!o.thenSession.empty()) {  // --then-session: the next game, after the first Sim is gone
    std::vector<std::string> uids2 = uids;
    SessionDescription next;
    if (!LoadGameConfig(o, o.thenSession, vfs, hookDirs, &next, &uids2)) return rc | 1;
    for (const char* var : {"MOHO64_RECORD", "MOHO64_FINGERPRINT"})
      if (const char* rec = getenv(var); rec && *rec) {
        const std::string then = std::string(rec) + ".then";
#ifdef _WIN32
        _putenv_s(var, then.c_str());
#else
        setenv(var, then.c_str(), 1);
#endif
      }
    Logf(LogLevel::Info, "moho64: --then-session: the next game, %s", o.thenSession.c_str());
    rc |= RunTimes(o, vfs, hookDirs, uids2, next, nullptr);
  }
  return rc;
}

// /map: the table FAF's SinglePlayerLaunch.lua builds for a campaign scenario (StartCommandLineSession 365-393 and
// SetupCampaignSession 70-127; the lobby's GetDefaultPlayerOptions per army, lobbycomm.lua 35), here without the
// interface's preferences: the player is 'Player', the factions are the stock four. The interface adds
// Options.ScenarioFile (ui/REQUESTS.md engine 31), and so does this. Without --mods the operation has the mods
// SetupCampaignSession gives it (line 124, mods.lua GetCampaignMods 718-726): the stock game's campaign mod
// "Supreme Commander Campaign Branch" (uid 6AAFE20A-..., mods.scd /mods/CampaignBranch, which FAF's init file
// mounts) when it is there, and no other; the table returns their uids after the session info. (Until
// 2026-10-16 this launch had none, so its blueprints were not the interface host's or the original's.)
const char kCampaignTable[] = R"lua(
return function(mapName, difficulty, faction, haveMods)
  if not string.find(mapName, '/') and not string.find(mapName, '\\') then
    local files = DiskFindFiles('/maps', mapName .. '_scenario.lua')
    if not files[1] then error('Could not find scenario file for map name "' .. mapName .. '"') end
    mapName = files[1]
  end
  -- maputil.lua LoadScenario 259-282 (with LoadScenarioInfoFile, -OptionsFile, -StringsFile)
  local function load(path)
    if not DiskGetFileInfo(path) then return nil end
    local data = {}
    doscript('/lua/dataInit.lua', data)
    doscript(path, data)
    return data
  end
  local data = load(mapName)
  local scenario = data and (data.version == 1 and data or data.ScenarioInfo)
  if not scenario then error('Unable to load map ' .. mapName) end
  local stem = string.gsub(mapName, '[^_]*$', '')
  local ok, options = pcall(load, stem .. 'options.lua')
  if ok and options and options.options then scenario.options = options.options end
  local ok2, strings = pcall(load, stem .. 'strings.lua')
  if ok2 and strings and strings.BriefingData then scenario.hasBriefing = true end
  scenario.file = mapName
  if scenario.type ~= 'campaign' then error(mapName .. ' is no campaign scenario') end
  local factionKeys = {'uef', 'aeon', 'cybran', 'seraphim'}
  local sessionInfo = {playerName = 'Player', createReplay = false, scenarioInfo = scenario, teamInfo = {}}
  for index, name in scenario.Configurations.standard.teams[1].armies do
    local o = {Team = 1, PlayerColor = 1, ArmyColor = 1, StartSpot = 1, Ready = false,
               Faction = table.getn(factionKeys) + 1, PlayerName = sessionInfo.playerName, AIPersonality = '',
               Human = true, Civilian = false}
    if index == 1 then
      o.PlayerName = sessionInfo.playerName
      o.Faction = faction
    else
      o.PlayerName = name
      o.Human = false
      o.Faction = 1
    end
    o.ArmyName = name
    sessionInfo.teamInfo[index] = o
  end
  scenario.Options = {FogOfWar = 'explored', Difficulty = difficulty, DoNotShareUnitCap = true, Timeouts = -1,
                      GameSpeed = 'normal', FACampaignFaction = factionKeys[faction], ScenarioFile = scenario.file}
  -- mods.lua GetCampaignMods: GetGameMods{['6AAFE20A-E851-11DB-B8BE-ECC755D89593'] = true}, the installed mods
  -- (AllMods: every /mods/*/mod_info.lua) of that uid that are not ui_only
  local mods = {}
  if not haveMods then
    for _, file in DiskFindFiles('/mods', 'mod_info.lua') do
      local info = {}
      if pcall(doscript, file, info) and info.uid == '6AAFE20A-E851-11DB-B8BE-ECC755D89593' and not info.ui_only then
        table.insert(mods, info.uid)
        break
      end
    end
    -- none: an empty list; else (as with --mods) the engine makes the session's __active_mods from the uids
    if not mods[1] then sessionInfo.scenarioMods = {} end
  end
  return sessionInfo, mods
end
)lua";

int RunSinglePlayer(const Options& o, Vfs& vfs, const std::vector<std::string>& hookDirs,
                    std::vector<std::string> uids) {
  SessionDescription session;
  {
    ScriptState st(ScriptState::Kind::User, &vfs);
    st.SetHookDirs(hookDirs);
    lua_State* L = st.L();
    const int top = lua_gettop(L);
    lua_pushcfunction(L, ScriptTraceback);
    bool ok = luaL_loadbuffer(L, kCampaignTable, sizeof kCampaignTable - 1, "=campaign table") == 0 &&
              lua_pcall(L, 0, 1, top + 1) == 0;
    if (ok) {
      lua_pushstring(L, o.spMap.c_str());
      lua_pushnumber(L, o.spDiff);
      lua_pushnumber(L, o.spFaction);
      lua_pushboolean(L, !o.modsFile.empty());
      ok = lua_pcall(L, 4, 2, top + 1) == 0;
    }
    if (!ok) {
      Logf(LogLevel::Error, "moho64: /map %s: %s", o.spMap.c_str(), lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
      return 1;
    }
    if (o.modsFile.empty()) {  // the campaign's mods (GetCampaignMods), as the table found them
      uids.clear();
      for (int i = 1; lua_istable(L, -1); ++i) {
        lua_rawgeti(L, -1, i);
        const bool more = lua_isstring(L, -1) != 0;
        if (more) uids.push_back(lua_tostring(L, -1));
        lua_pop(L, 1);
        if (!more) break;
      }
      for (const std::string& uid : uids) Logf(LogLevel::Info, "moho64: the campaign's mod %s", uid.c_str());
    }
    lua_pop(L, 1);
    SinglePlayerParams params;
    params.seed = o.hasSeed ? o.seed
                            : static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    std::string err;
    if (!SessionFromSinglePlayerInfo(L, -1, params, &session, &err)) {
      Logf(LogLevel::Error, "moho64: launch failed: %s", err.c_str());
      return 1;
    }
  }
  const ReplayHeader& h = session.header;
  Logf(LogLevel::Info, "moho64: single-player session %s: %zu armies, focus army %d, seed %u, difficulty %d, faction %d",
       h.map.c_str(), h.armies.size(), session.focusArmy + 1, h.seed, o.spDiff, o.spFaction);
  return RunTimes(o, vfs, hookDirs, uids, session, nullptr);
}

// --scan-moments: ScanReplayMoments on a thread of its own, as the interface runs it beside the game it shows; this
// thread reads the moments while the scan goes on (Moments::CopySince: the new ones since the last look) and writes
// each as a JSON line (armies 0-based, as Moment::army; -1 none):
//   {"tick":5123,"kind":"CommanderDied","army":1,"pos":[312.5,18.2,401.0],"unit":"uel0001","id":"0x200000"}
// and at the end one line per fight bucket that saw anything:
//   {"fight":{"army":1,"tick0":5100,"damage":1834.5,"hits":212,"deaths":7}}
// then a summary on stderr.
int RunScan(const Options& o, const std::vector<std::string>& uids) {
  ScanArgs args;
  args.init = o.init;
  args.folders = o.folders;
  args.maps = o.moreMaps;
  args.modUids = uids;
  args.replay = o.scanReplay;
  args.threads = o.scanThreads;
  args.ticks = o.ticks;
  args.observe = !o.scanOff;
  args.mounts = o.scanMounts;
  args.skipMounts = o.scanSkips;
  args.fingerprint = true;
  int beats = 0;
  if (o.scanWait > 0)
    args.beforeBeat = [&beats, every = o.scanWait] {
      if (++beats % every == 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
      return true;
    };
  std::FILE* f = o.scanOut.empty() ? stdout : std::fopen(o.scanOut.c_str(), "wb");
  if (!f) {
    std::fprintf(stderr, "moho64: cannot write %s\n", o.scanOut.c_str());
    return 1;
  }
  Moments m;
  std::atomic<int> tick{0};
  std::atomic<bool> cancel{false}, running{true};
  bool ok = false;
  const auto t0 = std::chrono::steady_clock::now();
  std::thread scan([&] {
    ok = ScanReplayMoments(args, &m, &tick, &cancel);
    running = false;
  });
  size_t shown = 0, held = 0;
  // the buckets as a reader keeps them, taken while the scan runs: the last one taken is taken again (it may still
  // have been filling); at the end they must be the scan's own
  std::vector<std::vector<FightBucket>> copied;
  auto show = [&] {
    std::vector<Moment> fresh;
    const size_t from = held ? held - 1 : 0;
    for (std::vector<FightBucket>& list : copied)
      if (list.size() > from) list.resize(from);
    held = m.CopySince(shown, from, &fresh, &copied);
    shown += fresh.size();
    for (const Moment& x : fresh) WriteMoment(f, x);
    std::fflush(f);
  };
  while (running.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    if (o.scanCancelAt > 0 && tick.load() >= o.scanCancelAt) cancel = true;
    show();
  }
  scan.join();
  show();
  bool copiesAgree = copied.size() == m.fights.size();
  for (size_t a = 0; copiesAgree && a < copied.size(); ++a) {
    copiesAgree = copied[a].size() == m.fights[a].size();
    for (size_t b = 0; copiesAgree && b < copied[a].size(); ++b)
      copiesAgree = copied[a][b].tick0 == m.fights[a][b].tick0 && copied[a][b].damage == m.fights[a][b].damage &&
                    copied[a][b].hits == m.fights[a][b].hits && copied[a][b].deaths == m.fights[a][b].deaths;
  }
  size_t buckets = 0;
  float damage = 0;
  long long hits = 0, deaths = 0;
  for (size_t a = 0; a < m.fights.size(); ++a)
    for (const FightBucket& b : m.fights[a]) {
      damage += b.damage;
      hits += b.hits;
      deaths += b.deaths;
      if (!b.hits && !b.deaths) continue;
      ++buckets;
    }
  WriteFights(f, m);
  if (f != stdout) std::fclose(f);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::fprintf(stderr,
               "moho64: --scan-moments: %s at tick %d in %.1f s (%.1fx game speed); %zu moments, %zu fight buckets with "
               "something (%lld hits, %.0f damage, %lld deaths); the buckets copied while it ran %s%s%s\n",
               ok ? "done" : m.error.empty() ? "cancelled" : "FAILED", m.lastTick, secs,
               secs > 0 ? m.lastTick / 10.0 / secs : 0.0, m.moments.size(), buckets, hits, damage, deaths,
               copiesAgree ? "agree" : "DIFFER", m.error.empty() ? "" : ": ", m.error.c_str());
  return (ok || (o.scanCancelAt > 0 && m.error.empty())) && copiesAgree ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (const char* shift = getenv("MOHO64_LAYOUT_SHIFT"); shift && std::atoi(shift) > 0) ShiftLayout(std::atoi(shift));
  MOHO_THREAD_NAME("main");
#if defined(__APPLE__)  // (on macOS a program stands at its linked addresses, as a saved game needs; src/app/start_macos.cpp)
  bool moho_macos_stands_at_linked_addresses(char** argv, int* status);
  if (int status; !moho_macos_stands_at_linked_addresses(argv, &status)) return status;
#endif
  Options o;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--init") o.init = next();
    else if (a == "--version") {  // which build this is (core/build_stamp.h)
      std::printf("moho64 %s\n", BuildStamp());
      return 0;
    }
    else if (a == "--drive") {
      std::string v = next();  // c=/path
      if (v.size() > 2 && v[1] == '=') hostfs::MapDrive(v[0], v.substr(2));
    } else if (a == "--map") {
      std::string v = next();  // "C:/Windows/prefix=/host/dir"
      size_t eq = v.rfind('=');
      if (eq != std::string::npos) hostfs::MapPrefix(v.substr(0, eq), v.substr(eq + 1));
    } else if (a == "--folder") {
      std::string v = next();
      size_t eq = v.find('=');
      if (eq != std::string::npos) o.folders[v.substr(0, eq)] = v.substr(eq + 1);
    } else if (a == "--mods") o.modsFile = next();
    else if (a == "--log") o.logFile = next();
    else if (a == "--crash-test") o.crashTest = true;
    else if (a == "--crash-test-log") o.crashTest = o.crashTestLog = true;
    else if (a == "--check-lua") o.checkLua = true;
    else if (a == "--rules") o.rules = true;
    else if (a == "--quiet") o.quiet = true;
    else if (a == "--exec") o.exec.push_back(next());
    else if (a == "--sim") o.replay = next();
    else if (a == "--session") o.session = next();
    else if (a == "--seed") {
      o.seed = static_cast<uint32_t>(std::strtoul(next().c_str(), nullptr, 0));
      o.hasSeed = true;
    } else if (a == "--view") o.view = true;
    else if (a == "--orders") o.orders = next();
    else if (a == "--stream") o.stream = next();
    else if (a == "--maps") o.moreMaps.push_back(next());
    else if (a == "--ticks") o.ticks = std::atoi(next().c_str());
    else if (a == "--sim-lua") o.simLua = next();
    else if (a == "--raw-blueprints") SimBlueprints::reflect = false;
    else if (a == "--twice") o.twice = true;
    else if (a == "--then-session") o.thenSession = next();
    else if (a == "--map-overlay-selftest") return MapOverlaySelfTest(next());  // (sim/map_overlay.h, on an .scmap file)
    else if (a == "--scmap-selftest") return ScmapSelfTest(next());  // (sim/scmap_file.h, the same)
    else if (a == "--map-check") return MapCheckPrint(next());  // (sim/map_check.h, on an .scmap file)
    else if (a == "--new-map-selftest") return NewMapSelfTest(next());  // (sim/new_map.h, in a maps folder)
    else if (a == "--new-map-read") return NewMapReadAll(next());  // (every map of a maps folder opened as the map tool opens it)
    else if (a == "--workers-selftest") {  // the worker pool's own check (core/workers.h), with MOHO64_THREADS / _PAR_CHECK
      WorkerPool pool(ThreadsFromEnvironment(), ParCheckFromEnvironment());
      SimFpScope fp;  // (as a sim entry does: the calling thread takes tasks too)
      const auto t0 = std::chrono::steady_clock::now();
      const bool ok = pool.SelfTest();
      if (prof::On())  // (the profiler's parallel view of the self-test's calls)
        std::fputs(pool.Stats()->Summary(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()).c_str(),
                   stdout);
      std::printf("workers self-test: %d thread(s): %s\n", pool.Threads(), ok ? "ok" : "FAILED");
      return ok ? 0 : 1;
    }
    else if (a == "--files-selftest") {  // core/hostfs.h's write + rename-over, in the folder given (it leaves selftest.txt)
      const std::string dir = next(), tmp = dir + "/selftest.tmp", file = dir + "/selftest.txt";
      bool ok = hostfs::WriteFile(file, "old") && hostfs::WriteFile(tmp, "new") && hostfs::RenameOver(tmp, file);
      const auto back = hostfs::ReadFile(file);
      ok = ok && back && *back == "new" && !hostfs::IsFile(tmp);
      std::printf("files self-test in %s: %s\n", dir.c_str(), ok ? "ok" : "FAILED");
      return ok ? 0 : 1;
    }
    else if (a == "--together") o.together = true;
    else if (a == "--together-lag") o.togetherLag = std::atoi(next().c_str());
    else if (a == "--together-threads") {
      const std::string v = next();
      o.togetherThreads = v == "cores" ? static_cast<int>(std::thread::hardware_concurrency()) : std::atoi(v.c_str());
    }
    else if (a == "--focus") {
      o.focus = std::atoi(next().c_str());
      o.hasFocus = true;
    }
    else if (a == "--scan-moments") o.scanReplay = next();
    else if (a == "--scan-out") o.scanOut = next();
    else if (a == "--scan-off") o.scanOff = true;
    else if (a == "--scan-threads") o.scanThreads = std::atoi(next().c_str());
    else if (a == "--scan-cancel-at") o.scanCancelAt = std::atoi(next().c_str());
    else if (a == "--scan-wait") o.scanWait = std::atoi(next().c_str());
    else if (a == "--scan-mount") {
      std::string folder = next();
      o.scanMounts.emplace_back(folder, next());
    }
    else if (a == "--scan-skip") o.scanSkips.push_back(next());
    else if (a == "--our-mods") {
      const std::string v = next();
      for (size_t at = 0; at <= v.size();) {
        size_t semi = v.find(';', at);
        if (semi == std::string::npos) semi = v.size();
        if (semi > at) o.ourMods.push_back(v.substr(at, semi - at));
        at = semi + 1;
      }
    }
    else if (a == "--net") {  // host:<port> | join:<port>
      const std::string v = next();
      const size_t colon = v.find(':');
      o.netMode = v.substr(0, colon);
      o.netPort = static_cast<uint16_t>(colon == std::string::npos ? 0 : std::atoi(v.c_str() + colon + 1));
      if ((o.netMode != "host" && o.netMode != "join") || o.netPort == 0) {
        std::fprintf(stderr, "--net host:<port> | join:<port>\n");
        return 2;
      }
      if (o.netMode == "join" && o.netClient == 0) o.netClient = 1;
    }
    else if (a == "--net-client") o.netClient = std::atoi(next().c_str());
    else if (a == "--net-delay") o.netDelay = std::atoi(next().c_str());
    else if (a == "--net-stream-out") o.netStreamOut = next();
    else if (a == "/map") o.spMap = next();
    else if (a == "/diff") o.spDiff = std::atoi(next().c_str());
    else if (a == "/faction") o.spFaction = std::atoi(next().c_str());
    else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      return 2;
    }
  }
  if (!o.logFile.empty() && !LogOpenFile(o.logFile))
    std::fprintf(stderr, "moho64: cannot write the log file %s (is its folder there?); going on without it\n", o.logFile.c_str());
  if (o.quiet) LogSetEcho(false);
  // MOHO64_WARNINGS=<file>: the run's warning and error messages counted into a file at the end (core/log.h). The
  // gate compares it with the entry's list, so a new script error fails it even when the game's state is the same.
  if (const char* w = std::getenv("MOHO64_WARNINGS"); w && *w) LogTallyToFile(w);
  if (const char* t = std::getenv("MOHO64_TALLY"); t && *t && *t != '0') LogTallyKeep();
  InstallCrashHandler();  // a crash writes its place and stack to the log (core/crash.h)
  // ... and, with a log file, a memory dump beside it (<log>.dmp); never a window: a test run must not wait
  if (!o.logFile.empty()) CrashSetReport(o.logFile.c_str(), (o.logFile + ".dmp").c_str(), false);
  if (o.crashTest) {  // the crash report's own test: a write to an address that is no memory
    Logf(LogLevel::Info, "moho64: --crash-test: faulting on purpose");
    // (and the host's call before the report, core/crash.h CrashSetBeforeReport: its line must follow the crash's)
    CrashSetBeforeReport([] { Logf(LogLevel::Info, "moho64: --crash-test: the host's call before the report ran"); });
#if defined(_WIN32)
    // (a pointer to the process's environment block held on the stack at the fault, as any program may hold one: the
    // dump must not carry the block it points to; tools/paths_test.py looks for a planted value in the dump)
    volatile const void* environmentHeld = CrashTestEnvironmentBlock();
    (void)environmentHeld;
#endif
    if (o.crashTestLog) LogTestFaultUnderLock();  // (the hook above writes to the log: it must not wait for the lock)
    volatile uintptr_t nowhere = 16;
    *reinterpret_cast<volatile int*>(nowhere) = 1;
  }
  if (o.init.empty()) {
    std::fprintf(stderr, "usage: moho64 --init <init.lua> [--drive c=/dir] [--mods uids.txt] [--check-lua] [--rules]\n");
    return 2;
  }
  Vfs vfs;
  std::vector<std::string> hookDirs;
  if (!MountGame(o, vfs, &hookDirs)) return 1;
  if (PlainGameFiles(vfs)) SetNewGameVersion(kGameVersion3599);
  Logf(LogLevel::Info, "moho64: %zu search paths, %zu files", vfs.MountCount(), vfs.FileCount());
  std::vector<std::string> uids;
  if (!o.modsFile.empty()) {
    std::ifstream f(o.modsFile);
    if (!f) {  // played on, this was a different game than the one asked for
      Logf(LogLevel::Error, "moho64: cannot read the mods file %s", o.modsFile.c_str());
      return 1;
    }
    std::string line;
    while (std::getline(f, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty() && line[0] != '#') uids.push_back(line);
    }
  }
  int rc = 0;
  for (const auto& code : o.exec) {
    ScriptState st(ScriptState::Kind::Rules, &vfs);
    st.SetHookDirs(hookDirs);
    SetActiveMods(st, uids);
    rc |= st.DoString(code, "=exec") ? 0 : 1;
  }
  if (o.checkLua) CheckLua(vfs);  // informational: some mods ship broken files
  if (o.rules) rc |= RunRules(vfs, hookDirs, uids);
  if (!o.replay.empty()) rc |= RunSim(o, vfs, hookDirs, uids);
  if (!o.session.empty()) rc |= RunGameConfig(o, vfs, hookDirs, uids);
  if (!o.spMap.empty()) rc |= RunSinglePlayer(o, vfs, hookDirs, uids);
  if (!o.scanReplay.empty()) rc |= RunScan(o, uids);
  return rc;
}
