// The per-beat fingerprint (MOHO64_FINGERPRINT): sim/fingerprint.h says what it is and what the file holds.
#include "sim/fingerprint.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "core/build_stamp.h"
#include "core/log.h"
#include "core/record_file.h"
#include "core/sim_heap.h"
#include "core/workers.h"
#include "script/lua.hpp"
#include "sim/ai_platoon.h"
#include "sim/commands.h"
#include "sim/sim.h"
#include "sim/units.h"

namespace moho {
namespace {

// A 64-bit running hash of 32-bit words (a multiply-xorshift step per word: not for adversaries, only to tell two
// states apart).
struct Hash {
  uint64_t h = 0xcbf29ce484222325ull;
  void U32(uint32_t v) {
    h = (h ^ v) * 0x9e3779b97f4a7c15ull;
    h ^= h >> 29;
  }
  void U64(uint64_t v) {
    U32(static_cast<uint32_t>(v));
    U32(static_cast<uint32_t>(v >> 32));
  }
  void I(int64_t v) { U64(static_cast<uint64_t>(v)); }
  void B(bool v) { U32(v ? 1 : 0); }
  void F(float f) {  // the bits, not the value: -0 and 0 differ, and so do two NaNs
    uint32_t v;
    std::memcpy(&v, &f, 4);
    U32(v);
  }
  void V(const Vec3& v) {
    F(v.x);
    F(v.y);
    F(v.z);
  }
  void Q(const Quat& q) {
    F(q.x);
    F(q.y);
    F(q.z);
    F(q.w);
  }
  void S(std::string_view s) {
    U32(static_cast<uint32_t>(s.size()));
    uint32_t w = 0;
    size_t i = 0;
    for (; i < s.size(); ++i) {
      w = (w << 8) | static_cast<unsigned char>(s[i]);
      if ((i & 3) == 3) {
        U32(w);
        w = 0;
      }
    }
    if (i & 3) U32(w);
  }
};

std::string_view BpName(const Entity* e) { return e->blueprint ? std::string_view(e->blueprint->id) : "-"; }
const char* BpId(const Entity* e) { return e->blueprint ? e->blueprint->id.c_str() : "-"; }
int ArmyIndex(const Entity* e) { return e->army ? e->army->index : 0; }

// Entities of one kind in id order (ties, which live entities do not have, by creation handle). The lists are
// mostly in that order already (creation order, ids counting up): then nothing is sorted.
template <class T>
std::vector<const T*> ById(const std::vector<T*>& v) {
  std::vector<const T*> out(v.begin(), v.end());
  auto less = [](const T* a, const T* b) { return a->id != b->id ? a->id < b->id : a->handle < b->handle; };
  if (!std::is_sorted(out.begin(), out.end(), less)) std::sort(out.begin(), out.end(), less);
  return out;
}

void HashTarget(Hash& h, const AiTarget& t) {
  h.I(t.type);
  h.U32(t.entityId);
  h.V(t.pos);
  h.I(t.aimBone);
  h.B(t.mobile);
  h.B(t.viaBlip);
  h.U32(t.blipId);
  h.B(t.pastDeath);
  h.U32(t.fakeId);
}

void HashCommand(Hash& h, const UnitCommand& c) {
  h.U32(c.id);
  h.I(static_cast<int>(c.type));
  h.V(c.pos);
  h.B(c.hasPos);
  h.U32(c.targetId);
  h.I(c.targetPoint);
  h.B(c.targetViaBlip);
  h.U32(c.targetFakeId);
  h.S(c.blueprintId);
  h.I(c.count);
  h.I(c.maxCount);
  h.U32(static_cast<uint32_t>(c.units.size()));
}

void HashUnit(Hash& h, const Unit* u) {
  h.U32(u->id);
  h.S(BpName(u));
  h.V(u->position);
  h.Q(u->orientation);
  h.F(u->health);
  h.F(u->maxHealth);
  h.F(u->fractionComplete);
  h.F(u->workProgress);
  h.S(u->layer);
  h.B(u->dead);
  h.B(u->destroyQueued);
  h.B(u->beingBuilt);
  h.B(u->busy);
  h.B(u->paused);
  h.B(u->autoMode);
  h.B(u->repeatQueue);
  h.I(u->fireState);
  h.I(u->stunned);
  h.U32(u->scriptBits);
  h.U32(static_cast<uint32_t>(u->unitStates.size()));
  for (const std::string& s : u->unitStates) h.S(s);  // (a std::set of names: sorted)
  h.V(u->motion.vel);
  h.F(u->motion.maxSpeedU594);
  h.U32(u->focusId);
  h.U32(u->guardedId);
  h.U32(u->parentId);
  h.U32(u->transportedBy);
  h.I(u->siloAmmo[0]);
  h.I(u->siloAmmo[1]);
  h.F(u->fuelRatio);
  h.F(u->shieldRatio);
  h.F(u->resourceConsumed);
  for (int i = 0; i < 2; ++i) {
    h.F(u->consumption[i]);
    h.F(u->production[i]);
    h.F(u->producedTick[i]);
    h.F(u->consumedTick[i]);
  }
  h.F(u->buildRate);
  h.V(u->formSlot);
  h.F(u->formRank);
  for (int a = 0; a < kReconArmies; ++a)  // (the first 16 always, as the files of older builds have them; the others when one is set)
    if (a < 16 || u->recon[a]) h.U32(a < 16 ? u->recon[a] : static_cast<uint32_t>(a) << 8 | u->recon[a]);
  h.U32(static_cast<uint32_t>(u->commands.size()));
  for (const auto& c : u->commands)
    if (c) HashCommand(h, *c);
  h.U32(static_cast<uint32_t>(u->factoryCommands.size()));
  for (const auto& c : u->factoryCommands)
    if (c) HashCommand(h, *c);
  h.U32(static_cast<uint32_t>(u->weapons.size()));
  for (const UnitWeapon* w : u->weapons) {
    h.B(w->enabled);
    HashTarget(h, w->target);
    h.B(w->onTarget);
    h.B(w->canReach);
    h.I(w->fireClock);
    h.I(w->shots);
    h.I(w->missCount);
    h.U32(w->nextAcquire);
    h.B(w->fireSuspended);
  }
}

// An army's economy and counts alone (the light form's every tick; HashArmy's whole every few).
void HashArmyEconomy(Hash& h, const Army& a) {
  const ArmyEconomy& e = a.econ;
  for (int i = 0; i < 2; ++i) {
    h.F(e.income[i]);
    h.F(e.stored[i]);
    h.F(e.reclaimed[i]);
    h.F(e.requested[i]);
    h.F(e.usage[i]);
    h.I(e.maxStorage[i]);
  }
  h.U32(static_cast<uint32_t>(e.requests.size()));
  h.F(a.unitCap);
  h.F(ArmyUnitCost(a));
  h.B(a.outOfGame);
  h.U32(a.serial);
  h.U32(static_cast<uint32_t>(a.units.size()));
  h.U32(static_cast<uint32_t>(a.platoons.size()));
}

void HashArmy(Hash& h, const Army& a) {
  const ArmyEconomy& e = a.econ;
  for (int i = 0; i < 2; ++i) {
    h.F(e.income[i]);
    h.F(e.incomeTrend[i]);
    h.F(e.stored[i]);
    h.F(e.incomeStat[i]);
    h.F(e.reclaimed[i]);
    h.F(e.requested[i]);
    h.F(e.usage[i]);
    h.I(e.maxStorage[i]);
    h.F(e.brainStorage[i]);
    h.F(e.peak[i]);
  }
  h.B(e.sharing);
  h.U32(static_cast<uint32_t>(e.requests.size()));
  for (const auto& [name, v] : a.stats) {  // (std::map: by name)
    h.S(name);
    h.F(v);
  }
  for (const auto& [name, per] : a.bpStats) {
    h.S(name);
    for (const auto& [bit, v] : per) {
      h.I(bit);
      h.F(v);
    }
  }
  h.F(a.unitCap);
  h.F(ArmyUnitCost(a));
  h.B(a.outOfGame);
  h.B(a.ignoreUnitCap);
  h.U32(a.serial);
  h.U32(static_cast<uint32_t>(a.units.size()));
  for (int v : a.alliance) h.I(v);
  h.U32(static_cast<uint32_t>(a.platoons.size()));
  for (const Platoon* p : a.platoons) {  // (creation order, as the army keeps them)
    h.S(p->uniqueName);
    h.S(p->plan);
    for (const auto& s : p->squads) {
      h.I(s->cls);
      h.U32(static_cast<uint32_t>(s->units.size()));
      for (const Unit* u : s->units) h.U32(u->id);  // (an EntitySet: ascending id)
    }
  }
}

void HashEntity(Hash& h, const Entity* e) {
  h.U32(e->id);
  h.I(static_cast<int>(e->kind));
  h.S(BpName(e));
  h.I(ArmyIndex(e));
  h.V(e->position);
  h.Q(e->orientation);
  h.F(e->health);
  h.F(e->maxHealth);
  h.F(e->fractionComplete);
  h.B(e->dead);
  h.B(e->destroyQueued);
  h.U32(e->attachParent);
}

// A prop for the light form: what can change of it (its blueprint and army cannot; their names are not read).
void HashPropLight(Hash& h, const Entity* e) {
  h.U32(e->id);
  h.V(e->position);
  h.Q(e->orientation);
  h.F(e->health);
  h.F(e->fractionComplete);
  h.B(e->dead);
  h.B(e->destroyQueued);
}

std::string Hex(uint64_t v) {
  char b[24];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
  return b;
}

// "x y z" with 9 significant digits: a float's exact value
std::string Fs(std::initializer_list<float> fs) {
  std::string s;
  char b[32];
  for (float f : fs) {
    std::snprintf(b, sizeof b, s.empty() ? "%.9g" : " %.9g", f);
    s += b;
  }
  return s;
}

std::string TargetText(const AiTarget& t) {
  char b[160];
  if (t.type == 0) return "-";
  if (t.type == 1)
    std::snprintf(b, sizeof b, "e%#x%s%s", t.entityId, t.viaBlip ? "/blip" : "", t.fakeId ? "/fake" : "");
  else
    std::snprintf(b, sizeof b, "g(%s)", Fs({t.pos.x, t.pos.y, t.pos.z}).c_str());
  return b;
}

std::string CommandText(const UnitCommand& c) {
  char b[200];
  std::snprintf(b, sizeof b, "[%#x t%d %s%s%s%s x%d]", c.id, static_cast<int>(c.type),
                c.targetId ? ("e" + std::to_string(c.targetId) + " ").c_str() : "",
                c.hasPos ? ("(" + Fs({c.pos.x, c.pos.y, c.pos.z}) + ") ").c_str() : "", c.blueprintId.c_str(),
                c.units.size() > 1 ? (" shared" + std::to_string(c.units.size())).c_str() : "", c.count);
  return b;
}

}  // namespace

std::unique_ptr<Fingerprint> Fingerprint::FromEnvironment(const std::string& suffix) {
  const char* env = getenv("MOHO64_FINGERPRINT");
  if (!env || !*env) return nullptr;
  const std::string file = std::string(env) + suffix;
  const char* path = file.c_str();
  auto f = std::unique_ptr<Fingerprint>(new Fingerprint);
  f->path_ = path;
  f->out_ = std::fopen(path, "wb");
  if (!f->out_) {
    Logf(LogLevel::Warning, "moho64: cannot open the fingerprint file %s", path);
    return nullptr;
  }
  if (const char* p = getenv("MOHO64_FINGERPRINT_PEER"); p && *p) f->peerPath_ = p;
  if (const char* w = getenv("MOHO64_FINGERPRINT_WAIT"); w && *w) f->waitSeconds_ = std::atof(w);
  if (const char* d = getenv("MOHO64_FINGERPRINT_DETAIL"); d && *d) {
    for (const char* p = d; *p;) {
      char* e = nullptr;
      const unsigned long v = std::strtoul(p, &e, 10);
      if (e == p) break;
      f->detailBeats_.insert(static_cast<uint32_t>(v));
      p = *e ? e + 1 : e;
    }
  }
  Logf(LogLevel::Info, "moho64: fingerprint to %s%s%s", path, f->peerPath_.empty() ? "" : ", checked against ",
       f->peerPath_.c_str());
  return f;
}

Fingerprint::~Fingerprint() {
  if (out_) std::fclose(out_);
  if (peer_) std::fclose(peer_);
}

const std::vector<const Prop*>& Fingerprint::PropsById(const Sim& sim) const {
  const std::vector<Prop*>& v = sim.props;
  bool same = v.size() == propHandles_.size();
  for (size_t i = 0; same && i < v.size(); ++i) same = v[i]->handle == propHandles_[i];
  if (!same) {
    propHandles_.resize(v.size());
    for (size_t i = 0; i < v.size(); ++i) propHandles_[i] = v[i]->handle;
    propsById_ = ById(v);
  }
  return propsById_;
}

namespace {

// The line of one beat (Fingerprint::Line), the props given in id order.
uint64_t RngPart(const Sim& sim) {
  Hash h;
  h.U32(sim.sessionSeed());
  h.U64(sim.rngDraws_);
  return h.h;
}

// the sim's own: the path searches waiting their turn (in their order), command ids, pause, playable rect (not the
// focus army: each player's copy of a multiplayer game has its own, tools/twocopies.py --focus-a / -b)
uint64_t SimPart(const Sim& sim) {
  Hash h;
  h.U32(static_cast<uint32_t>(sim.pathQueue.size()));
  for (const Unit* u : sim.pathQueue) h.U32(u ? u->id : 0xffffffffu);
  h.U32(sim.nextCommandId);
  h.I(sim.commandSource);
  h.I(sim.pauseOwner);
  h.B(sim.endGame);
  for (int v : sim.playableRect) h.I(v);
  h.U32(sim.nextCommandId - 1);  // (the orders ever made: what commandsById held before UpdateIdPools emptied it)
  h.U32(static_cast<uint32_t>(sim.streamCommands.size()));
  return h.h;
}

void HashProjectile(Hash& h, const Projectile* p) {
  HashEntity(h, p);
  h.V(p->velocity);
  HashTarget(h, p->target);
  h.F(p->damage);
  h.F(p->damageRadius);
  h.U32(p->expireTick);
  h.S(p->layer);
  h.I(p->bounces);
  h.F(p->hitFraction);
}

// `lap` (may be null): the seconds each stretch took, added up by Fingerprint::Beat for End's line: [0] rng, sim and
// the armies, [1] the units, [2] the projectiles, [3] the props, [4] the other entities, [5] the line's text.
std::string StateLineWith(const Sim& sim, uint32_t beat, const std::vector<const Prop*>& propsById, double* lap = nullptr) {
  std::vector<std::pair<std::string, uint64_t>> parts;
  auto lapFrom = std::chrono::steady_clock::now();
  auto Lap = [&](int i) {
    if (!lap) return;
    const auto now = std::chrono::steady_clock::now();
    lap[i] += std::chrono::duration<double>(now - lapFrom).count();
    lapFrom = now;
  };
  parts.emplace_back("rng", RngPart(sim));
  parts.emplace_back("sim", SimPart(sim));
  std::string lua = "-";  // (not hashed: the numbers themselves, the heap and threshold in KB, and the serial)
  if (lua_State* L = sim.L())
    lua = std::to_string(lua_getgccount(L)) + ":" + std::to_string(lua_getgcthreshold(L)) + ":" +
          std::to_string(lua_getnextserial(L));
  const auto& armies = sim.armies();
  for (const auto& a : armies) {
    Hash h;
    HashArmy(h, *a);
    parts.emplace_back("a" + std::to_string(a->index), h.h);
  }
  Lap(0);
  {
    std::vector<Hash> per(armies.size() + 1);
    for (const Unit* u : ById(sim.units())) {
      const int i = ArmyIndex(u);
      HashUnit(per[i >= 0 && i <= static_cast<int>(armies.size()) ? i : 0], u);
    }
    for (size_t i = 1; i < per.size(); ++i) parts.emplace_back("u" + std::to_string(i), per[i].h);
    if (per[0].h != Hash().h) parts.emplace_back("u0", per[0].h);  // (units of no army: none expected)
  }
  Lap(1);
  {
    Hash h;
    for (const Projectile* p : ById(sim.projectiles)) HashProjectile(h, p);
    parts.emplace_back("proj", h.h);
  }
  Lap(2);
  {
    Hash h;
    for (const Prop* p : propsById) HashEntity(h, p);
    parts.emplace_back("props", h.h);
  }
  Lap(3);
  {
    std::vector<const Entity*> others;
    for (const auto& [handle, e] : sim.otherEntities())
      if (e->kind != Entity::Kind::Unit && e->kind != Entity::Kind::Prop && e->kind != Entity::Kind::Projectile)
        others.push_back(e);
    std::sort(others.begin(), others.end(), [](const Entity* a, const Entity* b) {
      return a->id != b->id ? a->id < b->id : a->handle < b->handle;
    });
    Hash h;
    for (const Entity* e : others) HashEntity(h, e);
    parts.emplace_back("ents", h.h);
  }
  Lap(4);
  Hash total;
  for (const auto& [name, v] : parts) total.U64(v);
  std::string line = std::to_string(beat) + " " + std::to_string(sim.tick()) + " " + Hex(total.h);
  for (const auto& [name, v] : parts) line += " " + name + "=" + Hex(v);
  line += " lua=" + lua;
  Lap(5);
  return line;
}

}  // namespace

std::string Fingerprint::Line(const Sim& sim, uint32_t beat) const {
  const auto t0 = std::chrono::steady_clock::now();
  const std::vector<const Prop*>& props = PropsById(sim);
  lapSeconds_[6] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return StateLineWith(sim, beat, props, lapSeconds_);
}

std::string Fingerprint::StateLine(const Sim& sim, uint32_t beat) { return StateLineWith(sim, beat, ById(sim.props)); }

bool Fingerprint::Beat(const Sim& sim, uint32_t beat) {
  if (!headerDone_) {
    headerDone_ = true;
    std::fprintf(out_, "# moho64 fingerprint 1 seed %u armies %zu\n", sim.sessionSeed(), sim.armies().size());
  }
  const auto t0 = std::chrono::steady_clock::now();
  const std::string line = Line(sim, beat);
  hashSeconds_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  ++beats_;
  std::fprintf(out_, "%s\n", line.c_str());
  if (!peerPath_.empty()) std::fflush(out_);  // (the peer reads it now; alone, the end flushes it)
  if (detailBeats_.count(beat)) WriteDetail(sim, beat, path_ + ".detail." + std::to_string(beat), "asked for");
  if (peerPath_.empty() || peerGone_) return true;
  std::string theirs;
  if (!PeerLine(beat, &theirs)) return true;
  // the beat, the tick and the total (lua's part is not in it)
  auto head = [](const std::string& l) {
    size_t p = 0;
    for (int i = 0; i < 3 && p != std::string::npos; ++i) p = l.find(' ', p + 1);
    return l.substr(0, p);
  };
  if (head(theirs) == head(line)) return true;
  std::fprintf(out_, "# differs %u\n", beat);
  std::fflush(out_);
  Logf(LogLevel::Warning, "fingerprint: beat %u (tick %u) differs from the peer's:\n  ours   %s\n  theirs %s", beat,
       sim.tick(), line.c_str(), theirs.c_str());
  WriteDetail(sim, beat, path_ + ".detail", "the first beat that differs from the peer's");
  return false;
}

void Fingerprint::End(uint32_t beats) {
  std::fprintf(out_, "# end %u\n", beats);
  std::fflush(out_);
  const double per = beats_ ? 1000.0 / beats_ : 0.0;
  Logf(LogLevel::Info, "fingerprint: %u beats, %.2f s spent hashing (%.3f ms a beat: rng, sim and armies %.3f, units %.3f, "
       "projectiles %.3f, props %.3f + their order %.3f, other entities %.3f, the line %.3f)", beats_, hashSeconds_,
       hashSeconds_ * per, lapSeconds_[0] * per, lapSeconds_[1] * per, lapSeconds_[2] * per, lapSeconds_[3] * per,
       lapSeconds_[6] * per, lapSeconds_[4] * per, lapSeconds_[5] * per);
}

// The peer's line of `beat`: lines are read as the peer writes them; earlier beats' lines are passed over.
bool Fingerprint::PeerLine(uint32_t beat, std::string* line) {
  auto lastNews = std::chrono::steady_clock::now();
  int spins = 0;
  for (;;) {
    if (!peer_) peer_ = std::fopen(peerPath_.c_str(), "rb");
    if (peer_) {
      char buf[4096];
      size_t n;
      std::clearerr(peer_);
      while ((n = std::fread(buf, 1, sizeof buf, peer_)) > 0) {
        peerBuf_.append(buf, n);
        lastNews = std::chrono::steady_clock::now();
      }
      size_t nl;
      while ((nl = peerBuf_.find('\n')) != std::string::npos) {
        std::string l = peerBuf_.substr(0, nl);
        peerBuf_.erase(0, nl + 1);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.rfind("# end", 0) == 0 || l.rfind("# differs", 0) == 0) {
          peerGone_ = true;
          return false;
        }
        if (l.empty() || l[0] == '#') continue;
        const unsigned long b = std::strtoul(l.c_str(), nullptr, 10);
        if (b < beat) continue;
        if (b > beat) {  // (the peer skipped this beat: the two runs are not of one game)
          *line = l;
          return true;
        }
        *line = std::move(l);
        return true;
      }
    }
    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - lastNews).count() > waitSeconds_) {
      Logf(LogLevel::Warning, "fingerprint: the peer's file %s has said nothing for %.0f s; not compared from beat %u",
           peerPath_.c_str(), waitSeconds_, beat);
      peerGone_ = true;
      return false;
    }
    // (the two copies run at about the same pace: yield a while before sleeping, whose step on Windows is coarse)
    if (++spins < 2000) std::this_thread::yield();
    else std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

