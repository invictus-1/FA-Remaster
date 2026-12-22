// [factoryflow] (factory_flow.h) The private fork's Cybran factory flow: its data read from --factory-flow's folder, its
// frame passes (route80.h: Delivery::draw, DeckOrders::draw, DeckOrders::produce), its vertex tags (models.cpp), its
// upgrades' bone rows (mesh_renderer.cpp: PrivateUpgrade and the -2016 rows) and its shader parts. Its numbers, bone
// indices, tables and hub places as the fork has them; its logs, its tracing and its environment switches left out.
#include "factory_flow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "linalg.h"
#include "mesh_renderer.h"  // (Pose)
#include "models.h"         // (ModelBone)
#include "log_print.h"      // [logsink] (the last include: its printf / fprintf macros)

namespace render {
namespace factory_flow {

namespace {

// stages.json's meshes (the fork's compiled table `known`: size, FNV-1a, where in layers.bin in bytes, vertices)
struct Known {
  uint64_t length, fnv;
  uint32_t where, n;
};
std::vector<Known> known;
std::string layersPath;
std::vector<DeckOrders::Row> rows;  // contacts.bin (the fork's Catalogue)
struct Library {                    // the unified05 tables (the fork's PrivateUpgrade::Library)
  std::vector<float> rows[4];
  unsigned widths[4] = {};
};
Library library;

std::string Join(const std::string& folder, const char* name) {
  if (folder.empty()) return name;
  const char last = folder.back();
  return folder + (last == '/' || last == '\\' ? "" : "/") + name;
}

bool ReadAll(const std::string& path, std::string* out) {
  FILE* fp = std::fopen(path.c_str(), "rb");
  if (!fp) return false;
  out->clear();
  char buffer[1 << 16];
  size_t got;
  while ((got = std::fread(buffer, 1, sizeof buffer, fp)) > 0) out->append(buffer, got);
  const bool ok = !std::ferror(fp);
  std::fclose(fp);
  return ok;
}

// (an object's whole-number member, read as written: the hashes are above what a double holds)
bool Member(const std::string& text, size_t from, size_t to, const char* name, uint64_t* value) {
  const std::string key = std::string("\"") + name + "\"";
  size_t at = text.find(key, from);
  if (at == std::string::npos || at >= to) return false;
  at = text.find(':', at + key.size());
  if (at == std::string::npos || at >= to) return false;
  ++at;
  while (at < to && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r' || text[at] == '\n')) ++at;
  if (at >= to || text[at] < '0' || text[at] > '9') return false;
  char* end = nullptr;
  *value = std::strtoull(text.c_str() + at, &end, 10);
  return end && static_cast<size_t>(end - text.c_str()) <= to;
}

bool LoadStages(const std::string& folder, std::string* why) {
  std::string text;
  if (!ReadAll(Join(folder, "stages.json"), &text)) return *why = "stages.json cannot be read", false;
  size_t at = text.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
  if (at == std::string::npos || text[at] != '[') return *why = "stages.json is not a list", false;
  known.clear();
  uint64_t where = 0;
  for (size_t open; (open = text.find('{', at)) != std::string::npos; at = open + 1) {
    const size_t close = text.find('}', open);
    if (close == std::string::npos) return *why = "stages.json is cut short", false;
    uint64_t bytes = 0, fnv = 0, vertices = 0;
    if (!Member(text, open, close, "bytes", &bytes) || !Member(text, open, close, "fnv", &fnv) || !Member(text, open, close, "vertices", &vertices) ||
        vertices == 0 || vertices > 0xffffffu)
      return *why = "a mesh of stages.json has no bytes, fnv or vertices", false;
    known.push_back({bytes, fnv, static_cast<uint32_t>(where), static_cast<uint32_t>(vertices)});
    where += vertices * 4;
    if (where > 0x7fffffffu) return *why = "stages.json's vertices are too many", false;
  }
  if (known.empty()) return *why = "stages.json lists no mesh", false;
  layersPath = Join(folder, "layers.bin");
  FILE* fp = std::fopen(layersPath.c_str(), "rb");
  if (!fp) return *why = "layers.bin cannot be read", false;
  std::fseek(fp, 0, SEEK_END);
  const long size = std::ftell(fp);
  std::fclose(fp);
  if (size < 0 || static_cast<uint64_t>(size) != where) return *why = "layers.bin is not as long as stages.json's vertices", false;
  return true;
}

bool LoadContacts(const std::string& folder, std::string* why) {
  static_assert(sizeof(DeckOrders::Torch) == 16 && offsetof(DeckOrders::Row, heads) == 24, "contacts.bin's layout");
  FILE* fp = std::fopen(Join(folder, "contacts.bin").c_str(), "rb");
  if (!fp) return *why = "contacts.bin cannot be read", false;
  std::unique_ptr<FILE, int (*)(FILE*)> closer(fp, std::fclose);
  unsigned count = 0;
  if (std::fread(&count, 4, 1, fp) != 1 || count != 81) return *why = "contacts.bin does not hold its 81 rows", false;
  rows.assign(count, DeckOrders::Row{});
  for (DeckOrders::Row& r : rows) {
    if (std::fread(&r, 24, 1, fp) != 1 || r.n > 6 || !r.n || r.frames > 276 || r.frames < 192 ||  // (192: the deck's own frames at its end, DeckOrders; the fork's rows hold 192 or 276)
         r.host[7] || r.unit[7])
      return *why = "a row of contacts.bin is not as expected", false;
    if (std::fread(r.heads, 16, r.n, fp) != r.n || std::fread(r.track, 84, r.frames, fp) != r.frames) return *why = "contacts.bin is cut short", false;
  }
  return true;
}

bool LoadLibrary(const std::string& folder, std::string* why) {
  const char* files[] = {"URB0201.bin", "ZRB9501.bin", "URB0301.bin", "ZRB9601.bin"};
  for (int i = 0; i < 4; ++i) {
    FILE* fp = std::fopen(Join(folder, files[i]).c_str(), "rb");
    if (!fp) return *why = std::string(files[i]) + " cannot be read", false;
    std::unique_ptr<FILE, int (*)(FILE*)> closer(fp, std::fclose);
    if (std::fread(&library.widths[i], 4, 1, fp) != 1 || !library.widths[i] || library.widths[i] > 185)
      return *why = std::string(files[i]) + " is not a motion table", false;
    library.rows[i].resize(static_cast<size_t>(145) * 12 * library.widths[i]);
    if (std::fread(library.rows[i].data(), sizeof(float), library.rows[i].size(), fp) != library.rows[i].size())
      return *why = std::string(files[i]) + " is cut short", false;
  }
  return true;
}

// ---- route80.h's passes ----

namespace Delivery {
// Private land upgrade preview. The receiver is matched only on these four design paths.
struct Lane {
  const char* from;
  const char* to;
  float nominal;
};
constexpr Lane routes[] = {{"urb0101", "urb0201", 1150}, {"urb0101", "zrb9501", 600},  {"urb0201", "urb0301", 3000}, {"zrb9501", "zrb9601", 800},
                           {"urb0102", "urb0202", 1150}, {"urb0102", "zrb9502", 600},  {"urb0202", "urb0302", 3000}, {"zrb9502", "zrb9602", 800},
                           {"urb0103", "urb0203", 1600}, {"urb0103", "zrb9503", 1000}, {"urb0203", "urb0303", 2400}, {"zrb9503", "zrb9603", 1200}};
struct State {
  unsigned id = 0, blueprint = 0;
  float progress = 0, prior = 0, phase = 0, atStop = 0;
  double beat = -1, seen = -1, stop = -1;
  const Lane* lane = nullptr;
};
void draw(Frame& f, double now) {
  if (!f.blueprints) return;
  static std::map<unsigned, State> states;
  static double stamp = -1;
  if (now < stamp || now > stamp + 2) states.clear();
  stamp = now;
  for (auto i = states.begin(); i != states.end();)
    if (i->second.seen < now - 2) i = states.erase(i);
    else ++i;
  auto name = [&](const FrameUnit& u) -> std::string { return u.blueprint < f.blueprints->size() ? (*f.blueprints)[u.blueprint] : ""; };
  auto apply = [&](FrameUnit& a, const State& t) {
    if (t.lane->from[6] != '1') {
      const bool ship = t.lane->from[6] == '3';
      const bool tall = t.lane->to[3] == '9' ? t.lane->to[4] == '6' : t.lane->to[4] == '3';
      auto mark = [&](FrameUnit& u, int side) {
        FrameBone m;
        m.bone = 0;
        m.position[0] = t.phase;
        m.position[1] = -2016.f;
        m.position[2] = float(side + int(ship) * 2 + int(tall) * 4);
        u.firstBone = u.nextFirstBone = uint32_t(f.bones.size());
        u.boneCount = u.nextBoneCount = 1;
        f.bones.push_back(m);
        u.fractionComplete = 1;
        u.beingBuilt = false;
      };
      mark(a, 0);
      FrameUnit* other = nullptr;
      for (auto& u : f.units)
        if (u.id == t.id && !u.dead) {
          other = &u;
          break;
        }
      if (other) {
        mark(*other, 1);
        other->workProgress = 0;
      }
      return;
    }
    a.blueprint = t.blueprint;
    FrameBone mark;
    mark.bone = 71;
    mark.position[0] = t.phase;
    mark.position[1] = -1906.f;
    a.firstBone = a.nextFirstBone = uint32_t(f.bones.size());
    a.boneCount = a.nextBoneCount = 1;
    f.bones.push_back(mark);
  };
  for (auto& a : f.units) {
    if (a.boneCount == 1 && f.bones[a.firstBone].position[1] == -2016.f) continue;
    if (a.dead || !a.Seen() || a.fractionComplete < 1 || a.beingBuilt) continue;
    const auto src = name(a);
    if (src.size() != 7 || src[2] != 'b') continue;
    const Lane* path = nullptr;
    FrameUnit* dest = nullptr;
    unsigned matches = 0;
    for (const auto& lane : routes)
      if (src == lane.from)
        for (auto& b : f.units) {
          if (b.dead || !b.Seen() || b.Army() != a.Army() || b.id == a.id || b.fractionComplete < 0 || b.fractionComplete > 1 ||
              std::abs(b.position[0] - a.position[0]) > .01 || std::abs(b.position[2] - a.position[2]) > .01 || name(b) != lane.to)
            continue;
          path = &lane;
          dest = &b;
          ++matches;
        }
    if (matches > 1) {
      states.erase(a.id);
      continue;
    }
    if (!path) {
      auto i = states.find(a.id);
      if (i == states.end()) continue;
      auto& t = i->second;
      if (!t.lane || src != t.lane->from || t.phase <= 0 || a.workProgress > .001f || t.blueprint >= f.blueprints->size() ||
          (*f.blueprints)[t.blueprint] != t.lane->to) {
        states.erase(i);
        continue;
      }
      if (t.stop < 0) t.stop = now, t.atStop = t.phase;
      t.seen = now;
      float r = std::clamp(float(now - t.stop) / std::max(6.f, 48 * t.atStop), 0.f, 1.f);
      t.phase = t.atStop * (1 - r * r * (3 - 2 * r));
      if (t.phase > 0) apply(a, t);
      else states.erase(i);
      continue;
    }
    a.workProgress = 0;  // never run the production belt while awaiting the upgrade
    auto& t = states[a.id];
    const double beat = std::floor(now + .0001);
    if (t.id != dest->id || t.lane != path || t.stop >= 0 || dest->fractionComplete < t.progress - .01f) {
      t = State{};
      t.id = dest->id;
      t.blueprint = dest->blueprint;
      t.lane = path;
      t.progress = t.prior = dest->fractionComplete;
      t.beat = beat;
    }
    t.seen = now;
    if (beat > t.beat) {
      t.prior = t.progress;
      t.progress = dest->fractionComplete;
      t.beat = beat;
    }
    float smooth = dest->fractionComplete;
    t.phase = std::clamp(1.f - (1.f - smooth) * path->nominal / 72.f, 0.f, 1.f);
    if (path->from[6] != '1' || t.phase > 0) apply(a, t);
  }
}
}  // namespace Delivery

namespace Orders {  // (the fork's DeckOrders functions; their shared state is DeckOrders in the header)
using namespace DeckOrders;
Vec3 xyz(const FrameUnit& a) { return {a.position[0], a.position[1], a.position[2]}; }
Quat aim(const FrameUnit& a) { return {a.orientation[0], a.orientation[1], a.orientation[2], a.orientation[3]}; }
void pose(FrameUnit& a, Vec3 pt, Quat q) {
  a.position[0] = pt.x, a.position[1] = pt.y, a.position[2] = pt.z;
  a.orientation[0] = q.x, a.orientation[1] = q.y, a.orientation[2] = q.z, a.orientation[3] = q.w;
}
Vec3 localOf(const FrameUnit& a, const FrameUnit& h) { return Rotate(Conjugate(aim(h)), xyz(a) - xyz(h)); }
Vec3 deck(const FrameUnit& h, Vec3 p) { return xyz(h) + Rotate(aim(h), p); }

// land pickup and carry
struct State {
  unsigned id = 0;
  float frame = 1, prev = 0, progress = 0, from = 1;
  double beat = -1, finish = -1, move = -1, stop = -1, seen = -1;
};
void draw(Frame& f, double tick) {
  current.clear();
  cargo80::host.clear();
  cargo80::load.clear();
  if (!f.blueprints) return;
  static std::map<unsigned, State> units;
  for (auto i = units.begin(); i != units.end();)
    if (tick < i->second.seen || tick - i->second.seen > 2) i = units.erase(i);
    else ++i;
  auto name = [&](const FrameUnit& u) -> std::string { return u.blueprint < f.blueprints->size() ? (*f.blueprints)[u.blueprint] : ""; };
  for (auto& h : f.units) {
    if (h.boneCount == 1 && f.bones[h.firstBone].position[1] == -2016.f) continue;
    if (!h.Seen() || h.dead || h.beingBuilt || h.fractionComplete < 1) continue;
    auto kind = name(h);
    if (kind != "urb0101" && kind != "urb0201" && kind != "urb0301" && kind != "zrb9501" && kind != "zrb9601") continue;
    if (h.boneCount == 1 && f.bones[h.firstBone].position[1] == -1906.f) {
      units.erase(h.id);
      continue;
    }
    auto& s = units[h.id];
    FrameUnit* job = nullptr;
    FrameUnit* exit = nullptr;
    int hits = 0;
    const Vec3 centre = deck(h, {0, .3426f, .2f});
    const float x = centre.x, z = centre.z;
    for (auto& a : f.units) {
      if (a.dead || !a.Seen() || a.Army() != h.Army() || (!cargo80::pick(name(a)) && name(a) != "url0107")) continue;
      if (a.id == s.id) exit = &a;
      if (a.fractionComplete < 1 && std::abs(localOf(a, h).x) < .05f && std::abs(localOf(a, h).z - .2f) < .05f) {
        job = &a;
        ++hits;
      }
    }
    if (hits > 1) {
      units.erase(h.id);
      continue;
    }
    if (job) {
      if (s.id != job->id || s.stop >= 0 || job->fractionComplete < s.progress - .01f) {
        s = State{};
        s.id = job->id;
      }
      // BlendUnits has interpolated the product on this exact draw frame.
      s.progress = job->fractionComplete;
      s.frame = 1 + 249 * std::clamp(s.progress, 0.f, 1.f);
      const float t = s.frame;
      const float up = -.0486f + .273f * Step(t, 119, 135) - .2244f * Step(t, 165, 179);
      const float forward = 1.385f * (1 - Step(t, 135, 165));
      int cargo = cargo80::pick(name(*job));
      if (cargo) {
        cargo80::host[h.id] = cargo;
        cargo80::load[job->id + 1] = t;
      }
      if (!cargo && t < 179) {
        auto rig = [&](uint32_t& start, uint32_t& count) {
          std::vector<FrameBone> bones(f.bones.begin() + start, f.bones.begin() + start + count);
          auto it = std::lower_bound(bones.begin(), bones.end(), 5u, [](const FrameBone& b, unsigned i) { return b.bone < i; });
          if (it == bones.end() || it->bone != 5) {
            FrameBone torso;
            torso.bone = 5;
            torso.position[1] = .342113f;
            torso.position[2] = -.055535f;
            it = bones.insert(it, torso);
          }
          it->position[1] += up;
          it->position[2] += forward;
          start = (uint32_t)f.bones.size();
          count = (uint32_t)bones.size();
          f.bones.insert(f.bones.end(), bones.begin(), bones.end());
        };
        rig(job->firstBone, job->boneCount);
        rig(job->nextFirstBone, job->nextBoneCount);
      }
      pose(*job, centre, aim(h));
      job->fractionComplete = cargo ? (.012f + .985f * Step(t, 65, 238)) : std::clamp((t - 40) / 62.f, 0.f, .997f);
      if (t < 47) job->dead = true;
    } else if (exit && exit->fractionComplete >= 1 && s.id) {
      if (s.finish < 0) s.finish = tick;
      if (s.move < 0 && std::hypot(exit->position[0] - x, exit->position[2] - z) > .005) s.move = tick;
      s.frame = s.move < 0 ? 250 + 38 * std::clamp(float((tick - s.finish) / 4.), 0.f, 1.f) : 289 + 122 * std::clamp(float((tick - s.move) / 13.), 0.f, 1.f);
      if (s.frame >= 411) s = State{};
    } else if (s.id) {
      if (s.stop < 0) {
        s.stop = tick;
        s.from = s.frame;
      }
      s.frame = 1 + (s.from - 1) * (1 - Step(float(tick - s.stop), 0, 13));
      if (tick - s.stop >= 13) s = State{};
    }
    s.seen = tick;
    if (!s.id) continue;
    current[h.id] = {(s.frame - 1) / 432.f, s.stop >= 0};
  }
}

// air and naval production, deploy, cancel
struct Run {
  unsigned product = 0;
  const Row* row = nullptr;
  float phase = 0, start = 0, progress = 0;
  double done = -1, abort = -1, seen = -1;
  int sign = 1;
};
void produce(Frame& f, double tick) {
  docks.clear();
  basin.clear();
  struct Release {
    unsigned product;
    double start, seen, up = -1;
  };
  static std::map<unsigned, Release> launches;
  for (auto i = launches.begin(); i != launches.end();)
    if (tick < i->second.seen || tick > i->second.seen + 2) i = launches.erase(i);
    else ++i;
  if (!f.blueprints) return;
  static std::map<unsigned, Run> runs;
  for (auto i = runs.begin(); i != runs.end();)
    if (tick < i->second.seen || tick > i->second.seen + 2) i = runs.erase(i);
    else ++i;
  auto name = [&](const FrameUnit& u) -> std::string { return u.blueprint < f.blueprints->size() ? (*f.blueprints)[u.blueprint] : ""; };
  for (auto& h : f.units) {
    if (!h.Seen() || h.dead || h.beingBuilt || h.fractionComplete < 1) continue;
    auto type = name(h);
    if (type.size() != 7 || type[2] != 'b' || (type[6] != '2' && type[6] != '3')) continue;
    bool air = type[6] == '2';
    const float dx75 = air ? 0.f : -3.f, dz75 = air ? 0.f : -.7168f;
    auto& s = runs[h.id];
    FrameUnit* job = nullptr;
    FrameUnit* departing = nullptr;
    const Row* chosen = nullptr;
    int matches = 0;
    for (auto& a : f.units) {
      if (a.dead || !a.Seen() || a.Army() != h.Army() || a.id == h.id) continue;
      if (a.id == s.product) departing = &a;
      if (a.fractionComplete >= 1 || std::fabs(localOf(a, h).x - dx75) > .086f || std::fabs(localOf(a, h).z - dz75) > .086f) continue;
      auto id = name(a);
      for (const auto& r : rows)
        if (type == r.host && id == r.unit) {
          chosen = &r;
          job = &a;
          ++matches;
          break;
        }
    }
    if (matches > 1) {
      runs.erase(h.id);
      continue;
    }
    if (job) {
      if (s.product != job->id || s.abort >= 0 || s.done >= 0 || s.progress > job->fractionComplete + .01f) {
        s = Run{};
        s.row = chosen;
        s.product = job->id;
        const auto oq = Mul(Conjugate(aim(h)), aim(*job));
        if (air && oq.y * oq.w < -.2f) s.sign = -1;
      }
      s.progress = std::clamp(job->fractionComplete, 0.f, 1.f);
    }
    if (!air && !job && departing && departing->id == s.product && departing->fractionComplete >= 1 && s.row && name(*departing) == s.row->unit && s.done < 0 &&
        s.abort < 0)
      launches[h.id] = {departing->id, tick, tick, -1};
    if (!air && launches.count(h.id)) {
      auto& q = launches.at(h.id);
      q.seen = tick;
      const FrameUnit* hull = nullptr;
      for (auto& a : f.units)
        if (a.id == q.product && !a.dead && a.Seen()) {
          hull = &a;
          break;
        }
      float t3 = (type == "urb0303" || type == "zrb9603") ? 1.f : 0.f;
      float age = float(tick - q.start);
      float x0 = hull ? localOf(*hull, h).x - dx75 : 0, z0 = hull ? localOf(*hull, h).z - dz75 : 0;
      float clear = 9.f + 5.f * t3;
      if (q.up < 0 && (!hull || std::abs(z0) > clear || std::abs(x0) > clear + 4 || job)) q.up = tick;
      float k = Step(age, 0, 12) * (q.up < 0 ? 1.f : 1.f - Step(float(tick - q.up), 0, 19));
      if (hull && name(*hull) == "urs0203") k = 0.f;
      basin[h.id] = k;
      if (q.up >= 0 && tick - q.up >= 19) launches.erase(h.id);
    }
    if (!s.row) continue;
    const auto& r = *s.row;
    const float stop = float(r.frames) - (air ? 57.f : 54.f);
    if (job) {
      s.phase = stop * s.progress;
      const auto pos = deck(h, {s.sign * r.sample(s.phase, 0), r.sample(s.phase, 1), s.sign * r.sample(s.phase, 2)});
      const auto q = air ? Mul(aim(h), Quat{0, s.sign * .70710678f, 0, .70710678f}) : aim(h);
      pose(*job, pos, q);
      // Use the actual output's wire frame on the early lift and a complete skin by release.
      const float u = s.phase - (r.frames - 192);
      job->fractionComplete = .012f + .987f * Step(u, 1.f, 106.f);
    } else if (departing && departing->fractionComplete >= 1 && s.abort < 0) {
      if (s.done < 0) s.done = tick;
      float elapsed = float(tick - s.done);
      s.phase = std::min(float(r.frames + 48), stop + elapsed * 3.6f);
      float w = 1 - Step(elapsed, 0, air ? 5.f : 3.f);
      if (air && w > 0) {
        const auto target = deck(h, {s.sign * r.sample(stop, 0), r.sample(stop, 1), s.sign * r.sample(stop, 2)});
        const auto q = Mul(aim(h), Quat{0, s.sign * .70710678f, 0, .70710678f});
        pose(*departing, xyz(*departing) + (target - deck(h, {0, .855f, 0})) * w, Nlerp(aim(*departing), q, w));
      }
    } else {
      if (s.abort < 0) {
        s.abort = tick;
        s.start = s.phase;
      }
      s.phase = s.start * (1 - Step(float(tick - s.abort), 0, 16));
    }
    s.seen = tick;
    if (s.phase >= r.frames + 48 || (s.abort >= 0 && s.phase <= 0)) {
      runs.erase(h.id);
      continue;
    }
    current[h.id] = {s.phase / (r.frames + 48), s.abort >= 0, true};
    docks[h.id] = {s.row, s.phase, s.product, s.sign, s.abort >= 0 || s.done >= 0};
  }
}
}  // namespace Orders

Frame routed;
bool fresh = false;

}  // namespace

float Step(float v, float a, float b) {
  float x = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}

float DeckOrders::Row::sample(float p, unsigned j) const {
  p = std::clamp(p, 0.f, float(frames - 1));
  int a = (int)p, b = std::min(a + 1, (int)frames - 1);
  return track[a][j] + (p - a) * (track[b][j] - track[a][j]);
}

int cargo80::pick(const std::string& id) {
  if (id == "url0202") return 1;
  if (id == "url0303") return 2;
  if (id == "url0105") return 3;
  if (id == "url0208") return 4;
  if (id == "url0309") return 5;
  return 0;
}

bool Load(const std::string& folder) {
  on = false;
  std::string why;
  if (!LoadStages(folder, &why) || !LoadContacts(folder, &why) || !LoadLibrary(folder, &why)) {
    known.clear(), rows.clear(), library = Library{};
    printf("render: factory flow: off: %s (in %s)\n", why.c_str(), folder.c_str());
    return false;
  }
  on = true;
  printf("render: factory flow: on (%zu meshes tagged, %zu product tracks, 4 upgrade tables from %s)\n", known.size(), rows.size(), folder.c_str());
  return true;
}

bool TagVertices(const std::string& standing, int64_t vertexCount, const char* vertices, std::string* tagged) {
  // Tag unused bytes after the rigid bone index during upload for precisely matched structure meshes.
  bool hashed = false;
  uint64_t key = 0;
  for (const Known& seq : known) {
    if (seq.length != standing.size() || vertexCount != seq.n) continue;
    if (!hashed) {
      key = 14695981039346656037ull;
      for (unsigned char ch : standing) key = (key ^ ch) * 1099511628211ull;
      hashed = true;
    }
    if (key != seq.fnv) continue;
    FILE* fp = std::fopen(layersPath.c_str(), "rb");
    if (!fp) return false;
    std::vector<float> data(seq.n);
    std::fseek(fp, static_cast<long>(seq.where), SEEK_SET);
    const bool ok = std::fread(data.data(), sizeof(float), data.size(), fp) == data.size();
    std::fclose(fp);
    if (!ok) return false;
    tagged->assign(vertices, static_cast<size_t>(68) * seq.n);
    for (unsigned i = 0; i < seq.n; ++i) {
      unsigned tag = (unsigned)data[i];
      unsigned char tags[3] = {(unsigned char)(173 + tag), (unsigned char)((data[i] - tag) * 255.f + .5f), 0};
      std::memcpy(tagged->data() + static_cast<size_t>(68) * i + 65, tags, 3);
    }
    return true;
  }
  return false;
}

void Route(const Frame& frame, double tick) {
  routed = frame;
  Delivery::draw(routed, tick);
  Orders::draw(routed, tick);
  Orders::produce(routed, tick);
  fresh = true;
}

const Frame& Routed(const Frame& frame, double tick) {
  if (!fresh) Route(frame, tick);
  fresh = false;
  return routed;
}

bool BuildRows(const std::vector<ModelBone>& bones, const Pose& pose, bool glows, float* out) {
  static const float identity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
  // an air or naval factory's upgrade (Delivery's -2016 mark): its bones at rest, its parts' glows carrying the cut
  if (pose.nowCount == 1 && pose.now[0].bone == 0 && pose.now[0].position[1] == -2016.f && glows) {
    int pattern = int(pose.now[0].position[2]);
    bool sea = pattern & 2;
    float* g = out + bones.size() * 12;
    for (size_t i = 0; i < bones.size(); ++i) {
      const auto& n = bones[i].name;
      std::copy(identity, identity + 12, out + 12 * i);
      int group = 0;
      if (n.find("f0") == 0 || n.find("f1") == 0) {
        if (sea) {
          int j = int(i);
          while (j > 0) {
            auto& label = bones[j].name;
            if (label.find("bow_builder") != std::string::npos) {
              group = 1;
              break;
            }
            if (label.find("stern_builder") != std::string::npos) {
              group = 2;
              break;
            }
            if (bones[j].parent >= j) break;
            j = bones[j].parent;
          }
        } else if (n.find("rotor") == std::string::npos && n.find("sequence") == std::string::npos && n.find("leaf_carrier") == std::string::npos &&
                   n.find("launch_elevator") == std::string::npos && n.find("sled") == std::string::npos && n.find("ram") == std::string::npos &&
                   (n.find("_head") != std::string::npos || n.find("seam_carriage") != std::string::npos || n.find("boom") != std::string::npos ||
                    n.find("gripper") != std::string::npos || n.find("wrist") != std::string::npos))
          group = 1;
      }
      g[i] = -float(16 + pattern + group * 8) - .5f * pose.now[0].position[0];
    }
    return true;
  }
  // a land factory's upgrade (Delivery's bone 71 at -1906): the receiver's bones from its motion table (PrivateUpgrade)
  if (bones.size() <= 71 || pose.nowCount != 1 || pose.now[0].bone != 71 || pose.now[0].position[1] != -1906.f) return false;
  std::string n = bones.back().name;
  std::transform(n.begin(), n.end(), n.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
  auto prefix = [&](const char* q) { return n.find(q) == 0; };
  int slot = prefix("transfer_urb0201_") ? 0 : prefix("transfer_zrb9501_") ? 1 : prefix("transfer_urb0301_") ? 2 : prefix("transfer_zrb9601_") ? 3 : -1;
  auto glowsLit = [&] {  // (its glows as MeshRenderer::BuildRows would set them at rest: else the buffer's old contents)
    if (glows) std::fill(out + bones.size() * 12, out + bones.size() * 12 + (bones.size() + 3) / 4 * 4, 1.f);
    return true;
  };
  if (slot < 0 || library.widths[slot] + 71 != bones.size()) {
    // (the fork stopped the program here; a model without its table stands at rest)
    for (size_t i = 0; i < bones.size(); ++i) std::copy(identity, identity + 12, out + 12 * i);
    return glowsLit();
  }
  for (int i = 0; i < 71; ++i) std::copy(identity, identity + 12, out + i * 12);
  int stride = library.widths[slot] * 12;
  float at = std::clamp(pose.now[0].position[0] * 144.f, 0.f, 144.f);
  int key = std::min(143, int(at));
  const float* from = library.rows[slot].data() + stride * key;
  for (int k = 0; k < stride; ++k) out[71 * 12 + k] = from[k] + (at - key) * (from[stride + k] - from[k]);
  return glowsLit();  // [factoryflow] (the fork left them unwritten)
}

// ---- the shader parts (the fork's, in mesh_renderer.cpp's kShader and build_effects.cpp's kBuildShaderBlock) ----

namespace {

enum class How { Before, After, Replace };
struct Cut {
  const char* anchor;  // found once in the source; Before / After: the lines it lies on; Replace: whole lines
  const char* text;    // whole lines
  How how;
  bool build;          // in the remastered build look's block: only where that block is
};

const Cut kCuts[] = {
    {"  nointerpolation float glow : TEXCOORD11;", R"hlsl(  nointerpolation float panel : TEXCOORD12;  // [factoryflow] when a tagged plate is welded in (-1: not tagged)
)hlsl",
     How::After, false},
    {"VOut VS(VIn i, uint instance : SV_InstanceID) {", R"hlsl(// [factoryflow] The two actual endpoint models share a moving cut surface during this private preview.
float Refit16(VOut i) {
 if(i.glow>-15) return 0;
 float a=-i.glow; uint flags=(uint)floor(a)-16; float t=1+128*frac(a);
 bool incoming=(flags&1)!=0,sea=(flags&2)!=0,big=(flags&4)!=0;
 uint group=flags/8;
 float3 q=i.rest;
 float cut=0,field=0;
 if(!sea && group==1){
   float z=q.y-3.92*(incoming?1-smoothstep(47,64,t):smoothstep(2,16,t));
   clip(z-.762);return 1-smoothstep(.02,.07,z-.762);
 }
 if(sea && group>0){
    float z=q.y-(big?9.38:5.8)*(incoming?1-smoothstep(48,64,t):smoothstep(1,13,t));
    clip(z-.81);return 1-smoothstep(.006,.068,z-.81);
 }else if(sea){
   field=abs(q.z+.717)+q.y*.63+.118*abs(q.x+3);
   cut=lerp(-1.77,big?13.:9.,smoothstep(11,53,t));
 }else{
   field=abs(q.x)+.44*abs(q.z)+.285*q.y;
   cut=lerp(-.18,5.85,smoothstep(16,53,t));
 }
 float d=(field-cut)*(incoming?-1:1);
 clip(d-(incoming?.00001:0));
 return 1-smoothstep(.005,sea?.078:.038,d);
}
)hlsl",
     How::Before, false},
    {"    p.xyz += float3(0, -0.8, 0.6) * sag;\n  }", R"hlsl(  // [factoryflow] an upgrading air or naval factory's parts lowered (and a big shipyard's bow and stern parted) along the cut
  if(kind13.x>.5 && n.bones.x>=0){
    uint index16=(uint)n.bones.x+(uint)(kind13.x+.5)*3+i.bones.x/4;
    float mark=boneRows[index16][i.bones.x%4];
    if(mark<=-16){
     float k=max(length(n.row0.xyz),.0001);
     float t=1+128*frac(-mark); uint state=(uint)floor(-mark)-16;
     bool incoming=(state&1)!=0,sea=(state&2)!=0,big=(state&4)!=0;uint group=state/8;
     if(!sea && group==1)p.y-=3.92*(incoming?1-smoothstep(47,64,t):smoothstep(2,16,t))/k;
     if(sea){
      bool fore=group==1||(group==0&&i.position.x*k>-2.94);
      if(big)p.x+=(fore?1.08:-1.69)*(smoothstep(5,25,t)-(incoming?1:0))/k;
      if(group>0)p.y-=(big?9.38:5.8)*(incoming?1-smoothstep(48,64,t):smoothstep(1,13,t))/k;
     }
    }
  }
)hlsl",
     How::After, false},
    {"  o.world = float3(dot(n.row0, p), dot(n.row1, p), dot(n.row2, p));", R"hlsl(  // [factoryflow] a product carried on a land deck (its frame in its snow, -10 - frame): its tagged section lifted and carried
  float frame80=-10-n.wear.w;
  bool held80=frame80>=1 && frame80<=251 && n.color.a<.999 && i.bones.w==0 && i.bones.y>173 && i.bones.y<=178;
  if(held80){
    float3 hub=float3(0,0,0);
    if(i.bones.y==174)hub=float3(0.0000000,0.2573000,-0.2722000);
    if(i.bones.y==175)hub=float3(0.0683000,1.0940000,0.1765000);
    if(i.bones.y==176)hub=float3(0.0000000,0.1033000,-0.1475000);
    if(i.bones.y==177)hub=float3(0.0000000,0.1241000,-0.1730000);
    if(i.bones.y==178)hub=float3(0.0000000,0.2048000,-0.0990000);

    float lift=-.0486+.273*smoothstep(119.,135.,frame80)-.2244*smoothstep(165.,179.,frame80);
    float3 pos=float3(0,.39642+lift,-.01604+1.385*(1-smoothstep(135.,165.,frame80)));
    float k=max(length(n.row0.xyz),.00001);
    float drop=smoothstep(183.,209.,frame80);
    p.xyz=lerp(i.position+(pos-hub)/k,p.xyz,drop);
  }
)hlsl",
     How::Before, false},
    {"  o.wear = n.wear;", R"hlsl(  o.panel = -1;  // [factoryflow]
  if (i.bones.y >= 173 && i.bones.y <= 178 && i.bones.w == 0) o.panel = i.bones.z / 255.f;
  if(frame80>=1 && frame80<=251 && n.color.a<.999){
    o.wear.w=-1;
    o.color.a=held80?.012+.985*smoothstep(48.,112.,frame80):.012+.985*smoothstep(167.,239.,frame80);
  }
)hlsl",
     How::After, false},
    {"#define BuildSolid(whose, f, shape, work) RemasteredBuildSolid(whose, f, shape, i.rest, aeonBuild, aeonBuildMore, work)\n",
     "#define BuildSolid(whose, f, shape, work) RemasteredBuildSolid(whose, f, shape, i.rest, i.panel, aeonBuild, aeonBuildMore, work)  // [factoryflow]\n", How::Replace, false},
    {"void ShadowPS(VOut i) {", "  float frontier = Refit16(i);  // [factoryflow]\n", How::After, false},
    {"float4 DepthPS(VOut i) : SV_Target {", "  float frontier = Refit16(i);  // [factoryflow]\n", How::After, false},
    {"float4 Shade(VOut i, bool front) {", "  float frontier = Refit16(i);  // [factoryflow]\n", How::After, false},
    {"  spec.b *= i.glow;  // [machinery] (a lit piece pulsing with its lamp)\n",
     "  spec.b *= i.glow < 0 ? 1 : i.glow;  // [machinery] (a lit piece pulsing with its lamp; [factoryflow] below 0: the cut's code)\n", How::Replace, false},
    {"    solid = BuildSolid(faction, i.color.a, i.shape, work);", R"hlsl(    if(faction==2 && i.panel>=0 && solid<=0) {  // [factoryflow] a tagged Cybran plate not yet welded in: its traced lines
      float3 dir=normalize(cameraPosition-i.world);
      float facing=abs(dot(vertexNormal,dir));
      float rim=pow(saturate(1-facing),3.0);
      float engraving=saturate(length(nxy)*1.7);
      float traced=saturate(1+9*(i.color.a-i.panel-.045*saturate(i.shape.y)));
      float zone=.62+traced*.52;
      float3 copper=float3(1,.102,.029);
      work=work*(.49+.35*facing)+float3(.92,.086,.021)*rim*zone*.35+
          copper*zone*(engraving*.043+.014*(1-saturate(occlusion)))+
          float3(.007,.013,.024)*(.24+.76*saturate(dot(vertexNormal,float3(.34,.83,-.43))))*occlusion;
    }
)hlsl",
     How::After, false},
    {"    float3 lit = ModernLight(base, metallic, roughness, occlusion, emission", "    emission += frontier * float3(2, .17, .025);  // [factoryflow] (the cut's edge glows)\n",
     How::Before, false},
    // the remastered build look's (build_effects.cpp)
    {"float RemasteredBuildSolid(int faction, float f, float3 shape, float3 rest, float4 aeonLook, float4 aeonMore, out float3 work) {\n",
     "float RemasteredBuildSolid(int faction, float f, float3 shape, float3 rest, float panel, float4 aeonLook, float4 aeonMore, out float3 work) {  // [factoryflow] (panel)\n", How::Replace, true},
    {"    float since = f * 1.08 - CloudHash(floor(cp) + 3.1);", R"hlsl(    if(panel>=0){  // [factoryflow] a tagged plate: welded in at its own time (the section reveal), its lines traced before
      float weld = f-panel-.045*saturate(shape.y);
      float spark=1-smoothstep(.0,.009,abs(weld));
      float heat=saturate(1-weld/.065);
      // Filter each family in screen pixels. Fade away subpixel repeats and nearly parallel faces.
      float3 axis=float3((shape.x+shape.z)*10.0,shape.y*13.0,(shape.x-shape.z)*10.0);
      float3 dx=ddx(axis),dy2=ddy(axis);
      float3 pitch=max(sqrt(dx*dx+dy2*dy2),.000001);
      float3 dist=abs(frac(axis+.5)-.5)/pitch;
      float3 weight=(1-smoothstep(.22,.5,pitch))*smoothstep(.001,.008,pitch);
      float3 core=(1-smoothstep(.08,.98,dist))*weight;
      float3 edge=(1-smoothstep(.28,2.3,dist))*weight;
      float3 minor=(1-smoothstep(.03,.78,abs(frac(axis*3+.5)-.5)/(pitch*3)))*weight*(1-smoothstep(.09,.16,pitch));
      if(weld>0){
        work=float3(1,.068,.024)*heat*.73 + float3(1,.45,.21)*spark*2.9;
        return 1;
      }
      float trace=saturate(1+11*weld);
      float joints=max(core.x*core.y,core.z*core.y);
      float rails=max(core.y,max(core.x,core.z)*.78);
      float bloom=max(edge.y,max(edge.x,edge.z));
      float sweep=abs(frac(shape.y*.93-f*3.0+.16)-.5);
      float scan=1-smoothstep(.0,.027,sweep);
      float3 plane=cross(ddx(rest),ddy(rest));
      plane=abs(plane)*rsqrt(max(dot(plane,plane),1e-17));
      float facing=.20+.62*plane.y+.31*plane.z;
      float3 shell=float3(.003,.007,.011)*(.5+facing*1.6);
      float pulse=.75+.25*sin(68*panel+time*(1-buildStill)*2.1);
      float3 lines=float3(1,.069,.019)*(rails*.58+bloom*.12+.12*max(minor.x,minor.z)+.04*minor.y);
      work=shell+lines*(.68+.67*trace+.56*scan)+float3(1,.36,.10)*(joints*.72+scan*(.06+.52*rails)+trace*pulse*.09+spark*1.5);
      return 0;
    }
)hlsl",
     How::After, true},
};

