// The unit inspector's engine half (sim/describe.h): what the simulation holds of one unit, copied out.
//
// Every line below reads; the only writes are to *out and to locals. No lua_* call (nor Sim::From, which is
// lua_getextra), no Sim& helper. The few engine helpers called take const pointers and only read, each read for it
// (2026-11-28): TaskChildren build.cpp, TaskThreadAsleepOnMove build.cpp (with PodWorkTask and
// TransportTaskAsleepOnMove transport.cpp), ThreadAttackTask build.cpp (with PatrolChildTask commands.cpp),
// LandNavStatus / LandNavPathState landnav.cpp, UnitFootprint motion.cpp, TerrainMap::TerrainHeight terrain.cpp,
// and the four Describe*Data functions beside their structs. What the engine's own predicates would answer
// (HasTarget, CanFire, MaxR2, LandNavGoal, ...) is taken from the fields they read: those take a Sim& and may walk
// bones, fill a cache (MaxR2 writes weapon+minR2 / maxR2 when unset) or go through the Lua state (LandNavGoal's
// Sim::From).
#include "sim/describe.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "sim/ai_platoon.h"
#include "sim/air.h"
#include "sim/build.h"
#include "sim/combat.h"
#include "sim/commands.h"
#include "sim/formation.h"
#include "sim/hpath.h"
#include "sim/intel.h"
#include "sim/landnav.h"
#include "sim/navigation.h"
#include "sim/sim.h"
#include "sim/terrain.h"
#include "sim/transport.h"
#include "sim/units.h"

