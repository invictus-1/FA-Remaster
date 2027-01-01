// Intel and recon: each army's intel grids (vision, water vision, radar, sonar, omni and the
// counter-intel grids) painted by its units' intel circles, and the recon blips each army holds of
// enemy units (sim/intel.cpp).
//
// What the original does (FA exe, read 2026-10-08; spec engine-ref/specs/intel.md):
// - Grids of signed byte counts per army: vision 2-unit cells (only with fog of war), water
//   vision and the rest 4-unit cells. A source paints a rasterised circle (CIntelGrid::Raster
//   0x507540: radius in whole cells, one cell short in +x/+z) into its own army's grid; stealth
//   and cloak fields paint into every other army's counter grids. Circles move when the source
//   has moved a third of its radius or 6 ticks have passed (CIntelPosHandle::UpdatePos 0x76f1e0),
//   exactly when it stops, warps or is attached.
// - Recon is round-robin: in beat t only army t % N (N = all armies, civilians included) runs its
//   ReconTick (0x5c0c40): every unit of every other army is looked up in its own and its allies'
//   grids at the unit's position (layer rules, counter-intel, omni beats all); blips are created,
//   updated (LOSEver and KnownFake are sticky) or deleted, with OnDetectedBy / OnIntelChange.
//   So a new unit is noticed 0..N-1 ticks after it appears; weapons only see units with a blip.
// - One ReconBlip entity per unit, shared by the armies that see it, flags per army.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "script/lua.hpp"
#include "sim/entity.h"

namespace moho {

class Sim;
class Unit;

// EIntel: 1 Vision, 2 WaterVision, 3 Radar, 4 Sonar, 5 Omni, 6 RadarStealthField,
// 7 SonarStealthField, 8 CloakField, 9 Jammer, 10 Spoof, 11 Cloak, 12 RadarStealth, 13 SonarStealth.
struct IntelHandle {
  bool exists = false, enabled = false;
  uint32_t radius = 0;
  int army = -1;  // 0-based army whose grids it paints (counter fields: every other army)
  Vec3 pos;       // where it was last rastered
  uint32_t lastTick = 0;
};
struct EntityIntel {
  IntelHandle h[9];          // slots 1..8
  uint32_t existMask = 0;    // bit s: h[s].exists (set with it; a handle never stops existing)
  bool has[14] = {}, on[14] = {};  // flags 9..13
  uint32_t jammerBlips = 0, jamMin = 0, jamMax = 0;  // Intel.JammerBlips, Intel.JamRadius {Min, Max}
};

// Recon flags per army on a unit (Unit::recon): Radar 1, Sonar 2, Omni 4, LOSNow 8, LOSEver 0x10,
// KnownFake 0x20, MaybeDead 0x40; 0x80 = the army holds a blip of the unit.
enum : uint8_t { kReconInUse = 0x80 };

void InitIntelGrids(Sim& sim, lua_State* L);
// A unit was created: its intel handles from blueprint Intel (all disabled until EnableIntel).
void CreateUnitIntel(Sim& sim, lua_State* L, Unit* u);
// An entity leaves: its circles are removed, its blips lose their source.
void ReleaseEntityIntel(Sim& sim, Entity* e);
// Level 3 of Sim::FreeDeadLevel (Sim::ProcessDestroyQueue, before a purged blip is deleted): the blip leaves the
// list of live blips and its unit's own pointers, should any still name it (the recon database took it out of all
// of them when it queued the Destroy; a script's own Destroy() of a blip does not).
void IntelBlipFreed(Sim& sim, Entity* blip);
// End of a beat: army (tick % N) runs its recon tick; moved sources move their circles.
void ReconBeat(Sim& sim);
void AdvanceIntelCoords(Sim& sim);
// Entity::UpdateIntel 0x679120 -> CIntel::Update 0x76e4c0, which CUnitMotion::SetMotionHorzEvent 0x6b8f30 (and
// NotifyAttached / ProcessCommonMotionState) runs when the unit's horizontal event has just turned to Stopped.
void IntelExactUpdate(Sim& sim, Unit* u);
void IntelCtorForceUpdate(Sim& sim, Unit* u);  // the Unit ctor's AdvanceCoords: CIntel::ForceUpdate (6-tick test)
// Whether army index a holds a blip of the unit.
bool ArmyHasBlip(const Unit* u, int a);
// What army index a's intel grids say of a point now (bits: 1 radar, 2 sonar, 4 omni, 8 vision). water: 0 land or
// air, 1 the water's surface, 2 under water.
uint32_t ReconAtPoint(const Sim& sim, int a, Vec3 p, int water);
// ... at the centre of every cell of a w x h grid over the map, row by row (sim_view.h ReconGrid)
void ReconGridPoints(const Sim& sim, int a, int w, int h, int water, std::vector<uint8_t>* out);
// ... and of an entity: 0xF for the army's own and its allies', a unit's held recon flags (Unit::recon), the
// point's answer for anything else.
uint32_t ReconOfEntity(const Sim& sim, int a, const Entity* e);
// The lobby option FogOfWar "unexplored": is ground never seen kept apart in this game; and, for the wrecks' seen sets, the bits
// of (*seen)[i] taken out whose army (or an ally of now) has not explored pts[i] (ArmyIntel::everSeen: a script's look at the
// whole map does not explore; with the army's fog taken off nothing is taken out). Without the option: false, nothing done.
bool KeepsUnexplored(const Sim& sim);
void OnlyExplored(const Sim& sim, const std::vector<Vec3>& pts, std::vector<uint32_t>* seen);
// For the wrecks' seen sets (Sim::collectPropsSeen, sim/sim_view.cpp): out[i] = the armies (bit a for army index a,
// a < 32) for which ReconAtPoint(sim, a, pts[i], 0) has the seen bit 8 now: the same rules on the same floats (the
// army's and its allies' vision, the army's own vision counter-intel unless omni sees there; 0 outside the map),
// the allies and the grids taken once per call. Reads only. known (optional, one per point): armies already known to
// have seen it; they are not asked again (their bits in out may be 0), and only the grids of the others and of
// their allies are read.
void ArmiesSeeingPoints(const Sim& sim, const std::vector<Vec3>& pts, std::vector<uint32_t>* out,
                        const std::vector<uint32_t>* known = nullptr);
// Whether the session has fog of war (ScenarioInfo.Options.FogOfWar is not 'none'; false before the intel grids
// are made). Without it ReconAtPoint's seen bit is set for every army everywhere on the map.
bool FogOfWarOn(const Sim& sim);
// The console's SallyShears ("Reveal entire map."): every army's fog of war the other way round. An army of a session
// begun without fog has no vision grid and stays without (CAiReconDBImpl::ReconGetFogOfWar 0x5c0910 needs one).
void ToggleFogOfWar(Sim& sim);
void RegisterIntelBindings(lua_State* L);

}  // namespace moho
