// Computer players that think apart (docs/deviations.md 36). A think space is a script state of its own beside the
// match's, in which a mod's computer players of one team run. It has the match's functions, blueprints and scripts, its
// own tables of the game's objects (ThinkTwins), its own threads and its own random stream. All spaces think at the same
// time, once a beat, while the match stands still: a space reads the match and changes nothing in it. News come from the
// match's scripts; what a space wants done is kept and carried out in the match afterwards, space after space, so that a
// game is the same on any number of threads. Which players: a mod's think.lua (sim/think_scripts.h).
#pragma once
#include <algorithm>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "script/script_handle.h"
#include "script/script_state.h"
#include "script/threads.h"
#include "sim/blueprints.h"

namespace moho {

class ThinkSpace {
 public:
  int number = 0;           // 1..n
  std::vector<int> armies;  // (0-based, as in the session) the players it thinks for
  // (freed in the reverse order: threads before their state)
  std::unique_ptr<SimBlueprints> bps;
  std::unique_ptr<ScriptState> state;
  std::unique_ptr<ThinkTwins> twins;
  std::mt19937 rng;
  std::unique_ptr<ThreadScheduler> threads;
  lua_State* peek = nullptr;  // a thread of the match's state through which this space reads there: makes and changes nothing
  std::thread::id lastThread;
  int moves = 0;  // (beats another thread ran it than the one before)
  double thinkMs = 0, newsMs = 0, gcMs = 0, ordersMs = 0;  // (measured: the lines at the game's end)

  lua_State* L() const { return state->L(); }
  static ThinkSpace* Of(lua_State* L) {  // nullptr in any other state
    ThinkTwins* t = ThinkTwins::Of(L);
    return t ? t->space : nullptr;
  }
  std::vector<int> minds;   // players nobody thinks for, whose units this space's scripts act on (their team's space, else the first)
  bool Minds(int army) const { return Plays(army) || std::find(minds.begin(), minds.end(), army) != minds.end(); }
  bool Plays(int army) const {
    for (int a : armies)
      if (a == army) return true;
    return false;
  }
};

// What goes between a match and its spaces: the match's own (Sim::thinkTraffic_), so that a saved game holds it.
struct ThinkTraffic {
  struct Kept {
    int ref, n;  // the match's registry: {module, function, arguments ...}, n values
  };
  lua_State* main = nullptr;  // the match's state
  const std::vector<std::unique_ptr<ThinkSpace>>* spaces = nullptr;
  std::vector<Kept> kept;  // news since the last run
  std::vector<std::string> still;  // think.lua's Still
  std::string elsewhere;           // think.lua's Elsewhere
  std::string own;                 // think.lua's Own
  bool ready = false;              // every unit blueprint's data is made
  double prepareMs = 0, phaseMs = 0;
};
// (Sim::Start, in this order) before the match loads its scripts; the active mod's think.lua ("" = none); a space for each team that has its players, still
// without a state; a made state's stand-ins; the traffic; a text of think_scripts.h; the session's map and players
void ThinkBeforeScripts(lua_State* mainState);  // what the hooks of a mod that thinks apart look for
std::string ThinkPlanFile(lua_State* mainState, const class Vfs& vfs);
std::vector<std::unique_ptr<ThinkSpace>> ThinkSpacesFor(lua_State* mainState, const std::string& plan, const struct ReplayHeader& replay, size_t fromTeams);
ThinkSpace* ThinkSpaceOf(const std::vector<std::unique_ptr<ThinkSpace>>& spaces, int army);  // (0-based) nullptr = thinks in the match
void ThinkTwinsBegin(ThinkSpace& space, lua_State* mainState);
bool ThinkRunText(ScriptState& state, const char* text, const std::string& plan);
bool ThinkSession(ThinkSpace& space, lua_State* mainState, const std::vector<std::unique_ptr<class Army>>& armies);
std::unique_ptr<ThinkTraffic> ThinkTrafficBegin(lua_State* mainState, const std::vector<std::unique_ptr<ThinkSpace>>& spaces, const std::string& plan);
void ThinkTrafficEnd(ThinkTraffic* t, bool tell);  // no news and no orders from now on (tell: what it took, into the log)
void ThinkPrepareNavigators(class Sim& sim);  // sim/commands.cpp
void ThinkPrepareSites(class Sim& sim);       // sim/build.cpp
void ThinkPrepareThreat(class Sim& sim, const struct BlueprintInfo& bp);  // sim/ai_platoon.cpp
void ThinkPrepareAll(class Sim& sim);         // both, and what else is made when first asked for: before every run
// paths: the path queues' work of the beat (LandNavStageEnd) is done here, its searches at the same time as the thinking.
void ThinkRun(class Sim& sim, unsigned tick, bool paths);  // one beat: every space's threads, then the orders they gave, carried out in the match

}  // namespace moho
