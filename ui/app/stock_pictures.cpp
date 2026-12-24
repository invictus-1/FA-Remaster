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

// A picture's file read; `sizes`: how bright each of its sizes is, for the smaller sizes of ours.
bool Read(const std::string& file, cards::Picture* p, cards::Sizes* sizes, std::string* why) {
  render::DdsImage image;
  std::vector<uint8_t> pixels;
  if (!render::ParseDds(file, &image, why)) return false;
  if (image.width < 1 || image.height < 1 || image.width > 4096 || image.height > 4096 || !render::DecodeRgba(image, 0, &pixels))
    return *why = "the picture is of a kind that is not read here", false;
  *p = cards::FromBytes(pixels.data(), image.width, image.height);
  if (!sizes) return true;
  sizes->gameWidth = image.width, sizes->gameSide = std::max(image.width, image.height);
  sizes->light = {cards::Light(*p)};
  for (int left = image.mips - 1, side = sizes->gameSide / 2; left > 0 && side > 0; --left, side /= 2) {
    const int before = image.width * 4096 + image.height;
    render::SkipLargeMips(&image, side);
    if (image.width * 4096 + image.height == before || !render::DecodeRgba(image, 0, &pixels)) break;
    sizes->light.push_back(cards::Light(cards::FromBytes(pixels.data(), image.width, image.height)));
  }
  return true;
}

// The pictures of ours that a recipe's steps name ("maker/scan_colour.dds"), below /remastered.
void Named(const JsonValue& recipe, std::set<std::string>* names) {
  for (const JsonValue& step : recipe["steps"].items)
    for (const JsonValue& v : step.items)
      if (v.kind == JsonValue::String && v.text.size() > 4 && v.text.compare(v.text.size() - 4, 4, ".dds") == 0) names->insert(v.text);
}

// The marks on the ground take ~300 MB each while they are drawn: no more than three threads draw them.
constexpr unsigned kLargeAtOnce = 3;
bool Large(const JsonValue& recipe) {
  for (const JsonValue& step : recipe["steps"].items)
    if (!step.items.empty() && step.items[0].StringOr("").rfind("scorch", 0) == 0) return true;
  return false;
}