void Fingerprint::WriteDetail(const Sim& sim, uint32_t beat, const std::string& path, const char* why) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    Logf(LogLevel::Warning, "fingerprint: cannot write %s", path.c_str());
    return;
  }
  std::fprintf(f, "# beat %u tick %u (%s)\n", beat, sim.tick(), why);
  std::fprintf(f, "rng seed %u draws %llu\n", sim.sessionSeed(), static_cast<unsigned long long>(sim.rngDraws_));
  if (lua_State* L = sim.L())
    std::fprintf(f, "lua kb %d threshold %d serial %u\n", lua_getgccount(L), lua_getgcthreshold(L), lua_getnextserial(L));
  for (const auto& a : sim.armies()) {
    const ArmyEconomy& e = a->econ;
    std::fprintf(f, "army %d stored %s income %s requested %s usage %s max %lld %lld units %zu cap %.9g cost %.9g%s\n",
                 a->index, Fs({e.stored[0], e.stored[1]}).c_str(), Fs({e.incomeStat[0], e.incomeStat[1]}).c_str(),
                 Fs({e.requested[0], e.requested[1]}).c_str(), Fs({e.usage[0], e.usage[1]}).c_str(),
                 static_cast<long long>(e.maxStorage[0]), static_cast<long long>(e.maxStorage[1]), a->units.size(),
                 a->unitCap, ArmyUnitCost(*a), a->outOfGame ? " out" : "");
    for (const auto& [name, v] : a->stats) std::fprintf(f, "armystat %d %s %.9g\n", a->index, name.c_str(), v);
    for (const Platoon* p : a->platoons) {
      std::string ids;
      for (const auto& s : p->squads)
        for (const Unit* u : s->units) ids += " " + std::to_string(s->cls) + ":" + std::to_string(u->id);
      std::fprintf(f, "platoon %d '%s' '%s'%s\n", a->index, p->uniqueName.c_str(), p->plan.c_str(), ids.c_str());
    }
  }
  for (const Unit* u : ById(sim.units())) {
    std::string states;
    for (const std::string& s : u->unitStates) states += (states.empty() ? "" : ",") + s;
    std::string cmds;
    for (const auto& c : u->commands)
      if (c) cmds += CommandText(*c);
    std::string rally;
    for (const auto& c : u->factoryCommands)
      if (c) rally += CommandText(*c);
    std::string weapons;
    for (const UnitWeapon* w : u->weapons) {
      char b[200];
      std::snprintf(b, sizeof b, " [%d%s %s clock %d shots %d next %u]", w->index, w->enabled ? "" : " off",
                    TargetText(w->target).c_str(), w->fireClock, w->shots, w->nextAcquire);
      weapons += b;
    }
    std::fprintf(f,
                 "unit %#x %s a%d p %s q %s hp %.9g/%.9g frac %.9g work %.9g %s states %s v %s focus %u guard %u "
                 "parent %u by %u%s%s%s cmds %zu%s rally %zu%s weapons%s\n",
                 u->id, BpId(u), ArmyIndex(u), Fs({u->position.x, u->position.y, u->position.z}).c_str(),
                 Fs({u->orientation.x, u->orientation.y, u->orientation.z, u->orientation.w}).c_str(), u->health,
                 u->maxHealth, u->fractionComplete, u->workProgress, u->layer.c_str(),
                 states.empty() ? "-" : states.c_str(),
                 Fs({u->motion.vel.x, u->motion.vel.y, u->motion.vel.z}).c_str(), u->focusId, u->guardedId,
                 static_cast<uint32_t>(u->parentId), u->transportedBy, u->dead ? " dead" : "", u->destroyQueued ? " destroying" : "",
                 u->beingBuilt ? " beingbuilt" : "", u->commands.size(), cmds.c_str(), u->factoryCommands.size(),
                 rally.c_str(), weapons.c_str());
    // (the rest of what HashUnit hashes, so that a beat that differs in one of them shows it)
    std::string wx;
    for (const UnitWeapon* w : u->weapons) {
      char b[96];
      std::snprintf(b, sizeof b, " [%d on %d reach %d miss %d susp %d]", w->index, w->onTarget ? 1 : 0, w->canReach ? 1 : 0,
                    w->missCount, w->fireSuspended ? 1 : 0);
      wx += b;
    }
    std::string rc;
    for (int a = 0; a < kReconArmies; ++a)
      if (a < 16 || u->recon[a]) rc += (a < 16 ? "" : std::to_string(a) + ":") + std::to_string(u->recon[a]) + ",";
    std::fprintf(f,
                 "unitx %#x busy %d paused %d auto %d repeat %d fire %d stun %d bits %u maxspeed %.9g silo %d %d fuel %.9g "
                 "shield %.9g used %.9g cons %.9g %.9g prod %.9g %.9g made %.9g %.9g took %.9g %.9g rate %.9g slot %s rank %.9g "
                 "recon %s weapons%s\n",
                 u->id, u->busy ? 1 : 0, u->paused ? 1 : 0, u->autoMode ? 1 : 0, u->repeatQueue ? 1 : 0, u->fireState,
                 u->stunned, u->scriptBits, u->motion.maxSpeedU594, u->siloAmmo[0], u->siloAmmo[1], u->fuelRatio,
                 u->shieldRatio, u->resourceConsumed, u->consumption[0], u->consumption[1], u->production[0],
                 u->production[1], u->producedTick[0], u->producedTick[1], u->consumedTick[0], u->consumedTick[1],
                 u->buildRate, Fs({u->formSlot.x, u->formSlot.y, u->formSlot.z}).c_str(), u->formRank, rc.c_str(), wx.c_str());
  }
  for (const Projectile* p : ById(sim.projectiles))
    std::fprintf(f, "proj %#x %s a%d p %s q %s v %s target %s damage %.9g expire %u %s\n", p->id, BpId(p),
                 ArmyIndex(p), Fs({p->position.x, p->position.y, p->position.z}).c_str(),
                 Fs({p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}).c_str(),
                 Fs({p->velocity.x, p->velocity.y, p->velocity.z}).c_str(), TargetText(p->target).c_str(), p->damage,
                 p->expireTick, p->layer.c_str());
  for (const Prop* p : ById(sim.props))
    std::fprintf(f, "prop %#x %s p %s q %s hp %.9g frac %.9g%s\n", p->id, BpId(p),
                 Fs({p->position.x, p->position.y, p->position.z}).c_str(),
                 Fs({p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w}).c_str(), p->health,
                 p->fractionComplete, p->destroyQueued ? " destroying" : "");
  std::vector<const Entity*> others;
  for (const auto& [handle, e] : sim.otherEntities())
    if (e->kind != Entity::Kind::Unit && e->kind != Entity::Kind::Prop && e->kind != Entity::Kind::Projectile)
      others.push_back(e);
  std::sort(others.begin(), others.end(), [](const Entity* a, const Entity* b) {
    return a->id != b->id ? a->id < b->id : a->handle < b->handle;
  });
  for (const Entity* e : others)
    std::fprintf(f, "ent %#x kind %d %s a%d p %s q %s hp %.9g parent %u%s\n", e->id, static_cast<int>(e->kind), BpId(e),
                 ArmyIndex(e), Fs({e->position.x, e->position.y, e->position.z}).c_str(),
                 Fs({e->orientation.x, e->orientation.y, e->orientation.z, e->orientation.w}).c_str(), e->health,
                 e->attachParent, e->destroyQueued ? " destroying" : "");
  std::fclose(f);
  Logf(LogLevel::Info, "fingerprint: the state of beat %u is in %s", beat, path.c_str());
}

