#include "sim_frames.h"

#include <algorithm>
#include <cmath>  // [fogwar]
#include <cstdio>  // [fogwar]
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <iterator>  // [session]
#include <chrono>  // [spikes]

#include "hitch_log.h"  // [spikes]

#include "core/vfs.h"
#include "sim/sim.h"
#include "script/script_state.h"  // DecodeColor
#include "sim/sim_view.h"
#include "sim/units.h"  // [byunit] (a shell's launcher)
#include "sim/combat.h"  // [charge] (a weapon's rate of fire)
#include "sim/intel.h"  // [plainveil] (whether a unit has stealth at all)
#include "sim/terrain.h"
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace {

constexpr size_t kBeatsKept = 6;

// The quoted strings of the table `<name> = { ... }` in a Lua file, in order.
std::vector<std::string> QuotedList(const std::string& text, const std::string& name) {
  std::vector<std::string> list;
  size_t at = 0;
  for (;;) {  // the name as a field: followed by '=' and '{'
    at = text.find(name, at);
    if (at == std::string::npos) return list;
    size_t p = at + name.size();
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p;
    if (p < text.size() && text[p] == '=') {
      ++p;
      while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p;
      if (p < text.size() && text[p] == '{') {
        at = p + 1;
        break;
      }
    }
    at += name.size();
  }
  for (size_t p = at; p < text.size() && text[p] != '}';) {
    if (text[p] == '-' && p + 1 < text.size() && text[p + 1] == '-') {
      while (p < text.size() && text[p] != '\n') ++p;
    } else if (text[p] == '"' || text[p] == '\'') {
      const size_t e = text.find(text[p], p + 1);
      if (e == std::string::npos) break;
      list.push_back(text.substr(p + 1, e - p - 1));
      p = e + 1;
    } else {
      ++p;
    }
  }
  return list;
}

// [silobar] Whether a unit is at work on something by its own states, or the factory it carries is: FrameUnit::atWork. (FAF's
// carriers and mobile factories: the unit that builds is another one, hung on the ship by two more, whose progress the ship's
// script copies; the scripts make each of the two the other's creator, which no other pair of units is.)
bool AtWork(const moho::Sim& sim, const moho::UnitView& v) {
  const auto unit = [&sim](uint32_t id) {
    const moho::Entity* const e = sim.FindEntityById(id);
    return e && e->kind == moho::Entity::Kind::Unit ? static_cast<const moho::Unit*>(e) : nullptr;
  };
  const auto works = [](const moho::Unit* u) {
    using moho::US;
    const auto& is = u->unitStates;
    return is.Has(US("SiloBuildingAmmo")) || is.Has(US("Building")) || is.Has(US("Upgrading")) || is.Has(US("Enhancing")) ||
           is.Has(US("Repairing")) || is.Has(US("Capturing")) || is.Has(US("Reclaiming"));
  };
  const moho::Unit* const u = unit(v.id);
  if (!u) return false;
  if (works(u)) return true;
  const moho::Unit* const carried = v.creator != 0xffffffff ? unit(v.creator) : nullptr;
  return carried && sim.FindEntity(carried->creatorId) == u && works(carried);
}
}  // namespace

struct SimFrames::Scratch {
  std::vector<moho::UnitView> views;
  std::vector<moho::UnitPose> poses;
  std::vector<moho::UnitHiddenBones> hidden;
  std::unordered_map<uint32_t, uint32_t> hiddenOf;  // unit id -> index in hidden, this beat
  std::vector<moho::ProjectileView> projectiles;
  std::vector<moho::BeamView> beams;
  std::vector<moho::EffectEvent> effects;
  std::vector<moho::EntityView> entities;
  std::vector<moho::PropEvent> props;
  std::vector<moho::PropEvent> heldProps;  // [session] (HoldPropEvents: the next beat's, ahead of its own)
  std::unordered_map<uint32_t, uint32_t> poseOf;  // unit id -> index in poses, this beat
  std::unordered_map<std::string, uint32_t> nameIndex;
  // [spikes] (AskBuildable, the simulation's thread only) every unit blueprint of the game; the kinds asked by a unit of
  // them, and by a finished one; the kinds named so far; the kinds that build something, in the order found, and the next
  // of them to ask again
  std::vector<std::string> unitIds;
  std::unordered_set<std::string> asked, askedFinished, named;
  std::vector<std::string> builders;
  size_t nextBuilder = 0;
  // [fogwar] (the sight grid, the simulation's thread only) the script entities that cast vision this beat, and how
  // much of each cell the vision circles clear (0..1)
  std::vector<moho::VisionCasterView> casters;
  std::vector<float> share;
};

SimFrames::SimFrames() : scratch_(std::make_unique<Scratch>()) { names_.push_back(""); }
SimFrames::~SimFrames() = default;

// The armies' colours: a colour a script set, else the lobby's colour number in the game's list.
void SimFrames::ReadArmies(const moho::Sim& sim, const moho::Vfs& vfs) {
  // [armycolours] (issue 28) The number a player picks is PlayerColor; the game's own lobby gives a computer player only that one a
  // new value and leaves its ArmyColor at 1 (FAF writes both alike). So the player's number first, in its own list, then the army's.
  // The game's list names some colours ("DarkGreen"): read as the game reads them, and one that cannot be read keeps its place.
  struct Named {
    Vec3 color;
    bool ok = false;
  };
  auto listOf = [](const std::string& text, const char* name) {
    std::vector<Named> list;
    for (const std::string& s : QuotedList(text, name)) {
      Named n;
      uint32_t argb = 0;
      if (n.ok = moho::DecodeColor(s.c_str(), &argb); n.ok)
        n.color = {static_cast<float>(argb >> 16 & 255) / 255.0f, static_cast<float>(argb >> 8 & 255) / 255.0f, static_cast<float>(argb & 255) / 255.0f};
      list.push_back(n);
    }
    return list;
  };
  std::vector<Named> ofPlayers, ofArmies;
  if (auto text = vfs.ReadFile("/lua/gamecolors.lua")) ofPlayers = listOf(*text, "PlayerColors"), ofArmies = listOf(*text, "ArmyColors");
  auto pick = [](const std::vector<Named>& list, int index, Vec3* c) {
    if (index < 1 || index > static_cast<int>(list.size()) || !list[static_cast<size_t>(index) - 1].ok) return false;
    *c = list[static_cast<size_t>(index) - 1].color;
    return true;
  };
  std::vector<Vec3> colors;
  for (const moho::ArmyView& a : moho::ArmyViews(sim)) {
    Vec3 c{0.6f, 0.6f, 0.6f};
    if (a.rgb[0] >= 0) c = {static_cast<float>(a.rgb[0]) / 255.0f, static_cast<float>(a.rgb[1]) / 255.0f, static_cast<float>(a.rgb[2]) / 255.0f};
    else if (a.civilian) c = {0.87f, 0.72f, 0.53f};  // the list's CivilianArmyColor, "BurlyWood", whatever its numbers say (0x6fe9b9)
    else if (!pick(ofPlayers, a.playerColor, &c)) pick(ofArmies, a.armyColor, &c);
    colors.push_back(c);
  }
  // how the blueprints look (src/sim/sim_view.h, BlueprintDisplays); [spikes] the unit blueprints AskBuildable asks about
  std::vector<BlueprintLook> looks = LooksOf(sim, &scratch_->unitIds);
  std::lock_guard<std::mutex> lock(mutex_);
  armyColors_ = std::move(colors);
  looks_ = std::move(looks);
  seed_ = moho::SessionSeed(sim);
}

// [session] (sim_frames.h) ReadArmies' looks, as a function of their own
std::vector<BlueprintLook> SimFrames::LooksOf(const moho::Sim& sim, std::vector<std::string>* unitIds) {
  std::vector<moho::BlueprintDisplay> displays;
  moho::BlueprintDisplays(sim, &displays);
  unitIds->clear();
  for (const moho::BlueprintDisplay& d : displays)
    if (d.kind == 0 && !d.id.empty()) unitIds->push_back(d.id);
  std::vector<BlueprintLook> looks;
  looks.reserve(displays.size());
  for (moho::BlueprintDisplay& d : displays) {
    BlueprintLook look;
    look.id = std::move(d.id);
    look.kind = d.kind;
    look.scale = d.uniformScale;
    for (moho::DisplayLod& l : d.lods) {
      BlueprintLook::Level level;
      level.mesh = std::move(l.mesh);
      level.albedo = std::move(l.albedo);
      level.normals = std::move(l.normals);
      level.specular = std::move(l.specular);
      level.secondary = std::move(l.secondary);
      level.shader = std::move(l.shader);
      level.cutoff = l.cutoff;
      level.scrolling = l.scrolling;
      look.levels.push_back(std::move(level));
    }
    look.icon = std::move(d.icon);
    look.iconPriority = d.iconSortPriority;
    look.iconFadeIn = d.iconFadeInZoom;
    look.selectionX = d.selectionSizeX;
    look.selectionZ = d.selectionSizeZ;
    look.selectionThickness = d.selectionThickness;
    for (int i = 0; i < 3; ++i) look.selectionOffset[i] = d.selectionCenterOffset[i];
    look.lifeBarSize = d.lifeBarSize;
    look.lifeBarHeight = d.lifeBarHeight;
    look.lifeBarOffset = d.lifeBarOffset;
    looks.push_back(std::move(look));
  }
  return looks;
}

