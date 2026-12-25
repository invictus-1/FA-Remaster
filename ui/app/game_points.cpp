// game_points.cpp - see game_points.h (ours).
#include "app/game_points.h"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

#include "core/fpenv.h"
#include "core/hostfs.h"
#include "core/log.h"

namespace moho::ui {

namespace {

constexpr std::string_view kMagic = Vfs::kPartMark;
constexpr uint64_t kMostPoints = 2000000, kMostBytes = 256u << 20;  // (any mod's file may begin so: what it may make us take)

uint32_t Crc(std::string_view b) {
  return static_cast<uint32_t>(crc32(crc32(0, nullptr, 0), reinterpret_cast<const Bytef*>(b.data()), static_cast<uInt>(b.size())));
}

struct Reader {  // numbers of 32 bits one after the other, never past the end
  std::string_view b;
  size_t at = 0;
  bool ok = true;
  uint32_t Next() {
    uint32_t v = 0;
    if (b.size() - at < 4) return ok = false, 0;
    std::memcpy(&v, b.data() + at, 4);
    at += 4;
    return v;
  }
  std::string_view Bytes(uint64_t n) {
    if (b.size() - at < n) return ok = false, std::string_view();
    const std::string_view got = b.substr(at, static_cast<size_t>(n));
    at += static_cast<size_t>(n);
    return got;
  }
};

uint32_t Word(const char* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

void PutWord(char* p, uint32_t v) { std::memcpy(p, &v, 4); }

uint32_t Index(const char* p, uint32_t wide) {
  uint32_t v = 0;
  std::memcpy(&v, p, wide);
  return v;
}

constexpr uint32_t kPoint = 17, kBone = 27;  // words of a record
constexpr uint32_t kNone = 0xFFFFFFFFu;

struct Span {
  uint64_t at = 0, count = 0;
  bool In(uint64_t size, uint64_t bytes) const { return at + count * bytes <= size; }
};

struct Base {
  std::string bytes;
  Span points, bones, triangles;
  uint32_t wide = 2;  // the bytes of an index
};

// Place and the three directions of a point under a move. Each step is a statement of its own: joined, a compiler may round them
// once instead of twice, and the bits would not be those that game_models.py had.
void MovePoint(uint32_t* p, const double* m) {
  for (uint32_t v = 0; v < 4; ++v) {
    float f[3];
    std::memcpy(f, p + v * 3, 12);
    const double x = f[0], y = f[1], z = f[2];
    for (uint32_t r = 0; r < 3; ++r) {
      const double* row = v ? m + 12 + r * 3 : m + r * 4;
      double a = x * row[0];
      const double b = y * row[1];
      const double c = z * row[2];
      a += b;
      a += c;
      if (!v) a += row[3];
      const float got = static_cast<float>(a);
      std::memcpy(p + v * 3 + r, &got, 4);
    }
  }
}

}  // namespace

std::optional<std::string> FillPoints(std::string_view made, const std::function<std::string(const PointsBase&)>& read, std::string* why) {
  const auto bad = [&](const std::string& what) { return *why = what, std::nullopt; };
  if (made.substr(0, kMagic.size()) != kMagic) return bad("not a file of this kind");
  Reader in{made, kMagic.size()};
  const uint32_t full = in.Next(), crc = in.Next(), bases = in.Next(), moves = in.Next();
  if (!in.ok || bases < 1 || bases > 64 || moves > 1024 || full > made.size()) return bad("damaged");
  std::vector<Base> files(bases);
  uint64_t asked = 0;
  for (Base& f : files) {
    PointsBase base;
    base.size = in.Next(), base.crc = in.Next();
    const uint32_t length = in.Next();
    if (!in.ok || length > 1024) return bad("damaged");
    base.path = std::string(in.Bytes(length));
    in.Bytes((4 - length % 4) % 4);
    for (Span* s : {&f.points, &f.bones, &f.triangles}) s->at = in.Next(), s->count = in.Next();
    f.wide = in.Next();
    if (!in.ok || (f.wide != 2 && f.wide != 4) || (asked += base.size) > kMostBytes || !base.path.ends_with(".scm")) return bad("damaged");
    f.bytes = read(base);
    if (f.bytes.size() != base.size || base.size == 0) return bad("this game has no " + base.path + " like the one it was made with");
    if (!f.points.In(f.bytes.size(), kPoint * 4) || !f.bones.In(f.bytes.size(), kBone * 4) || !f.triangles.In(f.bytes.size(), f.wide * 3)) return bad("damaged");
  }
  struct Move {
    uint32_t base;
    Span points, triangles;  // the part of the base's that is moved: `at` is a number here, not a place in the file
    double m[21];
  };
  std::vector<Move> moving(moves);
  uint64_t all = 0;
  for (const Base& f : files) all += f.points.count;
  for (Move& m : moving) {
    m.base = in.Next();
    for (Span* s : {&m.points, &m.triangles}) s->at = in.Next(), s->count = in.Next();
    const std::string_view numbers = in.Bytes(sizeof m.m);
    if (!in.ok || m.base >= bases || !m.points.In(files[m.base].points.count, 1) || !m.triangles.In(files[m.base].triangles.count, 1)) return bad("damaged");
    std::memcpy(m.m, numbers.data(), sizeof m.m);
    all += m.points.count;
  }
  if (all > kMostPoints) return bad("damaged");
  // every point it may lean on: the bases' own, one file after the other, then those of each move
  std::vector<uint32_t> theirs;
  theirs.reserve(static_cast<size_t>(all) * kPoint);
  const auto add = [&](const Base& f, uint32_t words, const Span& s, std::vector<uint32_t>* to) {
    const size_t had = to->size();
    to->resize(had + static_cast<size_t>(s.count) * words);
    if (s.count) std::memcpy(to->data() + had, f.bytes.data() + s.at, static_cast<size_t>(s.count) * words * 4);
    return had;
  };
  for (const Base& f : files) add(f, kPoint, f.points, &theirs);
  const SimFpScope arithmetic;  // (a driver may have left this thread rounding otherwise: the bits would be others)
  for (const Move& m : moving)
    for (size_t r = add(files[m.base], kPoint, {files[m.base].points.at + m.points.at * kPoint * 4, m.points.count}, &theirs); r < theirs.size(); r += kPoint) MovePoint(&theirs[r], m.m);
  std::vector<uint32_t> bones;
  for (const Base& f : files) add(f, kBone, f.bones, &bones);

  std::string out(made.substr(made.size() - full));
  std::string_view on;  // for each of our points the one it leans on
  for (const uint32_t words : {kPoint, kBone}) {
    Span ours;
    ours.at = in.Next(), ours.count = in.Next();
    const std::string_view refs = in.Bytes(ours.count * 4), masks = in.Bytes(ours.count * 4);
    if (!in.ok || !ours.In(out.size(), words * 4)) return bad("damaged");
    const std::vector<uint32_t>& from = words == kPoint ? theirs : bones;
    if (words == kPoint) on = refs;
    for (size_t r = 0; r < ours.count; ++r) {
      const size_t ref = Word(refs.data() + r * 4);
      const uint32_t mask = Word(masks.data() + r * 4);
      if (!ref) continue;
      if (ref > from.size() / words) return bad("damaged");
      char* rec = out.data() + ours.at + r * words * 4;
      for (uint32_t w = 0; w < words; ++w)
        if (mask >> w & 1) PutWord(rec + w * 4, Word(rec + w * 4) + from[(ref - 1) * words + w]);
    }
  }
  Span tris;
  tris.at = in.Next(), tris.count = in.Next();
  const uint32_t wide = in.Next();
  const std::string_view refs = in.Bytes(tris.count * 4);
  if (!in.ok || (wide != 2 && wide != 4) || !tris.In(out.size(), wide * 3)) return bad("damaged");
  if (tris.count) {
    // each place of theirs: the first point that lies there; and the first of ours that leans on one there
    std::vector<uint32_t> place(static_cast<size_t>(all)), first(static_cast<size_t>(all), kNone);
    std::unordered_map<std::string_view, uint32_t> seen;
    seen.reserve(place.size());
    for (uint32_t p = 0; p < place.size(); ++p)
      place[p] = seen.emplace(std::string_view(reinterpret_cast<const char*>(&theirs[size_t{p} * kPoint]), 12), p).first->second;
    for (uint32_t r = 0; r < on.size() / 4; ++r)
      if (const uint32_t ref = Word(on.data() + size_t{r} * 4)) {
        uint32_t& f = first[place[ref - 1]];
        f = std::min(f, r);
      }
    struct Part {
      const Base* f;
      Span own, tris;              // which of the base's
      uint64_t points, triangles;  // how many come before them
    };
    std::vector<Part> parts;
    uint64_t points = 0, triangles = 0;
    const auto part = [&](const Base& f, const Span& own, const Span& of) {
      parts.push_back({&f, own, of, points, triangles});
      points += own.count, triangles += of.count;
    };
    for (const Base& f : files) part(f, {0, f.points.count}, {0, f.triangles.count});
    for (const Move& m : moving) part(files[m.base], m.points, m.triangles);
    static constexpr uint8_t kOrders[6][3] = {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}, {0, 2, 1}, {2, 1, 0}, {1, 0, 2}};
    for (size_t i = 0; i < tris.count; ++i) {
      const uint32_t ref = Word(refs.data() + i * 4);
      if (!ref) continue;
      const uint64_t t = (ref - 1) / 6;
      if (t >= triangles) return bad("damaged");
      const Part& p = *std::prev(std::upper_bound(parts.begin(), parts.end(), t, [](uint64_t v, const Part& q) { return v < q.triangles; }));
      for (uint32_t c = 0; c < 3; ++c) {
        const uint32_t corner = Index(p.f->bytes.data() + p.f->triangles.at + ((p.tris.at + t - p.triangles) * 3 + kOrders[(ref - 1) % 6][c]) * p.f->wide, p.f->wide);
        if (corner < p.own.at || corner - p.own.at >= p.own.count) return bad("damaged");
        const uint32_t base = first[place[static_cast<size_t>(p.points + corner - p.own.at)]];
        if (base == kNone) return bad("damaged");
        char* at = out.data() + tris.at + (i * 3 + c) * wide;
        const uint32_t v = Index(at, wide) + base;
        std::memcpy(at, &v, wide);
      }
    }
  }
  if (in.at + full != made.size() || Crc(out) != crc) return bad("damaged");
  return out;
}

void FillPointsIn(Vfs* vfs) {
  // (MOHO64UI_POINTS_LOG=1: each such file with its time, and whether the program's first thread waited for it)
  static const bool timed = std::getenv("MOHO64UI_POINTS_LOG") != nullptr;
  vfs->SetFiller([vfs, first = std::this_thread::get_id()](const std::string& path, std::string made) -> std::optional<std::string> {
    const auto began = std::chrono::steady_clock::now();
    std::string why = "only models of ours are kept so";
    std::optional<std::string> whole;
    try {
      if (path.starts_with("/preview/") && path.ends_with(".scm"))
        whole = FillPoints(made, [vfs](const PointsBase& b) { return vfs->ReadVersion(b.path, b.size, b.crc).value_or(std::string()); }, &why);
    } catch (const std::exception& e) {  // (no memory: the readers' threads have nobody who would catch it)
      why = e.what();
    }
    if (timed)
      Logf(LogLevel::Info, "moho64ui: put together: %s, %.1f ms, %.1f MB, %s", path.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(),
           whole ? static_cast<double>(whole->size()) / 1048576.0 : 0.0, std::this_thread::get_id() == first ? "on the first thread" : "behind");
    if (!whole) {
      static std::mutex one;
      static std::set<std::string> told;
      const std::lock_guard<std::mutex> lock(one);
      if (told.size() < 1000 && told.insert(path).second) Logf(LogLevel::Warning, "moho64ui: %s cannot be put together: %s", path.c_str(), why.c_str());
    }
    return whole;
  });
}

std::vector<std::string> UnitsWithoutPoints(const Vfs& vfs, const std::string& root) {
  struct Unit {
    std::string id;
    bool bad = false;  // (one it needs is not here)
    bool known = false;  // (this game has at least a file of the name of one of them)
  };
  std::vector<Unit> units;
  std::map<std::string, bool> bases;  // each asked for once
  for (const std::string& name : hostfs::ListDirectory(root)) {
    const auto text = hostfs::ReadFile(root + "/" + name + "/export/moho64/game_points.txt");
    if (!text) continue;
    Unit u;
    for (const char c : name) u.id += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::istringstream lines(*text);
    for (std::string line; std::getline(lines, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      std::istringstream parts(line);
      PointsBase b;
      if (!(parts >> b.size >> b.crc) || !std::getline(parts >> std::ws, b.path) || b.path.empty()) {
        u.bad = u.bad || line.find_first_not_of(" \t\r") != std::string::npos;
        continue;
      }
      const auto [it, first] = bases.try_emplace(b.path + " " + std::to_string(b.size) + " " + std::to_string(b.crc), false);
      if (first) it->second = vfs.HasVersion(b.path, b.size, b.crc);
      u.bad = u.bad || !it->second;
      u.known = u.known || it->second || vfs.Exists(b.path);
    }
    units.push_back(std::move(u));
  }
  std::vector<std::string> without;
  std::string names;
  int other = 0, unknown = 0;
  for (const Unit& u : units)
    if (u.bad) {
      without.push_back(u.id);
      if (u.known) ++other, names += " " + u.id;
      else ++unknown;
    }
  const auto here = std::count_if(bases.begin(), bases.end(), [](const auto& b) { return b.second; });
  if (!units.empty())
    Logf(LogLevel::Info, "moho64ui: %d units' models rest on the game's own: %d of its files they need are here, %d are not", static_cast<int>(units.size()), static_cast<int>(here),
         static_cast<int>(static_cast<std::ptrdiff_t>(bases.size()) - here));
  if (unknown) Logf(LogLevel::Info, "moho64ui: %d units are left out, this game has none of the name (FAF's own, without FAF)", unknown);
  if (other) Logf(LogLevel::Warning, "moho64ui: %d units not filled, the game's own models are drawn for them (this game's files are another version):%s", other, names.c_str());
  return without;
}

}  // namespace moho::ui