// ---- The game's own fingerprint (the light form: fingerprint.h) ----

namespace {

// the file's forms: 1 (2026-11-28, batch 219) and 2 (batch 221: the build's stamp in the header, the other entities
// every 8th total). A compare reads both and makes its totals as the file's form did.
const char kGfpMagic1[8] = {'M', '6', '4', 'G', 'F', 'P', '1', 0};
const char kGfpMagic[8] = {'M', '6', '4', 'G', 'F', 'P', '2', 0};
// (part of the file's form "1": a compare makes the same parts at the same ticks)
const uint32_t kArmiesEvery = 5;  // an army's whole hash every Nth total (its economy in every total)
const uint32_t kOthersEvery1 = 4;   // form 1: all the other entities in every 4th total (a call of 1 to 5 ms in a late 8-army game)
const uint32_t kOtherSlices = 32;   // form 2: a 32nd of their handles' range in each total (their number in every total)

void Put(std::string* to, const void* p, size_t n) { to->append(static_cast<const char*>(p), n); }
void PutU32(std::string* to, uint32_t v) { Put(to, &v, 4); }
void PutU64(std::string* to, uint64_t v) { Put(to, &v, 8); }

// One entity's own hash, spread once more so that a sum of them does not cancel on related states.
uint64_t Own(const Hash& h) {
  uint64_t v = h.h;
  v ^= v >> 31;
  v *= 0xbf58476d1ce4e5b9ull;
  v ^= v >> 29;
  return v;
}

uint32_t EnvU32(const char* name, uint32_t def) {
  const char* v = getenv(name);
  if (!v || !*v) return def;
  const unsigned long n = std::strtoul(v, nullptr, 10);
  return n ? static_cast<uint32_t>(n) : def;
}

template <class T>
const std::pair<uint32_t, T>* AtTick(const std::vector<std::pair<uint32_t, T>>& list, uint32_t tick) {
  for (const auto& e : list)
    if (e.first == tick) return &e;
  return nullptr;
}

}  // namespace

