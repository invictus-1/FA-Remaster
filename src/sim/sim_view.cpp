#include "sim/sim_view.h"
#include "core/sim_heap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>

#include "core/log.h"

#include "sim/ai_brain.h"
#include "sim/blueprints.h"
#include "sim/build.h"
#include "sim/collision.h"
#include "sim/combat.h"
#include "sim/commands.h"
#include "sim/intel.h"
#include "sim/script_bits.h"
#include "sim/sim.h"
#include "sim/transport.h"
#include "sim/skeleton.h"
#include "sim/units.h"
#include "sim/vecmath.h"

namespace moho {

std::vector<ArmyView> ArmyViews(const Sim& sim) {
  std::vector<ArmyView> out;
  for (const auto& a : sim.armies()) {
    ArmyView v;
    v.index = a->index;
    v.name = a->name;
    v.nickname = a->nickname;
    v.faction = a->faction;
    v.human = a->human;
    v.civilian = a->civilian;
    v.outOfGame = a->outOfGame;
    v.showScore = a->showScore;
    v.armyColor = a->armyColor;
    v.playerColor = a->playerColor;
    for (int i = 0; i < 3; ++i) v.rgb[i] = a->rgb[i];
    v.alliance = a->alliance;
    v.start[0] = a->startX;
    v.start[1] = a->startZ;
    NoRushOf(sim, a->index - 1, &v.noRushTicks, &v.noRushRadius, &v.noRushOffset[0], &v.noRushOffset[1]);
    out.push_back(std::move(v));
  }
  return out;
}

EconomyTotals EconomyTotalsOf(const Sim& sim, int army) {
  EconomyTotals t;
  if (army < 1 || army > static_cast<int>(sim.armies().size())) return t;
  const ArmyEconomy& e = sim.armies()[army - 1]->econ;
  for (int i = 0; i < 2; ++i) {
    t.income[i] = e.incomeStat[i];
    t.lastUseRequested[i] = e.requested[i];
    t.lastUseActual[i] = e.usage[i];
    t.stored[i] = e.stored[i];
    t.maxStorage[i] = static_cast<float>(e.maxStorage[i]);
    t.reclaimed[i] = e.reclaimed[i];
  }
  return t;
}

// The unit's caps without the sim's Lua (ui request 26): its own when a script changed them (u+0x488 / +0x48c),
// else its blueprint's as CopyToSim read them; the same numbers LiveCommandCaps / UnitToggleCaps give.
static uint32_t ViewCommandCaps(const Unit* u) {
  if (u->commandCaps >= 0) return static_cast<uint32_t>(u->commandCaps);
  return u->blueprint ? u->blueprint->commandCaps : 0;
}
static uint32_t ViewToggleCaps(const Unit* u) {
  if (u->toggleCaps >= 0) return static_cast<uint32_t>(u->toggleCaps);
  return u->blueprint ? u->blueprint->toggleCaps : 0;
}

void UnitViews(const Sim& sim, std::vector<UnitView>* out) { UnitViews(sim, 0, out); }

int ViewLayerBits(const std::string& l) {
  if (l == "Land") return 1;
  if (l == "Seabed") return 2;
  if (l == "Sub") return 4;
  if (l == "Water") return 8;
  if (l == "Air") return 16;
  if (l == "Orbit") return 32;
  return 0;
}

void UnitViews(const Sim& sim, int reconArmy, std::vector<UnitView>* out) {
  const bool withRecon = reconArmy >= 1 && static_cast<size_t>(reconArmy) <= sim.armies().size();
  // (the scratch lists keep their memory from call to call, per calling thread)
  // (who carries a shield: the shield entity is attached to its owner)
  static thread_local simheap::Kept<std::vector<uint32_t>> shieldedKept;
  std::vector<uint32_t>& shielded = shieldedKept.Get();
  shielded.clear();
  for (const ShieldEntity* s : sim.shields)
    if (!s->destroyQueued && s->attachParent) shielded.push_back(s->attachParent);
  std::sort(shielded.begin(), shielded.end());
  // (what hangs on whom: units on their parent, script entities and shields on theirs)
  static thread_local simheap::Kept<std::vector<uint32_t>> parentsKept;
  std::vector<uint32_t>& parents = parentsKept.Get();
  parents.clear();
  for (const Unit* u : sim.units())
    if (!u->destroyQueued && u->parentId) parents.push_back(u->parentId);
  for (const Entity* e : sim.scriptEntities)
    if (!e->destroyQueued && e->attachParent) parents.push_back(e->attachParent);
  for (const ShieldEntity* s : sim.shields)
    if (!s->destroyQueued && s->attachParent) parents.push_back(s->attachParent);
  std::sort(parents.begin(), parents.end());
  // (the units on each parent, in attach order: the original's children list, Sim::NextAttachSeq)
  struct Kid {
    uint32_t parent;
    uint64_t seq;
    uint32_t id;
  };
  static thread_local simheap::Kept<std::vector<Kid>> kidsKept;
  std::vector<Kid>& kids = kidsKept.Get();
  kids.clear();
  size_t live = 0;
  for (const Unit* u : sim.units()) {
    if (u->destroyQueued) continue;
    ++live;
    if (u->parentId) kids.push_back({u->parentId, u->attachSeq, u->id});
  }
  std::sort(kids.begin(), kids.end(), [](const Kid& a, const Kid& b) {
    return a.parent != b.parent ? a.parent < b.parent : a.seq < b.seq;
  });
  auto idOf = [&](uint32_t ref) {
    const Entity* t = ref ? sim.FindEntity(ref) : nullptr;
    return t ? t->id : 0xffffffffu;
  };
  // In place: the views that are there keep their strings' and lists' memory; every other field starts from a fresh
  // view's, so nothing of the unit that had the slot before stays.
  out->resize(live);
  size_t slot = 0;
  for (const Unit* u : sim.units()) {
    if (u->destroyQueued) continue;
    UnitView& v = (*out)[slot++];
    {
      std::string bp = std::move(v.blueprint), mesh = std::move(v.mesh);
      std::vector<uint32_t> attachedUnits = std::move(v.attachedUnits);
      std::vector<WeaponView> weapons = std::move(v.weapons);
      v = UnitView();
      bp.clear(), mesh.clear(), attachedUnits.clear(), weapons.clear();
      v.blueprint = std::move(bp), v.mesh = std::move(mesh);
      v.attachedUnits = std::move(attachedUnits), v.weapons = std::move(weapons);
    }
    v.layer = ViewLayerBits(u->layer);
    v.attached = u->parentId != 0;
    {
      const uint32_t me = EntityRef(u);
      auto r = std::equal_range(parents.begin(), parents.end(), me);
      v.attachedCount = static_cast<int>(r.second - r.first);
      auto k = std::lower_bound(kids.begin(), kids.end(), me, [](const Kid& a, uint32_t p) { return a.parent < p; });
      for (; k != kids.end() && k->parent == me; ++k) v.attachedUnits.push_back(k->id);
    }
    v.parent = idOf(u->parentId);
    v.creator = idOf(u->creatorId);
    v.hasShield = std::binary_search(shielded.begin(), shielded.end(), EntityRef(u));
    v.shieldRatio = u->shieldRatio;
    for (int i = 0; i < 8; ++i) v.intel[i] = u->intelAttr[i];
    v.id = u->id;
    if (u->blueprint) v.blueprint = u->blueprint->id;
    v.army = u->army ? u->army->index : 0;
    v.position[0] = u->position.x;
    v.position[1] = u->position.y;
    v.position[2] = u->position.z;
    v.orientation[0] = u->orientation.x;
    v.orientation[1] = u->orientation.y;
    v.orientation[2] = u->orientation.z;
    v.orientation[3] = u->orientation.w;
    v.health = u->health;
    v.maxHealth = u->maxHealth;
    v.fractionComplete = u->fractionComplete;
    v.workProgress = u->workProgress;
    v.dead = u->dead;
    v.beingBuilt = u->beingBuilt;
    v.selectable = u->unitStates.Has(US("UnSelectable")) == 0;
    v.paused = u->paused;
    v.refreshUI = u->refreshUISynced;
    v.queueLength = static_cast<int>(u->commands.size());
    v.headCommand = u->commands.empty() ? -1 : static_cast<int>(u->commands.front()->type);
    v.commandCaps = ViewCommandCaps(u);
    v.toggleCaps = ViewToggleCaps(u);
    v.scriptBits = u->scriptBits;
    v.mesh = u->mesh;
    for (int k = 0; k < 2; ++k) {
      v.scrollPrev[k] = u->scrollPrev[k];
      v.scroll[k] = u->scroll[k];
    }
    // ui request 37: the weapons as Unit::Sync 0x6abcc0 copies them (WeaponView in sim/sim_view.h)
    v.categoryIndex = u->blueprint ? u->blueprint->entityIndex : -1;
    v.autoSurfaceMode = u->autoSurfaceMode;
    if (!u->weapons.empty()) {
      v.weapons.resize(u->weapons.size());
      for (size_t i = 0; i < u->weapons.size(); ++i) {
        const UnitWeapon* w = u->weapons[i];
        WeaponView& wv = v.weapons[i];
        wv.layerCaps = w->layerCaps;
        // (0x6ac067 / 0x6ac081: the override unless 0 > it; the blueprint's when it is below 0)
        if (w->bp) {
          wv.minRadius = w->ovMinRadius < 0 ? w->bp->minRadius : w->ovMinRadius;
          wv.maxRadius = w->ovMaxRadius < 0 ? w->bp->maxRadius : w->ovMaxRadius;
        }
        wv.disallow = w->disallowSet;
        wv.onlyAllow = w->onlyAllowSet;
      }
    }
    if (withRecon) v.recon = ReconOfEntity(sim, reconArmy - 1, u);  // (ReconOf: the unit is not waiting to be destroyed)
  }
}

bool CategorySetHas(const Sim& sim, int set, int categoryIndex) {
  if (set < 0 || static_cast<size_t>(set) >= sim.categorySets.size() || categoryIndex < 0) return false;
  const std::vector<uint64_t>& words = sim.categorySets[static_cast<size_t>(set)];
  const size_t w = static_cast<size_t>(categoryIndex) >> 6;
  return w < words.size() && ((words[w] >> (categoryIndex & 63)) & 1);
}

void CategorySets(const Sim& sim, size_t from, std::vector<std::vector<uint64_t>>* out) {
  for (size_t i = from; i < sim.categorySets.size(); ++i) out->push_back(sim.categorySets[i]);
}

int CategoryIndexOf(const Sim& sim, const std::string& blueprintId) {
  const BlueprintInfo* bp = sim.blueprints().Find(blueprintId);
  return bp ? bp->entityIndex : -1;
}

void EntityViews(const Sim& sim, std::vector<EntityView>* out) {
  out->clear();
  for (const Entity* e : sim.scriptEntities) {
    if (e->destroyQueued || e->mesh.empty()) continue;
    EntityView v;
    v.id = e->id;
    v.shield = e->kind == Entity::Kind::Shield;
    v.mesh = e->mesh;
    v.army = e->army ? e->army->index : 0;
    v.position[0] = e->position.x;
    v.position[1] = e->position.y;
    v.position[2] = e->position.z;
    v.orientation[0] = e->orientation.x;
    v.orientation[1] = e->orientation.y;
    v.orientation[2] = e->orientation.z;
    v.orientation[3] = e->orientation.w;
    for (int i = 0; i < 3; ++i) v.scale[i] = e->scale[i];
    v.drawScale = e->drawScale;
    if (e->attachParent)
      if (const Entity* p = sim.FindEntity(e->attachParent)) {
        v.parent = p->id;
        v.parentBone = e->attachBone;
      }
    v.vizFocus = e->viz[0];
    v.vizAllies = e->viz[1];
    v.vizEnemies = e->viz[2];
    v.vizNeutrals = e->viz[3];
    out->push_back(std::move(v));
  }
}

void VisionCasters(const Sim& sim, std::vector<VisionCasterView>* out) {
  out->clear();
  for (const Entity* e : sim.scriptEntities) {
    const uint32_t word = e->intelAttr[0];  // Vision (EntityAttributes +0x128 word 0)
    if (e->destroyQueued || (word & 0x7fffffffu) == 0) continue;
    VisionCasterView v;
    v.id = e->id;
    v.army = e->army ? e->army->index : 0;
    v.position[0] = e->position.x;
    v.position[1] = e->position.y;
    v.position[2] = e->position.z;
    v.radius = static_cast<float>(word & 0x7fffffffu);
    v.enabled = (word & 0x80000000u) != 0;
    out->push_back(v);
  }
}

void UpgradeHandOvers(Sim& sim, std::vector<std::pair<uint32_t, uint32_t>>* out) {
  out->assign(sim.upgradesGone.begin(), sim.upgradesGone.end());
  sim.upgradesGone.clear();
}

void PropEvents(Sim& sim, std::vector<PropEvent>* out) {
  out->clear();
  for (const auto& g : sim.propsGone) {
    PropEvent ev;
    ev.kind = PropEvent::Destroy;
    ev.id = g.first;
    ev.mapIndex = g.second;
    out->push_back(std::move(ev));
  }
  sim.propsGone.clear();
  for (Prop* p : sim.props) {
    if (p->destroyQueued) continue;
    const bool same = p->viewSent && p->viewPos.x == p->position.x && p->viewPos.y == p->position.y &&
                      p->viewPos.z == p->position.z && p->viewOri.x == p->orientation.x &&
                      p->viewOri.y == p->orientation.y && p->viewOri.z == p->orientation.z &&
                      p->viewOri.w == p->orientation.w && p->viewScale[0] == p->scale[0] &&
                      p->viewScale[1] == p->scale[1] && p->viewScale[2] == p->scale[2] &&
                      p->viewScale[3] == p->drawScale && p->viewMesh == p->mesh;
    if (same) continue;
    PropEvent ev;
    ev.kind = p->viewSent ? PropEvent::Change : PropEvent::Create;
    ev.id = p->id;
    ev.mapIndex = p->mapIndex;
    if (p->blueprint) ev.blueprint = p->blueprint->id;
    ev.mesh = p->mesh;
    ev.position[0] = p->position.x;
    ev.position[1] = p->position.y;
    ev.position[2] = p->position.z;
    ev.orientation[0] = p->orientation.x;
    ev.orientation[1] = p->orientation.y;
    ev.orientation[2] = p->orientation.z;
    ev.orientation[3] = p->orientation.w;
    for (int i = 0; i < 3; ++i) ev.scale[i] = p->scale[i];
    ev.drawScale = p->drawScale;
    out->push_back(std::move(ev));
    p->viewChanged |= p->viewSent;
    p->viewSent = true;
    p->viewPos = p->position;
    p->viewOri = p->orientation;
    for (int i = 0; i < 3; ++i) p->viewScale[i] = p->scale[i];
    p->viewScale[3] = p->drawScale;
    const simheap::InGame inGame(p);
    p->viewMesh = p->mesh;
  }
}

// ---- the wrecks' seen sets (Sim::collectPropsSeen) ------------------------------------------------------------------

namespace {

// The map's own wrecks are made up to this game tick: FAF's ScenarioUtilities makes a map's WRECKAGE groups in the
// setup (CreateWreckageUnit -> unit:CreateWreckageProp(0), then unit:Destroy()), and for a unit with a death
// animation in a thread (AnimateDeathThread: the animation set to its end, WaitFor, then the wreck), a beat or two
// later (seen by the renderer: beats 0 and 2). The engine cannot tell that path from a dying unit's (the same
// Unit:CreateWreckageProp, the same CreateProp). No unit can leave a wreck of its own by tick 10: the only units then
// are the start's (commanders warping in, the map's civilians), nothing has been built to the half a wreck needs,
// and no weapon has killed anything; only a player's self-destruct in the first second would be counted as the map's.
constexpr uint32_t kMapWreckTicks = 10;

// The prop blueprints that some unit blueprint names as its Wreckage.Blueprint, read once from the sim state's
// blueprint tables. Only lua_next / lua_rawgeti / lua_type / lua_tostring of strings and lua_settop: nothing is made
// in the Lua state, no string, no table, and the collector is never asked (lapi.c: none of them calls luaC_checkGC
// on these values), so the game's Lua runs on exactly as without it.
void ReadWreckBlueprints(Sim& sim) {
  Sim::PropsSeenState& s = sim.propsSeen;
  s.wreckBpsRead = true;
  lua_State* L = sim.L();
  if (!L) return;
  const SimBlueprints& bps = sim.blueprints();
  const int top = lua_gettop(L);
  for (int i = 0; i < bps.EntityCount(); ++i) {
    const BlueprintInfo* bp = bps.ByEntityIndex(i);
    if (!bp || bp->kind != BpKind::Unit) continue;
    bps.PushTable(L, *bp);
    if (lua_type(L, -1) == LUA_TTABLE) {
      const int t = lua_gettop(L);
      lua_pushnil(L);
      while (lua_next(L, t)) {
        if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TTABLE && std::strcmp(lua_tostring(L, -2), "Wreckage") == 0) {
          const int w = lua_gettop(L);
          lua_pushnil(L);
          while (lua_next(L, w)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TSTRING &&
                std::strcmp(lua_tostring(L, -2), "Blueprint") == 0)
              if (const BlueprintInfo* wb = bps.Find(lua_tostring(L, -1)))
                if (wb->kind == BpKind::Prop) s.wreckBps[wb] = true;
            lua_pop(L, 1);
          }
        }
        lua_pop(L, 1);
      }
    }
    lua_settop(L, top);
  }
}