void SimFrames::AdoptArmies(SimFrames& from) {  // [session]
  std::vector<Vec3> colors;
  std::vector<std::string> names;
  uint32_t seed = 0;
  {
    std::lock_guard<std::mutex> lock(from.mutex_);
    colors = std::move(from.armyColors_);
    seed = from.seed_;
    names = from.names_;
  }
  scratch_->unitIds = std::move(from.scratch_->unitIds);
  // ([session] the ui's request 47) the blueprints' numbering too, as the session's first reading made it: the world's lists
  // by those numbers (World's unitModels_, iconKinds_: filled by the warm frames, which drew that reading) stay right however
  // many beats ran in between (the start's run-ahead, beats 1-29, while the map opened). Only into a reading that has numbered
  // nothing yet.
  const bool fresh = scratch_->nameIndex.empty();
  if (fresh) scratch_->nameIndex = std::move(from.scratch_->nameIndex);
  std::lock_guard<std::mutex> lock(mutex_);
  if (fresh && names_.size() <= 1) names_ = std::move(names);
  armyColors_ = std::move(colors);
  looks_.clear();
  seed_ = seed;
}

void SimFrames::HoldPropEvents(std::vector<moho::PropEvent>* events) {
  std::vector<moho::PropEvent>& held = scratch_->heldProps;
  if (held.empty()) held.swap(*events);  // ([session] the map's props, tens of thousands: taken whole)
  else held.insert(held.end(), std::make_move_iterator(events->begin()), std::make_move_iterator(events->end()));
  events->clear();
}

void SimFrames::HoldEffectEvents(std::vector<FrameEffectEvent>* events) {  // [deposits]
  std::lock_guard<std::mutex> lock(mutex_);
  effectEvents_.insert(effectEvents_.begin(), std::make_move_iterator(events->begin()), std::make_move_iterator(events->end()));
  events->clear();
}

void SimFrames::SetSightGrid(float mapWidth, float mapHeight, int cells) {
  std::lock_guard<std::mutex> lock(mutex_);
  sightWidth_ = mapWidth;
  sightHeight_ = mapHeight;
  sightCells_ = cells;
}

bool SimFrames::TakeSight(std::vector<uint8_t>* grid, int* cells) {
  // [sightoff] the newest beat's vision circles, laid into the grid here (the caller's thread: the render thread), not on the
  // simulation's
  int n = 0, focus = 0;
  float mapWidth = 0, mapHeight = 0;
  bool noFog = false;
  std::vector<uint8_t> given;  // [seenkept]
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!sightJobNew_) {
      if (!sightNew_) return false;
      sightNew_ = false;  // (no focus army any more: the empty grid)
      *grid = sight_;
      *cells = sight_.empty() ? 0 : sightCells_;
      return true;
    }
    sightJobNew_ = false;
    sightNew_ = false;
    sightJob_.swap(sightCircles_);
    n = sightCells_, focus = sightFocus_, noFog = sightNoFog_;
    mapWidth = sightWidth_, mapHeight = sightHeight_;
    if (sightGivenOf_ == focus) given.swap(sightGiven_);
  }
  const auto sightStart = std::chrono::steady_clock::now();
  const size_t count = static_cast<size_t>(n) * static_cast<size_t>(n);
  if (sightEver_.size() != count || sightEverOf_ != focus) {  // (what it has seen at some time: from when it became the focus army)
    sightEver_.assign(count, 0);
    sightEverOf_ = focus;
  }
  if (given.size() == count)  // [seenkept] (a loaded game, or a replay gone over to another army, keeps its explored ground)
    for (size_t i = 0; i < count; ++i) sightEver_[i] |= given[i];
  // each cell: how much of it the circles clear, from its centre's distance to each circle's rim, over a soft band one and a
  // half cells wide; seen now where the centre lies inside a circle
  sightShare_.assign(count, noFog ? 1.0f : 0.0f);
  const float cellW = mapWidth / static_cast<float>(n), cellH = mapHeight / static_cast<float>(n);
  const float band = 1.5f * std::max(cellW, cellH);
  if (!noFog)
    for (size_t c = 0; c + 2 < sightJob_.size(); c += 3) {
      const float x = sightJob_[c], z = sightJob_[c + 1], radius = sightJob_[c + 2];
      const float reach = radius + band * 0.5f;
      const int x0 = std::max(0, static_cast<int>(std::floor((x - reach) / cellW)));
      const int x1 = std::min(n - 1, static_cast<int>(std::floor((x + reach) / cellW)));
      const int z0 = std::max(0, static_cast<int>(std::floor((z - reach) / cellH)));
      const int z1 = std::min(n - 1, static_cast<int>(std::floor((z + reach) / cellH)));
      for (int cz = z0; cz <= z1; ++cz) {
        const float dz = (static_cast<float>(cz) + 0.5f) * cellH - z;
        float* row = sightShare_.data() + static_cast<size_t>(cz) * static_cast<size_t>(n);
        for (int cx = x0; cx <= x1; ++cx) {
          const float dx = (static_cast<float>(cx) + 0.5f) * cellW - x;
          const float s = std::clamp((radius - std::sqrt(dx * dx + dz * dz)) / band + 0.5f, 0.0f, 1.0f);
          if (s > row[cx]) row[cx] = s;
        }
      }
    }
  sightWork_.resize(count);
  size_t seenNow = 0;
  for (size_t i = 0; i < count; ++i) {
    const bool now = sightShare_[i] >= 0.5f;
    seenNow += now;
    const int part = static_cast<int>(sightShare_[i] * 15.0f + 0.5f);
    sightWork_[i] = static_cast<uint8_t>((now ? kSightNow : 0) | (part << kSightShareShift));
  }
  // A look in which EVERY place is seen does not count as having seen the map: that is a script's doing, not exploring (the
  // M28 AI gives its commanders sight of the whole map for a few beats at the start). It is shown as seen while it lasts.
  const bool counts = seenNow < count;
  for (size_t i = 0; i < count; ++i) {
    if (counts && (sightWork_[i] & kSightNow)) sightEver_[i] = 1;
    if (sightEver_[i]) sightWork_[i] |= kSightEver;
  }
  {  // (its cost, now the render thread's: over a millisecond in the hitch log; MOHO64_DEBUG_SIGHT=1 the mean of every 600)
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sightStart).count();
    if (HitchLog::on && ms > 1) HitchLog::Add("the fog of war's vision circles", ms);
    static const bool tell = std::getenv("MOHO64_DEBUG_SIGHT") != nullptr;
    if (tell) {
      static double sum = 0, most = 0;
      static int takes = 0;
      sum += ms, most = std::max(most, ms);
      if (++takes == 600) {
        printf("render: sight: vision circles laid in %.3f ms (most %.3f) over 600 grids, %zu circles\n", sum / takes, most, sightJob_.size() / 3);
        sum = most = 0, takes = 0;
      }
    }
  }
  *grid = sightWork_;
  *cells = n;
  return true;
}

uint32_t SimFrames::Seed() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return seed_;
}