size_t Count(const std::string& s, const char* what) {
  size_t n = 0;
  for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
  return n;
}

}  // namespace

bool SpliceShaders(std::string* source) {
  std::string s = *source;
  s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());  // (the places by their lines, whatever the files' line ends)
  int builds = 0, buildCuts = 0;
  for (const Cut& c : kCuts) {
    buildCuts += c.build ? 1 : 0;
    const size_t n = Count(s, c.anchor);
    if (n == 0 && c.build) continue;
    if (n != 1) {
      printf("render: factory flow: the models' shader has %zu places for \"%.60s\"\n", n, c.anchor);
      return false;
    }
    builds += c.build ? 1 : 0;
    const size_t at = s.find(c.anchor);
    const std::string text = std::string("#ifdef FACTORY_FLOW\n") + c.text + "#endif\n";
    if (c.how == How::Replace) {
      s.replace(at, std::strlen(c.anchor), std::string("#ifdef FACTORY_FLOW\n") + c.text + "#else\n" + c.anchor + "#endif\n");
    } else if (c.how == How::Before) {
      const size_t line = s.rfind('\n', at);
      s.insert(line == std::string::npos ? 0 : line + 1, text);
    } else {
      const size_t end = s.find('\n', at + std::strlen(c.anchor));
      if (end == std::string::npos) return false;
      s.insert(end + 1, text);
    }
  }
  if (builds != 0 && builds != buildCuts) {
    printf("render: factory flow: the build look's shader has only %d of its %d places\n", builds, buildCuts);
    return false;
  }
  s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
  *source = "#define FACTORY_FLOW 1\n" + s;
  return true;
}

}  // namespace factory_flow
}  // namespace render
