// The unit inspector's engine half (the debugger's step B, Chris 2026-11-28): one call that says what the
// simulation knows of one unit NOW, as plain data, for a panel (the interface chat's) or a log line.
//
//   UnitDescription d;
//   if (DescribeUnit(sim, id, &d)) Logf(..., "%s", DescribeUnitText(d).c_str());
//
// Call it between beats (the sim at rest: after Sim::Tick returned). It only reads native state: no Lua at all
// (no lua_* call, not even Sim::From, which is lua_getextra), no write to any field of the sim, no mark in the
// entity grid, no random draw, nothing kept up to date for it. On or off, the game is the same (proof: the
// per-beat fingerprints of runs with and without MOHO64_DESCRIBE, their lua= part included, are byte-identical).
// The engine's own predicates that take a Sim& (HasTarget, CanFire, TargetPos, MaxR2, FormationGoal, ...) are NOT
// called: some walk bones, fill caches or rebuild a formation. What they would answer is told from the fields they
// read, and such a fact is marked DERIVED below and "derived:" in the text, with its rule.
//
// Ids are game entity ids (what GetEntityId and the logs give); kNoId = none. An entity that is gone shows as
// 0xf0000000 (Sim::IdOfRef). The description holds copies only: no pointer into the sim.
//
// What the inspector CANNOT say, because the engine does not hold it (it lives in Lua, or nowhere):
//   - the weapon's own firing state: FAF's weapon state machine (idle, rack / salvo, charge, reload, unpacked) is
//     the weapon's Lua table; mayFire is the ENGINE's gate (the fire task's OnFire), not whether a shell leaves;
//   - the wanted aim of an aim controller (Aim / CheckTracking compute it each beat and keep only the result);
//   - the state of a script task (IssueScript, FAF's enhancements): the Lua task table; and enhancement names,
//     veterancy, kills and the other unit stats (the unit's Lua values);
//   - why an intel kind is off (FAF's intel manager keeps the reasons in Lua): only enabled and the radius;
//   - a shield bubble's own health and recharge (the shield's Lua): only shieldRatio as its script last gave it;
//   - the AI's intent: the platoon's name and plan are here, the plan's progress and the brain's plans are Lua;
//   - "being jammed": no fact of a unit; jamming shows in the armies' recon flags and the jammer's fake blips;
//   - one "wanted speed": the spline holds a speed per point; here the top speed and the formation's cap.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace moho {

class Sim;
struct BuildTask;

constexpr uint32_t kNoId = 0xffffffffu;

// The words for the enum-like ints below, for the text and the panel alike: Name(DescribeEnum::X, value).
// An unknown value gives "?" (the number is shown beside it).
enum class DescribeEnum {
  CommandType,    // UnitCommand::type (commands.h CommandType)
  HeadState,      // 0 not started, 1 waiting for its path, 2 running
  FireState,      // 0 ReturnFire, 1 HoldFire, 2 HoldGround
  TaskData,       // TaskDescription::data
  TransportKind,  // TaskDescription::transportKind (CUnitLoadUnits .. CUnitCallAirStagingPlatform)
  MotionType,     // MotionBlueprint::motionType
  HorzEvent,      // 0 Cruise, 1 TopSpeed, 2 Stopping, 3 Stopped
  SplineState,    // CAiPathSpline's state: 3 stopping .. 8 done
  SplineMode,     // the batch's mode: 0 stop, 1 through, 2 side-step, 4 brake
  NavState,       // the land navigator's path state: 0 done .. 6 following its formation slot
  NavStatus,      // 0 idle, 1 thinking, 2 steering
  ColType,        // the steering's collision record: 0 none, 1 predicted, 2 side-step, 4 brake and wait, 5 brake for a side-stepper
  AirState,       // AirMotion::motionState: 0 none, 1 attached, 2 ballistic, 3 crashed
  AirVert,        // 0 Top, 1 Bottom, 2 Up, 3 Down, 4 Hover
  TargetType,     // 0 none, 1 entity, 2 ground
  RangeCategory,  // UWRC_: 0 Undefined, 1 DirectFire, 2 IndirectFire, 3 AntiAir, 4 AntiNavy, 5 Countermeasure
  WhyStands,      // MoveDescription::whyStands
  IntelKind,      // EIntel 1 Vision .. 13 SonarStealth
};
const char* Name(DescribeEnum which, int value);
// A task's state by name, for the task kinds whose Tick names its states (mobile build, factory build, upgrade,
// repair, reclaim, capture, guard, attack; and transport.cpp's tasks by their kind, transportKind =
// TaskDataDescription::transportKind, 0 for any other task); "?" for the others (the number is the fact). A patrol
// has no states (TickPatrol never sets one: always 0); a refuel (kind 6) has two sets, at a platform and at a
// carrier, which the description does not tell apart: its number only.
const char* TaskStateName(int commandType, int state, int transportKind = 0);

