// Units as the interface sees them: one script object per unit of the running simulation, the
// selection, and what the panels ask about units.
//
// FIRST VERSION, not read from the original yet. After every beat the list of units is taken from
// the engine's view functions (sim/sim_view.h) and each unit gets an object whose methods are the
// class table moho.UserUnit's; an object stays the same table for as long as its unit lives, so
// scripts can keep units as table keys. What a method cannot know yet (the command queue, shields,
// fuel, what is being built) answers with the plain case. SelectUnits tells the game script at
// once (gamemain.OnSelectionChanged(old, new, added, removed), FA exe 0x869418).
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/log.h"
#include "draw/draw.h"
#include "maui/host_call.h"
#include "maui/world_source.h"
#include "script/script_handle.h"
#include "script/script_state.h"
#include "sim/blueprints.h"
#include "sim/command_writer.h"
#include "sim/formation.h"
#include "sim/session.h"
#include "sim/sim.h"
#include "sim/sim_view.h"
#include "user/bindings.h"
#include "user/events.h"
#include "user/keymap.h"
#include "user/replay_timeline.h"
#include "user/user_state.h"

namespace moho::ui {
namespace {

class UserUnit : public ScriptObject {
 public:
  UnitView view;
  bool gone = false;  // the simulation no longer has it
  std::string customName;  // the simulation's (TakeCustomNames), or the one the player has just typed
  std::vector<std::string> selectionSets;
  // Its blueprint's record as last looked up, and for which blueprint (BlueprintOf): a category
  // test over thousands of units looks each up once, not each time.
  mutable const BlueprintInfo* bpInfo = nullptr;
  mutable std::string bpInfoFor;
  // Its state as last asked of the simulation, and at which sync (StateOf; ~0: never); the last sync at which the
  // interface asked it (the copies made at each sync keep such a unit's fresh: RefreshUnitCopies).
  mutable UnitStateView stateCopy;
  mutable uint64_t stateSync = ~0ull;
  mutable uint64_t stateHas = 0;  // the sync whose beat the copy holds already (later than stateSync when read between a beat and its sync)
  mutable uint64_t askedSync = 0;
  // What the unit itself may not build (the engine's UnitRestrictedBlueprints), at which sync, and when last asked
  // (RestrictionsOf; the same rules as the state's copy).
  mutable std::vector<std::string> restrictedCopy;
  mutable uint64_t restrictedSync = ~0ull;
  mutable uint64_t restrictedAskedSync = 0;
  // What the focus army knows of it (the engine's ReconOf bits), as of the last sync (RefreshUnitCopies).
  uint32_t reconCopy = 0xf;
  int builds = -1;  // whether its blueprint builds anything (Builds); -1: not looked up (a unit's blueprint never changes)
  // The statistics GetStat last read of the simulation, by name, and at which sync (StatOf): a number, a text,
  // or none (the simulation keeps no such statistic for the unit).
  struct StatCopy {
    uint64_t sync = ~0ull;
    int type = LUA_TNIL;  // LUA_TNUMBER, LUA_TSTRING or LUA_TNIL
    lua_Number number = 0;
    std::string text;
  };
  mutable std::map<std::string, StatCopy> statCopies;
};

// The original's command graph (FA exe UICommandGraph.cpp; the object GetCommandGraph 0x895eb0 makes
// with 0x824810 while Shift is held, 0xddc bytes): the orders of every unit the interface knows as
// nodes joined by legs, from which the order lines and the waypoints' marks are drawn. Worked out by
// OrderLinesForWorld (further down), kept here between frames.
struct OrderGraph {
  // How one kind of order is drawn: the record at graph+4 + type*0x54 (filled by 0x824d50 from the
  // game's commandgraphparams.lua), by the engine's command number.
  struct Record {
    std::string lineTexture;          // +0x00 orderline_texture ("": the leg is never drawn)
    float uvAspect = 1;               // +0x08 orderline_uv_aspect_ratio
    float animRate = 0.1f;            // +0x0c orderline_anim_rate (0.1 before the table's default)
    uint32_t lineColor[3] = {0, 0, 0};    // +0x10 normal, +0x14 selected, +0x18 highlight
    float glow[3] = {0, 0, 0};            // +0x1c.. (the bloom pass's; not drawn here)
    uint32_t markColor[3] = {0, 0, 0};    // +0x28.. waypoint_color, _selected_, _highlight_
    float markScale[3] = {1, 1, 1};       // +0x34.. waypoint_scale, ...
    float capOffset = 0;                  // +0x40 arrowhead_cap_offset (arrowheads: never drawn)
    std::string markTexture;              // +0x44 waypoint_texture ("": no mark)
    std::string arrowTexture;             // +0x4c arrowhead_texture
  };
  // A node: one per command (its id; shared by the units that carry it), and one start node per first
  // command at the middle of the units whose queue begins with it (command none). 0x826140.
  struct Node {
    uint32_t command = 0xffffffffu;
    int type = 0;
    float sum[3] = {0, 0, 0};  // +0x0c.. the places added, and how many (+0x18): the place is sum / count
    float count = 0;
    float tangent[3] = {0, 0, 0};  // +0x28 (0x8275b0)
    float size = 0;                // +0x40
    std::vector<int> in, out;      // its legs (+0x48, +0x60)
    std::string blueprint;         // a build order's blueprint (the command's +0x20)
    // When its order will be done, a beat number (+0x44, WorkOutEtas), and whether it is worked out
    // (the original's test is the value 0).
    int64_t eta = 0;
    bool etaDone = false;
  };
  // A leg between two nodes (0x826960): how many units go along it (+0x00), and the queue walked last
  // along it (its byte +0x18: whether that queue's unit is the one under the mouse or shares an order
  // with it, so set by each unit that walks it, the last one's standing).
  struct Leg {
    int from = 0, to = 0;
    int units = 0;
    int lastQueue = -1;
  };
  // A queue walked (a unit's own, or a factory's second one), and its commands (for the leg's byte +0x18 above:
  // the unit under the mouse carries one of them). The commands, not the units that carry them: a list of those
  // units per queue cost the cube of a group that shares an order (1,000 units: a tenth of a second and more per
  // sync with Shift held; the review of 2026-11-09), and it was asked one thing only, which WorkOutOrderGraph now
  // answers from the commands the unit under the mouse carries.
  struct Queue {
    uint32_t unit = 0xffffffffu;
    std::vector<uint32_t> commands;
  };
  std::vector<Record> records;  // 0x28 kinds
  bool made = false;            // it exists (Shift held); made again on the next press
  uint64_t builtSync = ~0ull;   // the sync it was worked out after
  double buildMs = 0;           // what the last working out cost, in the PC's milliseconds (ours: for the scale test)
  std::vector<Node> nodes;
  std::vector<Leg> legs;
  std::vector<Queue> queues;
  std::map<uint32_t, std::vector<uint32_t>> carriers;  // a command's units (the original's per command)
  std::map<uint32_t, int> nodeOf;  // a command's node (the hash map graph+0xd30)
  std::map<int, float> widths;  // CalculateWaypointLineWidth by units, as asked (graph+0xda8)
  // The waypoint under the mouse (the session's +0x4c8, 0x829800): its command's id, 0xffffffff none.
  uint32_t hovered = 0xffffffffu;
  // A waypoint being dragged (UICommandDragger, 0x823fe0): its command; once moved (the node's byte +0x1c, set by
  // each move, 0x829b40) the node stands at `at`, the ground under the mouse, instead of its order's place; `fit`: a
  // building's site there passes the placement test (the node's byte +0x1e, 1 at first, 0x824600).
  struct Drag {
    uint32_t command = 0xffffffffu;
    bool moved = false, fit = true;
    float at[3] = {0, 0, 0};
    int type = 0;           // the order's kind and a building's blueprint, as when the drag began
    std::string blueprint;
    bool hasFrom = false;   // the order's own place then (its building's ghost stands there until the drag)
    float from[3] = {0, 0, 0};
    bool hasHome = false;   // where its node stood then (a cancelled drag puts it back there at once)
    float home[3] = {0, 0, 0};
  } drag;
  // Orders a drag has given a new target that the simulation's queues do not show yet: the original sets its own
  // copy of the order at once (0x8b4a40), so the node stands there from the release on. By command: the place,
  // and the sync it was sent after.
  struct Retarget {
    float at[3] = {0, 0, 0};
    uint32_t entity = 0xffffffffu;  // the unit it was sent onto (0xffffffff: a place)
    uint64_t sync = 0;
  };
  std::map<uint32_t, Retarget> retargets;
};

struct UnitStore : UserState::Extra {
  std::map<uint32_t, std::unique_ptr<UserUnit>> units;
  std::vector<UserUnit*> selection;
  // The units the simulation gives names (NamedUnits) at this sync and the one before; and the names the player has
  // typed which it has not taken yet: shown at once, for ten syncs at most (then the simulation turned them down).
  std::vector<std::pair<uint32_t, std::string>> named, namedBefore;
  struct Typed {
    std::string name;
    uint64_t until = 0;
  };
  std::map<uint32_t, Typed> typedNames;
  // UI_SelectByCategory +idle +goto: the units it took last, and whether its next use shows them from close by.
  struct IdleSteps {
    std::vector<uint32_t> units;
    bool close = false;
  };
  std::optional<IdleSteps> idleSteps;
  // The order Retreat to Repair gave a unit last, and the platform when it was a Dock (moho64ui_RetreatTo, RetreatDock).
  // taken: the player has given the unit an order of his own since (IssueToUnits, which all of his go through), or has
  // taken that one out of its queue or dragged it elsewhere on the map (RetreatTaken).
  struct RetreatOrder {
    uint32_t order = 0, platform = 0xffffffffu;
    bool taken = false;
  };
  std::map<uint32_t, RetreatOrder> retreatOrders;
  void RetreatTaken(uint32_t order) {
    for (auto& [unit, given] : retreatOrders)
      if (given.order == order) given.taken = true;
  }
  std::vector<UserUnit*> capsOwn;  // (RightClickOrder's list of the selection's own units, kept for its room)
  // GetRolloverInfo's last answer (a registry reference, LUA_NOREF for none) and for which unit.
  int rolloverRef = LUA_NOREF;
  uint32_t rolloverId = 0;
  bool rolloverKnown = false;
  // CanReclaimOnRay's last question and answer (see there).
  uint32_t reclaimTick = 0xffffffffu;
  std::vector<UserUnit*> reclaimFor;
  ReclaimRay reclaimRay{};
  bool reclaimAnswer = false;
  bool reporting = false;  // inside OnSelectionChanged
  std::map<std::string, float> iconFrom;  // (IconFrom's answers, by blueprint)
  std::unordered_map<std::string, int> selectionPriority;  // (SelectionPriorityOf's, the same)
  // The unit kinds of the avatars' lists (FocusKinds): entity indexes, sorted; and an avatar kind's rank.
  bool kindsRead = false;
  std::vector<int> avatarKinds, engineerKinds, factoryKinds;
  std::map<int, int> avatarRank;
  // The selection's size as SetSelection last left it (the session's +0x4ac, written at 0x896387): a unit gone from
  // the simulation leaves the selection without a word (RefreshUserUnits), and CheckForNecessaryUIRefresh, after the
  // beat's OnSync, finds the selection smaller than this.
  size_t selectionSetSize = 0;
  std::vector<UserUnit*> loadedOff;  // (units that left the selection in this sync because they were loaded or docked)
  // The focus army's units with less health than a sync ago, and that health (ReportDamagedUnits).
  std::vector<std::pair<UserUnit*, float>> damaged;
  // (units a selected unit became in this sync, its upgrade made, with the old one's selection sets: RefreshUserUnits
  // notes them, CheckForNecessaryUIRefresh hands the selection and the sets over)
  std::vector<std::pair<UserUnit*, std::vector<std::string>>> handedOver;
  std::unique_ptr<CommandWriter> writer;  // the player's orders since the last beat
  bool orderIdsPlaced = false;            // (NewOrderId: whether the first order has looked for the numbers in use)
  uint32_t queueFactory = 0xffffffffu;    // the factory whose queue the construction panel shows
  std::string queueKey;                   // that queue as it was last handed to the script
  // The order lines while Shift is held (the original's command graph; see OrderLinesForWorld).
  OrderGraph graph;
  std::map<std::string, bool> canFly;  // Air.CanFly by blueprint (CanFlyOf)
  std::map<std::string, float> speeds;  // the speed the order lines' times go by, by blueprint (SpeedOf)
  // The buildings the player's units have been ordered to build and have not begun, as of beat
  // `orderedTick` (worked out once a beat, for the world's picture).
  std::vector<WorldGhost> ordered;
  std::vector<uint32_t> orderedBy;  // (beside `ordered`: the unit whose order each is)
  uint32_t orderedTick = 0xffffffffu;
  // Building orders the interface has sent that the simulation's queues may not show yet (the
  // beats since are few): their sites, with the beat they were sent in.
  struct SentSite {
    WorldGhost site;
    uint32_t tick;
  };
  std::vector<SentSite> sent;
  // Orders taken out of units' queues by a Shift+Ctrl right click on their waypoint that the simulation's queues may
  // still show (RemoveHoveredWaypointOrder: the original's copy of a unit's queue drops the order at once): by unit and
  // order, with the sync they were sent after.
  struct Removal {
    uint32_t unit = 0xffffffffu, command = 0xffffffffu;
    uint64_t sync = 0;
  };
  std::vector<Removal> removals;
  // The order the interface sent last to each unit (IssueOrder), with the sync it was sent after: the original's copy
  // of a unit's queue takes an order at once (ISSUE_Command 0x8b0577), the simulation's queues show it a beat later;
  // what a double click's ISSUE_RemoveLastCommand takes out (RemoveSelectionsLastOrders).
  struct Sent {
    uint32_t command = 0xffffffffu;
    uint64_t sync = 0;
  };
  std::map<uint32_t, Sent> lastSent;
  // Orders given a new type by the patrol conversion (ConvertMovesToPatrol: the original's copy of the order takes it
  // at once, 0x8b4ac0) that the simulation's queues may not show yet: by order, the new type and the sync.
  struct Retype {
    int type = 0;
    uint64_t sync = 0;
  };
  std::map<uint32_t, Retype> retypes;
  // Counts the player has changed in a factory's queue that the simulation's queues do not show yet, in the order made:
  // the original keeps them with its copy of the order (0x8b49d0, on DecreaseCommandCount's way at 0x836b3e) and counts
  // them in whenever it asks for the order's count (0x8b4220: never below none). Without them a second click before the
  // next beat, and every click in a paused game, was sent for the order the first had taken already, and was lost.
  struct CountChange {
    uint32_t command = 0xffffffffu;
    int delta = 0;
    uint64_t firstSync = 0;  // (as QueueChange's)
  };
  std::vector<CountChange> countChanges;
  // The changes the interface's own copy of each unit's queues has taken from the orders it issued, which the
  // simulation's queues do not show yet (READ 2026-10-21): ISSUE_Command (0x8b0180, its loop 0x8b0517..0x8b0588) and
  // ISSUE_FactoryCommand (0x8b0730, 0x8b0a60..0x8b0ac8) give each unit's copy (the unit's slot 0x18, its own queue
  // +0x3c8; slot 0x20, the factory's rally queue +0x3cc) a change stamped with the beat the order's message goes with
  // (the sim driver's +0x24): with `clear` first a reset (0x8b6e60: the earlier changes are dropped, then {beat, 1});
  // then {beat, 0, order, insert-before id} (0x8b6de0), unless the copy holds more than 500 orders and `clear` is
  // not given (0x8b0540). The copy as read (0x8b6f60, GetCommandQueue 0x8c5480 and the rest) is the simulation's
  // queue as last synced with every change still kept applied in order: 1 empties it, 0 appends the order or puts it
  // before the order of that id (none there: not at all; 0x8b7081..0x8b72c6), 2 takes an order out (the removals,
  // DropRemovedOrders). A change goes when the beat it was stamped with has come back (UserUnit::Tick 0x8c0a30 ->
  // 0x8b7350: every change of a beat up to the synced one). So the order shows at once, before the game's script
  // hears of it (OnCommandIssued, 0x8b0599): FAF's enhancement queue (enhancementqueue.lua) counts on it.
  // `firstSync`: the user state's sync count from which the simulation's queues include the order (the next beat's,
  // or the one after it while a beat begun on its thread still owes its sync: what is written then goes with the
  // beat after it; GameSession::SyncsOwed).
  struct QueueChange {
    bool factory = false;  // the factory's rally queue (IssueFactoryCommand), else the unit's own
    bool reset = false;    // 1: empty the queue; else 0: the order goes in
    CommandView order;
    uint32_t insertBefore = 0xffffffffu;
    uint64_t firstSync = 0;
  };
  // By unit, each unit's in the order made (one list for all of them was walked once for each unit asked about: an order
  // to 1,000 units took the square of that; the renderer's read, 2026-12-22).
  std::unordered_map<uint32_t, std::vector<QueueChange>> queueChanges;
  // In a test run (TestFileWritesAllowed): the messages of the batches handed to the simulation, {type, payload},
  // for moho64ui_SentMessages.
  std::vector<std::pair<int, std::string>> sentForTests;
  // The last attack sent coordinated with another (AttackClick), for the tests (moho64ui_OrderGraph's coordinated).
  uint32_t coordinatedOrder = 0xffffffffu, coordinatedWith = 0xffffffffu;
  // The held formation's places as last worked out, and what for (HeldFormationForWorld).
  struct HeldForm {
    float at[2] = {0, 0}, heading = 0;
    int index = -1;
    std::vector<uint32_t> ids;
    std::vector<WorldGhost> ghosts;
  } heldForm;
  // Which of the game's formations a group's orders name (CFormation+0x3c): the first until the player takes the next
  // (NextFormation), then that one for every later order of the game.
  int formIndex = 0;
  // The build template being placed (see BuildTemplate), and the units a script has added to
  // the selection's marks without selecting them (AddToSessionExtraSelectList).
  BuildTemplate buildTemplate;
  std::vector<uint32_t> extraSelect;
  // The simulation's category sets the weapons' views name (CategorySets: taken after each beat; the
  // table only grows), and the blueprints' Physics.MotionType as the original numbers it, as looked up.
  std::vector<std::vector<uint64_t>> categorySets;
  std::map<std::string, int> motionTypes;
  // What the focus army may not build (the engine's RestrictedBlueprints), as of the last sync; whether a blueprint
  // builds anything (its Economy.BuildableCategory: only such a unit's own restrictions are copied); and where the
  // round of copies of the units not asked lately goes on at the next sync (an entity id: RefreshUnitCopies).
  std::vector<std::string> armyRestrictedCopy;
  bool armyRestrictedCopied = false;
  std::map<std::string, bool> builders;
  uint32_t copyRoundFrom = 0;
  // The units' views RefreshUserUnits asks the simulation for itself when no views taken on the beats' thread are
  // there for this sync (ReadyUnitViews): kept, so that the engine's fill reuses their memory from sync to sync.
  std::vector<UnitView> viewsHere;
  std::vector<FakeBlipView> fakesHere;  // (the same for the jammers' false blips)
  // MOHO64UI_VIEWS_CHECK=1 (RefreshUserUnits): its counts, said in the log every 1,000 syncs and at the end.
  struct ViewsCheck {
    uint64_t readySyncs = 0, hereSyncs = 0, views = 0, viewMismatches = 0, sameNaN = 0, recons = 0, reconMismatches = 0, outOfOrder = 0;
    uint32_t firstTick = 0, lastTick = 0;
    uint64_t states = 0, stateMismatches = 0, statesHere = 0;  // (the beats' thread's states, and those read at the sync)
    void Say(const char* when) const;
  } viewsCheck;
  ~UnitStore() override {
    if (viewsCheck.readySyncs + viewsCheck.hereSyncs) viewsCheck.Say("at the end");
  }
};

UnitStore& Store(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) user->units = std::make_unique<UnitStore>();
  return static_cast<UnitStore&>(*user->units);
}
}  // namespace
size_t UserUnitCount(lua_State* L) { return Store(L).units.size(); }
namespace {
Sim* TheSim(lua_State* L) { return UserState::From(L)->LiveSim(); }
bool StateOf(lua_State* L, const UserUnit* u, UnitStateView* out);  // further down: a unit's state from the simulation
bool NothingToDo(lua_State* L, const UserUnit* u);  // further down: not on a parent, and its queue as the interface has it empty
const std::vector<std::string>& RestrictionsOf(lua_State* L, const UserUnit* u);  // further down: what it may not build
bool Builds(lua_State* L, UnitStore& store, const std::string& blueprint);  // further down: whether it builds anything

// The unit behind a script value; nullptr for anything else.
UserUnit* ToUnit(lua_State* L, int idx) {
  if (!lua_istable(L, idx)) return nullptr;
  return dynamic_cast<UserUnit*>(GetObject(L, idx));
}
UserUnit* CheckUnit(lua_State* L, int idx) { return CheckObject<UserUnit>(L, idx); }

void MakeTable(lua_State* L, UserUnit* u) {
  lua_newtable(L);
  lua_newtable(L);
  lua_pushstring(L, "__index");
  PushUserClassTable(L, "UserUnit");
  lua_rawset(L, -3);
  lua_setmetatable(L, -2);
  BindObject(L, lua_gettop(L), u);
  lua_pop(L, 1);
}

// The unit's blueprint table (__blueprints[id]) on the stack, or nil.
void PushBlueprint(lua_State* L, const std::string& id) {
  lua_getglobal(L, "__blueprints");
  if (!lua_istable(L, -1)) return;
  lua_pushstring(L, id.c_str());
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

const BlueprintInfo* BlueprintOf(const SimBlueprints* bps, const UserUnit* u) {
  if (u->bpInfo && u->bpInfoFor == u->view.blueprint) return u->bpInfo;
  u->bpInfo = bps->Find(u->view.blueprint);
  u->bpInfoFor = u->view.blueprint;
  return u->bpInfo;
}
// Whether the unit's blueprint is in a category's list (its entity indexes, sorted).
bool InCategoryList(const SimBlueprints* bps, const UserUnit* u, const std::vector<int>& list) {
  const BlueprintInfo* bp = BlueprintOf(bps, u);
  return bp && std::binary_search(list.begin(), list.end(), bp->entityIndex);
}
bool InCategory(lua_State* L, const UserUnit* u, const std::string& category) {
  SimBlueprints* bps = SimBlueprints::From(L);
  if (!bps) return false;
  auto it = bps->Categories().find(category);
  return it != bps->Categories().end() && InCategoryList(bps, u, it->second);
}

// A list of units as scripts get it: an array, or nil for none.
void PushUnitList(lua_State* L, const std::vector<UserUnit*>& list, bool nilWhenEmpty) {
  if (list.empty() && nilWhenEmpty) {
    lua_pushnil(L);
    return;
  }
  lua_newtable(L);
  int n = 0;
  for (UserUnit* u : list) {
    PushObject(L, u);
    lua_rawseti(L, -2, ++n);
  }
}

void ReadUnitList(lua_State* L, int idx, std::vector<UserUnit*>* out) {
  if (!lua_istable(L, idx)) return;
  lua_pushnil(L);
  while (lua_next(L, idx) != 0) {
    UserUnit* u = ToUnit(L, lua_gettop(L));
    if (u && !u->gone && std::find(out->begin(), out->end(), u) == out->end()) out->push_back(u);
    lua_pop(L, 1);
  }
}

// gamemain.OnSelectionChanged(oldSelection, newSelection, added, removed)
void ReportSelection(lua_State* L, const std::vector<UserUnit*>& before, const std::vector<UserUnit*>& now) {
  UnitStore& store = Store(L);
  if (store.reporting || !UserState::From(L)->gameInterface) return;
  std::vector<UserUnit*> added, removed;
  for (UserUnit* u : now)
    if (std::find(before.begin(), before.end(), u) == before.end()) added.push_back(u);
  for (UserUnit* u : before)
    if (std::find(now.begin(), now.end(), u) == now.end()) removed.push_back(u);
  int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/gamemain.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "OnSelectionChanged");
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      PushUnitList(L, before, false);
      PushUnitList(L, now, false);
      PushUnitList(L, added, false);
      PushUnitList(L, removed, false);
      store.reporting = true;
      if (lua_pcall(L, 4, 0, top + 1) != 0)
        Logf(LogLevel::Warning, "Error running '/lua/ui/game/gamemain.lua:OnSelectionChanged': %s",
             lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
      store.reporting = false;
    }
  }
  lua_settop(L, top);
}

// `always`: the script hears of it even when nothing changes (CheckForNecessaryUIRefresh). The original's
// CWldSession::SetSelection (0x896140) tells its listeners every time, changed or not (0x896352 -> 0x8986f0, the
// SelectionListener among them: 0x869060 calls OnSelectionChanged), and only the set of ids it hands the simulation
// (0x8964cf) and UI_EndCommandMode (0x8964d1) wait for something added or removed (0x89638d); ours keeps its other
// callers' old way (nothing when nothing changes). The command mode (an order's button, a building to place) ends
// AFTER the script has heard of the selection: OnSelectionChanged still sees the mode, and when a unit of the
// selection died while others stay it starts the mode anew a moment later (gamemain.lua, a forked thread).
std::vector<uint32_t> IdsOf(const std::vector<UserUnit*>& units) {
  std::vector<uint32_t> ids;
  for (const UserUnit* u : units) ids.push_back(u->view.id);
  std::sort(ids.begin(), ids.end());
  return ids;
}
void SetSelection(lua_State* L, std::vector<UserUnit*> now, bool always = false) {
  UnitStore& store = Store(L);
  if (now == store.selection && !always) {
    store.selectionSetSize = store.selection.size();
    return;
  }
  std::vector<UserUnit*> before = store.selection;
  store.selection = std::move(now);
  // (IdleUnitSelector::OnEvent 0x865540: another selection, and +idle +goto begins anew)
  if (store.idleSteps && store.idleSteps->units != IdsOf(store.selection)) store.idleSteps.reset();
  store.selectionSetSize = store.selection.size();  // (0x89637b .. 0x896387)
  const std::vector<uint32_t> ids = IdsOf(store.selection);  // (the script may select again in between)
  ReportSelection(L, before, store.selection);
  if (UserState::From(L)->gameInterface && ids != IdsOf(before)) EndScriptCommandMode(L);
}

// --- globals ---

// GetSelectedUnits(): the selected units, or nil when there are none
int l_GetSelectedUnits(lua_State* L) {
  PushUnitList(L, Store(L).selection, true);
  return 1;
}
// SelectUnits(units): nil or an empty table selects nothing
// A unit the simulation's script has made unselectable (Unit:SetUnSelectable: a commander while
// it arrives) is not selected by the script either: the original's SelectUnits (0x8bd8f0) takes
// a unit only if its UserUnit says it may be selected (vt+0x30, 0x8c0500: not in the state
// UnSelectable; read by the engine track, docs/engine-answers.md "ui 18"). The game's own
// start-up (/lua/ui/game/gamemain.lua, StartupSequence) calls SelectUnits on the commander every
// tenth of a second until GetSelectedUnits gives something or GameTick() is above 50; the warp
// ends on tick 52, so there, as here, the commander is selected by the script only if a try
// happens to step over tick 51. Before this, ours took the commander two seconds before it
// could build: the build menu came up empty and stayed so until it was selected again.
//
// Whether a unit may be selected (UserUnit::IsSelectable, FA exe 0x8c0500 with FAF's patch at
// 0x1291519; read by the engine track, docs/engine-answers.md "ui 36", and again 2026-11-03): not if it
// is dead, in the state UnSelectable, not in SELECTABLE, being built and neither a FACTORY nor a
// CQUEMOV, or a unit that moves and hangs on something and is NOT a POD (cargo on a transport). A
// docked drone (a POD on its commander or station) may be selected. The disassembly: hanging on
// something (UserUnit+0x1a2, SSTIUnitVariableData+0xa, 0x8c0522) and moving (+0x148 vt+0x30
// IsMobile, 0x8c053b) set the flag (0x8c0569); in "POD" (0x8c0562) clears it again (0x8c056f), not
// in it keeps it (0x8c056d); a set flag is false (0x8c059c). (Until 2026-11-03 ours had the POD test
// the other way round: no docked drone of a commander, support commander or Kennel could be
// selected, not by the drone buttons either, and cargo could; Chris's big test of 2026-11-01.) The
// original asks only +0x1a2, the unit's parent pointer: UnitView::attached. Used by the scripts'
// SelectUnits and AddSelectUnits, and through CanSelectUnit by the mouse.
bool Moves(lua_State* L, const UserUnit* u);  // (below: its blueprint's motion type one of the eight of moving)
bool IsSelectable(lua_State* L, const UserUnit* u) {
  if (u->gone || u->view.dead || !u->view.selectable || !InCategory(L, u, "SELECTABLE")) return false;
  if (u->view.beingBuilt && !InCategory(L, u, "FACTORY") && !InCategory(L, u, "CQUEMOV")) return false;
  if (u->view.attached && Moves(L, u) && !InCategory(L, u, "POD")) return false;
  return true;
}
// What the mouse may select (CWldSession::CanSelectUnit 0x865830, read 2026-10-16; notes in the ui
// chat's scratchpad helper_selectable\findings.md): the click, the box and the double click all ask
// it. A unit that may be selected (IsSelectable: so not a building under construction unless it is a
// factory) and of the player's army. (Not built: its bypass by the console's UI_SelectAnything.)
// The player's army (0-based, -1: none) without waiting for a beat that runs on its own thread: the beat's
// copy once there is one (as GetFocusArmy). The mouse's paths ask it every frame.
int FocusArmyNow(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->economyCopied) return user->focusArmyCopy;
  Sim* sim = user->HasSim() ? TheSim(L) : nullptr;
  return sim ? sim->focusArmy : -1;
}
// The simulation's tick in the same way (as GameTick: the last sync's), 0 without a session.
uint32_t TickNow(lua_State* L) {
  UserState* user = UserState::From(L);
  if (user->economyCopied) return user->tickCopy;
  Sim* sim = user->HasSim() ? TheSim(L) : nullptr;
  return sim ? sim->tick() : 0;
}
// The armies in the same way (as GetArmiesTable): the beat's copy, else asked now into `asked`.
const std::vector<ArmyView>& ArmiesNow(lua_State* L, std::vector<ArmyView>* asked) {
  UserState* user = UserState::From(L);
  if (user->economyCopied || !user->HasSim()) return user->armiesCopy;
  *asked = ArmyViews(*TheSim(L));
  return *asked;
}
// Whether the game was started with cheats on (its Options.CheatsEnabled; INFERRED to be the session's byte
// +0x4d4 the original asks beside UI_SelectAnything).
bool CheatsOn(lua_State* L) {
  bool cheats = false;
  const int top = lua_gettop(L);
  lua_getglobal(L, "SessionGetScenarioInfo");
  if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "Options");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "CheatsEnabled");
      lua_gettable(L, -2);
      cheats = lua_isstring(L, -1) && std::string(lua_tostring(L, -1)) == "true";
    }
  }
  lua_settop(L, top);
  return cheats;
}
bool CanSelectUnit(lua_State* L, const UserUnit* u) {
  if (Looks().selectAnything && !u->gone && CheatsOn(L)) return true;  // (the console's UI_SelectAnything, with cheats)
  const int focus = FocusArmyNow(L);
  return focus >= 0 && IsSelectable(L, u) && u->view.army == focus + 1;
}
// A blueprint's Physics.MotionType as the original numbers it (FA exe 0x51fb40: None 0, Land 1, Air 2, Water 3,
// Biped 4, SurfacingSub 5, Amphibious 6, Hover 7, AmphibiousFloating 8, Special 9), looked up once per blueprint;
// a unit "moves" (UserUnit::IsMobile 0x8c04e0) with one of 1 .. 8.
int MotionTypeOf(lua_State* L, const std::string& blueprint) {
  UnitStore& store = Store(L);
  auto it = store.motionTypes.find(blueprint);
  if (it != store.motionTypes.end()) return it->second;
  static const char* const kNames[] = {"RULEUMT_None", "RULEUMT_Land", "RULEUMT_Air", "RULEUMT_Water", "RULEUMT_Biped",
                                       "RULEUMT_SurfacingSub", "RULEUMT_Amphibious", "RULEUMT_Hover",
                                       "RULEUMT_AmphibiousFloating", "RULEUMT_Special"};
  int type = 0;
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Physics");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "MotionType");
      lua_rawget(L, -2);
      if (lua_isstring(L, -1))
        for (int i = 0; i < 10; ++i)
          if (std::strcmp(lua_tostring(L, -1), kNames[i]) == 0) type = i;
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  store.motionTypes[blueprint] = type;
  return type;
}
// How many formations the game's /lua/formations.lua has for these units (FA exe 0x575a30 with the kind of 0x8381e0, READ
// 2026-12-24: SurfaceFormations without an air unit (Physics.MotionType 2), AirFormations with nothing else,
// ComboFormations for both). The game's own and FAF's have two of each: the attack's, then the growth's.
int FormationCount(lua_State* L, const std::vector<UserUnit*>& units) {
  bool air = false, other = false;
  for (const UserUnit* u : units) (MotionTypeOf(L, u->view.blueprint) == 2 ? air : other) = true;
  const int top = lua_gettop(L);
  int n = 0;
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/formations.lua");
  if (lua_pcall(L, 1, 1, 0) != 0) {
    Logf(LogLevel::Warning, "the formations' script: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
  } else if (lua_istable(L, -1)) {
    lua_pushstring(L, air ? (other ? "ComboFormations" : "AirFormations") : "SurfaceFormations");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) n = luaL_getn(L, -1);
  }
  lua_settop(L, top);
  return n;
}
bool Moves(lua_State* L, const UserUnit* u) {
  const int type = MotionTypeOf(L, u->view.blueprint);
  return type >= 1 && type <= 8;
}

// Whether the simulation's category set `set` (-1: none) holds the blueprint with that category index (the
// beat's copy of the table; bit i & 63 of word i >> 6, as CategorySets gives them).
bool SetHas(const UnitStore& store, int set, int index) {
  if (set < 0 || index < 0 || static_cast<size_t>(set) >= store.categorySets.size()) return false;
  const std::vector<uint64_t>& words = store.categorySets[static_cast<size_t>(set)];
  const size_t w = static_cast<size_t>(index) >> 6;
  return w < words.size() && ((words[w] >> (index & 63)) & 1u) != 0;
}

// UserUnit::CanAttackTarget (FA exe 0x8c0d30; read 2026-10-16 by the ui chat's helper and the engine track,
// docs/engine-answers.md "ui 37"): whether `s` can attack `t`, by its weapons as the simulation last set them
// (UnitView::weapons: the layers the scripts gave each, its ranges, its target restrictions).
// - No target (nullptr: the place under the mouse): with checkRange a unit that moves can; one that does not
//   if the place is strictly within some weapon's ranges (2D). Without checkRange: no.
// - A unit that moves, with auto-surface on: an OVERLAYANTIAIR one at a target in the air, an OVERLAYDIRECTFIRE
//   one at one on land; on land, an amphibious one (MotionType 6 or 8) with OVERLAYANTINAVY at one under water
//   or on the seabed; on the seabed, an amphibious one (6) with OVERLAYDIRECTFIRE at one on land.
// - Else a weapon that fires at the target's layer, whose restrictions do not keep the target out: for a unit
//   that moves (or without checkRange) that is enough; one that does not needs the target within that weapon's
//   ranges (2D, the ends counted), else the next weapon is asked.
bool CanAttackTarget(lua_State* L, const UserUnit* s, const UserUnit* t, bool checkRange) {
  const int motion = MotionTypeOf(L, s->view.blueprint);
  const bool mobile = motion >= 1 && motion <= 8;
  const std::vector<WeaponView>& weapons = s->view.weapons;
  if (!t) {
    if (!checkRange) return false;
    if (mobile) return true;
    float at[3];
    if (!MouseWorldPlace(L, at)) return false;
    const float dx = at[0] - s->view.position[0], dz = at[2] - s->view.position[2];
    const float d = std::sqrt(dx * dx + dz * dz);
    for (const WeaponView& w : weapons)
      if (w.minRadius < d && d < w.maxRadius) return true;
    return false;
  }
  const int tl = t->view.layer, sl = s->view.layer;
  if (mobile) {
    if (s->view.autoSurfaceMode) {
      if (tl == 16 && InCategory(L, s, "OVERLAYANTIAIR")) return true;
      if (tl == 1 && InCategory(L, s, "OVERLAYDIRECTFIRE")) return true;
    }
    if (sl == 1 && (tl == 4 || tl == 2) && (motion == 6 || motion == 8) && InCategory(L, s, "OVERLAYANTINAVY")) return true;
    if (sl == 2 && tl == 1 && motion == 6 && InCategory(L, s, "OVERLAYDIRECTFIRE")) return true;
  }
  const UnitStore& store = Store(L);
  float d = 0;
  if (checkRange) {
    const float dx = t->view.position[0] - s->view.position[0], dz = t->view.position[2] - s->view.position[2];
    d = std::sqrt(dx * dx + dz * dz);
  }
  for (const WeaponView& w : weapons) {
    if (!(w.layerCaps & tl)) continue;
    if (SetHas(store, w.disallow, t->view.categoryIndex)) continue;
    if (w.onlyAllow >= 0 && !SetHas(store, w.onlyAllow, t->view.categoryIndex)) continue;
    if (mobile || !checkRange) return true;
    if (w.minRadius <= d && d <= w.maxRadius) return true;
  }
  return false;
}
// Whether any of these units can attack `t` (FA exe 0x81d080, the right click's test): not when there is no
// target, it is dead, or it is gone.
bool AnyCanAttack(lua_State* L, const std::vector<UserUnit*>& units, const UserUnit* t) {
  if (!t || t->gone || t->view.dead) return false;
  for (const UserUnit* s : units)
    if (CanAttackTarget(L, s, t, true)) return true;
  return false;
}

void DropUnselectable(lua_State* L, std::vector<UserUnit*>* list) {
  list->erase(std::remove_if(list->begin(), list->end(), [L](const UserUnit* u) { return !IsSelectable(L, u); }), list->end());
}
// (FA exe 0x8bd8f0, read by the engine track, "ui 36": a unit that may not be selected gives its
// place to the unit it hangs on, if that one may be selected and is a TRANSPORTATION: one level.)
int l_SelectUnits(lua_State* L) {
  std::vector<UserUnit*> list, now;
  ReadUnitList(L, 1, &list);
  UnitStore& store = Store(L);
  for (UserUnit* u : list) {
    if (u->view.dead) continue;
    UserUnit* take = u;
    if (!IsSelectable(L, u)) {
      auto parent = store.units.find(u->view.parent);
      take = u->view.parent != 0xffffffffu && parent != store.units.end() && IsSelectable(L, parent->second.get()) &&
                     InCategory(L, parent->second.get(), "TRANSPORTATION")
                 ? parent->second.get()
                 : nullptr;
    }
    if (take && std::find(now.begin(), now.end(), take) == now.end()) now.push_back(take);
  }
  SetSelection(L, now);
  return 0;
}
// ValidateUnitsList(units) (FA exe 0x8bc5f0): the units of the list that still exist and are not
// dead, in the list's order, a unit given twice kept twice.
int l_ValidateUnitsList(lua_State* L) {
  std::vector<UserUnit*> list;
  if (lua_istable(L, 1)) {
    const int n = luaL_getn(L, 1);
    for (int i = 1; i <= n; ++i) {
      lua_rawgeti(L, 1, i);
      UserUnit* u = ToUnit(L, lua_gettop(L));
      if (u && !u->gone && !u->view.dead) list.push_back(u);
      lua_pop(L, 1);
    }
  }
  PushUnitList(L, list, false);
  return 1;
}
// GetUnitById(id): the unit of an entity id (a string, as GetEntityId gives it)
int l_GetUnitById(lua_State* L) {
  UnitStore& store = Store(L);
  auto it = store.units.find(static_cast<uint32_t>(std::strtoul(luaL_checkstring(L, 1), nullptr, 10)));
  if (it == store.units.end() || it->second->gone) lua_pushnil(L);
  else PushObject(L, it->second.get());
  return 1;
}

// moho64ui_UnitBuilt(id): not an engine function of the original. The host's own for tests: what the interface's copy of
// the unit says of its building as of the last sync, {blueprint =, fraction =, beingBuilt =, mesh =, dead =}; nil for an
// id it does not know.
int l_UnitBuiltForTests(lua_State* L) {
  UnitStore& store = Store(L);
  auto it = store.units.find(static_cast<uint32_t>(std::strtoul(luaL_checkstring(L, 1), nullptr, 10)));
  if (it == store.units.end() || it->second->gone) {
    lua_pushnil(L);
    return 1;
  }
  const auto& v = it->second->view;
  lua_newtable(L);
  lua_pushstring(L, "blueprint");
  lua_pushstring(L, v.blueprint.c_str());
  lua_rawset(L, -3);
  lua_pushstring(L, "fraction");
  lua_pushnumber(L, v.fractionComplete);
  lua_rawset(L, -3);
  lua_pushstring(L, "beingBuilt");
  lua_pushboolean(L, v.beingBuilt);
  lua_rawset(L, -3);
  lua_pushstring(L, "mesh");
  lua_pushstring(L, v.mesh.c_str());
  lua_rawset(L, -3);
  lua_pushstring(L, "dead");
  lua_pushboolean(L, v.dead);
  lua_rawset(L, -3);
  return 1;
}

// AddSelectUnits(units) (FA exe 0x8bdc30): these units join the selection.
int l_AddSelectUnits(lua_State* L) {
  std::vector<UserUnit*> now = Store(L).selection;
  ReadUnitList(L, 1, &now);
  DropUnselectable(L, &now);
  SetSelection(L, now);
  return 0;
}

// Whether a unit is in the original's state "BeingUpgraded" (0x25): the building that an upgrade
// is putting up in place of the old one. INFERRED from what the engine's view gives: unfinished,
// a structure, and made by a structure (a factory's units are mobile).
bool BeingUpgraded(lua_State* L, Sim* sim, const UserUnit* u) {
  (void)sim;
  if (!u->view.beingBuilt || !InCategory(L, u, "STRUCTURE") || u->view.creator == 0xffffffffu) return false;
  auto it = Store(L).units.find(u->view.creator);
  return it != Store(L).units.end() && !it->second->gone && InCategory(L, it->second.get(), "STRUCTURE");
}

// The box around a unit for the camera: the original takes the model's box; here the
// blueprint's SizeX and SizeZ about the unit's place.
void UnitBox(lua_State* L, const UserUnit* u, float lo[3], float hi[3]) {
  float sx = 1, sz = 1;
  int top = lua_gettop(L);
  PushBlueprint(L, u->view.blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "SizeX");
    lua_rawget(L, -2);
    if (lua_isnumber(L, -1)) sx = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    lua_pushstring(L, "SizeZ");
    lua_rawget(L, -2);
    if (lua_isnumber(L, -1)) sz = static_cast<float>(lua_tonumber(L, -1));
  }
  lua_settop(L, top);
  const float* p = u->view.position;
  lo[0] = p[0] - sx * 0.5f, lo[1] = p[1], lo[2] = p[2] - sz * 0.5f;
  hi[0] = p[0] + sx * 0.5f, hi[1] = p[1], hi[2] = p[2] + sz * 0.5f;
}
// The world camera shows one unit: its box and 20 more on every side across (the camera's slot
// 11, FA exe 0x7a8580).
void ShowUnit(lua_State* L, const UserUnit* u, float seconds) {
  float lo[3], hi[3];
  UnitBox(L, u, lo, hi);
  lo[0] -= 20, lo[2] -= 20, hi[0] += 20, hi[2] += 20;
  WorldCameraShowBox(L, lo, hi, seconds);
}

// UISelectionByCategory(expression, addToCurSel, inViewFrustum, nearestToMouse, mustBeIdle)
// (FA exe 0x866db0) and the console command UI_SelectByCategory (0x866a30), the work of both in
// 0x8662b0: the keys for "select all engineers", "nearest idle engineer", "all on screen" and
// their like. As read there:
// - the units asked: those the world camera has in view, or all;
// - of them the player's own selectable ones in the category; with mustBeIdle only finished
//   ones with no orders (the unit's byte +0x1a2 clear and its command list empty);
// - with nearestToMouse only the one nearest to the place of the world under the mouse;
//   without it every one that is not a building being upgraded (unit state 0x25);
// - with addToCurSel they join the selection, else they are the selection (none found: nothing
//   is selected);
// - the command's two more: without engineers and commanders (+excludeengineers), and the world
//   camera goes to what was selected (+goto: one unit as UISelectAndZoomTo shows it, several by
//   the box around them all). With +idle as well the steps of one selection
//   (READ, IdleUnitSelector::CycleCameraFocus 0x865590): the first use only selects; the next goes to it at the zoom
//   there is; the one after shows it from close by; then these two in turn. Another selection begins anew.
// False when the expression cannot be read.
bool SelectUnitsByCategory(lua_State* L, const char* expr, bool add, bool inView, bool nearest, bool idle, bool goTo,
                           bool noEngineers) {
  Sim* const sim = nullptr;  // (BeingUpgraded reads the views only; the focus army is the last sync's)
  std::vector<uint64_t> bits;
  SimBlueprints* bps = SimBlueprints::From(L);
  if (!UserState::From(L)->HasSim() || !bps || !ParseCategory(L, expr, bits)) return false;
  const int focusArmy = FocusArmyNow(L);
  UnitStore& store = Store(L);
  std::vector<UserUnit*> asked;
  std::vector<uint32_t> ids;
  if (inView && UnitsOnScreen(L, &ids)) {
    std::sort(ids.begin(), ids.end());
    for (uint32_t id : ids) {
      auto it = store.units.find(id);
      if (it != store.units.end()) asked.push_back(it->second.get());
    }
  } else {
    for (auto& [id, u] : store.units)
      if (!inView || PlaceInCameraView(L, u->view.position)) asked.push_back(u.get());
  }
  std::vector<UserUnit*> now;
  if (add) now = store.selection;
  float mouse[3] = {0, 0, 0};
  if (nearest) MouseWorldPlace(L, mouse);
  UserUnit* best = nullptr;
  float bestDistance = std::numeric_limits<float>::max();
  for (UserUnit* u : asked) {
    // (selectable as the mouse's units are, UserUnit::IsSelectable 0x8c0500: the unit's vtable slot 0x30, called at
    // 0x86647e, then the army at 0x86649e; so FAF's guard dummy ZXA0003 on a drone, not SELECTABLE, is never taken by
    // ALLUNITS. Not built: the debug switch ui_SelAnyUnit 0x10a645e, which with the session's cheats takes any unit.)
    if (!IsSelectable(L, u) || u->view.army != focusArmy + 1) continue;
    // (idle, FA exe 0x8664c6: not hanging on a parent, docked, loaded or stored (UserUnit+0x1a2),
    // and nothing in its queue; until 2026-10-16 this read "being built", a wrong reading)
    if (idle && !NothingToDo(L, u)) continue;
    const BlueprintInfo* bp = bps->Find(u->view.blueprint);
    if (!bp || bp->entityIndex < 0 || static_cast<size_t>(bp->entityIndex >> 6) >= bits.size() ||
        !(bits[bp->entityIndex >> 6] >> (bp->entityIndex & 63) & 1))
      continue;
    if (noEngineers && (InCategory(L, u, "ENGINEER") || InCategory(L, u, "COMMAND"))) continue;
    if (nearest) {
      float dx = u->view.position[0] - mouse[0], dy = u->view.position[1] - mouse[1], dz = u->view.position[2] - mouse[2];
      float d = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (d < bestDistance) bestDistance = d, best = u;
    } else if (!BeingUpgraded(L, sim, u) && std::find(now.begin(), now.end(), u) == now.end()) {
      now.push_back(u);
    }
  }
  if (best && std::find(now.begin(), now.end(), best) == now.end()) now.push_back(best);
  if (goTo && idle && !now.empty()) {
    if (!store.idleSteps) {
      store.idleSteps = UnitStore::IdleSteps{IdsOf(now), false};
    } else if (!store.idleSteps->close) {
      WorldCameraGoTo(L, IdsOf(now));
      store.idleSteps->close = true;
    } else {
      float lo[3], hi[3];
      UnitBox(L, now[0], lo, hi);
      WorldCameraShowBox(L, lo, hi, 0);
      store.idleSteps->close = false;
    }
  } else if (goTo && now.size() == 1) {
    ShowUnit(L, now[0], 0);
  } else if (goTo && !now.empty()) {
    float lo[3], hi[3];
    for (size_t i = 0; i < now.size(); ++i) {
      float a[3], b[3];
      UnitBox(L, now[i], a, b);
      for (int k = 0; k < 3; ++k) lo[k] = i ? std::min(lo[k], a[k]) : a[k], hi[k] = i ? std::max(hi[k], b[k]) : b[k];
    }
    WorldCameraShowBox(L, lo, hi, 0);
  }
  SetSelection(L, now);
  return true;
}
int l_UISelectionByCategory(lua_State* L) {
  const char* expr = luaL_checkstring(L, 1);
  if (!SelectUnitsByCategory(L, expr, lua_toboolean(L, 2) != 0, lua_toboolean(L, 3) != 0, lua_toboolean(L, 4) != 0,
                             lua_toboolean(L, 5) != 0, false, false))
    return luaL_error(L, "Invalid category expression: %s", expr);
  return 0;
}

// UIZoomTo(units, [seconds]) (FA exe 0x867240): the world camera shows these units. The box it
// is given: across, from the least to the greatest x and z of the units' places, 20 more on
// every side; in height, their mean height with half the larger of the two spans and 20 above
// and below. (So one unit alone is seen from a zoom of 40.)
int l_UIZoomTo(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  if (list.empty()) return 0;
  float lo[3], hi[3], height = 0;
  for (size_t i = 0; i < list.size(); ++i) {
    const float* p = list[i]->view.position;
    for (int k = 0; k < 3; k += 2) {
      lo[k] = i ? std::min(lo[k], p[k]) : p[k];
      hi[k] = i ? std::max(hi[k], p[k]) : p[k];
    }
    height += p[1];
  }
  height /= static_cast<float>(list.size());
  float half = std::max(hi[0] - lo[0], hi[2] - lo[2]) * 0.5f;
  lo[0] -= 20, lo[2] -= 20, hi[0] += 20, hi[2] += 20;
  lo[1] = height - half - 20, hi[1] = height + half + 20;
  WorldCameraShowBox(L, lo, hi, lua_isnumber(L, 2) ? static_cast<float>(lua_tonumber(L, 2)) : 0);
  return 0;
}

// UISelectAndZoomTo(unit, [seconds]) (FA exe 0x866fc0): the unit becomes the selection and the
// world camera shows it.
int l_UISelectAndZoomTo(lua_State* L) {
  UserUnit* u = ToUnit(L, 1);
  if (!u || u->gone) return 0;
  SetSelection(L, {u});
  ShowUnit(L, u, lua_isnumber(L, 2) ? static_cast<float>(lua_tonumber(L, 2)) : 0);
  return 0;
}

// The kinds in the three lists at the screen's edge, as the original's UserUnit sorts itself into them (its constructor,
// FA exe 0x8bf676 .. 0x8bf8cd, READ 2026-12-24): a FACTORY that is a STRUCTURE is a factory (not the Fatboy, nor a
// carrier); a kind with General.QuickSelectPriority above 0 is an avatar (the game's four commanders); of the rest an
// ENGINEER is an engineer unless it is COMMAND, SCOUT or UNTARGETABLE (the Cybran build drone).
void ReadFocusKinds(lua_State* L, const SimBlueprints* bps, UnitStore* store) {
  store->kindsRead = true;
  auto in = [&](const char* category, int kind) {
    const auto it = bps->Categories().find(category);
    return it != bps->Categories().end() && std::binary_search(it->second.begin(), it->second.end(), kind);
  };
  for (int kind = 0; kind < bps->EntityCount(); ++kind) {
    const BlueprintInfo* bp = bps->ByEntityIndex(kind);
    if (!bp) continue;
    int rank = 0;
    PushBlueprint(L, bp->id);
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, "General");
      if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "QuickSelectPriority");
        if (lua_isnumber(L, -1)) rank = static_cast<int>(lua_tonumber(L, -1));
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (in("FACTORY", kind) && in("STRUCTURE", kind)) store->factoryKinds.push_back(kind);
    if (rank > 0) {
      store->avatarKinds.push_back(kind);
      store->avatarRank[kind] = rank;
      continue;
    }
    if (in("ENGINEER", kind) && !in("COMMAND", kind) && !in("SCOUT", kind) && !in("UNTARGETABLE", kind)) store->engineerKinds.push_back(kind);
  }
}
// The focus army's units of one of those lists that fit a test.
template <class Test>
void FocusUnits(lua_State* L, std::vector<int> UnitStore::* kinds, Test test, std::vector<UserUnit*>* out) {
  int army = FocusArmyNow(L) + 1;
  const SimBlueprints* bps = SimBlueprints::From(L);
  if (!bps) return;
  UnitStore& store = Store(L);
  if (!store.kindsRead) ReadFocusKinds(L, bps, &store);
  for (auto& [id, u] : store.units)
    if (!u->gone && !u->view.dead && u->view.army == army && InCategoryList(bps, u.get(), store.*kinds) && test(*u))
      out->push_back(u.get());
}
// GetArmyAvatars(): the focus army's commanders (the lowest QuickSelectPriority first, 0x8b2300), nil when it has none; nothing at all without a
// focus army (a replay, an observer): FA exe 0x8bccb0 returns no value then, and pushes nil
// (0x8bce0d) for an empty list. (/lua/ui/game/gamemain.lua's OnFirstUpdate tests the result
// before taking avatars[1]: with an empty table the replay's start stopped there.)
int l_GetArmyAvatars(lua_State* L) {
  if (FocusArmyNow(L) < 0) return 0;
  std::vector<UserUnit*> list;
  FocusUnits(L, &UnitStore::avatarKinds, [](const UserUnit&) { return true; }, &list);
  const SimBlueprints* bps = SimBlueprints::From(L);
  const auto rank = [&](const UserUnit* u) { return Store(L).avatarRank[BlueprintOf(bps, u)->entityIndex]; };
  std::stable_sort(list.begin(), list.end(), [&](const UserUnit* a, const UserUnit* b) { return rank(a) < rank(b); });
  PushUnitList(L, list, true);
  return 1;
}
// GetIdleEngineers() / GetIdleFactories(): the focus army's finished engineers / factories with
// nothing to do, or nil
int l_GetIdleEngineers(lua_State* L) {
  std::vector<UserUnit*> list;
  FocusUnits(L, &UnitStore::engineerKinds, [&](const UserUnit& u) { return !u.view.beingBuilt && NothingToDo(L, &u); }, &list);
  PushUnitList(L, list, true);
  return 1;
}
int l_GetIdleFactories(lua_State* L) {
  std::vector<UserUnit*> list;
  FocusUnits(L, &UnitStore::factoryKinds, [&](const UserUnit& u) { return !u.view.beingBuilt && NothingToDo(L, &u); }, &list);
  PushUnitList(L, list, true);
  return 1;
}

// The set Economy.BuildableCategory names, of the blueprint at `table` on the stack; `out` has the categories' size.
void BuildableOf(lua_State* L, int table, std::vector<uint64_t>* out) {
  std::vector<uint64_t> part;
  std::fill(out->begin(), out->end(), 0);
  lua_pushstring(L, "Economy");
  lua_gettable(L, table);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "BuildableCategory");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      int t = lua_gettop(L);
      for (int i = 1;; ++i) {
        lua_rawgeti(L, t, i);
        if (!lua_isstring(L, -1)) {
          lua_pop(L, 1);
          break;
        }
        if (ParseCategory(L, lua_tostring(L, -1), part))
          for (size_t w = 0; w < out->size() && w < part.size(); ++w) (*out)[w] |= part[w];
        lua_pop(L, 1);
      }
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
}
// What the unit itself may not build now is taken off `out`.
void TakeRestricted(lua_State* L, UserUnit* u, std::vector<uint64_t>* out) {
  std::vector<uint64_t> part;
  for (const std::string& id : RestrictionsOf(L, u))
    if (ParseCategory(L, id.c_str(), part))
      for (size_t w = 0; w < out->size() && w < part.size(); ++w) (*out)[w] &= ~part[w];
}
// Whether the unit, as it stands (no upgrade of its queue counted), can build `blueprint`.
bool CanBuildAsItIs(lua_State* L, UserUnit* u, const std::string& blueprint) {
  std::vector<uint64_t> mine(static_cast<size_t>(CategoryWordCount(L)), 0), part;
  PushBlueprint(L, u->view.blueprint);
  if (lua_istable(L, -1)) BuildableOf(L, lua_gettop(L), &mine);
  lua_pop(L, 1);
  TakeRestricted(L, u, &mine);
  if (!ParseCategory(L, blueprint.c_str(), part)) return false;
  for (size_t w = 0; w < mine.size() && w < part.size(); ++w)
    if (mine[w] & part[w]) return true;
  return false;
}

// GetUnitCommandData(units): what the selected units can do, as the orders and construction panels
// need it: the names of their orders (General.CommandCaps), of their toggles (General.ToggleCaps),
// and the category of everything they can build (Economy.BuildableCategory). Each is the union
// over the units. (First version: build restrictions and upgrades a unit does not have yet are
// not taken off.)
int l_GetUnitCommandData(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  lua_settop(L, 1);
  lua_newtable(L);  // 2: orders
  lua_newtable(L);  // 3: toggles
  lua_pushnil(L);   // 4: buildable category (made at the end, from `total`)
  std::vector<uint64_t> total(static_cast<size_t>(CategoryWordCount(L)), 0);
  // In the blueprints as the engine keeps them, a set of orders or toggles is a bit set written
  // as text: the one name when a single bit is set, else the number.
  static const char* const kOrders[] = {"RULEUCC_Move", "RULEUCC_Stop", "RULEUCC_Attack", "RULEUCC_Guard", "RULEUCC_Patrol",
                                        "RULEUCC_RetaliateToggle", "RULEUCC_Repair", "RULEUCC_Capture", "RULEUCC_Transport",
                                        "RULEUCC_CallTransport", "RULEUCC_Nuke", "RULEUCC_Tactical", "RULEUCC_Teleport",
                                        "RULEUCC_Ferry", "RULEUCC_SiloBuildTactical", "RULEUCC_SiloBuildNuke",
                                        "RULEUCC_Sacrifice", "RULEUCC_Pause", "RULEUCC_Overcharge", "RULEUCC_Dive",
                                        "RULEUCC_Reclaim", "RULEUCC_SpecialAction", "RULEUCC_Dock", "RULEUCC_Script"};
  static const char* const kToggles[] = {"RULEUTC_ShieldToggle", "RULEUTC_WeaponToggle", "RULEUTC_JammingToggle",
                                         "RULEUTC_IntelToggle", "RULEUTC_ProductionToggle", "RULEUTC_StealthToggle",
                                         "RULEUTC_GenericToggle", "RULEUTC_SpecialToggle", "RULEUTC_CloakToggle"};
  uint32_t masks[4] = {0, 0, 0, 0};  // the bits for the tables at stack index 2 (orders) and 3 (toggles)
  bool first = true;
  for (UserUnit* u : list) {
    // What the unit can do right now: its caps as the beat's copy has them (engine ui 26: the
    // unit's own, no asking the simulation for each unit). The orders and toggles of all the units.
    masks[2] |= u->view.commandCaps;
    masks[3] |= u->view.toggleCaps;
    PushBlueprint(L, u->view.blueprint);
    if (!lua_istable(L, -1)) {
      lua_pop(L, 1);
      std::fill(total.begin(), total.end(), 0);  // (a unit without a blueprint builds nothing)
      first = false;
      continue;
    }
    // What it can build: the sets its blueprint names, less what the unit itself may not build now
    // (its script's AddBuildRestriction: a commander without its upgrades, a factory before its
    // own; the engine's UnitRestrictedBlueprints).
    std::vector<uint64_t> mine(total.size(), 0), part;
    auto buildable = [&](int table, std::vector<uint64_t>* out) { BuildableOf(L, table, out); };
    auto restricted = [&](std::vector<uint64_t>* out) { TakeRestricted(L, u, out); };
    buildable(lua_gettop(L), &mine);
    lua_pop(L, 1);
    restricted(&mine);
    // The upgrades in its queue (FA exe 0x840130 with 0x8c1220, READ 2026-11-03: 0x8c1220 lists the blueprints of the
    // unit's Upgrade orders (type 0x1b) in queue order; for each, 0x8403f7 .. 0x8404e0 makes the set again from that
    // blueprint's BuildableCategory (bp+0x528) times the army's set less the unit's restrictions (0x84040d, 0x840429)
    // and ASSIGNS it (0x4028e0), then takes the upgrade's own blueprint out of it (BVIntSet::RemoveAllFrom 0x401a90)):
    // so a T1 factory with its upgrade queued offers the T2 units behind it, the last queued upgrade wins, and the same
    // upgrade cannot be queued twice. The queue as the interface holds it (StateOf: the sync's copy with the orders
    // issued since). INFERRED: the set 0x840429 takes off is the unit's restrictions (as for its own set, 0x84035f).
    UnitStateView st;
    if (StateOf(L, u, &st))
      for (const CommandView& c : st.queue) {
        if (c.type != static_cast<int>(CommandType::Upgrade) || c.blueprint.empty()) continue;
        PushBlueprint(L, c.blueprint);
        if (lua_istable(L, -1)) buildable(lua_gettop(L), &mine);
        else std::fill(mine.begin(), mine.end(), 0);
        lua_pop(L, 1);
        restricted(&mine);
        if (ParseCategory(L, c.blueprint.c_str(), part))
          for (size_t w = 0; w < mine.size() && w < part.size(); ++w) mine[w] &= ~part[w];
      }
    // What all of them can build (FA exe 0x840130: each unit's set, the first as it is, every later
    // one intersected with it, BVIntSet::IntersectWith 0x401af0; a unit that builds nothing in the
    // selection leaves nothing to build, as in the original).
    for (size_t w = 0; w < total.size(); ++w) total[w] = first ? mine[w] : (total[w] & mine[w]);
    first = false;
  }
  for (int i = 0, n = 0; i < 24; ++i)
    if (masks[2] & (1u << i)) {
      lua_pushstring(L, kOrders[i]);
      lua_rawseti(L, 2, ++n);
    }
  for (int i = 0, n = 0; i < 9; ++i)
    if (masks[3] & (1u << i)) {
      lua_pushstring(L, kToggles[i]);
      lua_rawseti(L, 3, ++n);
    }
  // What the player's army may not build is taken off (the engine's list of restricted blueprints; the last sync's
  // copy, RefreshUnitCopies: it changes only in a beat).
  if (UserState::From(L)->HasSim()) {
    std::vector<uint64_t> part;
    UnitStore& store = Store(L);
    std::vector<std::string> asked;
    if (!store.armyRestrictedCopied) asked = RestrictedBlueprints(*TheSim(L), FocusArmyNow(L) + 1);
    for (const std::string& id : store.armyRestrictedCopied ? store.armyRestrictedCopy : asked)
      if (ParseCategory(L, id.c_str(), part))
        for (size_t w = 0; w < total.size() && w < part.size(); ++w) total[w] &= ~part[w];
  }
  // (Always a category, also when nothing can be built: the game's script hands it to
  // EntityCategoryContains without looking, gamemain.lua 658.)
  uint64_t* words = PushCategory(L);
  for (size_t w = 0; w < total.size(); ++w) words[w] = total[w];
  lua_replace(L, 4);
  lua_settop(L, 4);
  return 3;
}

// What the order buttons ask about the selected units' states. The interface does not get the
// states from the simulation yet, so each answers with the state a new unit is in: fire state 0
// (return fire), no script bit set, not paused, no automatic mode; nothing attached or assisting.
int l_ListZero(lua_State* L) {
  lua_pushnumber(L, 0);
  return 1;
}
int l_ListFalse(lua_State* L) {
  lua_pushboolean(L, 0);
  return 1;
}
// GetIsPaused(units), GetIsAutoMode(units), GetIsAutoSurfaceMode(units), GetScriptBit(units, bit):
// what the order buttons show as switched on: true when any of the units has it (READ: the loops of
// 0x8baa70 and 0x8bbc10, and the original's own help, "See if anyone in the list is auto building"); a script bit
// counts only for a unit that has that toggle now (its attributes' caps, 0x8bbd5e).
template <bool UnitStateView::*Field>
int l_ListSwitch(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  bool any = false;
  for (UserUnit* u : list) {
    UnitStateView s;
    if (!u->gone && StateOf(L, u, &s) && s.*Field) any = true;
  }
  lua_pushboolean(L, any);
  return 1;
}
int l_GetScriptBit(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  const int bit = static_cast<int>(luaL_optnumber(L, 2, 0));
  bool any = false;
  for (UserUnit* u : list) {
    UnitStateView s;
    if (!u->gone && bit >= 0 && bit < 32 && (u->view.toggleCaps & (1u << bit)) && StateOf(L, u, &s) && (s.scriptBits & (1u << bit))) any = true;
  }
  lua_pushboolean(L, any);
  return 1;
}
// GetAttachedUnitsList(units) (FA exe 0x8bc300; read by the engine track, "ui 36"): the units
// hanging on each of the given units (a transport's cargo), in the order they were attached; one
// level; a unit given twice lists its cargo twice. Dead ones, given or hanging, are left out.
// (The original's getter makes a nil, destroyed or foreign entry an error; ours passes over it, as
// our other lists for now.)
int l_GetAttachedUnitsList(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "GetAttachedUnitsList", 1, lua_gettop(L));
  std::vector<UserUnit*> out;
  if (lua_istable(L, 1)) {
    UnitStore& store = Store(L);
    const int n = luaL_getn(L, 1);
    for (int i = 1; i <= n; ++i) {
      lua_rawgeti(L, 1, i);
      UserUnit* u = ToUnit(L, lua_gettop(L));
      lua_pop(L, 1);
      if (!u || u->gone || u->view.dead) continue;
      for (uint32_t id : u->view.attachedUnits) {
        auto it = store.units.find(id);
        if (it != store.units.end() && !it->second->gone && !it->second->view.dead) out.push_back(it->second.get());
      }
    }
  }
  PushUnitList(L, out, false);
  return 1;
}
// GetAssistingUnitsList(units) (FA exe 0x8bc820; read by the engine track, "ui 36"): not the units
// guarding or assisting, but the drones of a drone station or carrier: for each given unit that is
// alive, finished and a PODSTAGINGPLATFORM or POD, the player's own living, finished POD units it
// made (their creator), or itself; each once. Within one given unit the original goes by its map
// of places, which the views cannot give: here by entity id (INFERRED stand-in). The game's
// orders.lua gives the first and the second to its two drone buttons. An observer gets none.
int l_GetAssistingUnitsList(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "GetAssistingUnitsList", 1, lua_gettop(L));
  std::vector<UserUnit*> out;
  const int focus = FocusArmyNow(L);
  if (lua_istable(L, 1) && focus >= 0) {
    UnitStore& store = Store(L);
    const int army = focus + 1;
    const int n = luaL_getn(L, 1);
    for (int i = 1; i <= n; ++i) {
      lua_rawgeti(L, 1, i);
      UserUnit* s = ToUnit(L, lua_gettop(L));
      lua_pop(L, 1);
      if (!s || s->gone || s->view.dead || s->view.beingBuilt) continue;
      if (!InCategory(L, s, "PODSTAGINGPLATFORM") && !InCategory(L, s, "POD")) continue;
      for (auto& [id, u] : store.units) {
        if (u->gone || u->view.dead || u->view.beingBuilt || u->view.army != army) continue;
        if (u->view.creator != s->view.id && u.get() != s) continue;
        if (!InCategory(L, u.get(), "POD") || std::find(out.begin(), out.end(), u.get()) != out.end()) continue;
        out.push_back(u.get());
      }
    }
  }
  PushUnitList(L, out, false);
  return 1;
}

// The engine's category functions know the simulation's own units; these stand in front of them
// so that the interface's units count by their blueprint.
int l_EntityCategoryContains(lua_State* L) {
  lua_settop(L, 2);
  if (UserUnit* u = ToUnit(L, 2)) {
    lua_pushstring(L, u->view.blueprint.c_str());
    lua_replace(L, 2);
  }
  lua_pushvalue(L, lua_upvalueindex(1));
  lua_insert(L, 1);
  lua_call(L, 2, 1);
  return 1;
}
// EntityCategoryFilterDown(category, units) keeps the units in the category, FilterOut the others.
int FilterUnits(lua_State* L, bool keepMembers) {
  lua_settop(L, 2);
  lua_newtable(L);
  if (!lua_istable(L, 2)) return 1;
  int n = 0;
  lua_pushnil(L);
  while (lua_next(L, 2) != 0) {
    int v = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, 1);
    if (UserUnit* u = ToUnit(L, v)) lua_pushstring(L, u->view.blueprint.c_str());
    else lua_pushvalue(L, v);
    bool member = lua_pcall(L, 2, 1, 0) == 0 && lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    // (FA exe 0x8ba2a0: FilterOut drops a blueprint id that names no blueprint, which FilterDown
    // drops anyway as a member of no category.)
    bool known = true;
    if (!keepMembers && lua_type(L, v) == LUA_TSTRING)
      if (SimBlueprints* bps = SimBlueprints::From(L)) known = bps->Find(lua_tostring(L, v)) != nullptr;
    if (member == keepMembers && known) {
      lua_pushvalue(L, v);
      lua_rawseti(L, 3, ++n);
    }
    lua_pop(L, 1);
  }
  return 1;
}
int l_EntityCategoryFilterDown(lua_State* L) { return FilterUnits(L, true); }
int l_EntityCategoryFilterOut(lua_State* L) { return FilterUnits(L, false); }

// --- a unit's methods ---

int l_GetEntityId(lua_State* L) {
  lua_pushstring(L, std::to_string(CheckUnit(L, 1)->view.id).c_str());
  return 1;
}
int l_GetUnitId(lua_State* L) {
  lua_pushstring(L, CheckUnit(L, 1)->view.blueprint.c_str());
  return 1;
}
// UserUnit:GetFootPrintSize() (FA exe 0x8c2250, READ 2026-12-24: the larger of the blueprint's Footprint.SizeX and
// SizeZ, the bytes bp+0xd8 and +0xd9; where the blueprint names none, its SizeX and SizeZ rounded up).
void FootprintOf(lua_State* L, const std::string& blueprint, int* x, int* z) {
  int* out[2] = {x, z};
  const char* fields[2] = {"SizeX", "SizeZ"};
  const int top = lua_gettop(L);
  PushBlueprint(L, blueprint);
  for (int i = 0; i < 2; ++i) {
    *out[i] = 1;
    if (!lua_istable(L, top + 1)) continue;
    float size = 0;
    lua_pushstring(L, "Footprint");
    lua_rawget(L, top + 1);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, fields[i]);
      lua_rawget(L, -2);
      size = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 0;
    }
    if (size <= 0) {
      lua_pushstring(L, fields[i]);
      lua_rawget(L, top + 1);
      size = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : 1;
    }
    *out[i] = std::max(1, std::min(255, static_cast<int>(std::ceil(size))));
    lua_settop(L, top + 1);
  }
  lua_settop(L, top);
}
int l_GetFootPrintSize(lua_State* L) {
  int x, z;
  FootprintOf(L, CheckUnit(L, 1)->view.blueprint, &x, &z);
  lua_pushnumber(L, std::max(x, z));
  return 1;
}
int l_GetBlueprint(lua_State* L) {
  PushBlueprint(L, CheckUnit(L, 1)->view.blueprint);
  return 1;
}
// UserUnit:CanAttackTarget(target, rangeCheck) (FA exe 0x8c2090): CanAttackTarget above; the target a unit
// (an error otherwise), rangeCheck true or false (nil: false).
int l_CanAttackTarget(lua_State* L) {
  if (lua_gettop(L) != 3)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "UserUnit:CanAttackTarget(target, rangeCheck)", 3, lua_gettop(L));
  UserUnit* s = CheckUnit(L, 1);
  UserUnit* t = CheckUnit(L, 2);
  lua_pushboolean(L, !t->gone && CanAttackTarget(L, s, t, lua_toboolean(L, 3) != 0));
  return 1;
}
// GetValidAttackingUnits() (FA exe 0x8bd410 / CWldSession::GetValidAttackingUnits 0x896090): the selected units
// that can attack the unit under the mouse (none there: the place under it), checking range; nil for none.
int l_GetValidAttackingUnits(lua_State* L) {
  if (!UserState::From(L)->HasSim()) return 0;
  if (lua_gettop(L) != 0)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "table GetValidAttackingUnits() - return a table of the currently selected units", 0, lua_gettop(L));
  UnitStore& store = Store(L);
  const uint32_t under = UnitUnderMouse(L);
  auto it = under == 0xffffffffu ? store.units.end() : store.units.find(under);
  const UserUnit* t = it != store.units.end() && !it->second->gone ? it->second.get() : nullptr;
  std::vector<UserUnit*> valid;
  for (UserUnit* s : store.selection)
    if (!s->gone && CanAttackTarget(L, s, t, true)) valid.push_back(s);
  PushUnitList(L, valid, true);
  return 1;
}
// GetBlueprint(unit) (FA exe 0x8c59b0, the user state's own): one unit, its blueprint's table.
int l_GetBlueprintGlobal(lua_State* L) {
  if (lua_gettop(L) != 1) return luaL_error(L, "%s\n  expected %d args, but got %d", "blueprint = GetBlueprint()", 1, lua_gettop(L));
  PushBlueprint(L, CheckUnit(L, 1)->view.blueprint);
  return 1;
}
int l_GetArmy(lua_State* L) {
  lua_pushnumber(L, CheckUnit(L, 1)->view.army);
  return 1;
}
int l_GetPosition(lua_State* L) {
  const UnitView& v = CheckUnit(L, 1)->view;
  PushVector(L, v.position[0], v.position[1], v.position[2]);
  return 1;
}
int l_GetHealth(lua_State* L) {
  lua_pushnumber(L, CheckUnit(L, 1)->view.health);
  return 1;
}
int l_GetMaxHealth(lua_State* L) {
  lua_pushnumber(L, CheckUnit(L, 1)->view.maxHealth);
  return 1;
}
int l_GetWorkProgress(lua_State* L) {
  lua_pushnumber(L, CheckUnit(L, 1)->view.workProgress);
  return 1;
}
// UserUnit:GetFractionComplete(): how much of the unit is built, 1 once it is finished. Not a function of the original's
// interface (there only the simulation's Entity has it): FAF's program gives it to the interface's units too, and its
// scripts call it from game version 3841 on wherever a unit with a factory of its own (a Fatboy, a carrier) is selected.
int l_GetFractionComplete(lua_State* L) {
  lua_pushnumber(L, CheckUnit(L, 1)->view.fractionComplete);
  return 1;
}
int l_IsDead(lua_State* L) {
  UserUnit* u = ToUnit(L, 1);  // a unit that is gone is dead, and no error
  lua_pushboolean(L, !u || u->gone || u->view.dead);
  return 1;
}
int l_IsIdle(lua_State* L) {
  lua_pushboolean(L, NothingToDo(L, CheckUnit(L, 1)));
  return 1;
}
int l_IsInCategory(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  lua_pushboolean(L, InCategory(L, u, luaL_checkstring(L, 2)));
  return 1;
}
int l_UnitFalse(lua_State* L) {
  CheckUnit(L, 1);
  lua_pushboolean(L, 0);
  return 1;
}
int l_UnitNil(lua_State* L) {
  CheckUnit(L, 1);
  lua_pushnil(L);
  return 1;
}
int l_UnitZero(lua_State* L) {
  CheckUnit(L, 1);
  lua_pushnumber(L, 0);
  return 1;
}
int l_UnitEmptyTable(lua_State* L) {
  CheckUnit(L, 1);
  lua_newtable(L);
  return 1;
}
// GetFuelRatio(): -1 for a unit without fuel
int l_GetFuelRatio(lua_State* L) {
  CheckUnit(L, 1);
  lua_pushnumber(L, -1);
  return 1;
}
int l_GetBuildRate(lua_State* L) {
  PushBlueprint(L, CheckUnit(L, 1)->view.blueprint);
  lua_Number rate = 0;
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Economy");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "BuildRate");
      lua_gettable(L, -2);
      rate = lua_tonumber(L, -1);
    }
  }
  lua_pushnumber(L, rate);
  return 1;
}
int l_GetCustomName(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  if (u->customName.empty()) lua_pushnil(L);
  else lua_pushstring(L, u->customName.c_str());
  return 1;
}
// GetStat(name [, default]): a statistic the unit's script keeps; {Value = default} without a
// simulation to read them from (with one: l_GetStatNow).
int l_GetStat(lua_State* L) {
  CheckUnit(L, 1);
  bool hasDefault = lua_gettop(L) >= 3;
  lua_newtable(L);
  lua_pushstring(L, "Value");
  if (hasDefault) lua_pushvalue(L, 3);
  else lua_pushnumber(L, 0);
  lua_rawset(L, -3);
  return 1;
}
// GetEconData(): what the unit makes and uses; zeros while the interface gets none of it.
int l_GetEconData(lua_State* L) {
  CheckUnit(L, 1);
  lua_newtable(L);
  for (const char* key : {"energyConsumed", "energyProduced", "energyRequested", "massConsumed", "massProduced", "massRequested"}) {
    lua_pushstring(L, key);
    lua_pushnumber(L, 0);
    lua_rawset(L, -3);
  }
  return 1;
}
int l_GetMissileInfo(lua_State* L) {
  CheckUnit(L, 1);
  lua_newtable(L);
  for (const char* key : {"nukeSiloBuildCount", "nukeSiloMaxStorageCount", "nukeSiloStorageCount", "tacticalSiloBuildCount",
                          "tacticalSiloMaxStorageCount", "tacticalSiloStorageCount"}) {
    lua_pushstring(L, key);
    lua_pushnumber(L, 0);
    lua_rawset(L, -3);
  }
  return 1;
}
int l_GetSelectionSets(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  lua_newtable(L);
  int n = 0;
  for (const std::string& s : u->selectionSets) {
    lua_pushstring(L, s.c_str());
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
int l_AddSelectionSet(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  std::string s = luaL_checkstring(L, 2);
  if (std::find(u->selectionSets.begin(), u->selectionSets.end(), s) == u->selectionSets.end()) u->selectionSets.push_back(s);
  return 0;
}
int l_RemoveSelectionSet(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  std::string s = luaL_checkstring(L, 2);
  u->selectionSets.erase(std::remove(u->selectionSets.begin(), u->selectionSets.end(), s), u->selectionSets.end());
  return 0;
}
int l_HasSelectionSet(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  std::string s = luaL_checkstring(L, 2);
  lua_pushboolean(L, std::find(u->selectionSets.begin(), u->selectionSets.end(), s) != u->selectionSets.end());
  return 1;
}
int l_UnitNothing(lua_State* L) {
  CheckUnit(L, 1);
  return 0;
}

}  // namespace

// --- orders ---
//
// The player's orders are written as the command stream's messages (the engine's CommandWriter)
// and handed to the host, which applies them before the next beat.

CommandWriter& Writer(lua_State* L) {
  UnitStore& store = Store(L);
  if (!store.writer) store.writer = std::make_unique<CommandWriter>(UserState::From(L)->config().commandSource);
  return *store.writer;
}

namespace {
// In a test run: the batch's messages ({u8 type, u16 length with the three header bytes, payload}, 0x6e417a), kept for
// moho64ui_SentMessages (the last 400).
void NoteSentForTests(UnitStore& store, const std::string& batch) {
  size_t at = 0;
  while (at + 3 <= batch.size()) {
    const int type = static_cast<unsigned char>(batch[at]);
    const size_t len = static_cast<unsigned char>(batch[at + 1]) | (static_cast<size_t>(static_cast<unsigned char>(batch[at + 2])) << 8);
    if (len < 3 || at + len > batch.size()) break;
    store.sentForTests.emplace_back(type, batch.substr(at + 3, len - 3));
    at += len;
  }
  if (store.sentForTests.size() > 400) store.sentForTests.erase(store.sentForTests.begin(), store.sentForTests.end() - 400);
}
}  // namespace

std::string TakeOrders(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) return std::string();
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  std::string batch = store.writer ? store.writer->Take() : std::string();
  if (!batch.empty() && TestFileWritesAllowed()) NoteSentForTests(store, batch);
  return batch;
}

namespace {
// What an order issued now does to the interface's copy of its units' queues (UnitStore::QueueChange; ISSUE_Command
// 0x8b0517..0x8b0588, ISSUE_FactoryCommand 0x8b0a60..0x8b0ac8): each unit's copy takes a reset when `clear` (the
// earlier changes dropped) and the order, unless the copy holds more than 500 orders and `clear` is not given. The
// order as the copy shows it: its id, type, blueprint and count, and its target's place (a place; a unit: where the
// unit stands now, INFERRED as the simulation's view gives an order on a unit its place).
const char* CommandName(int type);  // (below)

// The user state's sync count from which the simulation's queues include what is written into the command stream now.
uint64_t FirstSyncOfWritten(UserState* user) {
  const int owed = user->config().syncsOwed ? user->config().syncsOwed() : 0;
  return user->syncCount + static_cast<uint64_t>(owed) + 1;
}

void NoteIssued(lua_State* L, const std::vector<uint32_t>& ids, const StreamIssueData& d, uint32_t id, bool clear, bool factory) {
  {  // (the interface's last events: user/events.h)
    char text[160];
    std::snprintf(text, sizeof text, "%s%s to %zu unit(s)%s%s%s", CommandName(d.type), factory ? " (rally)" : "", ids.size(),
                  clear ? ", queue cleared" : "", d.blueprint.empty() ? "" : ", ", d.blueprint.c_str());
    NoteEvent("order", text);
  }
  UserState* user = UserState::From(L);
  UnitStore& store = Store(L);
  CommandView order;
  order.id = id;
  order.type = d.type;
  order.blueprint = d.blueprint;
  order.count = d.count;
  if (d.target.type == 2) {
    order.hasPosition = true;
    order.position[0] = d.target.pos.x, order.position[1] = d.target.pos.y, order.position[2] = d.target.pos.z;
  } else if (d.target.type == 1) {
    order.entity = d.target.entity;
    auto it = store.units.find(d.target.entity);
    if (it != store.units.end() && !it->second->gone) {
      order.hasPosition = true;
      for (int i = 0; i < 3; ++i) order.position[i] = it->second->view.position[i];
    }
  }
  // The original stamps the change with the beat its message goes with (the sim driver's answer at 0x8b040c, kept
  // at esp+0x24 and handed to 0x8b6e60 / 0x8b6de0): exact. Here the syncs still owed by beats already begun come
  // first (SyncsOwed). It was "a beat running now: 2, else 1" until 2026-11-03, which came short whenever the beat
  // had finished on its thread but its sync was not given yet, as after every wait for it (this order's own OwnIds
  // waited so until it read the sync's copies): the change went with the beat before the order's, whose queue lacks
  // it, so a factory's new entry showed, went for a beat and came back (Chris's big test 2026-11-01, item 7: the
  // queue's icon flickered).
  const uint64_t firstSync = FirstSyncOfWritten(user);
  for (auto it = store.queueChanges.begin(); it != store.queueChanges.end();) {  // (units nobody asked about since)
    const bool shown = std::all_of(it->second.begin(), it->second.end(), [&](const UnitStore::QueueChange& c) { return c.firstSync <= user->syncCount; });
    it = shown ? store.queueChanges.erase(it) : std::next(it);
  }
  for (uint32_t unit : ids) {
    auto it = store.units.find(unit);
    if (it == store.units.end() || it->second->gone) continue;
    UnitStateView s;
    if (!StateOf(L, it->second.get(), &s)) continue;
    if (factory && !s.hasFactoryQueue) continue;  // (no rally queue: the unit's slot 0x20 gives none)
    const size_t held = (factory ? s.factoryQueue : s.queue).size();
    if (held > 500 && !clear) continue;
    std::vector<UnitStore::QueueChange>& changes = store.queueChanges[unit];
    if (clear) {
      changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const UnitStore::QueueChange& c) { return c.factory == factory; }),
                    changes.end());
      UnitStore::QueueChange reset;
      reset.factory = factory, reset.reset = true, reset.firstSync = firstSync;
      changes.push_back(reset);
    }
    UnitStore::QueueChange add;
    add.factory = factory, add.order = order, add.firstSync = firstSync;
    add.insertBefore = static_cast<uint32_t>(d.insertBefore);
    changes.push_back(add);
  }
  store.orderedTick = 0xffffffffu;  // (the ordered buildings' ghosts again from the changed copies: SelectionForWorld)
  // (The original then marks its order lines to be made again, CWldSession::DirtyCommandGraph 0x8b05a5 -> 0x895f70:
  // the graph's byte +0; where that byte is read, and so whether a waypoint hovered between the two clicks of a
  // double click already sees the first click's order, is not traced. The lines here are made again with the next
  // sync, as before, so the hovered attack of a coordinated double click stays the one hovered at the first click.)
}

// An order for units' own queues and one for factories' rally queues (the command stream's IssueCommand and
// IssueFactoryCommand), noted in the interface's copy of their queues as the original's ISSUE_Command does.
// The number of the player's next order. The writer counts from 1, and in a loaded game (or one played on from a moment
// of a replay) the units' queues still hold orders of the game before with such numbers: an order with one of those took
// its place, and what the player then took off the old queue went from the new one. So the first order goes behind the
// highest number of this source that any queue holds; in a new game that is 1, as ever.
uint32_t NewOrderId(lua_State* L) {
  UnitStore& store = Store(L);
  uint32_t id = Writer(L).NewCommandId();
  if (store.orderIdsPlaced) return id;
  store.orderIdsPlaced = true;
  uint32_t held = 0;
  for (const auto& [unit, u] : store.units) {
    UnitStateView s;
    if (u->gone || !StateOf(L, u.get(), &s)) continue;
    for (const std::vector<CommandView>* queue : {&s.queue, &s.factoryQueue})
      for (const CommandView& c : *queue)
        if (c.id >> 24 == id >> 24) held = std::max(held, c.id & 0xffffffu);
  }
  while (held < 0xffffffu && (id & 0xffffffu) <= held) id = Writer(L).NewCommandId();
  return id;
}
uint32_t IssueToUnits(lua_State* L, const std::vector<uint32_t>& ids, StreamIssueData d, bool clear) {
  d.id = NewOrderId(L);
  const uint32_t id = Writer(L).IssueCommand(ids, d, clear);
  if (auto& told = Store(L).retreatOrders; !told.empty())
    for (uint32_t unit : ids)
      if (auto it = told.find(unit); it != told.end()) it->second.taken = true;  // (Retreat to Repair's own note it after this)
  NoteIssued(L, ids, d, id, clear, false);
  return id;
}
uint32_t IssueRallyToUnits(lua_State* L, const std::vector<uint32_t>& ids, StreamIssueData d, bool clear) {
  d.id = NewOrderId(L);
  const uint32_t id = Writer(L).IssueFactoryCommand(ids, d, clear);
  NoteIssued(L, ids, d, id, clear, true);
  return id;
}
}  // namespace

void UserUnitIds(lua_State* L, bool selectedOnly, std::vector<uint32_t>* ids) {
  UserState* user = UserState::From(L);
  if (!user->units) return;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  if (selectedOnly) {
    for (UserUnit* u : store.selection)
      if (!u->gone && !u->view.dead) ids->push_back(u->view.id);
  } else {
    for (auto& [id, u] : store.units)
      if (!u->gone && !u->view.dead) ids->push_back(id);
  }
}

const std::string* CustomNameOf(lua_State* L, uint32_t id) {
  UnitStore& store = Store(L);
  auto it = store.units.find(id);
  return it == store.units.end() || it->second->gone || it->second->customName.empty() ? nullptr : &it->second->customName;
}

bool AnyCustomNames(lua_State* L) {
  for (const auto& [id, u] : Store(L).units)
    if (!u->gone && !u->customName.empty()) return true;
  return false;
}

std::string SelectionSetsText(lua_State* L, uint32_t id) {
  UnitStore& store = Store(L);
  auto it = store.units.find(id);
  if (it == store.units.end() || it->second->gone || it->second->selectionSets.empty()) return std::string();
  // (The original keeps them in a std::set<std::string>: byte order, each once; FA exe 0x85e490.)
  std::vector<std::string> sets = it->second->selectionSets;
  std::sort(sets.begin(), sets.end());
  sets.erase(std::unique(sets.begin(), sets.end()), sets.end());
  std::string text;
  for (const std::string& s : sets) text += s + " ";
  return text;
}

bool AnySelectionSets(lua_State* L) {
  for (const auto& [id, u] : Store(L).units)
    if (!u->gone && !u->selectionSets.empty()) return true;
  return false;
}

bool UserUnitFacts(lua_State* L, uint32_t id, std::string* blueprint, float position[3], int* army) {
  UserState* user = UserState::From(L);
  if (!user->units) return false;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  auto it = store.units.find(id);
  if (it == store.units.end() || it->second->gone || it->second->view.dead) return false;
  *blueprint = it->second->view.blueprint;
  for (int i = 0; i < 3; ++i) position[i] = it->second->view.position[i];
  *army = it->second->view.army;
  return true;
}

const UnitView* UserUnitView(lua_State* L, uint32_t id) {
  UserState* user = UserState::From(L);
  if (!user->units) return nullptr;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  auto it = store.units.find(id);
  if (it == store.units.end() || it->second->gone || it->second->view.dead) return nullptr;
  return &it->second->view;
}

bool UserUnitScriptBits(lua_State* L, uint32_t id, uint32_t* bits) {
  UserState* user = UserState::From(L);
  if (!user->units) return false;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  auto it = store.units.find(id);
  UnitStateView s;
  if (it == store.units.end() || !StateOf(L, it->second.get(), &s)) return false;
  *bits = s.scriptBits;
  return true;
}

void RequestSessionEnd(lua_State* L) {
  if (UserState::From(L)->HasSim()) Writer(L).EndGame();
}

void RequestSessionPause(lua_State* L, bool pause) {
  if (!UserState::From(L)->HasSim()) return;
  if (pause) Writer(L).RequestPause();
  else Writer(L).Resume();
}
void SingleStepSession(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->HasSim()) return;
  if (user->economyCopied ? user->isReplayCopy : TheSim(L)->isReplay) return StepCommand(L, "");
  Writer(L).SingleStep();
}

// commandmode.OnCommandIssued(command) (FA exe 0x83e770): the script hears of every order the
// engine issued for the player, as a table (func_UserScriptCommandObj 0x83e150, READ 2026-10-21): Units, the
// units' list; Blueprint, the order's blueprint id or the empty string when it has none (0x83e21c..0x83e240, the
// issue data's +0x50; never nil); Target = {Type = the lexical of the target's ESTITargetType (data +0x10: "None",
// "Entity", "Position", registered at 0x55af30), and for an entity EntityId ("%d") and Position, the entity's
// place (0x83e2cf..0x83e3ab), else Position, the target's place (data +0x18, 0x83e452)}; LuaParams, a copy of the
// order's Lua value when it has one (0x83e3d1; `luaParams`: its stack index, 0 for none), which the script reads
// for a Script order (an attack-move, an enhancement); CommandType, the order's name; Clear. An order without a
// target (`hasTarget` false: Stop, Script, Upgrade, a factory's build order; IssueCommand and its kin) has Type
// "None" and the place the issue data starts with, 0, 0, 0 (SSTICommandIssueData 0x552550: +0x18..+0x20 zeroed):
// FAF's AddCommandFeedbackByType shows the default blips there for such an order, in the original too.
void ReportCommandIssued(lua_State* L, const char* type, const std::vector<UserUnit*>& units, float x, float y, float z,
                         bool clear, const std::string& blueprint, uint32_t entity = 0xffffffffu, int luaParams = 0,
                         bool hasTarget = true) {
  int top = lua_gettop(L);
  if (luaParams < 0) luaParams = top + luaParams + 1;
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/commandmode.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "OnCommandIssued");
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      lua_newtable(L);
      lua_pushstring(L, "CommandType");
      lua_pushstring(L, type);
      lua_rawset(L, -3);
      lua_pushstring(L, "Clear");
      lua_pushboolean(L, clear);
      lua_rawset(L, -3);
      lua_pushstring(L, "Blueprint");
      lua_pushstring(L, blueprint.c_str());
      lua_rawset(L, -3);
      lua_pushstring(L, "Units");
      PushUnitList(L, units, false);
      lua_rawset(L, -3);
      if (luaParams && lua_istable(L, luaParams)) {
        lua_pushstring(L, "LuaParams");
        lua_pushvalue(L, luaParams);
        lua_rawset(L, -3);
      }
      lua_pushstring(L, "Target");
      lua_newtable(L);
      lua_pushstring(L, "Type");
      lua_pushstring(L, !hasTarget ? "None" : entity != 0xffffffffu ? "Entity" : "Position");
      lua_rawset(L, -3);
      if (entity != 0xffffffffu) {
        lua_pushstring(L, "EntityId");
        lua_pushstring(L, std::to_string(entity).c_str());
        lua_rawset(L, -3);
      }
      lua_pushstring(L, "Position");
      PushVector(L, x, y, z);
      lua_rawset(L, -3);
      lua_rawset(L, -3);
      if (lua_pcall(L, 1, 0, top + 1) != 0)
        Logf(LogLevel::Warning, "Error running '/lua/ui/game/commandmode.lua:OnCommandIssued': %s",
             lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
    }
  }
  lua_settop(L, top);
}

namespace {
// An order for the selected units of the player's army, with a place or a unit as its target.
bool IssueOrder(lua_State* L, const std::string& order, float x, float y, float z, uint32_t entity, bool clear,
                const std::string& blueprint, bool ctrl = false, bool form = false, float headingGiven = NAN,
                uint32_t coordWith = 0xffffffffu) {
  // (Nothing of the running simulation: the order is written from the interface's copies into this client's command
  // stream, as the original's ISSUE_Command; the focus army and the tick are the last sync's.)
  if (!UserState::From(L)->HasSim()) return false;
  const int focusArmy = FocusArmyNow(L);
  static const struct {
    const char* name;
    CommandType type;
    bool atUnit;  // takes a unit as its target only
  } kOrders[] = {{"Move", CommandType::Move, false},
                 {"Attack", CommandType::Attack, false},
                 {"Patrol", CommandType::Patrol, false},
                 {"AggressiveMove", CommandType::AggressiveMove, false},
                 {"BuildMobile", CommandType::BuildMobile, false},
                 // (orders of their buttons alone: the commander's overcharge, only on a unit (0x821842); a missile or
                 // a nuke at a unit or a place, a teleport; they go out as the order with its target, what the unit
                 // does with it is the simulation's)
                 {"OverCharge", CommandType::OverCharge, true},
                 {"Tactical", CommandType::Tactical, false},
                 {"Nuke", CommandType::Nuke, false},
                 {"Teleport", CommandType::Teleport, false},
                 // (a transport's two buttons, by the button's name: RULEUCC_Transport is the order to UNLOAD, as a
                 // command type TransportUnloadUnits, and RULEUCC_Ferry is Ferry: UnitCommandCapToCommandType
                 // 0x821f50, READ; the mode's click gives the mapped type with the place under the mouse,
                 // 0x8202cb..0x820327. Until 2026-11-11 both were missing here: the two buttons and their keys gave
                 // no order at all, found by ui/tests/orders_air.lua, the first test to press them.)
                 {"Transport", CommandType::TransportUnloadUnits, false},
                 {"Ferry", CommandType::Ferry, false},
                 {"Sacrifice", CommandType::Sacrifice, true},
                 {"Guard", CommandType::Guard, false},  // (a unit, or a place: below)
                 {"Repair", CommandType::Repair, true},
                 {"Reclaim", CommandType::Reclaim, true},
                 {"Capture", CommandType::Capture, true}};
  const char* name = nullptr;
  CommandType type = CommandType::None;
  auto same = [](const std::string& a, const char* b) {  // (the order button's name is RULEUCC_Overcharge, the order's OverCharge)
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
      if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return i == a.size() && !b[i];
  };
  for (const auto& o : kOrders)
    if (same(order, o.name) && (entity != 0xffffffffu || !o.atUnit)) name = o.name, type = o.type;
  if (!name) return false;
  // (the script hears the command type's name, not the button's: OnCommandIssued's CommandType)
  if (type == CommandType::TransportUnloadUnits) name = "TransportUnloadUnits";
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  for (UserUnit* u : Store(L).selection)
    if (!u->gone && !u->view.dead && u->view.army == focusArmy + 1) ids.push_back(u->view.id), units.push_back(u);
  auto keepOnly = [&](auto&& keep) {
    units.erase(std::remove_if(units.begin(), units.end(), [&](UserUnit* u) { return !keep(u); }), units.end());
    ids.clear();
    for (UserUnit* u : units) ids.push_back(u->view.id);
  };
  // A Ferry goes to the selection's air transports alone (the split 0x81e700: TRANSPORTATION and AIR, no
  // AIRSTAGINGPLATFORM; its case 0x8215fd tests that there are any).
  if (type == CommandType::Ferry)
    keepOnly([&](UserUnit* u) { return InCategory(L, u, "TRANSPORTATION") && InCategory(L, u, "AIR") && !InCategory(L, u, "AIRSTAGINGPLATFORM"); });
  // A Guard of a place (no unit under the mouse: 0x8203ce) goes to the mobile units alone; more than one get it with
  // a formation, as a Move (0x8204b2; real replays hold it so), one without (0x82058c).
  if (type == CommandType::Guard && entity == 0xffffffffu) keepOnly([&](UserUnit* u) { return InCategory(L, u, "MOBILE"); });
  // Unload at a place with cargo picked in the construction panel (its buttons of the units on board put them on the
  // session's extra list, AddToSessionExtraSelectList): only those are set down. The order is then
  // TransportUnloadSpecificUnits for the selection and the picked units together (0x821174..0x82139d; about a third
  // of the unload orders of the lab's real replays are this one), or a Move when every one picked is a POD.
  bool podsLeave = false;
  if (type == CommandType::TransportUnloadUnits && entity == 0xffffffffu && !ids.empty()) {
    bool any = false, allPods = true;
    for (uint32_t id : Store(L).extraSelect) {
      auto it = Store(L).units.find(id);
      if (it == Store(L).units.end() || it->second->gone || it->second->view.dead || it->second->view.army != focusArmy + 1) continue;
      UserUnit* u = it->second.get();
      any = true;
      allPods = allPods && InCategory(L, u, "POD");
      if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id), units.push_back(u);
    }
    if (any) {
      podsLeave = allPods;
      type = allPods ? CommandType::Move : CommandType::TransportUnloadSpecificUnits;
      name = allPods ? "Move" : "TransportUnloadSpecificUnits";
    } else {
      // With land units selected beside the transports, the click asks for them to be flown there: AssistMove, to the air
      // transports and the land units alone (0x8213a7..0x8214de).
      const auto transport = [&](UserUnit* u) { return InCategory(L, u, "TRANSPORTATION") && InCategory(L, u, "AIR") && !InCategory(L, u, "AIRSTAGINGPLATFORM"); };
      const auto land = [&](UserUnit* u) { return InCategory(L, u, "LAND") && InCategory(L, u, "MOBILE"); };  // (the land factories are LAND too: they walk nowhere, and a transport beside one is to unload)
      if (std::any_of(units.begin(), units.end(), transport) && std::any_of(units.begin(), units.end(), [&](UserUnit* u) { return land(u) && !transport(u); })) {
        keepOnly([&](UserUnit* u) { return transport(u) || land(u); });
        type = CommandType::AssistMove, name = "AssistMove";
      }
    }
  }
  // A building order goes out with the selection as it stands, an empty one too (READ 2026-10-20): the build
  // dragger's release (FA exe 0x823220) gives each site that passes its test to ISSUE_Command (0x8b05e0 ->
  // 0x8b0180) with the session's selection (+0x4a0), and neither looks at the set's size; the client writes the
  // message with no units (CClientManagerImpl::IssueCommand 0x6e6690: no test either; our simulation gives it to
  // none), and the script's OnCommandIssued hears it with Units = {} (0x8b0599). FAF's spawn window (Alt-F2,
  // createunit.lua) builds on that: the unit picked there is placed in the build mode with nothing selected, and
  // commandmode.lua's OnBuildMobileIssued sends CheatSpawnUnit for a building order without units. The other orders
  // here still want a unit (INFERRED: where the original's other ways to them test the selection is not read).
  if (ids.empty() && type != CommandType::BuildMobile) return false;
  StreamIssueData d;
  d.type = static_cast<int>(type);
  d.target.type = entity != 0xffffffffu ? 1 : 2;  // a unit, or a position
  d.target.entity = entity != 0xffffffffu ? entity : d.target.entity;
  d.target.pos.x = x, d.target.pos.y = y, d.target.pos.z = z;
  d.blueprint = blueprint;
  // (the issue data's second word, SSTICommandIssueData +4: the order this one is coordinated with, 0x81fef1)
  if (coordWith != 0xffffffffu) d.coordWith = static_cast<int32_t>(coordWith);
  // The formation, as the original's interface sends it (the engine track's count over about
  // 1,250 orders of real replays, docs/engine-answers.md "ui 14"): a Move to a place, an Attack on
  // a unit and a Patrol carry formation 0 at scale 1 and a turn about the up axis whose heading
  // is the direction from the MEAN of the units' places to the target, atan2(dx, dz); for one
  // unit alone as well. Everything else carries none, and so does a factory's rally order (the
  // factories' own data below). With it the simulation arranges a group; without, every unit
  // heads for the same spot.
  StreamIssueData rally = d;
  // (A Patrol of one unit carries no formation, as the original's 0x8209c7 and the replays show.)
  // (An AggressiveMove, FAF's attack-move by Alt and a right click, too: the 468 of the three FAF replays in
  // replays/mp all carry formation 0, the heading and scale 1, one unit alone as well, and none is a
  // FormAggressiveMove.)
  // (An AssistMove carries one too, unlike the original's: without it every land unit walks to the one point.)
  const bool forms = (type == CommandType::Move && !podsLeave) || type == CommandType::AggressiveMove || type == CommandType::AssistMove ||
                     (type == CommandType::Guard && entity == 0xffffffffu && units.size() > 1) ||
                     (type == CommandType::Patrol && units.size() > 1) || (type == CommandType::Attack && entity != 0xffffffffu);
  // Where the units are, or with Shift (an order queued) where each one's last queued order is (CFormation
  // ChooseFormation 0x8384c0 takes the end of each unit's queue when it has one): the mean is the formation's
  // centre, and the first point of a patrol.
  float mean[2] = {0, 0};
  // With Shift, the original decides for the whole selection (0x81e050, called at 0x820bd7 and 0x820ced): ONE unit
  // whose queue ends in a Patrol (0x10) or a FormPatrol (0x12) and every unit gets the new point alone; a patrol's
  // first point is otherwise the place of the last queued order of the last unit that has one, the mean of the
  // units' places only when none has. (OURS, Chris 2026-11-09: decided PER UNIT. The units whose queue ends in a
  // patrol (patrolEnds) get the new point alone; the others get a first point too, by the same rule among
  // themselves (startEnd, else startMean). In the original a unit without a patrol, selected beside one that has
  // one, got a single patrol point: a patrol of one place. A selection of one kind behaves as the original's.)
  std::vector<uint32_t> patrolEnds;
  bool hasStartEnd = false;
  float startEnd[2] = {0, 0}, startMean[2] = {0, 0};
  int startCount = 0;
  for (const UserUnit* u : units) {
    float at[2] = {u->view.position[0], u->view.position[2]};
    bool endsInPatrol = false, hasEnd = false;
    if (!clear) {
      UnitStateView st;
      if (StateOf(L, u, &st)) {
        const std::vector<CommandView>& q = st.hasFactoryQueue ? st.factoryQueue : st.queue;
        if (!q.empty() && q.back().hasPosition) {
          at[0] = q.back().position[0], at[1] = q.back().position[2];
          hasEnd = true;
        }
        endsInPatrol = !q.empty() && (type == CommandType::Ferry ? q.back().type == static_cast<int>(CommandType::Ferry)
                                                                 : q.back().type == static_cast<int>(CommandType::Patrol) ||
                                                                       q.back().type == static_cast<int>(CommandType::FormPatrol));
      }
    }
    if (endsInPatrol) {
      patrolEnds.push_back(u->view.id);
    } else {
      if (hasEnd) startEnd[0] = at[0], startEnd[1] = at[1], hasStartEnd = true;
      startMean[0] += at[0], startMean[1] += at[1], ++startCount;
    }
    mean[0] += at[0], mean[1] += at[1];
  }
  if (!units.empty()) mean[0] /= static_cast<float>(units.size()), mean[1] /= static_cast<float>(units.size());
  if (startCount > 0) startMean[0] /= static_cast<float>(startCount), startMean[1] /= static_cast<float>(startCount);
  // A Ferry is a route too (0x8216bd): the first click gives its two ends, where the transports are (or their last
  // queued orders end) and the place clicked; only when every transport's queue ends in a Ferry is the click one more
  // point (0x81e2e0, the whole selection at once). (OURS: without Shift it is always two. The original asks the queue
  // then as well, though the order clears it: a route given anew over an old one was left with a single point.)
  if (type == CommandType::Ferry && patrolEnds.size() < units.size()) patrolEnds.clear();
  // Ctrl with more than one unit: an attack on a unit goes as FormAttack (SCommandModeData::HandleEvent 0x81fe4c;
  // FAF's exe leaves a Move as it is: its 0x82074d skips the original's FormMove).
  if (ctrl && units.size() > 1 && type == CommandType::Attack && entity != 0xffffffffu) {
    type = CommandType::FormAttack;
    d.type = static_cast<int>(type);
    name = "FormAttack";
  }
  // The right button held half a second (the formation's "drag held", 0x820767 / 0x81fe53 / 0x8209e5): a group's
  // Move, Attack on a unit or Patrol goes as its formation order.
  if (form && units.size() > 1) {
    if (type == CommandType::Move) type = CommandType::FormMove, name = "FormMove";
    else if (type == CommandType::Attack && entity != 0xffffffffu) type = CommandType::FormAttack, name = "FormAttack";
    else if (type == CommandType::Patrol) type = CommandType::FormPatrol, name = "FormPatrol";
    d.type = static_cast<int>(type);
  }
  if (forms) {
    float to[2] = {x, z};
    if (entity != 0xffffffffu) {  // (an Attack on a unit: the target point is the unit's place)
      auto it = Store(L).units.find(entity);
      if (it != Store(L).units.end()) to[0] = it->second->view.position[0], to[1] = it->second->view.position[2];
    }
    const float heading = std::isnan(headingGiven) ? std::atan2(to[0] - mean[0], to[1] - mean[1]) : headingGiven;
    d.formIndex = Store(L).formIndex;
    d.scale = 1;
    d.qw = std::cos(heading * 0.5f), d.qx = 0, d.qy = std::sin(heading * 0.5f), d.qz = 0;
  }
  // An order given with a factory selected is the factory's rally order: what the units it builds
  // are told to do (the command stream's IssueFactoryCommand, FA exe 0x6f14d0), kept in a queue
  // of its own. Which units count, READ 2026-11-11: the units of the category RALLYPOINT. The original splits the
  // selection by that category's name (SplitSelectionByRallyPointCategory 0x81e610, called at 0x82069a, 0x82095e and
  // 0x820f49 of SCommandModeData::HandleEvent) and gives the RALLYPOINT units ISSUE_FactoryCommand (0x8b0b30; its
  // calls at 0x8208f9, 0x820d64, 0x820da7, 0x820dcb, 0x820fd9), the others ISSUE_Command. (Until then ours took
  // "FACTORY and STRUCTURE", inferred: the same units in the game's and FAF's 607 blueprints, every one of which
  // has RALLYPOINT exactly when it is both; a mod's unit may differ.) INFERRED still: that the other orders of the
  // world's clicks go that way (which of the five calls each order takes is not read). Not a building order, and not
  // the Guard of a unit: none of the five calls lies in that case (0x82012f..0x820367, ISSUE_Command alone), and in
  // real replays a factory's Guard of another factory is an IssueCommand 40 times to 1. It is the factory itself that
  // helps, building from the other's queue; as its rally order only what it built went to guard the other.
  // A Guard of a structure (SCommandModeData::HandleEvent's Guard case 0x82012f..0x820367, READ 2026-10-21): when the
  // unit under the cursor has a blueprint and is in STRUCTURE (0x82018e), the selection is split by the category
  // REBUILDER (SplitSelectionByRebuilderCategory 0x81e9e0): the others get the Guard of the unit, the REBUILDERs a
  // Guard of its place (target type 2, no entity, the unit's position +0x84), both carrying the structure's blueprint
  // (the issue data's +0x50) and both sent, the second also with no units in it (no stock unit is a REBUILDER: the
  // lab's replays of the original hold 544 such pairs, the second without units). FAF's OnGuardIssued goes by that
  // blueprint (ValidateAssist for a factory, AssistToCap for a structure). Any other Guard of a unit carries no
  // blueprint (0x82036c).
  const UserUnit* structure = nullptr;
  if (type == CommandType::Guard && entity != 0xffffffffu) {
    auto it = Store(L).units.find(entity);
    if (it != Store(L).units.end() && !it->second->view.blueprint.empty() && InCategory(L, it->second.get(), "STRUCTURE"))
      structure = it->second.get();
  }
  const bool rallies = type != CommandType::BuildMobile && !(type == CommandType::Guard && entity != 0xffffffffu);
  std::vector<uint32_t> factories, others, rebuilders;
  std::vector<UserUnit*> guarding, rebuilding;  // (each order's units, as the script hears them)
  for (UserUnit* u : units) {
    if (structure && InCategory(L, u, "REBUILDER")) {
      rebuilders.push_back(u->view.id), rebuilding.push_back(u);
      continue;
    }
    guarding.push_back(u);
    (rallies && InCategory(L, u, "RALLYPOINT") ? factories : others).push_back(u->view.id);
  }
  if (structure) d.blueprint = rally.blueprint = structure->view.blueprint;
  // (remembered until the queues show it: SiteMeetsOrdered; an order without units is in no queue)
  if (type == CommandType::BuildMobile && !blueprint.empty() && !units.empty()) {
    UnitStore::SentSite e;
    e.site.blueprint = blueprint;
    e.site.position[0] = x, e.site.position[1] = y, e.site.position[2] = z;
    e.tick = TickNow(L);
    if (clear) Store(L).sent.clear();
    Store(L).sent.push_back(e);
  }
  // A Patrol goes as two points (0x820c4e, 0x820c91; factories 0x820d64, as the replays hold them): first where the
  // units are (on the ground), clearing the queue unless Shift; then the target, queued. With Shift, a unit whose
  // queue ends in a patrol gets only the target (per unit: the note at patrolEnds above).
  std::vector<uint32_t> startOthers, startFactories;
  const bool route = type == CommandType::Patrol || type == CommandType::FormPatrol || type == CommandType::Ferry;
  if (route) {
    auto fresh = [&](uint32_t id) { return std::find(patrolEnds.begin(), patrolEnds.end(), id) == patrolEnds.end(); };
    for (uint32_t id : others)
      if (fresh(id)) startOthers.push_back(id);
    for (uint32_t id : factories)
      if (fresh(id)) startFactories.push_back(id);
  }
  if (route && (patrolEnds.empty() || !startOthers.empty() || !startFactories.empty())) {
    StreamIssueData start = d, startRally = rally;
    float ground = y;
    // (hasStartEnd only with Shift; without, startMean = the mean of the units' places, as `mean`)
    const float* from = type == CommandType::Ferry ? mean : hasStartEnd ? startEnd : startCount > 0 ? startMean : mean;
    if (const auto& height = UserState::From(L)->config().groundHeight) ground = height(from[0], from[1]);
    start.target.type = startRally.target.type = 2;
    start.target.pos.x = startRally.target.pos.x = from[0];
    start.target.pos.y = startRally.target.pos.y = ground;
    start.target.pos.z = startRally.target.pos.z = from[1];
    if (!startOthers.empty()) IssueToUnits(L, startOthers, start, clear);
    if (!startFactories.empty()) IssueRallyToUnits(L, startFactories, startRally, clear);
    clear = false;
  }
  // (none at all: a building order with nothing selected, above; a structure's Guard goes out also when only
  // REBUILDERs are selected, as the original's two ISSUE_Command calls test nothing)
  if (!others.empty() || units.empty() || (structure && factories.empty())) {
    const uint32_t id = IssueToUnits(L, others, d, clear);
    UnitStore& store = Store(L);
    for (uint32_t unit : others) store.lastSent[unit] = {id, UserState::From(L)->syncCount};
    if (coordWith != 0xffffffffu) store.coordinatedOrder = id, store.coordinatedWith = coordWith;
  }
  if (!factories.empty()) IssueRallyToUnits(L, factories, rally, clear);
  ReportCommandIssued(L, name, structure ? guarding : units, x, y, z, clear, structure ? d.blueprint : blueprint, entity);
  if (structure) {  // (the second: the REBUILDERs' Guard of the structure's place, 0x82029e..0x820327)
    StreamIssueData site = d;
    site.target = StreamIssueData().target;
    site.target.type = 2;
    site.target.pos.x = x, site.target.pos.y = y, site.target.pos.z = z;
    const uint32_t id = IssueToUnits(L, rebuilders, site, clear);
    for (uint32_t unit : rebuilders) Store(L).lastSent[unit] = {id, UserState::From(L)->syncCount};
    ReportCommandIssued(L, name, rebuilding, x, y, z, clear, d.blueprint);
  }
  return true;
}
}  // namespace

bool IssueToSelection(lua_State* L, const std::string& order, float x, float y, float z, bool clear, const std::string& blueprint) {
  return IssueOrder(L, order, x, y, z, 0xffffffffu, clear, blueprint);
}

bool IssueFormationOrder(lua_State* L, const std::string& order, float x, float y, float z, uint32_t entity, bool clear,
                         bool ctrl, bool form, float heading) {
  return IssueOrder(L, order, x, y, z, entity, clear, std::string(), ctrl, form, heading);
}
bool NextFormation(lua_State* L) {
  UnitStore& store = Store(L);
  std::vector<UserUnit*> units;
  for (UserUnit* u : store.selection)
    if (!u->gone && !u->view.dead) units.push_back(u);
  const int count = FormationCount(L, units);
  if (count <= 1) return false;
  store.formIndex = (store.formIndex + 1) % count;
  Logf(LogLevel::Debug, "moho64ui: formation %d of %d", store.formIndex + 1, count);
  return true;
}

// A Script order at a place, or at the unit under the mouse (0x821acf; real replays hold both, with the unit's own place
// as the table's Location): what a left click does while the script's order mode is
// RULEUCC_Script (FAF's attack-move, an ability). The game's own script decides whether and with
// what the order goes out: `/lua/user/userscriptcommand.lua` VerifyScriptCommand(command) answers
// with the order's Lua value ({TaskName, Location, UserValidated, ...}) and the units it may go to
// (AuthorizedUnits, which is not sent along); without UserValidated nothing is issued. Real
// replays hold the order so: type Script, the place as its target, the table as its Lua value,
// no formation. (How the original builds the table it hands the script is not read: it gets the
// same one OnCommandIssued gets.)
bool IssueScriptAt(lua_State* L, float x, float y, float z, uint32_t entity, bool clear) {
  if (!UserState::From(L)->HasSim()) return false;
  if (entity != 0xffffffffu) {
    auto it = Store(L).units.find(entity);
    if (it == Store(L).units.end() || it->second->gone) entity = 0xffffffffu;
    else x = it->second->view.position[0], y = it->second->view.position[1], z = it->second->view.position[2];
  }
  const int focusArmy = FocusArmyNow(L);
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  for (UserUnit* u : Store(L).selection)
    if (!u->gone && !u->view.dead && u->view.army == focusArmy + 1) ids.push_back(u->view.id), units.push_back(u);
  if (ids.empty()) return false;
  const int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/user/userscriptcommand.lua");
  if (lua_pcall(L, 1, 1, top + 1) != 0 || !lua_istable(L, -1)) {
    lua_settop(L, top);
    return false;
  }
  lua_pushstring(L, "VerifyScriptCommand");
  GetHostTable(L, -2);
  lua_newtable(L);  // the command, as the script's OnCommandIssued gets it
  lua_pushstring(L, "CommandType");
  lua_pushstring(L, "Script");
  lua_rawset(L, -3);
  lua_pushstring(L, "Clear");
  lua_pushboolean(L, clear);
  lua_rawset(L, -3);
  lua_pushstring(L, "Units");
  PushUnitList(L, units, false);
  lua_rawset(L, -3);
  lua_pushstring(L, "Target");
  lua_newtable(L);
  lua_pushstring(L, "Type");
  lua_pushstring(L, entity != 0xffffffffu ? "Entity" : "Position");
  lua_rawset(L, -3);
  if (entity != 0xffffffffu) {
    lua_pushstring(L, "EntityId");
    lua_pushstring(L, std::to_string(entity).c_str());
    lua_rawset(L, -3);
  }
  lua_pushstring(L, "Position");
  PushVector(L, x, y, z);
  lua_rawset(L, -3);
  lua_rawset(L, -3);
  if (!lua_isfunction(L, -2) || lua_pcall(L, 1, 1, top + 1) != 0 || !lua_istable(L, -1)) {
    if (lua_isstring(L, -1)) Logf(LogLevel::Warning, "Error running '/lua/user/userscriptcommand.lua:VerifyScriptCommand': %s", lua_tostring(L, -1));
    lua_settop(L, top);
    return true;  // (the click is used up all the same)
  }
  const int result = lua_gettop(L);
  lua_pushstring(L, "UserValidated");
  lua_gettable(L, result);
  const bool valid = lua_toboolean(L, -1) != 0;
  lua_pop(L, 1);
  if (!valid) {
    lua_settop(L, top);
    return true;
  }
  lua_pushstring(L, "AuthorizedUnits");
  lua_gettable(L, result);
  if (lua_istable(L, -1)) {
    std::vector<UserUnit*> listed, allowed;
    ReadUnitList(L, lua_gettop(L), &listed);
    ids.clear();
    for (UserUnit* u : listed)
      if (!u->gone && !u->view.dead && u->view.army == focusArmy + 1) ids.push_back(u->view.id), allowed.push_back(u);
    units = allowed;
  }
  lua_pop(L, 1);
  lua_pushstring(L, "AuthorizedUnits");
  lua_pushnil(L);
  lua_settable(L, result);
  if (ids.empty()) {
    lua_settop(L, top);
    return true;
  }
  StreamIssueData d;
  d.type = static_cast<int>(CommandType::Script);
  d.target.type = entity != 0xffffffffu ? 1 : 2;
  if (entity != 0xffffffffu) d.target.entity = entity;
  d.target.pos.x = x, d.target.pos.y = y, d.target.pos.z = z;
  SerializeLua(L, result, &d.lua);
  IssueToUnits(L, ids, d, clear);
  ReportCommandIssued(L, "Script", units, x, y, z, clear, std::string(), entity, result);
  lua_settop(L, top);
  return true;
}

// What the player's army knows of a unit now (the engine's ReconOf bits; its own and its allies'
// units: everything). The picture shows a unit by the same answer: the unit while it is seen, a
// blip while it is on radar, sonar or omni alone, nothing otherwise.
// As of the last sync (RefreshUnitCopies: the units' recon changes only in a beat, the focus army only at its sync),
// as the original's interface reads its recon blips' copies.
uint32_t ReconBitsOf(lua_State* L, const UserUnit* u) {
  (void)L;
  return u->reconCopy;
}

int HoverKindOf(lua_State* L, uint32_t entity) {
  UserState* user = UserState::From(L);
  if (!user->HasSim() || !user->units) return 0;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  auto it = store.units.find(entity);
  if (it == store.units.end() || it->second->gone || it->second->view.dead) return 0;
  UserUnit* u = it->second.get();
  if (std::find(store.selection.begin(), store.selection.end(), u) != store.selection.end()) return 0;
  int army = FocusArmyNow(L) + 1;
  if (u->view.army == army) return 1;
  int stance = 1;  // neutral unless the armies say otherwise
  std::vector<ArmyView> asked;
  for (const ArmyView& v : ArmiesNow(L, &asked))
    if (v.index == u->view.army && army >= 1 && army <= static_cast<int>(v.alliance.size())) stance = v.alliance[static_cast<size_t>(army - 1)];
  // (an enemy known by radar or sonar alone, never made out, has no mark: its size would tell what it is; 0x7fd43e)
  if (stance == 0 && !(ReconBitsOf(L, u) & (kReconSeenNow | kReconSeenEver))) return 0;
  return stance == 2 ? 1 : stance == 0 ? 2 : 3;
}

uint32_t UnitNearPlace(lua_State* L, float x, float z, float radius) {
  UserState* user = UserState::From(L);
  if (!user->units) return 0xffffffffu;
  uint32_t best = 0xffffffffu;
  float bestD = radius * radius;
  for (const auto& entry : static_cast<UnitStore&>(*user->units).units) {
    const UnitView& v = entry.second->view;
    if (entry.second->gone || v.dead) continue;
    if (ReconBitsOf(L, entry.second.get()) == 0) continue;  // the player's army knows nothing of it
    float d = (v.position[0] - x) * (v.position[0] - x) + (v.position[2] - z) * (v.position[2] - z);
    if (d <= bestD) best = v.id, bestD = d;
  }
  return best;
}

// The right click's transport orders, issued as the original issues them:
// - "CallTransport" (FA exe 0x820e01): TransportLoadUnits aimed at the hovered unit, the factories among the
//   selection (RALLYPOINT, split by 0x81e610) as their factory order, the rest as theirs; the hovered transport
//   is added to each of the two that has any (0x820f53, 0x820f9a; INFERRED why: so that it comes to meet them),
//   unless it is an air staging platform or a ferry beacon; a carrier always is.
// - "Transport" (0x821014): a teleport beacon with a TELEPORTATION unit selected: TransportUnloadUnits aimed at
//   the beacon; else TransportReverseLoadUnits aimed at the hovered unit, for the whole selection.
// The queue is cleared unless Shift is held.
bool IssueTransportOrderAt(lua_State* L, const std::string& order, uint32_t entity, bool clear) {
  if (!UserState::From(L)->HasSim()) return false;
  const int focusArmy = FocusArmyNow(L);
  UnitStore& store = Store(L);
  auto it = store.units.find(entity);
  if (it == store.units.end() || it->second->gone) return false;
  UserUnit* hover = it->second.get();
  std::vector<UserUnit*> units;
  for (UserUnit* u : store.selection)
    if (!u->gone && !u->view.dead && u->view.army == focusArmy + 1) units.push_back(u);
  if (units.empty()) return false;
  StreamIssueData d;
  d.target.type = 1;
  d.target.entity = entity;
  d.target.pos.x = hover->view.position[0], d.target.pos.y = hover->view.position[1], d.target.pos.z = hover->view.position[2];
  std::vector<uint32_t> factories, others;
  const char* name = nullptr;
  if (order == "CallTransport") {
    d.type = static_cast<int>(CommandType::TransportLoadUnits);
    name = "TransportLoadUnits";
    for (UserUnit* u : units) (InCategory(L, u, "RALLYPOINT") ? factories : others).push_back(u->view.id);
    if (InCategory(L, hover, "CARRIER") || (!InCategory(L, hover, "AIRSTAGINGPLATFORM") && !InCategory(L, hover, "FERRYBEACON")))
      for (std::vector<uint32_t>* ordered : {&others, &factories})
        if (!ordered->empty() && std::find(ordered->begin(), ordered->end(), entity) == ordered->end()) ordered->push_back(entity);
  } else if (order == "Transport") {
    bool teleporter = false;
    for (UserUnit* u : units) teleporter = teleporter || InCategory(L, u, "TELEPORTATION");
    if (InCategory(L, hover, "TELEPORTBEACON") && teleporter) {
      d.type = static_cast<int>(CommandType::TransportUnloadUnits);
      name = "TransportUnloadUnits";
    } else if (hover->view.commandCaps & 0x200) {
      d.type = static_cast<int>(CommandType::TransportReverseLoadUnits);
      name = "TransportReverseLoadUnits";
    } else {
      return false;
    }
    for (UserUnit* u : units) others.push_back(u->view.id);
  } else {
    return false;
  }
  if (!others.empty()) IssueToUnits(L, others, d, clear);
  if (!factories.empty()) IssueRallyToUnits(L, factories, d, clear);
  ReportCommandIssued(L, name, units, d.target.pos.x, d.target.pos.y, d.target.pos.z, clear, std::string(), entity);
  return true;
}

bool UnitStands(lua_State* L, uint32_t entity) {
  const UnitStore& store = Store(L);
  auto it = store.units.find(entity);
  return it != store.units.end() && !it->second->gone;
}

bool IssueToSelectionAt(lua_State* L, const std::string& order, uint32_t entity, bool clear, bool ctrl, bool form, float heading,
                        uint32_t coordWith) {
  UnitStore& store = Store(L);
  auto it = store.units.find(entity);
  if (it == store.units.end() || it->second->gone) return false;
  const float* p = it->second->view.position;
  return IssueOrder(L, order, p[0], p[1], p[2], entity, clear, std::string(), ctrl, form, heading, coordWith);
}

namespace {
// The armies whose sight decides which wrecks the view has (LookSettings::wrecksOnceSeen): the focus army's bit
// (allies' sight counts as its own in the engine's sets), or 0 when nothing is held back: the option off, or no
// focus army (an observer, a replay's "all armies"). A match with black ground always holds them back, as its picture
// does (GameSession::GameLooks).
uint32_t WrecksViewMask(lua_State* L) {
  if (!Looks().wrecksOnceSeen && UserState::From(L)->groundSeen.empty()) return 0;
  const int focus = FocusArmyNow(L);
  return focus >= 0 && focus < 32 ? 1u << focus : 0;
}
// The reclaimable thing at a place, if the selection holds a unit of the player's that can reclaim.
// (The props are the running simulation's: asked only when the selection can reclaim; the rest from the copies.)
bool SelectionReclaims(lua_State* L) {
  if (!UserState::From(L)->HasSim()) return false;
  UnitStore& store = Store(L);
  const uint32_t kReclaim = 0x100000;
  const int focusArmy = FocusArmyNow(L);
  uint32_t caps = 0;
  for (UserUnit* u : store.selection)
    if (!u->gone && !u->view.dead && u->view.army == focusArmy + 1) caps |= u->view.commandCaps;
  return (caps & kReclaim) != 0;
}
bool ReclaimTargetAt(lua_State* L, const float at[3], float within, ReclaimableView* prop) {
  if (!SelectionReclaims(L)) return false;
  // (the sync point's copy: no wait for a beat; a wreck the view's army has not seen is passed over: the option)
  return UserState::From(L)->Reclaimable(at, within, prop, WrecksViewMask(L));
}
}  // namespace

bool IssueReclaimAtPlace(lua_State* L, const float at[3], float within, bool clear) {
  ReclaimableView prop;
  if (!ReclaimTargetAt(L, at, within, &prop)) return false;
  return IssueOrder(L, "Reclaim", prop.position[0], prop.position[1], prop.position[2], prop.id, clear, std::string());
}
bool CanReclaimAtPlace(lua_State* L, const float at[3], float within) {
  ReclaimableView prop;
  return ReclaimTargetAt(L, at, within, &prop);
}
bool IssueReclaimOnRay(lua_State* L, const ReclaimRay& ray, bool clear) {
  ReclaimableView prop;
  if (!SelectionReclaims(L) || !UserState::From(L)->Reclaimable(ray, &prop, WrecksViewMask(L))) return false;
  return IssueOrder(L, "Reclaim", prop.position[0], prop.position[1], prop.position[2], prop.id, clear, std::string());
}
bool CanReclaimOnRay(lua_State* L, const ReclaimRay& ray) {
  // (Asked by the cursor's script again and again with the mouse still: the answer is kept while
  // the ray, the selection and the beat are the same. It looks at every prop near the place: about
  // a millisecond in a forest.)
  UnitStore& store = Store(L);
  const uint32_t tick = TickNow(L);
  if (store.reclaimTick == tick && store.reclaimFor == store.selection && std::memcmp(&store.reclaimRay, &ray, sizeof ray) == 0)
    return store.reclaimAnswer;
  ReclaimableView prop;
  store.reclaimAnswer = SelectionReclaims(L) && UserState::From(L)->Reclaimable(ray, &prop, WrecksViewMask(L));
  store.reclaimTick = tick, store.reclaimFor = store.selection, store.reclaimRay = ray;
  return store.reclaimAnswer;
}

// moho64ui_WrecksOnceSeen() -> whether the view holds wrecks back now: the option on or a match with black
// ground (UserState::groundSeen), and a focus army.
// moho64ui_PropSeen(id [, x, z]) -> whether the view has that prop (an entity id as its text, as the scripts have it): false only for
// a unit's wreck that the focus army and its allies have not seen while the view holds wrecks back, and for anything on black ground. Our hook of FAF's
// reclaim labels asks it (ui/data/hook/lua/ui/game/reclaim.lua), in the sync's and the beat's own calls, where the
// simulation stands still (elsewhere the call waits for the beat's end).
// (An entity id from a script: its text, as the scripts have them, read whole. A Lua number here is a 32-bit float
// and cannot hold a prop's id, 0x2ff00000 and up: one given as a number is taken as it is, good for small ids only.)
uint32_t EntityIdArg(lua_State* L, int index) {
  if (lua_type(L, index) == LUA_TSTRING) return static_cast<uint32_t>(std::strtoul(lua_tostring(L, index), nullptr, 10));
  return static_cast<uint32_t>(lua_tonumber(L, index));
}
int l_WrecksOnceSeen(lua_State* L) {
  UserState* user = UserState::From(L);
  lua_pushboolean(L, user->HasSim() && WrecksViewMask(L) != 0);
  return 1;
}
int l_PropSeen(lua_State* L) {
  bool seen = true;
  const uint32_t mask = UserState::From(L)->HasSim() ? WrecksViewMask(L) : 0;
  if (mask && lua_isnumber(L, 1)) {  // (a text that is a number counts: the scripts' entity ids are texts)
    if (Sim* sim = TheSim(L)) seen = (PropSeenBy(*sim, EntityIdArg(L, 1)) & mask) != 0;
  }
  if (seen && lua_isnumber(L, 2) && lua_isnumber(L, 3))
    seen = UserState::From(L)->GroundSeenAt(static_cast<float>(lua_tonumber(L, 2)), static_cast<float>(lua_tonumber(L, 3)));
  lua_pushboolean(L, seen);
  return 1;
}
// moho64ui_PropSeenBy(id) -> the engine's own record for a prop: the armies that have seen it as a number (bit army-1;
// 4294967295: everyone, which is also the answer for whatever is no tracked wreck). For tests.
int l_PropSeenByForTests(lua_State* L) {
  Sim* sim = UserState::From(L)->HasSim() ? TheSim(L) : nullptr;
  lua_pushnumber(L, sim ? static_cast<lua_Number>(PropSeenBy(*sim, EntityIdArg(L, 1))) : -1);
  return 1;
}
// moho64ui_CanReclaimAt(x, z [, within]) -> whether the reclaim cursor shows there now: the cursor's own question
// (CanReclaimAtPlace: the selection can reclaim, a reclaimable thing is there, and the view has it). For tests.
int l_CanReclaimAtForTests(lua_State* L) {
  const float at[3] = {static_cast<float>(luaL_checknumber(L, 1)), 0, static_cast<float>(luaL_checknumber(L, 2))};
  lua_pushboolean(L, CanReclaimAtPlace(L, at, static_cast<float>(luaL_optnumber(L, 3, 0))));
  return 1;
}

// moho64ui_FalseBlips() -> the false blips the interface has now, {id, x, y, z} each (for tests).
int l_FalseBlipsForTests(lua_State* L) {
  lua_newtable(L);
  int n = 0;
  for (const auto& [id, u] : Store(L).units) {
    if (id >> 28 != 3 || u->gone) continue;
    lua_newtable(L);
    lua_pushstring(L, std::to_string(id).c_str());
    lua_rawseti(L, -2, 1);
    for (int i = 0; i < 3; ++i) {
      lua_pushnumber(L, u->view.position[i]);
      lua_rawseti(L, -2, i + 2);
    }
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
// moho64ui_ReclaimableAt(x, z, within) -> nil, or {id, idText, blueprint, x, z, mass, energy, halfX, halfY, halfZ} of the
// tree, rock or wreck the simulation finds there: the host's own function for tests.
int l_ReclaimableAtForTests(lua_State* L) {
  Sim* sim = TheSim(L);
  ReclaimableView prop;
  const float at[3] = {static_cast<float>(luaL_checknumber(L, 1)), 0, static_cast<float>(luaL_checknumber(L, 2))};
  if (!sim || !ReclaimableAt(*sim, at, static_cast<float>(luaL_optnumber(L, 3, 0)), &prop)) {
    lua_pushnil(L);
    return 1;
  }
  lua_newtable(L);
  auto number = [&](const char* k, double d) {
    lua_pushstring(L, k);
    lua_pushnumber(L, d);
    lua_rawset(L, -3);
  };
  number("id", prop.id), number("x", prop.position[0]), number("z", prop.position[2]), number("mass", prop.mass), number("energy", prop.energy);
  number("halfX", prop.half[0]), number("halfY", prop.half[1]), number("halfZ", prop.half[2]);
  lua_pushstring(L, "blueprint");
  lua_pushstring(L, prop.blueprint.c_str());
  lua_rawset(L, -3);
  lua_pushstring(L, "idText");  // (the id whole: a prop's does not fit a Lua number, a 32-bit float)
  lua_pushstring(L, std::to_string(prop.id).c_str());
  lua_rawset(L, -3);
  return 1;
}

// What a right click orders (func_GetRightMouseButtonAction, FA exe 0x81ec00), by the unit under
// the cursor and by what the selected units can do between them (their command bits together):
//   an enemy: Attack if they can attack (and it lives);
//   else an enemy, or a thing of no army, or one of the category RECLAIMFRIENDLY: Reclaim, if it
//     can be reclaimed (the category RECLAIMABLE, or it is still being built) and they can;
//   else, not an enemy: Repair a unit that is being built (a building of the categories FACTORY
//     or SILO left out); else Guard, unless the selection is that unit alone or it is a
//     CAMPAIGNGATE; else Repair an ally's damaged unit or one that is upgrading;
//   else Move.
// With no unit under the cursor, the waypoint under it (the session's, cursor info +0x18; 0x81f513) of an Attack or
// FormAttack makes the click an Attack when the selection can attack (the click then attacks the ground there,
// AttackClick).
// Left out so far: Capture (the original asks a flag of the unit, +0x69 of its attributes, that
// the simulation's view does not give; without it engineers reclaim, as players know it), the
// transport and ferry cases (0x81d280, 0x81d660, 0x81da20),
// the option "switch_right_click_behavior". Things that
// are not units (wreckage, trees, rocks) are the world view's to ask for: IssueReclaimAtPlace.
// The blueprint's Air.CanFly (bp +0x368, the Air block's first field), kept by blueprint.
bool CanFlyOf(lua_State* L, const UserUnit* u) {
  UnitStore& store = Store(L);
  auto it = store.canFly.find(u->view.blueprint);
  if (it != store.canFly.end()) return it->second;
  bool fly = false;
  const int top = lua_gettop(L);
  PushBlueprint(L, u->view.blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Air");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "CanFly");
      lua_rawget(L, -2);
      fly = lua_toboolean(L, -1) && !(lua_isnumber(L, -1) && lua_tonumber(L, -1) == 0);
    }
  }
  lua_settop(L, top);
  store.canFly[u->view.blueprint] = fly;
  return fly;
}

// The selection gets on the hovered transport (FA exe 0x81d280): it lives, is not on the seabed and is not
// being built; one selected unit that lives and is finished qualifies (a commander only for a transport of
// CANTRANSPORTCOMMANDER or a ferry beacon): one that cannot fly for a TRANSPORTATION, TELEPORTATION or
// FERRYBEACON, one that flies (and may use air staging) for an AIRSTAGINGPLATFORM. Neither cargo nor free
// room is asked.
bool CanBoard(lua_State* L, const std::vector<UserUnit*>& selection, const UserUnit* hover) {
  if (!hover || hover->view.dead || hover->view.layer == 2 || hover->view.beingBuilt) return false;
  const bool carrier = InCategory(L, hover, "TRANSPORTATION") || InCategory(L, hover, "TELEPORTATION") ||
                       InCategory(L, hover, "FERRYBEACON");
  const bool staging = InCategory(L, hover, "AIRSTAGINGPLATFORM");
  const bool takesCommander = InCategory(L, hover, "CANTRANSPORTCOMMANDER") || InCategory(L, hover, "FERRYBEACON");
  for (const UserUnit* u : selection) {
    if (u->view.dead || u->view.beingBuilt) continue;
    if (InCategory(L, u, "COMMAND") && !takesCommander) continue;
    if (carrier && !CanFlyOf(L, u)) return true;
    if (!carrier && staging && CanFlyOf(L, u) && !InCategory(L, u, "CANNOTUSEAIRSTAGING")) return true;
  }
  return false;
}

// A selected transport picks up the hovered unit (FA exe 0x81d660): the hovered unit lives and is finished
// and is no experimental; a selected unit qualifies that is TRANSPORTFOCUS, not TELEPORTATION, not on the
// seabed (and CANTRANSPORTCOMMANDER for a commander): a TRANSPORTATION or FERRYBEACON for a unit that cannot
// fly, an AIRSTAGINGPLATFORM for one that flies.
bool CanPickUp(lua_State* L, const UserUnit* hover, const std::vector<UserUnit*>& selection) {
  if (!hover || hover->view.dead || hover->view.beingBuilt || InCategory(L, hover, "EXPERIMENTAL")) return false;
  const bool commander = InCategory(L, hover, "COMMAND");
  for (const UserUnit* s : selection) {
    if (InCategory(L, s, "TELEPORTATION") || s->view.layer == 2 || !InCategory(L, s, "TRANSPORTFOCUS")) continue;
    if (commander && !InCategory(L, s, "CANTRANSPORTCOMMANDER")) continue;
    if ((InCategory(L, s, "TRANSPORTATION") || InCategory(L, s, "FERRYBEACON")) && !CanFlyOf(L, hover)) return true;
    if (InCategory(L, s, "AIRSTAGINGPLATFORM") && CanFlyOf(L, hover)) return true;
  }
  return false;
}

// Every selected unit is a factory (FA exe 0x81da20: the blueprint's FACTORY bit).
bool AllFactories(lua_State* L, const std::vector<UserUnit*>& selection) {
  for (const UserUnit* u : selection)
    if (!InCategory(L, u, "FACTORY")) return false;
  return !selection.empty();
}

namespace {
bool FindCommandView(lua_State* L, uint32_t id, CommandView* out, std::vector<uint32_t>* carriers);  // further down
}  // namespace

std::string RightClickOrder(lua_State* L, uint32_t under) {
  if (!UserState::From(L)->HasSim()) return std::string();
  UnitStore& store = Store(L);
  int army = FocusArmyNow(L) + 1;
  uint32_t caps = 0;  // (the beat's copies: engine ui 26)
  std::vector<UserUnit*>& own = store.capsOwn;
  own.clear();
  for (UserUnit* u : store.selection) {
    if (u->gone || u->view.dead || u->view.army != army) continue;
    caps |= u->view.commandCaps;
    own.push_back(u);
  }
  if (own.empty()) return std::string();
  const uint32_t kMove = 1, kAttack = 4, kGuard = 8, kRepair = 0x40, kReclaim = 0x100000;
  const std::string move = caps & kMove ? "RULEUCC_Move" : "";
  auto it = store.units.find(under);
  UserUnit* e = it != store.units.end() && !it->second->gone ? it->second.get() : nullptr;
  if (!e) {
    // (0x81f513: the hovered order looked up in the session's table, 0x8b6160; an Attack or FormAttack, and the
    // selection's bits hold RULEUCC_Attack: an Attack)
    const uint32_t hovered = HoveredWaypoint(L);
    CommandView c;
    if ((caps & kAttack) && (hovered & 0xff000000u) != 0xff000000u && FindCommandView(L, hovered, &c, nullptr) &&
        (c.type == static_cast<int>(CommandType::Attack) || c.type == static_cast<int>(CommandType::FormAttack)))
      return "RULEUCC_Attack";
    return move;
  }
  int stance = e->view.army == army ? 2 : 0;
  std::vector<ArmyView> asked;
  for (const ArmyView& v : ArmiesNow(L, &asked))
    if (v.index == e->view.army && e->view.army != army && army <= static_cast<int>(v.alliance.size()))
      stance = v.alliance[static_cast<size_t>(army - 1)];
  // (IsEnemy 0x5d5540 and IsAlly 0x5bd630 are both false when either army is missing; one's own army counts as an ally.)
  bool noArmy = e->view.army <= 0, enemy = stance == 0 && !noArmy, ally = stance == 2 && !noArmy;
  // (An enemy: Attack when any of the selection can attack it, by its weapons (FA exe 0x81d080).)
  if (enemy && (caps & kAttack) && AnyCanAttack(L, own, e)) return "RULEUCC_Attack";
  UnitStateView target;
  StateOf(L, e, &target);
  // (A unit that hangs on another (loaded, docked) can be neither captured nor reclaimed: the original
  // clears both when SSTIUnitVariableData+0xA is set, 0x81ec00.)
  // Capture (0x81ec00, before Reclaim): not an ally (so not one's own), not being built, the unit's own
  // switch (Unit:SetCapturable, attributes +0x69; on unless a script turned it off), and the selection can
  // capture (RULEUCC_Capture 0x80). A neutral unit qualifies.
  const uint32_t kCapture = 0x80;
  if (!ally && !e->view.beingBuilt && target.capturable && !e->view.attached && (caps & kCapture)) return "RULEUCC_Capture";
  // (The unit's own switch, SetReclaimable, on top of the original's test: a unit a script has
  // made unreclaimable is not offered for reclaim. Inferred, not read.)
  bool reclaimable = (InCategory(L, e, "RECLAIMABLE") || e->view.beingBuilt) && target.reclaimable && !e->view.attached;
  if ((enemy || noArmy || InCategory(L, e, "RECLAIMFRIENDLY")) && reclaimable && (caps & kReclaim)) return "RULEUCC_Reclaim";
  // The transports (0x81ec00, only for a unit of the player's own army, not an ally's): the selection gets
  // on the hovered transport (0x81d280), a selected transport picks up the hovered unit (0x81d660), or
  // factories send what they build onto a ferry beacon (0x81da20).
  if (e->view.army == army) {
    const uint32_t kCallTransport = 0x200;
    if ((caps & kCallTransport) && CanBoard(L, own, e)) return "RULEUCC_CallTransport";
    if ((e->view.commandCaps & kCallTransport) && CanPickUp(L, e, own)) return "RULEUCC_Transport";
    if (InCategory(L, e, "FERRYBEACON") && AllFactories(L, own)) return "RULEUCC_CallTransport";
  }
  // (An enemy none of the selection can attack nor reclaim: with the Attack order among the selection's, the
  // invalid attack (the script's attack-invalid cursor), and a right click gives no order (GetRightMouseButtonAction
  // 0x81ec00, step 4); else a move.)
  if (enemy) return (caps & kAttack) ? "RULEUCC_Invalid" : move;
  if ((caps & kRepair) && e->view.beingBuilt &&
      (InCategory(L, e, "MOBILE") || !(InCategory(L, e, "FACTORY") || InCategory(L, e, "SILO"))))
    return "RULEUCC_Repair";
  bool alone = own.size() == 1 && own[0] == e;
  if ((caps & kGuard) && !InCategory(L, e, "CAMPAIGNGATE") && !alone) return "RULEUCC_Guard";
  if ((caps & kRepair) && ((ally && e->view.maxHealth > e->view.health) || e->view.headCommand == static_cast<int>(CommandType::Upgrade)))
    return "RULEUCC_Repair";
  return move;
}

namespace {

// --- orders that need no place ---

// The engine's command numbers by the names scripts use ("UNITCOMMAND_Stop" or "Stop").
const struct {
  const char* name;
  CommandType type;
} kCommandNames[] = {
    {"Stop", CommandType::Stop}, {"Move", CommandType::Move}, {"Dive", CommandType::Dive}, {"FormMove", CommandType::FormMove},
    {"BuildSiloTactical", CommandType::BuildSiloTactical}, {"BuildSiloNuke", CommandType::BuildSiloNuke},
    {"BuildFactory", CommandType::BuildFactory}, {"BuildMobile", CommandType::BuildMobile}, {"BuildAssist", CommandType::BuildAssist},
    {"Attack", CommandType::Attack}, {"FormAttack", CommandType::FormAttack}, {"Nuke", CommandType::Nuke},
    {"Tactical", CommandType::Tactical}, {"Teleport", CommandType::Teleport}, {"Guard", CommandType::Guard},
    {"Patrol", CommandType::Patrol}, {"Ferry", CommandType::Ferry}, {"FormPatrol", CommandType::FormPatrol},
    {"Reclaim", CommandType::Reclaim}, {"Repair", CommandType::Repair}, {"Capture", CommandType::Capture},
    {"TransportLoadUnits", CommandType::TransportLoadUnits}, {"TransportReverseLoadUnits", CommandType::TransportReverseLoadUnits},
    {"TransportUnloadUnits", CommandType::TransportUnloadUnits},
    {"TransportUnloadSpecificUnits", CommandType::TransportUnloadSpecificUnits},
    {"DetachFromTransport", CommandType::DetachFromTransport}, {"Upgrade", CommandType::Upgrade}, {"Script", CommandType::Script},
    {"AssistCommander", CommandType::AssistCommander}, {"KillSelf", CommandType::KillSelf}, {"DestroySelf", CommandType::DestroySelf},
    {"Sacrifice", CommandType::Sacrifice}, {"Pause", CommandType::Pause}, {"OverCharge", CommandType::OverCharge},
    {"AggressiveMove", CommandType::AggressiveMove}, {"FormAggressiveMove", CommandType::FormAggressiveMove},
    {"AssistMove", CommandType::AssistMove}, {"SpecialAction", CommandType::SpecialAction}, {"Dock", CommandType::Dock},
};
const char* CommandName(CommandType type) {
  for (const auto& c : kCommandNames)
    if (c.type == type) return c.name;
  return nullptr;
}

// The game's tables of how orders are drawn, read each time the command graph is made (0x824810,
// when Shift is pressed), as the original reads them:
// - /lua/ui/game/commandgraphparams.lua CommandGraphParams (0x824d50): a record starts as
//   OrderGraph::Record's zeros, takes the entry `default` (0x825570), and each kind of order
//   0..0x27 then a copy of that and its entry "UNITCOMMAND_" + the order's name over it, where an
//   entry's inherit_from (another entry's name) goes under it first, and so on. A key the entry
//   has replaces the record's; colours as the game's colour texts ("3300ffff").
// - /lua/ui/game/commandwaypoint.lua CommandWaypointParams (0x825150): each console variable it
//   names, over the console's (GraphVars). ui_CommandClickScale goes into ui_WaypointLineScale's
//   value (0x825524 stores to 0xf57cdc, ui_WaypointLineScale's, as 0x8254b8 does: GPG's slip,
//   kept; both are 1 in the stock file).
void ApplyGraphEntry(lua_State* L, int table, int entry, OrderGraph::Record* r, int depth) {
  if (!lua_istable(L, entry) || depth > 16 || !lua_checkstack(L, 4)) return;  // (its room on the stack: prefs.cpp PushCopy)
  lua_getfield(L, entry, "inherit_from");
  if (lua_isstring(L, -1)) {
    lua_gettable(L, table);
    ApplyGraphEntry(L, table, lua_gettop(L), r, depth + 1);
  }
  lua_pop(L, 1);
  auto text = [&](const char* key, std::string* out) {
    lua_getfield(L, entry, key);
    if (lua_isstring(L, -1)) *out = lua_tostring(L, -1);
    lua_pop(L, 1);
  };
  auto number = [&](const char* key, float* out) {
    lua_getfield(L, entry, key);
    if (lua_isnumber(L, -1)) *out = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
  };
  auto color = [&](const char* key, uint32_t* out) {
    lua_getfield(L, entry, key);
    if (lua_isstring(L, -1)) *out = ParseColor(lua_tostring(L, -1));
    lua_pop(L, 1);
  };
  text("orderline_texture", &r->lineTexture);
  number("orderline_uv_aspect_ratio", &r->uvAspect);
  number("orderline_anim_rate", &r->animRate);
  color("orderline_color", &r->lineColor[0]);
  color("orderline_selected_color", &r->lineColor[1]);
  color("orderline_highlight_color", &r->lineColor[2]);
  number("orderline_glow", &r->glow[0]);
  number("orderline_selected_glow", &r->glow[1]);
  number("orderline_highlight_glow", &r->glow[2]);
  text("waypoint_texture", &r->markTexture);
  color("waypoint_color", &r->markColor[0]);
  color("waypoint_selected_color", &r->markColor[1]);
  color("waypoint_highlight_color", &r->markColor[2]);
  number("waypoint_scale", &r->markScale[0]);
  number("waypoint_selected_scale", &r->markScale[1]);
  number("waypoint_highlight_scale", &r->markScale[2]);
  number("arrowhead_cap_offset", &r->capOffset);
  text("arrowhead_texture", &r->arrowTexture);
}
// The module's table (import(path)[name]) pushed, or nil.
void PushModuleTable(lua_State* L, const char* path, const char* name) {
  lua_getglobal(L, "import");
  lua_pushstring(L, path);
  if (lua_pcall(L, 1, 1, 0) != 0 || !lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_pushnil(L);
    return;
  }
  lua_getfield(L, -1, name);
  lua_remove(L, -2);
}
void LoadGraphParams(lua_State* L, OrderGraph* g) {
  const int top = lua_gettop(L);
  OrderGraph::Record base;
  g->records.assign(0x28, base);
  PushModuleTable(L, "/lua/ui/game/commandgraphparams.lua", "CommandGraphParams");
  if (lua_istable(L, -1)) {
    const int table = lua_gettop(L);
    lua_getfield(L, table, "default");
    ApplyGraphEntry(L, table, lua_gettop(L), &base, 0);
    lua_pop(L, 1);
    for (int type = 0; type < 0x28; ++type) {
      OrderGraph::Record& r = g->records[static_cast<size_t>(type)];
      r = base;
      const char* name = CommandName(static_cast<CommandType>(type));
      lua_getfield(L, table, (std::string("UNITCOMMAND_") + (name ? name : "None")).c_str());
      ApplyGraphEntry(L, table, lua_gettop(L), &r, 0);
      lua_pop(L, 1);
    }
  }
  lua_settop(L, top);
  PushModuleTable(L, "/lua/ui/game/commandwaypoint.lua", "CommandWaypointParams");
  if (lua_istable(L, -1)) {
    CommandGraphVars& v = GraphVars();
    auto read = [&](const char* key, auto* out) {
      lua_getfield(L, -1, key);
      if (lua_isnumber(L, -1)) *out = static_cast<std::remove_pointer_t<decltype(out)>>(lua_tonumber(L, -1));  // (ints: _ftol 0xa89cc0)
      lua_pop(L, 1);
    };
    read("ui_CurveSegments", &v.curveSegments);
    read("ui_CurveSmoothness", &v.curveSmoothness);
    read("ui_PathSmoothness", &v.pathSmoothness);
    read("ui_CommandGraphMaxNodeUnits", &v.maxNodeUnits);
    read("ui_MinWaypointSize", &v.minWaypointSize);
    read("ui_MaxWaypointSize", &v.maxWaypointSize);
    read("ui_WaypointLineScale", &v.waypointLineScale);
    read("ui_CommandClickScale", &v.waypointLineScale);
  }
  lua_settop(L, top);
}
// CalculateWaypointLineWidth(units) of the game's commandwaypoint.lua (min(sqrt(units), 10) in the
// stock file), asked once for each count while the graph lives (0x826ad6, its cache graph+0xda8).
float WaypointLineWidth(lua_State* L, OrderGraph* g, int units) {
  auto known = g->widths.find(units);
  if (known != g->widths.end()) return known->second;
  float width = std::min(std::sqrt(static_cast<float>(units)), 10.0f);  // (if the script does not answer)
  const int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/commandwaypoint.lua");
  if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
    lua_getfield(L, -1, "CalculateWaypointLineWidth");
    if (lua_isfunction(L, -1)) {
      lua_pushnumber(L, units);
      if (lua_pcall(L, 1, 1, 0) == 0 && lua_isnumber(L, -1)) width = static_cast<float>(lua_tonumber(L, -1));
      else if (lua_isstring(L, -1)) Logf(LogLevel::Warning, "CalculateWaypointLineWidth: %s", lua_tostring(L, -1));
    }
  }
  lua_settop(L, top);
  g->widths[units] = width;
  return width;
}

bool CommandByName(std::string name, CommandType* type, const char** plain) {
  if (name.rfind("UNITCOMMAND_", 0) == 0) name = name.substr(12);
  for (const auto& c : kCommandNames)
    if (name == c.name) {
      *type = c.type;
      *plain = c.name;
      return true;
    }
  return false;
}

// The entity ids of the player's own living units in a list.
void OwnIds(lua_State* L, const std::vector<UserUnit*>& list, std::vector<uint32_t>* ids, std::vector<UserUnit*>* units) {
  int army = FocusArmyNow(L) + 1;
  for (UserUnit* u : list)
    if (!u->gone && !u->view.dead && u->view.army == army) ids->push_back(u->view.id), units->push_back(u);
}

// One order without a place for a list of units: `params` (a stack index or 0) is the order's Lua
// value, as a Script order carries one.
bool IssuePlain(lua_State* L, const std::vector<UserUnit*>& list, const std::string& command, int params, bool clear,
                const std::string& blueprint, int count) {
  CommandType type;
  const char* plain;
  if (!CommandByName(command, &type, &plain)) {
    Logf(LogLevel::Warning, "moho64ui: unknown order '%s'", command.c_str());
    return false;
  }
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  OwnIds(L, list, &ids, &units);
  // Ours (an improvement on the original and FAF, Chris's second test 2026-11-04: two T2 HQ upgrades queued in one
  // factory): an upgrade behind the queue goes only to the units whose queue holds no upgrade to that blueprint yet.
  // FAF's IssueUpgradeOrders (construction.lua) issues the whole chain from the unit's own blueprint (T3 HQ: the T2
  // step too), and the simulation refuses a repeat only when the queue's last order is that upgrade (0x6f0126, ours
  // RefusesUpgradeAgain), so a T3 click behind a T2 upgrade and some units queued the T2 step twice; the second never
  // runs (an upgrade to the blueprint the unit already is), but it shows in the queue.
  if (type == CommandType::Upgrade && !clear && !blueprint.empty()) {
    for (size_t i = ids.size(); i-- > 0;) {
      UnitStateView s;
      if (!StateOf(L, units[i], &s)) continue;
      for (const CommandView& c : s.queue)
        if (static_cast<CommandType>(c.type) == CommandType::Upgrade && c.blueprint == blueprint) {
          ids.erase(ids.begin() + static_cast<std::ptrdiff_t>(i));
          units.erase(units.begin() + static_cast<std::ptrdiff_t>(i));
          break;
        }
    }
  }
  if (ids.empty()) return false;
  StreamIssueData d;
  d.type = static_cast<int>(type);
  d.blueprint = blueprint;
  if (params && lua_istable(L, params)) SerializeLua(L, params, &d.lua);
  // Scripts issue Stop without saying "clear" and expect the units to stop at once, so a Stop
  // empties the queue. (Inferred: where the original decides that.)
  if (type == CommandType::Stop) clear = true;
  // READ (cfunc_IssueBlueprintCommandL 0x841c10): a count is that many orders of one each, never one order with a
  // count. A factory's build order goes to every selected FACTORY by itself (0x841e13..0x841f2b), any other order to
  // all the units together (0x841f57..0x841fa4), each issue with the `clear` given; the script hears of each. One
  // order of five behind an upgrade was lost but for one unit: the finished upgrade hands the queue on, and the old
  // factory's last beat takes one off its first order, which the new one holds too.
  const int luaParams = params && lua_istable(L, params) ? params : 0;
  auto issue = [&](const std::vector<uint32_t>& to, const std::vector<UserUnit*>& told) {
    for (int i = 0; i < count; ++i) {
      IssueToUnits(L, to, d, clear);
      ReportCommandIssued(L, plain, told, 0, 0, 0, clear, blueprint, 0xffffffffu, luaParams, false);
    }
  };
  if (type == CommandType::BuildFactory) {
    for (size_t i = 0; i < ids.size(); ++i)
      if (InCategory(L, units[i], "FACTORY")) issue({ids[i]}, {units[i]});
  } else {
    issue(ids, units);
  }
  return true;
}

// IssueCommand(command [, luaParams [, clear]]): an order for the selected units
int l_IssueCommand(lua_State* L) {
  IssuePlain(L, Store(L).selection, luaL_checkstring(L, 1), lua_istable(L, 2) ? 2 : 0, lua_toboolean(L, 3) != 0, std::string(), 1);
  return 0;
}
// IssueUnitCommand(units, command [, luaParams [, clear]])
int l_IssueUnitCommand(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  IssuePlain(L, list, luaL_checkstring(L, 2), lua_istable(L, 3) ? 3 : 0, lua_toboolean(L, 4) != 0, std::string(), 1);
  return 0;
}
// IssueBlueprintCommand(command, blueprintId, count [, clear]): for the selected units (a factory's
// build order). It goes behind what is queued unless `clear` says otherwise.
int l_IssueBlueprintCommand(lua_State* L) {
  IssuePlain(L, Store(L).selection, luaL_checkstring(L, 1), 0, lua_toboolean(L, 4) != 0, luaL_checkstring(L, 2),
             static_cast<int>(luaL_optnumber(L, 3, 1)));
  return 0;
}
// IssueBlueprintCommandToUnit(unit, command, blueprintId, count [, clear])
int l_IssueBlueprintCommandToUnit(lua_State* L) {
  std::vector<UserUnit*> list;
  if (UserUnit* u = ToUnit(L, 1)) list.push_back(u);
  IssuePlain(L, list, luaL_checkstring(L, 2), 0, lua_toboolean(L, 5) != 0, luaL_checkstring(L, 3), static_cast<int>(luaL_optnumber(L, 4, 1)));
  return 0;
}

// GetUnitCommandFromCommandCap(cap): the order's name for an order cap ("RULEUCC_Stop" ->
// "UNITCOMMAND_Stop"). (Inferred pairs where the two names differ.)
int l_GetUnitCommandFromCommandCap(lua_State* L) {
  std::string cap = luaL_checkstring(L, 1);
  if (cap.rfind("RULEUCC_", 0) == 0) cap = cap.substr(8);
  static const char* const kOther[][2] = {{"Overcharge", "OverCharge"}, {"SiloBuildTactical", "BuildSiloTactical"},
                                          {"SiloBuildNuke", "BuildSiloNuke"}, {"Transport", "TransportUnloadUnits"},
                                          {"CallTransport", "TransportLoadUnits"}, {"RetaliateToggle", "None"}};
  for (const auto& o : kOther)
    if (cap == o[0]) cap = o[1];
  lua_pushstring(L, ("UNITCOMMAND_" + cap).c_str());
  return 1;
}

// SimCallback({Func = name, Args = table} [, addUnitSelection]): the simulation's script runs the
// named callback with the arguments, and with the selected units when asked.
int l_SimCallback(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_pushstring(L, "Func");
  lua_gettable(L, 1);
  std::string name = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
  lua_pop(L, 1);
  lua_pushstring(L, "Args");
  lua_gettable(L, 1);
  std::string args;
  if (!lua_isnil(L, -1)) SerializeLua(L, lua_gettop(L), &args);
  lua_pop(L, 1);
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  if (lua_toboolean(L, 2)) OwnIds(L, Store(L).selection, &ids, &units);
  if (!name.empty()) Writer(L).LuaSimCallback(name, args, ids);
  return 0;
}

// ExecLuaInSim(function, arg) (FA exe 0x8ba5c0, "Execute some lua code in the sim"): exactly two arguments, the
// first a string; with a session (0x10c4f50) the client sends ExecuteLuaInSim (vtable +0x84): the simulation
// calls its global `function` with `arg` (the stream's message 21, carried out only with cheats on, 0x749a70).
// The path debugger's scripts use it; so do the tests (the simulation's print reaching the console).
int l_ExecLuaInSim(lua_State* L) {
  if (lua_gettop(L) != 2)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "Execute some lua code in the sim", 2, lua_gettop(L));
  const std::string name = luaL_checkstring(L, 1);
  std::string value;
  if (!lua_isnil(L, 2)) SerializeLua(L, 2, &value);
  if (UserState::From(L)->HasSim()) Writer(L).ExecuteLuaInSim(name, value);
  return 0;
}

// A blueprint's Physics.Elevation (0: none).
float PhysicsElevation(lua_State* L, const std::string& blueprint) {
  float elevation = 0;
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Physics");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "Elevation");
      lua_rawget(L, -2);
      if (lua_isnumber(L, -1)) elevation = static_cast<float>(lua_tonumber(L, -1));
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return elevation;
}
// IUnit::CalcSpawnElevation 0x541540 as the interface's TeleportSelectedUnits calls it (READ): by the unit's layer
// now (not the new place's), Land or Seabed: the terrain's height there (STIMap::GetElevation 0x44fb90); Water: the
// water's (none on the map: -10000); Sub: that plus the unit's elevation; Air or Orbit: the surface there (GetSurface
// 0x541a30: the terrain, or the water when the map has water above it) plus the unit's elevation; else 0. The
// elevation is its attributes' +0x30 (IUnit slot 0x40, GetAttributes 0x8bef50: UserUnit+0x338); INFERRED: the
// blueprint's Physics.Elevation, which they start from.
float SpawnElevation(lua_State* L, const UserUnit* u, float x, float z) {
  UserState* user = UserState::From(L);
  const auto& height = user->config().groundHeight;
  const float terrain = height ? height(x, z) : 0.0f;
  const float water = user->hasWaterCopy ? user->waterElevationCopy : -10000.0f;
  const int layer = u->view.layer;
  if (layer & 3) return terrain;
  if (layer & 8) return water;
  const float elevation = layer & (4 | 0x30) ? PhysicsElevation(L, u->view.blueprint) : 0.0f;
  if (layer & 4) return water + elevation;
  if (layer & 0x30) return (user->hasWaterCopy && water > terrain ? water : terrain) + elevation;
  return 0;
}
}  // namespace

// The console's DoSimCommand (FA exe 0x88e440, READ; the sim's console commands come to it through their aliases,
// keymap.cpp): the command line goes to the simulation as the stream's DebugCommand (20) with every unit of the
// selection (the session's +0x4a0, whoever owns them: no test of army or cheats here, the simulation's command
// decides), the place of the world under the mouse (+0x4b4) and the focus army (+0x488, as one byte). The original
// asks its sim driver for that (0x10c4f50 vtable +0x8c, SimDriver::ExecuteDebugCommand 0x73d1b0, which hands it to
// the client, 0x6e7070, and wakes the simulation's thread). The units go as the client's WriteEntIdSet (0x6e7600)
// writes the set they were gathered in (a BVIntSet, BVIntSet::Add 0x88e51a): their count, then the ids rising, each
// once. Here no session or no live simulation: nothing (the console's caller has printed the "no session" line).
void SendSimCommand(lua_State* L, const std::string& command) {
  if (!UserState::From(L)->HasSim()) return;
  std::vector<uint32_t> ids;
  for (const UserUnit* u : Store(L).selection)
    if (!u->gone) ids.push_back(u->view.id);
  std::sort(ids.begin(), ids.end());
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  float mouse[3] = {0, 0, 0};
  MouseWorldPlace(L, mouse);
  Writer(L).DebugCommand(command, mouse[0], mouse[1], mouse[2], FocusArmyNow(L), ids);
}

// The console's TeleportSelectedUnits (FA exe 0x833f90, READ): no session, the engine's "no session" line; else each
// selected unit of the focus army (the unit's army +0x120 the session's army, 0x8340e2: an observer moves none) goes
// to the place under the mouse (+0x4b4..+0x4bc) as the stream's WarpEntity (10; the sim driver's vtable +0x5c), turned
// as it is (+0x74..+0x80), its height CalcSpawnElevation's for its layer (SpawnElevation). No cheat test here: the
// simulation carries a warp out only with cheats on (0x748cd0).
void TeleportSelectedUnits(lua_State* L) {
  if (!UserState::From(L)->gameInterface) return ConsoleNoSession(L);
  if (!UserState::From(L)->HasSim()) return;
  float mouse[3] = {0, 0, 0};
  MouseWorldPlace(L, mouse);
  const int army = FocusArmyNow(L);
  for (const UserUnit* u : Store(L).selection) {
    if (u->gone || army < 0 || u->view.army != army + 1) continue;
    const float* q = u->view.orientation;  // (x, y, z, w; the message's transform has w first, 0x6e58c0)
    Writer(L).WarpEntity(u->view.id, q[3], q[0], q[1], q[2], mouse[0], SpawnElevation(L, u, mouse[0], mouse[2]), mouse[2]);
  }
}

// The console's CreateUnit <unit id> [army] [x y] (FA exe 0x832c50, READ 2026-12-24): what the game's own create unit
// window (createunit.lua without FAF) asks for each unit. Without a session the engine's "no session" line; without an
// id nothing. x y are a place of the SCREEN in whole pixels (atol): the world under it in the camera "WorldCamera"
// (0x7aad00, its slot 0x1c); without them the place under the mouse (+0x4b4). `army` counts from 0: one that is not
// there prints "Invalid army index"; left out, the focus army (none: nothing). An id that is no unit's: nothing but an
// error's sound (UI_Menu_Error_01; not played here). The site is snapped for the blueprint's footprint (0x50b260; here
// BuildSite's), then the stream's CreateUnit with heading 0 (the sim driver's slot 0x50); the simulation makes it only
// with cheats on (0x748aae).
// INFERRED: a place outside the main world view (the other screen's, too) counts as none given: the mouse's.
// Not as the original: it keeps the last x y (0x10a6494) and takes the mouse's place when the same come again
// (0x835c80), so that of several units asked for at once only the first came where the window was opened. All do here.
void CreateUnitCommand(lua_State* L, const std::vector<std::string>& words) {
  UserState* user = UserState::From(L);
  if (!user->gameInterface) return ConsoleNoSession(L);
  if (!user->HasSim() || words.size() < 2) return;
  float at[3] = {0, 0, 0};
  const bool placed = words.size() >= 5 && ScreenWorldPlace(L, static_cast<float>(std::atol(words[3].c_str())), static_cast<float>(std::atol(words[4].c_str())), at);
  if (!placed && !MouseWorldPlace(L, at)) return;
  int army = FocusArmyNow(L);
  if (words.size() >= 3) {
    army = static_cast<int>(std::atol(words[2].c_str()));
    const int armies = static_cast<int>(user->economyCopied ? user->armiesCopy.size() : ArmyViews(*TheSim(L)).size());
    if (army < 0 || army >= armies) return ConsolePrintf(L, "Invalid army index (%d) -- must be less than %d", army, armies);
  }
  if (army < 0) return;
  float site[3];
  bool free = true;
  if (!user->BuildSite(words[1], at, site, &free)) return;
  std::string id = words[1];
  std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  Writer(L).CreateUnit(army, id, site[0], site[2], 0.0f);
}

// The console's KillSelectedUnits and DestroySelectedUnits (FA exe 0x833c70 / 0x833d60, READ): no session, the
// engine's "no session" line; else the selection gets the order KillSelf (30) or DestroySelf (31), its queue cleared
// first, through ISSUE_Command (0x8b05e0) as any order: here IssuePlain, the player's own units (the simulation wants
// cheats for a DestroySelf, the command stream's IssueCommand 0x749290).
void SelectionOrdersItself(lua_State* L, bool destroy) {
  if (!UserState::From(L)->gameInterface) return ConsoleNoSession(L);
  if (!UserState::From(L)->HasSim()) return;
  IssuePlain(L, Store(L).selection, destroy ? "DestroySelf" : "KillSelf", 0, true, std::string(), 1);
}

// The console's IssueCommand (FA exe 0x8335f0, the ConCommand at 0xf5afc0, READ 2026-12-24): Stop, Pause or Dive for the
// selection, its queue cleared first; SiloBuildTactical or SiloBuildNuke behind it. The case does not count, another word
// does nothing. The game's own key map gives S and Shift-S as "IssueCommand Stop" (FAF's calls orders.lua instead): until
// this day the Stop key did nothing without FAF.
void SelectionPlainOrder(lua_State* L, const std::string& word) {
  if (!UserState::From(L)->gameInterface) return ConsoleNoSession(L);
  if (!UserState::From(L)->HasSim()) return;
  static const struct { const char *word, *order; bool clear; } kOrders[] = {
      {"stop", "Stop", true}, {"pause", "Pause", true}, {"dive", "Dive", true},
      {"silobuildtactical", "BuildSiloTactical", false}, {"silobuildnuke", "BuildSiloNuke", false}};
  std::string lower = word;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  for (const auto& o : kOrders)
    if (lower == o.word) IssuePlain(L, Store(L).selection, o.order, 0, o.clear, std::string(), 1);
}

namespace {

// A switch on every own unit of a list: the simulation is told by key and value.
void InfoPair(lua_State* L, int listIdx, const char* key, const std::string& value) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, listIdx, &list);
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  OwnIds(L, list, &ids, &units);
  for (uint32_t id : ids) Writer(L).ProcessInfoPair(id, key, value);
}
// unit:ProcessInfo(key, value): the same for one unit, with the key and value the script names
// (the construction panel's infinite-build button: 'SetRepeatQueue', 'true' | 'false'; FAF's
// external factories: 'SetPaused'). It was a placeholder that did nothing until Chris,
// 2026-10-13: "infinite build for factories doesn't work when I click it then click on a unit
// to infinite build it turns off": the simulation never heard of the switch, so the panel read
// it back as off when it was next laid out.
int l_UnitProcessInfo(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  const std::string key = luaL_checkstring(L, 2), value = luaL_checkstring(L, 3);
  if (!UserState::From(L)->HasSim() || u->gone || u->view.dead || u->view.army != FocusArmyNow(L) + 1) return 0;
  Writer(L).ProcessInfoPair(u->view.id, key, value);
  return 0;
}
// SetCustomName(name) (FA exe 0x8c3600, READ): the name goes to the simulation as the info pair "CustomName" (so it is
// in the replay, and the others see it), and nothing is written here. Ours writes it at once as well, so that it
// shows without waiting for a beat; the simulation takes it for the player's own units only, so here too.
int l_SetCustomName(lua_State* L) {
  UserUnit* u = CheckUnit(L, 1);
  const std::string name = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
  if (UserState::From(L)->HasSim()) {
    if (u->gone || u->view.dead || u->view.army != FocusArmyNow(L) + 1) return 0;
    Writer(L).ProcessInfoPair(u->view.id, "CustomName", name);
  }
  u->customName = name;
  if (UserState::From(L)->HasSim()) Store(L).typedNames[u->view.id] = {name, UserState::From(L)->syncCount + 10};
  return 0;
}
// SetPaused(units, paused), SetAutoMode(units, on), SetFireState(units, state),
// ToggleFireState(units, currentState), ToggleScriptBit(units, bit, currentState)
int l_SetPaused(lua_State* L) {
  // (Each call is written to the log: a pause is rare, and "I pressed pause and it went on
  // building" can then be read back: who was paused, when, and whether a second call undid it.)
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  std::string names;
  for (const UserUnit* u : list) names += (names.empty() ? "" : " ") + u->view.blueprint;
  Logf(LogLevel::Info, "moho64ui: SetPaused(%s) at tick %u for %d unit(s): %s", lua_toboolean(L, 2) ? "true" : "false",
       static_cast<unsigned>(TickNow(L)), static_cast<int>(list.size()), names.c_str());
  InfoPair(L, 1, "SetPaused", lua_toboolean(L, 2) ? "true" : "false");
  return 0;
}
// SetAutoMode(units, on) (FA exe 0x8bade0, READ): exactly two arguments; "SetAutoMode" "true" | "false" for every
// unit that is not destroyed. FAF's silo build buttons call it on a right click (orders.lua 367). (The error's usage
// text, the original's string at [0x10c599c], is not read: INFERRED.)
int l_SetAutoMode(lua_State* L) {
  if (lua_gettop(L) != 2)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "SetAutoMode(units, on)", 2, lua_gettop(L));
  InfoPair(L, 1, "SetAutoMode", lua_toboolean(L, 2) ? "true" : "false");
  return 0;
}
// SetAutoSurfaceMode(units, on) (FA exe 0x8bb360; its help text is GetIsAutoSurfaceMode's): the
// same for a submarine's auto-surface switch, the info pair SetAutoSurfaceMode "true" | "false".
int l_SetAutoSurfaceMode(lua_State* L) {
  InfoPair(L, 1, "SetAutoSurfaceMode", lua_toboolean(L, 2) ? "true" : "false");
  return 0;
}
// GetIsSubmerged(units) (FA exe 0x8bafe0; orders.lua's dive button): -1 when every unit is in the
// Sub layer, 1 when none is, 0 when they differ or there are none (each user unit's layer,
// UserUnit+0xf0; the engine's UnitView::layer, ui request 28).
int l_GetIsSubmerged(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  int state = 0;
  for (size_t i = 0; i < list.size(); ++i) {
    const int one = list[i]->view.layer == 4 ? -1 : 1;
    if (i == 0) state = one;
    else if (one != state) {
      state = 0;
      break;
    }
  }
  lua_pushnumber(L, state);
  return 1;
}

// The air staging platforms of an army (1-based) with room, each with its distance from a place (see IssueDockCommand).
struct Platform {
  uint32_t id;
  float distance2;
  int room;
  int docked;  // what hangs on one that has only docking places: `room`, the original's rule, does not count them
};
std::vector<Platform> FreePlatforms(lua_State* L, int army, float cx, float cz, bool* foundAny, bool* foundFree) {
  std::vector<Platform> platforms;
  for (const auto& [id, u] : Store(L).units) {
    if (u->gone || u->view.army != army || u->view.beingBuilt || u->view.dead) continue;
    if (!InCategory(L, u.get(), "AIRSTAGINGPLATFORM")) continue;
    *foundAny = true;
    if (u->view.layer == 2 || u->view.layer == 4 || !NothingToDo(L, u.get())) continue;
    int storage = 0, docking = 0;
    int top = lua_gettop(L);
    PushBlueprint(L, u->view.blueprint);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "Transport");
      lua_rawget(L, -2);
      if (lua_istable(L, -1)) {
        lua_pushstring(L, "StorageSlots");
        lua_rawget(L, -2);
        storage = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : 0;
        lua_pop(L, 1);
        lua_pushstring(L, "DockingSlots");
        lua_rawget(L, -2);
        docking = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : 0;
        lua_pop(L, 1);
      }
    }
    lua_settop(L, top);
    const int room = storage > 0 ? storage - u->view.attachedCount : docking;
    if (room <= 0) continue;
    *foundFree = true;
    const float dx = u->view.position[0] - cx, dz = u->view.position[2] - cz;
    platforms.push_back({id, dx * dx + dz * dz, room, storage > 0 ? 0 : static_cast<int>(u->view.attachedUnits.size())});
  }
  return platforms;
}

// IssueDockCommand(clear) (FA exe 0x840a70, read by a helper; the Dock order's button and FAF's
// dock-damaged key): the selected units that can dock (RULEUCC_Dock, 0x400000) go to the player's
// own air staging platforms. A platform counts when it is finished and alive, in category
// AIRSTAGINGPLATFORM, not under water (layer Seabed or Sub), not hanging on a parent, with nothing
// in its queue, and with room: StorageSlots - what is attached to it, or DockingSlots when it
// stores none (docked aircraft are not counted against those, as the original's). Platforms by
// their distance from the units' middle (each unit's place, or with `clear` false where its last
// order goes): all go to the nearest when it has room for all; else the platforms within 100 of the
// nearest's distance share them by their room (each takes ceil(room * max(1, units / all their
// room)), the roomiest first), one Dock order (39, the platform as its target) per platform, each told to the
// script (OnCommandIssued: its feedback flash at the platform).
// Without a platform the first selected unit's army hears PlayNoStagingPlatformsVO, with none free
// PlayBusyStagingPlatformsVO. Ours: units in the order of their ids (the original's: memory
// addresses), and a last order without a place counts as the unit's own place (the original's
// gives an invalid point there, and then no order at all).
int l_IssueDockCommand(lua_State* L) {
  const bool clear = lua_toboolean(L, 1) != 0;
  UserState* user = UserState::From(L);
  const int focus = user->economyCopied ? user->focusArmyCopy : -1;
  if (focus < 0) return 0;
  UnitStore& store = Store(L);
  std::vector<UserUnit*> selected;
  for (UserUnit* u : store.selection)
    if (!u->gone && !u->view.dead) selected.push_back(u);
  std::sort(selected.begin(), selected.end(), [](const UserUnit* a, const UserUnit* b) { return a->view.id < b->view.id; });
  std::vector<UserUnit*> docking;
  float cx = 0, cz = 0;
  for (UserUnit* u : selected) {
    if (!(u->view.commandCaps & 0x400000u)) continue;
    float p[3] = {u->view.position[0], u->view.position[1], u->view.position[2]};
    UnitStateView st;
    if (!clear && StateOf(L, u, &st) && !st.queue.empty()) {
      const CommandView& last = st.queue.back();
      if (last.hasPosition) {
        std::copy(last.position, last.position + 3, p);
      } else if (last.entity != 0xffffffffu) {
        auto it = store.units.find(last.entity);
        if (it != store.units.end()) std::copy(it->second->view.position, it->second->view.position + 3, p);
      }
    }
    cx += p[0], cz += p[2];
    docking.push_back(u);
  }
  if (docking.empty()) return 0;
  cx /= static_cast<float>(docking.size()), cz /= static_cast<float>(docking.size());
  bool foundAny = false, foundFree = false;
  std::vector<Platform> platforms = FreePlatforms(L, focus + 1, cx, cz, &foundAny, &foundFree);
  auto dock = [&](const std::vector<uint32_t>& ids, uint32_t platform) {
    StreamIssueData d;
    d.type = 39;  // Dock
    d.target.type = 1;
    d.target.entity = platform;
    IssueToUnits(L, ids, d, clear);
    // The script hears of it as of every order issued for the player (OnCommandIssued, 0x8b0599): FAF's commandmode
    // has no mesh of its own for a Dock order and flashes its default blips at the target's place, the platform's:
    // one flash at each platform the aircraft go to. (Left out until 2026-11-14; Chris's test of 11-13: "yellow icon
    // that shows where the units are docking doesn't appear ... it flashes briefly to let you know where the air units
    // are landing. Shift doesn't need to be held".)
    std::vector<UserUnit*> units;
    for (uint32_t id : ids) {
      auto it = store.units.find(id);
      if (it != store.units.end()) units.push_back(it->second.get());
    }
    auto at = store.units.find(platform);
    if (at != store.units.end()) {
      const float* p = at->second->view.position;
      ReportCommandIssued(L, "Dock", units, p[0], p[1], p[2], clear, std::string(), platform);
    }
  };
  if (!platforms.empty()) {
    std::sort(platforms.begin(), platforms.end(), [](const Platform& a, const Platform& b) {
      return a.distance2 < b.distance2 || (a.distance2 == b.distance2 && a.id < b.id);
    });
    if (static_cast<int>(docking.size()) <= platforms[0].room) {
      std::vector<uint32_t> ids;
      for (const UserUnit* u : docking) ids.push_back(u->view.id);
      dock(ids, platforms[0].id);
    } else {
      const float reach = std::sqrt(platforms[0].distance2) + 100.0f;
      std::vector<Platform> near;
      int allRoom = 0;
      for (const Platform& p : platforms)
        if (p.distance2 < reach * reach) near.push_back(p), allRoom += p.room;
      const float factor = std::max(1.0f, static_cast<float>(docking.size()) / static_cast<float>(allRoom));
      std::sort(near.begin(), near.end(), [](const Platform& a, const Platform& b) {
        return a.room > b.room || (a.room == b.room && (a.distance2 < b.distance2 || (a.distance2 == b.distance2 && a.id < b.id)));
      });
      size_t next = 0;
      for (const Platform& p : near) {
        const int quota = static_cast<int>(std::ceil(static_cast<float>(p.room) * factor));
        std::vector<uint32_t> ids;
        while (next < docking.size() && static_cast<int>(ids.size()) < quota) ids.push_back(docking[next++]->view.id);
        if (ids.empty()) return 0;  // (the units ran out: no more orders, no voice; the original's)
        dock(ids, p.id);
      }
    }
  }
  if (!selected.empty() && (!foundAny || !foundFree))
    Writer(L).ProcessInfoPair(selected.front()->view.id, foundAny ? "PlayBusyStagingPlatformsVO" : "PlayNoStagingPlatformsVO", "play");
  return 0;
}
// Retreat to Repair (ours, an option, off unless chosen; Chris, 2027-01-01; asked for by players: GitHub issue 15). The
// script /moho64ui/lua/retreat.lua decides, once a second of the match, which hurt unit goes where; here is what it needs
// of the units, and the orders themselves, which are the player's ordinary ones (Move, Dock) through the command stream:
// the simulation knows nothing of it, and a recording holds them as it holds a click.
//
// The army (1-based) the player may send back now: the focus army, while this player's command source gives its orders;
// 0 in a replay, for a watcher, before the first beat and in an army that is out.
int RetreatArmy(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->economyCopied || user->isReplayCopy || user->focusArmyCopy < 0) return 0;
  const size_t army = static_cast<size_t>(user->focusArmyCopy);
  const auto& sources = user->armySourcesCopy;
  const int source = user->config().commandSource;
  if (army >= sources.size() || std::find(sources[army].begin(), sources[army].end(), source) == sources[army].end()) return 0;
  if (army >= user->armiesCopy.size() || user->armiesCopy[army].outOfGame) return 0;  // (one that is out keeps its sources)
  return user->focusArmyCopy + 1;
}
// How a unit gets about, by its blueprint's Physics.MotionType; null for one that does not move.
const char* RetreatWay(lua_State* L, const std::string& blueprint) {
  const int top = lua_gettop(L);
  std::string motion;
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Physics");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "MotionType");
      lua_rawget(L, -2);
      if (lua_isstring(L, -1)) motion = lua_tostring(L, -1);
    }
  }
  lua_settop(L, top);
  if (motion == "RULEUMT_Air") return "air";
  if (motion == "RULEUMT_Land" || motion == "RULEUMT_Biped") return "land";
  if (motion == "RULEUMT_Water" || motion == "RULEUMT_SurfacingSub") return "water";
  if (motion == "RULEUMT_Hover" || motion == "RULEUMT_Amphibious" || motion == "RULEUMT_AmphibiousFloating") return "both";
  return nullptr;
}
// Whether a place lies under water deep enough for a ship.
bool RetreatInWater(lua_State* L, float x, float z) {
  UserState* user = UserState::From(L);
  const auto& height = user->config().groundHeight;
  return user->hasWaterCopy && height && user->waterElevationCopy - height(x, z) > 1.5f;
}
// moho64ui_RetreatHurt(share): the player's units whose health is under this share of their whole health and that can go
// back, each {unit, id (a string), way ("air", "land", "water", "both"), share, x, z, commander, engineer, busy (it has
// an order), ours (that order is the last one moho64ui_RetreatTo or RetreatDock gave it), taken (the player has given it
// one of his own since then), away (not now: it is carried or docked, carries others, is unfinished, cannot be selected, takes no
// Move at the moment, or is a commander on an upgrade: no order for it, but what is known of it stays known)}; nil where
// the player gives no orders (RetreatArmy). Left out: pods and satellites (their base's business) and what blows itself
// up on the enemy (FAF's category BOMB; the game's own Fire Beetle and Mercy carry no mark of it).
int l_RetreatHurt(lua_State* L) {
  const float share = static_cast<float>(luaL_checknumber(L, 1));
  const int army = RetreatArmy(L);
  if (!army) return 0;
  UnitStore& store = Store(L);
  std::vector<UserUnit*> hurt;
  for (const auto& [id, u] : store.units) {
    const UnitView& v = u->view;
    if (v.army != army || v.maxHealth <= 0 || v.health >= v.maxHealth * share) continue;
    if (u->gone || v.dead || v.health <= 0) continue;
    hurt.push_back(u.get());
  }
  // (the value on top as the row's field)
  auto field = [L](const char* name) {
    lua_pushstring(L, name);
    lua_insert(L, -2);
    lua_rawset(L, -3);
  };
  lua_newtable(L);
  int n = 0;
  for (UserUnit* u : hurt) {
    const UnitView& v = u->view;
    if (InCategory(L, u, "STRUCTURE") || InCategory(L, u, "POD") || InCategory(L, u, "SATELLITE") || InCategory(L, u, "BOMB")) continue;
    if (v.blueprint == "xrl0302" || v.blueprint == "daa0206") continue;
    const bool commander = InCategory(L, u, "COMMAND") || InCategory(L, u, "SUBCOMMANDER");
    const char* way = RetreatWay(L, v.blueprint);
    if (!way) continue;
    UnitStateView state;
    const bool busy = StateOf(L, u, &state) && !state.queue.empty();
    const bool away = v.beingBuilt || v.attached || !v.selectable || !(v.commandCaps & 1u) /* RULEUCC_Move */ ||
                      (v.attachedCount > 0 && InCategory(L, u, "TRANSPORTATION")) ||
                      (commander && busy && state.queue.front().type == static_cast<int>(CommandType::Script));
    const auto given = store.retreatOrders.find(v.id);
    lua_newtable(L);
    PushObject(L, u);
    field("unit");
    lua_pushstring(L, std::to_string(v.id).c_str());
    field("id");
    lua_pushstring(L, way);
    field("way");
    lua_pushnumber(L, v.health / v.maxHealth);
    field("share");
    lua_pushnumber(L, v.position[0]);
    field("x");
    lua_pushnumber(L, v.position[2]);
    field("z");
    lua_pushboolean(L, commander);
    field("commander");
    lua_pushboolean(L, !commander && InCategory(L, u, "ENGINEER"));
    field("engineer");
    lua_pushboolean(L, busy);
    field("busy");
    lua_pushboolean(L, busy && given != store.retreatOrders.end() && state.queue.front().id == given->second.order);
    field("ours");
    lua_pushboolean(L, given != store.retreatOrders.end() && given->second.taken);
    field("taken");
    lua_pushboolean(L, away);
    field("away");
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
// moho64ui_RetreatTo(units, x, z): a Move of these units to a place, instead of whatever they were told (one order for
// all, with the formation a click gives a Move); true when it was given. The script is not told of it
// (OnCommandIssued): no flash on the ground, as nobody clicked there.
int l_RetreatTo(lua_State* L) {
  std::vector<UserUnit*> list, units;
  ReadUnitList(L, 1, &list);
  const float x = static_cast<float>(luaL_checknumber(L, 2)), z = static_cast<float>(luaL_checknumber(L, 3));
  const int army = RetreatArmy(L);
  std::vector<uint32_t> ids;
  float mean[2] = {0, 0};
  for (UserUnit* u : list)
    if (!u->gone && !u->view.dead && army && u->view.army == army) {
      ids.push_back(u->view.id);
      mean[0] += u->view.position[0], mean[1] += u->view.position[2];
    }
  if (ids.empty()) return 0;
  UserState* user = UserState::From(L);
  const auto& height = user->config().groundHeight;
  float y = height ? height(x, z) : 0.0f;
  if (user->hasWaterCopy) y = std::max(y, user->waterElevationCopy);
  StreamIssueData d;
  d.type = static_cast<int>(CommandType::Move);
  d.target.type = 2;
  d.target.pos.x = x, d.target.pos.y = y, d.target.pos.z = z;
  const float heading = std::atan2(x - mean[0] / static_cast<float>(ids.size()), z - mean[1] / static_cast<float>(ids.size()));
  d.formIndex = Store(L).formIndex;
  d.qw = std::cos(heading * 0.5f), d.qy = std::sin(heading * 0.5f);
  const uint32_t order = IssueToUnits(L, ids, d, true);
  for (uint32_t id : ids) Store(L).retreatOrders[id] = {order, 0xffffffffu};
  lua_pushboolean(L, 1);
  return 1;
}
// moho64ui_RetreatDock(units): aircraft to the player's air staging platforms, each to the nearest with room for it
// (what was sent there before and is still on its way counts). Gives the list of those sent; the others stay as they are.
int l_RetreatDock(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  const int army = RetreatArmy(L);
  UnitStore& store = Store(L);
  lua_newtable(L);
  if (!army) return 1;
  bool any = false, some = false;
  std::vector<Platform> platforms = FreePlatforms(L, army, 0, 0, &any, &some);
  if (platforms.empty()) return 1;
  for (Platform& p : platforms) p.room -= p.docked;
  for (auto entry = store.retreatOrders.begin(); entry != store.retreatOrders.end();) {
    const auto it = store.units.find(entry->first);
    if (it == store.units.end() || it->second->gone || it->second->view.dead) {
      entry = store.retreatOrders.erase(entry);
      continue;
    }
    const auto given = (entry++)->second;
    UnitStateView state;
    if (given.platform == 0xffffffffu || it->second->view.attached) continue;
    if (std::find(list.begin(), list.end(), it->second.get()) != list.end()) continue;  // (asked about now)
    if (!StateOf(L, it->second.get(), &state) || state.queue.empty() || state.queue.front().id != given.order) continue;
    for (Platform& p : platforms)
      if (p.id == given.platform) --p.room;
  }
  std::map<uint32_t, std::vector<uint32_t>> sent;  // (by platform: one order for each)
  int n = 0;
  for (UserUnit* u : list) {
    if (u->gone || u->view.dead || u->view.army != army || !(u->view.commandCaps & 0x400000u)) continue;  // RULEUCC_Dock
    Platform* best = nullptr;
    float distance = 0;
    for (Platform& p : platforms) {
      const float* at = store.units.find(p.id)->second->view.position;
      const float dx = at[0] - u->view.position[0], dz = at[2] - u->view.position[2], d2 = dx * dx + dz * dz;
      if (p.room > 0 && (!best || d2 < distance)) best = &p, distance = d2;
    }
    if (!best) continue;
    --best->room;
    sent[best->id].push_back(u->view.id);
    PushObject(L, u);
    lua_rawseti(L, -2, ++n);
  }
  for (const auto& [platform, ids] : sent) {
    StreamIssueData d;
    d.type = 39;  // Dock
    d.target.type = 1;
    d.target.entity = platform;
    const uint32_t order = IssueToUnits(L, ids, d, true);
    for (uint32_t id : ids) store.retreatOrders[id] = {order, platform};
  }
  return 1;
}
// moho64ui_RetreatHere(unit): it stands where it would go, so it gets no order; what the player told it before no longer counts.
int l_RetreatHere(lua_State* L) {
  Store(L).retreatOrders[CheckUnit(L, 1)->view.id] = {0xffffffffu, 0xffffffffu};
  return 0;
}
// moho64ui_RetreatHomes(): where units go while the player has set no repair spot: his finished engineering stations,
// which mend what stands by them, and his factories, each {x, z, station, water (it stands in the water)}.
int l_RetreatHomes(lua_State* L) {
  const int army = RetreatArmy(L);
  lua_newtable(L);
  if (!army) return 1;
  int n = 0;
  for (const auto& [id, u] : Store(L).units) {
    const UnitView& v = u->view;
    if (v.army != army || u->gone || v.dead || v.beingBuilt || !InCategory(L, u.get(), "STRUCTURE")) continue;
    const bool station = InCategory(L, u.get(), "ENGINEERSTATION");
    if (!station && !InCategory(L, u.get(), "FACTORY")) continue;
    lua_newtable(L);
    lua_pushstring(L, "x");
    lua_pushnumber(L, v.position[0]);
    lua_rawset(L, -3);
    lua_pushstring(L, "z");
    lua_pushnumber(L, v.position[2]);
    lua_rawset(L, -3);
    lua_pushstring(L, "station");
    lua_pushboolean(L, station);
    lua_rawset(L, -3);
    lua_pushstring(L, "water");
    lua_pushboolean(L, v.layer == 2 || v.layer == 4 || v.layer == 8);
    lua_rawset(L, -3);
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
// moho64ui_RetreatInWater(x, z): whether a repair spot there is one for ships.
int l_RetreatInWater(lua_State* L) {
  lua_pushboolean(L, RetreatInWater(L, static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2))));
  return 1;
}
// SetFireState(units, newFireState) (FA exe 0x8bba10, READ): exactly two arguments; the state is passed on as the
// string it is (lua_tostring, 0x8bbb02: a number becomes its digits; neither a string nor a number is a type error),
// one info pair "SetFireState" per unit that is not destroyed. FAF's fire-state pop-up (orders.lua 825) gives the
// state's name, 'ReturnFire', 'HoldFire' or 'HoldGround'; the simulation's Unit:SetFireState takes a name or a number.
// (Before 2026-10-31 ours asked for a number, so a pick in the pop-up was a Lua error and nothing changed.)
// (The original sends it for every unit of the list and leaves the army to the simulation, Sim::ProcessInfoPair's
// OkayToMessWith; ours sends it for the player's own units only, as InfoPair does for the other switches.)
int l_SetFireState(lua_State* L) {
  if (lua_gettop(L) != 2)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "SetFireState(units, newFireState)", 2, lua_gettop(L));
  const char* state = lua_tostring(L, 2);
  if (!state) luaL_typerror(L, 2, "string");
  InfoPair(L, 1, "SetFireState", state);
  return 0;
}
// ToggleFireState(units, currentFireState) (FA exe 0x8bb760, READ): exactly two arguments, the current state a number
// (lua_type 3, else a type error "integer", 0x8bb7dd); the next one is (current + 1) % 3 as C divides (0x8bb815..
// 0x8bb822: -1, mixed, gives 0), sent by its name, the EFireState enum's lexical value (RRef::GetLexical 0x8bb8d5;
// the enum's names, 0x55ba50: Mix -1, ReturnFire 0, HoldFire 1, HoldGround 2, their FIRESTATE_ prefix stripped).
// FAF's mode key (orders.CycleRetaliateStateUp) gives GetFireState's value.
int l_ToggleFireState(lua_State* L) {
  if (lua_gettop(L) != 2)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "ToggleFireState(units, currentFireState)", 2, lua_gettop(L));
  if (lua_type(L, 2) != LUA_TNUMBER) luaL_typerror(L, 2, "integer");
  const int next = (static_cast<int>(lua_tonumber(L, 2)) + 1) % 3;
  // (a value outside the enum, only from a current state below -2, as its digits: INFERRED, not read)
  static const char* const kNames[] = {"Mix", "ReturnFire", "HoldFire", "HoldGround"};
  InfoPair(L, 1, "SetFireState", next >= -1 && next <= 2 ? kNames[next + 1] : std::to_string(next));
  return 0;
}
// ToggleScriptBit(units, bit, curState) (FA exe 0x8bbe60, READ): exactly three arguments, the bit a number (lua_type
// 3, else a type error "integer"); only the units whose toggles have the bit and whose bit is now curState, each told
// "ToggleScriptBit" with the bit's number ("%d", 0x8bbf44). FAF's toggle buttons (orders.lua 562..564) and its
// toggle keys (misckeyactions.toggleScript) call it with GetScriptBit's answer.
int l_ToggleScriptBit(lua_State* L) {
  if (lua_gettop(L) != 3)
    return luaL_error(L, "%s\n  expected %d args, but got %d", "ToggleScriptBit(units, bit, curState)", 3, lua_gettop(L));
  if (lua_type(L, 2) != LUA_TNUMBER) luaL_typerror(L, 2, "integer");
  const int bit = static_cast<int>(lua_tonumber(L, 2));
  const bool cur = lua_toboolean(L, 3) != 0;
  std::vector<UserUnit*> list, which;
  ReadUnitList(L, 1, &list);
  for (UserUnit* u : list) {
    UnitStateView s;
    if (u->view.dead || bit < 0 || bit >= 32 || !(u->view.toggleCaps & (1u << bit)) || !StateOf(L, u, &s)) continue;
    if (((s.scriptBits >> bit & 1u) != 0) == cur) which.push_back(u);
  }
  std::vector<uint32_t> ids;
  std::vector<UserUnit*> units;
  OwnIds(L, which, &ids, &units);
  for (uint32_t id : ids) Writer(L).ProcessInfoPair(id, "ToggleScriptBit", std::to_string(bit));
  return 0;
}


// --- unit states (the engine's UnitStateOf, sim/sim_view.h) ---
//
// What the panels show of a unit beyond where it is: its queue, what it works on, its switches
// and meters. Asked of the simulation when a script asks, for the units it asks about.

// The orders the interface issued that the simulation's queues do not show yet are in the unit's queues at once, as
// the original's copy of them (UnitStore::queueChanges, NoteIssued): each change still kept applied in the order
// made (0x8b7081..0x8b72c6), a reset empties the queue, an order goes at its end, or before the order of the id its
// message names (none such there: it does not go in; an id whose top byte is 0xff names none). The changes whose
// orders the simulation's queues include by now are dropped first (0x8b7350).
void ApplyQueueChanges(lua_State* L, const UserUnit* u, UnitStateView* out) {
  auto& all = Store(L).queueChanges;
  const auto found = all.find(u->view.id);
  if (found == all.end()) return;
  std::vector<UnitStore::QueueChange>& changes = found->second;
  const uint64_t sync = UserState::From(L)->syncCount;
  changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const UnitStore::QueueChange& c) { return c.firstSync <= sync; }),
                changes.end());
  if (changes.empty()) return void(all.erase(found));
  for (const UnitStore::QueueChange& c : changes) {
    std::vector<CommandView>& q = c.factory ? out->factoryQueue : out->queue;
    if (c.reset) {
      q.clear();
      continue;
    }
    if ((c.insertBefore >> 24) == 0xffu) {
      q.push_back(c.order);
      continue;
    }
    auto at = std::find_if(q.begin(), q.end(), [&](const CommandView& o) { return o.id == c.insertBefore; });
    if (at != q.end()) q.insert(at, c.order);
  }
}

// Whether the interface's copy of the unit's own queue has changes the simulation's queue does not show yet (an order
// sent since the last sync: its queue may be empty there still).
bool QueueChangesFor(lua_State* L, uint32_t unit) {
  const uint64_t sync = UserState::From(L)->syncCount;
  const auto& all = Store(L).queueChanges;
  const auto found = all.find(unit);
  if (found == all.end()) return false;
  for (const UnitStore::QueueChange& c : found->second)
    if (!c.factory && c.firstSync > sync) return true;
  return false;
}

// An order a Shift+Ctrl right click has taken out of the unit's queue is not in it from then on, as the original's
// copy of the queue drops it at once (UnitStore::removals; 0x8b6ee0, further down "a waypoint under the mouse").
void DropRemovedOrders(lua_State* L, const UserUnit* u, UnitStateView* out) {
  std::vector<UnitStore::Removal>& removals = Store(L).removals;
  if (removals.empty()) return;
  const uint64_t sync = UserState::From(L)->syncCount;
  for (auto r = removals.begin(); r != removals.end();) {
    if (r->unit != u->view.id) {
      ++r;
      continue;
    }
    // (the unit's own queue only: 0x8b1220 changes the copy the unit's slot 0x18 gives, +0x3c8, not its factory
    // queue's, +0x3cc)
    std::vector<CommandView>& q = out->queue;
    auto at = std::find_if(q.begin(), q.end(), [&](const CommandView& c) { return c.id == r->command; });
    // Still there ten syncs on: INFERRED, the simulation kept it (it turned the message down), so the interface shows
    // it again (the original's copy keeps its changes by beat, 0x8b76d0; when it lets them go is not read). Not there:
    // gone from the simulation's queue, or not in it yet (an order sent and taken out before the simulation's queues
    // showed it, RemoveSelectionsLastOrders): the record is kept as long, so that the order stays out when it comes.
    if (sync > r->sync + 10) {
      r = removals.erase(r);
      continue;
    }
    if (at != q.end()) q.erase(at);
    ++r;
  }
}

// The counts the player has changed since (UnitStore::countChanges), but for those the unit's copy holds already; an order of which none is left is no more in the queue
// (the simulation takes it out with the message, 0x6f16a0).
void CountChangedOrders(lua_State* L, const UserUnit* u, UnitStateView* out) {
  std::vector<UnitStore::CountChange>& changes = Store(L).countChanges;
  if (changes.empty()) return;
  const uint64_t sync = UserState::From(L)->syncCount;
  changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const UnitStore::CountChange& c) { return c.firstSync + 10 < sync; }), changes.end());
  for (const UnitStore::CountChange& change : changes) {
    if (change.firstSync <= u->stateHas) continue;
    for (std::vector<CommandView>* q : {&out->queue, &out->factoryQueue}) {
      auto at = std::find_if(q->begin(), q->end(), [&](const CommandView& c) { return c.id == change.command; });
      if (at == q->end()) continue;
      at->count += change.delta;
      if (at->count <= 0) q->erase(at);
    }
  }
}

// An order the patrol conversion has given a new type shows it at once, as the original's copy of the order takes it
// (0x8b4ac0; UnitStore::retypes), until the simulation's queues show it (or ten syncs on: INFERRED, as above).
void RetypeSentOrders(lua_State* L, UnitStateView* out) {
  std::map<uint32_t, UnitStore::Retype>& retypes = Store(L).retypes;
  if (retypes.empty()) return;
  const uint64_t sync = UserState::From(L)->syncCount;
  for (auto r = retypes.begin(); r != retypes.end();) r = sync > r->second.sync + 10 ? retypes.erase(r) : std::next(r);
  for (std::vector<CommandView>* q : {&out->queue, &out->factoryQueue})
    for (CommandView& c : *q) {
      auto r = retypes.find(c.id);
      if (r == retypes.end()) continue;
      if (c.type == r->second.type) {
        retypes.erase(r);  // (the simulation's queues show it: every unit's copy of this sync does)
        continue;
      }
      c.type = r->second.type;
    }
}

// A unit's state changes only in a beat: it is kept until the next beat's sync comes (the panels
// ask the same units every frame; each answer runs in the simulation's Lua), and while a beat runs
// on its own thread the state from before it is the answer (no wait for the beat). Orders issued
// since are in its queues at once (ApplyQueueChanges), orders taken out by their waypoints are left
// out of them (DropRemovedOrders), and orders the patrol conversion has changed show their new type
// (RetypeSentOrders).
bool StateOf(lua_State* L, const UserUnit* u, UnitStateView* out) {
  if (!u || u->gone) return false;
  UserState* user = UserState::From(L);
  u->askedSync = user->syncCount;  // (RefreshUnitCopies makes its copy again at the next sync)
  const bool beat = user->config().beatRunning && user->config().beatRunning();
  if (u->stateSync != ~0ull && (beat || u->stateSync == user->syncCount)) {
    *out = u->stateCopy;
    ApplyQueueChanges(L, u, out);
    DropRemovedOrders(L, u, out);
    CountChangedOrders(L, u, out);
    RetypeSentOrders(L, out);
    return true;
  }
  Sim* sim = TheSim(L);
  if (!sim || !UnitStateOf(*sim, u->view.id, out)) return false;
  u->stateCopy = *out, u->stateSync = user->syncCount;
  u->stateHas = FirstSyncOfWritten(user) - 1;  // (every beat that is through, its sync given or not)
  ApplyQueueChanges(L, u, out);
  DropRemovedOrders(L, u, out);
  CountChangedOrders(L, u, out);
  RetypeSentOrders(L, out);
  return true;
}

// Whether a unit has nothing to do, as the original asks it in four places (the lists' Tick 0x8c0b01, IsIdle 0x8c460c,
// UISelectionByCategory 0x8664c6, IssueDockCommand 0x8c0d00): it hangs on no parent, is not docked or loaded (+0x1a2),
// and its queue is empty with the orders just given and taken out (0x8b6f60). The original's two lists follow at the
// next beat's Tick, ours at once.
bool NothingToDo(lua_State* L, const UserUnit* u) {
  if (u->view.attached) return false;
  if (!QueueChangesFor(L, u->view.id)) {
    if (u->view.queueLength == 0) return true;  // (an order taken out can only make a queue shorter)
    const std::vector<UnitStore::Removal>& removals = Store(L).removals;
    if (std::none_of(removals.begin(), removals.end(), [&](const UnitStore::Removal& r) { return r.unit == u->view.id; })) return false;
  }
  UnitStateView s;
  return StateOf(L, u, &s) ? s.queue.empty() : u->view.queueLength == 0;
}

// What a unit itself may not build (UnitRestrictedBlueprints), by the same rules as its state's copy (StateOf): the
// copy of this sync, or while a beat runs on its own thread the last one; else asked now (no beat runs).
const std::vector<std::string>& RestrictionsOf(lua_State* L, const UserUnit* u) {
  static const std::vector<std::string> none;
  if (!u || u->gone) return none;
  UserState* user = UserState::From(L);
  u->restrictedAskedSync = user->syncCount;
  if (!Builds(L, Store(L), u->view.blueprint)) return none;
  const bool beat = user->config().beatRunning && user->config().beatRunning();
  if (u->restrictedSync != ~0ull && (beat || u->restrictedSync == user->syncCount)) return u->restrictedCopy;
  Sim* sim = TheSim(L);
  if (!sim) return none;
  u->restrictedCopy = UnitRestrictedBlueprints(*sim, u->view.id);
  u->restrictedSync = user->syncCount;
  return u->restrictedCopy;
}

void PushUnitById(lua_State* L, uint32_t id) {
  UnitStore& store = Store(L);
  auto it = id == 0xffffffffu ? store.units.end() : store.units.find(id);
  if (it == store.units.end() || it->second->gone) lua_pushnil(L);
  else PushObject(L, it->second.get());
}

const char* CommandName(int type) {
  for (const auto& c : kCommandNames)
    if (static_cast<int>(c.type) == type) return c.name;
  return "None";
}

// unit:GetCommandQueue(): the unit's orders, first to last, each {ID, type, position}.
// GetCommandQueue() (FA exe 0x8c5480): the unit's orders, each {ID, type, position}. A factory
// gives its rally queue instead (the original asks the unit for its factory command queue first,
// slot +0x20, and takes the unit's own, slot +0x18, only when there is none): the game's script
// places the rally flag by its last entry.
int l_GetCommandQueue(lua_State* L) {
  UnitStateView s;
  lua_newtable(L);
  if (!StateOf(L, CheckUnit(L, 1), &s)) return 1;
  int n = 0;
  // (hasFactoryQueue: the simulation keeps a rally queue for the unit; a new factory has the
  // engine's first rally in it.)
  for (const CommandView& c : s.hasFactoryQueue ? s.factoryQueue : s.queue) {
    lua_newtable(L);
    // "ID": FAF's patch of the original (FA exe 0x8c55aa jumps to 0x129115c: LuaObject::SetInteger("ID", command+4));
    // the original itself gives only type and position. Signed, as PushCommandId says (read 2026-10-18).
    lua_pushstring(L, "ID");
    PushCommandId(L, c.id);
    lua_rawset(L, -3);
    lua_pushstring(L, "type");
    lua_pushstring(L, CommandName(c.type));
    lua_rawset(L, -3);
    if (c.hasPosition) {
      lua_pushstring(L, "position");
      PushVector(L, c.position[0], c.position[1], c.position[2]);
      lua_rawset(L, -3);
    }
    lua_rawseti(L, -2, ++n);
  }
  return 1;
}
template <uint32_t UnitStateView::*Field>
int l_UnitEntity(lua_State* L) {
  UnitStateView s;
  if (StateOf(L, CheckUnit(L, 1), &s)) PushUnitById(L, s.*Field);
  else lua_pushnil(L);
  return 1;
}
template <bool UnitStateView::*Field>
int l_UnitSwitch(lua_State* L) {
  UnitStateView s;
  lua_pushboolean(L, StateOf(L, CheckUnit(L, 1), &s) && s.*Field);
  return 1;
}
int l_GetShieldRatioNow(lua_State* L) {
  UnitStateView s;
  lua_pushnumber(L, StateOf(L, CheckUnit(L, 1), &s) ? s.shieldRatio : 0);
  return 1;
}
int l_GetFuelRatioNow(lua_State* L) {
  UnitStateView s;
  lua_pushnumber(L, StateOf(L, CheckUnit(L, 1), &s) ? s.fuelRatio : -1);
  return 1;
}
int l_GetBuildRateNow(lua_State* L) {
  UnitStateView s;
  if (!StateOf(L, CheckUnit(L, 1), &s)) return l_GetBuildRate(L);
  lua_pushnumber(L, s.buildRate);
  return 1;
}
// unit:GetEconData(): what the unit makes and uses, per second.
int l_GetEconDataNow(lua_State* L) {
  UnitStateView s;
  StateOf(L, CheckUnit(L, 1), &s);
  lua_newtable(L);
  auto set = [&](const char* key, float v) {
    lua_pushstring(L, key);
    lua_pushnumber(L, v);
    lua_rawset(L, -3);
  };
  set("energyProduced", s.produced[0]);
  set("energyConsumed", s.consumed[0]);
  set("energyRequested", s.consumptionPerSecond[0]);
  set("massProduced", s.produced[1]);
  set("massConsumed", s.consumed[1]);
  set("massRequested", s.consumptionPerSecond[1]);
  return 1;
}
int l_GetMissileInfoNow(lua_State* L) {
  UnitStateView s;
  StateOf(L, CheckUnit(L, 1), &s);
  lua_newtable(L);
  auto set = [&](const char* key, int v) {
    lua_pushstring(L, key);
    lua_pushnumber(L, v);
    lua_rawset(L, -3);
  };
  set("nukeSiloStorageCount", s.nukeSiloCount);
  set("tacticalSiloStorageCount", s.tacticalSiloCount);
  set("nukeSiloBuildCount", s.nukeSiloBuildCount);
  set("nukeSiloMaxStorageCount", s.nukeSiloMaxStorage);
  set("tacticalSiloBuildCount", s.tacticalSiloBuildCount);
  set("tacticalSiloMaxStorageCount", s.tacticalSiloMaxStorage);
  return 1;
}

// One statistic of a unit as the simulation's scripts keep it (FAF's Unit:UpdateStat / SetStat), from the engine's
// view of the unit (UnitStateView::stats, engine 13a6e16: every number statistic, sorted by name), into
// u->statCopies: the view is the one safe way to the simulation's state (the engine's fix 47: reading it allocates
// nothing in the simulation's Lua), and StateOf keeps it per sync (while a beat runs on its own thread, the copy from
// before it). A unit the simulation no longer holds: the copy read before (none: type LUA_TNIL).
const UserUnit::StatCopy& StatOf(lua_State* L, const UserUnit* u, const std::string& name) {
  UserUnit::StatCopy& copy = u->statCopies[name];
  UserState* user = UserState::From(L);
  if (copy.sync == user->syncCount) return copy;
  UnitStateView s;
  if (!StateOf(L, u, &s)) return copy;
  auto it = std::lower_bound(s.stats.begin(), s.stats.end(), name,
                             [](const std::pair<std::string, float>& e, const std::string& n) { return e.first < n; });
  const bool found = it != s.stats.end() && it->first == name;
  copy.type = found ? LUA_TNUMBER : LUA_TNIL;
  copy.number = found ? it->second : 0;
  copy.text.clear();
  copy.sync = user->syncCount;
  return copy;
}
// unit:GetStat(name [, default]) (FA exe 0x8c3160, READ 2026-10-20): a statistic of the unit, as its scripts in the
// simulation keep it (Unit:UpdateStat, SetStat). The original's user unit reads a statistics tree it holds by a
// shared pointer (from the beat's sync, its new units' entries of 0x1c bytes at 0x894a1b: the UserUnit constructor
// copies the entry's +0x10 / +0x14 into +0x188 / +0x18c, 0x8bf556; IUnit_UserUnit::GetStat 0x8bf080.. ->
// Stats_StatItem::GetItem 0x40c200, under the tree's lock). INFERRED that the tree is the simulation unit's own (the
// simulation's side of the entry is not read; the lock fits two threads, and FAF's scripts set the statistics in
// the simulation for the interface to read), so the panels see what the simulation set last: FAF's unit view shows
// HitpointsRegeneration, which Unit.lua's OnCreate sets to the
// blueprint's Defense.RegenRate and SetRegen to what veterancy or an aura makes of it; VetLevel, VetExperience,
// ReclaimedMass the same way. (Until 2026-10-20 this gave the default for every name: "+0/s" for every unit, Chris's
// playthrough of 2026-10-19.) The answer: {Value = v} (STAT_GetLuaTable 0x41b390 fills more, by the item's own slot 1,
// and `Children`; the scripts read Value). A name the simulation keeps nothing under: {Value = default}, 0 without
// one, as before. NOT as the original: without a default it finds no item and gives nil (0x8bf080: GetItem(name,
// false), 0x8c3403); with a number it makes the item (0x8bf0a0: GetItem(name, true), the default not used) in the
// tree it shares with the simulation, which the interface here does not write.
int l_GetStatNow(lua_State* L) {
  const UserUnit* u = CheckUnit(L, 1);
  const UserUnit::StatCopy& s = StatOf(L, u, luaL_checkstring(L, 2));
  const bool hasDefault = lua_gettop(L) >= 3 && !lua_isnil(L, 3);
  lua_newtable(L);
  lua_pushstring(L, "Value");
  if (s.type == LUA_TNUMBER) lua_pushnumber(L, s.number);
  else if (s.type == LUA_TSTRING) lua_pushstring(L, s.text.c_str());
  else if (hasDefault) lua_pushvalue(L, 3);
  else lua_pushnumber(L, 0);
  lua_rawset(L, -3);
  return 1;
}

// GetRolloverInfo() (FA exe 0x842920; a unit's table 0x8421f0): what the mouse is over in the
// world, nil for nothing. A unit: blueprintId, health, maxHealth, kills, the economy and silo
// numbers, fuelRatio, shieldRatio, workProgress, userUnit, entityId (a string), armyIndex (from
// 0), teamColor, customName; and of what it is at, the first there is (READ 2026-12-11, 0x8429eb .. 0x842b27):
// - `focus`, a small one (0x8427e0: blueprintId, health, maxHealth; "unknown" alone for a thing not made out): what its
//   weapon aims at (Unit::SetTargetBlipEntity 0x6a7680; the first weapon that can attack it). A moving thing is made out while it is seen, a building once seen;
// - `focusUpgrade`, the same table as the unit's for the building an upgrade puts up (the unit in state 6, Upgrading);
// - `focus`, the same table for what else it works on;
// - `focusProp` for a prop (0x842770: blueprintId, fractionComplete): not built, no script of the game asks for it;
// - `guarded`, the same table for the unit it guards.
void PushBlipRollover(lua_State* L, UserUnit* u, uint32_t recon);
void PushRollover(lua_State* L, UserUnit* u, bool withFocus) {
  // A unit that is not the focus army's own is a recon blip to the interface (Unit::IsUserUnit 0x6abc30 compares the
  // unit's army with the focus army; with no focus army, for a watcher, every unit is told whole): READ 2026-12-31.
  if (const int focusArmy = FocusArmyNow(L); focusArmy >= 0 && u->view.army != focusArmy + 1)
    return PushBlipRollover(L, u, ReconBitsOf(L, u));
  UnitStateView s;
  StateOf(L, u, &s);
  lua_newtable(L);
  auto num = [&](const char* key, lua_Number v) {
    lua_pushstring(L, key);
    lua_pushnumber(L, v);
    lua_rawset(L, -3);
  };
  auto str = [&](const char* key, const std::string& v) {
    lua_pushstring(L, key);
    lua_pushstring(L, v.c_str());
    lua_rawset(L, -3);
  };
  str("blueprintId", u->view.blueprint);
  num("health", u->view.health);
  num("maxHealth", u->view.maxHealth);
  num("kills", s.kills);
  num("energyConsumed", s.consumed[0]);
  num("massConsumed", s.consumed[1]);
  num("energyRequested", s.consumptionPerSecond[0]);
  num("massRequested", s.consumptionPerSecond[1]);
  num("energyProduced", s.produced[0]);
  num("massProduced", s.produced[1]);
  num("tacticalSiloBuildCount", s.tacticalSiloBuildCount);
  num("tacticalSiloStorageCount", s.tacticalSiloCount);
  num("tacticalSiloMaxStorageCount", s.tacticalSiloMaxStorage);
  num("nukeSiloBuildCount", s.nukeSiloBuildCount);
  num("nukeSiloStorageCount", s.nukeSiloCount);
  num("nukeSiloMaxStorageCount", s.nukeSiloMaxStorage);
  num("fuelRatio", s.fuelRatio);
  num("shieldRatio", s.shieldRatio);
  num("workProgress", u->view.workProgress);
  lua_pushstring(L, "userUnit");
  PushObject(L, u);
  lua_rawset(L, -3);
  str("entityId", std::to_string(u->view.id));
  num("armyIndex", u->view.army - 1);
  str("teamColor", ArmyColorOf(L, u->view.army));
  if (!u->customName.empty()) str("customName", u->customName);
  // A unit that works on itself (a commander's enhancement: work under way and nothing it works on). OURS: the original
  // gives `focusUpgrade` only for a building's upgrade (0x842a9a); so the game's unit panel shows an enhancement's per
  // cent too.
  if (withFocus && s.weaponTarget != 0xffffffffu) {
    auto& units = Store(L).units;
    auto it = units.find(s.weaponTarget);
    if (it != units.end() && !it->second->gone) {
      const UserUnit* t = it->second.get();
      const uint32_t recon = ReconBitsOf(L, t);
      const bool known = (recon & (MotionTypeOf(L, t->view.blueprint) != 0 ? kReconSeenNow : kReconSeenNow | kReconSeenEver)) != 0;
      lua_pushstring(L, "focus");
      lua_newtable(L);
      lua_pushstring(L, "blueprintId");
      lua_pushstring(L, known ? t->view.blueprint.c_str() : "unknown");
      lua_rawset(L, -3);
      if (known) {
        lua_pushstring(L, "health");
        lua_pushnumber(L, t->view.health);
        lua_rawset(L, -3);
        lua_pushstring(L, "maxHealth");
        lua_pushnumber(L, t->view.maxHealth);
        lua_rawset(L, -3);
      }
      lua_rawset(L, -3);
      return;
    }
  }
  if (withFocus && s.focus == 0xffffffffu && u->view.workProgress > 0) {
    lua_pushstring(L, "focusUpgrade");
    lua_newtable(L);
    lua_pushstring(L, "workProgress");
    lua_pushnumber(L, u->view.workProgress);
    lua_rawset(L, -3);
    lua_rawset(L, -3);
  }
  if (withFocus && s.focus != 0xffffffffu) {
    UnitStore& store = Store(L);
    auto it = store.units.find(s.focus);
    if (it != store.units.end() && !it->second->gone) {
      lua_pushstring(L, it->second->view.creator == u->view.id && BeingUpgraded(L, nullptr, it->second.get()) ? "focusUpgrade"
                                                                                                              : "focus");
      PushRollover(L, it->second.get(), false);
      lua_rawset(L, -3);
    }
  } else if (withFocus && s.guarded != 0xffffffffu) {
    UnitStore& store = Store(L);
    auto it = store.units.find(s.guarded);
    if (it != store.units.end() && !it->second->gone) {
      lua_pushstring(L, "guarded");
      PushRollover(L, it->second.get(), false);
      lua_rawset(L, -3);
    }
  }
}
int RolloverInfoNow(lua_State* L, uint32_t under);
// GetRolloverInfo(): asked by the hover panel every frame; while a beat runs on its own thread,
// the answer from before it when the mouse is on the same unit (no wait for the beat).
int l_GetRolloverInfo(lua_State* L) {
  UserState* user = UserState::From(L);
  UnitStore& store = Store(L);
  const uint32_t under = UnitUnderMouse(L);
  if (user->config().beatRunning && user->config().beatRunning() && store.rolloverKnown && store.rolloverId == under) {
    if (store.rolloverRef == LUA_NOREF) return 0;
    lua_rawgeti(L, LUA_REGISTRYINDEX, store.rolloverRef);
    return 1;
  }
  const int results = RolloverInfoNow(L, under);
  if (store.rolloverRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, store.rolloverRef);
  store.rolloverRef = LUA_NOREF;
  if (results > 0) {
    lua_pushvalue(L, -1);
    store.rolloverRef = luaL_ref(L, LUA_REGISTRYINDEX);
  }
  store.rolloverId = under, store.rolloverKnown = true;
  return results;
}
// The same table for a recon blip, that is for every unit of another army, the allies' too (0x8421f0: an entity id with
// 0x30000000 in its highest four bits, 0x842287). What it is, once it has been made out (recon byte +0x3e0 & 0x10,
// 0x84221a); its health while it is seen (& 8, 0x842258); then no live number at all: no kills, nothing asked for and
// nothing in a silo, and -1 for the economy's consumed and produced and for the ratios of fuel, shield and work (0x842556
// .. 0x842631). Neither userUnit nor entityId; whose it is and a custom name follow as for a unit. The -1 matters: the
// game's panel reckons a fuel time wherever the ratio is above -1, and a building has none to reckon with.
// Never made out (radar or sonar alone; 0x8426f0): whose it is, and "unknown" for what.
// INFERRED: the blip's focus (+0x218 / +0x210 at 0x8429eb, 0x842a44) is none, so no `focus` / `focusUpgrade`.
void PushBlipRollover(lua_State* L, UserUnit* u, uint32_t recon) {
  lua_newtable(L);
  auto num = [&](const char* key, lua_Number v) {
    lua_pushstring(L, key);
    lua_pushnumber(L, v);
    lua_rawset(L, -3);
  };
  auto str = [&](const char* key, const std::string& v) {
    lua_pushstring(L, key);
    lua_pushstring(L, v.c_str());
    lua_rawset(L, -3);
  };
  const bool made = (recon & (kReconSeenNow | kReconSeenEver)) != 0;
  str("blueprintId", made ? u->view.blueprint : "unknown");
  num("armyIndex", u->view.army - 1);
  str("teamColor", ArmyColorOf(L, u->view.army));
  if (!made) return;
  if (recon & kReconSeenNow) num("health", u->view.health), num("maxHealth", u->view.maxHealth);
  for (const char* key : {"kills", "energyRequested", "massRequested", "tacticalSiloBuildCount", "tacticalSiloStorageCount",
                          "tacticalSiloMaxStorageCount", "nukeSiloBuildCount", "nukeSiloStorageCount", "nukeSiloMaxStorageCount"})
    num(key, 0);
  for (const char* key : {"energyConsumed", "massConsumed", "energyProduced", "massProduced", "fuelRatio", "shieldRatio", "workProgress"})
    num(key, -1);
  if (!u->customName.empty()) str("customName", u->customName);
}
int RolloverInfoNow(lua_State* L, uint32_t under) {  // (under: the unit under the mouse, worked out once by the caller)
  UnitStore& store = Store(L);
  auto it = store.units.find(under);
  if (it == store.units.end() || it->second->gone || it->second->view.dead) return 0;
  UserUnit* u = it->second.get();
  const uint32_t recon = ReconBitsOf(L, u);
  if (recon == 0) return 0;
  if (recon & kReconSeenNow) PushRollover(L, u, true);
  else PushBlipRollover(L, u, recon);
  return 1;
}

// The switches of a list of units, as the order buttons ask (as the original's, read by the engine
// track, 2026-10-16). GetFireState(units) (FA exe 0x8bb560): the state the units with the Retaliate
// toggle share; -1 when they differ or none of them has it. GetIsPaused (0x8baa70): true when any
// is paused. GetIsAutoMode, GetIsAutoSurfaceMode (0x8bac20, 0x8bb1a0): true when all have it on,
// and for an empty list. GetScriptBit (0x8bbc10): among the units whose toggles have that bit,
// true when any has it on.
const uint32_t kRetaliateToggle = 1u << 5;  // (RULEUCC_RetaliateToggle in the units' order bits)
int l_GetFireStateNow(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  int state = -2;
  for (UserUnit* u : list) {
    UnitStateView s;
    if (u->view.dead || !(u->view.commandCaps & kRetaliateToggle) || !StateOf(L, u, &s)) continue;
    state = state == -2 || state == s.fireState ? s.fireState : -1;
  }
  lua_pushnumber(L, state == -2 ? -1 : state);
  return 1;
}
template <bool UnitStateView::*Field>
int l_AllSwitch(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  bool all = true;
  for (UserUnit* u : list) {
    UnitStateView s;
    if (!u->view.dead && StateOf(L, u, &s) && !(s.*Field)) all = false;
  }
  lua_pushboolean(L, all);
  return 1;
}
template <bool UnitStateView::*Field>
int l_AnySwitch(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  bool any = false;
  for (UserUnit* u : list) {
    UnitStateView s;
    any = any || (StateOf(L, u, &s) && s.*Field);
  }
  lua_pushboolean(L, any);
  return 1;
}
// GetScriptBit(units, bit): whether any of the units with that toggle has it on
int l_GetScriptBitNow(lua_State* L) {
  std::vector<UserUnit*> list;
  ReadUnitList(L, 1, &list);
  int bit = static_cast<int>(luaL_checknumber(L, 2));
  bool any = false;
  for (UserUnit* u : list) {
    UnitStateView s;
    if (bit < 0 || bit >= 32 || !(u->view.toggleCaps & (1u << bit))) continue;
    any = any || (StateOf(L, u, &s) && (s.scriptBits >> bit & 1u));
  }
  lua_pushboolean(L, any);
  return 1;
}

// --- a factory's queue as the construction panel shows it ---
//
// SetCurrentFactoryForQueueDisplay(unit) names the factory and returns its build queue as
// {{id = blueprint, count = n}, ...}; while one is named, the game script hears of a change
// (gamemain.OnQueueChanged(queue), which the original calls by name, FA exe 0x836270);
// ClearCurrentFactoryForQueueDisplay() ends that. DecreaseBuildCountInQueue(index, count) and
// IncreaseBuildCountInQueue(index, count) change an entry (counted from 1).
// Any builder's, a factory's or a commander's alike (READ, the queue's making 0x835df0): the unit's own command queue
// (its slot 0x18, +0x3c8; not the factory's rally queue, +0x3cc), its BuildFactory, BuildMobile and Upgrade orders
// (0x8b4140: 7, 8, 0x1b) that name a blueprint; and only for a unit whose blueprint is in SHOWQUEUE (0x835e55: no
// queue at all otherwise; every commander, engineer and factory of the game has it).

void BuildQueue(lua_State* L, const UserUnit* factory, std::vector<CommandView>* out) {
  UnitStateView s;
  if (!factory || !InCategory(L, factory, "SHOWQUEUE") || !StateOf(L, factory, &s)) return;
  for (const CommandView& c : s.queue)
    if (c.type == static_cast<int>(CommandType::BuildFactory) || c.type == static_cast<int>(CommandType::BuildMobile) ||
        c.type == static_cast<int>(CommandType::Upgrade))
      if (!c.blueprint.empty()) out->push_back(c);
}
// The queue as the panel shows it: orders for the same thing that follow one another are ONE
// entry with their counts added up (two engineers, a tank, two engineers: three entries of 2, 1
// and 2), as the original makes its list (0x835f5a..0x835fe3, READ: an order whose blueprint id is the last entry's
// adds its count, 0x8b4220, to it and its id to the entry's ids; else a new entry), whatever the orders' types.
struct QueueStack {
  std::string blueprint;
  int count = 0;
  std::vector<CommandView> orders;  // first to last
};
std::vector<QueueStack> StacksOf(const std::vector<CommandView>& queue) {
  std::vector<QueueStack> stacks;
  for (const CommandView& c : queue) {
    if (stacks.empty() || stacks.back().blueprint != c.blueprint) {
      stacks.emplace_back();
      stacks.back().blueprint = c.blueprint;
    }
    stacks.back().count += c.count;
    stacks.back().orders.push_back(c);
  }
  return stacks;
}
void PushBuildQueue(lua_State* L, const std::vector<CommandView>& queue) {
  lua_newtable(L);
  int n = 0;
  for (const QueueStack& stack : StacksOf(queue)) {
    lua_newtable(L);
    lua_pushstring(L, "id");
    lua_pushstring(L, stack.blueprint.c_str());
    lua_rawset(L, -3);
    lua_pushstring(L, "count");
    lua_pushnumber(L, stack.count);
    lua_rawset(L, -3);
    lua_rawseti(L, -2, ++n);
  }
}
std::string QueueKey(const std::vector<CommandView>& queue) {
  std::string key;
  for (const QueueStack& stack : StacksOf(queue)) key += stack.blueprint + "*" + std::to_string(stack.count) + ",";
  return key;
}
// (An empty queue is nil, 0x836536 READ; OnQueueChanged gets a table, empty too, 0x836080.)
int l_SetCurrentFactoryForQueueDisplay(lua_State* L) {
  UnitStore& store = Store(L);
  UserUnit* u = ToUnit(L, 1);
  store.queueFactory = u ? u->view.id : 0xffffffffu;
  std::vector<CommandView> queue;
  BuildQueue(L, u, &queue);
  store.queueKey = QueueKey(queue);
  if (queue.empty()) lua_pushnil(L);
  else PushBuildQueue(L, queue);
  return 1;
}
int l_ClearCurrentFactoryForQueueDisplay(lua_State* L) {
  Store(L).queueFactory = 0xffffffffu;
  return 0;
}
bool InReplay(lua_State* L) {
  UserState* user = UserState::From(L);
  return user->economyCopied ? user->isReplayCopy : TheSim(L)->isReplay;
}
int ChangeBuildCount(lua_State* L, bool more) {
  if (!UserState::From(L)->HasSim() || InReplay(L)) return 0;  // (the watcher gives no orders: the message would go nowhere, and the changed count would stand)
  UnitStore& store = Store(L);
  auto it = store.units.find(store.queueFactory);
  if (it == store.units.end()) return 0;
  std::vector<CommandView> queue;
  BuildQueue(L, it->second.get(), &queue);
  int index = static_cast<int>(luaL_checknumber(L, 1)), count = static_cast<int>(luaL_optnumber(L, 2, 1));
  // (The index is the shown entry's: more goes onto its last order; less is taken from its last
  // order backwards, as many orders as it takes.)
  const std::vector<QueueStack> stacks = StacksOf(queue);
  if (index < 1 || index > static_cast<int>(stacks.size())) return 0;
  const QueueStack& stack = stacks[static_cast<size_t>(index - 1)];
  const uint64_t firstSync = FirstSyncOfWritten(UserState::From(L));
  if (more) {
    // (the entry's last order that is a factory's, 0x8368c8: the simulation adds to no other, 0x6f1650)
    for (size_t i = stack.orders.size(); i-- > 0 && count > 0;) {
      if (stack.orders[i].type != static_cast<int>(CommandType::BuildFactory)) continue;
      // Ours, an old fault of the original mended (2026-12-24): behind an upgrade a raised count was lost. The finished
      // upgrade takes the queue's orders over, and the old factory, which cannot build the later stage's units, strikes
      // each order off in its last beat: one taken off a count they share for every one of them. So there, and only for a
      // unit this factory cannot build as it is, the player's more are orders of one each, behind that order (as
      // IssueBlueprintCommand's are).
      UnitStateView s;
      if (!StateOf(L, it->second.get(), &s)) return 0;
      const uint32_t last = stack.orders[i].id;
      auto here = std::find_if(s.queue.begin(), s.queue.end(), [&](const CommandView& c) { return c.id == last; });
      const bool behindUpgrade = std::any_of(s.queue.begin(), here, [](const CommandView& c) { return c.type == static_cast<int>(CommandType::Upgrade); });
      const uint32_t next = here != s.queue.end() && here + 1 != s.queue.end() ? (here + 1)->id : 0xffffffffu;
      if (behindUpgrade && here != s.queue.end() && !CanBuildAsItIs(L, it->second.get(), stack.blueprint) && (next == 0xffffffffu || !(next & 0x80000000u))) {  // (0x8...: no player's order, none goes before it)
        StreamIssueData d;
        d.type = static_cast<int>(CommandType::BuildFactory);
        d.blueprint = stack.blueprint;
        d.insertBefore = static_cast<int32_t>(next);
        for (int n = 0; n < std::min(count, 1000); ++n) IssueToUnits(L, {it->second->view.id}, d, false);  // (a click adds 5 at most)
        break;
      }
      Writer(L).IncreaseCommandCount(stack.orders[i].id, count);
      store.countChanges.push_back({stack.orders[i].id, count, firstSync});
      break;
    }
    return 0;
  }
  for (size_t i = stack.orders.size(); i-- > 0 && count > 0;) {
    const int take = std::min(count, std::max(stack.orders[i].count, 1));
    Writer(L).DecreaseCommandCount(stack.orders[i].id, take);
    store.countChanges.push_back({stack.orders[i].id, -take, firstSync});
    count -= take;
  }
  return 0;
}
int l_IncreaseBuildCountInQueue(lua_State* L) { return ChangeBuildCount(L, true); }
int l_DecreaseBuildCountInQueue(lua_State* L) { return ChangeBuildCount(L, false); }

// RenderOverlayEconomy(on) (FA exe 0x847d30): the session's switch for the economy overlay (drawn
// by the world view, DrawEconomyOverlay).
int l_RenderOverlayEconomy(lua_State* L) {
  UserState::From(L)->economyOverlay = lua_toboolean(L, 1) != 0;
  return 0;
}

// DeleteCommand(id) (FA exe 0x843fa0): one less of the order with that id (FAF's command graph
// would pass it when a waypoint is dragged away; its call is commented out there), the same message
// as DecreaseBuildCountInQueue (15, a count of 1): at 0 the simulation takes the order from every
// unit that holds it. The original sends it only for an id its command manager knows (the orders it
// has seen; no check of whose they are, R: the simulation checks); here: an order in the queue of
// one of the player's units, as the last beat left it.
int l_DeleteCommand(lua_State* L) {
  const uint32_t id = static_cast<uint32_t>(static_cast<int64_t>(luaL_checknumber(L, 1)));
  if (!UserState::From(L)->HasSim() || InReplay(L)) return 0;
  const int focusArmy = FocusArmyNow(L);
  for (const auto& [unitId, u] : Store(L).units) {
    if (u->gone || u->view.dead || u->view.army != focusArmy + 1) continue;
    UnitStateView st;
    if (!StateOf(L, u.get(), &st)) continue;
    for (const std::vector<CommandView>* queue : {&st.queue, &st.factoryQueue})
      for (const CommandView& c : *queue)
        if (c.id == id) {
          Writer(L).DecreaseCommandCount(id, 1);
          Store(L).countChanges.push_back({id, -1, FirstSyncOfWritten(UserState::From(L))});  // (0x84408e)
          return 0;
        }
  }
  return 0;
}

// After a beat: tell the game script when the shown factory's queue is not what it was (the UI manager's beat,
// CUIManager::DoBeat 0x84d310 -> 0x836180, READ: the queue made again and compared with the last). When the unit is
// gone and its last queue was not empty, the script hears OnQueueChanged(nil) once (0x8362ec).
void ReportQueueChange(lua_State* L) {
  UnitStore& store = Store(L);
  if (store.queueFactory == 0xffffffffu || !UserState::From(L)->gameInterface) return;
  auto it = store.units.find(store.queueFactory);
  const bool gone = it == store.units.end();
  if (gone && store.queueKey.empty()) return;
  std::vector<CommandView> queue;
  if (!gone) BuildQueue(L, it->second.get(), &queue);
  std::string key = QueueKey(queue);
  if (key == store.queueKey) return;
  store.queueKey = key;
  int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/gamemain.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "OnQueueChanged");
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      if (gone) lua_pushnil(L);
      else PushBuildQueue(L, queue);
      if (lua_pcall(L, 1, 0, top + 1) != 0)
        Logf(LogLevel::Warning, "Error running '/lua/ui/game/gamemain.lua:OnQueueChanged': %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
    }
  }
  lua_settop(L, top);
}

}  // namespace

// READ (0x866a30): without a session the engine's "no session" line; without arguments the
// command's usage (0x866ad6: one text of several lines); a word with '+' it does not know, "Unknown
// modifier %s" (0x866c69), and on. (The original hands that %s the string object itself, copied
// onto the stack, 0x866c6e, so what it shows there is not the word; here the word.)
void SelectByCategoryCommand(lua_State* L, const std::string& arguments) {
  if (!UserState::From(L)->HasSim()) return ConsoleNoSession(L);
  if (arguments.find_first_not_of(" \t") == std::string::npos)
    return ConsolePrint(L,
                        "UI_SelectByCategory [+add] [+nearest] [+idle] [+goto] categoryExpression\n"
                        "Select a set of units with the following parameters....\n"
                        "+add : add to current selection\n"
                        "+nearest : select only nearest unit matching category\n"
                        "+idle : select only idle units\n"
                        "+inview: select only units in the current view\n"
                        "+goto: goto the unit if it's already selected\n"
                        "categoryExpression uses the format CAT1 CAT2, CAT3 CAT4 where a space means intersection and a comma means "
                        "union\n");
  bool add = false, nearest = false, idle = false, inView = false, goTo = false, noEngineers = false;
  std::string expr;  // the other words, a space after each: side by side they narrow the category
  size_t at = 0;
  while (at < arguments.size()) {
    size_t a = arguments.find_first_not_of(" \t", at);
    if (a == std::string::npos) break;
    size_t b = arguments.find_first_of(" \t", a);
    std::string word = arguments.substr(a, b == std::string::npos ? std::string::npos : b - a);
    at = b == std::string::npos ? arguments.size() : b;
    if (word[0] != '+') {
      expr += word + " ";
      continue;
    }
    std::string flag;
    for (char ch : word) flag.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    if (flag == "+add") add = true;
    else if (flag == "+nearest") nearest = true;
    else if (flag == "+idle") idle = true;
    else if (flag == "+inview") inView = true;
    else if (flag == "+goto") goTo = true;
    else if (flag == "+excludeengineers") noEngineers = true;
    else ConsolePrintf(L, "Unknown modifier %s", word.c_str());
  }
  if (expr.empty()) return;
  expr.pop_back();
  if (!SelectUnitsByCategory(L, expr.c_str(), add, inView, nearest, idle, goTo, noEngineers))
    Logf(LogLevel::Warning, "UI_SelectByCategory: invalid category expression: %s", expr.c_str());
}

void ExpandCurrentSelection(lua_State* L) {
  if (!UserState::From(L)->HasSim()) return ConsoleNoSession(L);  // (READ 0x866985: the engine's "no session" line)
  const int focusArmy = FocusArmyNow(L);
  UnitStore& store = Store(L);
  std::vector<UserUnit*> now = store.selection, asked;
  // (every unit of the map, in id order: READ 2026-12-31, 0x866083 is the call UI_SelectByCategory makes without +inview;
  // the camera it is handed is only asked for, 0x866044. The game's own text for the key says "in view".)
  for (auto& [id, u] : store.units) asked.push_back(u.get());
  std::sort(asked.begin(), asked.end(), [](const UserUnit* a, const UserUnit* b) { return a->view.id < b->view.id; });
  for (UserUnit* u : asked) {
    if (!IsSelectable(L, u) || u->view.army != focusArmy + 1) continue;  // (none being built or aboard: that call's test)
    if (InCategory(L, u, "WALL") || std::find(now.begin(), now.end(), u) != now.end()) continue;
    bool kind = false;
    for (UserUnit* s : store.selection) kind = kind || s->view.blueprint == u->view.blueprint;
    if (kind && !BeingUpgraded(L, nullptr, u)) now.push_back(u);
  }
  SetSelection(L, now);
}

// A unit kind's rank in a selection by box (the blueprints' General.SelectionPriority: 1 the
// fighting units, 3 engineers and commanders, 5 buildings; 1 where a blueprint says nothing).
int SelectionPriorityOf(lua_State* L, const UserUnit* u) {
  auto [it, fresh] = Store(L).selectionPriority.try_emplace(u->view.blueprint, 1);  // (asked every frame of a box's drag)
  if (!fresh) return it->second;
  int& priority = it->second;
  PushBlueprint(L, u->view.blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "General");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "SelectionPriority");
      lua_gettable(L, -2);
      if (lua_isnumber(L, -1)) priority = static_cast<int>(lua_tonumber(L, -1));
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return priority;
}

// The mesh's IconFadeInZoom (Display.Mesh, RMeshBlueprint +0x70; 130 without one, as the renderer's icons take it): the
// width of the view at the unit from which on the original shows its strategic icon.
static float IconFrom(lua_State* L, UnitStore& store, const std::string& blueprint) {
  auto [it, fresh] = store.iconFrom.try_emplace(blueprint, 130.0f);
  if (!fresh) return it->second;
  const int top = lua_gettop(L);
  PushBlueprint(L, blueprint);
  for (const char* key : {"Display", "Mesh", "IconFadeInZoom"}) {
    if (!lua_istable(L, -1)) break;
    lua_pushstring(L, key);
    lua_rawget(L, -2);
  }
  if (lua_isnumber(L, -1)) it->second = static_cast<float>(lua_tonumber(L, -1));
  lua_settop(L, top);
  return it->second;
}

// (The original, CWldSession::DrawEconomyOverlay 0x858d80: the focus army's units in the camera's
// view, E = (energyProduced - energyRequested) * 10 and M the same for mass, a unit left out when
// both are 0. Ours are a second already: produced and consumptionPerSecond, as GetEconData gives
// them. One far enough to be its icon is left out where they are drawn: EconomyMark::iconFrom.)
void EconomyMarks(lua_State* L, std::vector<EconomyMark>* out) {
  UserState* user = UserState::From(L);
  const int focus = user->economyCopied ? user->focusArmyCopy : -1;
  if (focus < 0) return;
  for (const auto& [id, u] : Store(L).units) {
    if (u->gone || u->view.dead || u->view.army != focus + 1) continue;
    UnitStateView st;
    if (!StateOf(L, u.get(), &st)) continue;
    const float energy = st.produced[0] - st.consumptionPerSecond[0], mass = st.produced[1] - st.consumptionPerSecond[1];
    if (energy == 0 && mass == 0) continue;
    out->push_back({{u->view.position[0], u->view.position[1], u->view.position[2]}, energy, mass,
                    IconFrom(L, static_cast<UnitStore&>(*user->units), u->view.blueprint)});
  }
}

bool UnitPlace(lua_State* L, uint32_t id, float position[3], float orientation[4]) {
  UnitStore& store = Store(L);
  auto it = store.units.find(id);
  if (it == store.units.end() || it->second->gone || it->second->view.dead) return false;
  for (int i = 0; i < 3; ++i) position[i] = it->second->view.position[i];
  for (int i = 0; i < 4; ++i) orientation[i] = it->second->view.orientation[i];
  return true;
}

void SelectUnitsById(lua_State* L, const std::vector<uint32_t>& ids, bool add) {
  UnitStore& store = Store(L);
  std::vector<UserUnit*> now;
  if (add) now = store.selection;
  for (uint32_t id : ids) {
    auto it = store.units.find(id);
    if (it == store.units.end() || !CanSelectUnit(L, it->second.get())) continue;
    if (std::find(now.begin(), now.end(), it->second.get()) == now.end()) now.push_back(it->second.get());
  }
  SetSelection(L, now);
}

namespace {
UserUnit* LiveUnit(lua_State* L, uint32_t id) {
  auto it = Store(L).units.find(id);
  return it == Store(L).units.end() || it->second->gone ? nullptr : it->second.get();
}
}  // namespace

// The mouse's selection, as the original's (FA exe; notes: the ui chat's scratchpad
// helper_selectable\findings.md).
// A click (CWldSession::ReleaseDrag 0x865920) on the unit under the mouse: one that may not be
// selected (or nothing) clears the selection, unless Shift or Ctrl is held (then nothing changes).
// Ctrl: the player's units of its kind across the whole map, finished and alive (no other test);
// with Shift as well, that kind leaves the selection if the unit is in it, else joins it. Shift:
// the unit joins the selection or leaves it. Else it alone is selected.
void ClickSelect(lua_State* L, uint32_t unit, bool shift, bool ctrl, bool alt) {
  if (!UserState::From(L)->HasSim()) return;
  const int focus = FocusArmyNow(L);
  UnitStore& store = Store(L);
  UserUnit* u = unit == 0xffffffffu ? nullptr : LiveUnit(L, unit);
  // (ui_DebugAltClick and Alt on another army's unit: the player looks through that army, ReleaseDrag's first step)
  if (alt && u && Looks().debugAltClick && u->view.army != focus + 1) {
    // (the simulation's queued request, taken at its next Sync: written without waiting for a running beat)
    if (Sim* sim = UserState::From(L)->config().liveSim) sim->RequestFocusArmy(u->view.army - 1);
    return;
  }
  if (!u || !CanSelectUnit(L, u)) {
    if (!shift && !ctrl) SetSelection(L, {});
    return;
  }
  std::vector<UserUnit*> now = store.selection;
  const bool selected = std::find(now.begin(), now.end(), u) != now.end();
  if (ctrl) {
    std::vector<UserUnit*> kind;
    for (auto& [id, o] : store.units)
      if (!o->gone && !o->view.dead && !o->view.beingBuilt && o->view.army == focus + 1 && o->view.blueprint == u->view.blueprint)
        kind.push_back(o.get());
    if (!shift) {
      SetSelection(L, kind);
    } else if (selected) {
      now.erase(std::remove_if(now.begin(), now.end(), [&](UserUnit* s) { return s->view.blueprint == u->view.blueprint; }), now.end());
      SetSelection(L, now);
    } else {
      for (UserUnit* k : kind)
        if (std::find(now.begin(), now.end(), k) == now.end()) now.push_back(k);
      SetSelection(L, now);
    }
    return;
  }
  if (shift) {
    if (selected) now.erase(std::find(now.begin(), now.end(), u));
    else now.push_back(u);
    SetSelection(L, now);
    return;
  }
  SetSelection(L, {u});
}

// A box (CWldSession::DragRelease 0x863870, its pruning 0x863e20): of the units in it, those that
// may be selected. With Shift they join the selection, or, when all of them are in it already,
// they leave it. Without: a building being upgraded is passed over, and of the rest only those of
// the best (lowest) General.SelectionPriority are the selection (FAF's patch 0x12914d1: a unit being
// built with LOWSELECTPRIO counts as 6); none: the selection is cleared.
static std::vector<UserUnit*> TakenByBox(lua_State* L, const std::vector<uint32_t>& ids, bool shift) {
  Sim* const sim = nullptr;  // (BeingUpgraded reads the views only)
  std::vector<UserUnit*> in;
  std::unordered_set<uint32_t> seen;
  for (uint32_t id : ids) {
    UserUnit* u = LiveUnit(L, id);
    if (u && seen.insert(id).second && CanSelectUnit(L, u)) in.push_back(u);
  }
  if (shift) return in;
  int best = 1 << 30;
  std::vector<std::pair<UserUnit*, int>> ranked;
  for (UserUnit* u : in) {
    if (BeingUpgraded(L, sim, u)) continue;
    int priority = std::max(1, SelectionPriorityOf(L, u));
    if (u->view.beingBuilt && InCategory(L, u, "LOWSELECTPRIO")) priority = 6;
    ranked.push_back({u, priority});
    best = std::min(best, priority);
  }
  std::vector<UserUnit*> chosen;
  for (const auto& [u, priority] : ranked)
    if (priority == best) chosen.push_back(u);
  return chosen;
}
void BoxTakes(lua_State* L, const std::vector<uint32_t>& ids, bool shift, std::vector<uint32_t>* out) {
  if (!UserState::From(L)->HasSim()) return;
  for (const UserUnit* u : TakenByBox(L, ids, shift)) out->push_back(u->view.id);
}
void BoxSelect(lua_State* L, const std::vector<uint32_t>& ids, bool shift) {
  if (!UserState::From(L)->HasSim()) return;
  const std::vector<UserUnit*> in = TakenByBox(L, ids, shift);
  std::vector<UserUnit*> now = Store(L).selection;
  if (shift) {
    bool all = true;
    for (UserUnit* u : in) all = all && std::find(now.begin(), now.end(), u) != now.end();
    if (all) {
      now.erase(std::remove_if(now.begin(), now.end(), [&](UserUnit* s) { return std::find(in.begin(), in.end(), s) != in.end(); }), now.end());
    } else {
      for (UserUnit* u : in)
        if (std::find(now.begin(), now.end(), u) == now.end()) now.push_back(u);
    }
    SetSelection(L, now);
    return;
  }
  SetSelection(L, in);
}

// A double click (HandleDoubleClickSelection 0x865e20) on one of the player's units: the units in
// view of its kind that may be selected, not a building being upgraded, join the selection. False
// when the unit is not the player's. (A wall too: the test for walls is taken out, FAF's patch.)
bool DoubleClickSelect(lua_State* L, uint32_t unit, const std::vector<uint32_t>& inView) {
  Sim* const sim = nullptr;  // (BeingUpgraded reads the views only)
  UserUnit* u = unit == 0xffffffffu ? nullptr : LiveUnit(L, unit);
  if (!UserState::From(L)->HasSim() || !u || u->view.army != FocusArmyNow(L) + 1) return false;
  std::vector<UserUnit*> now = Store(L).selection;
  for (uint32_t id : inView) {
    UserUnit* o = LiveUnit(L, id);
    if (!o || o->view.blueprint != u->view.blueprint || !CanSelectUnit(L, o) || BeingUpgraded(L, sim, o)) continue;
    if (std::find(now.begin(), now.end(), o) == now.end()) now.push_back(o);
  }
  SetSelection(L, now);
  return true;
}

// Which unit the mouse is over, of the one the picture finds under it (UpdateSelection 0x86f520):
// a unit on a transport or a factory (one being built on its pad) gives its place to that parent;
// a building being upgraded to the building that upgrades it; one inside a carrier is not there.
// 0xffffffff: none.
uint32_t HoverOf(lua_State* L, uint32_t picked) {
  UserUnit* u = picked == 0xffffffffu ? nullptr : LiveUnit(L, picked);
  if (!u) return picked;
  if (u->view.parent != 0xffffffffu) {
    if (UserUnit* parent = LiveUnit(L, u->view.parent)) {
      if (InCategory(L, parent, "CARRIER")) return 0xffffffffu;
      if (InCategory(L, parent, "TRANSPORTATION") || InCategory(L, parent, "FACTORY")) return parent->view.id;
    }
  }
  if (BeingUpgraded(L, nullptr, u)) return u->view.creator;  // (from the views: no wait for a running beat)
  return picked;
}

namespace {
// A number of the unit's blueprint (a top-level field), or `fallback`.
float BlueprintNumber(lua_State* L, const std::string& blueprint, const char* field, float fallback) {
  float value = fallback;
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, field);
    lua_rawget(L, -2);
    if (lua_isnumber(L, -1)) value = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return value;
}

// Whether the original would take this unit as one the mouse may point at (UpdateSelection 0x86f520, its test of
// each entity in the volume under the mouse, 0x86f7f3 .. 0x86fa7f): not one that is not SELECTABLE nor a
// FERRYBEACON and is UNTARGETABLE (a drone's guard dummy, ZXA0003, hangs on every FAF drone with the drone's own
// mesh: it must never take the drone's place); not one hanging on a CARRIER; not another army's unit that hangs on
// something (for an observer: any); not a dead one (0x86f7f3: byte +0x71, the copy at +0x50 of
// SSTIEntityVariableData+0x21, UnitView::dead). (Not built: the unit's flag +0x3e0 & 0x20 (0x86fa19), a word of
// the beat's sync for each unit (its entry +0x230, given to UserUnit::UpdateUnitData 0x8c0750 at 0x894b32) whose
// meaning is not read yet: its bits 8 and 0x10 hide a mobile unit / a structure (UpdateVisibility 0x8c09b0), and
// RenderStrategicIcons draws no icon for 0x20 either (0x85bb15); and the test that another army's unit is on the
// playable map, which the picture makes already.)
bool MayBePointedAt(lua_State* L, const UserUnit* u) {
  if (!u || u->gone || u->view.dead) return false;
  if (!InCategory(L, u, "SELECTABLE") && !InCategory(L, u, "FERRYBEACON") && InCategory(L, u, "UNTARGETABLE")) return false;
  if (u->view.parent != 0xffffffffu)
    if (UserUnit* parent = LiveUnit(L, u->view.parent); parent && InCategory(L, parent, "CARRIER")) return false;
  const int focus = FocusArmyNow(L);
  if ((focus < 0 || u->view.army != focus + 1) && u->view.attached) return false;
  return true;
}
// Whether the unit's box, as the screen shows it, comes within `tolerance` pixels of the point. The original tests
// the mesh's own box (its bottom part by SelectionYOffset or SelectionMeshUseTopAmount, scaled by
// SelectionMeshScaleX / Z; or the mesh's oriented boxes below the blueprint's UseOOBTestZoom) against the volume
// of the mouse's square, ui_SelectTolerance pixels each way (0x86f693, 0xf57a90). Here, without the mesh, the
// blueprint's collision box (SizeX / Y / Z about CollisionOffsetX / Y / Z), a quarter larger each way, its
// corners' bounds on the screen (INFERRED stand-in for the mesh's box). True when it cannot be told (no size, a
// corner behind the camera).
bool BoxNearPoint(lua_State* L, const UserUnit* u, float sx, float sy, float tolerance, const PointProjector& project) {
  const std::string& bp = u->view.blueprint;
  const float hx = BlueprintNumber(L, bp, "SizeX", 0) * 0.5f * 1.25f, hz = BlueprintNumber(L, bp, "SizeZ", 0) * 0.5f * 1.25f;
  const float sy3 = BlueprintNumber(L, bp, "SizeY", 0) * 1.25f;
  if (hx <= 0 && hz <= 0) return true;
  const float ox = BlueprintNumber(L, bp, "CollisionOffsetX", 0), oz = BlueprintNumber(L, bp, "CollisionOffsetZ", 0);
  const float oy = BlueprintNumber(L, bp, "CollisionOffsetY", 0);
  const float* q = u->view.orientation;  // x, y, z, w
  auto rotate = [q](const float v[3], float out[3]) {  // v' = v + 2w (q x v) + 2 q x (q x v)
    const float cx = q[1] * v[2] - q[2] * v[1], cy = q[2] * v[0] - q[0] * v[2], cz = q[0] * v[1] - q[1] * v[0];
    const float dx = q[1] * cz - q[2] * cy, dy = q[2] * cx - q[0] * cz, dz = q[0] * cy - q[1] * cx;
    out[0] = v[0] + 2 * (q[3] * cx + dx), out[1] = v[1] + 2 * (q[3] * cy + dy), out[2] = v[2] + 2 * (q[3] * cz + dz);
  };
  float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
  for (int c = 0; c < 8; ++c) {
    const float local[3] = {ox + ((c & 1) ? hx : -hx), oy + ((c & 2) ? sy3 : 0.0f), oz + ((c & 4) ? hz : -hz)};
    float turned[3], at[3], px, py;
    rotate(local, turned);
    for (int i = 0; i < 3; ++i) at[i] = u->view.position[i] + turned[i];
    if (!project(at, &px, &py)) return true;
    x0 = std::min(x0, px), y0 = std::min(y0, py), x1 = std::max(x1, px), y1 = std::max(y1, py);
  }
  return sx >= x0 - tolerance && sx <= x1 + tolerance && sy >= y0 - tolerance && sy <= y1 + tolerance;
}
}  // namespace

// The held formation (READ 2026-12-24: CFormation::ChooseFormation 0x8384c0 at the press, Finalize 0x8382a0 then, with
// each turn and with the next formation; RenderMeshPreviews 0x8599d0 draws the places).
// Its facing until the pointer turns it, worked out once, at the press, and sent as it is (+0x48, 0x838713..0x838735):
// from the units' middle (0x838583; with Shift the place of each one's last order, where it has one: its own queue's, a
// factory's too, 0x838552) to the place, for an attack to the unit attacked.
float HeldFormationHeading(lua_State* L, const float at[3], uint32_t attacked, bool after) {
  UnitStore& store = Store(L);
  store.heldForm = {};  // (a new press: nothing kept from the one before)
  float middle[2] = {0, 0}, to[2] = {at[0], at[2]};
  int n = 0;
  for (UserUnit* u : store.selection) {
    if (u->gone) continue;
    float from[2] = {u->view.position[0], u->view.position[2]};
    if (UnitStateView st; after && StateOf(L, u, &st) && !st.queue.empty() && st.queue.back().hasPosition)
      from[0] = st.queue.back().position[0], from[1] = st.queue.back().position[2];
    middle[0] += from[0], middle[1] += from[1], ++n;
  }
  if (!n) return NAN;
  if (auto it = store.units.find(attacked); attacked != 0xffffffffu && it != store.units.end())
    to[0] = it->second->view.position[0], to[1] = it->second->view.position[2];
  return std::atan2(to[0] - middle[0] / static_cast<float>(n), to[1] - middle[1] / static_cast<float>(n));
}
// The whole selection says which kind of formation it is (0x8381e0); a place in it have those that live, stand
// finished, hang on nothing and can move (0x83834f..0x838369). One unit alone stands at the place itself.
// Each stands at the higher of ground and water, raised by its blueprint's Physics.Elevation and SizeY (0x859b6c).
void HeldFormationForWorld(lua_State* L, const float at[3], float heading, std::vector<WorldGhost>* out) {
  UserState* user = UserState::From(L);
  UnitStore& store = Store(L);
  UnitStore::HeldForm& kept = store.heldForm;
  const auto Stands = [L](const UserUnit* u) { return !u->view.dead && !u->view.beingBuilt && !u->view.attached && Moves(L, u); };
  std::vector<uint32_t> ids;  // (the order's units; one with no place in it with its id's top bit, so that a change is seen)
  std::vector<UserUnit*> units;
  for (UserUnit* u : store.selection) {
    if (u->gone) continue;
    units.push_back(u);
    ids.push_back(Stands(u) ? u->view.id : u->view.id | 0x80000000u);
  }
  if (std::isnan(heading)) return;
  const bool same = kept.at[0] == at[0] && kept.at[1] == at[2] && kept.index == store.formIndex && kept.heading == heading &&
                    kept.ids == ids;
  if (!same) {
    kept.at[0] = at[0], kept.at[1] = at[2], kept.index = store.formIndex, kept.heading = heading;
    kept.ids = ids;
    kept.ghosts.clear();
    SimBlueprints* bps = SimBlueprints::From(L);
    std::vector<FormationUnit> in;
    std::map<std::string, std::pair<int, int>> prints;  // (a kind's footprint asked of the script's blueprint once)
    for (UserUnit* u : units) {
      const UnitView& v = u->view;
      FormationUnit f;
      f.id = v.id;
      f.at.x = v.position[0], f.at.y = v.position[1], f.at.z = v.position[2];
      f.facing.x = v.orientation[0], f.facing.y = v.orientation[1], f.facing.z = v.orientation[2], f.facing.w = v.orientation[3];
      f.blueprint = BlueprintOf(bps, u);
      f.air = MotionTypeOf(L, v.blueprint) == 2;
      f.stands = Stands(u);
      auto [print, fresh] = prints.try_emplace(v.blueprint, f.footprintX, f.footprintZ);
      if (fresh) FootprintOf(L, v.blueprint, &print->second.first, &print->second.second);
      f.footprintX = print->second.first, f.footprintZ = print->second.second;
      if (f.blueprint) in.push_back(f);
    }
    Quat facing;
    facing.x = 0, facing.y = std::sin(heading * 0.5f), facing.z = 0, facing.w = std::cos(heading * 0.5f);
    std::vector<FormationPlace> places;
    const int top = lua_gettop(L);
    if (in.size() == 1 && in[0].stands) places.push_back({in[0].id, at[0], at[2]});
    if (in.size() > 1) FormationPlaces(L, in, [](lua_State* l, uint32_t id) {
      auto it = Store(l).units.find(id);
      if (it != Store(l).units.end() && !it->second->gone) PushObject(l, it->second.get());
      else lua_pushnil(l);
    }, store.formIndex, at[0], at[2], facing, 1.0f, &places);
    lua_settop(L, top);
    const auto& height = user->config().groundHeight;
    for (const FormationPlace& p : places) {
      auto it = store.units.find(p.id);
      if (it == store.units.end()) continue;
      const std::string& blueprint = it->second->view.blueprint;
      WorldGhost g;
      g.blueprint = blueprint;
      float y = height ? height(p.x, p.z) : 0.0f;
      if (user->hasWaterCopy) y = std::max(y, user->waterElevationCopy);
      g.position[0] = p.x, g.position[2] = p.z;
      g.position[1] = y + PhysicsElevation(L, blueprint) + BlueprintNumber(L, blueprint, "SizeY", 0);
      g.heading = heading;
      g.formation = true;
      g.unit = p.id;
      kept.ghosts.push_back(g);
    }
  }
  out->insert(out->end(), kept.ghosts.begin(), kept.ghosts.end());
}

// The unit the mouse points at, as the original chooses it (CWldSession::UpdateSelection 0x86f520, read
// 2026-11-03): of the units in the volume under the mouse's square (ui_SelectTolerance pixels each way) that may be
// pointed at (MayBePointedAt) and whose box meets that volume, the one whose place shows NEAREST THE MOUSE on the
// screen (0x86fc99: the squared distance of its projected position; a unit before anything else). On the main view
// `nearby` is the renderer's WorldPicture::UnitsAt (render request 43, 2026-11-04: the meshes' selection boxes against
// the mouse's square, as 0x86fb3f) and `picked` none; on another view of the split screen `picked` is the picture's
// own answer, kept only when our box (the blueprint's, INFERRED) comes near the point, and `nearby` the units whose
// middle the picture finds within the square (taken as met: INFERRED). Before 2026-11-03 the picture's answer was taken as it came: a naval
// factory's sphere (its model goes deep under the water) took clicks far beside it, and the guard dummy on each
// drone (bigger than the drone, unselectable) took the clicks on drones, so that no drone could be clicked and a
// support commander's drone took the brackets meant for him. Then HoverOf as before. 0xffffffff: none.
uint32_t PointedUnit(lua_State* L, uint32_t picked, const std::vector<uint32_t>& nearby, float sx, float sy, float tolerance,
                     const PointProjector& project) {
  uint32_t best = 0xffffffffu;
  float bestDistance = std::numeric_limits<float>::max();
  auto consider = [&](uint32_t id, bool boxTest) {
    UserUnit* u = id == 0xffffffffu ? nullptr : LiveUnit(L, id);
    if (!MayBePointedAt(L, u)) return;
    if (boxTest && !BoxNearPoint(L, u, sx, sy, tolerance, project)) return;
    float px, py;
    if (!project(u->view.position, &px, &py)) return;
    const float d = (px - sx) * (px - sx) + (py - sy) * (py - sy);
    if (d < bestDistance) best = id, bestDistance = d;
  };
  for (uint32_t id : nearby) consider(id, false);
  if (std::find(nearby.begin(), nearby.end(), picked) == nearby.end()) consider(picked, true);
  return best;
}

void BuildSpacingOf(lua_State* L, const std::string& blueprint, float* alongX, float* alongZ) {
  float size[2] = {1, 1};
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    const char* tables[2] = {"Footprint", "Physics"};
    const char* fields[2][2] = {{"SizeX", "SizeZ"}, {"SkirtSizeX", "SkirtSizeZ"}};
    for (int t = 0; t < 2; ++t) {
      lua_getfield(L, -1, tables[t]);
      for (int i = 0; i < 2 && lua_istable(L, -1); ++i) {
        lua_getfield(L, -1, fields[t][i]);
        if (lua_isnumber(L, -1)) size[i] = std::max(size[i], static_cast<float>(lua_tonumber(L, -1)));
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  *alongX = size[0], *alongZ = size[1];
}

void FootprintOf(lua_State* L, const std::string& blueprint, float* sizeX, float* sizeZ) {
  float* out[2] = {sizeX, sizeZ};
  const char* fields[2] = {"SizeX", "SizeZ"};
  *sizeX = *sizeZ = 1;
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_getfield(L, -1, "Footprint");
    for (int i = 0; i < 2; ++i) {
      for (int from : {-1, -2}) {  // (the Footprint table, then the blueprint)
        if (!lua_istable(L, from)) continue;
        lua_getfield(L, from, fields[i]);
        const float size = lua_isnumber(L, -1) ? std::ceil(static_cast<float>(lua_tonumber(L, -1))) : 0.0f;
        lua_pop(L, 1);
        if (size < 1) continue;
        *out[i] = size;
        break;
      }
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
}

const BuildTemplate* ActiveBuildTemplate(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) return nullptr;
  const BuildTemplate& t = static_cast<UnitStore&>(*user->units).buildTemplate;
  return t.buildings.empty() ? nullptr : &t;
}

namespace {
// GenerateBuildTemplateFromSelection(): the selected buildings become the active template (FA
// exe CWldSession::GenerateBuildTemplates 0x896aa0). As read there: the selected units that
// count are gathered (two tests on each, taken here as "not mobile" and "not being built":
// INFERRED which the two virtual calls at +0x30 and +0x28 are; with none that counts nothing
// changes); each gives its place, a number and its blueprint; they are sorted by the number,
// the size of the whole is the box round every building's skirt, and every place is then taken
// relative to the first building's. The number (unit + 0x19c) is not identified; FAF's notes
// call it the build order: the entity id stands in for it (INFERRED).
int l_GenerateBuildTemplateFromSelection(lua_State* L) {
  UnitStore& store = Store(L);
  std::vector<const UserUnit*> from;
  for (const UserUnit* u : store.selection)
    if (!u->gone && !u->view.dead && !u->view.beingBuilt && InCategory(L, u, "STRUCTURE")) from.push_back(u);
  if (from.empty()) return 0;
  std::sort(from.begin(), from.end(), [](const UserUnit* a, const UserUnit* b) { return a->view.id < b->view.id; });
  BuildTemplate t;
  float lo[2] = {10000, 10000}, hi[2] = {-10000, -10000};
  for (const UserUnit* u : from) {
    BuildTemplate::Building b;
    b.blueprint = u->view.blueprint;
    b.order = static_cast<int>(u->view.id & 0xfffffu);
    b.x = u->view.position[0] - from[0]->view.position[0];
    b.z = u->view.position[2] - from[0]->view.position[2];
    t.buildings.push_back(b);
    float w = 1, h = 1;
    BuildSpacingOf(L, b.blueprint, &w, &h);
    lo[0] = std::min(lo[0], u->view.position[0] - w * 0.5f), hi[0] = std::max(hi[0], u->view.position[0] + w * 0.5f);
    lo[1] = std::min(lo[1], u->view.position[2] - h * 0.5f), hi[1] = std::max(hi[1], u->view.position[2] + h * 0.5f);
  }
  t.width = hi[0] - lo[0], t.height = hi[1] - lo[1];
  store.buildTemplate = std::move(t);
  return 0;
}
// GetActiveBuildTemplate() -> {width, height, {blueprint, order, x, z}, ...}, an empty table
// when there is none (0x8472f0).
int l_GetActiveBuildTemplate(lua_State* L) {
  const BuildTemplate& t = Store(L).buildTemplate;
  lua_newtable(L);
  if (t.buildings.empty()) return 1;
  lua_pushnumber(L, t.width);
  lua_rawseti(L, -2, 1);
  lua_pushnumber(L, t.height);
  lua_rawseti(L, -2, 2);
  int at = 3;
  for (const BuildTemplate::Building& b : t.buildings) {
    lua_newtable(L);
    lua_pushstring(L, b.blueprint.c_str());
    lua_rawseti(L, -2, 1);
    lua_pushnumber(L, b.order);
    lua_rawseti(L, -2, 2);
    lua_pushnumber(L, b.x);
    lua_rawseti(L, -2, 3);
    lua_pushnumber(L, b.z);
    lua_rawseti(L, -2, 4);
    lua_rawseti(L, -2, at++);
  }
  return 1;
}
// SetActiveBuildTemplate(template): the same table back (0x8475e0); the script starts the
// build mode itself, with the first building's name.
int l_SetActiveBuildTemplate(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  BuildTemplate t;
  lua_rawgeti(L, 1, 1);
  t.width = static_cast<float>(lua_tonumber(L, -1));
  lua_rawgeti(L, 1, 2);
  t.height = static_cast<float>(lua_tonumber(L, -1));
  lua_pop(L, 2);
  const int entries = luaL_getn(L, 1);
  for (int at = 3; at <= entries; ++at) {
    lua_rawgeti(L, 1, at);
    if (!lua_istable(L, -1) || luaL_getn(L, -1) < 4) {
      Logf(LogLevel::Warning, "Template info error!");
      lua_pop(L, 1);
      continue;
    }
    BuildTemplate::Building b;
    lua_rawgeti(L, -1, 1);
    if (lua_isstring(L, -1)) b.blueprint = lua_tostring(L, -1);
    lua_rawgeti(L, -2, 2);
    b.order = static_cast<int>(lua_tonumber(L, -1));
    lua_rawgeti(L, -3, 3);
    b.x = static_cast<float>(lua_tonumber(L, -1));
    lua_rawgeti(L, -4, 4);
    b.z = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 5);
    if (!b.blueprint.empty()) t.buildings.push_back(b);
  }
  if (!t.buildings.empty()) Store(L).buildTemplate = std::move(t);  // (an empty one keeps the old)
  return 0;
}
int l_ClearBuildTemplates(lua_State* L) {
  Store(L).buildTemplate = BuildTemplate();
  return 0;
}
// AddToSessionExtraSelectList(unit), RemoveFromSessionExtraSelectList(unit),
// ClearSessionExtraSelectList(): units that show as selected without being in the selection
// (the construction panel's buttons for the units attached to the selected one; the session's
// list at 0x896780 / 0x896830 / 0x896870). Here they get the selection's mark in the world.
int l_AddToSessionExtraSelectList(lua_State* L) {
  UnitStore& store = Store(L);
  if (const UserUnit* u = ToUnit(L, 1))
    if (std::find(store.extraSelect.begin(), store.extraSelect.end(), u->view.id) == store.extraSelect.end()) store.extraSelect.push_back(u->view.id);
  return 0;
}
int l_RemoveFromSessionExtraSelectList(lua_State* L) {
  UnitStore& store = Store(L);
  if (const UserUnit* u = ToUnit(L, 1))
    store.extraSelect.erase(std::remove(store.extraSelect.begin(), store.extraSelect.end(), u->view.id), store.extraSelect.end());
  return 0;
}
int l_ClearSessionExtraSelectList(lua_State* L) {
  Store(L).extraSelect.clear();
  return 0;
}
}  // namespace

// The outlines round building sites while a building is being placed: the original's DrawAllUnitSkirts (FA exe
// 0x85ad80, READ 2026-10-27; the world view's drawing calls it in a build mode, 0x853e9a). It walks the session's
// command table (session+0x3fc, the CommandManager: its map +0xcb4, nodes from +0xcb8, each node's +0x10 the command)
// and draws, for each command whose type is 8 (BuildMobile, 0x8b4140), the skirt of the command's blueprint (its
// +0x20, 0x555040) at its target's place (0x8b4080 -> 0x8bed50) in 0xc00080ff (Moho::DrawUnitSkirt 0x85abd0:
// RUnitBlueprint::GetSkirtRect round the place). Standing buildings get none: only build orders, begun or not.
// Which commands the table holds (READ the same day): the simulation publishes a command (CCommandDb::PublishSyncData
// 0x6e0f50 -> CUnitCommand::RefreshPublishedCommandEvent 0x6e8dc0) only while one of its units is visible to the
// focus army in the entity sense (the entity's +0x110), and a Unit's is set only for the focus army's own units, or
// for every unit without a focus army (Unit::UpdateVisibility 0x6abc30); every other army's units reach the interface
// as recon blips, whose unit data never carries a queue. So: the focus army's build orders (an observer's: every
// army's), never an ally's or an enemy's. (Ours before drew the outline round every standing building of any army,
// fog or not: Chris, 2026-10-25, "the outline (blue construction box) of what enemies are building is visible".)
// The order's units walked here are the interface's units with orders; at most 600 sites (ours, for the cost).
void BuildOrderSitesForWorld(lua_State* L, std::vector<WorldGhost>* out) {
  UserState* user = UserState::From(L);
  if (!user->HasSim() || !user->units) return;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  const int focus = FocusArmyNow(L) + 1;
  std::set<uint32_t> seen;
  for (auto& entry : store.units) {
    const UserUnit* u = entry.second.get();
    if (u->gone || u->view.dead || (focus >= 1 && u->view.army != focus) || u->view.queueLength == 0) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    for (const CommandView& c : s.queue) {
      if (static_cast<CommandType>(c.type) != CommandType::BuildMobile || c.blueprint.empty() || !c.hasPosition) continue;
      if (!seen.insert(c.id).second || out->size() >= 600) continue;
      WorldGhost g;
      g.blueprint = c.blueprint;
      for (int i = 0; i < 3; ++i) g.position[i] = c.position[i];
      out->push_back(g);
    }
  }
}

// The standing buildings outlined while a building is being placed: the original's build preview pass (FA exe 0x854b70,
// READ 2026-11-04) walks the camera's units in the view (CameraImpl vt+0xa4, 0x7a7910), which CacheCameraFrustumUnits
// (0x7a75a0) fills with the focus army's only (the entity's army +0x120 against session+0x488: none without a focus
// army), and leaves out the dead (IUnit +0x28), the destroy-queued (+0x2c, not in our UnitView) and every unit that
// moves (RUnitBlueprint::IsMobile 0x51e460: its MotionType, bp+0x290, not None); one being built is kept.
void StandingSitesForWorld(lua_State* L, const std::vector<uint32_t>& ids, std::vector<StandingSite>* out) {
  UserState* user = UserState::From(L);
  if (!user->HasSim() || !user->units) return;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  const int focus = FocusArmyNow(L) + 1;
  if (focus < 1) return;
  for (uint32_t id : ids) {
    auto it = store.units.find(id);
    if (it == store.units.end()) continue;
    const UserUnit* u = it->second.get();
    if (u->gone || u->view.dead || u->view.army != focus || MotionTypeOf(L, u->view.blueprint) != 0) continue;
    StandingSite s;
    s.site.blueprint = u->view.blueprint;
    for (int i = 0; i < 3; ++i) s.site.position[i] = u->view.position[i];
    s.unit = id;
    s.iconFrom = IconFrom(L, store, u->view.blueprint);
    out->push_back(s);
  }
}

// UserUnit::DoOnDetectAdjacencyBonusFor (FA exe 0x83eec0, READ): import("/lua/ui/game/gamemain.lua")
// .OnDetectAdjacencyBonus(the unit's object, the blueprint's table), its answer as a boolean; an error is logged as the
// original logs it, and answers no.
bool AdjacencyBonus(lua_State* L, uint32_t unit, const std::string& blueprint) {
  const int top = lua_gettop(L);
  bool yes = false;
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/gamemain.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "OnDetectAdjacencyBonus");
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      PushUnitById(L, unit);
      PushBlueprint(L, blueprint);
      if (lua_pcall(L, 2, 1, top + 1) == 0) yes = lua_toboolean(L, -1) != 0;
      else Logf(LogLevel::Warning, "Error running '/lua/ui/game/gamemain.lua:OnDetectAdjacencyBonus': %s",
                lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
    }
  }
  lua_settop(L, top);
  return yes;
}

// A building's site against the buildings ordered and not begun. The simulation refuses a site
// that meets a standing building's ground (skirt against skirt); what is only ordered it does
// not know as ground taken, so two buildings could be ordered into one another (Chris,
// 2026-10-13: two queued power generators half over each other). The original's preview is
// red there. INFERRED where the original tests it (its interface, by the build orders it
// shows); the rectangles are those of the guide (BuildSpacingOf), edges may touch.
bool SiteMeetsOrdered(lua_State* L, const std::string& blueprint, const float position[3], bool adding) {
  UserState* user = UserState::From(L);
  if (!user->HasSim() || !user->units) return false;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  float w = 1, h = 1;
  BuildSpacingOf(L, blueprint, &w, &h);
  auto meets = [&](const WorldGhost& g) {
    float gw = 1, gh = 1;
    BuildSpacingOf(L, g.blueprint, &gw, &gh);
    return std::fabs(g.position[0] - position[0]) < (w + gw) * 0.5f - 0.01f && std::fabs(g.position[2] - position[2]) < (h + gh) * 0.5f - 0.01f;
  };
  for (size_t i = 0; i < store.ordered.size(); ++i) {
    if (!adding && i < store.orderedBy.size()) {  // (a selected unit's own queue goes with the new order)
      bool own = false;
      for (const UserUnit* u : store.selection) own = own || u->view.id == store.orderedBy[i];
      if (own) continue;
    }
    if (meets(store.ordered[i])) return true;
  }
  const uint32_t now = TickNow(L);  // (as the sent sites' ticks: IssueOrder)
  store.sent.erase(std::remove_if(store.sent.begin(), store.sent.end(), [&](const UnitStore::SentSite& e) { return now - e.tick > 5; }),
                   store.sent.end());
  for (const UnitStore::SentSite& e : store.sent)
    if (meets(e.site)) return true;
  return false;
}

void SelectionForWorld(lua_State* L, std::vector<uint32_t>* ids, std::vector<WorldGhost>* ghosts, bool queueShown,
                       std::vector<WorldGhost>* queued) {
  Sim* sim = TheSim(L);
  UserState* user = UserState::From(L);
  if (!sim || !user->units) return;
  UnitStore& store = static_cast<UnitStore&>(*user->units);
  int shown = 0;
  for (uint32_t id : store.extraSelect) {  // (shown as selected, not selected)
    auto it = store.units.find(id);
    if (it != store.units.end() && !it->second->gone && !it->second->view.dead) ids->push_back(id);
  }
  // (The lines of the orders and their marks: OrderLinesForWorld, the original's command graph.)
  for (UserUnit* u : store.selection) {
    if (u->gone || u->view.dead) continue;
    ids->push_back(u->view.id);
    if (!queued || !queueShown || u->view.army != sim->focusArmy + 1) continue;
    if ((u->view.queueLength == 0 && !QueueChangesFor(L, u->view.id)) || ++shown > 60) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;  // ([placeflash] the interface's copy of the queue, as below)
    for (const CommandView& c : s.queue) {
      if (!c.hasPosition) continue;
      if (static_cast<CommandType>(c.type) == CommandType::BuildMobile && !c.blueprint.empty() && queued->size() < 400) {
        WorldGhost site;
        site.blueprint = c.blueprint;
        for (int i = 0; i < 3; ++i) site.position[i] = c.position[i];
        queued->push_back(site);
      }
    }
  }
  // A building ordered and not begun shows where it will stand, whether its builder is selected
  // or not (Chris, 2026-10-13: as the original game shows them; the original's own rule is not
  // read). The one being built is there itself: the first order of a unit that has something it
  // works on. Worked out once a beat, over all of the player's units that have orders, and again when an order is
  // given or taken out (NoteIssued, the removals).
  // [placeflash] From the interface's copy of each queue (StateOf: the simulation's as last synced with the orders sent
  // since applied), as the original's copy takes an order at once (ISSUE_Command 0x8b0577, see UnitStore::queueChanges):
  // a building placed without Shift has its ghost from the click's frame, not from the next beat's sync (the cursor's
  // ghost there is gone with the build mode; ours showed nothing there for up to a beat). An order the simulation has
  // not seen yet is never begun, whatever the unit works on now.
  if (!ghosts) return;
  if (store.orderedTick != sim->tick()) {
    store.orderedTick = sim->tick();
    store.ordered.clear();
    store.orderedBy.clear();
    for (auto& entry : store.units) {
      const UserUnit* u = entry.second.get();
      if (u->gone || u->view.dead || u->view.army != sim->focusArmy + 1) continue;
      if (u->view.queueLength == 0 && !QueueChangesFor(L, u->view.id)) continue;
      UnitStateView s;
      if (!StateOf(L, u, &s)) continue;
      bool first = true;
      for (const CommandView& c : s.queue) {
        if (!c.hasPosition) continue;
        bool synced = false;  // (in the simulation's queue as last synced: StateOf keeps that copy)
        for (const CommandView& o : u->stateCopy.queue) synced = synced || o.id == c.id;
        const bool begun = first && s.focus != 0xffffffffu && synced;
        first = false;
        if (static_cast<CommandType>(c.type) != CommandType::BuildMobile || c.blueprint.empty() || begun || store.ordered.size() >= 400) continue;
        bool there = false;
        for (const WorldGhost& g : store.ordered) there = there || (g.blueprint == c.blueprint && g.position[0] == c.position[0] && g.position[2] == c.position[2]);
        if (there) continue;
        WorldGhost g;
        g.blueprint = c.blueprint;
        for (int i = 0; i < 3; ++i) g.position[i] = c.position[i];
        store.ordered.push_back(g);
        store.orderedBy.push_back(u->view.id);
      }
    }
  }
  ghosts->insert(ghosts->end(), store.ordered.begin(), store.ordered.end());
}

// --- the order lines while Shift is held: the original's command graph ---
//
// Read from the FA exe by a helper of the ui chat (2026-10-17; UICommandGraph.cpp): the graph exists
// while Shift (key 306) is held (GetCommandGraph(true) 0x895eb0, made by 0x824810, which reads the
// two tables, LoadGraphParams), and is worked out again when marked (0x828fb0 -> 0x826740, 0x826ba0).
// It holds the orders of EVERY unit the session knows (its entity table session+0x50, mask 0x100),
// not only the selection's; no army is tested in the graph's code (the session's units with orders
// are the focus army's: see BuildOrderGraph). For each unit not INSIGNIFICANTUNIT (0x8267ca) its
// queue is walked (0x826140), and a non-MOBILE FACTORY's second
// queue too (vtbl+0x20: the factory's rally orders, the queue its products are given):
// - a unit being upgraded (unit state 0x25, BeingUpgraded) is left out (0x8261a6);
// - the start node of the queue's first command (one per first command, graph+0xd58) gathers the
//   units' places: it stands at their middle (a group's order: one leg from the group's centre);
// - each command not of the kinds never drawn (NeverDrawn) gets its node (one per command, shared by
//   its units, graph+0xd30, at its target's place), and a leg from the node before (0x826960): legs
//   between the same two nodes are one, counting its units (n; its width CalculateWaypointLineWidth(n)
//   of the game's Lua, 0x826ad6);
// - the first Guard, Patrol, FormPatrol, or Attack / FormAttack on a place on the ground (its target's
//   type 2, 0x826484), is where the queue loops back to: a leg from the last node to it (0x826501).
// Each node's tangent is the sum of its legs' directions in and out, each counting min(n,
// ui_CommandGraphMaxNodeUnits), made unit length; its size sqrt(max(in, out)) of those counts (0x8275b0).
// When drawn, each leg's state (0x828bec): highlighted when the last queue walked along it is the unit
// under the mouse's or shares a command with it (the leg's byte +0x18), else the state of the node it
// leads to (0x8281e0): highlighted when the unit under the mouse carries that node's command or the
// waypoint under the mouse is it (OrderGraph::hovered, see "a waypoint under the mouse" below), selected
// when any unit carrying it is selected (session+0x4a0), else normal. The leg is drawn as the command it leads to
// says (its record: texture, colours by state, uvAspect, animRate); a node's mark (0x8282b0) by its
// own command's record and state: its waypoint texture in the state's colour, at the node's size
// times the state's scale; without a texture none, but a highlighted node a solid ff30f030 square.
// Where the original's order is not this (its legs go by texture, 0x829190): the legs are handed
// highlighted first, then selected, then the rest (the first leg handed keeps a pixel where legs
// cross, the original's stencil; the renderer's answer to request 30).
// The time left at each node (the ETA texts, 0x828610): WorkOutEtas, drawn by the world view.
// Left out: the glow pass (only the bloom's mask). The path preview (ui_DrawPathPreview, never on in the
// original; ours an option): WorkOutPathPreview. (Dragging a node: further down.)
namespace {

// The kinds of orders the graph never draws (0x82632e: 1 << type against 0x2_d80000ea): Stop, Dive,
// BuildSiloTactical, BuildSiloNuke, BuildFactory, Upgrade, Script, KillSelf, DestroySelf, Pause. (So an
// attack-move, a Script order and an AggressiveMove, draws the AggressiveMove's leg alone.)
bool NeverDrawn(int type) { return type >= 0 && type < 64 && ((0x2d80000eaull >> type) & 1) != 0; }

// Where a queue loops back to (0x82646e, the jump table 0x826530 by type - 10).
bool StartsLoop(const CommandView& c) {
  switch (static_cast<CommandType>(c.type)) {
    case CommandType::Guard:
    case CommandType::Patrol:
    case CommandType::FormPatrol:
      return true;
    case CommandType::Attack:
    case CommandType::FormAttack:  // (on a place on the ground: no entity, a place)
      return c.entity == 0xffffffffu && c.hasPosition;
    default:
      return false;
  }
}

// The place a command's node stands at (0x81cfd0 -> 0x8bed50): its target entity's place (the
// entity's +0x84: as of the last beat; the node follows it, 0x828fb0), else the place on the ground
// it names. An order without a target has the original's "no place" (0x10a99a4); INFERRED drawn
// nowhere: such an order gets no node here. A target unit the player's army knows nothing of now
// stands where the order put it.
bool CommandPlace(lua_State* L, UnitStore& store, const CommandView& c, float out[3]) {
  if (c.entity != 0xffffffffu) {
    auto it = store.units.find(c.entity);
    if (it != store.units.end() && !it->second->gone && !it->second->view.dead && ReconBitsOf(L, it->second.get()) != 0) {
      for (int i = 0; i < 3; ++i) out[i] = it->second->view.position[i];
      return true;
    }
  }
  if (!c.hasPosition) return false;
  for (int i = 0; i < 3; ++i) out[i] = c.position[i];
  return true;
}

void NodePlace(const OrderGraph::Node& n, float out[3]) {
  const float k = n.count != 0 ? 1.0f / n.count : 0.0f;
  for (int i = 0; i < 3; ++i) out[i] = n.sum[i] * k;
}

// The graph worked out afresh from the units' queues as of the last beat.
void BuildOrderGraph(lua_State* L, Sim& sim, UnitStore& store, OrderGraph& g) {
  g.nodes.clear();
  g.legs.clear();
  g.queues.clear();
  g.carriers.clear();
  // Whose orders the interface holds (READ 2026-10-27): the focus army's units' alone, every army's for an observer
  // (no focus army). The session's units with a queue are the simulation's Units whose interface is visible to the
  // focus army, and Unit::UpdateVisibility (FA exe 0x6abc30) makes that the focus army's own units (every unit when
  // there is none); an ally's or an enemy's unit reaches the interface as a recon blip (ReconBlip::UpdateVisibility
  // 0x5bee40), whose unit data (blip+0x298) is refreshed by 0x5bf810 (its place, layer, a few flags), never its queue;
  // and the commands themselves are published only while one of their units is so visible (0x6e8dc0). (Ours before
  // held its allies' too: Chris, 2026-10-25, "Pressing shift I can see all the actions of allies vs just my own".)
  const int focus = sim.focusArmy + 1;
  std::map<int, bool> known;
  for (const ArmyView& a : ArmyViews(sim)) known[a.index] = focus < 1 || a.index == focus;
  // The queues to walk, by the units' entity ids (INFERRED: the original goes through its session's
  // entity table in its own order), and every command's units.
  struct Walk {
    const UserUnit* unit;
    std::vector<CommandView> queue;
  };
  std::vector<Walk> walks;
  for (const auto& entry : store.units) {
    const UserUnit* u = entry.second.get();
    if (u->gone || u->view.dead || !known[u->view.army]) continue;
    const bool factory = InCategory(L, u, "FACTORY") && !InCategory(L, u, "MOBILE");
    if (u->view.queueLength == 0 && !factory) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    for (const CommandView& c : s.queue) g.carriers[c.id].push_back(u->view.id);
    if (factory && s.hasFactoryQueue)
      for (const CommandView& c : s.factoryQueue) g.carriers[c.id].push_back(u->view.id);
    if (InCategory(L, u, "INSIGNIFICANTUNIT") || BeingUpgraded(L, &sim, u)) continue;
    if (!s.queue.empty()) walks.push_back({u, std::move(s.queue)});
    if (factory && s.hasFactoryQueue && !s.factoryQueue.empty()) walks.push_back({u, std::move(s.factoryQueue)});
  }
  std::map<uint32_t, int>& nodeOf = g.nodeOf;
  std::map<uint32_t, int> startOf;
  nodeOf.clear();
  std::map<std::pair<int, int>, int> legOf;
  const uint64_t sync = UserState::From(L)->syncCount;
  // A node being dragged stands where the mouse put it (its byte +0x1c: it does not follow its order, 0x828fb0; the
  // original keeps its command nodes from one working out to the next, 0x826000, so the drag outlives it); an
  // order a drag has just given a new target, where it was sent (the original's own copy of the order, 0x8b4a40),
  // until the simulation's queue shows it (or ten syncs have passed: INFERRED, the simulation turned it down).
  auto placeOf = [&](const CommandView& c, float at[3]) {
    if (g.drag.command == c.id && g.drag.moved) {
      for (int i = 0; i < 3; ++i) at[i] = g.drag.at[i];
      return;
    }
    auto r = g.retargets.find(c.id);
    if (r == g.retargets.end()) return;
    const OrderGraph::Retarget& t = r->second;
    const bool shown = t.entity != 0xffffffffu ? c.entity == t.entity
                                               : c.hasPosition && std::fabs(c.position[0] - t.at[0]) < 0.05f && std::fabs(c.position[2] - t.at[2]) < 0.05f;
    if (shown || sync > t.sync + 10) {
      g.retargets.erase(r);
      return;
    }
    for (int i = 0; i < 3; ++i) at[i] = t.at[i];
  };
  auto addLeg = [&](int from, int to, int queue) {
    auto [it, fresh] = legOf.try_emplace({from, to}, static_cast<int>(g.legs.size()));
    if (fresh) {
      OrderGraph::Leg leg;
      leg.from = from, leg.to = to;
      g.legs.push_back(leg);
      g.nodes[static_cast<size_t>(from)].out.push_back(it->second);
      g.nodes[static_cast<size_t>(to)].in.push_back(it->second);
    }
    OrderGraph::Leg& leg = g.legs[static_cast<size_t>(it->second)];
    ++leg.units;
    leg.lastQueue = queue;
  };
  for (const Walk& w : walks) {
    const int queue = static_cast<int>(g.queues.size());
    OrderGraph::Queue q;
    q.unit = w.unit->view.id;
    q.commands.reserve(w.queue.size());
    for (const CommandView& c : w.queue) q.commands.push_back(c.id);
    g.queues.push_back(std::move(q));
    auto [start, fresh] = startOf.try_emplace(w.queue[0].id, static_cast<int>(g.nodes.size()));
    if (fresh) g.nodes.emplace_back();
    OrderGraph::Node& s = g.nodes[static_cast<size_t>(start->second)];
    for (int i = 0; i < 3; ++i) s.sum[i] += w.unit->view.position[i];
    s.count += 1;
    int before = start->second, loop = -1;
    for (const CommandView& c : w.queue) {
      if (NeverDrawn(c.type)) continue;
      auto seen = nodeOf.find(c.id);
      int node;
      if (seen == nodeOf.end()) {
        float at[3];
        if (!CommandPlace(L, store, c, at)) continue;
        placeOf(c, at);
        node = static_cast<int>(g.nodes.size());
        OrderGraph::Node n;
        n.command = c.id, n.type = c.type;
        n.blueprint = c.blueprint;
        for (int i = 0; i < 3; ++i) n.sum[i] = at[i];
        n.count = 1;
        g.nodes.push_back(std::move(n));
        nodeOf[c.id] = node;
      } else {
        node = seen->second;
      }
      if (loop < 0 && StartsLoop(c)) loop = node;
      addLeg(before, node, queue);
      before = node;
    }
    if (loop >= 0 && loop != before) addLeg(before, loop, queue);
  }
  // The nodes' tangents and sizes (0x8275b0).
  const int most = GraphVars().maxNodeUnits;
  for (OrderGraph::Node& n : g.nodes) {
    float at[3], sum[3] = {0, 0, 0};
    NodePlace(n, at);
    int in = 0, out = 0;
    auto add = [&](const float d0[3], int units, int* total) {
      const int w = std::min(units, most);
      float d[3] = {d0[0], d0[1], d0[2]};
      const float length2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
      if (length2 > 0) {
        const float k = static_cast<float>(w) / std::sqrt(length2);
        for (float& v : d) v *= k;
      }
      for (int i = 0; i < 3; ++i) sum[i] += d[i];
      *total += w;
    };
    for (int li : n.in) {
      const OrderGraph::Leg& leg = g.legs[static_cast<size_t>(li)];
      float from[3];
      NodePlace(g.nodes[static_cast<size_t>(leg.from)], from);
      const float d[3] = {at[0] - from[0], at[1] - from[1], at[2] - from[2]};
      add(d, leg.units, &in);
    }
    for (int li : n.out) {
      const OrderGraph::Leg& leg = g.legs[static_cast<size_t>(li)];
      float to[3];
      NodePlace(g.nodes[static_cast<size_t>(leg.to)], to);
      const float d[3] = {to[0] - at[0], to[1] - at[1], to[2] - at[2]};
      add(d, leg.units, &out);
    }
    const float length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    for (int i = 0; i < 3; ++i) n.tangent[i] = length > 1e-6f ? sum[i] / length : 0.0f;
    n.size = std::sqrt(static_cast<float>(std::max(in, out)));
  }
}

// --- the time left at the graph's nodes: the original's ETA texts ---
//
// Read from the FA exe by helpers of the ui chat (2026-10-17, 2026-10-18). Only when the graph has been
// worked out again (0x828fb0: 0x826740 / 0x826ba0, then the nodes put at their targets) is every node's
// time worked out (0x8272a0, at 0x8290de), kept in the node (+0x44, 0 in a new node) as the beat its
// order will be done in; it is drawn as that beat less the session's beat now (session+0x458, which
// CWldSession::DoBeat sets to each beat's number, 0x8945a3; here the simulation's beat), so between two
// workings out it counts down. A node:
//   its +0x44 = now (it is being worked out); latest = now; for each leg into it: the node it comes
//   from worked out first, latest = max(latest, that node's + the leg's walk, TravelTicks); then
//   latest += its own work (WorkTicks); +0x44 = latest when that is later than now, else now - 1
//   (nothing to wait for: no text, 0x828648 draws none below now).
// So a start node (no leg in, no work) is now - 1, and a first order's time is its walk less a beat. A
// node met again while it is being worked out (a patrol's loop) gives now. The original goes through
// the nodes of its list graph+0xd38 (start nodes too) in that list's order; this, through the command
// nodes in the order the queues were walked (they can differ only round a loop).

// The speed of a unit as the order lines' times take it (0x826d9e): its blueprint's Air.MaxAirspeed
// (bp+0x370) when Air.CanFly (bp+0x368), else its Physics.MaxSpeed (bp+0x2a0); no buff, no multiplier.
float SpeedOf(lua_State* L, const UserUnit* u) {
  UnitStore& store = Store(L);
  auto it = store.speeds.find(u->view.blueprint);
  if (it != store.speeds.end()) return it->second;
  const bool fly = CanFlyOf(L, u);
  float speed = 0;
  const int top = lua_gettop(L);
  PushBlueprint(L, u->view.blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, fly ? "Air" : "Physics");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, fly ? "MaxAirspeed" : "MaxSpeed");
      lua_rawget(L, -2);
      speed = static_cast<float>(lua_tonumber(L, -1));
    }
  }
  lua_settop(L, top);
  store.speeds[u->view.blueprint] = speed;
  return speed;
}

// The beats the units of the order a leg leads to take along it (0x826c50): the straight distance
// between its two nodes' places, times 10, over the slowest speed of the order's units (the command's
// own list, 0x8b43f0; those of speed 0 left out), rounded up (0x826e45). 0 when the order is not one
// they walk to (the jump table 0x826ee4 by type - 2: Move, FormMove, BuildMobile, Attack, FormAttack,
// Patrol, FormPatrol, AggressiveMove and FormAggressiveMove walk) or none of its units moves (a
// factory's rally point).
int64_t TravelTicks(lua_State* L, UnitStore& store, OrderGraph& g, const OrderGraph::Leg& leg) {
  const OrderGraph::Node& to = g.nodes[static_cast<size_t>(leg.to)];
  switch (static_cast<CommandType>(to.type)) {
    case CommandType::Move:
    case CommandType::FormMove:
    case CommandType::BuildMobile:
    case CommandType::Attack:
    case CommandType::FormAttack:
    case CommandType::Patrol:
    case CommandType::FormPatrol:
    case CommandType::AggressiveMove:
    case CommandType::FormAggressiveMove:
      break;
    default:
      return 0;
  }
  float a[3], b[3];
  NodePlace(g.nodes[static_cast<size_t>(leg.from)], a);
  NodePlace(to, b);
  const float distance = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
  float slowest = std::numeric_limits<float>::max();
  for (uint32_t id : g.carriers[to.command]) {
    auto it = store.units.find(id);
    if (it == store.units.end() || it->second->gone) continue;
    const float speed = SpeedOf(L, it->second.get());
    if (speed > 0 && speed < slowest) slowest = speed;
  }
  if (!(slowest < std::numeric_limits<float>::max()) || !(slowest > 0)) return 0;
  return static_cast<int64_t>(std::ceil(distance * 10.0f / slowest));
}

// The beats a build order's builders still need at its node (0x826f10): only BuildMobile and
// BuildFactory orders (a BuildFactory has no node: NeverDrawn). Its builders are the order's units in
// FACTORY or ENGINEER (0x827035); each adds its rate, 1 / the first value of the game's
// GetConstructEconomyModel(builder, the blueprint's Economy) (0x830e30, lua_call with one result;
// /lua/game.lua: BuildTime over builder:GetBuildRate(), in seconds; an error is logged "Error
// estimating work time: %s"); what is left of the building is 1, or less for a builder whose first
// order this is (0x8b72f0: the first command of its queue) and which works on something (its focus,
// unit+0x210 as GetFocus, 0x824500): 1 - its health / max health (+0x68 / +0x6c, as GetHealth
// 0x8c3fa8 and GetMaxHealth read them), the least of them. The beats: what is left times 10 over the
// rates' sum, cut to a whole number (0x827255, the x87 control word's 0xc00; 0 without a rate).
int64_t WorkTicks(lua_State* L, UnitStore& store, OrderGraph& g, const OrderGraph::Node& n) {
  if (n.command == 0xffffffffu) return 0;
  const auto type = static_cast<CommandType>(n.type);
  if (type != CommandType::BuildMobile && type != CommandType::BuildFactory) return 0;
  if (n.blueprint.empty()) return 0;
  const int top = lua_gettop(L);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/game.lua");
  if (lua_pcall(L, 1, 1, 0) != 0 || !lua_istable(L, -1)) {
    lua_settop(L, top);
    return 0;
  }
  lua_pushstring(L, "GetConstructEconomyModel");
  GetHostTable(L, -2);
  if (!lua_isfunction(L, -1)) {
    lua_settop(L, top);
    return 0;
  }
  const int model = lua_gettop(L);
  float left = 1, rate = 0;
  for (uint32_t id : g.carriers[n.command]) {
    auto it = store.units.find(id);
    if (it == store.units.end() || it->second->gone) continue;
    UserUnit* u = it->second.get();
    if (!InCategory(L, u, "FACTORY") && !InCategory(L, u, "ENGINEER")) continue;
    UnitStateView s;
    if (StateOf(L, u, &s) && s.focus != 0xffffffffu && !s.queue.empty() && s.queue[0].id == n.command) {
      auto f = store.units.find(s.focus);
      if (f != store.units.end() && !f->second->gone && f->second->view.maxHealth > 0)
        left = std::min(left, 1.0f - f->second->view.health / f->second->view.maxHealth);
    }
    lua_pushvalue(L, model);
    PushObject(L, u);
    PushBlueprint(L, n.blueprint);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "Economy");
      lua_gettable(L, -2);
      lua_remove(L, -2);
    }
    if (lua_pcall(L, 2, 1, 0) != 0) {
      Logf(LogLevel::Warning, "Error estimating work time: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
      lua_settop(L, model);
      continue;
    }
    const float seconds = static_cast<float>(lua_tonumber(L, -1));
    lua_settop(L, model);
    if (seconds > 0) rate += 1.0f / seconds;
  }
  lua_settop(L, top);
  if (!(rate > 0)) return 0;
  return static_cast<int64_t>(static_cast<double>(left) * 10.0 / static_cast<double>(rate));  // (0xc00: cut toward 0)
}

void EtaOf(lua_State* L, UnitStore& store, OrderGraph& g, int node, int64_t now) {
  OrderGraph::Node& n = g.nodes[static_cast<size_t>(node)];
  if (n.etaDone) return;
  n.etaDone = true;
  n.eta = now;
  int64_t latest = now;
  for (int li : n.in) {
    const OrderGraph::Leg& leg = g.legs[static_cast<size_t>(li)];
    EtaOf(L, store, g, leg.from, now);
    latest = std::max(latest, g.nodes[static_cast<size_t>(leg.from)].eta + TravelTicks(L, store, g, leg));
  }
  latest += WorkTicks(L, store, g, n);
  n.eta = n.eta < latest ? latest : n.eta - 1;
}

// Every command node's time (0x8290d8; the start nodes as they are met).
void WorkOutEtas(lua_State* L, UnitStore& store, OrderGraph& g, int64_t now) {
  for (OrderGraph::Node& n : g.nodes) n.eta = 0, n.etaDone = false;
  for (size_t i = 0; i < g.nodes.size(); ++i)
    if (g.nodes[i].command != 0xffffffffu) EtaOf(L, store, g, static_cast<int>(i), now);
}

// What the graph gives to draw now, with what the test function reports beside it.
struct OrderGraphOut {
  struct LegOut {
    WorldOrderLeg leg;
    int units = 0, state = 0, from = -1, to = -1;  // state: 0 normal, 1 highlighted, 2 selected (0x8281e0's)
  };
  struct MarkOut {
    WorldOrderMark mark;
    int state = 0, node = -1;
  };
  struct EtaOut {
    OrderEta eta;
    int node = -1;
  };
  std::vector<std::string> textures;
  std::vector<LegOut> legs;
  std::vector<MarkOut> marks;
  std::vector<EtaOut> etas;
  WorldOrderSettings settings;
  // The path preview (ui_DrawPathPreview; WorkOutPathPreview): its legs, the arrowhead's last, drawn before the
  // order lines. `arrow`: the last leg is the arrowhead. `pathfinding`: ui_PathPreview asked for the path the
  // simulation found (none here). `type`: the order whose record draws it; `unit`: the unit it starts from;
  // `points`: the line's points as listed (before the ends are drawn in); `width`: the one width of all of it.
  struct PreviewOut {
    bool shown = false, arrow = false, pathfinding = false;
    int type = 0;
    uint32_t unit = 0xffffffffu;
    std::vector<std::array<float, 3>> points;
    float width = 0, w0 = 0, size = 0;  // (w0: w at the first point; size: max(SizeX, 3 w0) x 0.2)
    std::vector<WorldOrderLeg> legs;
  } preview;
};

// A colour times a colour, as the picture multiplies a texture by its vertex colour.
uint32_t ColorTimes(uint32_t a, uint32_t b) {
  uint32_t out = 0;
  for (int shift = 0; shift < 32; shift += 8) out |= (((a >> shift & 0xffu) * (b >> shift & 0xffu) + 127u) / 255u) << shift;
  return out;
}

// The graph while it is held: Shift held (the world view's drawing, GetCommandGraph(true) 0x895eb0 at 0x86ed32), or a
// waypoint being dragged (the dragger holds it too, 0x824026). Not held: let go (made again, its tables read again,
// when next held). While a beat runs on its own thread the graph stays as it is (it would wait for the beat).
OrderGraph& HoldOrderGraph(lua_State* L, bool held) {
  UserState* user = UserState::From(L);
  OrderGraph& g = Store(L).graph;
  held = held || g.drag.command != 0xffffffffu;
  if (!held || !user->HasSim()) {
    g.made = false;
    return g;
  }
  if (user->config().beatRunning && user->config().beatRunning()) return g;
  Sim* sim = TheSim(L);
  if (!sim) {
    g.made = false;
    return g;
  }
  if (!g.made) {
    LoadGraphParams(L, &g);
    g.widths.clear();
    g.made = true;
    g.builtSync = ~0ull;
  }
  // INFERRED: worked out again after every beat (the original marks its graph to be worked out
  // again, the byte graph+0; what marks it is not read; its nodes follow their targets each frame).
  if (g.builtSync != user->syncCount) {
    const auto start = std::chrono::steady_clock::now();
    BuildOrderGraph(L, *sim, Store(L), g);
    WorkOutEtas(L, Store(L), g, sim->tick());
    g.buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    g.builtSync = user->syncCount;
  }
  return g;
}

// --- the path preview ---
//
// Read from the FA exe by a helper of the ui chat (2026-10-23; UICommandGraph.cpp). The original has it and never
// turns it on; here it is the Interface tab's Path Preview (ours, off unless chosen; Chris, 2026-10-23: "try it
// first ... I want to see it in action first").
// - When: the command graph's drawing (0x829190, only while Shift is held: the world view's 0x86ed00 -> 0x85af40)
//   calls 0x82a380 after the legs, the waypoints' icons and the queued buildings' ghosts, before the ETA texts, when
//   the console's bool ui_DrawPathPreview (0x10a6443, "Turns on/off the arrow line"; 0 at start, nothing in the exe
//   or the game's Lua sets it) is on, with the technique TCommandOther (primbatcher.fx: the texture times the vertex
//   colour, alpha above 0, blended, no depth test, stencil Ref 2 NotEqual Replace: over the order lines, Ref 1, and
//   within itself the first drawn keeps a pixel). Nothing without a focus army (session+0x488, its slot +0x3f0).
// - Two kinds, by the bool ui_PathPreview (0x10a6448, "Turns on/off the pathfinding preview line"):
//   - on: the points are the focus army's previewed path (the army's variable data +0xf8..+0xfc, a vector of path
//     cells, each to the world by COORDS_ToWorldPos 0x50b0f0 with the footprint at +0x104: SizeX, SizeZ, caps), the
//     footprint's SizeX the size below; fewer than two: nothing. The simulation fills it: the graph's update
//     (0x828fb0, 0x829113) runs the console's "path_GeneratePreview end" while Shift is down (GetAsyncKeyState, the
//     window in front) else "path_GeneratePreview start" (0x82916f), the alias of "DoSimCommand path_GeneratePreview"
//     (0xbdc820); the sim's command (CSimConCommand 0xbdc850, handler 0x764cf0: "path preview for army %d", a unit
//     of the command's (0x764b90), from its place or, with "end", the end of its orders (0x764c10) to the cursor's
//     place, a PathPreviewFinder 0x7647e0 of the army, path_TimeoutPreview) finds it. NOT BUILT: our simulation has
//     no path_GeneratePreview and its sync gives the interface no army path (an engine request); so this kind draws
//     nothing here, as the original's does with an empty path, and the command is not sent (it would put a
//     DebugCommand in the replay every frame).
//   - off: the arrow line. Only while the session's cursor info says the cursor is in the world (+0x4b0; INFERRED:
//     the mouse over the world view with ground under it, by the picture last drawn). Of the selected units (0x82a2b0) the one whose blueprint has a
//     named footprint (bp+0x2fc, the pathfinder's; INFERRED ours: BlueprintInfo's footprint found by name, which
//     DeriveUnit does for units that move on land or water) and is not being built (vt+0x34 IsBeingBuilt), the
//     largest by SizeZ (bp+0xb4; a later one only when larger; none: nothing drawn); its Footprint.SizeX (bp+0xd8)
//     the size below. Two points: the unit's place (IUnit::GetPosition, unit+0x84, as of the last beat), or while
//     Shift is down (MAUI_KeyIsDown 0x132; always, as it is drawn only then) the place of the last order of its own
//     queue (0x8b7320: the last non-empty entry of its copy, vt+0x18 = unit+0x3c8; 0x81cfd0: its target's place,
//     CommandPlace; INFERRED: an order without a place leaves the unit's), then the cursor's place (+0x4b4).
// - Drawn (both kinds): w0 = w(first point); size = max(SizeX, 3 w0) x 0.2; one width for all of it, W =
//   (CalculateWaypointLineWidth(the selection's count) + 2 w0) x ui_WaypointLineScale (the game's Lua asked each
//   time). The record (graph+4 + type x 0x54) is the order a click would give now: the right button's action
//   (GetRightMouseButtonAction 0x81ec00 with the cursor info); when it is the end of a command mode (kind 7) the left
//   button's (0x81f7b0); an order (kind 1): its RULEUCC bit (+4), else RULEUCC_Move; to a command type by
//   UnitCommandCapToCommandType 0x821f50 (a bit it does not know, as RULEUCC_Script's: 0, the record of None). Its
//   orderline_texture (none: a plain white, 0x4478c0, where the order lines leave such a leg out), its selected
//   colour (+0x14) for every leg and the arrowhead, its uv aspect (+8) and anim rate (+0xc).
//   Each point in turn (prev and cur both the first at the start): prevprev = prev, prev = cur, cur = the point, next
//   the one after (the last: itself). At the last point, when the record has an arrowhead_texture (+0x4c), the leg
//   prev -> cur is drawn in by W at BOTH ends (MakeSegment3fFromEndpoints 0x4fe130: centre +- (cur - prev) unit x
//   (half its length - W)). The leg prev -> cur (0x827a00, the order lines' curve) with the tangents cur - prevprev
//   and next - prev, each cut to ui_PathSmoothness (2) long (Catmull-Rom without the half). Then the arrowhead: a
//   square of side 2W at cur turned by COORDS_Orient(-(cur - prev) unit) 0x50b480, its corners (+-W, 0, +-W + cap),
//   cap = W / size x arrowhead_cap_offset (+0x40; the game's -0.1), U 1 at the front edge and 0 at the back, V 0..1
//   across (0x82adb7..0x82b137), after a flush (the line's pixels go first).
// Here the legs go to the renderer's order-line legs (WorldPicture::SetOrderLines), before the order lines' (the
// first leg keeps a pixel, as Ref 2 NotEqual keeps the preview over the order lines; INFERRED close enough: the
// original blends the preview over them, ours leaves the order line out under it; and the waypoints' icons, drawn
// after every leg here, go over the preview, where the original draws it after them). Each leg's base width is set
// so that the renderer's (base + 2 max(w(a), w(b))) x scale comes to W (w by the picture last drawn: within a frame's
// camera move of the renderer's). The renderer's curve takes unit tangents times min(0.25 |b - a|, ui_CurveSmoothness
// x width): the tangents' own length (ui_PathSmoothness) is not given (a straight line, the arrow line's, is
// straight either way). The arrowhead: a straight leg of width 2W from cur - (W + cap) to cur + (W - cap) along the
// leg's direction, its U from 1 to 2 (uv aspect 1; the texture repeats in U: the original's 0 to 1), with the record's
// arrowhead_texture (orderline_arrow04: its tip at U 0.8, so INFERRED COORDS_Orient turns +Z onto the vector given:
// the tip forward). The first point's leg to itself (no length: the original's curve there is a speck at most) is
// left out.

// A click's order (its RULEUCC name) as the record's command type (UnitCommandCapToCommandType 0x821f50, READ).
int CommandTypeOfCap(const std::string& rule) {
  static const std::pair<const char*, CommandType> kCaps[] = {
      {"RULEUCC_Move", CommandType::Move}, {"RULEUCC_Stop", CommandType::Stop}, {"RULEUCC_Attack", CommandType::Attack},
      {"RULEUCC_Guard", CommandType::Guard}, {"RULEUCC_Patrol", CommandType::Patrol}, {"RULEUCC_Repair", CommandType::Repair},
      {"RULEUCC_Capture", CommandType::Capture}, {"RULEUCC_Transport", CommandType::TransportUnloadUnits},
      {"RULEUCC_CallTransport", CommandType::TransportLoadUnits}, {"RULEUCC_Nuke", CommandType::Nuke},
      {"RULEUCC_Tactical", CommandType::Tactical}, {"RULEUCC_Teleport", CommandType::Teleport}, {"RULEUCC_Ferry", CommandType::Ferry},
      {"RULEUCC_SiloBuildTactical", CommandType::BuildSiloTactical}, {"RULEUCC_SiloBuildNuke", CommandType::BuildSiloNuke},
      {"RULEUCC_Sacrifice", CommandType::Sacrifice}, {"RULEUCC_Pause", CommandType::Pause}, {"RULEUCC_Overcharge", CommandType::OverCharge},
      {"RULEUCC_Dive", CommandType::Dive}, {"RULEUCC_Reclaim", CommandType::Reclaim}, {"RULEUCC_SpecialAction", CommandType::SpecialAction},
  };
  for (const auto& [name, type] : kCaps)
    if (rule == name) return static_cast<int>(type);
  return 0;  // (RULEUCC_RetaliateToggle, _Dock, _Script and others: none)
}

void WorkOutPathPreview(lua_State* L, OrderGraph& g, uint32_t rollover, const PathPreviewView& view,
                        const std::function<int(const std::string&)>& texture, OrderGraphOut::PreviewOut* out) {
  const CommandGraphVars& vars = GraphVars();
  if (!vars.drawPathPreview || FocusArmyNow(L) < 0) return;
  UnitStore& store = Store(L);
  using Point = std::array<float, 3>;
  std::vector<Point>& points = out->points;
  float sizeX = 1;
  if (vars.pathPreview) {
    out->pathfinding = true;  // (the army's previewed path: not given to the interface, see above)
    return;
  }
  if (!view.cursorInWorld) return;
  // the selected unit it starts from (0x82a2b0)
  SimBlueprints* bps = SimBlueprints::From(L);
  UserUnit* unit = nullptr;
  float largest = 0;
  for (UserUnit* u : store.selection) {
    if (u->gone) continue;
    const BlueprintInfo* bp = bps ? BlueprintOf(bps, u) : nullptr;
    if (!bp || !bp->hasFootprint || bp->footprint.name.empty() || u->view.beingBuilt) continue;
    float sizeZ = 1;
    const int top = lua_gettop(L);
    PushBlueprint(L, u->view.blueprint);
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, "SizeZ");
      if (lua_isnumber(L, -1)) sizeZ = static_cast<float>(lua_tonumber(L, -1));
    }
    lua_settop(L, top);
    if (sizeZ > largest) largest = sizeZ, unit = u, sizeX = bp->footprint.sizeX;
  }
  if (!unit) return;
  out->unit = unit->view.id;
  Point start = {unit->view.position[0], unit->view.position[1], unit->view.position[2]};
  if (KeyIsDown(L, 306)) {
    UnitStateView s;
    if (StateOf(L, unit, &s) && !s.queue.empty()) {
      float at[3];
      if (CommandPlace(L, store, s.queue.back(), at)) start = {at[0], at[1], at[2]};
    }
  }
  points.push_back(start);
  points.push_back({view.cursor[0], view.cursor[1], view.cursor[2]});

  // the order a click would give now, and its record
  std::string rule;
  if (!view.mode.empty()) {
    if (view.mode == "order") rule = view.name;  // (the right button ends the mode: the left button's, the mode's order)
    else rule = "RULEUCC_Move";                  // (a building's or a ping's left action is no order, kind 1)
  } else {
    rule = RightClickOrder(L, rollover);
    if (rule.empty() || rule == "RULEUCC_Invalid") rule = "RULEUCC_Move";  // (no order: kind 0, RULEUCC_Move)
  }
  out->type = CommandTypeOfCap(rule);
  const OrderGraph::Record& r = g.records[static_cast<size_t>(out->type < static_cast<int>(g.records.size()) ? out->type : 0)];

  // one width for all of it
  auto pixelAt = [&](const Point& p) {
    const float w = view.pixelAt ? view.pixelAt(p.data()) : 0.0f;
    return w > 0 && std::isfinite(w) ? w : 0.0f;
  };
  const float w0 = pixelAt(points[0]);
  const float size = 0.2f * std::max(sizeX, 3 * w0);
  out->w0 = w0, out->size = size;
  int count = 0;
  for (const UserUnit* u : store.selection) count += u->gone ? 0 : 1;
  const float scale = vars.waypointLineScale;
  const float W = (WaypointLineWidth(L, &g, count) + 2 * w0) * scale;
  out->width = W;
  const int lineTexture = texture(r.lineTexture);  // (none: -1, drawn plain white)
  const bool arrow = !r.arrowTexture.empty();
  auto sub = [](const Point& a, const Point& b) { return Point{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
  auto length = [](const Point& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
  auto leg = [&](const Point& a, const Point& b, const Point& ta, const Point& tb, float width, int tex, float aspect, float rate) {
    WorldOrderLeg l;
    for (int i = 0; i < 3; ++i) l.a[i] = a[i], l.b[i] = b[i], l.ta[i] = ta[i], l.tb[i] = tb[i];
    // (the renderer widens a leg by two pixels' worth at its nearer end: given so that it comes to `width`)
    l.baseWidth = scale != 0 ? width / scale - 2 * std::max(pixelAt(a), pixelAt(b)) : 0.0f;
    l.color = r.lineColor[1];
    l.texture = tex, l.uvAspect = aspect, l.animRate = rate;
    out->legs.push_back(l);
  };
  Point prevprev = points[0], prev = points[0], cur = points[0];
  for (size_t i = 0; i < points.size(); ++i) {
    prevprev = prev, prev = cur, cur = points[i];
    const bool last = i + 1 == points.size();
    const Point next = last ? cur : points[i + 1];
    if (last && arrow) {  // (both ends drawn in by W, 0x82aafe)
      const Point half = {(cur[0] - prev[0]) * 0.5f, (cur[1] - prev[1]) * 0.5f, (cur[2] - prev[2]) * 0.5f};
      const float extent = length(half);
      if (extent > 0) {
        const Point centre = {prev[0] + half[0], prev[1] + half[1], prev[2] + half[2]};
        const float k = (extent - W) / extent;
        for (int j = 0; j < 3; ++j) cur[j] = centre[j] + half[j] * k, prev[j] = centre[j] - half[j] * k;
      }
    }
    // the tangents, each at most ui_PathSmoothness long (here: their directions, unit length)
    auto tangent = [&](Point t) {
      const float n = length(t);
      for (float& v : t) v = n > 0 ? v / n : 0.0f;
      return t;
    };
    const Point chord = sub(cur, prev);
    if (length(chord) > 1e-6f) leg(prev, cur, tangent(sub(cur, prevprev)), tangent(sub(next, prev)), W, lineTexture, r.uvAspect, r.animRate);
    if (last && arrow && length(chord) > 1e-6f && size > 0) {
      const Point dir = tangent(chord);
      const float cap = W / size * r.capOffset;
      const Point back = {cur[0] - dir[0] * (W + cap), cur[1] - dir[1] * (W + cap), cur[2] - dir[2] * (W + cap)};
      const Point front = {cur[0] + dir[0] * (W - cap), cur[1] + dir[1] * (W - cap), cur[2] + dir[2] * (W - cap)};
      leg(back, front, dir, dir, 2 * W, texture(r.arrowTexture), 1.0f, 0.0f);
      out->arrow = true;
    }
  }
  out->shown = !out->legs.empty();
}

void WorkOutOrderGraph(lua_State* L, bool shown, uint32_t rollover, OrderGraphOut* out, const PathPreviewView* preview = nullptr) {
  OrderGraph& g = HoldOrderGraph(L, shown);
  const CommandGraphVars& vars = GraphVars();
  out->settings.lineScale = vars.waypointLineScale;
  out->settings.curveSmoothness = vars.curveSmoothness;
  out->settings.curveSegments = vars.curveSegments;
  out->settings.markMinPixels = vars.minWaypointSize;
  out->settings.markMaxPixels = vars.maxWaypointSize;
  if (!g.made || !shown) return;  // (drawn only while Shift is held, 0x86ed00: a drag alone holds it undrawn)
  UnitStore& store = Store(L);
  std::vector<uint32_t> selected;
  for (const UserUnit* u : store.selection) selected.push_back(u->view.id);
  std::sort(selected.begin(), selected.end());  // (asked per carrier of every node below: a search, not a walk)
  auto has = [](const std::vector<uint32_t>& list, uint32_t id) { return std::find(list.begin(), list.end(), id) != list.end(); };
  auto among = [](const std::vector<uint32_t>& sorted, uint32_t id) { return std::binary_search(sorted.begin(), sorted.end(), id); };
  // The commands the unit under the mouse carries, in rising order (the map's own), once per call.
  std::vector<uint32_t> rolloverCommands;
  if (rollover != 0xffffffffu)
    for (const auto& [command, units] : g.carriers)
      if (has(units, rollover)) rolloverCommands.push_back(command);
  auto sharesWithRollover = [&](const OrderGraph::Queue& q) {
    for (uint32_t command : q.commands)
      if (among(rolloverCommands, command)) return true;
    return false;
  };
  auto stateOf = [&](const OrderGraph::Node& n) {
    if (n.command == 0xffffffffu) return 0;
    const std::vector<uint32_t>& units = g.carriers[n.command];
    if (rollover != 0xffffffffu && has(units, rollover)) return 1;
    if (n.command == g.hovered) return 1;  // (the waypoint under the mouse, session+0x4c8: 0x828246)
    for (uint32_t u : units)
      if (among(selected, u)) return 2;
    return 0;
  };
  auto slot = [](int state) { return state == 1 ? 2 : state == 2 ? 1 : 0; };  // (the record's normal, selected, highlight)
  auto record = [&](int type) -> const OrderGraph::Record& {
    return g.records[static_cast<size_t>(type >= 0 && type < static_cast<int>(g.records.size()) ? type : 0)];
  };
  std::map<std::string, int> textureOf;
  auto texture = [&](const std::string& path) {
    if (path.empty()) return -1;
    auto [it, fresh] = textureOf.try_emplace(path, static_cast<int>(out->textures.size()));
    if (fresh) out->textures.push_back(path);
    return it->second;
  };
  for (const OrderGraph::Leg& leg : g.legs) {
    const OrderGraph::Node& a = g.nodes[static_cast<size_t>(leg.from)];
    const OrderGraph::Node& b = g.nodes[static_cast<size_t>(leg.to)];
    const OrderGraph::Record& r = record(b.type);
    if (r.lineTexture.empty()) continue;  // (0x826a35: in no texture's list, so never drawn)
    const bool hovered = rollover != 0xffffffffu && leg.lastQueue >= 0 &&
                         sharesWithRollover(g.queues[static_cast<size_t>(leg.lastQueue)]);
    OrderGraphOut::LegOut o;
    o.units = leg.units, o.from = leg.from, o.to = leg.to;
    o.state = hovered ? 1 : stateOf(b);
    NodePlace(a, o.leg.a);
    NodePlace(b, o.leg.b);
    // The curve's directions: each node's tangent, or where it has none the leg's own (0x828a7c).
    float chord[3] = {o.leg.b[0] - o.leg.a[0], o.leg.b[1] - o.leg.a[1], o.leg.b[2] - o.leg.a[2]};
    const float length = std::sqrt(chord[0] * chord[0] + chord[1] * chord[1] + chord[2] * chord[2]);
    for (float& v : chord) v = length > 0 ? v / length : 0.0f;
    const bool aBends = a.tangent[0] != 0 || a.tangent[1] != 0 || a.tangent[2] != 0;
    const bool bBends = b.tangent[0] != 0 || b.tangent[1] != 0 || b.tangent[2] != 0;
    for (int i = 0; i < 3; ++i) o.leg.ta[i] = aBends ? a.tangent[i] : chord[i], o.leg.tb[i] = bBends ? b.tangent[i] : chord[i];
    o.leg.baseWidth = WaypointLineWidth(L, &g, leg.units);
    o.leg.color = r.lineColor[slot(o.state)];
    o.leg.texture = texture(r.lineTexture);
    o.leg.uvAspect = r.uvAspect, o.leg.animRate = r.animRate;
    out->legs.push_back(o);
  }
  auto rank = [](int state) { return state == 1 ? 0 : state == 2 ? 1 : 2; };
  std::stable_sort(out->legs.begin(), out->legs.end(),
                   [&](const OrderGraphOut::LegOut& x, const OrderGraphOut::LegOut& y) { return rank(x.state) < rank(y.state); });
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    const OrderGraph::Node& n = g.nodes[i];
    if (n.command == 0xffffffffu) continue;
    const OrderGraph::Record& r = record(n.type);
    OrderGraphOut::MarkOut m;
    m.state = stateOf(n), m.node = static_cast<int>(i);
    NodePlace(n, m.mark.position);
    m.mark.color = r.markColor[slot(m.state)];
    m.mark.size = n.size * r.markScale[slot(m.state)];
    if (!r.markTexture.empty()) {
      m.mark.texture = texture(r.markTexture);
    } else if (m.state == 1) {  // (0x828375: a solid square of ff30f030 for a highlighted node without one)
      m.mark.texture = -1;
      m.mark.color = ColorTimes(0xff30f030u, m.mark.color);
    } else {
      continue;
    }
    out->marks.push_back(m);
  }
  // The time left at each command node (0x828610): the beat its order will be done in less the beat
  // now, none below 0; whole seconds of it (0x82874d: times 0.1, rounded down) as minutes and seconds.
  // With it, the node's size times its state's waypoint_scale (the record's +0x34 normal, +0x38
  // selected, +0x3c highlight): where the text goes.
  // (Now: the simulation's beat, as when the times were worked out; the scene is not made while a
  // beat runs on its own thread.)
  const int64_t now = TickNow(L);
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    const OrderGraph::Node& n = g.nodes[i];
    if (n.command == 0xffffffffu || n.eta - now < 0) continue;
    OrderGraphOut::EtaOut e;
    e.node = static_cast<int>(i);
    e.eta.ticks = static_cast<int>(n.eta - now);
    e.eta.state = stateOf(n);
    NodePlace(n, e.eta.position);
    e.eta.size = n.size * record(n.type).markScale[slot(e.eta.state)];
    const int seconds = static_cast<int>(std::floor(static_cast<float>(e.eta.ticks) * 0.1f));
    char text[48];
    std::snprintf(text, sizeof text, "ETA: %d.%02d", seconds / 60, seconds % 60);
    e.eta.text = text;
    out->etas.push_back(std::move(e));
  }
  // The path preview (ui_DrawPathPreview), drawn with the graph (0x82961c).
  if (preview) WorkOutPathPreview(L, g, rollover, *preview, texture, &out->preview);
}

// moho64ui_OrderGraph([unit]) -> {shown, legs = {...}, marks = {...}, etas = {...}, textures, settings}: the order lines
// as the picture is given them now (the host's own function for tests), with `unit` standing for the
// unit under the mouse (else the one there). Each leg: a, b, ta, tb ({x, y, z}), units, width (its
// base width), state ("highlight", "selected", "normal"), color ("aarrggbb"), texture (its path, or
// nil), uvAspect, animRate, from and to (the commands' names; "start" for a start node) and fromId,
// toId (the commands' ids). Each mark: position, size, state, color, texture, command, id. Each eta
// (a node with time left, before the world view's tests of ui_MaxTextLOD and display_eta): position,
// size (the node's times its state's waypoint scale), state, ticks, text ("ETA: 1.05"), command, id.
// hovered: the id of the waypoint under the mouse's order (nil: none); dragged: the id of the order
// whose waypoint is being dragged; coordinated: {order, with}, the last attack the interface sent
// coordinated with another order (a double click on its waypoint) and that order's id (nil: none yet).
// buildMs: the PC's milliseconds the last working out of the graph after a beat took (HoldOrderGraph).
// preview (nil: none drawn): the path preview in the main world view (ui_DrawPathPreview): order (the command's name
// whose record draws it), unit (the entity id it starts from), points ({x, y, z} each, as listed), width (its one
// width W), arrow (its last leg the arrowhead), pathfinding (ui_PathPreview), and legs as the order lines' (width:
// the base width handed to the renderer, which with its own two pixels' worth comes to W; the arrowhead's to 2W).
int l_OrderGraphForTests(lua_State* L) {
  uint32_t rollover = UnitUnderMouse(L);
  if (const UserUnit* u = ToUnit(L, 1)) rollover = u->view.id;
  const bool shown = KeyIsDown(L, 306);
  OrderGraphOut out;
  PathPreviewView preview;
  const bool hasView = GraphVars().drawPathPreview && MainPathPreviewView(L, &preview);
  WorkOutOrderGraph(L, shown, rollover, &out, hasView ? &preview : nullptr);
  const OrderGraph& g = Store(L).graph;
  auto vector = [&](const float v[3]) {
    lua_newtable(L);
    for (int i = 0; i < 3; ++i) {
      lua_pushnumber(L, v[i]);
      lua_rawseti(L, -2, i + 1);
    }
  };
  auto field = [&](const char* key) {  // (the value on top into the table under it)
    lua_pushstring(L, key);
    lua_insert(L, -2);
    lua_rawset(L, -3);
  };
  auto color = [&](uint32_t c) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", c);
    lua_pushstring(L, text);
  };
  const char* states[3] = {"normal", "highlight", "selected"};
  auto command = [&](int node) {
    const OrderGraph::Node& n = g.nodes[static_cast<size_t>(node)];
    const char* name = n.command == 0xffffffffu ? "start" : CommandName(static_cast<CommandType>(n.type));
    lua_pushstring(L, name ? name : "?");
  };
  auto commandId = [&](int node) {
    const OrderGraph::Node& n = g.nodes[static_cast<size_t>(node)];
    if (n.command == 0xffffffffu) lua_pushnil(L);
    else PushCommandId(L, n.command);  // (as GetCommandQueue's ID, so that tests can compare them)
  };
  lua_newtable(L);
  lua_pushboolean(L, g.made && shown);
  field("shown");
  lua_pushnumber(L, g.buildMs);  // (ours: what the last working out after a beat cost; orderscale.lua's budget)
  field("buildMs");
  if (g.hovered != 0xffffffffu) PushCommandId(L, g.hovered), field("hovered");
  if (g.drag.command != 0xffffffffu) PushCommandId(L, g.drag.command), field("dragged");
  if (Store(L).coordinatedOrder != 0xffffffffu) {  // (the last attack sent coordinated with another: AttackClick)
    lua_newtable(L);
    PushCommandId(L, Store(L).coordinatedOrder), field("order");
    PushCommandId(L, Store(L).coordinatedWith), field("with");
    field("coordinated");
  }
  lua_newtable(L);
  for (size_t i = 0; i < out.legs.size(); ++i) {
    const OrderGraphOut::LegOut& o = out.legs[i];
    lua_newtable(L);
    vector(o.leg.a), field("a");
    vector(o.leg.b), field("b");
    vector(o.leg.ta), field("ta");
    vector(o.leg.tb), field("tb");
    lua_pushnumber(L, o.units), field("units");
    lua_pushnumber(L, o.leg.baseWidth), field("width");
    lua_pushstring(L, states[o.state]), field("state");
    color(o.leg.color), field("color");
    if (o.leg.texture >= 0) lua_pushstring(L, out.textures[static_cast<size_t>(o.leg.texture)].c_str()), field("texture");
    lua_pushnumber(L, o.leg.uvAspect), field("uvAspect");
    lua_pushnumber(L, o.leg.animRate), field("animRate");
    command(o.from), field("from");
    command(o.to), field("to");
    commandId(o.from), field("fromId");
    commandId(o.to), field("toId");
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  field("legs");
  lua_newtable(L);
  for (size_t i = 0; i < out.marks.size(); ++i) {
    const OrderGraphOut::MarkOut& m = out.marks[i];
    lua_newtable(L);
    vector(m.mark.position), field("position");
    lua_pushnumber(L, m.mark.size), field("size");
    lua_pushstring(L, states[m.state]), field("state");
    color(m.mark.color), field("color");
    if (m.mark.texture >= 0) lua_pushstring(L, out.textures[static_cast<size_t>(m.mark.texture)].c_str()), field("texture");
    command(m.node), field("command");
    commandId(m.node), field("id");
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  field("marks");
  lua_newtable(L);
  for (size_t i = 0; i < out.etas.size(); ++i) {
    const OrderGraphOut::EtaOut& e = out.etas[i];
    lua_newtable(L);
    vector(e.eta.position), field("position");
    lua_pushnumber(L, e.eta.size), field("size");
    lua_pushstring(L, states[e.eta.state]), field("state");
    lua_pushnumber(L, e.eta.ticks), field("ticks");
    lua_pushstring(L, e.eta.text.c_str()), field("text");
    command(e.node), field("command");
    commandId(e.node), field("id");
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  field("etas");
  lua_newtable(L);
  for (size_t i = 0; i < out.textures.size(); ++i) {
    lua_pushstring(L, out.textures[i].c_str());
    lua_rawseti(L, -2, static_cast<int>(i) + 1);
  }
  field("textures");
  lua_newtable(L);
  lua_pushnumber(L, out.settings.lineScale), field("lineScale");
  lua_pushnumber(L, out.settings.curveSmoothness), field("curveSmoothness");
  lua_pushnumber(L, out.settings.curveSegments), field("curveSegments");
  lua_pushnumber(L, out.settings.markMinPixels), field("minWaypointSize");
  lua_pushnumber(L, out.settings.markMaxPixels), field("maxWaypointSize");
  field("settings");
  const OrderGraphOut::PreviewOut& pv = out.preview;
  if (pv.shown || pv.pathfinding) {
    lua_newtable(L);
    const char* name = CommandName(static_cast<CommandType>(pv.type));
    lua_pushstring(L, name ? name : "None"), field("order");
    if (pv.unit != 0xffffffffu) lua_pushnumber(L, pv.unit), field("unit");
    lua_newtable(L);
    for (size_t i = 0; i < pv.points.size(); ++i) {
      vector(pv.points[i].data());
      lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    field("points");
    lua_pushnumber(L, pv.width), field("width");
    lua_pushnumber(L, pv.w0), field("w0");
    lua_pushnumber(L, pv.size), field("size");
    lua_pushboolean(L, pv.arrow), field("arrow");
    lua_pushboolean(L, pv.pathfinding), field("pathfinding");
    lua_newtable(L);
    for (size_t i = 0; i < pv.legs.size(); ++i) {
      const WorldOrderLeg& l = pv.legs[i];
      lua_newtable(L);
      vector(l.a), field("a");
      vector(l.b), field("b");
      vector(l.ta), field("ta");
      vector(l.tb), field("tb");
      lua_pushnumber(L, l.baseWidth), field("width");
      color(l.color), field("color");
      if (l.texture >= 0) lua_pushstring(L, out.textures[static_cast<size_t>(l.texture)].c_str()), field("texture");
      lua_pushnumber(L, l.uvAspect), field("uvAspect");
      lua_pushnumber(L, l.animRate), field("animRate");
      lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    field("legs");
    field("preview");
  }
  return 1;
}
}  // namespace

void OrderLinesForWorld(lua_State* L, bool shown, uint32_t rollover, WorldScene* scene, std::vector<OrderEta>* etas,
                        const PathPreviewView* preview) {
  OrderGraphOut out;
  WorkOutOrderGraph(L, shown, rollover, &out, preview);
  scene->orderTextures = std::move(out.textures);
  scene->orderLegs.clear();
  scene->orderMarks.clear();
  scene->orderLegs.reserve(out.preview.legs.size() + out.legs.size());
  // (the path preview's first: it keeps its pixels over the order lines, as its stencil Ref 2 NotEqual does)
  for (const WorldOrderLeg& l : out.preview.legs) scene->orderLegs.push_back(l);
  for (const OrderGraphOut::LegOut& o : out.legs) scene->orderLegs.push_back(o.leg);
  scene->orderMarks.reserve(out.marks.size());
  for (const OrderGraphOut::MarkOut& m : out.marks) scene->orderMarks.push_back(m.mark);
  scene->orderSettings = out.settings;
  if (etas) {
    etas->clear();
    for (OrderGraphOut::EtaOut& e : out.etas) etas->push_back(std::move(e.eta));
  }
}

// --- a waypoint under the mouse, and dragging it ---
//
// Read from the FA exe by a helper of the ui chat (2026-10-17; UICommandGraph.cpp, UICommandDragger, the world
// view's cursor update 0x86f520 and HandleEvent 0x8704b6):
// - Which waypoint is under the mouse (0x829800, called at 0x86ff9a by the cursor update the world view runs on
//   each of its events, 0x8705e0, and each frame the mouse is over it, 0x871140): only while the view holds the
//   command graph (its +0x20c: Shift was held when it last drew, 0x86ed00), its highlight is on (+0x2a4,
//   SetHighlightEnabled) and it is not a minimap (+0x135); else none. The graph's command nodes (its list
//   graph+0xd38; not the start nodes) that are in view (the camera's frustum planes, 0x829890) are measured on
//   the screen: d the pixels from the mouse to the node's place (0x829a1a), w the map units a pixel is there
//   (0x829a23: dot(cam+0x2a4, p) + cam+0x2b0). A node counts when d * w <= ui_CommandClickScale * r * w, r =
//   size / w held to ui_MinWaypointSize .. ui_MaxWaypointSize (its mark's half side as drawn, without the order's
//   waypoint scale); a Ferry's d * w less 0.1 (0x829aab). Of those the nearest wins, except that a node whose
//   order a selected unit carries is taken whenever it counts (0x829af4: nearer, or selected: the last such in
//   the list). The answer, the order's id, is the session's (+0x4c8; 0xffffffff none).
// - That node's state is then highlight (0x8281e0, 0x828246), so its mark and the legs leading to it are drawn
//   highlighted (a leg takes the state of the node it leads to).
// - The cursor: the game's script asks HasHighlightCommand() (0x871f40: session+0x4c8 != -1) in OnUpdateCursor and
//   shows HOVERCOMMAND, or MOVE2PATROLCOMMAND when ShowConvertToPatrolCursor() (0x872020: the view's +0x274). The
//   world view sets +0x274 on an event (0x870853) when a selected unit carries the hovered order, it is a Move or
//   FormMove, and 0x81dd00 says yes: every selected unit with orders is no POD, has more than one order, the
//   hovered one among them and not the last, all of the hovered one's type.
// - Dragging: with no command mode a left press is action 5 when a waypoint is hovered, else 4, the selection
//   (CUIActionHandler::GetLeftMouseButtonAction 0x81f8df; no focus army: action 0). Action 5 makes a UICommandDragger
//   (0x870ebb -> 0x8242b0 -> 0x823fe0; vtable 0xe42600): it holds the graph (GetCommandGraph(true), 0x824026), calls
//   /lua/ui/game/commandgraph.lua OnCommandDragBegin() (0x823e40) and is posted as the left button's dragger. Each move
//   (0x8241b0) puts the node at the ground under the mouse (0x829b40: its place is that point, count 1, and its byte
//   +0x1c is set: it no longer follows its order's target, 0x828fb0); a building's node (BuildMobile) is tested there
//   from the second move on (0x8c1880 into the byte +0x1e; the session's +0x4d5, 1 unless the console command
//   SkipUIChecks (0x897580) toggled it, makes a failed test count), and its ghost is drawn at the node, the ground
//   under the mouse, with its skirt's outline green d800d800 or red d8d80000 (0x828dd0; not dragged: at its order's
//   place, no outline). The release (0x824210) does the same once more, clears +0x1c and sends the order's new target
//   (0x829b40 with its last argument 1): the place held inside the playable rectangle less one (x0 + 1 .. x1 - 1, z0 +
//   1 .. z1 - 1); an order on an entity (0x824550) goes onto the unit nearest that place on the map plane (any
//   distance) of the army of the one it was on, none of the order's own units (none: nothing is sent; so an order on a
//   prop goes nowhere); a building (BuildMobile) goes to the site snapped for its blueprint (0x579300, 0x50b1a0), only
//   when the test passed; any other order to the place. That is the command stream's SetCommandTarget (0x8b0ee0 -> the
//   driver's slot 0x74; the stream's message 16, CDecoder::DecodeSetCommandTarget 0x749740): once for the order, which
//   all its units share; with a focus army whose byte +0x170 is clear the target's place inside the playable rectangle
//   (0x86da60), and for TransportLoadUnits only onto a FERRYBEACON, TRANSPORTATION or AIRSTAGINGPLATFORM unit
//   (0x8b1023). The interface's own copy of the order takes the new target at once (0x8b4a40). Then
//   OnCommandDragEnd(event, cmdId) (0x823f00). Cancelled (0x824290: a dragger posted over it) the node goes back to its
//   order's place (0x82a030), nothing is sent and the script is not called. A double click after the press does nothing
//   (0x870c24).
// - Taking an order out (read 2026-10-19; the world view's HandleEvent 0x8704b6, run as FAF's copy of it 0x12903b8, the
//   same there): the right button's press (or double click; the event's button +0x14 == 3) gives no order, it keeps
//   the one a release would give (GetRightMouseButtonAction 0x81ec00 into the view's +0x1a8, 0x870f25). Its release
//   (0x870ff7 / 0x1290ecc), after the cursor update has worked out the waypoint under the mouse for that event too
//   (0x8705e0) and the script's handler has left the event alone: when a waypoint is hovered (session+0x4c8, its top
//   byte not 0xff), the release's own modifiers (+0x1c) hold Shift (1) and Ctrl (2; Alt is not asked) and the session
//   is no observer (0x896590: a focus army whose slot holds an army), the order is looked up by its id in the
//   session's table (0x8b5bb0: session+0x3fc +0xcb4) and taken out of the queue of each of ITS units (0x8b43f0: the
//   order's own unit set, every unit that carries it, selected or not; 0x8b1220 per unit). Then no other order is
//   given, also when the lookup finds nothing. Else the kept order is given (0x81fcd0; none when there was none).
//   Either way the formation is reset and the event goes on (al 0). 0x8b1220 (order, unit): the command stream's
//   RemoveCommandFromQueue(order's id +4, unit's id +0x44) (the sim driver 0x10c4f50, slot 0x80 = CSimDriver
//   0x73cfd0: the client's slot 0x48 under the driver's lock; it gives the beat the message goes with, +0x24); then
//   the interface's own copy of the unit's queue (its slot 0x18, +0x3c8: the unit's own queue, not the factory's)
//   takes a change {beat, 2: out, order} (0x8b6ee0 -> 0x8b76d0; the copy is made again when next read, +0x60, 0x8b6f60:
//   GetCommandQueue 0x8c5480 reads it so), and the order's unit set a change {beat, 3, unit} (0x8b4880): the order is
//   gone from the interface at once.
// - Clicks on a hovered waypoint (read 2026-10-19; HandleEvent 0x870612 .. 0x8708af, SCommandModeData::HandleEvent
//   0x81fcd0, the same in FAF's copy 0x12903b8): see "Clicks on a hovered waypoint" below.
// - The no-rush circle 0x8b0ee0 tests (the focus army's +0x1bc..+0x1d0): a target farther from its start than the
//   radius is not sent while the timer runs. The interface's other orders do not test it: the simulation refuses them
//   (sim/build.h, OutsideNoRush), which a SetCommandTarget does not go through.
namespace {

// A command by its id, from the queues of the units the interface knows (the original's session command table,
// session+0x3fc +0xcb4), with the units that carry it.
bool FindCommandView(lua_State* L, uint32_t id, CommandView* out, std::vector<uint32_t>* carriers) {
  UnitStore& store = Store(L);
  bool found = false;
  for (const auto& entry : store.units) {
    const UserUnit* u = entry.second.get();
    if (u->gone || u->view.dead) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    bool carries = false;
    for (const std::vector<CommandView>* q : {&s.queue, &s.factoryQueue}) {
      for (const CommandView& c : *q) {
        if (c.id != id) continue;
        if (!found) *out = c;
        found = carries = true;
      }
    }
    if (carries && carriers) carriers->push_back(u->view.id);
  }
  return found;
}

// 0x829b40 for a move (`last` false) or the release: the node to the ground under the mouse; a building's site
// tested there when the node was already being dragged (its byte +0x1c from the move before).
void MoveDraggedNode(lua_State* L, const float at[3], bool last) {
  OrderGraph& g = Store(L).graph;
  OrderGraph::Drag& d = g.drag;
  if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) return;  // (0x5657f0)
  for (int i = 0; i < 3; ++i) d.at[i] = at[i];
  if (d.moved && d.type == static_cast<int>(CommandType::BuildMobile) && !d.blueprint.empty()) {
    // A building's order dragged on from the move before: can it stand there (USERUNIT_CanBeBuiltAt 0x8c1880 at
    // 0x829c95; here the simulation's own test, BuildSiteOf, on the site snapped there). A failed test counts
    // unless the console's SkipUIChecks has turned the session's checks off (+0x4d5, 1 from the start: 0x8934f1,
    // toggled by 0x897580); that switch is not built: the checks are always on. (The test runs on the simulation's
    // copy made at the sync point, UserState::BuildSite: at every move, also while a beat runs on its own thread.)
    bool free = true;
    float site[3];
    if (UserState::From(L)->BuildSite(d.blueprint, at, site, &free)) d.fit = free;
  }
  d.moved = !last;
  // The node itself, now (0x829c05): the legs to and from it follow the mouse.
  auto it = g.nodeOf.find(d.command);
  if (it != g.nodeOf.end() && it->second < static_cast<int>(g.nodes.size())) {
    OrderGraph::Node& n = g.nodes[static_cast<size_t>(it->second)];
    for (int i = 0; i < 3; ++i) n.sum[i] = at[i];
    n.count = 1;
  }
}

}  // namespace

uint32_t UpdateHoveredWaypoint(lua_State* L, bool active, float mx, float my, const WaypointScreen& screenOf) {
  if (!active && !UserState::From(L)->units) return 0xffffffffu;  // (a state without units: the front end's)
  OrderGraph& g = Store(L).graph;
  g.hovered = 0xffffffffu;
  if (!active) return g.hovered;  // (the graph itself is the picture's to let go)
  HoldOrderGraph(L, true);
  if (!g.made) return g.hovered;
  UnitStore& store = Store(L);
  std::vector<uint32_t> selected;
  for (const UserUnit* u : store.selection) selected.push_back(u->view.id);
  const CommandGraphVars& vars = GraphVars();
  const float clickScale = Looks().commandClickScale;   // (ui_CommandClickScale, 0xf57ce0)
  float best = std::numeric_limits<float>::infinity();  // (0x10c19e0: +inf, 0xbe3b50)
  for (const OrderGraph::Node& n : g.nodes) {
    if (n.command == 0xffffffffu) continue;
    float at[3], sx = 0, sy = 0, w = 0;
    NodePlace(n, at);
    if (!screenOf(at, &sx, &sy, &w) || !(w > 0)) continue;
    float d = std::sqrt((sx - mx) * (sx - mx) + (sy - my) * (sy - my)) * w;
    float r = n.size / w;  // (0x829a6d: held below by the maximum, then above by the minimum)
    if (!(vars.maxWaypointSize > r)) r = vars.maxWaypointSize;
    if (vars.minWaypointSize > r) r = vars.minWaypointSize;
    if (n.type == static_cast<int>(CommandType::Ferry)) d -= 0.1f;
    if (clickScale * r * w < d) continue;
    bool carriedBySelected = false;  // (0x829ad2: 0x831110, the selection against the order's units)
    for (uint32_t u : g.carriers[n.command]) carriedBySelected = carriedBySelected || std::find(selected.begin(), selected.end(), u) != selected.end();
    if (best > d || carriedBySelected) {
      best = d;
      g.hovered = n.command;
    }
  }
  return g.hovered;
}

uint32_t HoveredWaypoint(lua_State* L) {
  UserState* user = UserState::From(L);
  return user->units ? Store(L).graph.hovered : 0xffffffffu;
}

// --- clicks on a hovered waypoint ---
//
// Read from the FA exe by a helper of the ui chat (2026-10-19; the world view's HandleEvent 0x8704b6, run as FAF's copy
// 0x12903b8, the same there; CUIActionHandler's GetRightMouseButtonAction 0x81ec00 and GetLeftMouseButtonAction 0x81f7b0;
// SCommandModeData::HandleEvent 0x81fcd0):
// - The tips (0x870612 .. 0x8708af): every event the script's handler leaves to the view (its input not locked, +0x138)
//   clears +0x274 (ShowConvertToPatrolCursor) and, while the view holds the command graph (+0x20c) and a waypoint is
//   hovered whose order the session's table holds (0x8b5bb0), looks at that order:
//   - no selected unit carries it (0x8b4300 for each) and it is an Attack or FormAttack (0x8b4140: 10, 11): when the
//     right click or the left click there would give an Attack (0x81ec00 and 0x81f7b0 asked with no modifiers: their
//     action's +4, the order's RULEUCC bit, is 4), "<LOC Engine0007>Double left-click for coordinated attack" in the
//     command mode "order" (0x4207d0 on the mode's name), else "<LOC Engine0008>Double right-click ...";
//   - else a Move or FormMove (2, 4) that 0x81dd00 (MovesConvertibleAt) says yes to: "<LOC Engine0009>Left-click to
//     convert moves into patrol" in the command mode "order", else "<LOC Engine0010>Right-click ..."; and +0x274 is set.
//   Either is /lua/ui/uimain.lua StartCursorText(x, y, text, "ffffffff", -1, false) (0x83ecf0: the mouse's place on the
//   screen, session+0x4cc; the color by SCR_EncodeColor 0x4b2e60, "%08x"); every other such event StopCursorText()
//   (0x83edf0; its only caller). No option picks the button's word: the command mode does (in the mode "order" the
//   left click gives the mode's order, 0x81f8ff, and the right click ends the mode, action 7 at 0x81ed4e).
// - What gives the order: the left click in the command mode "order" (0x81f91c: the action's +4 the RULEUCC bit of the
//   mode's name), at the press (0x870edc -> 0x870310); the right click by what is under the cursor (RightClickOrder;
//   with no unit there an attack waypoint makes it an Attack, 0x81f513), at the release (0x870ff7 -> 0x8710ca). Both
//   actions keep the hovered order's id as they are made (+0x58, from the cursor info's +0x18: 0x81fbeb, 0x81f59b) and
//   the mouse's place on the screen (+0x28). A double click (event type 6): the right button's action is made again at
//   the second press and given at its release with the double flag (+0x144 == 6, 0x8710b8); the left button's is the
//   first press's, kept (+0x148), given again with the flag when it was an order (kind 1: 0x870c7a, +0x140 == 6).
// - An Attack (0x81fdad; the only branch that asks the double flag): with it, first ISSUE_RemoveLastCommand (0x8b1390
//   -> 0x8b1270: for each selected unit the last order of its own queue's copy goes, the stream's
//   RemoveCommandFromQueue(order, unit) and the copy's change, as 0x8b1220). On a unit (the cursor info's +0x10): with
//   the flag and a kept order (+0x58) that 0x81db40 says yes to (CoordinatedAttackOn), the new attack's issue data takes
//   that order's id as its second word (+4: the command stream's coordinated id) and "<LOC Engine0011>Coordinated
//   Attack!" shows (StartCursorText at +0x28, "ffff0000", 3 seconds, flashing); then ISSUE_Command (0x8b05e0). On the
//   ground (0x81ff17) neither is asked; that branch splits the selection for an aggressive move (0x81eb20), which is not
//   built: AttackClick sends the plain Attack there, as the order mode's click did before.
// - A Move (0x820661): with the kept order (+0x58) valid and 0x81dd00 saying yes (0x8207e6), no move is sent (nor the
//   factories' rally order): 0x81def0 (RestartQueuedCommandsFromHelper) turns the moves into a patrol and "<LOC
//   Engine0012>Patrol Initiated to location!" shows ("ff00ff00", 3 seconds, flashing). 0x81def0: Move becomes Patrol,
//   FormMove FormPatrol (0x81df23: 0x10 + 2 * (type != Move)); for each selected unit (living, with a queue) each order
//   of its queue's copy from the hovered one on, of the hovered one's type, gets the stream's SetCommandType(order,
//   type) (the sim driver's slot 0x78, message 17) and its copy the type at once (0x8b4ac0). "From the hovered one on"
//   is a flag set once for all the units (0x81df1e), so the units after the first that holds it have every order of
//   that type turned; as the copy changes at once, an order two units share is sent once.
// - The words (loc/US/strings_db.lua): Engine0007 "Double left-click for coordinated attack", Engine0008 "Double
//   right-click for coordinated attack", Engine0009 "Left-click to convert moves into patrol", Engine0010 "Right-click
//   to convert moves into patrol", Engine0011 "Coordinated Attack!", Engine0012 "Patrol Initiated to location!".
// - With FAF's scripts: its cursor script turns its ignore mode on in the Move and Attack order modes
//   (/lua/ui/controls/worldview.lua OnCursorMove, OnCursorAttackGround: EnableIgnoreMode, ui_CommandClickScale 0 and a
//   select tolerance that picks no unit), so there no waypoint is hovered and the Attack mode's click attacks the
//   ground: the left button's joins and conversions are met only with that mode off. In the other order modes (Patrol,
//   Guard, ...) the left button's tip shows as the original's does, and the click gives that mode's order.
// What the simulation makes of the coordinated id is the engine's (its IssueCommand reads it, CmdData; not used yet).
namespace {

// 0x81dd00 (the selection, an order): the order is a Move or FormMove, and each selected unit (living; not a unit or
// with no queue: passed over) is no POD and has more than one order, the order among them and not the last, all of the
// order's type. (An order not in the session's table: no, 0x81dd1e.)
bool MovesConvertibleAt(lua_State* L, uint32_t command) {
  UnitStore& store = Store(L);
  CommandView c;
  if (store.selection.empty() || !FindCommandView(L, command, &c, nullptr)) return false;
  const int type = c.type;
  if (type != static_cast<int>(CommandType::Move) && type != static_cast<int>(CommandType::FormMove)) return false;
  for (const UserUnit* u : store.selection) {
    if (u->gone || u->view.dead) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    if (InCategory(L, u, "POD")) return false;
    const std::vector<CommandView>& q = s.queue;
    if (q.size() <= 1 || q.back().id == command) return false;
    bool in = false;
    for (const CommandView& o : q) in = in || o.id == command;
    if (!in) return false;
    for (const CommandView& o : q)
      if (o.type != type) return false;
  }
  return true;
}

// 0x81db40 (the session, an order): the order is an Attack or FormAttack in the session's table and no selected unit
// (living: INFERRED for the unit's own two tests, slots +0x28 and +0x2c of its interface, not read) has it in its queue.
bool CoordinatedAttackOn(lua_State* L, uint32_t command) {
  if ((command & 0xff000000u) == 0xff000000u) return false;  // (0x81fea6)
  CommandView c;
  if (!FindCommandView(L, command, &c, nullptr)) return false;
  if (c.type != static_cast<int>(CommandType::Attack) && c.type != static_cast<int>(CommandType::FormAttack)) return false;
  for (const UserUnit* u : Store(L).selection) {
    if (u->gone || u->view.dead) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    for (const CommandView& o : s.queue)
      if (o.id == command) return false;
  }
  return true;
}

// ISSUE_RemoveLastCommand (0x8b1390 -> 0x8b1270): each selected unit's last order (its own queue's copy, slot 0x18;
// the last entry that holds one) is taken out: the command stream's RemoveCommandFromQueue(order, unit) (the sim
// driver's slot 0x80) and the copy drops it at once (UnitStore::removals). The copy here lags the original's by a
// beat: an order sent to the unit that its queue does not show yet is its last (UnitStore::lastSent).
void RemoveSelectionsLastOrders(lua_State* L) {
  UserState* user = UserState::From(L);
  UnitStore& store = Store(L);
  for (const UserUnit* u : store.selection) {  // (the selection's entities that are units, in its order: 0x8b13fc)
    if (u->gone) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;
    uint32_t last = s.queue.empty() ? 0xffffffffu : s.queue.back().id;
    auto sent = store.lastSent.find(u->view.id);
    if (sent != store.lastSent.end() && user->syncCount <= sent->second.sync + 10) {
      const uint32_t id = sent->second.command;
      bool shown = false, removed = false;
      for (const CommandView& c : s.queue) shown = shown || c.id == id;
      for (const UnitStore::Removal& r : store.removals) removed = removed || (r.unit == u->view.id && r.command == id);
      if (!shown && !removed) last = id;
    }
    if (last == 0xffffffffu) continue;
    Writer(L).RemoveCommandFromQueue(last, u->view.id);
    if (auto told = store.retreatOrders.find(u->view.id); told != store.retreatOrders.end() && told->second.order == last) told->second.taken = true;
    UnitStore::Removal r;
    r.unit = u->view.id, r.command = last, r.sync = user->syncCount;
    store.removals.push_back(r);
    store.orderedTick = 0xffffffffu;  // (a building's ghost goes with its order: SelectionForWorld)
    if (sent != store.lastSent.end() && sent->second.command == last) store.lastSent.erase(sent);
    Logf(LogLevel::Debug, "moho64ui: a double click's attack: the last order %u of unit %u taken out", last, u->view.id);
  }
  store.graph.builtSync = ~0ull;
}

}  // namespace

WaypointOffer HoveredWaypointOffer(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) return WaypointOffer::None;
  UnitStore& store = Store(L);
  const uint32_t hovered = store.graph.hovered;
  if ((hovered & 0xff000000u) == 0xff000000u) return WaypointOffer::None;  // (0x87062a)
  CommandView c;
  std::vector<uint32_t> carriers;
  if (!FindCommandView(L, hovered, &c, &carriers)) return WaypointOffer::None;  // (0x870651)
  bool carried = false;  // (0x8706c6: a selected unit carries it)
  for (const UserUnit* u : store.selection) carried = carried || std::find(carriers.begin(), carriers.end(), u->view.id) != carriers.end();
  if (!carried)
    return c.type == static_cast<int>(CommandType::Attack) || c.type == static_cast<int>(CommandType::FormAttack) ? WaypointOffer::JoinAttack
                                                                                                                  : WaypointOffer::None;
  return (c.type == static_cast<int>(CommandType::Move) || c.type == static_cast<int>(CommandType::FormMove)) && MovesConvertibleAt(L, hovered)
             ? WaypointOffer::ToPatrol
             : WaypointOffer::None;
}

bool AttackClick(lua_State* L, uint32_t under, const float at[3], uint32_t hovered, bool dbl, bool clear, bool ctrl, bool form,
                 float heading, float sx, float sy) {
  if (!UserState::From(L)->units) return false;
  if (dbl) RemoveSelectionsLastOrders(L);  // (0x81fdb9)
  if (under == 0xffffffffu) return IssueToSelection(L, "Attack", at[0], at[1], at[2], clear);  // (0x81ff17)
  uint32_t with = 0xffffffffu;
  if (dbl && CoordinatedAttackOn(L, hovered)) {  // (0x81fe9e .. 0x81fef1)
    with = hovered;
    StartCursorText(L, sx, sy, "<LOC Engine0011>Coordinated Attack!", 0xffff0000u, 3.0f, true);
    Logf(LogLevel::Debug, "moho64ui: a double click on the waypoint of attack %u: the attack is coordinated with it", hovered);
  }
  return IssueToSelectionAt(L, "Attack", under, clear, ctrl, form, heading, with);
}

bool ConvertMovesToPatrol(lua_State* L, uint32_t hovered, float sx, float sy) {
  UserState* user = UserState::From(L);
  if (!user->units || (hovered & 0xff000000u) == 0xff000000u) return false;  // (0x82078b)
  if (!MovesConvertibleAt(L, hovered)) return false;                        // (0x8207d9, 0x8207e6)
  UnitStore& store = Store(L);
  CommandView c;
  FindCommandView(L, hovered, &c, nullptr);
  const int from = c.type;
  const int to = static_cast<int>(from == static_cast<int>(CommandType::Move) ? CommandType::Patrol : CommandType::FormPatrol);
  // (INFERRED: the selection's units by their ids; the original goes through its selection set in that set's order,
  // which decides which unit comes first for the flag below)
  std::vector<const UserUnit*> units(store.selection.begin(), store.selection.end());
  std::sort(units.begin(), units.end(), [](const UserUnit* a, const UserUnit* b) { return a->view.id < b->view.id; });
  bool found = false;  // (0x81df1e: once, for all the units)
  int sent = 0;
  for (const UserUnit* u : units) {
    if (u->gone || u->view.dead) continue;
    UnitStateView s;
    if (!StateOf(L, u, &s)) continue;  // (the copy, with the types already changed: RetypeSentOrders)
    for (const CommandView& o : s.queue) {
      if (o.id == hovered) found = true;
      else if (!found) continue;
      if (o.type != from) continue;
      Writer(L).SetCommandType(o.id, to);
      store.retypes[o.id] = {to, user->syncCount};
      ++sent;
    }
  }
  store.graph.builtSync = ~0ull;
  StartCursorText(L, sx, sy, "<LOC Engine0012>Patrol Initiated to location!", 0xff00ff00u, 3.0f, true);
  Logf(LogLevel::Debug, "moho64ui: a click on the waypoint of move %u: the moves become a patrol (SetCommandType for %d order(s))", hovered,
       sent);
  return true;
}

// The script's function by its name in /lua/ui/uimain.lua, imported for each call (as SCR_Import and the lookup at
// 0x83ed31 .. 0x83ed56): its arguments are on the stack above `top + 1` (the traceback).
namespace {
void CallCursorText(lua_State* L, const char* fn, int top, int args) {
  lua_pushcfunction(L, ScriptTraceback);
  lua_insert(L, top + 1);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/uimain.lua");
  bool ok = lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1);
  if (ok) {
    lua_pushstring(L, fn);
    GetHostTable(L, -2);
    lua_remove(L, -2);
    ok = lua_isfunction(L, -1);
    if (ok) {
      lua_insert(L, top + 2);
      ok = lua_pcall(L, args, 0, top + 1) == 0;
      if (!ok)
        Logf(LogLevel::Warning, "Error running '/lua/ui/uimain.lua:%s': %s", fn, lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
    }
  }
  lua_settop(L, top);
}
}  // namespace

void StartCursorText(lua_State* L, float x, float y, const char* text, uint32_t color, float time, bool flash) {
  const int top = lua_gettop(L);
  char encoded[16];
  std::snprintf(encoded, sizeof encoded, "%08x", color);  // (SCR_EncodeColor 0x4b2e60)
  lua_pushnumber(L, x);
  lua_pushnumber(L, y);
  lua_pushstring(L, text);
  lua_pushstring(L, encoded);
  lua_pushnumber(L, time);
  lua_pushboolean(L, flash);
  CallCursorText(L, "StartCursorText", top, 6);
}

void StopCursorText(lua_State* L) { CallCursorText(L, "StopCursorText", lua_gettop(L), 0); }

bool BeginWaypointDrag(lua_State* L, uint32_t command) {
  if (command == 0xffffffffu) return false;
  if (!UserState::From(L)->HasSim() || FocusArmyNow(L) < 0) return false;  // (0x81f899: no focus army, no action 5)
  OrderGraph& g = Store(L).graph;
  g.drag = OrderGraph::Drag();
  g.drag.command = command;
  CommandView c;
  if (FindCommandView(L, command, &c, nullptr)) {
    g.drag.type = c.type, g.drag.blueprint = c.blueprint;
    if (c.hasPosition) {
      g.drag.hasFrom = true;
      for (int i = 0; i < 3; ++i) g.drag.from[i] = c.position[i];
    }
  }
  auto node = g.nodeOf.find(command);
  if (node != g.nodeOf.end() && node->second < static_cast<int>(g.nodes.size())) {
    g.drag.hasHome = true;
    NodePlace(g.nodes[static_cast<size_t>(node->second)], g.drag.home);
  }
  return true;
}

void MoveWaypointDrag(lua_State* L, const float at[3]) {
  if (Store(L).graph.drag.command != 0xffffffffu) MoveDraggedNode(L, at, false);
}

uint32_t ReleaseWaypointDrag(lua_State* L, const float at[3], const float playable[4]) {
  UnitStore& store = Store(L);
  OrderGraph& g = store.graph;
  const uint32_t command = g.drag.command;
  if (command == 0xffffffffu) return command;
  MoveDraggedNode(L, at, true);
  const bool fit = g.drag.fit;
  g.drag = OrderGraph::Drag();  // (the byte +0x1c cleared: the node follows its order again)
  g.builtSync = ~0ull;          // (worked out again: the node to its order's place, or where it was sent)
  if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) return command;  // (0x829bcd)
  CommandView c;
  std::vector<uint32_t> carriers;
  if (!FindCommandView(L, command, &c, &carriers)) return command;  // (0x829bc0: the order is gone)
  if (!fit) {  // (0x829cd7: a building where it cannot stand)
    Logf(LogLevel::Debug, "moho64ui: waypoint of order %u let go where its building cannot stand: no new target", command);
    return command;
  }
  // The place, held inside the playable rectangle less one (0x829d03 .. 0x829d7d).
  float x = at[0], z = at[2];
  if (!(playable[2] - 1 > x)) x = playable[2] - 1;
  if (playable[0] + 1 > x) x = playable[0] + 1;
  if (!(playable[3] - 1 > z)) z = playable[3] - 1;
  if (playable[1] + 1 > z) z = playable[1] + 1;
  StreamTarget t;
  float sent[3] = {x, at[1], z};
  uint32_t onto = 0xffffffffu;
  const UserUnit* ontoUnit = nullptr;
  if (c.entity != 0xffffffffu) {
    // An order on an entity: onto the nearest unit of that entity's army, none of the order's own (0x829dc0 ..
    // 0x829e94: the session's units, mask 0x100, by their place +0x84 / +0x8c). INFERRED: the units the player's
    // army knows of now (the session's table holds what the army sees); an entity that is no unit the interface
    // knows (a prop, a wreck) has no army among them, so nothing is sent (FAF's commandgraph.lua: "If the target
    // of an order is a prop, its node cannot be dragged").
    auto target = store.units.find(c.entity);
    if (target == store.units.end() || target->second->gone) return command;
    const int army = target->second->view.army;
    float nearest = std::numeric_limits<float>::infinity();
    for (const auto& entry : store.units) {
      const UserUnit* u = entry.second.get();
      if (u->gone || u->view.dead || u->view.army != army) continue;
      if (std::find(carriers.begin(), carriers.end(), u->view.id) != carriers.end()) continue;  // (0x8b4300)
      if (ReconBitsOf(L, u) == 0) continue;
      const float dx = x - u->view.position[0], dz = z - u->view.position[2];
      const float d = std::sqrt(dx * dx + dz * dz);
      if (nearest > d) nearest = d, ontoUnit = u;
    }
    if (!ontoUnit) return command;
    onto = ontoUnit->view.id;
    t.type = 1;
    t.entity = onto;
    for (int i = 0; i < 3; ++i) sent[i] = ontoUnit->view.position[i];
  } else if (c.type == static_cast<int>(CommandType::BuildMobile) && !c.blueprint.empty()) {
    // A building: its site snapped for its blueprint (0x829f50 / 0x829f5e; INFERRED the simulation's own
    // snapping, BuildSiteOf, is the same).
    bool free = true;
    float site[3];
    if (!UserState::From(L)->BuildSite(c.blueprint, sent, site, &free)) return command;
    for (int i = 0; i < 3; ++i) sent[i] = site[i];
    t.type = 2;
    t.pos = {site[0], site[1], site[2]};
  } else {
    t.type = 2;
    t.pos = {sent[0], sent[1], sent[2]};
  }
  // CWldSession's SetTarget (0x8b0ee0): with a focus army the target's place inside the playable rectangle
  // (0x86da60, by whole map units; skipped when the army's byte +0x170 is set, not read what that is); without one
  // no test (the press needed one, 0x81f899); a transport's load only onto a transport.
  if (!UserState::From(L)->HasSim()) return command;
  const int cx = static_cast<int>(sent[0]), cz = static_cast<int>(sent[2]);
  if (FocusArmyNow(L) >= 0 &&
      (cx < static_cast<int>(playable[0]) || cx >= static_cast<int>(playable[2]) || cz < static_cast<int>(playable[1]) || cz >= static_cast<int>(playable[3])))
    return command;
  if (const int own = FocusArmyNow(L) + 1; own > 0) {
    const UserState* user = UserState::From(L);
    for (const ArmyView& a : user->economyCopied ? user->armiesCopy : ArmyViews(*UserState::From(L)->LiveSim("a dragged order"))) {
      if (a.index != own || a.noRushTicks <= 0) continue;
      const float dx = a.start[0] + a.noRushOffset[0] - sent[0], dz = a.start[1] + a.noRushOffset[1] - sent[2];
      if (std::sqrt(dx * dx + dz * dz) > a.noRushRadius) return command;
    }
  }
  if (c.type == static_cast<int>(CommandType::TransportLoadUnits) &&
      (!ontoUnit || !(InCategory(L, ontoUnit, "FERRYBEACON") || InCategory(L, ontoUnit, "TRANSPORTATION") || InCategory(L, ontoUnit, "AIRSTAGINGPLATFORM"))))
    return command;
  Writer(L).SetCommandTarget(command, t);
  Store(L).RetreatTaken(command);
  OrderGraph::Retarget r;
  for (int i = 0; i < 3; ++i) r.at[i] = sent[i];
  r.entity = onto;
  r.sync = UserState::From(L)->syncCount;
  g.retargets[command] = r;
  Logf(LogLevel::Debug, "moho64ui: waypoint of order %u dragged: SetCommandTarget %s %.1f %.1f", command, onto != 0xffffffffu ? "onto a unit at" : "to",
       sent[0], sent[2]);
  return command;
}

void CancelWaypointDrag(lua_State* L) {
  OrderGraph& g = Store(L).graph;
  if (g.drag.command == 0xffffffffu) return;
  // (0x82a030: the node back to its order's place at once, count 1, its byte +0x1c cleared; here where it stood when
  // the drag began, until the graph is worked out again, as it is at once unless a beat runs on its own thread)
  auto node = g.nodeOf.find(g.drag.command);
  if (g.drag.hasHome && node != g.nodeOf.end() && node->second < static_cast<int>(g.nodes.size())) {
    OrderGraph::Node& n = g.nodes[static_cast<size_t>(node->second)];
    for (int i = 0; i < 3; ++i) n.sum[i] = g.drag.home[i];
    n.count = 1;
  }
  g.drag = OrderGraph::Drag();
  g.builtSync = ~0ull;
}

bool RemoveHoveredWaypointOrder(lua_State* L, bool shift, bool ctrl) {
  UserState* user = UserState::From(L);
  if (!user->units) return false;
  UnitStore& store = Store(L);
  const uint32_t command = store.graph.hovered;
  if ((command & 0xff000000u) == 0xff000000u || !shift || !ctrl) return false;  // (0x87100a .. 0x871027)
  if (!UserState::From(L)->HasSim() || FocusArmyNow(L) < 0) return false;  // (an observer, 0x896590: the kept order instead)
  // (0x871048: the order and its units; not found: nothing, and no other order either)
  CommandView c;
  std::vector<uint32_t> carriers;
  if (!FindCommandView(L, command, &c, &carriers)) return true;
  // One message per unit (0x871073 .. 0x87109c). INFERRED: in the order of the units' ids (the original goes through
  // the order's unit set in its own order; each message touches one unit's queue only).
  for (uint32_t unit : carriers) {
    Writer(L).RemoveCommandFromQueue(command, unit);
    UnitStore::Removal r;
    r.unit = unit, r.command = command, r.sync = user->syncCount;
    store.removals.push_back(r);
  }
  store.RetreatTaken(command);
  store.orderedTick = 0xffffffffu;  // (a building's ghost goes with its order: SelectionForWorld)
  store.graph.builtSync = ~0ull;  // (worked out again without it. INFERRED: at once; what marks the original's graph to
                                  // be worked out again is not read)
  Logf(LogLevel::Debug, "moho64ui: Shift+Ctrl right click on the waypoint of order %u: RemoveCommandFromQueue for %zu unit(s)", command,
       carriers.size());
  return true;
}

bool DraggedBuildingSite(lua_State* L, WorldGhost* site, float from[3]) {
  UserState* user = UserState::From(L);
  if (!user->units) return false;
  const OrderGraph::Drag& d = Store(L).graph.drag;
  if (d.command == 0xffffffffu || !d.moved || d.type != static_cast<int>(CommandType::BuildMobile) || d.blueprint.empty()) return false;
  site->blueprint = d.blueprint;
  for (int i = 0; i < 3; ++i) site->position[i] = d.at[i], from[i] = d.hasFrom ? d.from[i] : NAN;
  site->free = d.fit;
  site->placing = true;  // (under the cursor: drawn brighter than the ordered sites)
  return true;
}

namespace {
// Whether a blueprint builds anything (its Economy.BuildableCategory names a set): only such a unit's own restrictions
// count (GetUnitCommandData takes them off what its blueprint builds), so only such a unit's are copied.
bool Builds(lua_State* L, UnitStore& store, const std::string& blueprint) {
  auto known = store.builders.find(blueprint);
  if (known != store.builders.end()) return known->second;
  bool builds = false;
  const int top = lua_gettop(L);
  PushBlueprint(L, blueprint);
  if (lua_istable(L, -1)) {
    lua_pushstring(L, "Economy");
    lua_gettable(L, -2);
    if (lua_istable(L, -1)) {
      lua_pushstring(L, "BuildableCategory");
      lua_gettable(L, -2);
      builds = lua_istable(L, -1) && luaL_getn(L, -1) > 0;
    }
  }
  lua_settop(L, top);
  store.builders[blueprint] = builds;
  return builds;
}

// The copies the interface reads while a beat runs on its own thread, made again at each beat's sync (no beat runs
// then: nothing waits), as the original's interface holds its own copy of every unit's synced data (its UserUnits,
// brought up to date from the beat's sync by CWldSession::DoBeat 0x894c00) and never asks the running simulation:
// - every unit's recon bits for the focus army (ReconBitsOf: the hover, the right click, the cursor);
// - the focus army's restricted blueprints (GetUnitCommandData);
// - a unit's state (StateOf: the panels, the toggles, the queues an order is noted in) and, for a builder, its own
//   restrictions (RestrictionsOf): for each unit new since the last sync, each one asked in the last kWarmSyncs syncs
//   or selected, and a round of the others, kCopyRound a sync, from where the last round stopped. So no unit is
//   without a copy when a beat runs, and the copies the interface reads are this sync's.
// Ours (INFERRED: the original copies every unit whole at every beat; at ~0.7 us a unit's state, measured 2026-11-03
// with 150 units, that is ~3 ms a beat with 4,000): a unit nobody asked lately has a copy from at most
// (units / kCopyRound) syncs back when it is first asked during a beat, this sync's from the next sync on. Between
// beats (no beat running) StateOf and RestrictionsOf read the simulation as before when their copy is older.
// (a jammer's false blip, FakeBlipViews: the family of its id)
bool IsFalseBlip(uint32_t id) { return id >> 28 == 3; }
const uint64_t kWarmSyncs = 50;
const size_t kCopyRound = 300;
// `ready`: the states read on the beats' thread for this sync (nullptr: none), in which the units asked for lie by
// rising id; and at the end what the next sync is expected to need (ReadyUnitViews::asked).
void RefreshUnitCopies(lua_State* L, Sim& sim, UnitStore& store, int viewsReconArmy, std::vector<ReadyUnitViews::State>* ready,
                       std::vector<ReadyUnitViews::Asked>* next) {
  const uint64_t now = UserState::From(L)->syncCount;
  const int focus = sim.focusArmy;
  // (each unit's view of this sync holds the focus army's recon when it was taken for that army: RefreshUserUnits)
  const bool reconInViews = focus >= 0 && viewsReconArmy == focus + 1;
  store.armyRestrictedCopy = RestrictedBlueprints(sim, focus + 1);
  store.armyRestrictedCopied = true;
  const std::set<const UserUnit*> selected(store.selection.begin(), store.selection.end());
  auto builds = [&](UserUnit* u) {
    if (u->builds < 0) u->builds = Builds(L, store, u->view.blueprint) ? 1 : 0;
    return u->builds == 1;
  };
  auto copy = [&](UserUnit* u) {
    ReadyUnitViews::State* s = nullptr;
    if (ready) {
      auto at = std::lower_bound(ready->begin(), ready->end(), u->view.id, [](const ReadyUnitViews::State& a, uint32_t id) { return a.id < id; });
      if (at != ready->end() && at->id == u->view.id) s = &*at;
    }
    if (s && s->there) {  // (taken once: it holds the unit's old copy then)
      std::swap(u->stateCopy, s->state), u->stateSync = u->stateHas = now, s->there = false;
    } else {
      ++store.viewsCheck.statesHere;
      if (UnitStateOf(sim, u->view.id, &u->stateCopy)) u->stateSync = u->stateHas = now;
    }
    if (!builds(u)) return;
    if (s && s->restrictions) u->restrictedCopy.swap(s->restricted), s->restrictions = false;
    else u->restrictedCopy = UnitRestrictedBlueprints(sim, u->view.id);
    u->restrictedSync = now;
  };
  if (next) next->clear();
  auto warm = [&](const UserUnit* u, uint64_t sync) { return sync - u->askedSync <= kWarmSyncs || sync - u->restrictedAskedSync <= kWarmSyncs; };
  for (auto& [id, u] : store.units) {
    if (IsFalseBlip(id)) {  // (it has no state to ask for)
      u->reconCopy = u->view.recon, u->stateSync = u->stateHas = now;
      continue;
    }
    // (as ReconOf was asked: none for an observer)
    u->reconCopy = focus < 0 ? 0xf : reconInViews ? u->view.recon : ReconOf(sim, focus + 1, id);
    const bool picked = !selected.empty() && selected.count(u.get());
    if (u->stateSync == ~0ull || warm(u.get(), now) || picked) copy(u.get());
    if (next && (picked || warm(u.get(), now + 1))) next->push_back({id, builds(u.get())});
  }
  size_t round = 0;
  auto it = store.units.lower_bound(store.copyRoundFrom);
  for (size_t seen = 0; seen < store.units.size() && round < kCopyRound; ++seen) {
    if (it == store.units.end()) it = store.units.begin();
    UserUnit* u = it->second.get();
    ++it;
    if (u->stateSync != now) copy(u), ++round;
  }
  store.copyRoundFrom = it == store.units.end() ? 0 : it->first;
  if (!next) return;
  // (the next round's: from there on, less those already asked for)
  const size_t kept = next->size();
  round = 0;
  for (size_t seen = 0; seen < store.units.size() && round < kCopyRound; ++seen) {
    if (it == store.units.end()) it = store.units.begin();
    const uint32_t id = it->first;
    UserUnit* u = it->second.get();
    ++it;
    if (IsFalseBlip(id)) continue;
    if (std::binary_search(next->begin(), next->begin() + static_cast<std::ptrdiff_t>(kept), ReadyUnitViews::Asked{id, false},
                           [](const ReadyUnitViews::Asked& a, const ReadyUnitViews::Asked& b) { return a.id < b.id; }))
      continue;
    next->push_back({id, builds(u)}), ++round;
  }
  std::sort(next->begin(), next->end(), [](const ReadyUnitViews::Asked& a, const ReadyUnitViews::Asked& b) { return a.id < b.id; });
}
}  // namespace

void UnitStore::ViewsCheck::Say(const char* when) const {
  Logf(LogLevel::Info,
       "moho64ui: views check (%s): %llu syncs with the beats' thread's views (ticks %u..%u), %llu views compared, %llu "
       "differ (%llu the same bits with a NaN in them); %llu recons compared, %llu differ; %llu views out of id order; %llu "
       "syncs with views taken here; %llu states of the beats' thread compared, %llu differ; %llu states read at the sync",
       when, static_cast<unsigned long long>(readySyncs), firstTick, lastTick, static_cast<unsigned long long>(views),
       static_cast<unsigned long long>(viewMismatches), static_cast<unsigned long long>(sameNaN), static_cast<unsigned long long>(recons),
       static_cast<unsigned long long>(reconMismatches), static_cast<unsigned long long>(outOfOrder),
       static_cast<unsigned long long>(hereSyncs), static_cast<unsigned long long>(states), static_cast<unsigned long long>(stateMismatches),
       static_cast<unsigned long long>(statesHere));
}

// Whether two reads of a unit's state are the same, every field, numbers by their bits (a field new in the engine's
// structs makes the lists below not compile: add it here).
bool SameBits(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; }
bool SameOrders(const std::vector<CommandView>& a, const std::vector<CommandView>& b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const CommandView& x, const CommandView& y) {
    const auto& [id, type, has, place, entity, blueprint, count] = x;
    const auto& [id2, type2, has2, place2, entity2, blueprint2, count2] = y;
    return id == id2 && type == type2 && has == has2 && std::memcmp(place, place2, sizeof place) == 0 && entity == entity2 && blueprint == blueprint2 &&
           count == count2;
  });
}
bool SameState(const UnitStateView& x, const UnitStateView& y) {
  const auto& [a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19, a20, a21, a22, a23, a24, a25, a26, a27, a28, a29, a30,
               a31, a32, a33, a34, a35, a36] = x;
  const auto& [b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12, b13, b14, b15, b16, b17, b18, b19, b20, b21, b22, b23, b24, b25, b26, b27, b28, b29, b30,
               b31, b32, b33, b34, b35, b36] = y;
  return a1 == b1 && a3 == b3 && a5 == b5 && a6 == b6 && a7 == b7 && a8 == b8 && a9 == b9 && a10 == b10 && a11 == b11 && a12 == b12 &&
         a13 == b13 && a14 == b14 && a15 == b15 && a16 == b16 && a17 == b17 && a18 == b18 && a19 == b19 && a22 == b22 && a23 == b23 &&
         a24 == b24 && a25 == b25 && a26 == b26 && a27 == b27 && a28 == b28 && a30 == b30 && a31 == b31 && SameOrders(a2, b2) &&
         SameOrders(a4, b4) && SameBits(a20, b20) && SameBits(a21, b21) && SameBits(a36, b36) && std::memcmp(a32, b32, sizeof a32) == 0 &&
         std::memcmp(a33, b33, sizeof a33) == 0 && std::memcmp(a34, b34, sizeof a34) == 0 && std::memcmp(a35, b35, sizeof a35) == 0 &&
         std::equal(a29.begin(), a29.end(), b29.begin(), b29.end(),
                    [](const auto& p, const auto& q) { return p.first == q.first && SameBits(p.second, q.second); });
}

// (the fields in which two views of a unit differ, named, for the check's log; "" when none does. Floats compared by
// their bits: a NaN is the same NaN, which UnitView's operator== takes for a difference; seen 2026-12-05 in replay 42
// from tick 21786 on, unit 5243359's workProgress a NaN in both)
std::string ViewDifference(const UnitView& a, const UnitView& b) {
  std::string out;
  auto note = [&](const char* name, bool same, double x = 0, double y = 0) {
    if (same) return;
    char buf[96];
    std::snprintf(buf, sizeof buf, " %s (%g / %g)", name, x, y);
    out += buf;
  };
  auto bits = [](float x, float y) { return std::memcmp(&x, &y, sizeof x) == 0; };
  auto arrays = [](const auto& x, const auto& y) { return std::memcmp(x, y, sizeof x) == 0; };
  note("id", a.id == b.id, a.id, b.id);
  note("blueprint", a.blueprint == b.blueprint);
  note("army", a.army == b.army, a.army, b.army);
  note("position", arrays(a.position, b.position), a.position[0], b.position[0]);
  note("orientation", arrays(a.orientation, b.orientation), a.orientation[3], b.orientation[3]);
  note("health", bits(a.health, b.health), a.health, b.health);
  note("maxHealth", bits(a.maxHealth, b.maxHealth), a.maxHealth, b.maxHealth);
  note("fractionComplete", bits(a.fractionComplete, b.fractionComplete), a.fractionComplete, b.fractionComplete);
  note("workProgress", bits(a.workProgress, b.workProgress), a.workProgress, b.workProgress);
  note("dead", a.dead == b.dead, a.dead, b.dead);
  note("beingBuilt", a.beingBuilt == b.beingBuilt, a.beingBuilt, b.beingBuilt);
  note("selectable", a.selectable == b.selectable, a.selectable, b.selectable);
  note("paused", a.paused == b.paused, a.paused, b.paused);
  note("refreshUI", a.refreshUI == b.refreshUI, a.refreshUI, b.refreshUI);
  note("queueLength", a.queueLength == b.queueLength, a.queueLength, b.queueLength);
  note("headCommand", a.headCommand == b.headCommand, a.headCommand, b.headCommand);
  note("commandCaps", a.commandCaps == b.commandCaps, a.commandCaps, b.commandCaps);
  note("toggleCaps", a.toggleCaps == b.toggleCaps, a.toggleCaps, b.toggleCaps);
  note("scriptBits", a.scriptBits == b.scriptBits, a.scriptBits, b.scriptBits);
  note("layer", a.layer == b.layer, a.layer, b.layer);
  note("attached", a.attached == b.attached, a.attached, b.attached);
  note("attachedCount", a.attachedCount == b.attachedCount, a.attachedCount, b.attachedCount);
  note("parent", a.parent == b.parent, a.parent, b.parent);
  note("attachedUnits", a.attachedUnits == b.attachedUnits, static_cast<double>(a.attachedUnits.size()), static_cast<double>(b.attachedUnits.size()));
  note("creator", a.creator == b.creator, a.creator, b.creator);
  note("mesh", a.mesh == b.mesh);
  note("hasShield", a.hasShield == b.hasShield, a.hasShield, b.hasShield);
  note("shieldRatio", bits(a.shieldRatio, b.shieldRatio), a.shieldRatio, b.shieldRatio);
  note("recon", a.recon == b.recon, a.recon, b.recon);
  note("scrollPrev", arrays(a.scrollPrev, b.scrollPrev), a.scrollPrev[0], b.scrollPrev[0]);
  note("scroll", arrays(a.scroll, b.scroll), a.scroll[0], b.scroll[0]);
  note("intel", arrays(a.intel, b.intel));
  note("categoryIndex", a.categoryIndex == b.categoryIndex, a.categoryIndex, b.categoryIndex);
  note("weapons", a.weapons.size() == b.weapons.size() && std::equal(a.weapons.begin(), a.weapons.end(), b.weapons.begin(), [&](const WeaponView& x, const WeaponView& y) {
         return x.layerCaps == y.layerCaps && bits(x.minRadius, y.minRadius) && bits(x.maxRadius, y.maxRadius) && x.disallow == y.disallow &&
                x.onlyAllow == y.onlyAllow;
       }), static_cast<double>(a.weapons.size()), static_cast<double>(b.weapons.size()));
  note("autoSurfaceMode", a.autoSurfaceMode == b.autoSurfaceMode, a.autoSurfaceMode, b.autoSurfaceMode);
  return out;
}

// MOHO64UI_VIEWS_CHECK=1: the views RefreshUserUnits goes by (`ready`: the beats' thread's) against the simulation's
// now, field by field, and their recon against ReconOf; counted (UnitStore::ViewsCheck). Before the walk: it swaps them.
// So too the states (`states`: the beats' thread's, nullptr without).
void CheckViews(Sim& sim, UnitStore& store, const std::vector<UnitView>& views, int reconArmy, bool ready,
                const std::vector<ReadyUnitViews::State>* states) {
  UnitStore::ViewsCheck& c = store.viewsCheck;
  for (size_t i = 1; i < views.size(); ++i)
    if (views[i].id <= views[i - 1].id) ++c.outOfOrder;
  if (ready) {
    static std::vector<UnitView> fresh;
    UnitViews(sim, reconArmy, &fresh);
    if (!c.readySyncs) c.firstTick = sim.tick();
    c.lastTick = sim.tick();
    ++c.readySyncs;
    c.views += views.size();
    if (fresh.size() != views.size()) {
      c.viewMismatches += std::max(fresh.size(), views.size());
      Logf(LogLevel::Warning, "moho64ui: views check: tick %u: %zu views from the beats' thread, %zu now", sim.tick(), views.size(), fresh.size());
    } else {
      for (size_t i = 0; i < views.size(); ++i)
        if (!(views[i] == fresh[i])) {
          const std::string d = ViewDifference(views[i], fresh[i]);
          if (d.empty()) {
            ++c.sameNaN;  // (the same bits: a NaN in both)
          } else if (++c.viewMismatches <= 20) {
            Logf(LogLevel::Warning, "moho64ui: views check: tick %u: the view of unit %u differs from the simulation's now:%s", sim.tick(),
                 views[i].id, d.c_str());
          }
        }
    }
  } else {
    ++c.hereSyncs;
  }
  if (states)
    for (const ReadyUnitViews::State& s : *states) {
      UnitStateView fresh;
      const bool there = UnitStateOf(sim, s.id, &fresh);
      ++c.states;
      const bool same = there == s.there && (!there || SameState(fresh, s.state)) && (!s.restrictions || s.restricted == UnitRestrictedBlueprints(sim, s.id));
      if (!same && ++c.stateMismatches <= 20)
        Logf(LogLevel::Warning, "moho64ui: views check: tick %u: the state of unit %u differs from the simulation's now", sim.tick(), s.id);
    }
  if (reconArmy >= 1)
    for (const UnitView& v : views) {
      ++c.recons;
      if (v.recon != ReconOf(sim, reconArmy, v.id) && ++c.reconMismatches <= 20)
        Logf(LogLevel::Warning, "moho64ui: views check: tick %u: unit %u's recon %u, ReconOf %u", sim.tick(), v.id, v.recon,
             ReconOf(sim, reconArmy, v.id));
    }
  if ((c.readySyncs + c.hereSyncs) % 1000 == 0) c.Say("so far");
}

// After a beat: the units' names as the simulation has them, every army's (FAF's script names each commander after its
// player). A unit that died keeps the name it had.
void TakeCustomNames(lua_State* L, const Sim& sim, UnitStore& store) {
  std::swap(store.named, store.namedBefore);
  NamedUnits(sim, &store.named);
  if (store.named.empty() && store.namedBefore.empty() && store.typedNames.empty()) return;
  auto alive = [&](uint32_t id) -> UserUnit* {
    auto it = store.units.find(id);
    return it == store.units.end() || it->second->gone || it->second->view.dead ? nullptr : it->second.get();
  };
  for (const auto& [id, name] : store.namedBefore)
    if (UserUnit* u = alive(id)) u->customName.clear();
  for (const auto& [id, name] : store.named)
    if (UserUnit* u = alive(id)) u->customName = name;
  const uint64_t now = UserState::From(L)->syncCount;
  for (auto it = store.typedNames.begin(); it != store.typedNames.end();) {
    const uint32_t id = it->first;
    auto has = std::find_if(store.named.begin(), store.named.end(), [&](const auto& n) { return n.first == id; });
    const std::string theirs = has == store.named.end() ? std::string() : has->second;
    const bool waits = theirs != it->second.name && now < it->second.until;
    if (UserUnit* u = alive(id)) u->customName = waits ? it->second.name : theirs;
    it = waits ? std::next(it) : store.typedNames.erase(it);
  }
}

// UserUnit::AddToSelectionSet (FA exe 0x8bff30): the unit joins the selection set `name`, then the game's script hears
// of it, /lua/ui/game/selection.lua AddUnitToSelectionSet(name, unit), which keeps it or takes it out again.
static void AddToSelectionSet(lua_State* L, UserUnit* u, const std::string& name) {
  if (std::find(u->selectionSets.begin(), u->selectionSets.end(), name) == u->selectionSets.end()) u->selectionSets.push_back(name);
  const int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/selection.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "AddUnitToSelectionSet");
    GetHostTable(L, -2);
    if (lua_isfunction(L, -1)) {
      lua_pushstring(L, name.c_str());
      PushObject(L, u);
      if (lua_pcall(L, 2, 0, top + 1) != 0) LogScriptError(lua_isstring(L, -1) ? lua_tostring(L, -1) : "(error object is not a string)");
    }
  }
  lua_settop(L, top);
}

// After a beat: the interface's units follow the simulation's.
void RefreshUserUnits(lua_State* L) {
  Sim* sim = TheSim(L);
  if (!sim) return;
  UnitStore& store = Store(L);
  // The units' views: those the beats' thread took after this beat when they are there (ReadyUnitViews: taken once),
  // else the simulation's now; either way with the focus army's recon (RefreshUnitCopies).
  ReadyUnitViews* ready = UserState::From(L)->config().readyViews;
  const bool useReady = ready && ready->fresh && ready->sim == sim && ready->tick == sim->tick();
  if (ready) ready->fresh = false;
  std::vector<UnitView>& views = useReady ? ready->views : store.viewsHere;
  const int reconArmy = useReady ? ready->reconArmy : sim->focusArmy + 1;
  if (!useReady) UnitViews(*sim, reconArmy, &views);
  static const bool check = std::getenv("MOHO64UI_VIEWS_CHECK") != nullptr;
  std::vector<ReadyUnitViews::State>* states = useReady ? &ready->states : nullptr;
  if (check) CheckViews(*sim, store, views, reconArmy, useReady, states);
  CategorySets(*sim, store.categorySets.size(), &store.categorySets);  // (only the new ones: the table only grows)
  // The false blips the focus army holds of enemy jammers, behind the units (their ids lie above every unit's): to the
  // interface a blip like any other (READ 2026-12-31: every unit not of the focus army reaches the original's interface as
  // a blip, 0x5bee40, and nothing tells a false one apart) until the army knows it for one: then it has no icon (0x85bb15)
  // and the mouse does not find it (0x86fa19).
  if (sim->focusArmy >= 0) {
    FakeBlipViews(*sim, sim->focusArmy + 1, &store.fakesHere);
    const SimBlueprints* const bps = SimBlueprints::From(L);
    for (const FakeBlipView& f : store.fakesHere) {
      // (nor one that no radar holds at the moment: it has no icon either, and its place moves on with its jammer's)
      if ((f.recon & kReconKnownFake) || !(f.recon & (kReconRadar | kReconSonar | kReconOmni | kReconSeenNow))) continue;
      UnitView v;
      v.id = f.id, v.blueprint = f.blueprint, v.army = f.army, v.layer = f.layer, v.recon = f.recon;
      std::memcpy(v.position, f.position, sizeof v.position);
      std::memcpy(v.orientation, f.orientation, sizeof v.orientation);
      if (const BlueprintInfo* bp = bps ? bps->Find(f.blueprint) : nullptr) v.categoryIndex = bp->entityIndex;
      if (const Entity* blip = sim->FindEntityById(f.id)) v.health = blip->health, v.maxHealth = blip->maxHealth;  // (its jammer's)
      views.push_back(std::move(v));
    }
  }
  // (A unit without a view is gone: marked in the walk below as it is passed by; before it only when the views are out
  // of order.)
  bool rising = true;
  for (size_t i = 1; i < views.size() && rising; ++i) rising = views[i - 1].id < views[i].id;
  if (!rising)
    for (auto& [id, u] : store.units) u->gone = true;
  // (A unit whose id went to another unit is kept aside until the selection has let go of it: the
  // selection holds the units themselves.)
  std::vector<std::unique_ptr<UserUnit>> retired;
  std::vector<UserUnit*> newCreator;  // (units whose creator changed: UserUnit::AddToSelectionSet below)
  std::vector<UserUnit*> nowAttached;  // (units that hang on something since this beat: they leave the selection, below)
  // Each view is swapped into its unit, not copied: `views` keeps the unit's old view, whose memory the engine's next
  // fill reuses, and is not read after the walk. The views come in id order (UnitViews: the store's order too; none out
  // of it in replay 42's 23,740 ticks, the views check), so the store is walked beside them instead of looked up per
  // unit; a view out of that order is looked up. (The walk late in replay 42, ~3,000 units, in a window on CPUs 16-31:
  // 2.19 -> 1.82 ms median, measured 2026-12-05; INFERRED: what is left is mostly touching each unit's view where it
  // lies in memory.)
  auto at = store.units.begin();
  uint32_t lastId = 0;
  store.damaged.clear();
  for (size_t i = 0; i < views.size(); ++i) {
    UnitView& v = views[i];
    if (i && v.id <= lastId) at = store.units.lower_bound(v.id);
    lastId = v.id;
    for (; at != store.units.end() && at->first < v.id; ++at)
      if (rising) at->second->gone = true;
    if (at == store.units.end() || at->first != v.id) at = store.units.emplace_hint(at, v.id, nullptr);
    auto& slot = at->second;
    ++at;
    if (slot && slot->view.blueprint != v.blueprint) {  // the id went to another unit
      slot->gone = true;
      retired.push_back(std::move(slot));
    }
    uint32_t oldCreator = 0xffffffffu;
    if (!slot) {
      slot = std::make_unique<UserUnit>();
      std::swap(slot->view, v);
      MakeTable(L, slot.get());
    } else {
      oldCreator = slot->view.creator;
      if (!slot->view.attached && v.attached) nowAttached.push_back(slot.get());
      if (v.health < slot->view.health && v.army == reconArmy) store.damaged.emplace_back(slot.get(), slot->view.health);
      std::swap(slot->view, v);
    }
    slot->gone = false;
    if (slot->view.creator != oldCreator && slot->view.creator != 0xffffffffu) newCreator.push_back(slot.get());
  }
  if (rising)
    for (; at != store.units.end(); ++at) at->second->gone = true;
  TakeCustomNames(L, *sim, store);
  // A unit made by a factory joins the factory's control groups (FA exe UserUnit::UpdateUnitData 0x8c0750: when the
  // unit's creator changes and the creator is a FACTORY, UserUnit::AddToSelectionSet 0x8bff30): each of the
  // factory's selection sets is added to the unit, then the game's script hears of it,
  // /lua/ui/game/selection.lua AddUnitToSelectionSet(name, unit), which keeps it or takes it out again by the
  // player's options (FAF: "add to factory control group"; buildings always, so an upgrade keeps its group).
  for (UserUnit* u : newCreator) {
    auto f = store.units.find(u->view.creator);
    if (f == store.units.end() || f->second->gone || !InCategory(L, f->second.get(), "FACTORY")) continue;
    const std::vector<std::string> sets = f->second->selectionSets;
    for (const std::string& name : sets) AddToSelectionSet(L, u, name);
  }
  // A selected unit that went with its upgrade made hands its place in the selection and its selection sets to the unit
  // it became (FA exe, the UserUnit's destructor 0x8bf9b0, READ 2026-12-15: when UserUnit+0x1d8, the unit it was
  // upgraded to (SSTIUnitVariableData+0x40; Unit::SetUpgradedTo 0x5f5560), is not 0xf0000000 (0x8bfa49), the unit is in
  // the session's selection (0x8bfa5a .. 0x8bfa88) and the new unit is there (0x8bfa8a .. 0x8bfab7): the selection with
  // the new unit added is set, CWldSession::SetSelection 0x8bfad1, which ends the command mode, a unit added; then
  // AddToSelectionSet(new, old) 0x8bff30 gives the new unit each of the old one's sets (old+0x3d0), telling the script).
  // An unselected unit hands nothing over (a factory's sets reach the unit it became through the creator, above). The
  // destructor runs as the orphan is deleted, after OnSync (DoBeat 0x895635 > 0x8950a3): the list is taken here, where
  // the old unit is still in the store, and handed over in CheckForNecessaryUIRefresh. The engine lists a unit in the
  // beat it went (UpgradeHandOvers, ui request 98); one whose unit is not gone yet here waits.
  store.handedOver.clear();
  if (ready && !ready->handOvers.empty()) {
    std::vector<std::pair<uint32_t, uint32_t>> waiting;
    for (const auto& [from, to] : ready->handOvers) {
      auto o = store.units.find(from);
      if (o == store.units.end()) continue;
      UserUnit* old = o->second.get();
      if (!old->gone) {
        waiting.emplace_back(from, to);
        continue;
      }
      if (std::find(store.selection.begin(), store.selection.end(), old) == store.selection.end()) continue;
      auto n = store.units.find(to);
      if (n == store.units.end() || n->second->gone) continue;  // (the new unit may be gone or going: the engine)
      store.handedOver.emplace_back(n->second.get(), old->selectionSets);
    }
    ready->handOvers.swap(waiting);
  }
  // Units that are gone leave the selection without a word, then the store: the original's selection is a set of weak
  // references, and an entity the beat's sync destroys is orphaned (CWldSession::DoBeat 0x894c00 .. 0x894c84) and,
  // where the player sees it, deleted that beat (UserEntity::OrphanUpdate 0x8b9670 from 0x895635); its empty entry is
  // dropped as the set is next walked (0x66a330 -> 0x66a550), so neither the old selection nor `removed` names it.
  // The script hears of the smaller selection after OnSync (CheckForNecessaryUIRefresh); a dead unit leaves there too.
  // (Not built: the original keeps the orphan of a unit the player does not see, an enemy's under the fog, and with it
  // its place in the selection, until the player sees the place, 0x8b9694 .. 0x8b96a7; ours drops it at once.)
  store.selection.erase(std::remove_if(store.selection.begin(), store.selection.end(), [](const UserUnit* u) { return u->gone; }),
                        store.selection.end());
  // A unit that hangs on something since this beat (loaded, docked: a drone back on its commander or station) leaves the
  // selection (UserUnit::UpdateUnitData 0x8c0750: SSTIUnitVariableData+0xa, UserUnit+0x1a2, off before and on now ->
  // DeselectFromSessionSelection 0x8c06a0, which calls CWldSession::SetSelection without it). The original does it
  // there and then; here it leaves as a gone unit does, and the script hears of the smaller selection with
  // CheckForNecessaryUIRefresh after OnSync (INFERRED to come to the same for the panels), where it is named as removed
  // and ends the command mode, as the original's SetSelection does.
  store.loadedOff.clear();
  for (UserUnit* u : nowAttached) {
    auto at = std::find(store.selection.begin(), store.selection.end(), u);
    if (at == store.selection.end()) continue;
    store.selection.erase(at);
    if (!u->gone) store.loadedOff.push_back(u);
  }
  for (auto& old : retired) old->UnbindLua();
  retired.clear();
  for (auto it = store.units.begin(); it != store.units.end();) {
    if (it->second->gone) {
      it->second->UnbindLua();
      it = store.units.erase(it);
    } else {
      ++it;
    }
  }
  // (the copies first: the shown factory's queue is then this sync's, not one sync back while a beat runs)
  static const bool here = std::getenv("MOHO64UI_VIEWS_HERE") != nullptr;  // (nothing is read on the beats' thread then: nothing to ask for)
  RefreshUnitCopies(L, *sim, store, reconArmy, states, ready && !here ? &ready->asked : nullptr);
  ReportQueueChange(L);
}

// The game's script hears of each unit of the focus army that lost health since the last sync:
// /lua/ui/game/gamemain.lua OnFocusArmyUnitDamaged(unit), from which its UserMusic.lua counts up to the battle music (FA
// exe, READ 2026-12-24: UserEntity::UpdateEntityData 0x8b8fb2 .. 0x8b8ff5, a UserUnit whose old health is above the
// beat's and whose army is the session's focus army, calls vt+0x38, UserUnit::NotifyFocusArmyUnitDamaged 0x8c1350: one
// call a unit and beat, an error logged as a warning). After the beat's own numbers are here (GameTick is this beat's,
// as in the original, which sets the session's tick first, 0x8945a3) and before OnSync. The script is looked up once a
// sync, not once a unit.
void ReportDamagedUnits(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) return;
  std::vector<std::pair<UserUnit*, float>> damaged;
  damaged.swap(Store(L).damaged);  // (a script's own doing in the call cannot change the list under the walk)
  if (damaged.empty()) return;
  const int top = lua_gettop(L);
  lua_pushcfunction(L, ScriptTraceback);
  lua_getglobal(L, "import");
  lua_pushstring(L, "/lua/ui/game/gamemain.lua");
  if (lua_pcall(L, 1, 1, top + 1) == 0 && lua_istable(L, -1)) {
    lua_pushstring(L, "OnFocusArmyUnitDamaged");
    GetHostTable(L, -2);
    const int fn = lua_gettop(L);
    if (lua_isfunction(L, fn))
      for (auto [u, before] : damaged) {
        // (During the call the unit has the health it had before: the original tells it at 0x8b8ff5 and takes the new
        // values after, 0x8b9038.)
        const float now = u->view.health;
        u->view.health = before;
        lua_pushvalue(L, fn);
        PushObject(L, u);
        if (lua_pcall(L, 1, 0, top + 1) != 0)
          Logf(LogLevel::Warning, "Error running '/lua/ui/game/gamemain.lua:OnFocusArmyUnitDamaged': %s",
               lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
        u->view.health = now;
        lua_settop(L, fn);
      }
  }
  lua_settop(L, top);
}

// CWldSession::CheckForNecessaryUIRefresh (FA exe 0x8943e0, READ 2026-10-21), once a beat, after the beat's OnSync()
// (CWldSession::DoBeat runs OnSync at 0x8950a3, this at 0x89570a, near its end). Over the selection: a unit whose copy
// of the entity's synced data asks for a refresh (UserEntity::RequiresUIRefresh, vt+0x2c 0x8b8530: byte +0x72, the
// copy at +0x50 (UpdateEntityData 0x8b9038) of SSTIEntityVariableData +0x22, the simulation's entity+0x9a, set by
// Entity:RequestRefreshUI 0x68bb60 and Entity::Kill 0x679ad8: UnitView::refreshUI) makes it refresh (0x89446e ..
// 0x89447b); the units not dead (var data +0x21, entity+0x99, which Entity::Kill sets at 0x679ade: UnitView::dead;
// 0x89447d) make the new selection. It is set (CWldSession::SetSelection, its script told even when nothing changes)
// when one asked, when the selection is smaller than SetSelection left it (a unit gone: RefreshUserUnits), or when a
// dead unit is left out (0x8944bc .. 0x8944e7). So the panels are made again (gamemain.OnSelectionChanged with the old
// selection as the new one: FAF's isOldSelection) once in the beat whose sync carries the request, and only for a
// selected unit (a sweep of the user side, 0x7e0000 .. 0x8d0000, finds no other read of +0x72 than 0x8b8530; the
// other vt+0x2c calls looked at are on other classes or on UserUnit's +0x148 part).
void CheckForNecessaryUIRefresh(lua_State* L) {
  UserState* user = UserState::From(L);
  if (!user->units) return;
  UnitStore& store = Store(L);
  // (a unit gone since the last SetSelection: before the hand-over's SetSelection below sets the size anew)
  const bool smaller = store.selection.size() < store.selectionSetSize;
  // The units selected units became in this sync, each in turn as the original's destructors run (RefreshUserUnits):
  // the selection with it added is set (the script hears of it; a unit added ends the command mode), then it gets the
  // old unit's selection sets. The original's selection still holds the old unit's empty entry then; ours left it
  // without a word, so the script's old selection does not name it either way.
  std::vector<std::pair<UserUnit*, std::vector<std::string>>> handedOver;
  handedOver.swap(store.handedOver);
  for (auto& [unit, sets] : handedOver) {
    std::vector<UserUnit*> with = store.selection;
    if (std::find(with.begin(), with.end(), unit) == with.end()) with.push_back(unit);
    SetSelection(L, with, true);
    for (const std::string& name : sets) AddToSelectionSet(L, unit, name);
  }
  bool refresh = false;
  std::vector<UserUnit*> kept;
  for (UserUnit* u : store.selection) {
    if (u->view.refreshUI) refresh = true;
    if (!u->view.dead) kept.push_back(u);
  }
  // (a unit loaded or docked in this sync: in the selection again for this one call, so that SetSelection finds it
  // removed, as the original's, which took it out itself)
  for (UserUnit* u : store.loadedOff)
    if (std::find(store.selection.begin(), store.selection.end(), u) == store.selection.end()) store.selection.push_back(u), refresh = true;
  store.loadedOff.clear();
  if (refresh || smaller || store.selection.size() < store.selectionSetSize || kept.size() < store.selection.size())
    SetSelection(L, kept, true);
}

void RegisterUserUnitBindings(lua_State* L) {
  if (!UserState::From(L)->HasSim()) {
    // (The front end has SelectUnits too, its script calls it while it sets up; with no game there
    // is nothing to select, and it does nothing.)
    SetGlobal(L, "SelectUnits", [](lua_State*) -> int { return 0; });
    return;
  }
  SetGlobal(L, "GetSelectedUnits", l_GetSelectedUnits);
  SetGlobal(L, "SelectUnits", l_SelectUnits);
  SetGlobal(L, "AddSelectUnits", l_AddSelectUnits);
  SetGlobal(L, "UISelectionByCategory", l_UISelectionByCategory);
  SetGlobal(L, "UIZoomTo", l_UIZoomTo);
  SetGlobal(L, "UISelectAndZoomTo", l_UISelectAndZoomTo);
  SetGlobal(L, "ValidateUnitsList", l_ValidateUnitsList);
  SetGlobal(L, "GetUnitById", l_GetUnitById);
  lua_register(L, "moho64ui_UnitBuilt", l_UnitBuiltForTests);
  SetGlobal(L, "GetRolloverInfo", l_GetRolloverInfo);
  lua_register(L, "moho64ui_ReclaimableAt", l_ReclaimableAtForTests);
  lua_register(L, "moho64ui_FalseBlips", l_FalseBlipsForTests);
  // moho64ui_HoveredUnit() -> the entity id (its text) of the unit under the mouse, of any army, or nil. For the ring of
  // pings: GetRolloverInfo names no unit of another army. Nil for a blip never made out: a jammer's false one has an id of
  // another kind than a unit's.
  lua_register(L, "moho64ui_HoveredUnit", [](lua_State* L) -> int {
    const uint32_t under = UnitUnderMouse(L);
    UnitStore& store = Store(L);
    auto it = store.units.find(under);
    if (it == store.units.end() || IsFalseBlip(under) || !(ReconBitsOf(L, it->second.get()) & (kReconSeenNow | kReconSeenEver))) lua_pushnil(L);
    else lua_pushstring(L, std::to_string(under).c_str());
    return 1;
  });
  lua_register(L, "moho64ui_WrecksOnceSeen", l_WrecksOnceSeen);
  lua_register(L, "moho64ui_PropSeen", l_PropSeen);
  lua_register(L, "moho64ui_PropSeenBy", l_PropSeenByForTests);
  lua_register(L, "moho64ui_CanReclaimAt", l_CanReclaimAtForTests);
  lua_register(L, "moho64ui_OrderGraph", l_OrderGraphForTests);
  // moho64ui_SentMessages() -> the command stream's messages handed to the simulation since the last call (in a test
  // run only: UnitStore::sentForTests), each {type = n, payload = its bytes as a string}, oldest first. The host's
  // own function for tests.
  // moho64ui_PretendBeat(on) (a test run only: TestFileWritesAllowed): from now on the interface behaves as if a beat
  // ran on its own thread between syncs, and every look at the running simulation is counted (UserState::
  // PretendBeatForTests); moho64ui_PretendBeat(false) ends it and gives the places counted, a list of strings ("<the
  // place> in <the engine function>"). The host's own function for tests (ui/tests/nowait.lua).
  lua_register(L, "moho64ui_PretendBeat", [](lua_State* S) -> int {
    if (!TestFileWritesAllowed()) return 0;
    UserState* user = UserState::From(S);
    const bool on = lua_toboolean(S, 1) != 0;
    std::vector<std::string> waits = user->pretendWaits;
    user->PretendBeatForTests(on);
    if (on) return 0;
    lua_newtable(S);
    for (size_t i = 0; i < waits.size(); ++i) {
      lua_pushstring(S, waits[i].c_str());
      lua_rawseti(S, -2, static_cast<int>(i + 1));
    }
    return 1;
  });
  lua_register(L, "moho64ui_SentMessages", [](lua_State* S) -> int {
    UnitStore& store = Store(S);
    lua_newtable(S);
    int n = 0;
    for (const auto& [type, payload] : store.sentForTests) {
      lua_newtable(S);
      lua_pushstring(S, "type");
      lua_pushnumber(S, type);
      lua_rawset(S, -3);
      lua_pushstring(S, "payload");
      lua_pushlstring(S, payload.data(), payload.size());
      lua_rawset(S, -3);
      lua_rawseti(S, -2, ++n);
    }
    store.sentForTests.clear();
    return 1;
  });
  SetGlobal(L, "GetArmyAvatars", l_GetArmyAvatars);
  SetGlobal(L, "GetIdleEngineers", l_GetIdleEngineers);
  SetGlobal(L, "GetIdleFactories", l_GetIdleFactories);
  SetGlobal(L, "GetUnitCommandData", l_GetUnitCommandData);
  SetGlobal(L, "GetFireState", l_ListZero);
  SetGlobal(L, "IssueCommand", l_IssueCommand);
  SetGlobal(L, "IssueUnitCommand", l_IssueUnitCommand);
  SetGlobal(L, "IssueBlueprintCommand", l_IssueBlueprintCommand);
  SetGlobal(L, "IssueBlueprintCommandToUnit", l_IssueBlueprintCommandToUnit);
  SetGlobal(L, "GetUnitCommandFromCommandCap", l_GetUnitCommandFromCommandCap);
  SetGlobal(L, "SimCallback", l_SimCallback);
  SetGlobal(L, "ExecLuaInSim", l_ExecLuaInSim);
  SetGlobal(L, "SetPaused", l_SetPaused);
  SetGlobal(L, "GenerateBuildTemplateFromSelection", l_GenerateBuildTemplateFromSelection);
  SetGlobal(L, "GetActiveBuildTemplate", l_GetActiveBuildTemplate);
  SetGlobal(L, "SetActiveBuildTemplate", l_SetActiveBuildTemplate);
  SetGlobal(L, "ClearBuildTemplates", l_ClearBuildTemplates);
  SetGlobal(L, "AddToSessionExtraSelectList", l_AddToSessionExtraSelectList);
  SetGlobal(L, "RemoveFromSessionExtraSelectList", l_RemoveFromSessionExtraSelectList);
  SetGlobal(L, "ClearSessionExtraSelectList", l_ClearSessionExtraSelectList);
  SetGlobal(L, "SetAutoMode", l_SetAutoMode);
  SetGlobal(L, "SetAutoSurfaceMode", l_SetAutoSurfaceMode);
  SetGlobal(L, "GetIsSubmerged", l_GetIsSubmerged);
  SetGlobal(L, "IssueDockCommand", l_IssueDockCommand);
  SetGlobal(L, "moho64ui_RetreatHurt", l_RetreatHurt);
  SetGlobal(L, "moho64ui_RetreatTo", l_RetreatTo);
  SetGlobal(L, "moho64ui_RetreatDock", l_RetreatDock);
  SetGlobal(L, "moho64ui_RetreatHere", l_RetreatHere);
  SetGlobal(L, "moho64ui_RetreatHomes", l_RetreatHomes);
  SetGlobal(L, "moho64ui_RetreatInWater", l_RetreatInWater);
  SetGlobal(L, "SetFireState", l_SetFireState);
  SetGlobal(L, "ToggleFireState", l_ToggleFireState);
  SetGlobal(L, "ToggleScriptBit", l_ToggleScriptBit);
  SetGlobal(L, "GetScriptBit", l_GetScriptBit);
  SetGlobal(L, "GetIsPaused", l_ListSwitch<&UnitStateView::paused>);
  SetGlobal(L, "GetIsAutoMode", l_ListSwitch<&UnitStateView::autoMode>);
  SetGlobal(L, "GetIsAutoSurfaceMode", l_ListSwitch<&UnitStateView::autoSurfaceMode>);
  SetGlobal(L, "GetAttachedUnitsList", l_GetAttachedUnitsList);
  SetGlobal(L, "GetBlueprint", l_GetBlueprintGlobal);
  SetGlobal(L, "GetValidAttackingUnits", l_GetValidAttackingUnits);
  SetGlobal(L, "GetAssistingUnitsList", l_GetAssistingUnitsList);

  const char* cls = "UserUnit";
  SetMethod(L, cls, "GetEntityId", l_GetEntityId);
  SetMethod(L, cls, "GetUnitId", l_GetUnitId);
  SetMethod(L, cls, "GetFootPrintSize", l_GetFootPrintSize);
  SetMethod(L, cls, "GetBlueprint", l_GetBlueprint);
  SetMethod(L, cls, "GetArmy", l_GetArmy);
  SetMethod(L, cls, "GetPosition", l_GetPosition);
  SetMethod(L, cls, "GetHealth", l_GetHealth);
  SetMethod(L, cls, "GetMaxHealth", l_GetMaxHealth);
  SetMethod(L, cls, "GetWorkProgress", l_GetWorkProgress);
  SetMethod(L, cls, "GetFractionComplete", l_GetFractionComplete);
  SetMethod(L, cls, "IsDead", l_IsDead);
  SetMethod(L, cls, "IsIdle", l_IsIdle);
  SetMethod(L, cls, "IsInCategory", l_IsInCategory);
  SetMethod(L, cls, "GetFuelRatio", l_GetFuelRatio);
  SetMethod(L, cls, "GetShieldRatio", l_UnitZero);
  SetMethod(L, cls, "GetBuildRate", l_GetBuildRate);
  SetMethod(L, cls, "GetCustomName", l_GetCustomName);
  SetMethod(L, cls, "SetCustomName", l_SetCustomName);
  SetMethod(L, cls, "GetStat", l_GetStat);
  SetMethod(L, cls, "GetEconData", l_GetEconData);
  SetMethod(L, cls, "GetMissileInfo", l_GetMissileInfo);
  SetMethod(L, cls, "GetSelectionSets", l_GetSelectionSets);
  SetMethod(L, cls, "AddSelectionSet", l_AddSelectionSet);
  SetMethod(L, cls, "RemoveSelectionSet", l_RemoveSelectionSet);
  SetMethod(L, cls, "HasSelectionSet", l_HasSelectionSet);
  SetMethod(L, cls, "GetCommandQueue", l_UnitEmptyTable);
  for (const char* name : {"GetFocus", "GetCreator", "GetGuardedEntity"}) SetMethod(L, cls, name, l_UnitNil);
  for (const char* name : {"IsAutoMode", "IsAutoSurfaceMode", "IsOverchargePaused", "IsRepeatQueue", "IsStunned",
                           "HasUnloadCommandQueuedUp"})
    SetMethod(L, cls, name, l_UnitFalse);
  SetMethod(L, cls, "ProcessInfo", l_UnitProcessInfo);
  SetMethod(L, cls, "CanAttackTarget", l_CanAttackTarget);

  // The unit's state from the simulation.
  SetMethod(L, cls, "GetCommandQueue", l_GetCommandQueue);
  SetMethod(L, cls, "GetFocus", l_UnitEntity<&UnitStateView::focus>);
  SetMethod(L, cls, "GetGuardedEntity", l_UnitEntity<&UnitStateView::guarded>);
  SetMethod(L, cls, "GetCreator", l_UnitEntity<&UnitStateView::creator>);
  SetMethod(L, cls, "IsAutoMode", l_UnitSwitch<&UnitStateView::autoMode>);
  SetMethod(L, cls, "IsAutoSurfaceMode", l_UnitSwitch<&UnitStateView::autoSurfaceMode>);
  SetMethod(L, cls, "IsRepeatQueue", l_UnitSwitch<&UnitStateView::repeatQueue>);
  // (the engine's answer to ui request 60, 2026-11-10: before, both answered false always, and FAF's order panel
  // showed the overcharge button ready while the simulation held overcharge paused; the review's row M)
  SetMethod(L, cls, "IsOverchargePaused", l_UnitSwitch<&UnitStateView::overchargePaused>);
  SetMethod(L, cls, "IsStunned", l_UnitSwitch<&UnitStateView::stunned>);
  SetMethod(L, cls, "GetShieldRatio", l_GetShieldRatioNow);
  SetMethod(L, cls, "GetFuelRatio", l_GetFuelRatioNow);
  SetMethod(L, cls, "GetBuildRate", l_GetBuildRateNow);
  SetMethod(L, cls, "GetEconData", l_GetEconDataNow);
  SetMethod(L, cls, "GetMissileInfo", l_GetMissileInfoNow);
  SetMethod(L, cls, "GetStat", l_GetStatNow);
  SetGlobal(L, "GetFireState", l_GetFireStateNow);
  SetGlobal(L, "GetScriptBit", l_GetScriptBitNow);
  SetGlobal(L, "GetIsPaused", l_AnySwitch<&UnitStateView::paused>);
  SetGlobal(L, "GetIsAutoMode", l_AllSwitch<&UnitStateView::autoMode>);
  SetGlobal(L, "GetIsAutoSurfaceMode", l_AllSwitch<&UnitStateView::autoSurfaceMode>);
  SetGlobal(L, "SetCurrentFactoryForQueueDisplay", l_SetCurrentFactoryForQueueDisplay);
  SetGlobal(L, "ClearCurrentFactoryForQueueDisplay", l_ClearCurrentFactoryForQueueDisplay);
  SetGlobal(L, "IncreaseBuildCountInQueue", l_IncreaseBuildCountInQueue);
  SetGlobal(L, "DecreaseBuildCountInQueue", l_DecreaseBuildCountInQueue);
  SetGlobal(L, "DeleteCommand", l_DeleteCommand);
  SetGlobal(L, "RenderOverlayEconomy", l_RenderOverlayEconomy);
  // moho64ui_EconomyMarks() -> the economy overlay's numbers now, each {energy, mass, iconFrom}; the host's
  // own function for tests.
  lua_register(L, "moho64ui_EconomyMarks", [](lua_State* L) -> int {
    std::vector<EconomyMark> marks;
    EconomyMarks(L, &marks);
    lua_newtable(L);
    for (size_t i = 0; i < marks.size(); ++i) {
      lua_newtable(L);
      lua_pushstring(L, "energy");
      lua_pushnumber(L, marks[i].energy);
      lua_rawset(L, -3);
      lua_pushstring(L, "mass");
      lua_pushnumber(L, marks[i].mass);
      lua_rawset(L, -3);
      lua_pushstring(L, "iconFrom");
      lua_pushnumber(L, marks[i].iconFrom);
      lua_rawset(L, -3);
      lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
  });
}

// In front of the engine's category functions: call this once those are registered.
void InstallUnitCategoryFunctions(lua_State* L) {
  for (auto [name, fn] : {std::pair<const char*, lua_CFunction>{"EntityCategoryContains", l_EntityCategoryContains},
                          {"EntityCategoryFilterDown", l_EntityCategoryFilterDown},
                          {"EntityCategoryFilterOut", l_EntityCategoryFilterOut}}) {
    lua_getglobal(L, "EntityCategoryContains");
    if (lua_isfunction(L, -1)) {
      lua_pushcclosure(L, fn, 1);
      lua_setglobal(L, name);
    } else {
      lua_pop(L, 1);
    }
  }
}

}  // namespace moho::ui