namespace moho {

namespace {

const char* Pick(const char* const* names, int n, int v) { return v >= 0 && v < n && names[v] ? names[v] : "?"; }

constexpr const char* kCommandTypes[] = {
    "None", "Stop", "Move", "Dive", "FormMove", "BuildSiloTactical", "BuildSiloNuke", "BuildFactory", "BuildMobile",
    "BuildAssist", "Attack", "FormAttack", "Nuke", "Tactical", "Teleport", "Guard", "Patrol", "Ferry", "FormPatrol",
    "Reclaim", "Repair", "Capture", "TransportLoadUnits", "TransportReverseLoadUnits", "TransportUnloadUnits",
    "TransportUnloadSpecificUnits", "DetachFromTransport", "Upgrade", "Script", "AssistCommander", "KillSelf",
    "DestroySelf", "Sacrifice", "Pause", "OverCharge", "AggressiveMove", "FormAggressiveMove", "AssistMove",
    "SpecialAction", "Dock"};
constexpr const char* kHeadStates[] = {"not started", "waiting for its path", "running"};
constexpr const char* kFireStates[] = {"ReturnFire", "HoldFire", "HoldGround"};
constexpr const char* kTaskData[] = {"none", "guard", "attack", "patrol", "transport"};
// transport.cpp's kinds: kLoad 1 .. kCallStaging 12
constexpr const char* kTransportKinds[] = {nullptr, "load", "call transport", "unload", "ferry", "wait for ferry",
                                           "refuel", "carrier land", "carrier retrieve", "carrier launch", "pod assist",
                                           "call teleport", "call staging platform"};
constexpr const char* kMotionTypes[] = {"None", "Land", "Air", "Water", "Biped", "SurfacingSub", "Amphibious",
                                        "Hover", "AmphibiousFloating", "Special"};
constexpr const char* kHorzEvents[] = {"Cruise", "TopSpeed", "Stopping", "Stopped"};
constexpr const char* kSplineStates[] = {nullptr, nullptr, nullptr, "stopping", "slowing to reconsider",
                                         "reversing while turning", "slowing from reversing", "driving", "done"};
constexpr const char* kSplineModes[] = {"stop", "through", "side-step", nullptr, "brake"};
constexpr const char* kNavStates[] = {"done", "failed", "thinking", "first path", "continuation", "following path",
                                      "following its formation slot"};
constexpr const char* kNavStatus[] = {"idle", "thinking", "steering"};
constexpr const char* kColTypes[] = {"none", "predicted meeting", "side-step", nullptr, "brake and wait",
                                     "brake for a side-stepper"};
constexpr const char* kAirStates[] = {"none", "attached", "ballistic", "crashed"};
constexpr const char* kAirVert[] = {"Top", "Bottom", "Up", "Down", "Hover"};
constexpr const char* kTargetTypes[] = {"none", "entity", "ground"};
constexpr const char* kRangeCategories[] = {"Undefined", "DirectFire", "IndirectFire", "AntiAir", "AntiNavy",
                                            "Countermeasure"};
constexpr const char* kWhyStands[] = {"moving", "dead", "being built", "carried or attached", "stunned",
                                      "a structure", "immobile", "out of fuel", "changing layer", "braking for a unit",
                                      "pushed back", "waiting for its path", "no path", "waiting for its formation leader",
                                      "waiting for its group", "waiting for a transport", "engaged (stands to fire)",
                                      "working", "at its goal", "idle", "standing (no cause found)"};
constexpr const char* kIntelKinds[] = {nullptr, "Vision", "WaterVision", "Radar", "Sonar", "Omni", "RadarStealthField",
                                       "SonarStealthField", "CloakField", "Jammer", "Spoof", "Cloak", "RadarStealth",
                                       "SonarStealth"};
template <size_t N>
constexpr int Count(const char* const (&)[N]) { return static_cast<int>(N); }

enum Why : int {
  kMoving = 0, kDead, kBeingBuilt, kCarried, kStunned, kStructure, kImmobile, kNoFuel, kLayerChange, kBraking,
  kPushed, kWaitPath, kNoPath, kWaitLeader, kWaitGroup, kWaitTransport, kEngaged, kWorking, kAtGoal, kIdle, kOther,
};

uint32_t IdOf(const Sim& sim, uint32_t ref) { return ref ? sim.IdOfRef(ref) : kNoId; }
void Put(float* d, const Vec3& v) { d[0] = v.x, d[1] = v.y, d[2] = v.z; }

void DescribeCommand(const Sim& sim, const UnitCommand& c, CommandDescription* o) {
  o->id = c.id;
  o->type = static_cast<int>(c.type);
  o->target = IdOf(sim, c.targetId);
  o->hasPos = c.hasPos;
  Put(o->pos, c.pos);
  o->blueprint = c.blueprintId;
  o->count = c.count;
  o->maxCount = c.maxCount;
  o->unitsSharing = static_cast<int>(c.units.size());
  o->formation = c.formation;
}

void DescribeTask(const Sim& sim, const BuildTask& t, int depth, std::vector<TaskDescription>* out) {
  if (depth > 12 || out->size() > 32) return;  // (a bound only: a task's children never lead back to it)
  TaskDescription d;
  d.depth = depth;
  d.type = static_cast<int>(t.type);
  d.order = t.order;
  d.state = t.state;
  if (t.bp) d.blueprint = t.bp->id;
  d.target = IdOf(sim, t.targetId);
  d.goal = IdOf(sim, t.goalId);
  Put(d.site, t.site);
  d.started = t.started;
  d.completed = t.completed;
  d.child = t.child;
  d.scriptTask = t.scriptTask;
  d.lastFraction = t.lastFraction;
  d.waitUntil = t.waitUntil;
  d.walking = t.moving;
  DescribeGuardData(t, &d.data);
  DescribeAttackData(t, &d.data);
  DescribePatrolData(t, &d.data);
  DescribeTransportData(t, &d.data);
  if (d.data.otherRef) d.data.otherRef = IdOf(sim, d.data.otherRef);  // (an id from here on, as every id here)
  out->push_back(std::move(d));
  BuildTask* kids[5] = {};
  const int n = TaskChildren(t, kids);
  for (int i = 0; i < n; ++i)
    if (kids[i]) DescribeTask(sim, *kids[i], depth + 1, out);
}

bool IsWorkState(int type, int state) {
  switch (static_cast<CommandType>(type)) {
    case CommandType::BuildMobile: return state == 4;
    case CommandType::BuildFactory: return state == 1;
    case CommandType::Upgrade: return state == 1;
    case CommandType::Repair: return state == 3 || state == 4;
    case CommandType::Reclaim: return state == 2;
    case CommandType::Capture: return state == 3;
    default: return false;
  }
}

// MoveDescription::whyStands (DERIVED): the first of these that holds, for a unit that does not move.
void WhyStands(const Sim& sim, const Unit* u, UnitDescription* d) {
  MoveDescription& m = d->move;
  m.whyUnit = kNoId;
  auto set = [&](int w, uint32_t unit = kNoId) {
    m.whyStands = w;
    m.whyUnit = unit;
  };
  if (m.speed >= 0.01f) return set(kMoving);
  if (u->dead || u->destroyQueued) return set(kDead);
  if (u->beingBuilt) return set(kBeingBuilt);
  if (u->parentId || u->transportedBy) return set(kCarried, d->parent != kNoId ? d->parent : d->transportedBy);
  if (u->stunned > 0) return set(kStunned);
  if (!m.mobile) return set(kStructure);
  if (u->immobile || u->unitStates.Has(US("Immobile"))) return set(kImmobile);
  if (m.air && u->fuelRatio == 0) return set(kNoFuel);
  if (m.layerChanging) return set(kLayerChange);
  const bool hasOrder = !u->commands.empty();
  if (!hasOrder && !m.hasGoal && !m.navActive && !(m.air && m.airSteering)) return set(kIdle);
  // (a unit at work stands by design: a navigator's failure or a collision record left from before says nothing then)
  for (const TaskDescription& t : d->tasks)
    if (IsWorkState(t.type, t.state)) return set(kWorking, t.target);
  if (u->unitStates.Has(US("Building")) || u->unitStates.Has(US("Repairing")) || u->unitStates.Has(US("Reclaiming")) ||
      u->unitStates.Has(US("Capturing")) || u->unitStates.Has(US("Upgrading")) || u->unitStates.Has(US("Enhancing")))
    return set(kWorking, d->economy.focus);
  const bool loading = u->unitStates.Has(US("TransportLoading")) || u->unitStates.Has(US("TransportUnloading"));
  if (loading && u->transport) return set(kWorking);  // (a transport that loads or unloads: its cargo comes to it)
  if (const BuildTask* at = ThreadAttackTask(u); at && at->state == 4 && d->headState == 2) return set(kEngaged);
  if (m.colType == 4 || m.colType == 5 || (m.colType == 1 && m.colTick <= sim.tick())) return set(kBraking, m.colUnit);
  if (m.pushed) return set(kPushed);
  if (d->headState == 1 || m.searchQueued || m.searchRunning || m.simQueuePlace >= 0 ||
      (m.navActive && (m.navState == 2 || m.navState == 3)))
    return set(kWaitPath);
  if (u->motion.failed || m.navProblem || (m.navActive && m.navState == 1) || !m.goalReachable) return set(kNoPath);
  if (m.navWaitingLeader) return set(kWaitLeader, m.navLeader != kNoId ? m.navLeader : m.formLeader);
  if (u->formMoveAsleep && (m.arrived || !m.hasGoal) && !m.formAllAtGoal) return set(kWaitGroup, m.formLeader);
  if (u->unitStates.Has(US("WaitingForTransport")) || u->unitStates.Has(US("WaitForFerry")) || loading)
    return set(kWaitTransport, d->ferry);
  if (m.arrived || (hasOrder && m.hasNav && !m.navActive)) return set(kAtGoal);
  if (!hasOrder) return set(kIdle);
  set(kOther);
}

void DescribeMove(const Sim& sim, const Unit* u, UnitDescription* d) {
  const UnitMotion& mo = u->motion;
  MoveDescription& m = d->move;
  m.mobile = mo.bp && mo.bp->mobile();
  m.motionType = mo.bp ? mo.bp->motionType : 0;
  const Vec3& lm = mo.lastMove;
  m.speed = std::sqrt(lm.x * lm.x + lm.y * lm.y + lm.z * lm.z) * 10.0f;
  // (an aircraft flies at its Air.MaxAirspeed, not Physics.MaxSpeed)
  m.topSpeed = mo.air && mo.air->bp ? mo.air->bp->maxAirspeed * mo.speedMult : mo.bp ? mo.bp->maxSpeed * mo.speedMult : 0;
  m.speedCap = mo.speedCap;
  m.horzEvent = mo.air ? mo.air->horzEvent : mo.horzEvent;
  m.splineState = mo.state;
  m.splineMode = mo.splineMode;
  m.splinePointsLeft = mo.hasSpline && mo.splineIdx < mo.spline.size() ? static_cast<int>(mo.spline.size() - mo.splineIdx) : 0;
  m.hasGoal = mo.hasGoal;
  m.passThrough = mo.passThrough;
  m.arrived = mo.arrived;
  m.failed = mo.failed;
  m.pushed = mo.pushed;
  m.ballistic = mo.ballistic;
  m.driveTick = mo.driveTick;
  if (!mo.path.empty()) {
    Put(m.goal, mo.path.back());
    if (mo.pathIndex < mo.path.size()) {
      Put(m.nextWaypoint, mo.path[mo.pathIndex]);
      m.waypointsLeft = static_cast<int>(mo.path.size() - mo.pathIndex);
    }
  }
  if (const LandNav* n = mo.nav.get()) {
    m.hasNav = true;
    m.navActive = n->active;
    m.navState = LandNavPathState(u);
    m.navStatus = LandNavStatus(u);
    // the goal cell's centre, as WorldOf (landnav.cpp) makes it: the cell + half the path finder's footprint, on
    // the ground or the water
    if (m.mobile) {
      const NamedFootprint& f = UnitFootprint(u);
      const float x = static_cast<float>(n->goal[0]) + std::max<int>(1, f.sizeX) * 0.5f;
      const float z = static_cast<float>(n->goal[1]) + std::max<int>(1, f.sizeZ) * 0.5f;
      const TerrainMap* map = sim.map();
      float y = map ? map->TerrainHeight(x, z) : 0;
      if (map && map->hasWater && y < map->waterElevation && !(f.caps & kLayerSeabed)) y = map->waterElevation;
      m.navGoal[0] = x, m.navGoal[1] = y, m.navGoal[2] = z;
    }
    m.navPathCells = static_cast<int>(n->path.size());
    m.navThinking = n->thinking;
    m.navProblem = n->problem;
    m.navFits = n->fits;
    m.navStuck = n->stuck;
    m.navWait = n->wait;
    m.navRetries = n->retries;
    m.navInFormation = n->inFormation;
    m.navWaitingLeader = n->waiting;
    m.navFollowing = n->following;
    m.navLeader = IdOf(sim, n->cachedLeader);
    m.searchQueued = n->pf.queued;
    m.searchRunning = n->pf.searching;
    m.goalReachable = n->pf.goalReachable;
    if (n->pf.queued) {
      int place = 0;
      for (const PathTraveler* p = n->pf.qPrev; p && place < 100000; p = p->qPrev) ++place;
      m.searchPlace = place;
    }
  }
  {
    int i = 0;
    for (const Unit* q : sim.pathQueue) {
      if (q == u) {
        m.simQueuePlace = i;
        break;
      }
      ++i;
    }
  }
  m.colType = mo.colType;
  m.colUnit = IdOf(sim, mo.colUnit);
  Put(m.colPos, mo.colPos);
  m.colTick = mo.colTick;
  if (const AirMotion* a = mo.air.get()) {
    m.air = true;
    m.airState = a->motionState;
    m.airVert = a->vertEvent;
    m.airSteering = a->steering;
    m.airInFormation = a->inFormation;
    m.airPending = a->pending;
    Put(m.airGoal, a->goal);
    Put(m.airTarget, a->target);
    m.airDest = IdOf(sim, a->destEntity);
  }
  if (const Formation* f = u->form) {
    m.inFormation = true;
    m.formScript = f->script;
    m.formType = f->type;
    m.formMembers = static_cast<int>(f->units.size());
  }
  m.formLeader = IdOf(sim, u->formLeader);
  Put(m.formSlot, u->formSlot);
  m.formRank = u->formRank;
  m.formAllAtGoal = u->formAllAtGoal;
  m.layerChanging = mo.layerBlend != 0;
}

void DescribeWeapons(const Sim& sim, const Unit* u, UnitDescription* d) {
  const bool flyerOffAir = u->motion.bp && u->motion.bp->canFly && u->layer != "Air";
  for (const UnitWeapon* w : u->weapons) {
    if (!w) continue;
    WeaponDescription o;
    o.index = w->index;
    o.label = w->label;
    o.enabled = w->enabled;
    o.manualFire = w->bp && w->bp->manualFire;
    o.rangeCategory = w->bp ? w->bp->rangeCategory : 0;
    // what MinR2 / MaxR2 (combat.cpp) give, without their write of an unset square
    const float min2 = w->minR2 >= 0 ? w->minR2 : (w->bp ? w->bp->minRadius * w->bp->minRadius : 0);
    const float max2 = w->maxR2 >= 0 ? w->maxR2 : (w->bp ? w->bp->maxRadius * w->bp->maxRadius : 0);
    o.minRange = std::sqrt(std::max(0.0f, min2));
    o.maxRange = std::sqrt(std::max(0.0f, max2));
    o.targetType = w->target.type;
    if (w->target.type == 1) o.target = IdOf(sim, w->target.fakeId ? w->target.fakeId : w->target.entityId);
    o.targetViaBlip = w->target.viaBlip;
    if (w->target.type == 2) Put(o.targetPos, w->target.pos);
    o.onTarget = w->onTarget;
    o.canReach = w->canReach;
    o.hasSolution = w->hasSolution;
    o.fireSuspended = w->fireSuspended;
    o.fireClock = w->fireClock;
    if (!w->fireSuspended && w->fireClock >= 0) o.nextShotTick = sim.tick() + static_cast<uint32_t>(std::max(w->fireClock, 1));
    o.mayFire = w->enabled && !o.manualFire && w->fireClock == 0 && u->fireState != 1 && w->target.type != 0 &&
                w->onTarget && u->stunned == 0 && !u->unitStates.Has(US("Busy")) && !flyerOffAir;
    o.nextAcquire = w->nextAcquire;
    o.shots = w->shots;
    o.misses = w->missCount;
    for (const AimController* a : w->aimControllers) {
      if (!a) continue;
      AimDescription ad;
      ad.label = a->label;
      ad.heading = a->heading;
      ad.pitch = a->pitch;
      ad.onTarget = a->onTarget;
      ad.tracking = a->tracking;
      ad.enabled = a->enabled;
      o.aims.push_back(std::move(ad));
    }
    d->weapons.push_back(std::move(o));
  }
}

void DescribeEconomy(const Sim& sim, const Unit* u, UnitDescription* d) {
  EconomyDescription& e = d->economy;
  for (int i = 0; i < 2; ++i) {
    e.consumptionPerSecond[i] = u->consumption[i];
    e.productionPerSecond[i] = u->production[i];
    e.consumedThisBeat[i] = u->consumedTick[i];
    e.producedThisBeat[i] = u->producedTick[i];
  }
  e.consumptionActive = u->consumptionActive;
  e.productionActive = u->productionActive;
  e.grantedShare = u->resourceConsumed;
  if (const EconRequest* r = u->request.get()) {
    e.hasRequest = true;
    for (int i = 0; i < 2; ++i) e.requestPerBeat[i] = r->requested[i], e.grantedPerBeat[i] = r->granted[i];
  }
  e.buildRate = u->buildRate;
  e.workProgress = u->workProgress;
  e.focus = IdOf(sim, u->focusId);
  if (const Entity* f = u->focusId ? sim.FindEntity(u->focusId) : nullptr) {
    if (f->blueprint) e.focusBlueprint = f->blueprint->id;
    if (f->kind == Entity::Kind::Unit) e.focusFraction = f->fractionComplete;
  }
  e.guarded = IdOf(sim, u->guardedId);
  e.weaponTarget = IdOf(sim, u->weaponTargetId);
  for (uint32_t g : u->guarders) e.guarders.push_back(IdOf(sim, g));
  std::sort(e.guarders.begin(), e.guarders.end());
  e.armReady = u->armReady;
  if (const Army* a = u->army) {
    for (int i = 0; i < 2; ++i) {
      e.armyStored[i] = a->econ.stored[i];
      e.armyMaxStorage[i] = a->econ.maxStorage[i];
      e.armyRequested[i] = a->econ.requested[i];
      e.armyUsage[i] = a->econ.usage[i];
      e.armyIncome[i] = a->econ.incomeStat[i];
    }
    e.stallEnergy = e.armyRequested[0] > 0 && e.armyUsage[0] < 0.999f * e.armyRequested[0];
    e.stallMass = e.armyRequested[1] > 0 && e.armyUsage[1] < 0.999f * e.armyRequested[1];
  }
}

void DescribeIntel(const Sim& sim, const Unit* u, UnitDescription* d) {
  IntelDescription& o = d->intel;
  if (const EntityIntel* in = u->intel.get()) {
    o.has = true;
    for (int s = 1; s <= 8; ++s) {
      o.exists[s] = in->h[s].exists;
      o.enabled[s] = in->h[s].enabled;
      o.radius[s] = in->h[s].radius;
    }
    for (int f = 9; f <= 13; ++f) o.flagHas[f] = in->has[f], o.flagOn[f] = in->on[f];
    o.jammerBlips = in->jammerBlips;
    o.jamMin = in->jamMin;
    o.jamMax = in->jamMax;
  }
  const size_t armies = std::min<size_t>(sim.armies().size(), static_cast<size_t>(kReconArmies));
  o.reconByArmy.assign(u->recon, u->recon + armies);
}

}  // namespace

const char* Name(DescribeEnum which, int v) {
  switch (which) {
    case DescribeEnum::CommandType: return Pick(kCommandTypes, Count(kCommandTypes), v);
    case DescribeEnum::HeadState: return Pick(kHeadStates, Count(kHeadStates), v);
    case DescribeEnum::FireState: return Pick(kFireStates, Count(kFireStates), v);
    case DescribeEnum::TaskData: return Pick(kTaskData, Count(kTaskData), v);
    case DescribeEnum::TransportKind: return Pick(kTransportKinds, Count(kTransportKinds), v);
    case DescribeEnum::MotionType: return Pick(kMotionTypes, Count(kMotionTypes), v);
    case DescribeEnum::HorzEvent: return Pick(kHorzEvents, Count(kHorzEvents), v);
    case DescribeEnum::SplineState: return Pick(kSplineStates, Count(kSplineStates), v);
    case DescribeEnum::SplineMode: return Pick(kSplineModes, Count(kSplineModes), v);
    case DescribeEnum::NavState: return Pick(kNavStates, Count(kNavStates), v);
    case DescribeEnum::NavStatus: return Pick(kNavStatus, Count(kNavStatus), v);
    case DescribeEnum::ColType: return Pick(kColTypes, Count(kColTypes), v);
    case DescribeEnum::AirState: return Pick(kAirStates, Count(kAirStates), v);
    case DescribeEnum::AirVert: return Pick(kAirVert, Count(kAirVert), v);
    case DescribeEnum::TargetType: return Pick(kTargetTypes, Count(kTargetTypes), v);
    case DescribeEnum::RangeCategory: return Pick(kRangeCategories, Count(kRangeCategories), v);
    case DescribeEnum::WhyStands: return Pick(kWhyStands, Count(kWhyStands), v);
    case DescribeEnum::IntelKind: return Pick(kIntelKinds, Count(kIntelKinds), v);
  }
  return "?";
}

// The states each task's Tick names (build.cpp TickMobileBuild, TickFactoryBuild, TickUpgrade, TickRepair,
// TickReclaim, the capture task; TickGuard; combat.cpp AttackStep).
const char* TaskStateName(int type, int state, int transportKind) {
  // transport.cpp's tasks, by kind (one order makes different tasks on the transport and on its cargo: a
  // TransportLoadUnits is a load on the one and a call on the other), in the words of their TaskTick's comments
  // (TickLoad, TickCall, TickUnload, TickFerry, TickWaitFerry, TickCarrierLand, TickCarrierRetrieve,
  // TickCarrierLaunch, TickPod, TickCallTeleport, TickCallStaging). The refuel (6) is left out: TickRefuel's and
  // TickRefuelCarrier's states differ and the description does not say which one runs.
  static constexpr const char* load[] = {"holding pattern", "to the pickup point", "the move to the pickup point",
                                         "waiting for the units", "holding the loaded units"};
  static constexpr const char* call[] = {"waiting for the load", "to the pickup cell", "the walk",
                                         "beaming up"};
  static constexpr const char* unload[] = {"starting", nullptr, "the landing move", "the detach"};
  static constexpr const char* ferry[] = {"landing at the beacon", "outbound", "dropping at the last point",
                                          "back", "home"};
  static constexpr const char* waitFerry[] = {"walking beside the beacon", "the walk ended", "waiting for the ferry",
                                              "carried"};
  static constexpr const char* carrierLand[] = {"reserving a bone", "the approach move",
                                                "waiting for a surfaced carrier", "the final landing move", "stored"};
  static constexpr const char* carrierRetrieve[] = {"stopping (or surfacing)", "surfacing",
                                                    "waiting until every aircraft has landed"};
  static constexpr const char* carrierLaunch[] = {"stopping", "the Guard of the point", "launching", "done"};
  static constexpr const char* pod[] = {"starting", "a spot on the owner", "flying to the spot", "dock", "docked"};
  static constexpr const char* callTeleport[] = {"waiting for the load", "walking to a free spot",
                                                 "walking under the attach point", "waiting for the beacon",
                                                 "teleported"};
  static constexpr const char* callStaging[] = {"waiting for the load", "waiting for a bone", "landing on the bone",
                                                "attach", "holding by the platform"};
  switch (transportKind) {
    case 0: break;
    case 1: return Pick(load, Count(load), state);
    case 2: return Pick(call, Count(call), state);
    case 3: return Pick(unload, Count(unload), state);
    case 4: return Pick(ferry, Count(ferry), state);
    case 5: return Pick(waitFerry, Count(waitFerry), state);
    case 7: return Pick(carrierLand, Count(carrierLand), state);
    case 8: return Pick(carrierRetrieve, Count(carrierRetrieve), state);
    case 9: return Pick(carrierLaunch, Count(carrierLaunch), state);
    case 10: return Pick(pod, Count(pod), state);
    case 11: return Pick(callTeleport, Count(callTeleport), state);
    case 12: return Pick(callStaging, Count(callStaging), state);
    default: return "?";
  }
  static constexpr const char* mobile[] = {"to the site", "at the site", "facing", "starting the structure",
                                           "building", "done"};
  static constexpr const char* factory[] = {"starting", "building", "finishing", "rolling off", "done"};
  static constexpr const char* upgrade[] = {"starting", "upgrading", nullptr, "done"};
  static constexpr const char* repair[] = {"to the target", "in range", "facing", "waiting for the arm", "repairing",
                                           "done"};
  static constexpr const char* reclaim[] = {"starting", "getting in range", "reclaiming"};
  static constexpr const char* capture[] = {"to the target", "arrived", "costs", "capturing", "done"};
  static constexpr const char* guard[] = {"walking to the factory", "move ended", "coming back", "guarding"};
  static constexpr const char* attack[] = {"waiting for its partners", "starting", "backing off", "chasing",
                                           "engaged", "ending"};
  switch (static_cast<CommandType>(type)) {
    case CommandType::BuildMobile: return Pick(mobile, Count(mobile), state);
    case CommandType::BuildFactory: return Pick(factory, Count(factory), state);
    case CommandType::Upgrade: return Pick(upgrade, Count(upgrade), state);
    case CommandType::Repair: return Pick(repair, Count(repair), state);
    case CommandType::Reclaim: return Pick(reclaim, Count(reclaim), state);
    case CommandType::Capture: return Pick(capture, Count(capture), state);
    case CommandType::Guard: return Pick(guard, Count(guard), state);
    case CommandType::Attack:
    case CommandType::FormAttack:
    case CommandType::OverCharge: return Pick(attack, Count(attack), state);
    default: return "?";
  }
}

bool DescribeUnit(const Sim& sim, uint32_t unitId, UnitDescription* out) {
  const Entity* e = sim.FindEntityById(unitId);
  if (!e || e->kind != Entity::Kind::Unit) return false;
  const Unit* u = static_cast<const Unit*>(e);
  UnitDescription d;
  d.tick = sim.tick();
  // 1. identity and state
  d.id = u->id;
  if (u->blueprint) d.blueprint = u->blueprint->id;
  d.army = u->army ? u->army->index : 0;
  Put(d.position, u->position);
  const Quat& q = u->orientation;
  d.orientation[0] = q.x, d.orientation[1] = q.y, d.orientation[2] = q.z, d.orientation[3] = q.w;
  d.heading = std::atan2(2.0f * (q.x * q.z + q.w * q.y), 1.0f - 2.0f * (q.x * q.x + q.y * q.y));
  d.layer = u->layer;
  d.health = u->health;
  d.maxHealth = u->maxHealth;
  d.fractionComplete = u->fractionComplete;
  for (const std::string& s : u->unitStates) d.states.push_back(s);
  d.dead = u->dead;
  d.destroyQueued = u->destroyQueued;
  d.killCleanup = u->killCleanup;
  d.beingBuilt = u->beingBuilt;
  d.busy = u->busy || u->unitStates.Has(US("Busy"));
  d.blockCommandQueue = u->blockCommandQueue;
  d.paused = u->paused;
  d.immobile = u->immobile;
  d.stunnedTicks = u->stunned;
  d.fireState = u->fireState;
  d.fuelRatio = u->fuelRatio;
  d.shieldRatio = u->shieldRatio;
  d.parent = IdOf(sim, u->parentId);
  d.transportedBy = IdOf(sim, u->transportedBy);
  d.ferry = IdOf(sim, u->ferryUnit);
  d.creator = IdOf(sim, u->creatorId);
  d.builder = IdOf(sim, u->builderId);
  for (const Unit* c : sim.AttachedUnits())
    if (c && static_cast<uint32_t>(c->parentId) == u->handle) d.carrying.push_back(c->id);
  std::sort(d.carrying.begin(), d.carrying.end());
  if (const TransportObj* t = u->transport.get())
    for (uint32_t r : t->stored) d.stored.push_back(IdOf(sim, r));
  if (const Platoon* p = u->platoon) {
    d.platoon = p->name;
    d.platoonPlan = p->plan;
  }
  // 2. orders
  for (const auto& c : u->commands)
    if (c) {
      CommandDescription cd;
      DescribeCommand(sim, *c, &cd);
      d.commands.push_back(std::move(cd));
    }
  d.headState = u->headState;
  d.headType = u->headType;
  d.headStartTick = u->headStartTick;
  d.isFactory = u->isFactoryBuilder;
  for (const auto& c : u->factoryCommands)
    if (c) {
      CommandDescription cd;
      DescribeCommand(sim, *c, &cd);
      d.factoryQueue.push_back(std::move(cd));
    }
  d.repeatQueue = u->repeatQueue;
  d.customName = u->customName;
  d.hasRallyPoint = u->hasRallyPoint;
  Put(d.rallyPoint, u->rallyPoint);
  // 3. tasks
  if (u->task) DescribeTask(sim, *u->task, 0, &d.tasks);
  d.moveWithoutTask = !u->task && !u->commands.empty() && u->headState == 2;
  d.threadAsleepOnMove = TaskThreadAsleepOnMove(u);
  d.formMoveAsleep = u->formMoveAsleep;
  d.dispatchResult = u->dispatchResult;
  // 4 .. 7
  DescribeMove(sim, u, &d);
  DescribeWeapons(sim, u, &d);
  DescribeEconomy(sim, u, &d);
  DescribeIntel(sim, u, &d);
  WhyStands(sim, u, &d);  // (last: it reads the parts above)
  *out = std::move(d);
  return true;
}

namespace {

struct Text {
  std::string s;
  __attribute__((format(printf, 2, 3))) void F(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) s.append(buf, static_cast<size_t>(std::min<int>(n, sizeof buf - 1)));
  }
};
// an id as the logs write it; "-" for none
std::string Hex(uint32_t id) {
  if (id == kNoId) return "-";
  char b[16];
  std::snprintf(b, sizeof b, "0x%x", id);
  return b;
}
void Command(Text& t, const char* indent, int i, const CommandDescription& c) {
  t.F("%s[%d] %s %s", indent, i, Hex(c.id).c_str(), Name(DescribeEnum::CommandType, c.type));
  if (c.target != kNoId) t.F(" target %s", Hex(c.target).c_str());
  if (c.hasPos) t.F(" at %.1f %.1f %.1f", c.pos[0], c.pos[1], c.pos[2]);
  if (!c.blueprint.empty()) t.F(" bp %s x%d/%d", c.blueprint.c_str(), c.count, c.maxCount);
  t.F(" shared %d", c.unitsSharing);
  if (!c.formation.empty()) t.F(" form '%s'", c.formation.c_str());
  t.F("\n");
}

}  // namespace

