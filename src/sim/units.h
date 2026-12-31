// Units, weapons, props and platoons: the engine objects that scripts create and drive.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "sim/combat.h"
#include "sim/economy.h"
#include "sim/entity.h"
#include "sim/motion.h"

namespace moho {

// How many armies can know of a unit: an entry each in Unit::recon and ReconBlip::rflags. (The original keeps a list as
// long as the session's armies. 16 players and a map's civilian armies are more than 16: with 16 entries what the 17th
// army saw was written over the fields behind them, and the unit lost its weapons. Sim::CreateArmies takes no more.)
constexpr int kReconArmies = 32;

class Unit;
class Platoon;
class Sim;
struct UnitCommand;
class NavigatorObject;

class UnitWeapon : public ScriptObject {
 public:
  UnitWeapon() { typeBits |= kTypeWeapon; }
  Unit* unit = nullptr;
  int index = 0;          // 1-based, as GetWeapon(i)
  int bpIndex = 0;        // 1-based, its entry in bp.Weapon (DummyWeapon entries counted; for a host's lists only)
  std::string label;
  int bpRef = LUA_NOREF;  // the weapon's blueprint table (bp.Weapon[i]), in the match's own state
  void PushBlueprint(lua_State* L) const;  // that table, or a think state's own one of the same blueprint
  bool enabled = true;
  // Combat state (sim/combat.cpp; the original's UnitWeapon, ctor 0x6d4310)
  const WeaponBp* bp = nullptr;
  const BlueprintInfo* projBp = nullptr;
  // per-instance overrides (< 0: the blueprint's value; MaxHeightDiff starts at +inf)
  float ovFiringTolerance = -1, ovRateOfFire = -1, ovMinRadius = -1, ovMaxRadius = -1;
  float minR2 = 0, maxR2 = 0;
  float ovMaxHeightDiff = 0;  // set to +inf at init
  std::string ovDamageType;
  float ovDamageRadius = -1, ovDamage = -1;
  int aimBone = -1;
  std::string fireControl = "Default";
  AiTarget target;
  bool onTarget = true;     // aim on-target flag (+0xf0)
  bool canReach = true;     // has a firing solution (+0x174)
  Vec3 solution;            // firing solution direction (+0x178), NaN = none
  bool hasSolution = false;
  std::vector<uint64_t> disallow, onlyAllow;  // category sets (empty: none)
  // The same two sets as entries of Sim::categorySets (-1: the set is empty), for UnitView's WeaponView (ui request
  // 37). Set with them in InitUnitWeapon; nothing changes them later (no script call writes weapon+0xf8 / +0x120).
  int disallowSet = -1, onlyAllowSet = -1;
  int layerCaps = 0;
  float firingRandomness = 0;
  std::vector<std::vector<uint64_t>> priorities;
  struct BlackEntry { uint32_t id; int counter; };  // (weapon +0x160: a WeakPtr to the entity and a count, 12 bytes)
  std::vector<BlackEntry> blacklist;
  int missCount = 0, shots = 0;
  int fireClock = 0;
  // the fire task's thread is off the attacker's run list (CFireWeaponTask::Execute returned -2: disabled or
  // manual fire, clock run down) until SetTarget or SetEnabled(true) links it back in, at the end
  bool fireSuspended = false;
  uint32_t nextAcquire = 0;  // tick the acquire task runs next
  int suppress = 0;
  bool firstAcquire = true;
  std::vector<class AimController*> aimControllers;
};

// Blueprint values the engine reads for units, cached per blueprint (sim/economy.cpp).
struct UnitBpData {
  float buildCostEnergy = 0, buildCostMass = 0, buildTime = 0, buildRate = 0;
  float storage[2] = {0, 0};  // StorageEnergy, StorageMass
  bool naturalProducer = false, needToFaceTargetToBuild = false;
  float maxBuildDistance = 0;
  float sacrificeMult[2] = {0, 0};  // Economy.SacrificeEnergyMult (bp+0x560), SacrificeMassMult (bp+0x55c)
  float regenRate = 0, maxHealth = 1;
  // what a builder's repair reads of the target's blueprint itself (UpdateWorkProgress 0x5f5c26, not the unit's
  // own copies, which scripts may change): Physics.FuelUseTime (bp+0x304), FuelRechargeRate (bp+0x308) and
  // Defense.Shield.RegenAssistMult (bp+0x45c; the engine's default 1)
  float bpFuelUseTime = 0, bpFuelRechargeRate = 0, regenAssistMult = 1;
  bool initialAutoMode = false;  // AI.InitialAutoMode (bp+0x48d)
  float sizeX = 1, sizeY = 1, sizeZ = 1, collisionOffsetY = 0;
  float collisionOffsetX = 0, collisionOffsetZ = 0;
  std::vector<uint64_t> buildable;  // Economy.BuildableCategory (union of the expressions)
  std::string buildRestriction;     // Physics.BuildRestriction
  int buildOnLayerCaps = 1;         // Physics.BuildOnLayerCaps (layer bits)
  float skirtOffsetX = 0, skirtOffsetZ = 0, skirtSizeX = 0, skirtSizeZ = 0;
  std::vector<float> occupyRects;   // Physics.OccupyRects (bp+0x310): centre x, z offsets, half sizes x, z per rect
  bool structure = false;           // no motion type (the build grid applies)
  float maxGroundVariation = 1;
  bool flattenSkirt = false;
  float capCost = 1;
  float initialRallyX = 0, initialRallyZ = 0;
  bool hasBuilder = false;          // it can build (non-empty BuildableCategory, or category REBUILDER)
};
const UnitBpData& GetUnitBpData(lua_State* L, const BlueprintInfo& bp);
// CArmyImpl::GetArmyUnitCostTotal 0x6fdd60: the General.CapCost of the army's units, summed at each call in the order of
// their ids, without those in the state NoCost (killed, or giving way to their upgrade).
float ArmyUnitCost(const Army& a);
// What a unit of this blueprint counts against an army's unit cap: its General.CapCost, or 0 where the lobby's choice takes
// it out (Sim::freeCap).
float CapCostOf(Sim& sim, lua_State* L, const BlueprintInfo& bp);
// Sim::CreateUnit 0x7489e0's first test (0x7489f6..0x748a4c): the army's units and this one's General.CapCost above its
// unit cap, on an army that does not ignore it: no unit, and the brain's OnUnitCapLimitReached runs.
bool RefusedByUnitCap(Sim& sim, lua_State* L, Army* army, const BlueprintInfo& bp);
// While one lives, a host's view is reading (sim/sim_view.cpp BuildSiteOf): GetUnitBpData reads a blueprint the sim
// has not read yet into a cache of the views' own, through reads that make and check nothing in the state, so the
// sim's own first read of it (its collector checks, a key string it makes) stays where it would be without the
// view. Only for the views, on the thread they run on.
struct ViewReadScope {
  ViewReadScope();
  ~ViewReadScope();
  ViewReadScope(const ViewReadScope&) = delete;
  ViewReadScope& operator=(const ViewReadScope&) = delete;
};
// An EUnitState name (reflection 0x55bba0); Lua calls with any other name raise "Invalid enum value".
bool IsUnitStateName(const char* name);

// The unit's states (unit+0x4a0's EUnitState bits in the original). The string set is the truth and keeps its order
// (the fingerprint walks it); beside it a bit per EUnitState name (the reflection's order, as the recorder's
// kUnitStates) is set and cleared with it, so a test of a known state is one bit, not a walk of a tree of strings
// (B1 at cores: the string tests were 27 s of the sim thread's 729 s, 11.6 s of it in the path searches' unit test).
// A name outside the list (none is inserted today) is asked of the set itself.
constexpr int UnitStateIndex(std::string_view s) {
  switch (s.size()) {
    case 4: if (s == "Busy") return 13; break;
    case 6: if (s == "Moving") return 2; if (s == "Diving") return 17; if (s == "NoCost") return 41; break;
    case 8: if (s == "Immobile") return 1; if (s == "Guarding") return 4; if (s == "Building") return 5; if (s == "MovingUp") return 11; if (s == "Attached") return 14; if (s == "Ferrying") return 20; break;
    case 9: if (s == "Attacking") return 3; if (s == "Upgrading") return 6; if (s == "Repairing") return 16; if (s == "Surfacing") return 18; if (s == "Capturing") return 26; if (s == "Refueling") return 30; if (s == "GuardBusy") return 31; if (s == "Enhancing") return 38; if (s == "NoReclaim") return 40; break;
    case 10: if (s == "MovingDown") return 10; if (s == "Patrolling") return 12; if (s == "Reclaiming") return 28; if (s == "BeingBuilt") return 39; break;
    case 11: if (s == "Teleporting") return 19; if (s == "PathFinding") return 23; if (s == "DoNotTarget") return 34; break;
    case 12: if (s == "WaitForFerry") return 21; if (s == "AssistMoving") return 22; if (s == "UnSelectable") return 33; break;
    case 13: if (s == "BeingCaptured") return 27; if (s == "BeingUpgraded") return 37; break;
    case 14: if (s == "BeingReclaimed") return 15; if (s == "HoldingPattern") return 44; break;
    case 15: if (s == "MakingAttackRun") return 43; break;
    case 16: if (s == "TransportLoading") return 8; if (s == "SiloBuildingAmmo") return 45; break;
    case 17: if (s == "ForceSpeedThrough") return 32; if (s == "LandingOnPlatform") return 35; if (s == "BlockCommandQueue") return 42; break;
    case 18: if (s == "TransportUnloading") return 9; if (s == "AssistingCommander") return 29; break;
    case 19: if (s == "WaitingForTransport") return 7; if (s == "NeedToTerminateTask") return 25; break;
    case 20: if (s == "ProblemGettingToGoal") return 24; break;
    case 21: if (s == "CannotFindPlaceToLand") return 36; break;
    default: break;
  }
  return 0;
}
// Each index's name (UnitStateIndex backwards; nullptr: no state has it).
inline constexpr const char* kUnitStateNameOf[] = {nullptr, "Immobile", "Moving", "Attacking", "Guarding", "Building", "Upgrading", "WaitingForTransport", "TransportLoading", "TransportUnloading", "MovingDown", "MovingUp", "Patrolling", "Busy", "Attached", "BeingReclaimed", "Repairing", "Diving", "Surfacing", "Teleporting", "Ferrying", "WaitForFerry", "AssistMoving", "PathFinding", "ProblemGettingToGoal", "NeedToTerminateTask", "Capturing", "BeingCaptured", "Reclaiming", "AssistingCommander", "Refueling", "GuardBusy", "ForceSpeedThrough", "UnSelectable", "DoNotTarget", "LandingOnPlatform", "CannotFindPlaceToLand", "BeingUpgraded", "Enhancing", "BeingBuilt", "NoReclaim", "NoCost", "BlockCommandQueue", "MakingAttackRun", "HoldingPattern", "SiloBuildingAmmo"};
// A state the source names, as its index, at compile time: US("Moving"). A name that is no EUnitState does not compile.
consteval int US(std::string_view s) {
  const int i = UnitStateIndex(s);
  if (i == 0) throw "not an EUnitState name";
  return i;
}
// Unit::parentId (2026-11-21): the entity a unit hangs on, read as a number everywhere, written only by
// Sim::SetParentId, which keeps the sim's list of the listed units that hang on something (Sim::AttachedUnits:
// LoadedUnits takes a transport's cargo from it instead of walking every unit). Copy and assignment are deleted, so
// no other write compiles.
class ParentIdField {
 public:
  ParentIdField() = default;
  ParentIdField(const ParentIdField&) = delete;
  ParentIdField& operator=(const ParentIdField&) = delete;
  operator uint32_t() const { return v_; }