uint32_t AllArmiesMask(const Sim& sim) {
  const size_t n = std::min<size_t>(sim.armies().size(), 32);
  return n >= 32 ? 0xffffffffu : (1u << n) - 1u;
}

}  // namespace

void Sim::PropsSeenBeat() {
  PropsSeenState& s = propsSeen;
  const auto t0 = std::chrono::steady_clock::now();
  double checkMs = 0;
  if (!s.wreckBpsRead) ReadWreckBlueprints(*this);
  const bool fog = FogOfWarOn(*this);
  // the props made since the last beat's end: the wrecks join the table with no army, and the work list
  const size_t firstNew = s.work.size();
  s.madeSeen += s.made.size();
  for (uint32_t h : s.made) {
    Entity* e = FindEntity(h);
    if (!fog || !e || e->kind != Entity::Kind::Prop || e->destroyQueued || !e->blueprint) continue;
    if (tick_ <= kMapWreckTicks) continue;  // (the map's own wreck fields)
    if (s.wreckBps.find(e->blueprint) == s.wreckBps.end()) continue;
    s.armies[e->id] = 0;
    s.work.push_back(PropsSeenState::Work{h, e->id, 0});
  }
  s.made.clear();
  // (ground never seen stays black, FogOfWar "unexplored": the map's own wrecks too are seen only once explored)
  if (fog && tick_ <= kMapWreckTicks && KeepsUnexplored(*this))
    for (Prop* p : props) {
      if (p->destroyQueued || !p->blueprint || s.wreckBps.find(p->blueprint) == s.wreckBps.end() || !s.armies.emplace(p->id, 0).second) continue;
      s.work.push_back(PropsSeenState::Work{p->handle, p->id, 0});
    }
  const auto t1 = std::chrono::steady_clock::now();
  // every wreck not yet seen by all: its place against each army's vision now (a wreck gone has left the table with
  // its destroy pass, and leaves the list here; one destroy-queued goes at the next pass and is not tested)
  const uint32_t all = AllArmiesMask(*this);
  std::vector<Vec3> pts;
  std::vector<size_t> at;  // (each point's work entry)
  std::vector<uint32_t> known;  // (each point's set so far: those armies are not asked again)
  pts.reserve(s.work.size());
  at.reserve(s.work.size());
  known.reserve(s.work.size());
  size_t keep = 0, newFrom = s.work.size();
  for (size_t i = 0; i < s.work.size(); ++i) {
    if (i == firstNew) newFrom = keep;
    Entity* e = FindEntity(s.work[i].handle);
    if (!e || e->kind != Entity::Kind::Prop) continue;
    s.work[keep] = s.work[i];
    if (!e->destroyQueued) {
      at.push_back(keep);
      pts.push_back(e->position);
      known.push_back(s.work[i].armies);
    }
    ++keep;
  }
  if (newFrom > keep) newFrom = keep;
  s.work.resize(keep);
  const auto t2 = std::chrono::steady_clock::now();
  std::vector<uint32_t> seen;
  ArmiesSeeingPoints(*this, pts, &seen, &known);
  s.tested += pts.size();
  const auto t3 = std::chrono::steady_clock::now();
  s.madeMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
  s.gatherMs += std::chrono::duration<double, std::milli>(t2 - t1).count();
  s.batchMs += std::chrono::duration<double, std::milli>(t3 - t2).count();
  if (s.verify) {  // (MOHO64_DEBUG_PROPSSEEN=2: each answer against ReconAt army by army; its time is not counted)
    const auto c0 = std::chrono::steady_clock::now();
    const int n = static_cast<int>(std::min<size_t>(armies().size(), 32));
    for (size_t i = 0; i < pts.size(); ++i) {
      uint32_t r = 0;
      for (int a = 0; a < n; ++a)
        if (ReconAtPoint(*this, a, pts[i], 0) & 8) r |= 1u << a;
      ++s.verified;
      if ((r & ~known[i]) != (seen[i] & ~known[i]) && s.mismatches++ < 20)  // (the armies asked)
        Logf(LogLevel::Info, "propsseen: tick %u: wreck %#x at %.2f %.2f (known %#x): batch %#x, ReconAt %#x", tick_,
             s.work[at[i]].id, pts[i].x, pts[i].z, known[i], seen[i], r);
    }
    checkMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
  }
  OnlyExplored(*this, pts, &seen);  // (FogOfWar "unexplored")
  // the sets grow; PropsSeen's list gets every wreck whose set grew and every wreck made since the last beat
  auto listIt = [&](uint32_t id, uint32_t armies) {
    auto it = s.eventAt.find(id);
    if (it != s.eventAt.end()) s.events[it->second].armies = armies;
    else {
      s.eventAt.emplace(id, s.events.size());
      s.events.push_back(PropSeenView{id, armies});
    }
  };
  bool anyDone = false;
  for (size_t i = 0; i < pts.size(); ++i) {
    PropsSeenState::Work& w = s.work[at[i]];
    const uint32_t now = w.armies | (seen[i] & all);
    if (now == w.armies) continue;
    w.armies = now;
    s.armies[w.id] = now;
    NotePropTouched(FindEntity(w.handle));  // (the sync point's reclaim copy holds the set: a grown set is a touch)
    if (now == all) anyDone = true;
    if (at[i] < newFrom) listIt(w.id, now);
  }
  for (size_t k = newFrom; k < s.work.size(); ++k) {  // the new ones, grown or not (the copy too: from this beat on)
    listIt(s.work[k].id, s.work[k].armies);
    NotePropTouched(FindEntity(s.work[k].handle));
  }
  if (anyDone) {  // seen by every army: out of the work list (its set stays in the table)
    size_t k = 0;
    for (const PropsSeenState::Work& w : s.work)
      if (w.armies != all) s.work[k++] = w;
    s.work.resize(k);
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - checkMs;
  s.lastMs = ms;
  s.maxMs = std::max(s.maxMs, ms);
  s.totalMs += ms;
  ++s.beats;
}

uint32_t PropSeenBy(const Sim& sim, uint32_t propId) {
  if (!sim.collectPropsSeen) return 0xffffffffu;
  auto it = sim.propsSeen.armies.find(propId);
  return it == sim.propsSeen.armies.end() ? 0xffffffffu : it->second;
}

void PropsSeen(Sim& sim, std::vector<PropSeenView>* out) {
  out->clear();
  Sim::PropsSeenState& s = sim.propsSeen;
  for (const PropSeenView& v : s.events)
    if (s.armies.find(v.id) != s.armies.end()) out->push_back(v);  // (a wreck gone since: left out)
  s.events.clear();
  s.eventAt.clear();
}

namespace {

// The bones of e whose transform in the entity's frame differs from the rest pose.
void PosedBones(const Entity* e, std::vector<BonePose>* out) {
  out->clear();
  if (!e->skeleton) return;
  const auto& bones = e->skeleton->bones();
  const size_t n = bones.size();
  if (e->poseQ.size() != n || e->poseP.size() != n) return;  // no pose kept: the rest pose
  const float s = e->meshScale * e->scale[0];
  std::vector<Vec3> rp(n), pp(n);
  std::vector<Quat> rq(n), pq(n);
  for (size_t i = 0; i < n; ++i) {
    const Bone& b = bones[i];
    const int par = b.parent;
    const bool hasParent = par >= 0 && static_cast<size_t>(par) < i;  // (.scm lists a parent before its children)
    const Vec3 restLocal{b.localPos.x * s, b.localPos.y * s, b.localPos.z * s};
    if (hasParent) {
      const size_t p = static_cast<size_t>(par);
      rp[i] = vm::Add(rp[p], vm::RotateM(rq[p], restLocal));
      rq[i] = vm::ComposeQ(rq[p], b.localRot);
      pp[i] = vm::Add(pp[p], vm::RotateM(pq[p], e->poseP[i]));
      pq[i] = vm::ComposeQ(pq[p], e->poseQ[i]);
    } else {
      rp[i] = restLocal;
      rq[i] = b.localRot;
      pp[i] = e->poseP[i];
      pq[i] = e->poseQ[i];
    }
    const float eps = 1e-5f;
    const bool same = std::fabs(pp[i].x - rp[i].x) < eps && std::fabs(pp[i].y - rp[i].y) < eps &&
                      std::fabs(pp[i].z - rp[i].z) < eps && std::fabs(pq[i].x - rq[i].x) < eps &&
                      std::fabs(pq[i].y - rq[i].y) < eps && std::fabs(pq[i].z - rq[i].z) < eps &&
                      std::fabs(pq[i].w - rq[i].w) < eps;
    if (same) continue;
    BonePose bp;
    bp.bone = static_cast<int>(i);
    bp.position[0] = pp[i].x;
    bp.position[1] = pp[i].y;
    bp.position[2] = pp[i].z;
    bp.orientation[0] = pq[i].x;
    bp.orientation[1] = pq[i].y;
    bp.orientation[2] = pq[i].z;
    bp.orientation[3] = pq[i].w;
    out->push_back(bp);
  }
}

}  // namespace

bool UnitPoseOf(const Sim& sim, uint32_t unitId, std::vector<BonePose>* out) {
  out->clear();
  for (const Unit* u : sim.units())
    if (u->id == unitId && !u->destroyQueued) {
      PosedBones(u, out);
      return true;
    }
  return false;
}

void UnitPoses(const Sim& sim, std::vector<UnitPose>* out) {
  out->clear();
  std::vector<BonePose> bones;
  for (const Unit* u : sim.units()) {
    if (u->destroyQueued) continue;
    PosedBones(u, &bones);
    if (bones.empty()) continue;
    UnitPose p;
    p.id = u->id;
    p.bones.swap(bones);
    out->push_back(std::move(p));
  }
}

void NoteCopiedPose(Sim& sim, const Unit* from, const Entity* to, bool withUnitTransform) {
  if (!sim.collectCopiedPoses) return;
  CopiedPose p;
  p.entityId = to->id;
  p.ref = EntityRef(to);
  p.unitId = from->id;
  p.beat = sim.tick();
  p.withUnitTransform = withUnitTransform;
  const Entity* w = withUnitTransform ? static_cast<const Entity*>(from) : to;
  p.position[0] = w->position.x;
  p.position[1] = w->position.y;
  p.position[2] = w->position.z;
  p.orientation[0] = w->orientation.x;
  p.orientation[1] = w->orientation.y;
  p.orientation[2] = w->orientation.z;
  p.orientation[3] = w->orientation.w;
  PosedBones(from, &p.bones);
  sim.copiedPoses.push_back(std::move(p));
}

void CopiedPoses(Sim& sim, std::vector<CopiedPose>* out) {
  if (!simheap::Contains(&sim)) {
    out->clear();
    out->swap(sim.copiedPoses);
    return;
  }
  simheap::Outside([&] {
    *out = sim.copiedPoses;
    return 0;
  });
  const simheap::InGame inGame(&sim);
  std::move(sim.copiedPoses.begin(), sim.copiedPoses.end(), std::back_inserter(sim.toldPoses));
  sim.copiedPoses.clear();
  if (sim.toldPoses.size() > 2 * sim.toldPosesStood + 512) sim.DropGonePoses();
}

void Sim::DropGonePoses() {
  std::erase_if(toldPoses, [this](const CopiedPose& p) { return !FindEntity(p.ref); });
  toldPosesStood = toldPoses.size();
}

void TellHostAgain(Sim& sim);  // (sim/effects.cpp: effects, decals, running sounds)
void Sim::TellHostAgain() {
  propsGone = mapPropsGone;
  for (Prop* p : props) {
    if (p->mapIndex < 0) p->viewSent = false;
    else if (p->viewChanged) p->viewScale[3] = std::numeric_limits<float>::quiet_NaN();  // (equal to nothing: a Change)
    p->snapSeen = p->snapIn = false;  // (the sync point's copies are made afresh)
    p->snapCell = -1;
  }
  snapPropsGone.clear();
  snapPropsTouched.clear();
  snapUnitsMade.clear();
  DropGonePoses();
  std::move(copiedPoses.begin(), copiedPoses.end(), std::back_inserter(toldPoses));
  copiedPoses.swap(toldPoses);
  toldPoses.clear();
  toldPosesStood = 0;
  propsSeen.events.clear();
  for (const auto& [id, armies] : propsSeen.armies) propsSeen.events.push_back({id, armies});
  std::sort(propsSeen.events.begin(), propsSeen.events.end(), [](const PropSeenView& a, const PropSeenView& b) { return a.id < b.id; });
  propsSeen.eventAt.clear();
  for (size_t i = 0; i < propsSeen.events.size(); ++i) propsSeen.eventAt[propsSeen.events[i].id] = i;
  hitEvents.clear();
  impactEvents.clear();
  healthEvents.clear();
  moho::TellHostAgain(*this);
}

void HiddenBones(const Sim& sim, std::vector<UnitHiddenBones>* out) {
  out->clear();
  for (const Unit* u : sim.units()) {
    if (u->destroyQueued || u->hiddenBones.empty()) continue;
    UnitHiddenBones h;
    for (size_t i = 0; i < u->hiddenBones.size(); ++i)
      if (u->hiddenBones[i]) h.bones.push_back(static_cast<int>(i));
    if (h.bones.empty()) continue;
    h.id = u->id;
    out->push_back(std::move(h));
  }
}

void ProjectileViews(const Sim& sim, std::vector<ProjectileView>* out) {
  out->clear();
  for (const Projectile* p : sim.projectiles) {
    if (p->destroyQueued) continue;
    ProjectileView v;
    v.id = p->id;
    if (p->blueprint) v.blueprint = p->blueprint->id;
    v.army = p->army ? p->army->index : 0;
    if (p->launcher) v.launcher = p->launcher->id;  // (a dead unit stays allocated until the Sim ends; any other leaves it)
    v.muzzleBone = p->muzzleBone;
    v.position[0] = p->position.x;
    v.position[1] = p->position.y;
    v.position[2] = p->position.z;
    v.stepped = p->prevPosTick == sim.tick();
    const Vec3 from = v.stepped ? p->prevPos : p->position;  // (the place its step of this beat began from)
    v.previous[0] = from.x;
    v.previous[1] = from.y;
    v.previous[2] = from.z;
    v.orientation[0] = p->orientation.x;
    v.orientation[1] = p->orientation.y;
    v.orientation[2] = p->orientation.z;
    v.orientation[3] = p->orientation.w;
    v.velocity[0] = p->velocity.x;
    v.velocity[1] = p->velocity.y;
    v.velocity[2] = p->velocity.z;
    for (int i = 0; i < 3; ++i) v.scale[i] = p->scale[i];
    v.drawScale = p->drawScale;
    v.scaleVelocity[0] = p->scaleVel.x;
    v.scaleVelocity[1] = p->scaleVel.y;
    v.scaleVelocity[2] = p->scaleVel.z;
    v.size[0] = p->drawSize.x;
    v.size[1] = p->drawSize.y;
    v.size[2] = p->drawSize.z;
    v.vizFocus = p->viz[0];
    v.vizAllies = p->viz[1];
    v.vizEnemies = p->viz[2];
    v.vizNeutrals = p->viz[3];
    v.stopped = p->hitFraction >= 0;  // (the impact waits for the next beat's Impact 0x69dec0)
    out->push_back(std::move(v));
  }
}

void BeamViews(const Sim& sim, std::vector<BeamView>* out) {
  out->clear();
  for (const CollisionBeam* b : sim.beams) {
    if (b->destroyQueued || !b->enabled) continue;
    BeamView v;
    v.id = b->id;
    if (b->blueprint) v.blueprint = b->blueprint->id;
    v.army = b->army ? b->army->index : 0;
    v.unit = b->weapon && b->weapon->unit ? b->weapon->unit->id : 0xffffffffu;
    const Vec3 end = vm::Add(b->position, vm::Mul(vm::Forward(b->orientation), b->length));
    v.start[0] = b->position.x;
    v.start[1] = b->position.y;
    v.start[2] = b->position.z;
    v.end[0] = end.x;
    v.end[1] = end.y;
    v.end[2] = end.z;
    out->push_back(std::move(v));
  }
}

void NamedUnits(const Sim& sim, std::vector<std::pair<uint32_t, std::string>>* out) {
  out->clear();
  for (const Unit* u : sim.units())
    if (!u->dead && !u->destroyQueued && !u->customName.empty()) out->emplace_back(u->id, u->customName);
}
void UnitUnderlays(const Sim& sim, std::vector<std::pair<uint32_t, std::string>>* out) {
  out->clear();
  for (const Unit* u : sim.units())
    if (!u->dead && !u->destroyQueued && !u->strategicUnderlay.empty()) out->emplace_back(u->id, u->strategicUnderlay);
}

bool UnitStateOf(Sim& sim, uint32_t unitId, UnitStateView* out) {
  Entity* e = sim.FindEntityById(unitId);
  if (!e || e->kind != Entity::Kind::Unit || e->destroyQueued) return false;
  Unit* u = static_cast<Unit*>(e);
  auto idOf = [&](uint32_t ref) {
    const Entity* t = ref ? sim.FindEntity(ref) : nullptr;
    return t ? t->id : 0xffffffffu;
  };
  UnitStateView v;
  v.id = u->id;
  auto viewOf = [&](const UnitCommand& c) {
    CommandView q;
    q.id = c.id;
    q.type = static_cast<int>(c.type);
    q.hasPosition = c.hasPos;
    q.position[0] = c.pos.x;
    q.position[1] = c.pos.y;
    q.position[2] = c.pos.z;
    q.entity = idOf(c.targetId);
    q.blueprint = c.blueprintId;
    q.count = c.count;
    return q;
  };
  v.queue.reserve(u->commands.size());
  for (const auto& c : u->commands) v.queue.push_back(viewOf(*c));
  v.hasFactoryQueue = u->isFactoryBuilder;
  v.factoryQueue.reserve(u->factoryCommands.size());
  for (const auto& c : u->factoryCommands) v.factoryQueue.push_back(viewOf(*c));
  v.focus = idOf(u->focusId);
  v.guarded = idOf(u->guardedId);
  {  // (the original holds the blip, which goes with the unit or with the army's knowledge of it)
    Entity* t = u->weaponTargetId ? sim.FindEntity(u->weaponTargetId) : nullptr;
    const int a = u->army ? u->army->index - 1 : -1;
    if (t && t->kind == Entity::Kind::Unit && !t->destroyQueued && ArmyHasBlip(static_cast<Unit*>(t), a)) v.weaponTarget = t->id;
    // a false radar echo by its own id (FakeBlipViews'), while the army has it
    if (t && t->kind == Entity::Kind::Blip && !t->destroyQueued && a >= 0 && a < kReconArmies) {
      const ReconBlip* b = static_cast<const ReconBlip*>(t);
      if (b->fake && (b->rflags[a] & kReconInUse)) v.weaponTarget = b->id;
    }
  }
  v.creator = idOf(u->creatorId);
  v.fireState = u->fireState;
  v.scriptBits = u->scriptBits;
  v.paused = u->paused;
  v.repeatQueue = u->repeatQueue;
  v.autoMode = u->autoMode;
  v.autoSurfaceMode = u->autoSurfaceMode;
  v.customName = u->customName;  // (ui request 87)
  v.overchargePaused = u->overchargePaused;  // (ui request 60)
  v.stunned = u->stunned > 0;
  lua_State* L = sim.L();
  v.commandCaps = ViewCommandCaps(u);
  v.toggleCaps = ViewToggleCaps(u);
  // the ratio the shield's script gives the unit (Unit:SetShieldRatio; kept on the unit by that call). This read
  // the scripts' stored value under the wrong key until 2026-10-13 and so was always 0.
  v.shieldRatio = u->shieldRatio;
  v.fuelRatio = u->fuelRatio;
  v.tacticalSiloCount = u->siloAmmo[0];
  v.nukeSiloCount = u->siloAmmo[1];
  {
    int building[2], room[2];
    SiloNumbers(sim, u, building, room);
    v.tacticalSiloBuildCount = building[0];
    v.nukeSiloBuildCount = building[1];
    v.tacticalSiloMaxStorage = room[0];
    v.nukeSiloMaxStorage = room[1];
  }
  if (u->HasLuaObject()) {  // values the scripts keep on the unit
    PeekObjectValue(L, u, "stat:KILLS");  // (not PushObjectValue: a view makes and checks nothing, StrField)
    if (lua_isnumber(L, -1)) v.kills = static_cast<int>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    // (the keys are the setters' names without their "Set": entities.cpp's kAttrs. These two were read with it,
    // as the shield's ratio was, and so never saw what a script had set.)
    PeekObjectValue(L, u, "Capturable");
    if (!lua_isnil(L, -1)) v.capturable = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    PeekObjectValue(L, u, "Reclaimable");
    if (!lua_isnil(L, -1)) v.reclaimable = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    // the scripts' statistics (entities.cpp l_SetStat keeps each as the value "stat:<name>"): reads only, and
    // making nothing (lua_gpg_rawgetstr, StrField below; lua_next and lua_rawget make nothing either)
    lua_gpg_rawgetstr(L, LUA_REGISTRYINDEX, "moho64.values");  // (entities.cpp kValuesKey)
    if (lua_istable(L, -1)) {
      lua_rawgeti(L, -1, static_cast<int>(u->valuesKey));  // (entities.cpp SetObjectValue's key; 0: none, nil)
      if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
          // (lua_type, not lua_isstring / lua_isnumber: those would turn a number key into a string mid-walk)
          if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TNUMBER) {
            const char* k = lua_tostring(L, -2);
            if (!std::strncmp(k, "stat:", 5)) v.stats.emplace_back(k + 5, static_cast<float>(lua_tonumber(L, -1)));
          }
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    std::sort(v.stats.begin(), v.stats.end());
  }
  for (int i = 0; i < 2; ++i) {
    v.productionPerSecond[i] = u->production[i];
    v.consumptionPerSecond[i] = u->consumption[i];
    v.produced[i] = u->producedTick[i] * 10.0f;
    v.consumed[i] = u->consumedTick[i] * 10.0f;
  }
  v.buildRate = u->buildRate;
  *out = std::move(v);
  return true;
}

std::vector<std::string> RestrictedBlueprints(const Sim& sim, int army) {
  std::vector<std::string> out;
  if (army < 1 || army > static_cast<int>(sim.armies().size())) return out;
  const auto& words = sim.armies()[army - 1]->buildRestricted;
  const SimBlueprints& bps = sim.blueprints();
  for (int i = 0; i < bps.EntityCount(); ++i) {
    const BlueprintInfo* bp = bps.ByEntityIndex(i);
    if (!bp || bp->kind != BpKind::Unit) continue;
    const size_t w = static_cast<size_t>(i) >> 6;
    if (w < words.size() && (words[w] & (uint64_t(1) << (i & 63)))) out.push_back(bp->id);
  }
  return out;
}

std::vector<std::string> UnitRestrictedBlueprints(const Sim& sim, uint32_t unitId) {
  std::vector<std::string> out;
  const Entity* e = sim.FindEntityById(unitId);
  if (!e || e->kind != Entity::Kind::Unit) return out;
  const Unit* u = static_cast<const Unit*>(e);
  if (!u->bpData) return out;
  const auto& buildable = u->bpData->buildable;
  const auto& allowed = u->buildAllowed;
  const SimBlueprints& bps = sim.blueprints();
  for (int i = 0; i < bps.EntityCount(); ++i) {
    const BlueprintInfo* bp = bps.ByEntityIndex(i);
    if (!bp || bp->kind != BpKind::Unit) continue;
    const size_t w = static_cast<size_t>(i) >> 6;
    const uint64_t bit = uint64_t(1) << (i & 63);
    if (w < buildable.size() && (buildable[w] & bit) && w < allowed.size() && !(allowed[w] & bit)) out.push_back(bp->id);
  }
  return out;
}

bool UnitMayBuild(const Sim& sim, uint32_t unitId, const std::string& blueprintId) {
  const Entity* e = sim.FindEntityById(unitId);
  if (!e || e->kind != Entity::Kind::Unit) return false;
  const BlueprintInfo* bp = sim.blueprints().Find(blueprintId);
  return bp && bp->kind == BpKind::Unit && UnitCanBuild(static_cast<const Unit*>(e), *bp);
}

namespace {
// field `key` of the table at `idx` as a string ("" when it is not one) / a number (`def` when it is not one). The
// views' reads of the scripts' state go through lua_gpg_rawgetstr, never lua_pushstring: they run between beats as
// often as a host likes, and lua_pushstring makes a key's string when the state has none and runs the collector's
// check either way, so the host's frames would move the state's collections and change its heap (two players'
// machines, or a game and its replay, would then collect at other moments). This way a view makes and checks
// nothing.
std::string StrField(lua_State* L, int idx, const char* key) {
  lua_gpg_rawgetstr(L, idx, key);
  std::string s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
  lua_pop(L, 1);
  return s;
}
float NumField(lua_State* L, int idx, const char* key, float def) {
  lua_gpg_rawgetstr(L, idx, key);
  float v = lua_type(L, -1) == LUA_TNUMBER ? static_cast<float>(lua_tonumber(L, -1)) : def;
  lua_pop(L, 1);
  return v;
}
}  // namespace

uint32_t SessionSeed(const Sim& sim) { return sim.sessionSeed(); }

uint32_t ReconAt(const Sim& sim, int army, const float position[3], int water) {
  return ReconAtPoint(sim, army - 1, Vec3{position[0], position[1], position[2]}, water);
}
void ReconGrid(const Sim& sim, int army, int w, int h, std::vector<uint8_t>* out, int water) {
  ReconGridPoints(sim, army - 1, w, h, water, out);
}
uint32_t ReconOf(const Sim& sim, int army, uint32_t entityId) {
  const Entity* e = sim.FindEntityById(entityId);
  return e && !e->destroyQueued ? ReconOfEntity(sim, army - 1, e) : 0;
}

void BlueprintDisplays(const Sim& sim, std::vector<BlueprintDisplay>* out) {
  out->clear();
  lua_State* L = sim.L();
  const SimBlueprints& bps = sim.blueprints();
  const int top = lua_gettop(L);
  lua_gpg_rawgetstr(L, LUA_GLOBALSINDEX, "__blueprints");  // (a view: no lua_pushstring, StrField above)
  const int all = lua_gettop(L);
  if (!lua_istable(L, all)) {
    lua_settop(L, top);
    return;
  }
  for (int i = 0; i < bps.EntityCount(); ++i) {
    const BlueprintInfo* bp = bps.ByEntityIndex(i);
    if (!bp || (bp->kind != BpKind::Unit && bp->kind != BpKind::Projectile && bp->kind != BpKind::Prop)) continue;
    lua_settop(L, all);
    bps.PushTable(L, *bp);
    const int t = lua_gettop(L);
    if (!lua_istable(L, t)) continue;
    lua_gpg_rawgetstr(L, t, "Display");
    const int disp = lua_gettop(L);
    if (!lua_istable(L, disp)) continue;
    const std::string meshId = StrField(L, disp, "MeshBlueprint");
    if (meshId.empty()) continue;
    lua_gpg_rawgetstr(L, all, meshId.c_str());
    const int mesh = lua_gettop(L);
    if (!lua_istable(L, mesh)) continue;
    lua_gpg_rawgetstr(L, mesh, "LODs");
    const int lods = lua_gettop(L);
    if (!lua_istable(L, lods)) continue;
    BlueprintDisplay d;
    d.id = bp->id;
    d.kind = bp->kind == BpKind::Unit ? 0 : bp->kind == BpKind::Projectile ? 1 : 2;
    d.uniformScale = NumField(L, disp, "UniformScale", 1.0f);
    for (int k = 1;; ++k) {
      lua_rawgeti(L, lods, k);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        break;
      }
      const int lod = lua_gettop(L);
      DisplayLod x;
      x.mesh = StrField(L, lod, "MeshName");
      x.albedo = StrField(L, lod, "AlbedoName");
      x.normals = StrField(L, lod, "NormalsName");
      x.specular = StrField(L, lod, "SpecularName");
      x.secondary = StrField(L, lod, "SecondaryName");
      x.lookup = StrField(L, lod, "LookupName");
      x.shader = StrField(L, lod, "ShaderName");
      x.cutoff = NumField(L, lod, "LODCutoff", 0.0f);
      lua_gpg_rawgetstr(L, lod, "Scrolling");
      x.scrolling = lua_toboolean(L, -1) != 0;
      lua_pop(L, 1);
      d.lods.push_back(std::move(x));
      lua_pop(L, 1);
    }
    if (bp->kind == BpKind::Unit) {
      d.icon = StrField(L, t, "StrategicIconName");
      d.iconSortPriority = static_cast<int>(NumField(L, t, "StrategicIconSortPriority", 0.0f));
      d.selectionSizeX = NumField(L, t, "SelectionSizeX", 0.0f);
      d.selectionSizeZ = NumField(L, t, "SelectionSizeZ", 0.0f);
      d.lifeBarSize = NumField(L, t, "LifeBarSize", 0.0f);
      d.lifeBarHeight = NumField(L, t, "LifeBarHeight", 0.0f);
      d.lifeBarOffset = NumField(L, t, "LifeBarOffset", 0.0f);
      d.selectionThickness = NumField(L, t, "SelectionThickness", 0.0f);
      d.selectionCenterOffset[0] = NumField(L, t, "SelectionCenterOffsetX", 0.0f);
      d.selectionCenterOffset[1] = NumField(L, t, "SelectionCenterOffsetY", 0.0f);
      d.selectionCenterOffset[2] = NumField(L, t, "SelectionCenterOffsetZ", 0.0f);
      lua_gpg_rawgetstr(L, disp, "Mesh");
      if (lua_istable(L, -1)) d.iconFadeInZoom = NumField(L, lua_gettop(L), "IconFadeInZoom", 0.0f);
      lua_pop(L, 1);
    }
    out->push_back(std::move(d));
  }
  lua_settop(L, top);
}