struct CommandDescription {
  uint32_t id = 0;          // the command's id (stream or engine id)
  int type = 0;             // DescribeEnum::CommandType
  uint32_t target = kNoId;  // its target entity
  bool hasPos = false;
  float pos[3] = {0, 0, 0};
  std::string blueprint;    // a build's
  int count = 1, maxCount = 1;
  int unitsSharing = 0;     // the units that still have it queued
  std::string formation;    // its formation script ("" none)
};

// The private task data of four task kinds, read by a function beside each struct (the struct lives in its .cpp).
struct TaskDataDescription {
  int data = 0;              // DescribeEnum::TaskData: 0 none, 1 guard, 2 attack, 3 patrol, 4 transport
  int transportKind = 0;     // data 4: DescribeEnum::TransportKind
  uint32_t otherRef = 0;     // guard: the guarded unit; transport: the transport / platform / owner (an EntityRef)
  bool hasPos = false;       // guard: its place; patrol: its goal; transport: pickup point / unload goal
  float pos[3] = {0, 0, 0};
  bool moveRunning = false;  // a pushed move child runs (guard childMove, transport moving / childMove)
  bool hasChild = false;     // a pushed child task (it is listed after this one)
  int result = 0;            // guard / attack: the listener's result, 1 success, 2 failure
  bool listening = false;    // attack: the attacker-event listener is linked
  bool atGoal = false;       // patrol: at its goal
  bool aggressive = false;   // patrol: an attack-move
  int count = 0;             // transport: cargo not yet assigned (load), units to unload (unload), retries (call)
};
void DescribeGuardData(const BuildTask& t, TaskDataDescription* out);      // (build.cpp, beside GuardData)
void DescribeAttackData(const BuildTask& t, TaskDataDescription* out);     // (combat.cpp, beside AttackData)
void DescribePatrolData(const BuildTask& t, TaskDataDescription* out);     // (commands.cpp, beside PatrolData)
void DescribeTransportData(const BuildTask& t, TaskDataDescription* out);  // (transport.cpp, beside TransportTaskData)

struct TaskDescription {
  int depth = 0;           // 0: the head command's task; 1: a child it pushed; ...
  int type = 0;            // DescribeEnum::CommandType of the task
  std::string order;       // "MobileBuild", "FactoryBuild", "Upgrade", "Repair", ... ("" none)
  int state = 0;           // TaskStateName(type, state, data.transportKind)
  std::string blueprint;   // what it builds ("" none)
  uint32_t target = kNoId; // the unit it works on (its focus)
  uint32_t goal = kNoId;   // the command's target (repair, guard, wreck to rebuild)
  float site[3] = {0, 0, 0};
  bool started = false, completed = false, child = false, scriptTask = false;
  float lastFraction = 0;
  // what it waits for
  uint32_t waitUntil = 0;  // the tick it sleeps to (<= tick: not sleeping; 0xffffffff: suspended until an event wakes it)
  bool walking = false;    // its walking child (a CUnitMoveTask) runs
  TaskDataDescription data;
};