 private:
  friend class Sim;
  uint32_t v_ = 0;
};

class UnitStateSet {
 public:
  using Names = std::set<std::string, std::less<>>;
  size_t count(std::string_view s) const {
    const int i = UnitStateIndex(s);
    return i ? (bits_ >> i) & 1u : names_.count(s);
  }
  std::pair<Names::iterator, bool> insert(std::string_view s) {
    if (const int i = UnitStateIndex(s)) bits_ |= uint64_t{1} << i;
    return names_.emplace(s);
  }
  size_t erase(std::string_view s) {
    if (const int i = UnitStateIndex(s)) bits_ &= ~(uint64_t{1} << i);
    auto it = names_.find(s);
    if (it == names_.end()) return 0;
    names_.erase(it);
    return 1;
  }
  // By a known state's index (US("Moving")): the bit alone. For a known name the bit and the set's entry are always set
  // and cleared together (insert / erase above, Insert / Erase here), so the set is touched only when the bit changes:
  // the same set, in the same order, as insert / erase by the name give (speed only, 2026-10-30: the string tests
  // were 2.1% of B1's beat time and 3.8% of B3-16k's).
  bool Has(int i) const { return (bits_ >> i) & 1u; }
  void Insert(int i) {
    if (Has(i)) return;
    bits_ |= uint64_t{1} << i;
    names_.emplace(kUnitStateNameOf[i]);
  }
  size_t Erase(int i) {
    if (!Has(i)) return 0;
    bits_ &= ~(uint64_t{1} << i);
    names_.erase(names_.find(std::string_view(kUnitStateNameOf[i])));
    return 1;
  }
  // MOHO64_VERIFY_STATES (sim.cpp, each beat's end): the bits are what the set holds, for every known name.
  bool BitsAgree() const {
    uint64_t b = 0;
    for (const std::string& n : names_)
      if (const int i = UnitStateIndex(n)) b |= uint64_t{1} << i;
    return b == bits_;
  }
  size_t size() const { return names_.size(); }
  uint64_t Bits() const { return bits_; }  // (the known states' bits: parallel order's snapshot)
  const uint64_t* bitsAddress() const { return &bits_; }  // (a read noted by a speculation: core/speculate.h)
  Names::const_iterator begin() const { return names_.begin(); }
  Names::const_iterator end() const { return names_.end(); }

