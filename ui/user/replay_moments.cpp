#include "user/replay_moments.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include "core/hostfs.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace moho::ui {
namespace {
const char kHeader[] = "FA Remastered replay moments 1";

// The fields of a line, parted by tabs (an empty one counts).
std::vector<std::string> Fields(const std::string& line) {
  std::vector<std::string> out;
  size_t at = 0;
  for (;;) {
    const size_t end = line.find('\t', at);
    out.push_back(line.substr(at, end == std::string::npos ? std::string::npos : end - at));
    if (end == std::string::npos) return out;
    at = end + 1;
  }
}

bool Whole(const std::string& s, long long least, long long most, long long* out) {
  if (s.empty() || s.size() > 18) return false;
  char* rest = nullptr;
  *out = std::strtoll(s.c_str(), &rest, 10);
  return *rest == '\0' && *out >= least && *out <= most;
}

// (nine digits: a float comes back as it was, bit for bit)
std::string Text(float v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.9g", static_cast<double>(v));
  return b;
}
bool Number(const std::string& s, float* out) {
  if (s.empty()) return false;
  char* rest = nullptr;
  *out = std::strtof(s.c_str(), &rest);
  return *rest == '\0' && std::isfinite(*out);
}

bool KindOf(const std::string& name, Moment::Kind* out) {
  for (int k = Moment::CommanderDied; k <= Moment::GameEnded; ++k)
    if (name == MomentKindName(static_cast<Moment::Kind>(k))) return *out = static_cast<Moment::Kind>(k), true;
  return false;
}

std::string ModsLine(std::vector<std::string> mods) {  // (their order says nothing: the replay's header has the order)
  std::sort(mods.begin(), mods.end());
  std::string out;
  for (const std::string& m : mods) out += (out.empty() ? "" : " ") + m;
  return out;
}
}  // namespace

std::string MomentsFile(const std::string& userDir, const std::string& digest) {
  if (userDir.empty() || digest.empty()) return std::string();
  std::string name;
  for (char ch : digest) name += (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ? ch : '_';
  return userDir + "/replay_moments/" + name + ".txt";
}

std::string FormatMoments(const std::string& digest, int rules, const std::vector<std::string>& mods, const KeptMoments& kept) {
  std::string out = std::string(kHeader) + "\n";
  out += "replay\t" + digest + "\nrules\t" + std::to_string(rules) + "\nmods\t" + ModsLine(mods) + "\narmies\t" + std::to_string(kept.armies) + "\nend\t" +
         std::to_string(kept.lastTick) + "\n";
  for (const Moment& m : kept.moments)
    out += "moment\t" + std::to_string(m.tick) + "\t" + MomentKindName(m.kind) + "\t" + std::to_string(m.army) + "\t" + Text(m.pos.x) + "\t" + Text(m.pos.y) +
           "\t" + Text(m.pos.z) + "\t" + m.unit + "\t" + std::to_string(m.entity) + "\n";
  const size_t lists = kept.fights.size(), buckets = lists ? kept.fights[0].size() : 0;
  out += "buckets\t" + std::to_string(lists) + "\t" + std::to_string(buckets) + "\n";
  for (size_t a = 0; a < lists; ++a)
    for (size_t i = 0; i < kept.fights[a].size(); ++i) {  // (only those with something in them)
      const FightBucket& b = kept.fights[a][i];
      if (b.damage == 0 && b.hits == 0 && b.deaths == 0) continue;
      out += "fight\t" + std::to_string(a) + "\t" + std::to_string(i) + "\t" + Text(b.damage) + "\t" + std::to_string(b.hits) + "\t" + std::to_string(b.deaths) + "\n";
    }
  return out + "whole\n";
}

bool ParseMoments(const std::string& text, const std::string& digest, int rules, const std::vector<std::string>& mods, uint32_t beats, KeptMoments* out, std::string* why) {
  KeptMoments kept;
  size_t at = 0, line = 0;
  bool replay = false, byRules = false, byMods = false, armies = false, ends = false, sized = false, whole = false;
  auto bad = [&](const std::string& what) { return *why = what + " (line " + std::to_string(line) + ")", false; };
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    std::string one = text.substr(at, end - at);
    at = end + 1;
    ++line;
    if (!one.empty() && one.back() == '\r') one.pop_back();
    if (line == 1) {
      if (one != kHeader) return bad("not a file of a replay's moments");
      continue;
    }
    if (whole) return bad("something after its end");
    const std::vector<std::string> f = Fields(one);
    long long n[4] = {0, 0, 0, 0};
    if (f[0] == "replay" && f.size() == 2) {
      if (f[1] != digest) return bad("it belongs to another replay");
      replay = true;
    } else if (f[0] == "rules" && f.size() == 2) {
      if (f[1] != std::to_string(rules)) return bad("made by other rules (" + f[1] + ", now " + std::to_string(rules) + ")");
      byRules = true;
    } else if (f[0] == "mods" && f.size() == 2) {
      if (f[1] != ModsLine(mods)) return bad("made with other mods");
      byMods = true;
    } else if (f[0] == "armies" && f.size() == 2 && !armies && Whole(f[1], 1, 100, &n[0])) {
      kept.armies = static_cast<int>(n[0]), armies = true;
    } else if (f[0] == "end" && f.size() == 2 && !ends && Whole(f[1], 1, static_cast<long long>(std::min(beats, 100000000u)), &n[0])) {
      kept.lastTick = static_cast<int>(n[0]), ends = true;
    } else if (f[0] == "moment" && f.size() == 9 && armies && ends) {
      Moment m;
      if (!Whole(f[1], 0, kept.lastTick, &n[0]) || !KindOf(f[2], &m.kind) || !Whole(f[3], -1, kept.armies - 1, &n[1]) || !Number(f[4], &m.pos.x) ||
          !Number(f[5], &m.pos.y) || !Number(f[6], &m.pos.z) || !Whole(f[8], 0, 0xffffffffll, &n[2]))
        return bad("a moment that cannot be read");
      m.tick = static_cast<int>(n[0]), m.army = static_cast<int>(n[1]), m.unit = f[7], m.entity = static_cast<uint32_t>(n[2]);
      if (!kept.moments.empty() && m.tick < kept.moments.back().tick) return bad("a moment out of order");
      kept.moments.push_back(std::move(m));
    } else if (f[0] == "buckets" && f.size() == 3 && armies && ends && !sized) {
      const long long whole = kept.lastTick / kFightBucketTicks + 1;
      if (!Whole(f[1], kept.armies + 1, kept.armies + 1, &n[0]) || !Whole(f[2], whole, whole, &n[1])) return bad("a wrong number of buckets");
      std::vector<FightBucket> empty(static_cast<size_t>(n[1]));
      for (size_t i = 0; i < empty.size(); ++i) empty[i].tick0 = static_cast<int>(i) * kFightBucketTicks;
      kept.fights.assign(static_cast<size_t>(n[0]), empty);
      sized = true;
    } else if (f[0] == "fight" && f.size() == 6 && sized) {
      float damage = 0;
      if (!Whole(f[1], 0, static_cast<long long>(kept.fights.size()) - 1, &n[0]) || !Whole(f[2], 0, static_cast<long long>(kept.fights[0].size()) - 1, &n[1]) ||
          !Number(f[3], &damage) || !Whole(f[4], 0, 0x7fffffffll, &n[2]) || !Whole(f[5], 0, 0x7fffffffll, &n[3]))
        return bad("a bucket that cannot be read");
      FightBucket& b = kept.fights[static_cast<size_t>(n[0])][static_cast<size_t>(n[1])];
      b.damage = damage, b.hits = static_cast<int>(n[2]), b.deaths = static_cast<int>(n[3]);
    } else if (one == "whole") {
      whole = true;
    } else {
      return bad("a line that cannot be read");
    }
  }
  if (!replay || !byRules || !byMods || !sized || !whole) return bad("cut short");
  *out = std::move(kept);
  return true;
}

