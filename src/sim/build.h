// Building: structure placement and the tasks behind build-like commands (see build.cpp).
#pragma once
#include <functional>
#include <memory>
#include <cstdint>
#include <string>

#include "sim/entity.h"
#include "sim/script_object.h"

namespace moho {

class Sim;
class Unit;
class Prop;
struct BlueprintInfo;
struct UnitCommand;
enum class CommandType : int;

enum : int { kTaskRunning = 0, kTaskDone = 1, kTaskFailed = -1 };

// The task carrying out a unit's head command when it is build-like (build, upgrade, repair,
// guard/assist). Owned by the sim; the unit points at it while it runs.
struct BuildTask : public ScriptObject {
  CommandType type{};
  int state = 0;
  std::string order;  // OnStartBuild's order: "MobileBuild", "FactoryBuild", "Upgrade", "Repair"
  const BlueprintInfo* bp = nullptr;
  Vec3 site;
  uint32_t goalId = 0;    // the command's target (repair / guard)
  int targetPoint = -1;   // an attack's CAiTarget target point (the command's pick among AI.TargetBones; -1 none)
  bool targetViaBlip = false;  // the command named the army's recon blip of the unit (UnitCommand::targetViaBlip)
  bool targetPastDeath = false;  // (UnitCommand::targetPastDeath)
  uint32_t targetFakeId = 0;     // (UnitCommand::targetFakeId)
  uint32_t targetBlipRef = 0;    // (UnitCommand::targetBlipRef: the order's blip itself, which outlives its unit)
  // when its listener was linked into the head command's list (a repair task's ctor links it there, cmd+0x34: for a
  // guard's repair child that is the Guard order's list; Sim::walkSeqNext, the counter of those links)
  uint64_t linkSeq = 0;
  uint32_t targetId = 0;  // the unit being worked on (focus)
  bool started = false;   // OnStartBuild ran for targetId
  bool completed = false; // the work finished (the task's done state: mobile 5, factory 4, upgrade 3)
  bool ended = false;
  float lastFraction = 0;
  // reclaim: the fraction taken per tick and the resources it yields per tick
  float reclaimStep = 0, reclaimPerTick[2] = {0, 0};
  bool reclaimStarted = false;
  bool reclaimAtPoint = false;  // CUnitReclaimTask+0x4c: no entity (its command named a place); site = the place
  // script tasks: the Lua task object is this object's table
  bool scriptTask = false;
  uint32_t unitId = 0;
  uint32_t nextTick = 0;
  int count = 1, tries = 0;
  uint32_t waitUntil = 0;
  uint32_t inheritFrom = 0;  // CFactoryBuildTask+0x7c: a second factory whose rally queue is inherited too
  // CUnitRepairTask (ids_repair_placement.md 2): workTarget +0x90, flags +0x98..+0x9b, its move child
  uint32_t workId = 0;
  bool noMove = false, silo = false, assist = false, inheritWork = false, moving = false;
  bool child = false;  // a child task of the guard (or another task), not a command's own task
  // CUnitCaptureTask: +0x4c started, +0x50 progress and +0x54 total (beats), +0x58 the request, +0x5c / +0x60
  // the per-beat energy and mass
  Quat orderOri;  // CUnitTeleportTask +0x58: the unit's orientation when the order was dispatched
  uint32_t teleporterId = 0;  // CUnitTeleportTask +0x50: the teleporter (weak; entity ref): the unit, or a TELEPORTATION unit
  bool capStarted = false;
  // CUnitUpgradeTask: past its state 0, the "moved -> AbortMove" step (0x5f88e2..0x5f8932); its failure (state 2,
  // 0x5f8b30) goes back to state 0
  bool upgradeMoveDone = false;
  int capProgress = 0, capTotal = 0;
  float capPerTick[2] = {0, 0};
  std::shared_ptr<struct EconRequest> capRequest;
  // CUnitMobileBuildTask: the reclaim child clearing the site (0x5f6ea0), the wreck being rebuilt
  BuildTask* sub = nullptr;
  uint32_t subFrom = 0, rebuildWreck = 0, rockTried = 0;  // (rockTried: FindSiteProp)
  std::shared_ptr<struct TransportTaskData> tdata;  // transport load / unload tasks (sim/transport.cpp)
  std::shared_ptr<struct GuardData> gdata;          // the guard task (CUnitGuardTask)
  std::shared_ptr<struct AttackData> adata;         // the attack task (CUnitAttackTargetTask)
  std::shared_ptr<struct PatrolData> pdata;         // the patrol / attack-move task (CUnitPatrolTask)
  // For Sim::SweepTasks (nothing in the simulation reads these): its place in Sim::owned_ (a task
  // that went through Sim::Own), and the sweep that last reached it from a holder
  uint32_t ownedSlot = 0xffffffffu, reachedSweep = 0;
  static void* operator new(size_t n);  // (MOHO64_DEAD_TRAP: pages of its own, sim/write_trap.cpp)
  static void operator delete(void* p);
};

Vec3 SnapStructurePosition(Sim& sim, const BlueprintInfo& bp, Vec3 p);
bool LocationIsFree(Sim& sim, const BlueprintInfo& bp, float x, float z);
struct UnitBpData;
bool LocationIsFree(Sim& sim, const BlueprintInfo& bp, const UnitBpData& d, float x, float z);  // (d: its GetUnitBpData)
bool CanBuildStructureAt(Sim& sim, const BlueprintInfo& bp, float x, float z);
// CAiBrain::CanBuildStructureAt 0x57cbb0's skirt test after the location test passed (live, non-mobile units).
// skip: units to leave out (relation 1/2: those of that relation; none for relation 3).
bool LiveStructureSkirtOverlaps(Sim& sim, const BlueprintInfo& bp, float x, float z,
                                const std::function<bool(const Unit*)>& skip = nullptr);
bool UnitCanBuild(const Unit* u, const BlueprintInfo& bp);
void OccupyStructure(Sim& sim, Unit* u);
void ReleaseStructure(Sim& sim, Unit* u);
// A reclaimable prop enters (occupy) / leaves the occupancy grid at pos (Prop::Prop 0x6f9f48 / ~Prop 0x6fa05a).
void PropOccupancy(Sim& sim, Prop* p, const Vec3& pos, bool occupy);
// Adjacency of finished structures (OnAdjacentTo / OnNotAdjacentTo).
void AdjacencyGained(Sim& sim, lua_State* L, Unit* u);
void AdjacencyLost(Sim& sim, lua_State* L, Unit* u);

// nullptr: the command is not a build-like command this unit carries out with a task.
BuildTask* StartBuildTask(Sim& sim, Unit* u, const UnitCommand& c);
// One tick; kTaskRunning, kTaskDone or kTaskFailed (the task has ended then).
int TickBuildTask(Sim& sim, Unit* u, BuildTask& t);
// The command goes away (cleared, unit destroyed, ...).
void EndBuildTask(Sim& sim, Unit* u, BuildTask& t, bool success);
void StopMovingIfTask(Unit* u, const BuildTask& t);
// The unit's command thread sleeps on a walking child of its head task (a clear of its queue wakes it: re-linked).
bool TaskThreadAsleepOnMove(const Unit* u, const BuildTask* from = nullptr);  // from: the task to start at (u->task)
// The head task is a guard (CUnitGuardTask) with no child task of its own: whatever goal its navigator has, the guard
// set itself (UpdateGuardFollowMoveGoal 0x613c40: no move task).
bool GuardSteersItself(const Unit* u);
// The attack task on top of the unit's command thread: the head task itself, or the attack child a guard pushed
// (null when neither is an attack task).
const BuildTask* ThreadAttackTask(const Unit* u);
const BuildTask* PatrolChildTask(const BuildTask& t);  // (sim/commands.cpp: the patrol's pushed child, or null)
// The tasks t holds (Sim::SweepTasks): its site-clearing reclaim (sub), its guard's child, its patrol's child, a
// transport task's pushed child and its work task. Into out (room for 5); returns how many, nulls left out.
int TaskChildren(const BuildTask& t, BuildTask** out);
// Movement helpers for command tasks (sim/combat.cpp).
bool TaskCanMove(const Unit* u);
void TaskMoveToward(Sim& sim, Unit* u, const Vec3& goal);
// A task's walk made by NewMoveTask 0x6190a0 (CUnitMoveTask ctor 0x6180e0 with its rally override; build.cpp MoveTaskWalk).
void TaskMoveTaskWalk(Sim& sim, Unit* u, const Vec3& goal);
bool MoveTaskOverrideGoal(Sim& sim, Unit* u, Vec3* out, int rect[4]);  // (the move task ctor's rally override)
// CUnitReclaimTask's command listener 0x620160: the target of the command it listens to changed.
void ReclaimTaskCommandEvent(Sim& sim, Unit* u, BuildTask& c, const UnitCommand& cmd);
void RepairTaskCommandEvent(Sim& sim, Unit* h, BuildTask& ch, const UnitCommand& c);
// CUnitCaptureTask's command listener 0x604fc0 (Receive): the command it listens to changed.
void CaptureTaskCommandEvent(Sim& sim, Unit* u, BuildTask& t, const UnitCommand& c);
// CUnitMobileBuildTask's command listener 0x5f80c0: the command it listens to changed.
void MobileBuildCommandEvent(Sim& sim, Unit* u, BuildTask& t, const UnitCommand& cmd);
// CUnitMoveTask::OnEvent 0x618c40 for a task's walk under way (it links the queue's head command): the navigator's goal
// becomes the command's position for the unit (through PrepareMove when the walk took the rally override)
void TaskWalkCommandEvent(Sim& sim, UnitCommand& c, Unit* u);
void TaskStopMoving(Unit* u);

// Factories (factory_handoff.md): the rally queue (Unit::factoryCommands, CAiBuilderImpl+0x24) and
// what a finished unit gets.
bool IsFactoryBuilder(Sim& sim, const Unit* u);   // a builder in category FACTORY (builder.IsFactory)
// RUnitBlueprint::GetSkirtRect 0x51ec50 where the unit stands: {x0, z0, x1, z1} (the footprint where SkirtSize is 0)
void UnitSkirtRect(const Unit* u, float r[4]);
// ... and of a blueprint at (x, z) (a structure placed there).
void BlueprintSkirtRect(Sim& sim, const BlueprintInfo& bp, float x, float z, float r[4]);
// Sim::LocationIsFree 0x62da50 with flag 0 for the cell rect r = {x0, z0, x1, z1}: no unit stands in it.
bool RectFreeOfUnits(Sim& sim, const int r[4]);
bool IsImmobileFactory(Sim& sim, const Unit* u);
void AddFactoryCommand(Unit* f, const std::shared_ptr<UnitCommand>& c);
void ClearFactoryCommandQueue(Unit* f);
bool RemoveFactoryCommand(Unit* f, UnitCommand& c);  // vf+0x34, for the stream's RemoveCommandFromQueue
std::shared_ptr<UnitCommand> IssueFactoryCommand(Sim& sim, const std::vector<Unit*>& units, CommandType type,
                                                 const Vec3& pos, uint32_t targetId, bool clear);
void SetUpInitialRally(Sim& sim, Unit* f);
void ValidateFactoryCommandQueue(Sim& sim, Unit* f);
void FactoryHandOff(Sim& sim, Unit* f, Unit* u, Unit* inheritFrom);
// Guard links (Unit::SetGuardedUnit 0x6a76a0): u guards g (null: nothing); g's guarders set follows.
void SetGuardedUnit(Sim& sim, Unit* u, Unit* g);
// Whether the factory u may not start to assist the factory g: g's own chain of assists comes back to u, or runs in a ring
// without it. The walks to the chain's end (FactoryHandOff, FAF's FactoryUnit.CalculateRollOffPoint) would then never end,
// here as in the original. Only in a game with the fixes on (Sim::fixes): a replay of the original keeps its orders.
bool FactoryAssistRing(Sim& sim, const Unit* u, const Unit* g);
std::vector<Unit*> Guards(Sim& sim, const Unit* g);

// Missile silos (CAiSiloBuildImpl): queued and automatic missile builds; a unit's beat.
void SiloTick(Sim& sim, Unit* u);
// Whether the unit has a silo builder (the original's unit +0x558): only a unit in the category SILO gets one
// (Unit::Unit 0x6a6237..0x6a629f: IsInCategory("SILO") -> AI_CreateSiloBuilder 0x5cf980).
bool HasSiloBuilder(Sim& sim, const Unit* u);
void SiloStopBuild(Sim& sim, Unit* u);                         // 0x5cf130 (the Stop order, Unit:StopSiloBuild)
void SetUnitPaused(Sim& sim, Unit* u, bool on);                // Unit::SetPaused 0x6a73f0: only with the cap for it
void LookForStructureRebuilder(Sim& sim, Unit* dead);  // Unit::Kill's 0x6a8230: a structure died; a REBUILDER that guards its place builds it again
bool OutsideNoRush(const Sim& sim, const Unit* u, const Vec3& at);  // a place the no-rush rule refuses (0x6f151d, 0x6efd09)
int TickCapture(Sim& sim, lua_State* L, Unit* u, BuildTask& t);
void EndCapture(Sim& sim, lua_State* L, Unit* u, BuildTask& t);
// Child tasks another task starts for its unit: the repair / build-assist task (CUnitRepairTask::operator new
// 0x5f9e50; silo: helping a silo build its missile) and the reclaim task (IssueReclaimTask 0x61ef60).
BuildTask* MakeRepairChild(Sim& sim, Unit* u, Unit* target, bool silo);
BuildTask* MakeReclaimChild(Sim& sim, Unit* u, Entity* target);
// The teleport a unit makes through a teleporter (CUnitCallTeleport state 3): CUnitTeleportTask to the point dest.
BuildTask* MakeTeleportChild(Sim& sim, Unit* u, Unit* teleporter, const Vec3& dest);
void SiloAssist(Sim& sim, Unit* u, const float amount[2]);  // a helper's resources for the missile being built
bool SiloQueueAmmo(Sim& sim, Unit* u, int kind);
// For the panels, [0] tactical, [1] nuke: the missiles asked for and not finished yet (the one being built
// among them), and the silo's room (MaxProjectileStorage; 0 = the unit has no such silo).
void SiloNumbers(Sim& sim, const Unit* u, int building[2], int room[2]);
bool SiloIsBusy(Sim& sim, Unit* u, int kind);
bool SiloIsFull(Sim& sim, Unit* u, int kind);  // one more missile: 0 tactical, 1 nuke
void SiloRelease(Unit* u);
bool SiloCommand(Sim& sim, Unit* u, const UnitCommand& c);  // true: handled (done at once)
void RegisterSiloBindings(lua_State* L);

void RegisterBuildBindings(lua_State* L);

}  // namespace moho