 private:
  Names names_;
  uint64_t bits_ = 0;
};

// A unit's or projectile's layer name ("Land", "Air", "Water", "Sub", "Seabed", ...): a std::string and nothing more (the
// same object, the same bytes: landnav.cpp's read log packs its size and characters), whose compare with a string literal takes the
// literal's length from its type: a length test and a compare of those bytes, instead of the library's strlen of the
// literal before its compare. The same answer for every string (speed only, 2026-10-31: the layer tests' strlen and
// compares were about 1% of B1's beat time). A compare with anything else (another layer, a const char* constant, a
// std::string) is the library's. MOHO64_VERIFY_LAYER=1: every literal compare is also made the library's way and the
// two answers compared; the counts go to stderr at exit (sim.cpp).
inline const bool g_verifyLayer = std::getenv("MOHO64_VERIFY_LAYER") != nullptr;
inline std::atomic<uint64_t> g_layerChecked{0}, g_layerMismatches{0};
struct LayerString : std::string {
  using std::string::string;
  using std::string::operator=;
  LayerString(const std::string& s) : std::string(s) {}
  LayerString(std::string&& s) : std::string(std::move(s)) {}
  template <size_t N>
  bool Is(const char (&lit)[N]) const {
    const bool r = size() == N - 1 && std::memcmp(data(), lit, N - 1) == 0;
    if (g_verifyLayer) [[unlikely]] {
      g_layerChecked.fetch_add(1, std::memory_order_relaxed);
      if (r != (static_cast<const std::string&>(*this) == static_cast<const char*>(lit)))
        g_layerMismatches.fetch_add(1, std::memory_order_relaxed);
    }
    return r;
  }
};
template <size_t N>
bool operator==(const LayerString& a, const char (&lit)[N]) { return a.Is(lit); }
template <size_t N>
bool operator!=(const LayerString& a, const char (&lit)[N]) { return !a.Is(lit); }
template <size_t N>
bool operator==(const char (&lit)[N], const LayerString& a) { return a.Is(lit); }
template <size_t N>
bool operator!=(const char (&lit)[N], const LayerString& a) { return !a.Is(lit); }

class Unit : public Entity {
 public:
  Unit() { typeBits |= kTypeUnit; }
  // MOHO64_PAR_WRITETRAP (sim/write_trap.h): in pages of its own while the switch is on; else the program's new
  static void* operator new(size_t n);
  static void operator delete(void* p);
  const UnitBpData* bpData = nullptr;
  LayerString layer = "None";
  std::vector<UnitWeapon*> weapons;
  // The attacker's task stage (attacker+0x44): each weapon's fire task (false) and acquire task (true), in the
  // order they run. A fire thread that was suspended goes to the end when it is woken (WakeFireThread).
  std::vector<std::pair<UnitWeapon*, bool>> weaponThreads;
  int weaponThreadPos = -1;  // the thread running now (-1: the stage is not running)
  UnitStateSet unitStates;
  float capCost = 1;  // General.CapCost: what the unit counts against its army's unit cap
  bool capFree = false;  // it counts nothing against it: the lobby's choice (Sim::freeCap)
  std::string armorType;  // Defense.ArmorType (multipliers: Sim armour types; used by damage, M4)
  std::map<std::string, float> armorOverride;  // Unit:AlterArmor(type, mult)
  Platoon* platoon = nullptr;
  UnitMotion motion;
  std::deque<std::shared_ptr<UnitCommand>> commands;  // the command queue (sim/commands.cpp)
  bool navIgnoreFormation = false;  // CAiNavigatorLand::IgnoreFormation (nav+0x60) set by the attack task
  Vec3 leashPos;                    // u+0x4e8: where an engagement started (patrol) / the guard reference; zero: none
  NavigatorObject* navigator = nullptr;               // Lua's GetNavigator() object (owned by the sim)
  bool navigatorGone = false;  // unit+0x54c deleted (KillCleanup 0x6a8804 / ~Unit 0x6a6cdb): GetNavigator() is nil
  bool immobile = false;
  // entity+0x11c / +0x11d (unit+0x124 / +0x125): the unit stands and paths with its AltFootprint (UnitFootprint,
  // sim/motion.h). +0x124 is the navigator's: UpdateWaterFavorAltFootprintMode 0x5adc70 sets it for a FAVORSWATER
  // unit whose whole move is on water, ResetPathState 0x5ad9c0 (0x5ada33) clears it. +0x125 is the script's: FAF's
  // Unit:ForceAltFootprint(bool) 0x128dd70 (the Salem's weapon toggle, urs0201_script.lua:176 / 186).
  bool altFootprintNav = false, altFootprintForced = false;
  // unit+0x57c: the terrain type code under the unit, as Unit::UpdateTerrainType 0x6a9b50 last read it (the
  // constructor starts it at 0, 0x6a5651; UpdateTerrainType in sim/motion.h)
  uint8_t terrainType = 0;
  int headState = 0;  // progress of the head command (sim/commands.cpp)
  int headType = 0;   // the head command's type when it was dispatched (CommandType; sim/commands.cpp HeadTaskType)
  uint32_t headStartTick = 0;  // the beat the head command was dispatched (its task made; sim/commands.cpp StartHead)
  // The command dispatcher's result word (IAiCommandDispatchImpl +0x2c): 0 when it dispatches (0x598fc4) and when a
  // task is made with it as parent (CCommandTask ctor 0x5f095f); a child's end writes its result there through its
  // +0x28 (a patrol's repair: 1 done, else 2, ~CUnitRepairTask 0x5f8f40; its reclaim: 1 when the target is gone,
  // else 2, 0x6200b3..0x6200ce). A patrol leg that ends while it holds 2 starts the next leg in the same beat.
  int dispatchResult = 0;