bool BuildSiteOf(Sim& sim, const std::string& blueprint, const float pos[3], float site[3], bool* canBuild) {
  const BlueprintInfo* bp = sim.blueprints().Find(blueprint);
  if (!bp || bp->kind != BpKind::Unit) return false;
  ViewReadScope view;  // (the building ghost: its blueprint's data is read without filling the sim's cache)
  const Vec3 s = SnapStructurePosition(sim, *bp, Vec3{pos[0], pos[1], pos[2]});
  site[0] = s.x;
  site[1] = s.y;
  site[2] = s.z;
  if (canBuild) *canBuild = CanBuildStructureAt(sim, *bp, s.x, s.z);
  return true;
}

PropBoxOf PropBox(const Prop& p) {
  PropBoxOf b{};
  const float sx = p.blueprint->sizeX, sz = p.blueprint->sizeZ;
  WorldShape s;
  const bool any = GetWorldShape(&p, &s);
  // (the script's own: another size than the blueprint gave, Entity::RevertCollisionShape. Trees and rocks keep theirs:
  // for them the old rule, unturned, so that a falling tree's turn is no change of the copy every beat)
  const bool own = any && (s.type == ShapeType::Sphere ? s.r * 2 != sx : s.half.x * 2 != sx || s.half.z * 2 != sz ||
                          s.half.y * 2 != p.bpSizeY);  // (its height too: a wall's wreck is as wide as the wall, only lower)
  if (!own) {
    b.sizeX = sx * p.scale[0], b.sizeZ = sz * p.scale[2];
    const float hy = any ? (s.type == ShapeType::Sphere ? s.r : s.half.y) : 0.5f;
    b.half[0] = b.sizeX * 0.5f, b.half[1] = hy, b.half[2] = b.sizeZ * 0.5f;
    b.centre[0] = p.position.x, b.centre[1] = p.position.y + hy, b.centre[2] = p.position.z;
    b.turn[3] = 1;
    return b;
  }
  b.centre[0] = s.c.x, b.centre[1] = s.c.y, b.centre[2] = s.c.z;
  if (s.type == ShapeType::Sphere) {
    b.half[0] = b.half[1] = b.half[2] = s.r, b.turn[3] = 1;
    b.sizeX = b.sizeZ = s.r * 2;
    return b;
  }
  const Quat& q = p.shapeHeld ? p.shapeOri : p.orientation;  // (as GetWorldShape's)
  b.half[0] = s.half.x, b.half[1] = s.half.y, b.half[2] = s.half.z;
  b.turn[0] = q.x, b.turn[1] = q.y, b.turn[2] = q.z, b.turn[3] = q.w;
  b.sizeX = 2 * (std::fabs(s.ax[0].x) * s.half.x + std::fabs(s.ax[1].x) * s.half.y + std::fabs(s.ax[2].x) * s.half.z);
  b.sizeZ = 2 * (std::fabs(s.ax[0].z) * s.half.x + std::fabs(s.ax[1].z) * s.half.y + std::fabs(s.ax[2].z) * s.half.z);
  return b;
}
static void PutBox(const PropBoxOf& b, ReclaimableView* out) {
  out->sizeX = b.sizeX, out->sizeZ = b.sizeZ;
  std::copy(b.centre, b.centre + 3, out->centre), std::copy(b.half, b.half + 3, out->half), std::copy(b.turn, b.turn + 4, out->turn);
}