struct GameFingerprint::Made {
  uint64_t total = 0;
  std::vector<uint64_t> parts;    // (when asked) rng, sim, a1..aN, u0..uN, proj, props, ents
  std::vector<uint32_t> buckets;  // (when asked) armies 0..N x 64
};

struct GameFingerprint::Theirs {
  std::vector<std::pair<uint32_t, uint64_t>> totals;  // (tick, total), in the file's order (ticks rise)
  size_t next = 0;
  std::vector<std::pair<uint32_t, std::vector<uint64_t>>> parts;
  std::vector<std::pair<uint32_t, std::vector<uint32_t>>> buckets;
  bool ended = false;
  uint32_t endTick = 0;
};

std::string GameFingerprint::PartName(size_t index, size_t armies) {
  if (index == 0) return "rng";
  if (index == 1) return "sim";
  if (index < 2 + armies) return "army " + std::to_string(index - 1);
  if (index < 3 + 2 * armies) return "army " + std::to_string(index - 2 - armies) + "'s units";
  const size_t rest = index - (3 + 2 * armies);
  return rest == 0 ? "projectiles" : rest == 1 ? "props" : "other entities";
}

void GameFingerprint::Make(const Sim& sim, bool wantParts, bool wantBuckets, Made* out) const {
  const auto& armies = sim.armies();
  const size_t n = armies.size();
  std::vector<uint64_t> parts;
  parts.reserve(2 * n + 6);
  auto lapFrom = std::chrono::steady_clock::now();
  auto Lap = [&](int i) {
    const auto now = std::chrono::steady_clock::now();
    lap_[i] += std::chrono::duration<double>(now - lapFrom).count();
    lapFrom = now;
  };
  parts.push_back(RngPart(sim));
  parts.push_back(SimPart(sim));
  // an army's economy and counts every tick; its whole (statistics by name, platoons and squads: 0.1 ms a tick for
  // four AIs) every kArmiesEvery-th
  const uint64_t nth = sim.tick() / (o_.every ? o_.every : 1);  // (which total this is: the slices and "every Nth" count in totals)
  const bool wholeArmies = nth % kArmiesEvery == 0;
  for (const auto& a : armies) {
    Hash h;
    if (wholeArmies) HashArmy(h, *a);
    else HashArmyEconomy(h, *a);
    parts.push_back(h.h);
  }
  Lap(0);
  std::vector<uint64_t> units(n + 1, 0);
  if (wantBuckets) out->buckets.assign((n + 1) * 64, 0);
  {  // each unit's own hash, added up per army: on the pool (sums, so the chunks' order is nothing), each worker
     // into its own row
    const std::vector<Unit*>& all = sim.units();
    WorkerPool& pool = const_cast<Sim&>(sim).workers();  // (the pool is no state of the game; it rests between beats)
    const size_t workers = static_cast<size_t>(std::max(pool.Threads(), 1));
    const size_t row = (n + 1 + 7) & ~size_t(7);  // (64 bytes apart: no two workers on one cache line)
    std::vector<uint64_t> sums(row * workers, 0);
    std::vector<uint32_t> sumsById(wantBuckets ? (n + 1) * 64 * workers : 0, 0);
    pool.ParallelFor("game fingerprint: units", all.size(), 64, [&](size_t b, size_t e, int w) {
      uint64_t* mine = sums.data() + row * static_cast<size_t>(w);
      uint32_t* mineById = wantBuckets ? sumsById.data() + (n + 1) * 64 * static_cast<size_t>(w) : nullptr;
      for (size_t i = b; i < e; ++i) {
        const Unit* u = all[i];
        Hash h;
        HashUnit(h, u);
        const uint64_t own = Own(h);
        int a = ArmyIndex(u);
        if (a < 0 || a > static_cast<int>(n)) a = 0;
        mine[a] += own;
        if (mineById) mineById[static_cast<size_t>(a) * 64 + (u->id & 63)] += static_cast<uint32_t>(own);
      }
    });
    for (size_t w = 0; w < workers; ++w) {
      for (size_t a = 0; a <= n; ++a) units[a] += sums[row * w + a];
      if (wantBuckets)
        for (size_t i = 0; i < (n + 1) * 64; ++i) out->buckets[i] += sumsById[(n + 1) * 64 * w + i];
    }
  }
  for (uint64_t v : units) parts.push_back(v);
  Lap(1);
  {
    uint64_t sum = 0;
    for (const Projectile* p : sim.projectiles) {
      Hash h;
      HashProjectile(h, p);
      sum += Own(h);
    }
    Hash h;
    h.U32(static_cast<uint32_t>(sim.projectiles.size()));
    h.U64(sum);
    parts.push_back(h.h);
  }
  Lap(2);
  {  // one slice of the props, by their place in the sim's own list; their number every time
    const std::vector<Prop*>& props = sim.props;
    const uint64_t count = props.size(), slices = o_.propSlices ? o_.propSlices : 1;
    const uint64_t k = nth % slices;
    uint64_t sum = 0;
    for (uint64_t i = k * count / slices, end = (k + 1) * count / slices; i < end; ++i) {
      Hash h;
      HashPropLight(h, props[i]);
      sum += Own(h);
    }
    Hash h;
    h.U32(static_cast<uint32_t>(count));
    h.U64(sum);
    parts.push_back(h.h);
  }
  Lap(3);
  {  // the other entities (shields, beams, the armies' radar contacts: thousands in an AI game, 0.56 ms a tick for
     // four AIs): their number every tick, all of them every kOthersEvery-th
    const auto& others = sim.otherEntities();  // (only these kinds are in it: Sim::RegisterEntity)
    uint64_t sum = 0;
    if (form_ == 1) {
      if (nth % kOthersEvery1 == 0)
        for (const auto& [handle, e] : others) {
          Hash h;
          HashEntity(h, e);
          sum += Own(h);
        }
    } else if (!others.empty()) {
      // one slice of the handles' range (0 .. the newest handle, the sim's own numbers: the same in two copies), found
      // in the map without walking the rest; every entity is seen within kOtherSlices totals. Handles only rise, so
      // the slices are not equal (the newest hold most): the longest is a fraction of the whole all the same.
      const uint64_t span = static_cast<uint64_t>(others.rbegin()->first) + 1, k = nth % kOtherSlices;
      auto it = others.lower_bound(static_cast<uint32_t>(k * span / kOtherSlices));
      const auto end = others.lower_bound(static_cast<uint32_t>((k + 1) * span / kOtherSlices));
      for (; it != end; ++it) {
        Hash h;
        HashEntity(h, it->second);
        sum += Own(h);
      }
    }
    Hash h;
    h.U32(static_cast<uint32_t>(others.size()));
    h.U64(sum);
    parts.push_back(h.h);
  }
  Lap(4);
  Hash total;
  for (uint64_t v : parts) total.U64(v);
  out->total = total.h;
  if (wantParts) out->parts = std::move(parts);
}