struct MoveDescription {
  bool mobile = false;
  int motionType = 0;        // DescribeEnum::MotionType
  float speed = 0;           // world units a second, from the last motion step
  float topSpeed = 0;        // Physics.MaxSpeed (an aircraft: Air.MaxAirspeed) x the speed multiplier, units a second
  float speedCap = 0;        // the formation's cap (> 0 only in a formation)
  int horzEvent = 3;         // DescribeEnum::HorzEvent (an aircraft: its flight model's)
  int splineState = 0, splineMode = 0, splinePointsLeft = 0;  // land / naval / hover
  bool hasGoal = false, passThrough = false, arrived = false, failed = false, pushed = false, ballistic = false;
  uint32_t driveTick = 0;    // the first tick it drives (path search latency)
  float goal[3] = {0, 0, 0}, nextWaypoint[3] = {0, 0, 0};
  int waypointsLeft = 0;
  // the land navigator
  bool hasNav = false, navActive = false;
  int navState = 0, navStatus = 0;                    // DescribeEnum::NavState / NavStatus
  float navGoal[3] = {0, 0, 0};                       // its goal cell's centre (x, ground, z)
  int navPathCells = 0;
  bool navThinking = false, navProblem = false, navFits = false;
  int navStuck = 0, navWait = 0, navRetries = 0;
  bool navInFormation = false, navWaitingLeader = false, navFollowing = false;
  uint32_t navLeader = kNoId;
  // its path search
  bool searchQueued = false, searchRunning = false, goalReachable = true;
  int searchPlace = -1;      // its place in its army's queue of searches (0: next), -1 none
  int simQueuePlace = -1;    // its place in the sim's queue of moves waiting for a path (Sim::pathQueue), -1 none
  // the steering's collision record
  int colType = 0;
  uint32_t colUnit = kNoId;
  float colPos[3] = {0, 0, 0};
  uint32_t colTick = 0xffffffffu;
  // an aircraft
  bool air = false, airSteering = false, airInFormation = false, airPending = false;
  int airState = 0, airVert = 0;
  float airGoal[3] = {0, 0, 0}, airTarget[3] = {0, 0, 0};
  uint32_t airDest = kNoId;
  // its formation
  bool inFormation = false, formAllAtGoal = false;
  std::string formScript;
  int formType = 0, formMembers = 0;
  uint32_t formLeader = kNoId;
  float formSlot[3] = {0, 0, 0};
  float formRank = 0;
  bool layerChanging = false;
  // DERIVED (describe.cpp WhyStands): for a unit whose last motion step was under 0.01 units a second, the first of
  // these that holds: dead; being built; carried / attached; stunned; a structure; immobile; out of fuel; changing
  // layer; idle (no order, no goal); working (a build-like task at its work state, a work state set, a transport
  // loading / unloading); engaged (its attack task stands to fire); braking for a unit (collision record 4 / 5, or
  // 1 come due); pushed back (the hard rule); waiting for its path (head waiting, a search queued or running,
  // navigator thinking); no path (failed, problem, goal unreachable); waiting for its formation leader; waiting for
  // its group (asleep in its form-move at its goal); waiting for a transport (its states); at its goal; idle; else
  // "standing". 0 = moving.
  int whyStands = 0;
  uint32_t whyUnit = kNoId;  // the unit it brakes for / waits on, if any
};

struct AimDescription {
  std::string label;
  float heading = 0, pitch = 0;  // current, radians, bone-relative
  bool onTarget = false, tracking = false, enabled = true;
};
struct WeaponDescription {
  int index = 0;           // 1-based, GetWeapon(i)
  std::string label;
  bool enabled = true, manualFire = false;
  int rangeCategory = 0;   // DescribeEnum::RangeCategory
  float minRange = 0, maxRange = 0;
  int targetType = 0;      // DescribeEnum::TargetType
  uint32_t target = kNoId;
  bool targetViaBlip = false;
  float targetPos[3] = {0, 0, 0};  // a ground target
  bool onTarget = false, canReach = false, hasSolution = false, fireSuspended = false;
  int fireClock = 0;       // beats left on the fire task's clock (raw)
  // DERIVED: the beat its clock lets it fire next: tick + max(fireClock, 1); kNoId while the fire task is off the
  // run list (fireSuspended) or the clock never runs out (RateOfFire 0)
  uint32_t nextShotTick = kNoId;
  // DERIVED: the ENGINE's fire gate from held fields (FireTick / CanFire): enabled, not manual fire, clock 0, the unit
  // not on hold fire, a target, the aim on target, the unit not stunned, not Busy, a flyer on the Air layer. Range,
  // silo and the bomb-drop test are not asked. NOT the weapon script's state (rack, charge, reload).
  bool mayFire = false;
  uint32_t nextAcquire = 0;  // the tick its target acquire runs next
  int shots = 0, misses = 0;
  std::vector<AimDescription> aims;
};

