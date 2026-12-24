// Formations (the original's CAiFormationInstance and CAiFormationDBImpl; engine-ref/specs/formations.md).
//
// - A command issued with a formation index (IssueForm*, a carrier launch) to two or more units gets a
//   formation when its first unit dispatches it. The formation script (/lua/formations.lua) lays out the
//   slots per layer class (land/naval, air); each slot takes the nearest remaining unit its category
//   filter allows, in the original's slot order. The formation's centre is the command's target.
// - Every tick (formation DB step, after motion) the travel slots follow each group's leader, and a group
//   is "at goal" when its members stand at their final positions.
// - Before its motion each tick a member reads its slot, leader, path delay and the speed cap:
//   0.85 x the slowest member's top speed, times a catch-up multiplier (0.85 by default).
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "sim/entity.h"

struct lua_State;

namespace moho {

class Sim;
class Unit;
struct UnitCommand;
struct BlueprintInfo;

struct FormNode {
  uint32_t ref = 0;        // the unit (entity handle)
  int order = 0;           // assignment order, 1, 2, ...
  float offX = 0, offZ = 0;  // slot offset from the formation centre (world units)
  Vec3 pos;                // smoothed travel slot (node+0x24)
  bool posSet = false;
  float angle = 0;         // smoothed formation angle (+inf: not set)
  bool angleSet = false;
  float d = 0, rank = 0;   // distance to this tick's slot; rank radius
  float row = 0;           // the slot's 4th field (path delay rows)
  const uint64_t* cats = nullptr;
};

struct FormGroup {
  std::map<uint32_t, FormNode> nodes;  // keyed by entity id
  float cx = 0, cz = 0;                // unit centroid at rebuild (box centre)
  float extX = 0, extZ = 0;            // slot extents
  bool atGoal = false;
  float speed = 0;                     // +inf until set
  bool speedSet = false;
  float mid = 0;                       // mid slot error
  uint32_t leaderCache = 0;            // entity handle
  // (id, entity handle) of the nodes by rising order; one that left may still be listed, never at the end
  std::vector<std::pair<uint32_t, uint32_t>> byOrder;
};

// The places a formation has given out: is one free? Past a few they also lie in a grid of cells, so that the question
// looks at those near the place only (5,000 units: every place asked for went through all those given out before it).
class FormReservations {
 public:
  void clear() {
    list_.clear();
    head_.clear();
    next_.clear();
    most_ = 0;
    far_ = false;
  }
  size_t size() const { return list_.size(); }
  void Add(float x, float z, int size, int layer);
  bool Free(float x, float z, int size, int layer) const;