std::unique_ptr<GameFingerprint> GameFingerprint::Write(const std::string& path, const Options& o) {
  const simheap::Scope outside(-1);  // (its file's thread goes on while a saved game read back replaces the block)
  auto g = std::unique_ptr<GameFingerprint>(new GameFingerprint);
  g->o_ = o;
  if (!g->o_.every) g->o_.every = 1;
  if (!g->o_.propSlices) g->o_.propSlices = 1;
  auto multiple = [&](uint32_t v) { return v ? std::max(v / g->o_.every, 1u) * g->o_.every : 0; };
  g->o_.partsEvery = multiple(g->o_.partsEvery);
  g->o_.bucketsEvery = multiple(g->o_.bucketsEvery);
  FILE* const f = std::fopen(path.c_str(), "wb");
  if (!f) {
    Logf(LogLevel::Warning, "moho64: cannot open the game fingerprint file %s", path.c_str());
    return nullptr;
  }
  g->out_ = std::make_unique<RecordFile>(f, path);
  return g;
}

std::unique_ptr<GameFingerprint> GameFingerprint::Compare(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  auto g = std::unique_ptr<GameFingerprint>(new GameFingerprint);
  g->comparing_ = true;
  g->theirs_ = std::make_shared<Theirs>();
  Theirs& th = *g->theirs_;
  char magic[8];
  uint32_t head[6];
  bool ok = std::fread(magic, 8, 1, f) == 1;
  const bool form1 = ok && std::memcmp(magic, kGfpMagic1, 8) == 0;
  ok = ok && (form1 || std::memcmp(magic, kGfpMagic, 8) == 0) && std::fread(head, 4, 6, f) == 6;
  if (ok && !form1) {  // form 2: the build's stamp
    uint32_t n = 0;
    ok = std::fread(&n, 4, 1, f) == 1 && n <= 4096;
    if (ok && n) {
      g->file_.build.resize(n);
      ok = std::fread(g->file_.build.data(), 1, n, f) == n;
    }
  }
  if (ok) {
    g->form_ = form1 ? 1 : 2;
    g->file_.form = form1 ? 1 : 2;
    g->file_.seed = head[0];
    g->file_.armies = head[1];
    g->armies_ = head[1];
    g->o_.every = head[2] ? head[2] : 1;
    g->o_.partsEvery = head[3];
    g->o_.bucketsEvery = head[4];
    g->o_.propSlices = head[5] ? head[5] : 1;
    // (a file cut off in the middle of a record, a crash's: what was whole is taken)
    for (;;) {
      const int kind = std::fgetc(f);
      uint32_t tick = 0, count = 0;
      if (kind < 0 || std::fread(&tick, 4, 1, f) != 1) break;
      if (kind == 'T') {
        uint64_t total = 0;
        if (std::fread(&total, 8, 1, f) != 1) break;
        th.totals.emplace_back(tick, total);
      } else if (kind == 'P') {
        if (std::fread(&count, 4, 1, f) != 1 || count > 4096) break;
        std::vector<uint64_t> v(count);
        if (count && std::fread(v.data(), 8, count, f) != count) break;
        th.parts.emplace_back(tick, std::move(v));
      } else if (kind == 'B') {
        if (std::fread(&count, 4, 1, f) != 1 || count > 4096) break;
        std::vector<uint32_t> v(static_cast<size_t>(count) * 64);
        if (count && std::fread(v.data(), 4, v.size(), f) != v.size()) break;
        th.buckets.emplace_back(tick, std::move(v));
      } else if (kind == 'E') {
        th.ended = true;
        th.endTick = tick;
      } else {
        break;
      }
    }
  }
  std::fclose(f);
  if (!ok) return nullptr;
  g->verdict_.every = g->o_.every;
  g->file_.every = g->o_.every;
  g->file_.totals = static_cast<uint32_t>(th.totals.size());
  g->file_.lastTick = th.totals.empty() ? 0 : th.totals.back().first;
  g->file_.ended = th.ended;
  g->file_.endTick = th.endTick;
  return g;
}