bool LoadMoments(const std::string& file, const std::string& digest, int rules, const std::vector<std::string>& mods, uint32_t beats, KeptMoments* out, std::string* why) {
  why->clear();
  if (file.empty() || !hostfs::IsFile(file)) return false;
  const auto text = hostfs::ReadFile(file);
  if (!text) return *why = "it cannot be read", false;
  return ParseMoments(*text, digest, rules, mods, beats, out, why);
}

bool SaveMoments(const std::string& file, const std::string& digest, int rules, const std::vector<std::string>& mods, const KeptMoments& kept, size_t most,
                 std::string* why) {
  namespace fs = std::filesystem;
  auto path = [](const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); };
  const size_t slash = file.find_last_of('/');
  if (slash == std::string::npos) return *why = "no folder for it", false;
  const std::string folder = file.substr(0, slash), part = file + ".part";
  std::error_code ec;
  fs::create_directories(path(folder), ec);
  if (!hostfs::WriteFile(part, FormatMoments(digest, rules, mods, kept), true) || !hostfs::RenameOver(part, file)) {
    fs::remove(path(part), ec);
    return *why = "cannot write " + hostfs::DisplayPath(file), false;
  }
  // (the oldest go: the files of this folder that are named as ours alone)
  std::vector<std::pair<int64_t, std::string>> all;
  for (const std::string& name : hostfs::Glob(folder + "/*.txt"))
    if (name.find_first_not_of("0123456789abcdef_") != name.size() - 4) continue;
    else if (const auto st = hostfs::Stat(folder + "/" + name); st && !st->isFolder) all.push_back({st->writeTime, name});
  std::sort(all.begin(), all.end());
  for (size_t i = 0; i + most < all.size(); ++i)
    if (folder + "/" + all[i].second != file) fs::remove(path(folder + "/" + all[i].second), ec);
  return true;
}

void ThreadGivesWay() {
#if defined(_WIN32)
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
#elif defined(__linux__)
  setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);  // (a thread's own on Linux)
#endif
}

}  // namespace moho::ui
