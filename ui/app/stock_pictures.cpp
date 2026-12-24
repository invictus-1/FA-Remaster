// stock_pictures.cpp - see stock_pictures.h (ours).
#ifdef MOHO64UI_WORLD_PICTURE
#include "app/stock_pictures.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <thread>
#include <vector>

#include "app/effect_cards.h"
#include "core/hostfs.h"
#include "core/log.h"
#include "render/dds.h"
#include "render/json.h"

namespace moho::ui {
namespace {

namespace fs = std::filesystem;
using render::JsonValue;

constexpr const char* kList = "/remastered/stock_pictures.json";
constexpr uint64_t kMaker = 1;  // (raised when a step's result changes: every picture is made anew)
constexpr size_t kMarkAt = 32;  // the header's eleven spare numbers: our mark and the key

fs::path Host(const std::string& path) { return fs::path(std::u8string(path.begin(), path.end())); }

uint64_t Hash(uint64_t h, const void* data, size_t size) {  // (FNV-1a, eight bytes a step)
  const auto* p = static_cast<const uint8_t*>(data);
  for (; size >= 8; p += 8, size -= 8) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    h = (h ^ v) * 0x100000001B3ull, h ^= h >> 32;
  }
  for (; size; ++p, --size) h = (h ^ *p) * 0x100000001B3ull;
  return h ^ (h >> 29);
}

void Write(const JsonValue& v, std::string* out) {  // (the recipe as one text, for the key)
  char number[40];
  std::snprintf(number, sizeof number, "%d %.9g ", static_cast<int>(v.kind), v.kind == JsonValue::Bool ? v.boolean : v.number);
  *out += number + v.text + "|";
  for (const JsonValue& i : v.items) Write(i, out);
  for (const auto& [name, m] : v.members) *out += name + "=", Write(m, out);
}

std::string MarkOf(uint64_t key) {
  std::string mark = "FA Remastered   ";
  for (int i = 0; i < 8; ++i) mark.push_back(static_cast<char>(key >> (8 * i)));
  return mark;
}

bool HasMark(const std::string& file, const std::string& mark) {
  std::ifstream in(Host(file), std::ios::binary);
  char head[kMarkAt + 32] = {};
  return in.read(head, sizeof head) && std::memcmp(head, "DDS ", 4) == 0 && std::memcmp(head + kMarkAt, mark.data(), mark.size()) == 0;
}

// Written beside and put in its place whole, so that a start cut off leaves no half a picture.
bool Keep(const std::string& file, const std::string& bytes) {
  std::error_code ec;
  fs::create_directories(Host(file).parent_path(), ec);
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path beside = Host(file + "." + std::to_string(stamp % 1000000007) + ".new");
  {
    std::ofstream out(beside, std::ios::binary);
    if (!out.write(bytes.data(), static_cast<std::streamsize>(bytes.size())) || !out.flush()) {
      out.close();
      fs::remove(beside, ec);
      return false;
    }
  }
  fs::rename(beside, Host(file), ec);
  if (!ec) return true;
  fs::remove(beside, ec);
  return false;
}

// The picture's file, from the game's. False with `why`.
bool Draw(const std::string& own, const JsonValue& recipe, uint32_t seed, std::string* out, std::string* why) {
  render::DdsImage image;
  std::vector<uint8_t> pixels;
  if (!render::ParseDds(own, &image, why)) return false;
  if (image.width < 4 || image.height < 1 || image.width > 4096 || image.height > 4096 || !render::DecodeRgba(image, 0, &pixels))
    return *why = "the game's picture is of a kind that is not read here", false;
  const cards::Picture game = cards::FromBytes(pixels.data(), image.width, image.height);
  cards::Picture p = game;
  const JsonValue& steps = recipe["steps"];
  if (steps.kind != JsonValue::Array || steps.items.empty()) return *why = "its recipe has no steps", false;
  for (const JsonValue& step : steps.items) {
    const std::string what = step.items.empty() ? std::string() : step.items[0].StringOr("");
    const auto number = [&](size_t n, double fallback) { return static_cast<float>(step.items.size() > n ? step.items[n].NumberOr(fallback) : fallback); };
    const int side = std::clamp(static_cast<int>(number(1, 256)), 4, 2048);
    if (what == "enlarge") {
      const int most = std::max(p.w, p.h), times = most <= 64 ? 4 : most <= 256 ? 2 : 1;
      if (times > 1) p = cards::Enlarge(p, times, number(1, 0) != 0);
    } else if (what == "detail") {
      cards::Detail(&p, number(1, 0), seed);
    } else if (what == "match") {
      cards::Match(&p, game);
    } else if (what == "radial" && p.w == p.h) {
      p = cards::Radial(p, side);
    } else if (what == "column") {
      p = cards::Column(p, side);
    } else if (what == "ramp") {
      p = cards::Ramp(p);
    } else if (what == "smaller") {
      p = cards::Smaller(p, side);
    } else if (what == "flow" && p.w <= 512 && p.h <= 512) {
      cards::Motion m;
      m.swirl = number(1, 0), m.wander = number(2, 0), m.detail = number(3, 0), m.run = number(4, 0.42), m.jagged = number(5, 0) != 0;
      p = cards::Flow(p, m, seed);
    } else if (what == "light") {
      const float f = number(1, 1);
      for (size_t i = 0; i < p.v.size(); ++i)
        if (i % 4 != 3) p.v[i] = std::clamp(p.v[i] * f, 0.0f, 1.0f);
    } else {
      return *why = "its recipe has a step \"" + what + "\" that this program does not know, or that does not fit the game's picture", false;
    }
  }
  if (cards::ToDds(p, recipe["format"].StringOr("rgba8"), static_cast<int>(recipe["mips"].NumberOr(1)), seed, out)) return true;
  return *why = "its recipe names a format that this program does not write", false;
}

}  // namespace