// [spikes] (WatchBuildable) After a beat: the kinds there for the first time asked what they may build, then a finished one
// of each, and one that builds asked again every 10th beat.
void SimFrames::AskBuildable(const moho::Sim& sim) {
  Scratch& e = *scratch_;
  const auto start = std::chrono::steady_clock::now();
  int asked = 0;
  std::vector<std::string> found;
  auto ask = [&](const moho::UnitView& u) {
    ++asked;
    if (e.named.insert(u.blueprint).second) found.push_back(u.blueprint);
    bool builds = false;
    for (const std::string& id : e.unitIds) {
      if (!moho::UnitMayBuild(sim, u.id, id)) continue;
      builds = true;
      if (e.named.insert(id).second) found.push_back(id);
    }
    if (builds && std::find(e.builders.begin(), e.builders.end(), u.blueprint) == e.builders.end()) e.builders.push_back(u.blueprint);
  };
  for (const moho::UnitView& u : e.views) {
    if (u.blueprint.empty() || u.dead) continue;
    if (e.asked.insert(u.blueprint).second) ask(u);
    else if (!u.beingBuilt && e.askedFinished.insert(u.blueprint).second) ask(u);
  }
  if (!e.builders.empty() && sim.tick() % 10 == 0) {  // (one that builds, again, by a unit of it there now)
    const std::string kind = e.builders[e.nextBuilder++ % e.builders.size()];
    for (const moho::UnitView& u : e.views)
      if (u.blueprint == kind && !u.dead && !u.beingBuilt) {
        ask(u);
        break;
      }
  }
  if (HitchLog::on && asked) {  // (its cost on the simulation's thread, in the hitch log: elsewhere)
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (ms > 1) HitchLog::Add("what the armies may build asked: " + std::to_string(asked) + " kinds, " + std::to_string(found.size()) + " new", ms);
  }
  if (found.empty()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  buildable_.insert(buildable_.end(), found.begin(), found.end());
}

void SimFrames::TakeBuildable(std::vector<std::string>* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  out->swap(buildable_);
}

void SimFrames::TakeLooks(std::vector<BlueprintLook>* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  out->swap(looks_);
}

// Copies what the renderer needs of the beat just computed.
void SimFrames::Beat(const moho::Sim& sim) {
  Scratch& e = *scratch_;
  moho::UnitViews(sim, &e.views);
  if (watchBuildable_.load()) AskBuildable(sim);  // [spikes]
  moho::UnitPoses(sim, &e.poses);
  moho::HiddenBones(sim, &e.hidden);
  moho::ProjectileViews(sim, &e.projectiles);
  moho::BeamViews(sim, &e.beams);
  moho::EffectEvents(sim, &e.effects);
  std::vector<FrameEffectEvent> events;
  events.reserve(e.effects.size());
  const int focusNow = focus_.load();
  for (moho::EffectEvent& v : e.effects) {
    FrameEffectEvent f;
    if (focusNow > 0 && v.kind == moho::EffectEvent::Create) f.seen = (moho::ReconAt(sim, focusNow, v.position) & moho::kReconSeenNow) != 0;
    // (a mark on the ground laid for the army the picture is for is its own: shown where it does not see,
    // as the campaign's objective areas are, made for army 1 anywhere on the map)
    if (focusNow > 0 && v.army == focusNow && (v.name == "CreateDecal" || v.name == "CreateSplat")) f.seen = true;
    f.kind = v.kind == moho::EffectEvent::Create ? FrameEffectEvent::Create
             : v.kind == moho::EffectEvent::Call ? FrameEffectEvent::Call : FrameEffectEvent::Destroy;
    f.tick = sim.tick();
    f.id = v.id;
    f.name = std::move(v.name);
    f.blueprint = std::move(v.blueprint);
    f.army = v.army;
    f.entity = v.entity;
    f.entity2 = v.entity2;
    f.bone = v.bone;
    f.bone2 = v.bone2;
    std::memcpy(f.position, v.position, sizeof f.position);
    f.hasPosition2 = v.hasPosition2;
    f.hasOrientation = v.hasOrientation;  // [fxturn]
    std::memcpy(f.orientation, v.orientation, sizeof f.orientation);
    std::memcpy(f.position2, v.position2, sizeof f.position2);
    f.numbers = std::move(v.numbers);
    f.text = std::move(v.text);
    f.text2 = std::move(v.text2);
    // [hitown] on a shell listed last beat (its hit: it is gone from this beat's list, sim_view.cpp ProjectileViews)
    if (f.kind == FrameEffectEvent::Create && f.entity != 0xffffffffu)
      if (auto shell = shellBy_.find(f.entity); shell != shellBy_.end()) {
        f.shot = shell->second.blueprint;
        f.shotBy = shell->second.launcher;
      }
    events.push_back(std::move(f));
  }
  // hits, impacts and health changes (render REQUESTS 36), when the simulation keeps them
  FrameCombat combat;
  auto seenAt = [&](const float position[3]) {
    return focusNow <= 0 || (moho::ReconAt(sim, focusNow, position) & moho::kReconSeenNow) != 0;
  };
  if (sim.collectHits)
    for (moho::HitEvent& v : sim.TakeHits()) {
      FrameHit h;
      h.tick = sim.tick();
      h.target = v.target;
      h.targetKind = v.targetKind;
      h.shield = v.shield;
      h.shieldId = v.shieldId;
      h.instigator = v.instigator;
      h.army = v.army;
      h.weapon = std::move(v.weapon);
      h.projectile = std::move(v.projectile);
      h.beam = v.beam;
      h.damageType = std::move(v.damageType);
      h.amount = v.amount;
      std::memcpy(h.position, v.position, sizeof h.position);
      h.radius = v.radius;
      std::memcpy(h.direction, v.direction, sizeof h.direction);
      h.killing = v.killing;  // [debrisstyle]
      h.overkill = v.overkill;
      h.seen = seenAt(v.position);
      combat.hits.push_back(std::move(h));
    }
  if (sim.collectImpacts)
    for (moho::ImpactEvent& v : sim.TakeImpacts()) {
      FrameImpact m;
      m.kind = v.kind == moho::ImpactEvent::Beam ? FrameImpact::Beam : v.kind == moho::ImpactEvent::Crash ? FrameImpact::Crash : FrameImpact::Projectile;
      m.tick = sim.tick();
      m.type = std::move(v.type);
      m.source = v.source;
      m.army = v.army;
      m.projectile = std::move(v.projectile);
      m.weapon = std::move(v.weapon);
      m.entity = v.entity;
      std::memcpy(m.position, v.position, sizeof m.position);
      std::memcpy(m.direction, v.direction, sizeof m.direction);
      m.speed = v.speed;
      m.seen = seenAt(v.position);
      combat.impacts.push_back(std::move(m));
    }
  if (sim.collectHealth)
    for (const moho::HealthEvent& v : sim.TakeHealth()) {
      FrameHealth h;
      h.tick = sim.tick();
      h.entity = v.entity;
      h.kind = v.kind;
      h.fraction = v.fraction;
      h.before = v.before;
      combat.health.push_back(h);
    }
  e.poseOf.clear();
  for (uint32_t i = 0; i < e.poses.size(); ++i) e.poseOf.emplace(e.poses[i].id, i);
  e.hiddenOf.clear();
  for (uint32_t i = 0; i < e.hidden.size(); ++i) e.hiddenOf.emplace(e.hidden[i].id, i);
  Beat_ beat;
  beat.tick = sim.tick();
  beat.units.reserve(e.views.size());
  std::vector<std::string> fresh;
  auto nameOf = [&](const std::string& blueprint) {
    auto it = e.nameIndex.find(blueprint);
    if (it == e.nameIndex.end()) {
      it = e.nameIndex.emplace(blueprint, static_cast<uint32_t>(e.nameIndex.size() + 1)).first;
      fresh.push_back(blueprint);
    }
    return it->second;
  };
  const int focus = focus_.load();
  // what the focus army sees over the map, every beat (and once more, empty, when there is no such army any more)
  {
    int cells;
    bool wasOn;
    float mapWidth, mapHeight;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      cells = sightCells_;
      wasOn = sightWasOn_;
      mapWidth = sightWidth_;
      mapHeight = sightHeight_;
    }
    if (focus > 0 && cells > 0 && mapWidth > 0 && mapHeight > 0) {
      // [fogwar] The fog of war as the original draws it (the engine's reading of the exe, docs/engine-answers.md, render
      // 2026-11-03; sim_view.h VisionCasters): NOT from the intel grids but from one vision circle per entity, which the
      // user side keeps (VisionDB, drawn by vision.fx's CastVision): a unit's at its place with the radius of its Vision
      // word (UnitView::intel[0] & 0x7fffffff; the enabled bit is not read for a unit, UserUnit::Tick 0x8c0bd8), a dead
      // one none; every other entity's the same where its enabled bit is set (UserEntity::UpdateEntityData 0x8b9450:
      // FAF's VizMarkers, a scout's or a unit's death vision); a circle clears the fog only when the focus army's ally
      // set holds the entity's army (the army itself and its allies). Radar, sonar and omni play no part: ground under
      // radar or omni alone stays fogged (Chris's big test, 2026-11-01: "omni seems to reveal map").
      // Each cell keeps how much of it the circles clear, from its centre's distance to each circle's rim, over a soft
      // band one and a half cells wide (the original's fog has a soft edge; a cell's yes or no drew a staircase on the
      // ground): seen now where the centre lies inside a circle.
      // ([sightoff] the engine, 2026-11-04: every ms on the simulation's thread is beat time in the late game. Here only the
      // circles are listed, and the five places asked whether the game has no fog; the grid is laid from them on the
      // render thread, in TakeSight)
      std::vector<int> stance;  // (how the focus army stands to each army: 2 ally)
      {
        const std::vector<moho::ArmyView> armies = moho::ArmyViews(sim);
        if (static_cast<size_t>(focus) <= armies.size()) stance = armies[static_cast<size_t>(focus - 1)].alliance;
      }
      auto ours = [&](int army) {
        return army > 0 && (army == focus || (static_cast<size_t>(army - 1) < stance.size() && stance[static_cast<size_t>(army - 1)] == 2));
      };
      std::vector<float>& circles = e.share;  // (x, z, radius each)
      circles.clear();
      for (const moho::UnitView& v : e.views)
        if (!v.dead && ours(v.army) && (v.intel[0] & 0x7fffffffu) > 0)
          circles.insert(circles.end(), {v.position[0], v.position[2], static_cast<float>(v.intel[0] & 0x7fffffffu)});
      moho::VisionCasters(sim, &e.casters);
      for (const moho::VisionCasterView& c : e.casters)
        if (c.enabled && ours(c.army) && c.radius > 0) circles.insert(circles.end(), {c.position[0], c.position[2], c.radius});
      // (a game without fog of war, the lobby's FogOfWar "none": the simulation's recon says seen now everywhere, and the
      // original draws no fog. Told by asking it of the map's four corners and its middle: all seen there, where no
      // circle covers them, is no army's sight)
      bool noFog = true;
      {
        const float cellW = mapWidth / static_cast<float>(cells), cellH = mapHeight / static_cast<float>(cells);
        for (int k = 0; k < 5 && noFog; ++k) {
          const int cx = k == 4 ? cells / 2 : (k & 1) * (cells - 1), cz = k == 4 ? cells / 2 : (k >> 1) * (cells - 1);
          const float at[3] = {(static_cast<float>(cx) + 0.5f) * cellW, 0, (static_cast<float>(cz) + 0.5f) * cellH};
          bool covered = false;
          for (size_t i = 0; i + 2 < circles.size() && !covered; i += 3) {
            const float dx = at[0] - circles[i], dz = at[2] - circles[i + 1];
            covered = dx * dx + dz * dz < circles[i + 2] * circles[i + 2];
          }
          noFog = !covered && (moho::ReconAt(sim, focus, at) & moho::kReconSeenNow) != 0;
        }
      }
      // [seenkept] what the game has kept of the ground ever seen: asked when the army is a new one (the first beat after a start or
      // a load too), then every 30th beat, for the beats no picture was drawn of and for an ally won meanwhile. In a game
      // without the option it answers at once with nothing.
      std::vector<uint8_t> given;
      if (groundAskedOf_ != focus || sim.tick() - groundAskedAt_ >= 30) {
        groundAskedOf_ = focus;
        groundAskedAt_ = sim.tick();
        moho::GroundSeen(sim, focus, cells, cells, &given);
      }
      std::lock_guard<std::mutex> lock(mutex_);
      if (!given.empty()) {
        sightGiven_.swap(given);
        sightGivenOf_ = focus;
      }
      sightCircles_.swap(circles);
      sightNoFog_ = noFog;
      sightFocus_ = focus;
      sightJobNew_ = sightWasOn_ = true;
    } else if (focus <= 0 && wasOn) {
      std::lock_guard<std::mutex> lock(mutex_);
      sight_.clear();
      sightNew_ = true;
      sightJobNew_ = false;  // [sightoff]
      sightWasOn_ = false;
    }
  }
  // [iconrules] (what a unit hangs on; the views are in the order of the ids)
  const auto byId = [&](uint32_t id) -> const moho::UnitView* {
    const auto it = std::lower_bound(e.views.begin(), e.views.end(), id, [](const moho::UnitView& v, uint32_t i) { return v.id < i; });
    return it != e.views.end() && it->id == id ? &*it : nullptr;
  };
  for (const moho::UnitView& v : e.views) {
    FrameUnit u;
    u.id = v.id;
    if (focus > 0) u.recon = static_cast<uint8_t>(moho::ReconOf(sim, focus, v.id) & 0x7f);
    u.blueprint = nameOf(v.blueprint);
    if (!v.mesh.empty()) u.mesh = nameOf(v.mesh);
    std::memcpy(u.position, v.position, sizeof u.position);
    std::memcpy(u.orientation, v.orientation, sizeof u.orientation);
    u.health = v.health;
    u.maxHealth = v.maxHealth;
    u.fractionComplete = v.fractionComplete;
    u.dead = v.dead;
    u.layer = static_cast<uint32_t>(v.layer);  // (the same bits: a dying aircraft's or ship's debris, a submerged hull's wear)
    u.beingBuilt = v.beingBuilt;
    if (v.attached && v.parent != 0xffffffffu) {  // [iconrules]
      u.hangs = true;
      if (const moho::UnitView* on = byId(v.parent)) u.hangsOn = nameOf(on->blueprint);
    }
    u.workProgress = v.workProgress;
    if (v.workProgress > 0 && v.workProgress < 1) u.atWork = AtWork(sim, v);  // [silobar]
    u.paused = v.paused;
    u.toggleCaps = v.toggleCaps, u.scriptBits = v.scriptBits;  // [pausemark]
    // [stealthlook] [plainveil] A switch counts only for a unit that has that kind of intel: the game's own unit script (without
    // FAF) switches every kind on for every unit, EnableUnitIntel(nil) as it is finished, and the words' bit 31 says no more than
    // that, so every unit and building wore the stealth veil (issue 15). The simulation's own answer, as IsIntelEnabled gives it.
    const moho::Entity* const of = sim.FindEntityById(v.id);
    if (const moho::EntityIntel* const has = of ? of->intel.get() : nullptr) {
      const auto on = [has](int kind) { return has->has[kind] && has->on[kind]; };
      u.intelOn = static_cast<uint8_t>((on(12) ? 1 : 0) | (on(13) ? 2 : 0) | (on(11) ? 4 : 0));
      u.stealthField = has->h[6].exists && has->h[6].enabled ? static_cast<float>(has->h[6].radius) : 0.0f;
    }
    if (of && of->kind == moho::Entity::Kind::Unit) {  // [charge]
      u.fuelRatio = static_cast<const moho::Unit*>(of)->fuelRatio;  // [fuelbar]
      u.stunned = static_cast<const moho::Unit*>(of)->stunned > 0;  // [stunmark]
      const std::vector<moho::UnitWeapon*>& guns = static_cast<const moho::Unit*>(of)->weapons;
      const moho::UnitWeapon* const gun = guns.empty() ? nullptr : guns[0];
      if (gun && gun->bp && gun->fireClock > 0) {
        const float rate = gun->ovRateOfFire >= 0 ? gun->ovRateOfFire : gun->bp->rateOfFire;
        // (0 at the shot's beat, 1 at the last beat before the next: one that keeps firing is full once each time)
        const float beats = rate > 0 ? std::nearbyint(10 / rate) : 0;
        if (beats > 1) u.charge = std::clamp((beats - static_cast<float>(gun->fireClock)) / (beats - 1), 0.0f, 1.0f);
      }
    }
    u.hasShield = v.hasShield;
    u.shieldRatio = v.shieldRatio;
    std::memcpy(u.scrollPrev, v.scrollPrev, sizeof u.scrollPrev);
    std::memcpy(u.scroll, v.scroll, sizeof u.scroll);
    auto posed = e.poseOf.find(v.id);
    auto hides = e.hiddenOf.find(v.id);
    if (posed != e.poseOf.end() || hides != e.hiddenOf.end()) {
      // its bones that are away from rest, and those its script has hidden (a commander's
      // upgrades not bought yet, a factory's folded arms): one list in rising bone order, a
      // hidden bone said once, as hidden
      u.firstBone = static_cast<uint32_t>(beat.bones.size());
      static const std::vector<moho::BonePose> noneMoved;
      static const std::vector<int> noneHidden;
      const std::vector<moho::BonePose>& moved = posed != e.poseOf.end() ? e.poses[posed->second].bones : noneMoved;
      const std::vector<int>& hidden = hides != e.hiddenOf.end() ? e.hidden[hides->second].bones : noneHidden;
      size_t im = 0, ih = 0;
      for (;;) {
        while (im < moved.size() && moved[im].bone < 0) ++im;
        while (ih < hidden.size() && hidden[ih] < 0) ++ih;
        const bool haveMoved = im < moved.size(), haveHidden = ih < hidden.size();
        if (!haveMoved && !haveHidden) break;
        FrameBone f;
        if (haveHidden && (!haveMoved || hidden[ih] <= moved[im].bone)) {
          f.bone = static_cast<uint32_t>(hidden[ih]);
          f.hidden = true;
          if (haveMoved && moved[im].bone == hidden[ih]) ++im;
          ++ih;
        } else {
          const moho::BonePose& b = moved[im++];
          f.bone = static_cast<uint32_t>(b.bone);
          std::memcpy(f.position, b.position, sizeof f.position);
          std::memcpy(f.orientation, b.orientation, sizeof f.orientation);
        }
        beat.bones.push_back(f);
      }
      u.boneCount = static_cast<uint32_t>(beat.bones.size()) - u.firstBone;
    }
    beat.units.push_back(u);
  }
  // [underlay] (Unit:SetStrategicUnderlay: a campaign's objectives; both lists in the order of the ids)
  std::vector<std::pair<uint32_t, std::string>> underlays;
  moho::UnitUnderlays(sim, &underlays);
  for (const auto& [id, picture] : underlays) {
    const auto it = std::lower_bound(beat.units.begin(), beat.units.end(), id, [](const FrameUnit& u, uint32_t i) { return u.id < i; });
    if (it != beat.units.end() && it->id == id) it->underlay = nameOf(picture);
  }
  // [fakeblip] A jammer's false blips as the army holds them: a unit known by radar alone, with nothing but its place and its kind;
  // one the army has seen through is not shown (0x85bb15). Their ids come after every unit's.
  if (focus > 0) {
    std::vector<moho::FakeBlipView> fakes;
    moho::FakeBlipViews(sim, focus, &fakes);
    std::sort(fakes.begin(), fakes.end(), [](const moho::FakeBlipView& a, const moho::FakeBlipView& b) { return a.id < b.id; });
    for (const moho::FakeBlipView& v : fakes) {
      if ((v.recon & moho::kReconKnownFake) != 0 || (v.recon & 7) == 0) continue;
      FrameUnit u;
      u.id = v.id;
      u.recon = static_cast<uint8_t>(v.recon & 7);
      u.blueprint = nameOf(v.blueprint);
      std::memcpy(u.position, v.position, sizeof u.position);
      std::memcpy(u.orientation, v.orientation, sizeof u.orientation);
      u.layer = static_cast<uint32_t>(v.layer);
      beat.units.push_back(u);
    }
  }
  // Whom a script has hidden a thing from (SetVizToFocusPlayer / Allies / Enemies / Neutrals, 2 = 'Never'):
  // is a thing of `army` (from 1; 0: none) hidden from the army the picture is for? With no such army
  // it is as its own army sees it.
  std::vector<int> towards;  // how the picture's army stands to each army: 0 enemy, 1 neutral, 2 ally
  if (focus > 0) {
    const std::vector<moho::ArmyView> armies = moho::ArmyViews(sim);
    if (static_cast<size_t>(focus) <= armies.size()) towards = armies[static_cast<size_t>(focus - 1)].alliance;
  }
  auto never = [&](int army, uint8_t own, uint8_t allies, uint8_t enemies, uint8_t neutrals) {
    if (focus <= 0 || army <= 0 || army == focus) return own == 2;
    const int stance = static_cast<size_t>(army - 1) < towards.size() ? towards[static_cast<size_t>(army - 1)] : 0;
    return (stance == 2 ? allies : stance == 1 ? neutrals : enemies) == 2;
  };
  // (and 'Always': seen whatever the army knows, as an objective's arrow over a unit in the fog of war)
  auto always = [&](int army, uint8_t own, uint8_t allies, uint8_t enemies, uint8_t neutrals) {
    if (focus <= 0 || army <= 0 || army == focus) return own == 1;
    const int stance = static_cast<size_t>(army - 1) < towards.size() ? towards[static_cast<size_t>(army - 1)] : 0;
    return (stance == 2 ? allies : stance == 1 ? neutrals : enemies) == 1;
  };
  beat.projectiles.reserve(e.projectiles.size());
  // [byunit] who fired the shells new this beat (read once, then kept by the shell's id; the simulation keeps a shell's
  // launcher allocated until it ends, sim/damage.cpp, and gives a shell a shell threw the first one's launcher)
  std::unordered_map<uint32_t, const moho::Entity*> firedBy;
  for (const moho::Projectile* s : sim.projectiles)
    if (!s->destroyQueued && !shellBy_.count(s->id)) firedBy.emplace(s->id, s->launcher);
  for (const moho::ProjectileView& v : e.projectiles) {
    FrameProjectile p;
    p.id = v.id;
    p.blueprint = v.blueprint.empty() ? 0 : nameOf(v.blueprint);
    p.army = v.army > 0 ? static_cast<uint32_t>(v.army - 1) : 0xff;
    if (focus > 0) p.seen = (moho::ReconOf(sim, focus, v.id) & moho::kReconSeenNow) != 0;  // (a projectile: its place's answer)
    // (a shell its script hides: FAF's ShieldCollider, a box ten across hung on a crashing plane so that
    // the plane can hit a shield, hidden from everybody; drawn, it was a black square at shields under fire)
    if (never(v.army, v.vizFocus, v.vizAllies, v.vizEnemies, v.vizNeutrals)) p.seen = false, p.hidden = true;
    std::memcpy(p.position, v.position, sizeof p.position);
    std::memcpy(p.orientation, v.orientation, sizeof p.orientation);
    std::memcpy(p.velocity, v.velocity, sizeof p.velocity);
    std::memcpy(p.previous, v.previous, sizeof p.previous);  // [shellstart]
    p.hasPrevious = v.stepped;
    // its age: since it was first seen here
    auto since = shellSince_.find(v.id);
    const uint32_t first = since != shellSince_.end() ? since->second : sim.tick();
    shellSinceNext_[v.id] = first;
    p.age = static_cast<float>(sim.tick() - first) * 0.1f;
    if (since == shellSince_.end() && getenv("MOHO64_DEBUG_SHELLSTART")) {  // (checks: where a shell is when it is first listed)
      const auto f = firedBy.find(v.id);
      const float speed = std::sqrt(v.velocity[0] * v.velocity[0] + v.velocity[1] * v.velocity[1] + v.velocity[2] * v.velocity[2]);
      if (f != firedBy.end() && f->second) {
        const float dx = v.position[0] - f->second->position.x, dy = v.position[1] - f->second->position.y, dz = v.position[2] - f->second->position.z;
        printf("render: shell start: beat %u: %s first listed %.2f from its launcher's place (%.2f level), speed %.1f (%.2f a beat)\n", sim.tick(), v.blueprint.c_str(), std::sqrt(dx * dx + dy * dy + dz * dz), std::sqrt(dx * dx + dz * dz), speed, speed * 0.1f);
      }
    }
    {  // [byunit]
      uint32_t by = 0;
      if (auto known = shellBy_.find(v.id); known != shellBy_.end()) by = known->second.launcher;
      else if (auto f = firedBy.find(v.id); f != firedBy.end() && f->second && f->second->kind == moho::Entity::Kind::Unit && f->second->blueprint)
        by = nameOf(f->second->blueprint->id);
      shellByNext_[v.id] = {by, p.blueprint};
      p.launcher = by;
    }
    // its size: the simulation's own account of it
    p.sized = true;
    p.stopped = v.stopped;
    for (int k = 0; k < 3; ++k) {
      p.size[k] = v.size[k];
      p.growth[k] = v.scaleVelocity[k];
    }
    beat.projectiles.push_back(p);
  }
  shellSince_.swap(shellSinceNext_);  // (only those there this beat are kept)
  shellSinceNext_.clear();
  shellBy_.swap(shellByNext_);
  shellByNext_.clear();
  // what scripts made that has a mesh: shields' bubbles and the like
  moho::EntityViews(sim, &e.entities);
  beat.entities.reserve(e.entities.size());
  for (const moho::EntityView& v : e.entities) {
    if (v.mesh.empty()) continue;
    FrameEntity f;
    f.id = v.id;
    f.mesh = nameOf(v.mesh);
    f.army = v.army > 0 ? static_cast<uint32_t>(v.army - 1) : 0xff;
    std::memcpy(f.position, v.position, sizeof f.position);
    std::memcpy(f.orientation, v.orientation, sizeof f.orientation);
    for (int k = 0; k < 3; ++k) f.scale[k] = v.scale[k] * v.drawScale;
    f.shield = v.shield;
    // (for the army the picture is for: where it sees. The script's own say on who sees it,
    // SetVizTo..., is 'Intel' for whoever is not its owner's side, which comes to the same; 'Never' is kept)
    if (focus > 0)
      f.seen = always(v.army, v.vizFocus, v.vizAllies, v.vizEnemies, v.vizNeutrals) ||
               ((moho::ReconOf(sim, focus, v.id) & moho::kReconSeenNow) != 0 && !never(v.army, v.vizFocus, v.vizAllies, v.vizEnemies, v.vizNeutrals));
    beat.entities.push_back(f);
  }
  // [movedhost] and those without one that have moved since they were first seen: only their places
  size_t hosts = 0;
  for (const moho::Entity* const h : sim.scriptEntities) {
    if (h->destroyQueued || !h->mesh.empty()) continue;
    ++hosts;
    const float at[3] = {h->position.x, h->position.y, h->position.z};
    const auto [known, fresh] = hosts_.try_emplace(h->id);
    Host& host = known->second;
    if (fresh) std::memcpy(host.first, at, sizeof host.first);
    host.seen = beat.tick;
    host.moved = host.moved || std::memcmp(host.first, at, sizeof host.first) != 0;
    if (!host.moved) continue;
    FramePlace p;
    p.id = h->id;
    std::memcpy(p.position, at, sizeof p.position);
    p.orientation[0] = h->orientation.x;
    p.orientation[1] = h->orientation.y;
    p.orientation[2] = h->orientation.z;
    p.orientation[3] = h->orientation.w;
    p.rides = h->attachParent != 0;
    beat.places.push_back(p);
  }
  std::sort(beat.places.begin(), beat.places.end(), [](const FramePlace& x, const FramePlace& y) { return x.id < y.id; });
  if (hosts_.size() > hosts) std::erase_if(hosts_, [&](const auto& kept) { return kept.second.seen != beat.tick; });
  // how the scenery changed (the engine's list is emptied by taking it, which is why the simulation is not const here)
  moho::PropEvents(const_cast<moho::Sim&>(sim), &e.props);
  if (!e.heldProps.empty()) {  // [session] (taken before the first beat: ahead of this beat's own)
    e.props.insert(e.props.begin(), std::make_move_iterator(e.heldProps.begin()), std::make_move_iterator(e.heldProps.end()));
    e.heldProps.clear();
  }
  // [wrecksseen] which armies have seen each wreck, as the engine keeps it (moho::PropsSeen, render REQUESTS 77; empty
  // while Sim::collectPropsSeen is not set, and without fog of war): every wreck has an entry in the beat of its
  // making, with the armies that see it then (none: 0), and one more each beat its set grows, with its whole set. A
  // prop made with no entry is no wreck: seen by everyone, as FramePropEvent::seenBy is at first.
  std::vector<moho::PropSeenView> seenList;
  moho::PropsSeen(const_cast<moho::Sim&>(sim), &seenList);
  std::unordered_map<uint32_t, uint32_t> seenOf;
  seenOf.reserve(seenList.size());
  for (const moho::PropSeenView& v : seenList) seenOf[v.id] = v.armies;
  const bool wrecksTold = getenv("MOHO64_DEBUG_WRECKS") != nullptr;  // (checks)
  // [wreckpose] the poses TryCopyPose handed out in this beat (a unit's wreck, made in this beat: the pose its unit died
  // in; empty while Sim::collectCopiedPoses is not set), each to go with its prop's making below
  std::vector<moho::CopiedPose> copied;
  moho::CopiedPoses(const_cast<moho::Sim&>(sim), &copied);
  std::unordered_map<uint32_t, size_t> copiedOf;
  for (size_t i = 0; i < copied.size(); ++i) copiedOf[copied[i].entityId] = i;  // (the last one given, should there be two)
  auto givePose = [](FramePropEvent* f, const moho::CopiedPose& c) {
    f->posed = true;
    f->poseOwnPlace = c.withUnitTransform;
    std::memcpy(f->posePosition, c.position, sizeof f->posePosition);
    std::memcpy(f->poseOrientation, c.orientation, sizeof f->poseOrientation);
    f->pose.clear();
    f->pose.reserve(c.bones.size());
    for (const moho::BonePose& b : c.bones) {
      if (b.bone < 0) continue;
      FrameBone bone;
      bone.bone = static_cast<uint32_t>(b.bone);
      std::memcpy(bone.position, b.position, sizeof bone.position);
      std::memcpy(bone.orientation, b.orientation, sizeof bone.orientation);
      f->pose.push_back(bone);
    }
    std::sort(f->pose.begin(), f->pose.end(), [](const FrameBone& a, const FrameBone& b) { return a.bone < b.bone; });
  };
  std::vector<FramePropEvent> propEvents;
  propEvents.reserve(e.props.size() + seenList.size());
  for (moho::PropEvent& v : e.props) {
    FramePropEvent f;
    f.kind = v.kind == moho::PropEvent::Create ? FramePropEvent::Create : v.kind == moho::PropEvent::Change ? FramePropEvent::Change : FramePropEvent::Destroy;
    f.tick = sim.tick();
    f.id = v.id;
    f.mapIndex = v.mapIndex;
    f.blueprint = std::move(v.blueprint);
    f.mesh = std::move(v.mesh);
    std::memcpy(f.position, v.position, sizeof f.position);
    std::memcpy(f.orientation, v.orientation, sizeof f.orientation);
    for (int k = 0; k < 3; ++k) f.scale[k] = v.scale[k] * v.drawScale;
    // [wrecksseen] (a wreck's making: who sees it in this beat)
    if (f.mapIndex < 0 && f.kind == FramePropEvent::Create) {
      if (auto seen = seenOf.find(f.id); seen != seenOf.end()) {
        f.seenBy = seen->second;
        seenOf.erase(seen);
        if (wrecksTold) printf("render: wrecks: beat %u: %u made at %.0f, %.0f (%s), seen by armies %#x\n", sim.tick(), f.id, f.position[0], f.position[2], f.blueprint.c_str(), f.seenBy);
      }
    }
    // [wreckpose] (made in this beat and given its pose in it)
    if (f.mapIndex < 0 && f.kind == FramePropEvent::Create) {
      if (auto given = copiedOf.find(f.id); given != copiedOf.end()) {
        givePose(&f, copied[given->second]);
        if (wrecksTold) {
          const float dx = f.posePosition[0] - f.position[0], dy = f.posePosition[1] - f.position[1], dz = f.posePosition[2] - f.position[2];
          float dot = 0;
          for (int k = 0; k < 4; ++k) dot += f.poseOrientation[k] * f.orientation[k];
          printf("render: wrecks: beat %u: %u at %.0f, %.0f keeps its unit %u's pose, %zu bones away from rest%s (%.2f from the prop's own place, turned %.1f degrees from it)\n",
                 sim.tick(), f.id, f.position[0], f.position[2], copied[given->second].unitId, f.pose.size(), f.poseOwnPlace ? ", at the unit's place" : "", std::sqrt(dx * dx + dy * dy + dz * dz),
                 2 * std::acos(std::min(1.0f, std::fabs(dot))) * 57.29578f);
        }
        copiedOf.erase(given);
      }
    }
    propEvents.push_back(std::move(f));
  }
  // [wreckpose] (a pose given to something made in an earlier beat, or whose making is not in this beat's list: told on
  // its own, by its numbers: the same list in every run)
  if (!copiedOf.empty()) {
    const size_t before = propEvents.size();
    for (const auto& [id, at] : copiedOf) {
      FramePropEvent posed;
      posed.kind = FramePropEvent::Pose;
      posed.tick = sim.tick();
      posed.id = id;
      givePose(&posed, copied[at]);
      propEvents.push_back(std::move(posed));
    }
    std::sort(propEvents.begin() + static_cast<std::ptrdiff_t>(before), propEvents.end(),
              [](const FramePropEvent& a, const FramePropEvent& b) { return a.id < b.id; });
  }
  // [wrecksseen] the wrecks made earlier that more armies have seen in this beat (by their numbers: the same list in
  // every run)
  if (!seenOf.empty()) {
    const size_t before = propEvents.size();
    for (const auto& [id, armies] : seenOf) {
      FramePropEvent seen;
      seen.kind = FramePropEvent::Seen;
      seen.tick = sim.tick();
      seen.id = id;
      seen.seenBy = armies;
      if (wrecksTold) printf("render: wrecks: beat %u: %u now seen by armies %#x\n", sim.tick(), id, armies);
      propEvents.push_back(std::move(seen));
    }
    std::sort(propEvents.begin() + static_cast<std::ptrdiff_t>(before), propEvents.end(),
              [](const FramePropEvent& a, const FramePropEvent& b) { return a.id < b.id; });
  }
  beat.beams.reserve(e.beams.size());
  for (const moho::BeamView& v : e.beams) {
    FrameBeam b;
    b.id = v.id;
    b.army = v.army > 0 ? static_cast<uint32_t>(v.army - 1) : 0xff;
    std::memcpy(b.start, v.start, sizeof b.start);
    std::memcpy(b.end, v.end, sizeof b.end);
    // [fogbeam] seen while its unit is (Monkeylord's laser, a Colossus's beam: drawn in the fog with their units hidden)
    if (focus > 0)
      b.seen = v.unit != 0xffffffffu && v.unit != 0 ? (moho::ReconOf(sim, focus, v.unit) & moho::kReconSeenNow) != 0
                                                    : (moho::ReconAt(sim, focus, v.start) & moho::kReconSeenNow) != 0;
    beat.beams.push_back(b);
  }
  // how the simulation changed the ground since the last beat (FlattenMapRect under a structure):
  // each rectangle's heights as they are now
  std::vector<FrameGroundChange> ground;
  if (const moho::TerrainMap* map = sim.map()) {
    const std::vector<moho::TerrainMap::HeightChange>& changes = map->heightChanges();
    if (groundSeen_ > changes.size()) groundSeen_ = 0;  // (another game's map)
    for (; groundSeen_ < changes.size(); ++groundSeen_) {
      const moho::TerrainMap::HeightChange& c = changes[groundSeen_];
      if (c.x0 > c.x1 || c.z0 > c.z1) continue;
      FrameGroundChange g;
      g.x0 = c.x0, g.z0 = c.z0, g.x1 = c.x1, g.z1 = c.z1;
      g.heights.reserve(static_cast<size_t>(c.x1 - c.x0 + 1) * static_cast<size_t>(c.z1 - c.z0 + 1));
      for (int z = c.z0; z <= c.z1; ++z)
        for (int x = c.x0; x <= c.x1; ++x) g.heights.push_back(map->HeightAt(x, z));
      ground.push_back(std::move(g));
    }
  }
  std::lock_guard<std::mutex> lock(mutex_);
  for (std::string& n : fresh) names_.push_back(std::move(n));
  for (FrameEffectEvent& f : events) effectEvents_.push_back(std::move(f));
  for (FrameGroundChange& g : ground) groundChanges_.push_back(std::move(g));
  combatKept_[0] = sim.collectHits;
  combatKept_[1] = sim.collectImpacts;
  combatKept_[2] = sim.collectHealth;
  {  // (a taker far behind loses the oldest hits and impacts; an entity's health changes not taken yet are one)
    auto keep = [](auto& list, auto& more) {
      for (auto& x : more) list.push_back(std::move(x));
      if (list.size() > kMostCombat) list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(list.size() - kMostCombat));
    };
    keep(combat_.hits, combat.hits);
    keep(combat_.impacts, combat.impacts);
    for (const FrameHealth& h : combat.health) {
      auto waiting = healthWaiting_.find(h.entity);
      if (waiting != healthWaiting_.end()) {
        FrameHealth& was = combat_.health[waiting->second];
        was.tick = h.tick;
        was.kind = h.kind;
        was.fraction = h.fraction;
        continue;
      }
      healthWaiting_.emplace(h.entity, combat_.health.size());
      combat_.health.push_back(h);
    }
  }
  // (a change of a prop that has one waiting, not yet taken, takes its place: a fallen tree sinks a
  // little every beat, and whoever draws only now and then needs where it is, not where it was)
  // [propqueue] ... its place in what is told, not in the list: the newer change goes to the list's end and the one
  // waiting is dropped (TakePropEvents leaves it out), so that the list stays in the order of the beats. Written over
  // the waiting one where that stood, a change of the newest beat stood among the events of an early one, and the
  // world, which takes the list in order up to the moment it shows, stopped there: after a long stretch without a
  // frame (a run ahead, a jump) the frame of the moment before the newest beat had less than half of the scenery's
  // changes (2821 of 5188 props made in the game at beat 1201 of a test game), until the clock passed that beat.
  for (FramePropEvent& f : propEvents) {
    if (f.kind == FramePropEvent::Change) {
      auto waiting = propWaiting_.find(f.id);
      if (waiting != propWaiting_.end() && waiting->second < propEvents_.size() && propEvents_[waiting->second].id == f.id &&
          propEvents_[waiting->second].kind == FramePropEvent::Change) {
        propEvents_[waiting->second].superseded = true;
        ++propSuperseded_;
      }
      propWaiting_[f.id] = propEvents_.size();
    } else if (f.kind != FramePropEvent::Seen && f.kind != FramePropEvent::Pose) {  // ([wrecksseen], [wreckpose] no change of the prop)
      propWaiting_.erase(f.id);
    }
    propEvents_.push_back(std::move(f));
  }
  // (nobody took the list for a long while, a game run ahead without a frame: the dropped ones leave it, so that it
  // grows with the props that changed and not with the beats)
  if (propSuperseded_ > 4096 && propSuperseded_ * 2 > propEvents_.size()) {
    propEvents_.erase(std::remove_if(propEvents_.begin(), propEvents_.end(), [](const FramePropEvent& e) { return e.superseded; }),
                      propEvents_.end());
    propSuperseded_ = 0;
    propWaiting_.clear();
    for (size_t i = 0; i < propEvents_.size(); ++i) {
      if (propEvents_[i].kind == FramePropEvent::Change) propWaiting_[propEvents_[i].id] = i;
      else if (propEvents_[i].kind != FramePropEvent::Seen && propEvents_[i].kind != FramePropEvent::Pose) propWaiting_.erase(propEvents_[i].id);
    }
  }
  // [hitblink] when each unit was last hit: its health less than a beat before (both lists in the order of the ids)
  if (!beats_.empty()) {
    const std::vector<FrameUnit>& before = beats_.back().units;
    size_t j = 0;
    for (FrameUnit& u : beat.units) {
      while (j < before.size() && before[j].id < u.id) ++j;
      if (j < before.size() && before[j].id == u.id && before[j].blueprint == u.blueprint)
        u.hitTick = u.health < before[j].health ? static_cast<uint32_t>(beat.tick) : before[j].hitTick;
    }
  }
  beats_.push_back(std::move(beat));
  while (beats_.size() > kBeatsKept) beats_.pop_front();
}