std::unique_ptr<GameFingerprint> GameFingerprint::FromEnvironment(const std::string& suffix) {
  if (const char* c = getenv("MOHO64_GAMEPRINT_COMPARE"); c && *c) {
    auto g = Compare(std::string(c) + suffix);
    if (!g) Logf(LogLevel::Warning, "moho64: no game fingerprint to compare with in %s%s", c, suffix.c_str());
    else Logf(LogLevel::Info, "moho64: the game's fingerprint is compared with %s%s", c, suffix.c_str());
    return g;
  }
  const char* w = getenv("MOHO64_GAMEPRINT");
  if (!w || !*w) return nullptr;
  Options o;
  o.every = EnvU32("MOHO64_GAMEPRINT_EVERY", o.every);
  o.partsEvery = EnvU32("MOHO64_GAMEPRINT_PARTS", o.partsEvery);
  o.bucketsEvery = EnvU32("MOHO64_GAMEPRINT_BUCKETS", o.bucketsEvery);
  o.propSlices = EnvU32("MOHO64_GAMEPRINT_SLICES", o.propSlices);
  auto g = Write(std::string(w) + suffix, o);
  if (g)
    Logf(LogLevel::Info, "moho64: the game's fingerprint to %s%s (every %u, parts %u, sums %u, prop slices %u)", w,
         suffix.c_str(), g->o_.every, g->o_.partsEvery, g->o_.bucketsEvery, g->o_.propSlices);
  return g;
}