std::string DescribeUnitText(const UnitDescription& d) {
  Text t;
  t.F("unit %s %s army %d tick %u (describe v%d)\n", Hex(d.id).c_str(), d.blueprint.c_str(), d.army, d.tick,
      d.version);
  if (!d.customName.empty()) t.F("  named '%s'\n", d.customName.c_str());
  t.F("  at %.2f %.2f %.2f heading %.3f layer %s health %.0f/%.0f built %.3f\n", d.position[0], d.position[1],
      d.position[2], d.heading, d.layer.c_str(), d.health, d.maxHealth, d.fractionComplete);
  t.F("  states:");
  if (d.states.empty()) t.F(" -");
  for (const std::string& s : d.states) t.F(" %s", s.c_str());
  t.F("\n  flags:%s%s%s%s%s%s%s%s stun %d fire %s fuel %.2f shield %.2f\n", d.dead ? " DEAD" : "",
      d.destroyQueued ? " destroy-queued" : "", d.killCleanup ? " killed" : "", d.beingBuilt ? " being-built" : "",
      d.busy ? " busy" : "", d.blockCommandQueue ? " block-queue" : "", d.paused ? " paused" : "",
      d.immobile ? " immobile" : "", d.stunnedTicks, Name(DescribeEnum::FireState, d.fireState), d.fuelRatio,
      d.shieldRatio);
  t.F("  links: parent %s carried-by %s ferry %s creator %s builder %s carrying", Hex(d.parent).c_str(),
      Hex(d.transportedBy).c_str(), Hex(d.ferry).c_str(), Hex(d.creator).c_str(), Hex(d.builder).c_str());
  if (d.carrying.empty()) t.F(" -");
  for (uint32_t c : d.carrying) t.F(" %s", Hex(c).c_str());
  if (!d.stored.empty()) {
    t.F(" stored");
    for (uint32_t c : d.stored) t.F(" %s", Hex(c).c_str());
  }
  if (!d.platoon.empty() || !d.platoonPlan.empty()) t.F(" platoon '%s' plan '%s'", d.platoon.c_str(), d.platoonPlan.c_str());
  t.F("\n");
  // 2
  t.F("  orders %zu, head %s", d.commands.size(), Name(DescribeEnum::HeadState, d.headState));
  if (d.headState != 0 && !d.commands.empty())
    t.F(" as %s since %u", Name(DescribeEnum::CommandType, d.headType), d.headStartTick);
  if (d.repeatQueue) t.F(", repeat");
  t.F("\n");
  for (size_t i = 0; i < d.commands.size() && i < 8; ++i) Command(t, "    ", static_cast<int>(i), d.commands[i]);
  if (d.commands.size() > 8) t.F("    ... %zu more\n", d.commands.size() - 8);
  if (d.isFactory) {
    t.F("  rally queue %zu", d.factoryQueue.size());
    if (d.hasRallyPoint) t.F(", rally point %.1f %.1f %.1f", d.rallyPoint[0], d.rallyPoint[1], d.rallyPoint[2]);
    t.F("\n");
    for (size_t i = 0; i < d.factoryQueue.size() && i < 4; ++i) Command(t, "    ", static_cast<int>(i), d.factoryQueue[i]);
  }
  // 3
  t.F("  tasks %zu%s%s%s", d.tasks.size(), d.moveWithoutTask ? ", the head runs as a plain move (no task object)" : "",
      d.threadAsleepOnMove ? ", thread asleep on a move" : "", d.formMoveAsleep ? ", asleep in its form-move" : "");
  if (d.dispatchResult) t.F(", dispatch result %d", d.dispatchResult);
  t.F("\n");
  for (const TaskDescription& k : d.tasks) {
    t.F("    %*s%s '%s' state %d (%s)", k.depth * 2, "", Name(DescribeEnum::CommandType, k.type), k.order.c_str(),
        k.state, TaskStateName(k.type, k.state, k.data.data == 4 ? k.data.transportKind : 0));
    if (!k.blueprint.empty()) t.F(" bp %s", k.blueprint.c_str());
    if (k.target != kNoId) t.F(" on %s", Hex(k.target).c_str());
    if (k.goal != kNoId) t.F(" goal %s", Hex(k.goal).c_str());
    if (k.lastFraction > 0) t.F(" at %.3f", k.lastFraction);
    if (k.completed) t.F(" completed");
    if (k.scriptTask) t.F(" script-task");
    const TaskDataDescription& x = k.data;
    const bool sleeps = k.waitUntil == 0xffffffffu || k.waitUntil > d.tick;
    t.F(" waits:%s", sleeps || k.walking || x.moveRunning || x.hasChild ? "" : " -");
    if (k.waitUntil == 0xffffffffu) t.F(" an event (suspended)");
    else if (k.waitUntil > d.tick) t.F(" tick %u", k.waitUntil);
    if (k.walking) t.F(" its walk");
    if (x.moveRunning) t.F(" a pushed move");
    if (x.hasChild) t.F(" its child");
    if (x.data) {
      t.F(" | %s", Name(DescribeEnum::TaskData, x.data));
      if (x.data == 4) t.F(" %s", Name(DescribeEnum::TransportKind, x.transportKind));
      if (x.otherRef) t.F(" with %s", Hex(x.otherRef).c_str());
      if (x.hasPos) t.F(" pos %.1f %.1f %.1f", x.pos[0], x.pos[1], x.pos[2]);
      if (x.result) t.F(" result %d", x.result);
      if (x.data == 2) t.F(" listening %d", x.listening ? 1 : 0);
      if (x.data == 3) t.F(" atGoal %d%s", x.atGoal ? 1 : 0, x.aggressive ? " aggressive" : "");
      if (x.count) t.F(" count %d", x.count);
    }
    t.F("\n");
  }
  // 4
  const MoveDescription& m = d.move;
  t.F("  move: %s speed %.2f of %.2f", Name(DescribeEnum::MotionType, m.motionType), m.speed, m.topSpeed);
  if (m.speedCap > 0) t.F(" cap %.2f", m.speedCap);
  t.F(" %s", Name(DescribeEnum::HorzEvent, m.horzEvent));
  if (!m.air && m.mobile)
    t.F(" spline %s mode %s pts %d", Name(DescribeEnum::SplineState, m.splineState),
        Name(DescribeEnum::SplineMode, m.splineMode), m.splinePointsLeft);
  if (m.hasGoal && m.waypointsLeft > 0)
    t.F(" goal %.1f %.1f next %.1f %.1f left %d drive %u%s", m.goal[0], m.goal[2], m.nextWaypoint[0], m.nextWaypoint[2],
        m.waypointsLeft, m.driveTick, m.passThrough ? " through" : "");
  t.F("%s%s%s%s%s\n", m.arrived ? " arrived" : "", m.failed ? " FAILED" : "", m.pushed ? " pushed" : "",
      m.ballistic ? " ballistic" : "", m.layerChanging ? " layer-change" : "");
  if (m.hasNav)
    t.F("  nav: %s, %s, goal %.1f %.1f %.1f cells %d%s%s fits %d stuck %d wait %d retries %d%s%s%s leader %s\n",
        m.navActive ? "active" : "inactive", Name(DescribeEnum::NavState, m.navState), m.navGoal[0], m.navGoal[1],
        m.navGoal[2], m.navPathCells, m.navThinking ? " thinking" : "", m.navProblem ? " PROBLEM" : "", m.navFits ? 1 : 0,
        m.navStuck, m.navWait, m.navRetries, m.navInFormation ? " in-formation" : "",
        m.navWaitingLeader ? " waiting-for-leader" : "", m.navFollowing ? " following" : "", Hex(m.navLeader).c_str());
  if (m.searchQueued || m.searchRunning || m.simQueuePlace >= 0 || !m.goalReachable)
    t.F("  search: %s%s place %d, sim queue place %d, goal reachable %d\n", m.searchQueued ? "queued" : "",
        m.searchRunning ? "running" : "", m.searchPlace, m.simQueuePlace, m.goalReachable ? 1 : 0);
  if (m.colType)
    t.F("  collision record: %s with %s at %.1f %.1f %.1f due %u\n", Name(DescribeEnum::ColType, m.colType),
        Hex(m.colUnit).c_str(), m.colPos[0], m.colPos[1], m.colPos[2], m.colTick);
  if (m.air)
    t.F("  air: %s vert %s%s goal %.1f %.1f %.1f target %.1f %.1f %.1f dest %s%s%s\n",
        Name(DescribeEnum::AirState, m.airState), Name(DescribeEnum::AirVert, m.airVert), m.airSteering ? " steering" : "",
        m.airGoal[0], m.airGoal[1], m.airGoal[2], m.airTarget[0], m.airTarget[1], m.airTarget[2], Hex(m.airDest).c_str(),
        m.airInFormation ? " in-formation" : "", m.airPending ? " goal-pending" : "");
  if (m.inFormation)
    t.F("  formation '%s' (%s) members %d leader %s slot %.1f %.1f rank %.1f all-at-goal %d\n", m.formScript.c_str(),
        Name(DescribeEnum::CommandType, m.formType), m.formMembers, Hex(m.formLeader).c_str(), m.formSlot[0],
        m.formSlot[2], m.formRank, m.formAllAtGoal ? 1 : 0);
  t.F("  derived: why it stands = %s", Name(DescribeEnum::WhyStands, m.whyStands));
  if (m.whyUnit != kNoId) t.F(" (%s)", Hex(m.whyUnit).c_str());
  t.F(" [first of the held causes in describe.h's order; moving = speed >= 0.01]\n");
  // 5
  for (const WeaponDescription& w : d.weapons) {
    t.F("  weapon %d '%s' %s %.0f-%.0f%s%s target %s", w.index, w.label.c_str(),
        Name(DescribeEnum::RangeCategory, w.rangeCategory), w.minRange, w.maxRange, w.enabled ? "" : " DISABLED",
        w.manualFire ? " manual" : "", Name(DescribeEnum::TargetType, w.targetType));
    if (w.targetType == 1) t.F(" %s%s", Hex(w.target).c_str(), w.targetViaBlip ? " (blip)" : "");
    if (w.targetType == 2) t.F(" %.1f %.1f %.1f", w.targetPos[0], w.targetPos[1], w.targetPos[2]);
    t.F(" on-target %d reach %d clock %d%s acquire %u shots %d misses %d\n", w.onTarget ? 1 : 0, w.canReach ? 1 : 0,
        w.fireClock, w.fireSuspended ? " suspended" : "", w.nextAcquire, w.shots, w.misses);
    t.F("    derived: next shot %s, may fire %d [the ENGINE's gate from held fields, not the weapon script's state]",
        w.nextShotTick == kNoId ? "none" : std::to_string(w.nextShotTick).c_str(), w.mayFire ? 1 : 0);
    for (const AimDescription& a : w.aims)
      t.F("; aim '%s' %.3f %.3f%s%s", a.label.c_str(), a.heading, a.pitch, a.onTarget ? " on" : " off",
          a.tracking ? " tracking" : "");
    t.F("\n");
  }
  // 6
  const EconomyDescription& e = d.economy;
  t.F("  economy: asks E %.2f M %.2f /s%s, makes E %.2f M %.2f /s%s; this beat used E %.3f M %.3f made E %.3f M %.3f; granted %.3f",
      e.consumptionPerSecond[0], e.consumptionPerSecond[1], e.consumptionActive ? " (on)" : " (off)",
      e.productionPerSecond[0], e.productionPerSecond[1], e.productionActive ? " (on)" : " (off)",
      e.consumedThisBeat[0], e.consumedThisBeat[1], e.producedThisBeat[0], e.producedThisBeat[1], e.grantedShare);
  if (e.buildRate > 0 || e.focus != kNoId)
    t.F("; build rate %.1f work %.3f focus %s %s%s", e.buildRate, e.workProgress, Hex(e.focus).c_str(),
        e.focusBlueprint.c_str(), e.armReady ? "" : " arm-not-ready");
  if (e.focusFraction >= 0) t.F(" at %.3f", e.focusFraction);
  if (e.guarded != kNoId) t.F("; guards %s", Hex(e.guarded).c_str());
  if (e.weaponTarget != kNoId) t.F("; its weapon aims at %s", Hex(e.weaponTarget).c_str());
  if (!e.guarders.empty()) t.F("; guarded by %zu", e.guarders.size());
  t.F("\n");
  t.F("  army: stored E %.0f/%lld M %.0f/%lld, last beat asked E %.2f M %.2f got E %.2f M %.2f; derived: stall E %d M %d "
      "[got < 0.999 x asked]\n",
      e.armyStored[0], static_cast<long long>(e.armyMaxStorage[0]), e.armyStored[1],
      static_cast<long long>(e.armyMaxStorage[1]), e.armyRequested[0], e.armyRequested[1], e.armyUsage[0],
      e.armyUsage[1], e.stallEnergy ? 1 : 0, e.stallMass ? 1 : 0);
  // 7
  const IntelDescription& in = d.intel;
  t.F("  intel:");
  if (!in.has) t.F(" none");
  for (int s = 1; s <= 8; ++s)
    if (in.exists[s]) t.F(" %s %u%s", Name(DescribeEnum::IntelKind, s), in.radius[s], in.enabled[s] ? "" : " off");
  for (int f = 9; f <= 13; ++f)
    if (in.flagHas[f]) t.F(" %s%s", Name(DescribeEnum::IntelKind, f), in.flagOn[f] ? " on" : " off");
  t.F("; known to");
  bool any = false;
  for (size_t a = 0; a < in.reconByArmy.size(); ++a)
    if (in.reconByArmy[a]) {
      t.F(" %zu:%#x", a + 1, in.reconByArmy[a]);
      any = true;
    }
  if (!any) t.F(" -");
  t.F("\n");
  return t.s;
}

}  // namespace moho