uint32_t SimFrames::FirstTick() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return beats_.empty() ? 0 : beats_.front().tick;
}

uint32_t SimFrames::LastTick() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return beats_.empty() ? 0 : beats_.back().tick;
}

bool SimFrames::UnitAt(double tick, uint32_t id, float position[3], float orientation[4]) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (beats_.empty()) return false;
  tick = std::clamp(tick, static_cast<double>(beats_.front().tick), static_cast<double>(beats_.back().tick));
  size_t i = 0;
  while (i + 1 < beats_.size() && static_cast<double>(beats_[i + 1].tick) <= tick) ++i;
  const Beat_& a = beats_[i];
  const Beat_* b = i + 1 < beats_.size() ? &beats_[i + 1] : nullptr;
  const float t = b ? static_cast<float>((tick - a.tick) / static_cast<double>(b->tick - a.tick)) : 0;
  // (a beat's units are in the order of their ids, as BlendUnits walks them)
  auto find = [id](const std::vector<FrameUnit>& units) -> const FrameUnit* {
    auto it = std::lower_bound(units.begin(), units.end(), id, [](const FrameUnit& u, uint32_t want) { return u.id < want; });
    return it != units.end() && it->id == id ? &*it : nullptr;
  };
  const FrameUnit* u = find(a.units);
  if (!u) return false;
  std::vector<FrameUnit> blended;
  const FrameUnit* v = b && t > 0 ? find(b->units) : nullptr;
  BlendUnits(u, 1, v, v ? 1 : 0, t, &blended, 0, b ? farStep * static_cast<float>(b->tick - a.tick) : 0);  // (the same blend as the frame's)
  std::memcpy(position, blended[0].position, sizeof blended[0].position);
  std::memcpy(orientation, blended[0].orientation, sizeof blended[0].orientation);
  return true;
}