GameFingerprint::~GameFingerprint() { Give(); }

void GameFingerprint::Give() {
  if (out_ && !given_.empty()) out_->Write(given_);
  given_.clear();
}

void GameFingerprint::Beat(const Sim& sim) {
  const uint32_t tick = sim.tick();
  if (started_ && tick == lastTick_) return;  // (a paused beat)
  if (started_ && tick < lastTick_ && comparing_) {
    // the replay was started again from an earlier tick (a seek back plays it from its start): the file is gone
    // through again; a parting already found stays the verdict, a "same so far" is counted afresh
    theirs_->next = 0;
    if (verdict_.kind != Verdict::Kind::Parts) {
      verdict_.kind = Verdict::Kind::None;
      verdict_.ticksCompared = 0;
    }
  }
  started_ = true;
  lastTick_ = tick;
  if (tick % o_.every) return;
  const auto t0 = std::chrono::steady_clock::now();
  if (!comparing_) {
    if (!headerDone_) {  // (with the first total, whatever tick the first call came at)
      headerDone_ = true;
      armies_ = static_cast<uint32_t>(sim.armies().size());
      const simheap::Scope outside(-1);
      const std::string stamp = BuildStamp();
      Put(&given_, kGfpMagic, 8);
      PutU32(&given_, sim.sessionSeed());
      PutU32(&given_, armies_);
      PutU32(&given_, o_.every);
      PutU32(&given_, o_.partsEvery);
      PutU32(&given_, o_.bucketsEvery);
      PutU32(&given_, o_.propSlices);
      PutU32(&given_, static_cast<uint32_t>(stamp.size()));
      Put(&given_, stamp.data(), stamp.size());
    }
    const bool parts = o_.partsEvery && tick % o_.partsEvery == 0;
    const bool buckets = o_.bucketsEvery && tick % o_.bucketsEvery == 0;
    Made m;
    Make(sim, parts, buckets, &m);
    const simheap::Scope outside(-1);
    given_ += 'T';
    PutU32(&given_, tick);
    PutU64(&given_, m.total);
    if (parts) {
      given_ += 'P';
      PutU32(&given_, tick);
      PutU32(&given_, static_cast<uint32_t>(m.parts.size()));
      Put(&given_, m.parts.data(), 8 * m.parts.size());
    }
    if (buckets) {
      given_ += 'B';
      PutU32(&given_, tick);
      PutU32(&given_, static_cast<uint32_t>(m.buckets.size() / 64));
      Put(&given_, m.buckets.data(), 4 * m.buckets.size());
    }
    if (tick % 10 == 0) Give();
    ++ticks_;
  } else if (verdict_.kind != Verdict::Kind::Parts) {
    Theirs& th = *theirs_;
    while (th.next < th.totals.size() && th.totals[th.next].first < tick) ++th.next;
    if (th.next < th.totals.size() && th.totals[th.next].first == tick) {
      Made m;
      Make(sim, false, false, &m);
      ++ticks_;
      ++verdict_.ticksCompared;
      if (m.total == th.totals[th.next].second) {
        verdict_.kind = Verdict::Kind::Same;
      } else {
        verdict_.kind = Verdict::Kind::Parts;
        verdict_.tick = tick;
        wantParts_ = wantUnits_ = true;
        Logf(LogLevel::Warning, "game fingerprint: tick %u differs from the played game's (%016llx, theirs %016llx)", tick,
             static_cast<unsigned long long>(m.total), static_cast<unsigned long long>(th.totals[th.next].second));
      }
    }
  }
  if (comparing_ && verdict_.kind == Verdict::Kind::Parts && (wantParts_ || wantUnits_)) {
    const Theirs& th = *theirs_;
    const auto* p = wantParts_ ? AtTick(th.parts, tick) : nullptr;
    const auto* b = wantUnits_ ? AtTick(th.buckets, tick) : nullptr;
    if (p || b) {
      Made m;
      Make(sim, p != nullptr, b != nullptr, &m);
      if (p) {
        wantParts_ = false;
        verdict_.partsTick = tick;
        const size_t n = std::min(m.parts.size(), p->second.size());
        for (size_t i = 0; i < n; ++i)
          if (m.parts[i] != p->second[i]) verdict_.parts.push_back(PartName(i, armies_));
        if (m.parts.size() != p->second.size()) verdict_.parts.push_back("the number of parts");
      }
      if (b) {
        wantUnits_ = false;
        verdict_.unitsTick = tick;
        const size_t n = std::min(m.buckets.size(), b->second.size());
        std::vector<bool> differs(n, false);
        for (size_t i = 0; i < n; ++i) differs[i] = m.buckets[i] != b->second[i];
        for (const Unit* u : sim.units()) {
          int a = ArmyIndex(u);
          if (a < 0 || a > static_cast<int>(armies_)) a = 0;
          const size_t i = static_cast<size_t>(a) * 64 + (u->id & 63);
          if (i >= n || !differs[i]) continue;
          ++verdict_.unitsInAll;
          if (verdict_.units.size() < 64) verdict_.units.push_back(u->id);
        }
        std::sort(verdict_.units.begin(), verdict_.units.end());
      }
      if (!wantParts_ && !wantUnits_) Logf(LogLevel::Warning, "game fingerprint: %s", verdict_.Text().c_str());
    }
  }
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  seconds_ += took;
  if (took > longest_) longest_ = took, longestTick_ = tick;
}