 private:
  struct Place {
    float x, z;
    int size, layer;
  };
  static constexpr size_t kPlain = 48;  // (up to here the list alone)
  static bool Near(float v) { return v > -1e6f && v < 1e6f; }
  static int Cell(float v) { return static_cast<int>(std::floor(v * (1.0f / 16))); }
  size_t Home(int cx, int cz) const {
    return (static_cast<uint32_t>(cx) * 0x9E3779B1u ^ static_cast<uint32_t>(cz) * 0x85EBCA77u) >> 7 & (head_.size() - 1);
  }
  static bool Takes(const Place& r, float x, float z, int size, int layer) {  // vt+0x68 IsFree's test of one
    if (r.layer != layer) return false;
    const int s = std::max(r.size, size);
    return static_cast<float>(s) > std::fabs(x - r.x) && static_cast<float>(s) > std::fabs(z - r.z);
  }
  std::vector<Place> list_;
  std::vector<int> head_, next_;  // per cell the last place in it, per place the one before it in its cell (-1: none)
  int most_ = 0;                  // the largest size
  bool far_ = false;              // a place lies outside every map: the list alone
};

struct Formation {
  Sim* sim = nullptr;
  int type = 0;                // command type
  std::string script;
  std::vector<uint32_t> units;  // raw unit list (entity handles, F+0x20 order)
  float cx = 0, cz = 0;         // centre (the command target)
  float qw = 0, qx = 0, qy = 0, qz = 0;  // orientation (all zero: none)
  Vec3 fwd;                     // forward vector (0 when none)
  float aw = 0, ax = 0, ay = 0, az = 0;  // assignment-frame rotation (all zero: none)
  float scale = 1;
  bool dirty = true;
  int largest = 0;              // largest footprint
  std::vector<FormGroup> groups[2];  // [0] non-air, [1] air
  std::map<uint32_t, std::pair<float, float>> adjusted;  // per entity id: adjusted position cache
  std::map<uint32_t, std::pair<float, float>> raw;       // per entity id: raw position cache (F+0x2bc), cleared with it
  FormReservations reservations;
  // AdjustPosition's memory of LandFitsAtBp by (blueprint footprint, origin cell), kept while the map's fit stamp
  // (Navigation::FitStamp) stays the same: the members of a giant formation try the same ring places again and again
  // (E9: 5,000 units, 10 million asks in the order's beat). The same answers, asked once; not used in a parallel task.
  // Per footprint, tiles of 64 x 64 cells, a byte a cell: 0 not asked yet, 1 does not fit, 2 fits (a hash per cell cost
  // as much as the test itself). The tiles over the map and kFitMargin tiles round it, row by row; a cell farther out is
  // asked every time.
  static constexpr int kFitTile = 64, kFitMargin = 2;
  struct FitTiles {
    const void* fp = nullptr;
    int w = 0, h = 0;  // tiles across and down, margins included
    std::vector<std::unique_ptr<uint8_t[]>> tiles;
  };
  std::vector<FitTiles> fitMemo;
  uint64_t fitMemoStamp = ~0ull;
  uint32_t rebuilds = 0;        // FormationUpdated broadcasts
  // The members whose CUnitFormAndMoveTask has heard "your group is at goal" (its latch +0x64, set by the listener
  // 0x619770 on the event 1 that Update raises at 0x59bd19); cleared when such a task is made (FormationTaskStarted)
  std::set<uint32_t> heard;
  // The tasks that listener woke in this update (their threads go to the command run list's end), resumed after the
  // update in the registry's order (FormationsTick / FormationsTickParallel: the update may run on the pool)
  std::vector<Unit*> woken;
  bool released = false;
};

// Lua IssueForm*: the script index of a formation name for these units (-1: unknown).
int FormationScriptIndex(lua_State* L, const std::string& name, const std::vector<Unit*>& units);

// The interface's preview of a formation (CFormation::Finalize 0x8382a0): where each unit would stand. It reads and
// changes nothing of the simulation: L is the INTERFACE's Lua state (its own /lua/formations.lua is run there),
// push(L, id) puts that state's object of the unit on the stack, and the blueprints are those whose entityIndex fits that
// state's categories. units: every unit the order would go to, in any order; stands is false for one that is dead, being
// built, carried or cannot move (it counts for the kind of formation, but takes no place). False: no such formation. A
// unit the formation has no slot for is not in out. An order for one unit makes no formation (GenerateFormation): the
// caller asks for two and more. The heights are the caller's: the original draws at
// max(ground, water) + Physics.Elevation + SizeY, turned as the formation, material UnitFormationPreview (0x859b00..0x859b9b).
struct FormationUnit {
  uint32_t id = 0;
  Vec3 at;
  Quat facing;
  const BlueprintInfo* blueprint = nullptr;
  bool air = false;  // Physics.MotionType RULEUMT_Air
  bool stands = true;
  int footprintX = 1, footprintZ = 1;
};
struct FormationPlace {
  uint32_t id = 0;
  float x = 0, z = 0;
};
bool FormationPlaces(lua_State* L, std::vector<FormationUnit> units, const std::function<void(lua_State*, uint32_t)>& push,
                     int index, float x, float z, const Quat& facing, float scale, std::vector<FormationPlace>* out);
// DispatchTask: CUnitCommand::GenerateFormation for u (>= 2 units and an index).
void GenerateFormation(Sim& sim, UnitCommand& c, Unit* u);
// The command's formation holds u (F.Contains(u, 1)).
bool FormationHas(const UnitCommand& c, const Unit* u);
// CUnitCommand::RemoveUnit's formation part (u leaves; the formation goes with its last unit).
void FormationRemoveUnit(UnitCommand& c, Unit* u);
// The final position of u (its formation cell's world centre). False when u has none.
bool FormationGoal(Sim& sim, UnitCommand& c, Unit* u, Vec3* out);
// u's adjusted position in the command's formation (vt+0x18), and moving the formation's centre (vt+0x08).
bool FormationAdjusted(Sim& sim, UnitCommand& c, Unit* u, float* x, float* z);
void FormationSetCentre(UnitCommand& c, float x, float z);
// The same two asked of the formation itself, as the attack task does (no test of the command's unit count).
bool FormationAdjustedOfForm(UnitCommand& c, Unit* u, float* x, float* z);
bool FormationGoalOfForm(UnitCommand& c, Unit* u, Vec3* out);
// u's group has reached the goal (FormationAtGoal + IsInFormation(u)).
bool FormationGroupAtGoal(Sim& sim, UnitCommand& c, Unit* u);
// The member's form-and-move task heard its group at goal (latch +0x64); FormationTaskStarted clears it (the task's ctor)
bool FormationHeardAtGoal(UnitCommand& c, Unit* u);
void FormationTaskStarted(UnitCommand& c, Unit* u);
// Per tick: the formation DB update (beat step 11).
void FormationsTick(Sim& sim);
// The same step in parallel order, with the moves of every unit to its committed transform and back (Sim::AdvanceBeat's
// serial block) and the formations' updates on the worker pool: the same game at any thread count.
void FormationsTickParallel(Sim& sim);
// Unit::UpdateInfoCache 0x6a9810 (before the unit's motion): formation fields and the speed cap.
void UpdateInfoCache(Sim& sim, Unit* u);
// u's current formation (Unit::GetFormation), or null.
Formation* GetFormation(Sim& sim, Unit* u);
bool FormationIsForm(const Formation& f);
// Unit::GetFormationVector 0x6a8c20: the formation's forward (an AIR unit following a non-air leader: the
// leader's horizontal forward); zero when none.
Vec3 FormationVector(Sim& sim, Unit* u);
// Unit::UpdateGuardFormation 0x6aa7a0 (MotionTick, on the guarded unit): make its guard formation.
void UpdateGuardFormation(Sim& sim, Unit* G);
// SetGuardedUnit deletes the old and the new guarded unit's guard formation.
void ReleaseGuardFormation(Unit* G);
// GetPathDelay(u, 0): the think delay of a formation member, max(1, row x 10) (1 when not in one).
int FormationPathDelay(Sim& sim, Unit* u);
// Drops the sim's formation list (Sim::~Sim).
void FormationsForget(Sim& sim);

}  // namespace moho