bool SimFrames::FrameAt(double tick, Frame* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->units.clear();
  out->bones.clear();
  out->projectiles.clear();
  out->beams.clear();
  out->entities.clear();
  out->places.clear();
  out->blend = 0;
  for (size_t i = namesForFrames_.size(); i < names_.size(); ++i) namesForFrames_.push_back(names_[i]);
  out->blueprints = &namesForFrames_;
  if (beats_.empty()) return false;
  tick = std::clamp(tick, static_cast<double>(beats_.front().tick), static_cast<double>(beats_.back().tick));
  size_t i = 0;
  while (i + 1 < beats_.size() && static_cast<double>(beats_[i + 1].tick) <= tick) ++i;
  const Beat_& a = beats_[i];
  const Beat_* b = i + 1 < beats_.size() ? &beats_[i + 1] : nullptr;
  const float t = b ? static_cast<float>((tick - a.tick) / static_cast<double>(b->tick - a.tick)) : 0;
  out->tick = a.tick;
  // the bones of both beats, this beat's first: the units' spans for the next beat are moved behind them
  out->bones = a.bones;
  if (b) out->bones.insert(out->bones.end(), b->bones.begin(), b->bones.end());
  out->blend = t;
  BlendUnits(a.units.data(), a.units.size(), b ? b->units.data() : nullptr, b ? b->units.size() : 0, t, &out->units,
             static_cast<uint32_t>(a.bones.size()), b ? farStep * static_cast<float>(b->tick - a.tick) : 0);
  // projectiles: between this beat and the next (a beat is a tenth of a second)
  out->projectiles = a.projectiles;
  const float span = b ? 0.1f * static_cast<float>(b->tick - a.tick) : 0;  // seconds from this beat to the next
  const float ahead = t * span;
  // each of this beat's projectiles in the next beat, found once per pair of beats
  if (b && (shellPair_[0] != a.tick || shellPair_[1] != b->tick || shellNext_.size() != a.projectiles.size() ||
            shellPairCount_ != b->projectiles.size())) {
    std::unordered_map<uint32_t, int32_t> at;
    at.reserve(b->projectiles.size());
    for (size_t n = 0; n < b->projectiles.size(); ++n) at.emplace(b->projectiles[n].id, static_cast<int32_t>(n));
    shellNext_.assign(a.projectiles.size(), -1);
    for (size_t n = 0; n < a.projectiles.size(); ++n) {
      const auto found = at.find(a.projectiles[n].id);
      if (found != at.end()) shellNext_[n] = found->second;
    }
    shellPair_[0] = a.tick;
    shellPair_[1] = b->tick;
    shellPairCount_ = b->projectiles.size();
  }
  for (size_t n = 0; n < out->projectiles.size(); ++n) {
    FrameProjectile& p = out->projectiles[n];
    const FrameProjectile* next = nullptr;
    if (b && !p.stopped) {
      const int32_t at = shellNext_[n];
      if (at >= 0 && static_cast<size_t>(at) < b->projectiles.size() && b->projectiles[at].id == p.id) next = &b->projectiles[at];
    }
    if (shellStart && p.age <= 0 && !p.stopped) {
      // [shellstart] one new in this beat: the simulation makes a shell at its muzzle in the weapons' stage and moves it
      // one whole step in the same beat (the engine's answer of 2026-11-14: Sim::Tick's order, as the original's), so
      // the first place the picture gets is the muzzle and one step, 3 units for a tank's shell, and that is where it
      // first showed, as its muzzle's flash came (Chris's test of 2026-11-13: the Pillar's "projectile starts a tad far
      // from barrels"). Over this first beat it is drawn from where it was made (the engine's `previous`) to
      // where the next beat has it: it leaves the muzzle with the flash and is where the game has it from the next
      // beat on, its hit as before.
      float from[3], to[3];
      for (int k = 0; k < 3; ++k) {
        from[k] = p.hasPrevious ? p.previous[k] : p.position[k] - p.velocity[k] * 0.1f;
        to[k] = next ? next->position[k] : p.position[k] + p.velocity[k] * span;
        p.position[k] = from[k] + (to[k] - from[k]) * t;
      }
      if (next) {
        const Quat q = Nlerp({p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]},
                             {next->orientation[0], next->orientation[1], next->orientation[2], next->orientation[3]}, t);
        p.orientation[0] = q.x;
        p.orientation[1] = q.y;
        p.orientation[2] = q.z;
        p.orientation[3] = q.w;
      }
    } else if (next && next->stopped) {
      // [shellstop] one that hits within this beat (the next beat has it stopped where it hit) is moved toward its
      // hit, not on along its velocity past it (Chris's 2026-11-08 test: an ACU's bolt drawn up to two units past the
      // unit it hit, then snapping back)
      for (int k = 0; k < 3; ++k) p.position[k] += (next->position[k] - p.position[k]) * t;
    } else if (next && shellBlend) {
      // (shell curve) the next beat has it flying: the curve through both places that leaves with this beat's speed
      // and arrives with the next's, so that it is where the game has it at each beat and turns smoothly between
      // them. Only where both speeds fit the way it went (each between half and twice it, and along it): one a
      // script moves or sets down elsewhere goes straight.
      float way[3], out0[3], in1[3], way2 = 0, out2 = 0, in2 = 0, outAlong = 0, inAlong = 0;
      for (int k = 0; k < 3; ++k) {
        way[k] = next->position[k] - p.position[k];
        out0[k] = p.velocity[k] * span;
        in1[k] = next->velocity[k] * span;
        way2 += way[k] * way[k];
        out2 += out0[k] * out0[k];
        in2 += in1[k] * in1[k];
        outAlong += out0[k] * way[k];
        inAlong += in1[k] * way[k];
      }
      const bool curve = way2 > 1e-8f && out2 <= 4 * way2 && in2 <= 4 * way2 && out2 >= 0.25f * way2 && in2 >= 0.25f * way2 &&
                         outAlong > 0 && inAlong > 0;
      const float t2 = t * t, t3 = t2 * t;
      const float h1 = curve ? -2 * t3 + 3 * t2 : t, hOut = curve ? t3 - 2 * t2 + t : 0, hIn = curve ? t3 - t2 : 0;
      for (int k = 0; k < 3; ++k) p.position[k] += way[k] * h1 + out0[k] * hOut + in1[k] * hIn;
      const Quat q = Nlerp({p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]},
                           {next->orientation[0], next->orientation[1], next->orientation[2], next->orientation[3]}, t);
      p.orientation[0] = q.x;
      p.orientation[1] = q.y;
      p.orientation[2] = q.z;
      p.orientation[3] = q.w;
    } else if (!p.stopped) {
      // gone by the next beat (or no next beat): on along its velocity. (Not one that has hit: it stands where it hit
      // until its script ends it next beat; moved on with the speed it came with, it was drawn through what it hit,
      // a tank's shell up to two and a half units: Chris's "some go through the acu")
      for (int k = 0; k < 3; ++k) p.position[k] += p.velocity[k] * ahead;
    }
    for (int k = 0; k < 3; ++k) p.size[k] += p.growth[k] * ahead;
    p.age += ahead;
  }
  // (shell curve) a beam's ends go with what holds them: each toward where the next beat has it, unless that is far
  // (another target: the beam changes at the beat, as in the game). The lists of both beats are in the game's order,
  // so the next is looked for from where the last was found.
  out->beams = a.beams;
  if (b && shellBlend && !b->beams.empty()) {
    size_t from = 0;
    const size_t count = b->beams.size();
    for (FrameBeam& beam : out->beams)
      for (size_t tried = 0; tried < count; ++tried) {
        const size_t at = from + tried < count ? from + tried : from + tried - count;
        const FrameBeam& next = b->beams[at];
        if (next.id != beam.id) continue;
        from = at + 1 < count ? at + 1 : 0;
        for (float* end : {beam.start, beam.end}) {
          const float* to = end == beam.start ? next.start : next.end;
          const float d[3] = {to[0] - end[0], to[1] - end[1], to[2] - end[2]};
          if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 64) continue;
          for (int k = 0; k < 3; ++k) end[k] += d[k] * t;
        }
        break;
      }
  }
  // the scripts' entities: each moved toward where it is in the next beat, turned and sized with it
  out->entities = a.entities;
  if (b && !b->entities.empty()) {
    size_t from = 0;
    const size_t count = b->entities.size();
    for (FrameEntity& f : out->entities)
      for (size_t tried = 0; tried < count; ++tried) {
        const size_t at = from + tried < count ? from + tried : from + tried - count;
        const FrameEntity& next = b->entities[at];
        if (next.id != f.id) continue;
        from = at + 1 < count ? at + 1 : 0;
        for (int k = 0; k < 3; ++k) f.position[k] += (next.position[k] - f.position[k]) * t;
        if (shellBlend) {
          const Quat q = Nlerp({f.orientation[0], f.orientation[1], f.orientation[2], f.orientation[3]},
                               {next.orientation[0], next.orientation[1], next.orientation[2], next.orientation[3]}, t);
          f.orientation[0] = q.x;
          f.orientation[1] = q.y;
          f.orientation[2] = q.z;
          f.orientation[3] = q.w;
          for (int k = 0; k < 3; ++k) f.scale[k] += (next.scale[k] - f.scale[k]) * t;
        }
        break;
      }
  }
  // [movedhost] (one a script sets down elsewhere is there at once, as the original's Warp has it; one that hangs on a thing
  // goes with it, unless it was set far off)
  out->places = a.places;
  if (b)
    for (FramePlace& p : out->places) {
      if (!p.rides) continue;
      const auto next = std::lower_bound(b->places.begin(), b->places.end(), p.id, [](const FramePlace& x, uint32_t id) { return x.id < id; });
      if (next == b->places.end() || next->id != p.id) continue;
      const float d[3] = {next->position[0] - p.position[0], next->position[1] - p.position[1], next->position[2] - p.position[2]};
      if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 100) continue;
      for (int k = 0; k < 3; ++k) p.position[k] += d[k] * t;
    }
  return true;
}

void SimFrames::TakeGroundChanges(std::vector<FrameGroundChange>* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  out->swap(groundChanges_);
}

void SimFrames::TakePropEvents(std::vector<FramePropEvent>* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  out->swap(propEvents_);
  propWaiting_.clear();
  propSuperseded_ = 0;
  // [propqueue] (the changes a newer one of the same prop took the place of)
  out->erase(std::remove_if(out->begin(), out->end(), [](const FramePropEvent& e) { return e.superseded; }), out->end());
}

void SimFrames::TakeCombat(FrameCombat* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  std::swap(*out, combat_);
  healthWaiting_.clear();
  out->hitsKept = combatKept_[0];
  out->impactsKept = combatKept_[1];
  out->healthKept = combatKept_[2];
}

void SimFrames::TakeEffectEvents(std::vector<FrameEffectEvent>* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out->clear();
  out->swap(effectEvents_);
}

std::vector<Vec3> SimFrames::ArmyColors() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return armyColors_;
}

}  // namespace render