void ReclaimRay::Area(float lo[2], float hi[2]) const {
  const float wide = std::max(spread, 0.0f) * farthest + kReach;
  for (int i = 0; i < 2; ++i) {
    const float a = eye[i * 2], b = a + dir[i * 2] * farthest;
    lo[i] = std::min(a, b) - wide, hi[i] = std::max(a, b) + wide;
  }
}
bool ReclaimRay::Near(float x, float z, float around) const {
  const float ex = x - eye[0], ez = z - eye[2], flat = dir[0] * dir[0] + dir[2] * dir[2];
  const float t = flat > 1e-9f ? std::clamp((ex * dir[0] + ez * dir[2]) / flat, 0.0f, farthest) : 0.0f;
  const float ox = ex - dir[0] * t, oz = ez - dir[2] * t, wide = std::max(spread, 0.0f) * farthest + around;
  return ox * ox + oz * oz <= wide * wide;
}
bool ReclaimRay::Meets(const float centre[3], const float half[3], const float turn[4], const float place[3], float* off) const {
  const float to[3] = {centre[0] - eye[0], centre[1] - eye[1], centre[2] - eye[2]};
  const float along = to[0] * dir[0] + to[1] * dir[1] + to[2] * dir[2];
  if (!(along > 0)) return false;
  const float reach = std::max(spread, 0.0f) * along;
  // (first the ball round the box, which nearly all miss)
  const float ball = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]) + reach * 1.8f;
  if (!(to[0] * to[0] + to[1] * to[1] + to[2] * to[2] - along * along <= ball * ball)) return false;
  auto dot = [](const float* a, const Vec3& b) { return a[0] * b.x + a[1] * b.y + a[2] * b.z; };
  Vec3 ax[3];
  BoxAxes(Quat{turn[0], turn[1], turn[2], turn[3]}, ax);
  float from = 0, until = farthest;
  for (int i = 0; i < 3; ++i) {  // (the slabs of the box, `reach` wider on every side)
    const float c = dot(to, ax[i]), d = dot(dir, ax[i]), h = half[i] + reach;
    if (std::fabs(d) < 1e-6f) {
      if (!(std::fabs(c) <= h)) return false;
      continue;
    }
    const float t0 = (c - h) / d, t1 = (c + h) / d;
    from = std::max(from, std::min(t0, t1)), until = std::min(until, std::max(t0, t1));
    if (!(from <= until)) return false;
  }
  const float p[3] = {place[0] - eye[0], place[1] - eye[1], place[2] - eye[2]};
  const float t = std::max(p[0] * dir[0] + p[1] * dir[1] + p[2] * dir[2], 1e-3f);
  const float o[3] = {p[0] - dir[0] * t, p[1] - dir[1] * t, p[2] - dir[2] * t};
  *off = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) / t;
  return true;
}
bool ReclaimableOnRay(Sim& sim, const ReclaimRay& ray, ReclaimableView* out, uint32_t armyMask) {
  float lo[2], hi[2], bestOff = 0;
  ray.Area(lo, hi);
  Prop* best = nullptr;
  sim.ForPropsInRect(lo[0], lo[1], hi[0], hi[1], [&](Prop* p) {
    if (p->destroyQueued || !p->blueprint || !p->HasLuaObject() || !p->blueprint->reclaimable) return;
    if (!ray.Near(p->position.x, p->position.z, ReclaimRay::kReach)) return;
    if (armyMask && !(PropSeenBy(sim, p->id) & armyMask)) return;
    const PropBoxOf b = PropBox(*p);
    const float place[3] = {p->position.x, p->position.y, p->position.z};
    float off;
    if (!ray.Meets(b.centre, b.half, b.turn, place, &off)) return;
    if (best && (off > bestOff || (off == bestOff && p->id > best->id))) return;
    best = p, bestOff = off;
  });
  if (best && out) {
    out->id = best->id, out->blueprint = best->blueprint->id, out->mass = out->energy = -1;
    out->position[0] = best->position.x, out->position[1] = best->position.y, out->position[2] = best->position.z;
    PutBox(PropBox(*best), out);
  }
  return best != nullptr;
}