void GameFingerprint::Flush() {
  if (!out_) return;
  Give();
  out_->Flush();
}

void GameFingerprint::End(const Sim& sim) {
  if (out_) {
    const simheap::Scope outside(-1);
    given_ += 'E';
    PutU32(&given_, sim.tick());
    Flush();
  }
  const double per = ticks_ ? seconds_ * 1000.0 / ticks_ : 0.0;
  if (comparing_)
    Logf(LogLevel::Info, "game fingerprint: %s (%.2f s spent, %.3f ms a compared tick, the longest call %.2f ms at tick %u)",
         verdict_.Text().c_str(), seconds_, per, longest_ * 1000.0, longestTick_);
  else
    Logf(LogLevel::Info, "game fingerprint: %u ticks, %.2f s spent hashing (%.3f ms a tick: rng, sim and armies %.3f, units %.3f, "
         "projectiles %.3f, props %.3f, other entities %.3f; the longest call %.2f ms at tick %u)", ticks_, seconds_, per,
         lap_[0] * 1000.0 / std::max(ticks_, 1u),
         lap_[1] * 1000.0 / std::max(ticks_, 1u), lap_[2] * 1000.0 / std::max(ticks_, 1u), lap_[3] * 1000.0 / std::max(ticks_, 1u),
         lap_[4] * 1000.0 / std::max(ticks_, 1u), longest_ * 1000.0, longestTick_);
}

std::string GameFingerprint::Verdict::Text() const {
  char b[160];
  if (kind == Kind::None) return "nothing to compare (no fingerprint of the played game for these ticks)";
  if (kind == Kind::Same) {
    std::snprintf(b, sizeof b, "replays to the same game (%u ticks compared)", ticksCompared);
    return b;
  }
  const uint32_t s = tick / 10;
  if (every > 1)
    std::snprintf(b, sizeof b, "parts from the played game between tick %u and %u (%u:%02u)", tick - every, tick, s / 60, s % 60);
  else
    std::snprintf(b, sizeof b, "parts from the played game at tick %u (%u:%02u)", tick, s / 60, s % 60);
  std::string t = b;
  if (!parts.empty()) {
    t += "; differing at tick " + std::to_string(partsTick) + ":";
    for (size_t i = 0; i < parts.size(); ++i) t += (i ? ", " : " ") + parts[i];
  }
  if (unitsTick) {
    if (units.empty()) {
      t += "; no unit differs at tick " + std::to_string(unitsTick);
    } else {
      t += "; units to look at (tick " + std::to_string(unitsTick) + ", " + std::to_string(unitsInAll) + " in all):";
      for (uint32_t id : units) {
        std::snprintf(b, sizeof b, " 0x%x", id);
        t += b;
      }
    }
  }
  return t;
}

}  // namespace moho