  // Economy (sim/economy.cpp): per-second rates as scripts set them, the request that claims the
  // consumption from the army, and this beat's figures.
  float consumption[2] = {0, 0}, production[2] = {0, 0};
  bool consumptionActive = false, productionActive = false;
  std::shared_ptr<EconRequest> request;
  float resourceConsumed = 0;  // GetResourceConsumed: fraction of the request granted
  bool storageOn = false;      // its blueprint storage counts toward the army's maximum
  float storageCounted[2] = {0, 0};
  float producedTick[2] = {0, 0}, consumedTick[2] = {0, 0}, consumptionShown[2] = {0, 0};
  float buildRate = 0, regenRate = 0;
  float workProgress = 0;          // GetWorkProgress
  bool beingBuilt = false;         // under construction (fractionComplete < 1 until finished)
  uint32_t lastMaterializeTick = 0;
  uint32_t builderId = 0;          // the unit that started building it
  std::vector<EconomyEvent*> econEvents;
  // Building (sim/build.cpp)
  uint32_t focusId = 0;            // GetFocusUnit: what it builds, repairs, reclaims, ...
  uint32_t guardedId = 0;               // unit+0x4e0 (SetGuardedUnit only)
  // A REBUILDER's builder: the structures to build again (CAiBuilderImpl+0x18, a map by cell x * 10000 + cell z;
  // Add 0x59f690, Remove 0x59f6c0, Clear 0x59f710, GetNext 0x59f740).
  std::map<int32_t, const BlueprintInfo*> rebuild;
  // unit+0x4d8 (SetTargetBlipEntity 0x6a7680, from UnitWeapon::SetTarget only): what the weapon that takes its target aims
  // at, a unit its army has a blip of (0: none). Only shown (UnitStateView::weaponTarget): nothing in the simulation reads it.
  uint32_t weaponTargetId = 0;
  // unit+0x2c8 (Unit::SetUpgradedTo 0x5f5560): the unit its upgrade made. CUnitUpgradeTask sets it when the new unit is
  // made (0x5f8a7c); its dtor takes it back to none only when the upgrade did not finish (0x5f8606; a finished one, state
  // 3, goes past it, 0x5f857c). Only shown (ui request 98: UpgradeHandOvers, sim/sim_view.h): nothing in the simulation
  // reads it. 0xffffffff = none (0 is army 1's first unit).
  // upgradeFinished: an upgrade of this unit has finished, and upgradedToId names it from then on. A second Upgrade
  // queued behind it starts in the same beat, before the script destroys the old unit (FAF 3840 pro replay 6v6_4, 2920:
  // 0xa00001 finishes 0xa0001e and starts 0xa0001d, which its OnDestroy destroys): the hand-over is to the finished one.
  uint32_t upgradedToId = 0xffffffffu;
  bool upgradeFinished = false;
  std::vector<uint32_t> guarders;
  int capturers = 0;               // u+0x690: capture tasks at work on this unit
  // u+0x560: the unit occupies ground (Unit::Unit 0x6a5f71 after ExecuteOccupyGround; cleared by ReleaseOccupyGround
  // 0x6a7b81 and by a finished upgrade's dtor 0x5f8581 on the old unit). Unit::OnDestroy frees the o-grid reservation
  // only while it is set (0x6a8905).
  bool occupiesGround = false;
  bool isPod = false;              // u+0x688: in category POD or STATIONASSISTPOD (pod_assist.md)
  bool isEngineer = false;         // u+0x689: in category ENGINEER (ctor 0x6a6a0a): never in a guard formation
  // set while the queue is cleared for a new order under which CUnitMoveTask's destructor (0x618700, the table
  // 0x618998) does NOT abort the navigator: a task whose move child is torn down then leaves the move running
  bool clearKeepsMove = false;
  // the command thread is suspended in its CUnitFormAndMoveTask: set by the task's ctor (0x6194b8, +0x18 = 1), cleared by
  // any resume (the navigator's event 0x6196db or the formation's at-goal event 0x619770 wake it; Sim::ResumeCommandThread)
  bool formMoveAsleep = false;
  // the head Move task reserved its spot in the o-grid (CUnitMoveTask +0x92: a factory's rally Move put through
  // PrepareMove, ctor 0x618622); its dtor frees it (0x618891)
  bool moveTaskReserved = false;
  // a task's walking child (a CUnitMoveTask) took the factory rally override in its ctor (0x618a00 -> PrepareMove
  // 0x618521): +0x95, so its command listener 0x618c40 puts a new target through PrepareMove too (MoveTaskWalk)
  bool walkPrepared = false;
  // when its last task walk (a CUnitMoveTask: its listener linked into the head command's list) was made (Sim::walkSeqNext)
  uint64_t walkSeq = 0;
  // when its head order's own CUnitMoveTask was made (RunPathSearch: the ctor 0x6180e0 links its listener into the
  // command's list, 0x6182f6..0x618315), on the same counter (Sim::walkSeqNext)
  uint64_t moveTaskSeq = 0;
  bool isFactoryBuilder = false;
  uint32_t creatorId = 0;              // unit+0x4b8: the factory, engineer or upgrading unit that built it       // builder.IsFactory (a builder in category FACTORY)       // unit+0x4f8: the units guarding this one, ascending id
  std::vector<uint64_t> buildAllowed;  // per-unit build restrictions removed from "all"
  bool busy = false, blockCommandQueue = false, paused = false;
  int siloAmmo[2] = {0, 0};  // tactical, nuke missiles in store
  struct SiloState* silo = nullptr;  // missile production (sim/build.cpp)
  bool autoMode = false;
  // set by the info pairs SetRepeatQueue / SetAutoSurfaceMode. repeatQueue (unit+0x2a2) is acted on by the command
  // dispatcher (a factory's finished order goes back to the end of its queue); autoSurfaceMode is not acted on yet
  bool repeatQueue = false, autoSurfaceMode = false;
  // Unit:SetCustomName and the info pair CustomName (unit+0x2cc, set whole by Unit::SetCustomName 0x6a4a50, vt+0x68); "": none.
  // Only shown (UnitStateView::customName): nothing in the simulation reads it.
  std::string customName;
  std::string strategicUnderlay;  // Unit:SetStrategicUnderlay's icon, shown only (StrategicUnderlays, sim/sim_view.h)
  Vec3 rallyPoint;
  bool hasRallyPoint = false;
  struct BuildTask* task = nullptr;   // the build-like command it is carrying out
  // Within one command step: the task is over because a script it called has cleared the orders, and the dispatcher goes on
  // in the same beat (CommandStep).
  bool headAgain = false;
  // The dispatcher starts no order before this beat: the ended task still answered a wait (0x40932f writes it over the 0 that
  // the clear put there, 0x599054). A new order does not wake it (0x599096); a clear or a removal does.
  uint32_t headSleepUntil = 0;
  // Factories: commands for the units they build (rally point, patrols): Issue* of move-like
  // commands to a factory land here; a finished unit takes them over.
  std::deque<std::shared_ptr<UnitCommand>> factoryCommands;
  ParentIdField parentId;          // attached to (AttachBoneTo / AttachTo); written by Sim::SetParentId only
  bool inAttached = false;         // in Sim::AttachedUnits
  bool inUnitLists = false;        // between Sim::AddUnitToLists and RemoveUnitFromLists
  uint64_t attachSeq = 0;          // when it took that parent (Sim::NextAttachSeq); only the views read it
  uint32_t scriptBits = 0;         // u+0x498: the toggle buttons' state (sim/script_bits.cpp)
  int64_t toggleCaps = -1;         // u+0x48c: live toggle caps (-1 = not yet read from the blueprint)
  int64_t commandCaps = -1;        // u+0x488: live command caps (-1 = still the blueprint's General.CommandCaps)
  bool attachFull = false;         // carried by a transport: full attach transform, parent's layer
  std::shared_ptr<struct TransportObj> transport;  // transports (sim/transport.cpp)
  uint32_t transportedBy = 0;      // the transport carrying it (entity ref)
  uint64_t cmdSeq = 0;  // command-thread order (Sim::CommandOrder)
  uint64_t entSeq = 0;  // creation order (the army stages go by it)
  // The entity task thread's place in stage sim+0x930 (Sim::MotionOrder): creation order, until the unit is
  // attached to a parent whose turn comes later in the pass. Then Entity::TaskTick answers -4 and the thread is
  // linked at the run list's new end, for good (orderHandle: that place among the creation handles;
  // orderedParent: the parent this has been settled for).
  uint64_t motSeq = 0;
  uint32_t orderHandle = 0, orderedParent = 0;
  Vec3 attachCp;  // the own bone's local transform the attach of beat attachCTick took (AttachedUnitsTick)
  Quat attachCq;
  uint32_t attachCTick = 0;
  // Its place in the sim's dirty-entity list sim+0xa5c (node Entity+0x60; Sim::DirtyOrder): linked when it is made
  // (Entity ctor 0x677c2d), moved to the list's newest end by every SetHealth (0x679a3c..0x679a6b, no test). The
  // transform's own link (SetPendingTransform 0x678ed9) only links an entity that is not on the list.
  uint64_t dirtySeq = 0;
  uint32_t detachedAt = 0xffffffffu;  // the beat a transport let it go (its order queue runs from the next one)
  float fuelRatio = -1;            // u+0x294 (fuel.md): -1 none; 1 at spawn for FuelUseTime > 0
  uint32_t ferryUnit = 0;          // GetFerryUnit (+0x4c8): the ferry assigned to pick it up
  int ogridRect[4] = {0, 0, 0, 0}; // a ground unit's reserved o-grid rect (ReserveOgridRect)
  int parentBone = -1, ownBone = -1;
  float shieldRatio = 0;
  bool overchargePaused = false;  // Unit:SetOverchargePaused's last value, kept for the unit view (ui request 60)
  // AimMuzzlesAhead's walk of this beat (MOHO64_PAR_AIM): its beat and what it walked from
  uint32_t aimAheadTick = 0xffffffffu, aimAheadPoseVersion = 0;
  Vec3 aimAheadP0;
  Quat aimAheadR0;
  const Skeleton* aimAheadSkeleton = nullptr;
  float aimAheadScale = 0;  // meshScale x scale[0]
  AimController* const* aimAheadList = nullptr;
  size_t aimAheadCount = 0;
  uint32_t aimPoseTick = 0xffffffffu;  // the beat AimReadLastPose last ran in  // as the shield's script last gave Unit:SetShieldRatio (for the views; no simulation use)
  // Combat (sim/combat.cpp)
  const struct CombatBpData* combat = nullptr;
  AiTarget desiredTarget;          // set by attack commands (the attacker's desired target)
  int attackState = 0;             // the reporting weapon's state code (see TickAttack)
  bool attackStateSignal = false;  // changed since the attack task last looked
  int fireState = 0;               // 0 ReturnFire, 1 HoldFire, 2 HoldGround
  // u+0x29c: the beats the stun still lasts (Unit:SetStunned 0x6c68e0 writes (int)(seconds * 10); Unit::MotionTick
  // 0x6a906e counts it down, before the motion). Stunned while it is not 0.
  int stunned = 0;
  uint8_t recon[kReconArmies] = {};  // per army index: Radar 1, Sonar 2, Omni 4, LOSNow 8, LOSEver 0x10
  bool killCleanup = false;        // killed: weapons and commands go at the next beat
  bool combatGone = false;         // ... and they went
  bool commandQueueGone = false;   // ... and the command queue object went (Unit::KillCleanup 0x6a8790: unit+0x4b4)
  // destroyed without a kill: the weapons had their OnDestroy in the destroy queue's drain, but the attacker and its
  // weapons (their targets, their Lua objects) last until ~Unit deletes them, after the command queue (sim.cpp)
  bool weaponsHeld = false;
  std::vector<AimController*> aimControllers;
  // The world transform of the unit's pose (CAniPose, set by the Unit constructor and then once per beat by
  // UpdateManipulators 0x63aa80 after the unit's motion): its bones hang on this, not on a transform a script
  // set since. prevPoseBase*: last beat's pose (actor+8), which aim controllers and builder arms measure from.
  Vec3 poseBasePos, prevPoseBasePos;
  Quat poseBaseOri, prevPoseBaseOri;
  bool poseSet = false;
  std::vector<class SlideManipulator*> sliders;
  std::vector<class SlaveManipulator*> slavers;  // CreateSlaver
  std::vector<class CollisionManipulator*> colliders;  // CreateCollisionDetector
  std::vector<class FootPlantManipulator*> footPlants;  // CreateFootPlantController
  std::vector<class ThrustManipulator*> thrusters;      // CreateThrustController
  std::vector<ScriptObject*> animators;  // its CAnimationManipulators, in creation order (sim/anim.cpp)
  std::vector<class RotateManipulator*> rotators;
  std::vector<class BuilderArm*> builderArms;
  // formation (Unit::UpdateInfoCache, formations.md 2.5)
  struct Formation* form = nullptr;  // u+0x580
  // keeps u+0x580's formation alive until UpdateInfoCache writes the field again: the formation of a command the unit
  // let go of lives on with the command object (deleted at a beat's end), and u+0x580 still points at it
  std::shared_ptr<struct Formation> formHold;
  int formPathDelay = 1;             // u+0x58c
  uint32_t formLeader = 0;           // u+0x584 (entity handle)
  Vec3 formSlot;                     // u+0x59c
  float formRank = 0;                // u+0x598
  bool formAllAtGoal = false;        // u+0x590
  std::shared_ptr<struct Formation> guardForm;  // G+0x520: the guard formation of its guards
  Vec3 armAim;                     // CAiBuilderImpl +0xc: the build arm's aim target (zero: none)
  bool armReady = true;            // CAiBuilderImpl +9: the arm is on target (no arm: always)
  std::vector<Unit*> blipCache;    // enemies its army has a blip on, within its weapons' reach
  std::vector<uint8_t> blipCacheBlip;  // per entry: 1 = the entry is that unit's recon BLIP (a jammer's), not the unit
  std::vector<uint32_t> blipCacheFake; // per entry: the jammer's FAKE blip the entry is (its entity handle), else 0
  uint32_t blipCacheTick = 0;
  bool blipCacheValid = false;
  // MOHO64_PAR_NAV: the navigator's turn played ahead is item navSpecItem of round navSpecRound (sim/landnav.cpp)
  uint32_t navSpecItem = 0, navSpecRound = 0xffffffffu;
  Vec3 lastPosition;               // position at the start of the tick (blacklist reset)
  Quat lastOrientation;            // orientation at the start of the tick (with lastPosition)
  Quat prevLastOrientation;        // ... and at the start of the tick before (the entity's previous transform)
  Vec3 prevLastPosition;
  uint32_t lastPosTick = 0;        // the tick lastPosition / lastOrientation were taken (motion loop)
  int createLayer = 0;             // layer bits it was made in (what its navigator's +0x54 starts from)
  class ReconBlip* blip = nullptr;  // the blip armies hold of it (sim/intel.cpp)
  std::vector<class ReconBlip*> fakeBlips;  // a jammer's fake blips (shared by the armies that hold them)
  bool everMobileChecked = false;
  uint32_t engageId = 0;           // aggressive move / patrol: the enemy it stopped for
  int engageCheck = 0;
  // Parallel order's beat-start snapshot (docs/parallel-mode.md 3.3, step 4.4): what a turn of phase A reads of
  // ANOTHER unit and that unit's own turn changes, taken for every unit by the snapshot pass before phase A
  // (BeatStartSnapshot, sim.cpp) and read through the Seen* readers below. (Its transform is its held shape.)
  LayerString snapLayer;
  uint64_t snapStates = 0;       // unitStates' bits
  Vec3 snapVelocity;             // UnitVelocity
  Vec3 snapMotionVel;            // motion.vel
  const struct Formation* snapForm = nullptr;
  float snapBodyQ[4] = {1, 0, 0, 0};  // an aircraft's body: its orientation (w, x, y, z) and angular momentum
  Vec3 snapBodyL;
  // Parallel order's phase D (docs/parallel-mode.md 3.3, step 4.5): what the unit's own economy step of beat
  // econAddTick adds to its army (income, and the storage its blueprint gives or takes back), kept here and added to
  // the army after the phase, unit by unit in creation order (Sim::SumUnitEconomy)
  float econAdd[2] = {0, 0};
  int64_t econStorageAdd[2] = {0, 0};
  uint32_t econAddTick = 0xffffffffu;
  // Parallel order's steering snapshot (docs/parallel-mode.md 3.1, step 5.2): this unit's spline as the steering stage
  // began, what another unit's prediction reads (SeenSpline below). The points are copied only when the batch changed
  // since the last snapshot (UnitMotion::splineVersion) and the unit has a spline, into the same buffer when no
  // message of the last stage still holds it (step 5.2b: no allocation in the common case).
  std::shared_ptr<std::vector<UnitMotion::SplinePoint>> snapSpline;
  uint32_t snapSplineVersion = 0xffffffffu;
  size_t snapSplineIdx = 0;
  bool snapHasSpline = false;
  int snapSplineMode = 0;
  // Parallel order's navigators' snapshot (docs/parallel-mode.md 3.1, step 5.3), taken with snapLayer / snapStates /
  // snapForm and the spline above as the stage begins (LandNavTickUnits): what another unit's navigator turn reads of
  // this unit and this unit's own turn changes: its footprint choice (UnitFootprint: altFootprintNav, which a reset or
  // a FAVORSWATER request changes) and its navigator's status (a formation follower holds while its leader thinks).
  bool snapAltFp = false;     // altFootprintNav || altFootprintForced
  int snapNavStatus = 0;      // LandNavStatus
  bool snapNavGoodPath = false;  // LandNavHasGoodPath
  bool snapAirSteering = false;  // an aircraft's AirMotion::steering
};

// The unit whose turn of parallel order's phase A runs on this thread (set by the entity pass's driver around each
// turn; null otherwise, and always in the original's order). While it is set, what the turn reads of ANY OTHER unit
// through these readers is that unit's beat-start snapshot, so a turn sees the same whichever turns came before it
// (docs/parallel-mode.md rule 1); the turn's own unit, and every read outside phase A, is read as it stands.
inline thread_local const Unit* tl_phaseATurn = nullptr;
inline bool SeesSnapshot(const Entity* e) {
  return tl_phaseATurn && e != tl_phaseATurn && e->kind == Entity::Kind::Unit;
}
// The unit whose turn of parallel order's navigators' stage runs on this thread (step 5.3; null otherwise): what the
// turn reads of ANOTHER unit's layer, states, formation, footprint choice and navigator status comes from the stage's
// snapshot (LandNavTickUnits). (Not its position: nothing moves in that stage, and the moved-this-beat test of
// UnitIgnores reads the live transform as in the original's order.)
inline thread_local const Unit* tl_navTurn = nullptr;
inline bool SeesNavSnapshot(const Entity* e) { return tl_navTurn && e != tl_navTurn && e->kind == Entity::Kind::Unit; }
inline bool SeesStateSnapshot(const Entity* e) { return SeesSnapshot(e) || SeesNavSnapshot(e); }
inline const LayerString& SeenLayer(const Unit* u) { return SeesStateSnapshot(u) ? u->snapLayer : u->layer; }
inline bool SeenState(const Unit* u, int i) { return SeesStateSnapshot(u) ? (u->snapStates >> i) & 1u : u->unitStates.Has(i); }
// (an entity's transform: a unit's held shape is where the beat began, the snapshot pass holds every unit's)
inline const Vec3& SeenPos(const Entity* e) { return SeesSnapshot(e) && e->shapeHeld ? e->shapePos : e->position; }
inline const Quat& SeenOri(const Entity* e) { return SeesSnapshot(e) && e->shapeHeld ? e->shapeOri : e->orientation; }
inline const Vec3& SeenVelocity(const Unit* u) { return SeesSnapshot(u) ? u->snapVelocity : UnitVelocity(u); }
inline const Vec3& SeenMotionVel(const Unit* u) { return SeesSnapshot(u) ? u->snapMotionVel : u->motion.vel; }
inline const struct Formation* SeenForm(const Unit* u) { return SeesStateSnapshot(u) ? u->snapForm : u->form; }

// The unit whose turn of parallel order's steering stage runs on this thread (step 5.2; null otherwise): another unit's
// spline is then read from its stage-start snapshot.
inline thread_local const Unit* tl_steerTurn = nullptr;
// The unit whose turn of a parallel order stage draws its engine random numbers keyed (phase A, the weapons' acquire:
// steps 4.4 and 5.4; null otherwise): the draw is that unit's keyed draw, the same whichever turn came first.
inline thread_local const Unit* tl_drawTurn = nullptr;
struct SplineView {
  const std::vector<UnitMotion::SplinePoint>* pts = nullptr;
  size_t idx = 0;
  bool has = false;
  int mode = 0;
};
inline SplineView SeenSpline(const Unit* u) {
  if (tl_steerTurn && u != tl_steerTurn && u->snapSpline)
    return {u->snapSpline.get(), u->snapSplineIdx, u->snapHasSpline, u->snapSplineMode};
  return {&u->motion.spline, u->motion.splineIdx, u->motion.hasSpline, u->motion.splineMode};
}

class Prop : public Entity {
 public:
  Prop() { typeBits |= kTypeProp; }
  static void* operator new(size_t n);  // (MOHO64_DEAD_TRAP: pages of its own, sim/write_trap.cpp)
  static void operator delete(void* p);
  // For PropEvents (sim/sim_view.h): its place in the map file's prop list (-1: made after the start), and what
  // the host was last told of it.
  int mapIndex = -1;
  bool viewSent = false;
  bool viewChanged = false;  // a Change was told (a saved game tells it again)
  Vec3 viewPos;
  Quat viewOri;
  float viewScale[4] = {1, 1, 1, 1};  // scale x, y, z and the draw scale
  std::string viewMesh;
  // In the occupancy grid (prop+0x278, Prop::Prop 0x6f9f48): its blueprint gives reclaim. Footprint size and
  // OccupancyCaps of its blueprint (bp+0xd8 / +0xd9 / +0xda).
  bool occupies = false;
  uint8_t occSizeX = 0, occSizeZ = 0, occCaps = 0;
  // Its blueprint's Economy.ReclaimMassMax / ReclaimEnergyMax (bp+0x1a4 / +0x1a8), as Prop::Prop reads them.
  float bpReclaimMass = 0, bpReclaimEnergy = 0;
  // For the sync point's reclaim copy (sim/sim_snapshot.cpp, Sim::keepSnapshots; written only there, between beats):
  // its place in the props' order, and what the copy holds of it (snapIn: it has an entry, in cell snapCell).
  bool snapSeen = false, snapIn = false;
  uint32_t snapSeq = 0;
  int snapCell = -1;
  float snapAt[15] = {};  // x, y, z, box x, box z; the box's centre, half sizes and turn (sim_view.h PropBox)
  uint32_t snapArmies = 0xffffffffu;  // the armies its entry says have seen it (Sim::collectPropsSeen; PropSeenBy)
};

class ShieldEntity : public Entity {
 public:
  ShieldEntity() { typeBits |= kTypeShield; }
};

// ReconBlip (sim/combat.cpp): what one army knows of a unit.
class ReconBlip : public Entity {
 public:
  Unit* source = nullptr;
  bool mobile = false;
  // A jammer's fake blip (blip+0x294): its place relative to the source (+0x27c, drawn in the ctor) and, per army
  // index, that army's recon flags with kReconInUse. (A real blip's flags are the unit's Unit::recon.)
  bool fake = false;
  Vec3 offset;
  uint8_t rflags[kReconArmies] = {};
  // Its committed previous place (entity +0xc8): ReconBlip::Refresh 0x5bf810 gives the blip the unit's committed
  // transform as its current one and the unit's pending one as its pending one, so after AdvanceCoords the previous
  // place is where the unit stood when the beat began. The blip's GetVelocity (vtable slot 15 = Entity::GetVelocity
  // 0x678dc0) is position - prevPos: the unit's move of the beat before.
  Vec3 prevPos;
};

// CollisionBeamEntity (sim/combat.cpp): a weapon's beam, attached to its unit's muzzle bone.
class CollisionBeam : public Entity {
 public:
  UnitWeapon* weapon = nullptr;
  int interval = 1;     // CollisionCheckInterval: checks every interval + 1 ticks
  float length = 0;
  bool enabled = true;
  int counter = 0;
  // Whether its checks are heard by the weapon (ReTargetOnMiss): the attacker's impact listener (+0x270) is hung on
  // the beam at its FIRST Enable, after the script's OnEnable (EnableCollisionCheck 0x6731f0, flag +0x295; see
  // l_beam_Enable), and stays for good.
  bool listening = false;
};

class Projectile : public Entity {
 public:
  Projectile() { typeBits |= kTypeProjectile; }
  static void* operator new(size_t n);  // (as Unit's: MOHO64_PAR_WRITETRAP; MOHO64_DEAD_TRAP)
  static void operator delete(void* p);
  Entity* launcher = nullptr;
  Vec3 velocity;  // units per second
  LayerString layer = "None";
  // Motion (sim/projectile.cpp; the original's Projectile, ctor 0x69afe0)
  Vec3 angVel, scaleVel;
  // The size its mesh is drawn at, per axis (the original's entity scale, +0x84): UniformScale +- MeshScaleRange
  // at launch, + scaleVel x 0.1 every beat (MotionTick 0x69be40), replaced outright by SetScale / SetDrawScale.
  // For a host that draws (ProjectileView::size); nothing in the simulation goes by it.
  Vec3 drawSize{1, 1, 1};
  // The bone of its launcher that UnitWeapon:CreateProjectile(muzzle) launched it from, -1 when it was made any
  // other way (Entity:CreateProjectile, a shell a shell threw). For a host that draws
  // (ProjectileView::muzzleBone); nothing in the simulation goes by it.
  int muzzleBone = -1;
  Vec3 prevPos;
  Vec3 prevPosBefore;         // prevPos before its last step (the committed position before the one its step began from)
  uint32_t prevPosTick = 0;   // the beat that step set prevPos in
  Vec3 heldVel;  // its velocity as the beat began (taken before its own step: what another shell leads it by)
  uint32_t steppedTick = 0;  // the beat of its last step (ProjectileStep: once per beat, between the units)
  uint32_t queuedInStepTick = 0;  // the beat its own step queued its Destroy (an impact)
  bool noMotionTask = false;      // destroyed in its ctor: its motion task was popped, it never steps (CreateProjectile)
  bool warpedInStep = false;      // a script warped it inside its own step's sweep (l_Warp; MotionTick keeps that place)
  float velScale = 1;
  float hitFraction = -1;
  bool collideSurface = true, collideEntity = true, trackTarget = false, velocityAlign = true, stayUpright = false,
       leadTarget = true, stayUnderwater = false, destroyOnWater = false;
  float turnRate = 0, maxSpeed = 0, accel = 0;
  Vec3 ballisticAccel;
  float damage = 0, damageRadius = 0;
  std::string damageType = "Normal";
  AiTarget target;
  Vec3 lastTargetPos;
  bool homeLastPos = false;
  Vec3 hitPos;
  uint32_t hitEntity = 0;
  uint32_t expireTick = 0;
  bool underwater = false;
  int bounceLimit = 0, bounces = 0;
  bool bouncePending = false;
  Vec3 bouncedVel;
  float bounceDamp = 0.5f;
  uint32_t nextZigZag = 0;
  Vec3 zigOffset;
  int impactType = 3;
  float ovMaxZigZag = -1, ovZigZagFreq = -1, ovDetAbove = -1, ovDetBelow = -1;
  bool ignoresAlly = true;
  UnitWeapon* weapon = nullptr;  // created by (miss tracking)
};

// class Platoon: sim/ai_platoon.h

template <> struct ScriptTypeOf<Unit> { static constexpr uint32_t bit = kTypeUnit; };
template <> struct ScriptTypeOf<UnitWeapon> { static constexpr uint32_t bit = kTypeWeapon; };
template <> struct ScriptTypeOf<Prop> { static constexpr uint32_t bit = kTypeProp; };
template <> struct ScriptTypeOf<ShieldEntity> { static constexpr uint32_t bit = kTypeShield; };
template <> struct ScriptTypeOf<Projectile> { static constexpr uint32_t bit = kTypeProjectile; };
template <> struct ScriptTypeOf<Platoon> { static constexpr uint32_t bit = kTypePlatoon; };

// Health changes (Entity::AdjustHealth 0x679860 / SetHealth 0x679940): clamped to [0, max];
// OnHealthChanged(new, old) runs when the health crosses a quarter of the maximum.
// set: this is the original's SetHealth 0x679940 written as a difference (the console's NoDamage holds back AdjustHealth alone).
void EntityAdjustHealth(lua_State* L, Entity* e, Entity* instigator, float amount, bool set = false);
// World position of an entity's bone at rest (-1: the entity itself).
Vec3 EntityBonePosition(const Entity* e, int bone);
// A unit's bone -1, Unit::GetBoneWorldTransform 0x6aa5c0 with bone -1 (0x6aa637..0x6aa705): half the blueprint's
// SizeY (bp+0xb0 x 0.5, 0x6aa67c) straight above `at` (the unit's place, or the place of what it rides), in the
// world's axes: the offset is the outer transform of the composition 0x549c20, so the unit's turn does not move it.
// What hangs on a unit's bone -1 (a shield, a drone's guard dummy, a carried unit) and a collision beam's length
// to a unit (CreateCollisionBeamHelper 0x6d6f30) are measured from it.
inline Vec3 UnitBoneMinus1(const Unit& u, const Vec3& at) {
  if (!u.motion.bp) return at;
  return Vec3{at.x + 0.0f, at.y + u.motion.bp->sizeY * 0.5f, at.z + 0.0f};
}
// A unit under construction was finished (after OnStopBeingBuilt): adjacency (sim/build.cpp).
void UnitFinishedBuilding(Sim& sim, lua_State* L, Unit* u);

// Helpers to keep a script value per object (for engine state that only scripts read back).
void SetObjectValue(lua_State* L, ScriptObject* obj, const char* key, int valueIdx);
void PushObjectValue(lua_State* L, ScriptObject* obj, const char* key);  // nil if unset
void PeekObjectValue(lua_State* L, ScriptObject* obj, const char* key);  // the same for a host's view: makes nothing
// The object is deleted: its values go with it (the original keeps them in the object itself). Makes nothing.
void DropObjectValues(lua_State* L, ScriptObject* obj);

void RegisterEntityBindings(lua_State* L);
// What only the plain game's scripts call (PlainGameFiles). Never made in a game with FAF: one more Lua object there would
// give every later one another serial number, and with it tables another order; and a mod's call of it, which has done
// nothing in all its games and replays so far, would begin to take wrecks away.
void RegisterPlainGameBindings(lua_State* L);
// What only mods call, of any game: the function behind the name's stub (script_object.cpp l_Stub), or null. Registered as
// the others are it would be one Lua object more (see above); behind the stub that is there already it is none.
lua_CFunction LateBinding(const char* name);
// The entity's texture scroller's step (entity.h TextureScroller; CTextureScroller::Tick 0x777730), first thing in
// its own turn: cur / prev are its committed transform and the one before it (entity+0x9c / +0xb8).
void TextureScrollerTick(Entity* e, const Vec3& curPos, const Quat& curOri, const Vec3& prevPos, const Quat& prevOri);
void RegisterEffectBindings(lua_State* L);
void ReleaseEffectObjects(Sim& sim);
// The effect manager's tick (AdvanceBeat step 11) and the end of the beat (steps 16-17 and the manipulators of purged
// units): what ends the objects the effect and manipulator factories made (sim/effects.cpp).
void EffectsTick(Sim& sim);
void EffectsEndOfBeat(Sim& sim);
// For MOHO64_STATS: the factories' objects not yet deleted, the effect manager's active effects, the decals queued to
// expire.
void EffectObjectCounts(const Sim& sim, size_t* objects, size_t* effects, size_t* decals);
// A script played a sound once on e (the sound object at stack index arg): listed for the host while
// Sim::collectSounds is set (sim/effects.cpp).
void RecordPlaySound(lua_State* L, const Entity* e, int arg);

}  // namespace moho