// The picture's file, from the game's. False with `why`.
bool Draw(const Vfs& vfs, const std::string& own, const JsonValue& recipe, uint32_t seed, std::string* out, std::string* why) {
  cards::Sizes sizes;
  cards::Picture game;
  if (!Read(own, &game, &sizes, why)) return false;
  std::map<std::string, cards::Picture> ours;
  std::set<std::string> names;
  Named(recipe, &names);
  for (const std::string& name : names) {
    const auto file = vfs.ReadFile("/remastered/" + name);
    if (!file || !Read(*file, &ours[name], nullptr, why)) return *why = "our " + name + " cannot be read", false;
  }
  cards::Picture p = game;
  const JsonValue& steps = recipe["steps"];
  if (steps.kind != JsonValue::Array || steps.items.empty()) return *why = "its recipe has no steps", false;
  for (const JsonValue& step : steps.items) {
    const std::string what = step.items.empty() ? std::string() : step.items[0].StringOr("");
    const auto number = [&](size_t n, double fallback) { return static_cast<float>(step.items.size() > n ? step.items[n].NumberOr(fallback) : fallback); };
    const auto text = [&](size_t n) { return step.items.size() > n ? step.items[n].StringOr("") : std::string(); };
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
    } else if (what == "size" || what == "times") {
      const int times = std::clamp(static_cast<int>(number(1, 2)), 1, 4);
      const int w = what == "size" ? side : p.w * times, h = what == "size" ? std::clamp(static_cast<int>(number(2, 256)), 4, 2048) : p.h * times;
      if (w > 2048 || h > 2048) return *why = "the game's picture is larger than this recipe expects", false;
      p = cards::Resized(p, w, h, text(3) == "cubic");
    } else if (what == "blur") {
      cards::Soften(&p, std::clamp(number(1, 1), 0.2f, 32.0f));
    } else if (what == "sharpen") {
      cards::Sharpen(&p, std::clamp(number(1, 1), 0.2f, 32.0f), number(2, 0), number(3, 0));
    } else if (what == "matchcolour") {
      cards::MatchColour(&p, game);
    } else if (what == "strands") {
      cards::Strands s;
      s.gain = number(1, 0), s.strength = number(2, 0.18), s.from = number(3, 0.04), s.over = std::max(1e-3f, number(4, 0.25)), s.alphaBelow = number(5, 0);
      s.angle[0] = number(6, 0), s.angle[1] = number(7, 0), s.halves = step.items.size() > 7;
      cards::Strand(&p, s, seed);
    } else if (what == "flowlines") {
      cards::Strands s;
      s.gain = number(1, 0), s.strength = number(2, 0.18), s.from = number(3, 0.04), s.over = std::max(1e-3f, number(4, 0.25)), s.alphaBelow = number(5, 0);
      s.reach = std::clamp(static_cast<int>(number(6, 24)), 1, 64), s.blur = std::clamp(number(7, 8), 0.2f, 64.0f);
      cards::Strand(&p, s, seed);
    } else if (what == "tint" || what == "hue") {
      cards::Hue c;
      c.tint = what == "tint", c.hue = number(1, 0), c.sat = number(2, 0), c.satGain = number(3, 1), c.valueGain = number(4, 1);
      if (c.tint) c.tintShare = number(5, 0);
      else c.from = number(5, 0), c.keep = number(6, 0), c.limit = number(7, 0), c.satExtra = number(8, 1);
      cards::Recolour(&p, c);
    } else if (what == "contrail") {
      p = cards::Contrail(p, side);
    } else if (what == "beam" && p.w <= 512 && p.h <= 512) {
      p = cards::Beam(p, seed);
    } else if (what == "trail" && p.w <= 256 && p.h <= 512 && p.h >= 8) {
      p = cards::Trail(p, seed);
    } else if (what == "alpha") {
      for (size_t i = 3; i < p.v.size(); i += 4) p.v[i] = std::clamp(p.v[i] * number(1, 1), 0.0f, 1.0f);
    } else if (what == "merge") {
      const auto with = ours.find(text(1));
      if (!cards::Merge(&p, with == ours.end() ? nullptr : &with->second, {text(2), text(3), text(4), text(5)})) return *why = "its two pictures do not fit each other", false;
    } else if (what == "relief" && ours.count(text(2)) && ours.count(text(3)) && ours[text(2)].v.size() == p.v.size() && ours[text(3)].v.size() == p.v.size()) {
      cards::Relief(&p, game, ours[text(2)], ours[text(3)], number(1, 0));
    } else if ((what == "scorch" || what == "scorchrelief") && ours.count(text(1)) && ours.count(text(2))) {
      cards::Scorch s;
      s.down = static_cast<int>(number(3, 0)), s.right = static_cast<int>(number(4, 0)), s.bowl = number(5, 0) != 0, s.relative = number(6, 0) != 0;
      s.normals = what == "scorchrelief";
      p = cards::ScorchMark(p, ours[text(1)], ours[text(2)], s, seed);
    } else {
      return *why = "its recipe has a step \"" + what + "\" that this program does not know, or that does not fit the game's picture", false;
    }
  }
  const JsonValue& rule = recipe["sizes"];  // (none: plain means)
  const std::string how = rule.items.empty() ? std::string() : rule.items[0].StringOr("");
  sizes.kind = how == "weighed" ? cards::Sizes::Weighed : how == "held" ? cards::Sizes::Held : how == "game" ? cards::Sizes::Game : cards::Sizes::Mean;
  if (rule.items.size() > 1) sizes.factor = static_cast<float>(rule.items[1].NumberOr(1));
  if (rule.items.size() > 2) sizes.cells = std::clamp(static_cast<int>(rule.items[2].NumberOr(1)), 1, 16);
  if (rule.items.size() > 3 && rule.items[3].StringOr("") == "alone") sizes.light.clear();
  if (cards::ToDds(p, recipe["format"].StringOr("rgba8"), static_cast<int>(recipe["mips"].NumberOr(1)), seed, out, sizes)) return true;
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
    bool large = false;
    std::string mark;
    enum { Todo, Made, Kept, There, Without, Failed } how = Failed;
  };
  std::vector<Job> jobs;
  for (const auto& [name, recipe] : list["pictures"].members) {
    Job j;
    j.name = Vfs::Normalize("/" + name).substr(1), j.recipe = &recipe, j.large = Large(recipe);
    jobs.push_back(std::move(j));
  }
  std::atomic<int> done{0};
  // Runs `one` for every job of `which` on up to `most` threads, this thread telling the progress meanwhile.
  const auto together = [&](const std::vector<size_t>& which, unsigned most, bool tell, const auto& one) {
    std::vector<size_t> large, rest;
    for (const size_t i : which) (jobs[i].large ? large : rest).push_back(i);
    std::atomic<size_t> nextLarge{0}, nextRest{0};
    std::atomic<int> busy{0};
    done = 0;
    const auto work = [&](bool takesLarge) {  // (the few that take large ones take them first, then help with the rest)
      for (size_t n;; ++done) {
        if (takesLarge && (n = nextLarge++) < large.size()) n = large[n];
        else if ((n = nextRest++) < rest.size()) n = rest[n];
        else break;
        Job& j = jobs[n];
        try {
          one(j);
        } catch (const std::exception& e) {  // (memory, a disk that is gone: that picture is not made, the start goes on)
          j.how = Job::Failed, j.why = e.what();
        }
      }
    };
    std::vector<std::thread> threads;
    const unsigned count = std::min<unsigned>(most, std::max(1u, std::thread::hardware_concurrency()));
    for (unsigned t = 0; t < count; ++t) {
      ++busy;
      try {
        threads.emplace_back([&, t] { work(t < kLargeAtOnce), --busy; });
      } catch (const std::exception&) {  // (no more threads to be had: the ones there do it)
        --busy;
        break;
      }
    }
    if (threads.empty()) work(true);
    while (busy > 0) {
      if (tell && progress) progress(done, static_cast<int>(which.size()));
      std::this_thread::sleep_for(std::chrono::milliseconds(tell ? 30 : 1));
    }
    for (std::thread& t : threads) t.join();
  };

  // (the pictures of ours that go into others: read once for the key, by this thread)
  std::map<std::string, uint64_t> makers;
  {
    std::set<std::string> names;
    for (const Job& j : jobs) Named(*j.recipe, &names);
    for (const std::string& name : names) {
      const auto file = vfs.ReadFile("/remastered/" + name);
      makers[name] = file ? Hash(kMaker, file->data(), file->size()) : 0;
    }
  }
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
      uint64_t key = Hash(Hash(kMaker * 0x9E3779B97F4A7C15ull, recipe.data(), recipe.size()), own->data(), own->size());
      std::set<std::string> names;
      Named(*j.recipe, &names);
      for (const std::string& name : names) key = key * 31 + makers.at(name);
      j.mark = MarkOf(key);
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
      if (!own || !Draw(vfs, *own, *j.recipe, seed, &file, &j.why)) return;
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