StockPictures MakeStockPictures(const Vfs& vfs, const std::string& store, bool faf, const std::function<void(int, int)>& progress) {
  StockPictures result;
  const auto text = vfs.ReadFile(kList);
  if (!text) return result;
  const auto t0 = std::chrono::steady_clock::now();
  const auto passed = [&t0] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
  JsonValue list;
  std::string error;
  if (!render::ReadJson(*text, &list, &error) || list["pictures"].kind != JsonValue::Object) {
    Logf(LogLevel::Error, "moho64ui: %s cannot be read (%s): the effects' pictures it names are not made", kList, error.c_str());
    result.failed = 1;
    return result;
  }
  const std::string folder = store + (faf ? "/faf" : "/plain"), other = store + (faf ? "/plain" : "/faf");
  struct Job {
    std::string name, why;
    const JsonValue* recipe = nullptr;
    std::string mark;
    enum { Todo, Made, Kept, There, Without, Failed } how = Failed;
  };
  std::vector<Job> jobs;
  for (const auto& [name, recipe] : list["pictures"].members) {
    Job j;
    j.name = Vfs::Normalize("/" + name).substr(1), j.recipe = &recipe;
    jobs.push_back(std::move(j));
  }
  std::atomic<int> done{0};
  // Runs `one` for every job of `which` on up to `most` threads, this thread telling the progress meanwhile.
  const auto together = [&](const std::vector<size_t>& which, unsigned most, bool tell, const auto& one) {
    std::atomic<size_t> next{0};
    std::atomic<int> busy{0};
    done = 0;
    const auto work = [&] {
      for (size_t n; (n = next++) < which.size(); ++done) {
        Job& j = jobs[which[n]];
        try {
          one(j);
        } catch (const std::exception& e) {  // (memory, a disk that is gone: that picture is not made, the start goes on)
          j.how = Job::Failed, j.why = e.what();
        }
      }
    };
    std::vector<std::thread> threads;
    for (unsigned t = std::min<unsigned>(most, std::max(1u, std::thread::hardware_concurrency())); t > 0; --t) {
      ++busy;
      try {
        threads.emplace_back([&] { work(), --busy; });
      } catch (const std::exception&) {  // (no more threads to be had: the ones there do it)
        --busy;
        break;
      }
    }
    if (threads.empty()) work();
    while (busy > 0) {
      if (tell && progress) progress(done, static_cast<int>(which.size()));
      std::this_thread::sleep_for(std::chrono::milliseconds(tell ? 30 : 1));
    }
    for (std::thread& t : threads) t.join();
  };

  std::vector<size_t> all(jobs.size()), todo;
  for (size_t i = 0; i < all.size(); ++i) all[i] = i;
  together(all, 8, false, [&](Job& j) {
    const std::string from = (*j.recipe)["from"].StringOr("");
    if (from.empty() || j.name.size() < 5 || j.name.compare(j.name.size() - 4, 4, ".dds") != 0) {
      j.why = "its recipe names no picture of the game's";
    } else if (vfs.Exists("/remastered/" + j.name)) {
      j.how = Job::There;
    } else if ((!faf && (*j.recipe)["faf"].boolean) || !vfs.Exists(from)) {
      j.how = Job::Without;
    } else if (const auto own = vfs.ReadFile(from); !own) {
      j.why = "the game's picture cannot be read";
    } else {
      std::string recipe;
      Write(*j.recipe, &recipe);
      j.mark = MarkOf(Hash(Hash(kMaker * 0x9E3779B97F4A7C15ull, recipe.data(), recipe.size()), own->data(), own->size()));
      j.how = HasMark(folder + "/" + j.name, j.mark) ? Job::Kept : Job::Todo;
    }
  });
  const double looked = passed();
  for (size_t i = 0; i < jobs.size(); ++i)
    if (jobs[i].how == Job::Todo) todo.push_back(i);
  if (!todo.empty()) {
    if (progress) progress(0, static_cast<int>(todo.size()));
    together(todo, 12, true, [&](Job& j) {
      const std::string to = folder + "/" + j.name, twin = other + "/" + j.name;
      std::string file;
      if (HasMark(twin, j.mark)) {  // (the same picture of the same game's file, made for the other way to play: one file for both)
        std::error_code ec;
        fs::create_directories(Host(to).parent_path(), ec);
        fs::remove(Host(to), ec);
        fs::create_hard_link(Host(twin), Host(to), ec);
        if (ec) fs::copy_file(Host(twin), Host(to), ec);
        if (!ec) {
          j.how = Job::Made;
          return;
        }
      }
      const std::string from = (*j.recipe)["from"].StringOr("");
      const auto own = vfs.ReadFile(from);
      uint32_t seed = 0;
      for (const char c : fs::path(from).stem().string()) seed += static_cast<uint8_t>(c);
      seed = static_cast<uint32_t>((*j.recipe)["seed"].NumberOr(seed));
      j.how = Job::Failed;
      if (!own || !Draw(*own, *j.recipe, seed, &file, &j.why)) return;
      file.replace(kMarkAt, j.mark.size(), j.mark);
      if (Keep(to, file)) j.how = Job::Made;
      else j.why = "it could not be written to " + hostfs::DisplayPath(to) + " (is the disk full?)";
    });
  }
  int told = 0;
  std::set<std::string> ours;
  for (const Job& j : jobs) {
    result.made += j.how == Job::Made, result.kept += j.how == Job::Kept, result.there += j.how == Job::There;
    result.without += j.how == Job::Without, result.failed += j.how == Job::Failed;
    if (j.how == Job::Made || j.how == Job::Kept) ours.insert(j.name);
    if (j.how == Job::Failed && ++told <= 8) Logf(LogLevel::Error, "moho64ui: the effects' picture %s could not be made: %s", j.name.c_str(), j.why.c_str());
  }
  // (one kept from an earlier version that no recipe names any more, or whose game's picture changed and could not be made
  // anew, would be taken for the effects' own: it goes. Only files below our folder that bear our mark.)
  std::error_code ec;
  for (fs::recursive_directory_iterator it(Host(folder), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e;
    if (!it->is_regular_file(e)) continue;
    const std::u8string rel = it->path().lexically_relative(Host(folder)).generic_u8string(), whole = it->path().generic_u8string();
    if (!ours.count(std::string(rel.begin(), rel.end())) && HasMark(std::string(whole.begin(), whole.end()), "FA Remastered   ")) fs::remove(it->path(), e);
  }
  Logf(LogLevel::Info, "moho64ui: %s: %d pictures of the effects made from the game's own, %d kept from before, %d are there as files, %d not in this game, "
       "%d failed; %.2f s (%.2f s to look)", kList, result.made, result.kept, result.there, result.without, result.failed, passed(), looked);
  if (result.made + result.kept > 0) result.folder = folder;
  return result;
}

}  // namespace moho::ui
#endif