struct EconomyDescription {
  // [0] energy, [1] mass
  float consumptionPerSecond[2] = {0, 0}, productionPerSecond[2] = {0, 0};  // what its scripts ask for
  bool consumptionActive = false, productionActive = false;
  float consumedThisBeat[2] = {0, 0}, producedThisBeat[2] = {0, 0};
  float grantedShare = 0;  // GetResourceConsumed: the share of its request the army granted
  bool hasRequest = false;
  float requestPerBeat[2] = {0, 0}, grantedPerBeat[2] = {0, 0};
  float buildRate = 0, workProgress = 0;
  uint32_t focus = kNoId;       // what it builds, repairs, reclaims, captures
  std::string focusBlueprint;
  float focusFraction = -1;     // the focus unit's build fraction (-1: none, or no unit)
  uint32_t guarded = kNoId;
  uint32_t weaponTarget = kNoId;  // what its primary weapon aims at (Unit::weaponTargetId)
  std::vector<uint32_t> guarders;
  bool armReady = true;
  // its army, last beat's totals
  float armyStored[2] = {0, 0};
  int64_t armyMaxStorage[2] = {0, 0};
  float armyRequested[2] = {0, 0}, armyUsage[2] = {0, 0}, armyIncome[2] = {0, 0};
  // DERIVED: the army was granted less than it asked for last beat (requested > 0 and usage < 0.999 x requested)
  bool stallEnergy = false, stallMass = false;
};

struct IntelDescription {
  bool has = false;
  // [1] .. [8]: Vision, WaterVision, Radar, Sonar, Omni, RadarStealthField, SonarStealthField, CloakField
  bool exists[9] = {}, enabled[9] = {};
  uint32_t radius[9] = {};
  // [9] .. [13]: Jammer, Spoof, Cloak, RadarStealth, SonarStealth
  bool flagHas[14] = {}, flagOn[14] = {};
  uint32_t jammerBlips = 0, jamMin = 0, jamMax = 0;
  // per army (index 0 = army 1): what that army knows of it: Radar 1, Sonar 2, Omni 4, LOSNow 8, LOSEver 0x10,
  // KnownFake 0x20, MaybeDead 0x40, a blip of it held 0x80
  std::vector<uint8_t> reconByArmy;
};

struct UnitDescription {
  int version = 1;
  uint32_t tick = 0;
  // 1. identity and state
  uint32_t id = kNoId;
  std::string blueprint;
  int army = 0;  // 1-based
  float position[3] = {0, 0, 0};
  float orientation[4] = {0, 0, 0, 1};  // x, y, z, w
  float heading = 0;                    // radians, of its forward axis from +z toward +x
  std::string layer;
  float health = 0, maxHealth = 0, fractionComplete = 1;
  std::vector<std::string> states;      // its unit states, by name
  bool dead = false, destroyQueued = false, killCleanup = false, beingBuilt = false, busy = false,
       blockCommandQueue = false, paused = false, immobile = false;
  int stunnedTicks = 0;
  int fireState = 0;                    // DescribeEnum::FireState
  float fuelRatio = -1, shieldRatio = 0;
  uint32_t parent = kNoId, transportedBy = kNoId, ferry = kNoId, creator = kNoId, builder = kNoId;
  std::vector<uint32_t> carrying;       // the units hanging on it, ascending id
  std::vector<uint32_t> stored;         // a carrier's stored units
  std::string platoon, platoonPlan;
  // 2. orders
  std::vector<CommandDescription> commands;  // the queue, head first
  int headState = 0;                         // DescribeEnum::HeadState
  int headType = 0;                          // the head command's type when it was dispatched
  uint32_t headStartTick = 0;
  bool isFactory = false;
  std::vector<CommandDescription> factoryQueue;  // a factory's rally queue
  bool repeatQueue = false, hasRallyPoint = false;
  std::string customName;  // Unit:SetCustomName's ("" none)
  float rallyPoint[3] = {0, 0, 0};
  // 3. tasks, the head command's task first, then the children it pushed
  std::vector<TaskDescription> tasks;
  bool moveWithoutTask = false;   // the head command runs as a plain move (a CUnitMoveTask: no task object)
  bool threadAsleepOnMove = false, formMoveAsleep = false;
  int dispatchResult = 0;
  // 4 .. 7
  MoveDescription move;
  std::vector<WeaponDescription> weapons;
  EconomyDescription economy;
  IntelDescription intel;
};

// False: no unit has that id (or it is no unit). Reads only (see the head comment).
bool DescribeUnit(const Sim& sim, uint32_t unitId, UnitDescription* out);
// The same as readable lines (about 30 for a unit with a few orders and weapons), ids in hex as the logs write them.
std::string DescribeUnitText(const UnitDescription& d);

}  // namespace moho