bool ReclaimableAt(Sim& sim, const float at[3], float within, ReclaimableView* out, uint32_t armyMask) {
  lua_State* L = sim.L();
  const float reach = (within > 0 ? within : 0.0f) + 16.0f;  // (no prop's box is wider than that)
  Prop* best = nullptr;
  float bestEdge = 0, bestCentre = 0;
  PropBoxOf bestBox{};
  sim.ForPropsInRect(at[0] - reach, at[2] - reach, at[0] + reach, at[2] + reach, [&](Prop* p) {
    if (p->destroyQueued || !p->blueprint || !p->HasLuaObject()) return;
    // (the blueprint's RECLAIMABLE and size as CopyToSim read them: no sim Lua per prop, ui request 27)
    if (!p->blueprint->reclaimable) return;
    if (armyMask && !(PropSeenBy(sim, p->id) & armyMask)) return;  // (a wreck none of the mask's armies has seen)
    const PropBoxOf b = PropBox(*p);
    const float dx = std::fabs(at[0] - b.centre[0]), dz = std::fabs(at[2] - b.centre[2]);
    const float ex = std::max(0.0f, dx - b.sizeX * 0.5f), ez = std::max(0.0f, dz - b.sizeZ * 0.5f);
    const float edge = std::sqrt(ex * ex + ez * ez), centre = std::sqrt(dx * dx + dz * dz);
    if (edge > (within > 0 ? within : 0.0f)) return;
    if (best && (edge > bestEdge || (edge == bestEdge && centre >= bestCentre))) return;
    best = p;
    bestEdge = edge;
    bestCentre = centre;
    bestBox = b;
  });
  if (!best) return false;
  if (out) {
    out->id = best->id;
    out->blueprint = best->blueprint->id;
    out->position[0] = best->position.x;
    out->position[1] = best->position.y;
    out->position[2] = best->position.z;
    PutBox(bestBox, out);
    const int top = lua_gettop(L);
    PushObject(L, best);
    if (lua_istable(L, -1)) {
      const int t = lua_gettop(L);
      const float left = NumField(L, t, "ReclaimLeft", 1.0f);
      out->mass = NumField(L, t, "MaxMassReclaim", 0.0f) * left;
      out->energy = NumField(L, t, "MaxEnergyReclaim", 0.0f) * left;
    }
    lua_settop(L, top);
  }
  return true;
}

}  // namespace moho
