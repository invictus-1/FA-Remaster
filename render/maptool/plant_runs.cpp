// [plantmaker] (plant_runs.h)
#include "plant_runs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../json.h"
#include "outside_run.h"
#include "picture_file.h"

namespace maptool {
namespace {

namespace fs = std::filesystem;

std::string Low(std::string s) {
  for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
  return s;
}

bool ReadFile(const std::string& path, std::string* out) {
  std::ifstream in(fs::path(path), std::ios::binary);
  if (!in) return false;
  out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

std::string Num(double v) {
  char text[32];
  std::snprintf(text, sizeof text, "%.5g", std::isfinite(v) ? v : 0.0);
  return text;
}

// "3 8" or "3, 8": 1 to 8 whole numbers.
bool Seeds(const std::string& text, std::vector<int>* out, std::string* why) {
  const char* at = text.c_str();
  while (*at) {
    if (*at == ' ' || *at == ',') {
      ++at;
      continue;
    }
    char* end = nullptr;
    const long n = std::strtol(at, &end, 10);
    if (end == at || n < 0 || n > 999999 || (*end && *end != ' ' && *end != ',')) return *why = "seeds are whole numbers from 0 to 999999, such as \"3 8\"", false;
    out->push_back(static_cast<int>(n));
    at = end;
  }
  if (out->empty()) out->push_back(1);
  return out->size() <= 8 || (*why = "8 seeds at most", false);
}

// A colour of 0 to 1 as the maker's order has it (0 to 255); none given: nothing.
std::string ColourOf(const render::JsonValue& v, const char* name) {
  const auto& c = v[name].items;
  if (c.size() != 3) return "";
  std::string out = ",\"" + std::string(name) + "\":[";
  for (size_t i = 0; i < 3; ++i) out += (i ? "," : "") + std::to_string(std::lround(std::clamp(c[i].number, 0.0, 1.0) * 255));
  return out + "]";
}

}  // namespace

struct PlantRuns::Run : OutsideRun {
  std::string name, species, folder;  // folder: where it is being made
  bool taken = false, there = false;  // the window's thread's: taken in by Step; it is among the player's own props
  int tries = 0;
  std::string why;
};

PlantRuns::PlantRuns(MapCommands* commands, const std::string& work, const std::string& node, const std::string& maker, const std::string& generator)
    : commands_(commands), work_(work), node_(node), maker_(maker), generator_(generator) {}
PlantRuns::~PlantRuns() = default;

bool PlantRuns::CanMake(std::string* why) const {
  std::error_code no;
  if (node_.empty() || maker_.empty() || generator_.empty()) return *why = "no plants can be made here: the tool was started without --node, --plant-maker and --plant-generator", false;
  for (const std::string* file : {&node_, &maker_})
    if (!fs::is_regular_file(fs::path(*file), no)) return *why = "no plants can be made here: this is not there: " + *file, false;
  if (!fs::is_directory(fs::path(generator_), no)) return *why = "no plants can be made here: this is not there: " + generator_, false;
  if (commands_->Texconv().empty()) return *why = "no plants can be made here: there is no texconv.exe (--texconv)", false;
  return true;
}

bool PlantRuns::Species(std::string* why) {
  if (!species_.empty()) return true;
  if (!CanMake(why)) return false;
  const std::string file = work_ + "/plants/species.json";
  std::error_code no;
  if (!reading_) {  // (made anew by every start of the tool: the generator may be another one by now)
    fs::create_directories(fs::path(work_ + "/plants"), no);
    fs::remove(fs::path(file), no);
    reading_ = std::make_unique<OutsideRun>();
    if (!reading_->Start("\"" + node_ + "\" \"" + maker_ + "\" --list \"" + generator_ + "\" \"" + file + "\"", "the plant maker", why)) return reading_.reset(), false;
  }
  if (!reading_->over) return *why = "the species are being read", false;
  std::string text, error;
  render::JsonValue list;
  if (reading_->code == 0 && ReadFile(file, &text) && render::ReadJson(text, &list, &error))
    for (const render::JsonValue& s : list["species"].items)
      if (const std::string name = s["name"].StringOr(""); !name.empty()) species_.emplace_back(name, s["kind"].StringOr("other"));
  std::sort(species_.begin(), species_.end());
  if (species_.empty()) *why = "the species could not be read (the next call tries again): " + (reading_->code ? reading_->LastLine() : file);
  reading_.reset();
  return !species_.empty();
}

bool PlantRuns::Begin(const render::JsonValue& v, std::string* why) {
  if (!Species(why)) return false;
  if (run_ && !run_->taken) return *why = "a plant is being made; plant_list shows it, plant_stop ends it", false;
  const std::string wanted = Low(v["species"].StringOr(""));
  const auto found = std::find_if(species_.begin(), species_.end(), [&](const auto& s) { return Low(s.first) == wanted; });
  if (found == species_.end()) return *why = "there is no species \"" + v["species"].StringOr("") + "\"; plant_list with search finds them", false;
  std::vector<int> seeds;
  if (!Seeds(v["seeds"].StringOr(""), &seeds, why)) return false;

  // its name says what it is (PropKindOf, IsTreeGroup): tree_ or bush_ in front
  const bool tree = found->second == "tree";
  std::string name;
  for (const char c : Low(v["name"].StringOr("").empty() ? found->first : v["name"].StringOr("")))
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) name += c;
    else if (!name.empty() && name.back() != '_') name += '_';
  while (!name.empty() && name.back() == '_') name.pop_back();
  if (name.empty()) return *why = "a name has letters, digits and _", false;
  if (!name.starts_with("tree_") && !name.starts_with("bush_")) name = (tree ? "tree_" : "bush_") + name;
  if (name.size() > 40) name.resize(40);
  std::error_code no;
  const std::string base = name;
  // (nor that of one put aside: maps saved with it still have it under that name, and would be given the new one's files)
  auto taken = [&] { return fs::exists(fs::path(work_ + "/props/" + name), no) || fs::exists(fs::path(work_ + "/props_removed/" + name), no); };
  for (int n = 2; taken(); ++n) {
    if (n > 999) return *why = "there are too many of the name " + base, false;
    name = base + "_" + std::to_string(n);
  }

  const double height = v["height"].NumberOr(tree ? 2.6 : 0.6);
  const int first = static_cast<int>(v["triangles"].NumberOr(tree ? 850 : 300)), count = static_cast<int>(v["group"].NumberOr(0));
  // (a model's corners are counted in 16 bits; a plant has under two a triangle)
  if (count >= 2 && static_cast<double>(count) * first * 1.95 > 65000)
    return *why = "a group of " + std::to_string(count) + " with " + std::to_string(first) + " triangles each is too much for one model: at most " + std::to_string(static_cast<int>(65000 / 1.95 / first)) + " of them", false;

  auto run = std::make_unique<Run>();
  run->name = name;
  run->species = found->first;
  const std::string making = work_ + "/plants/making";
  run->folder = making + "/" + name;
  fs::remove_all(fs::path(run->folder), no);  // (what an earlier try that failed left)
  fs::create_directories(fs::path(run->folder), no);
  fs::create_directories(fs::path(work_ + "/props"), no);
  std::string order = "{\"name\":" + Quoted(name) + ",\"species\":" + Quoted(found->first) + ",\"seeds\":[";
  for (size_t i = 0; i < seeds.size(); ++i) order += (i ? "," : "") + std::to_string(seeds[i]);
  order += "],\"height\":" + Num(height) + ",\"metres\":" + Num(v["metres"].NumberOr(tree ? 12 : 2)) + ",\"levels\":[" + std::to_string(first) + "," + std::to_string(std::max(first * 3 / 10, 12)) + "," +
           std::to_string(std::max(first * 3 / 40, 8)) + ",6]" + ColourOf(v, "leaf") + ColourOf(v, "bark");
  if (count >= 2)
    order += ",\"groups\":[{\"name\":" + Quoted(name + "_group") + ",\"count\":" + std::to_string(count) + ",\"radius\":" + Num(v["group_radius"].NumberOr(height * 0.5 * std::sqrt(static_cast<double>(count)))) +
             ",\"apart\":" + Num(height * 0.4) + "}]";
  order += ",\"own\":true,\"out\":" + Quoted(run->folder) + ",\"virtual\":" + Quoted("/maps/takumi_props/" + name) + ",\"treegen\":" + Quoted(generator_) + ",\"texconv\":" + Quoted(commands_->Texconv()) + "}\n";
  const std::string file = making + "/" + name + "_order.json";
  {
    std::ofstream out(fs::path(file), std::ios::binary);
    if (!(out << order).flush()) return *why = "the order could not be written: " + file, false;
  }
  if (!run->Start("\"" + node_ + "\" \"" + maker_ + "\" \"" + file + "\"", "the plant maker", why)) return false;
  run_ = std::move(run);
  std::printf("moho64map: plants: %s, %s\n", run_->name.c_str(), run_->species.c_str());
  return true;
}

void PlantRuns::Step() {
  if (!run_ || run_->taken || !run_->over || commands_->Busy()) return;
  std::error_code error;
  const std::string file = run_->folder + "/" + run_->name;
  if (run_->stopped) run_->why = "stopped";
  else if (run_->code != 0) run_->why = run_->LastLine();
  else if (!fs::is_regular_file(fs::path(file + ".json"), error) || !fs::is_regular_file(fs::path(file + "_prop.bp"), error)) run_->why = "the maker ended without a plant";
  else {
    fs::rename(fs::path(run_->folder), fs::path(work_ + "/props/" + run_->name), error);
    // (another program may hold a file just written, a virus scanner: tried again for some seconds)
    if (error && ++run_->tries < 600) return;
    if (error) run_->why = "it could not be put among the props: " + error.message();
    else run_->there = commands_->TakeProp(run_->name);
  }
  run_->taken = true;
  if (!run_->there && run_->why.empty()) run_->why = "it is not found among the props";
  fs::remove(fs::path(run_->folder + "_order.json"), error);
  if (run_->stopped || run_->code != 0) fs::remove_all(fs::path(run_->folder), error);  // (<work>/plants/making/<name>: this run's own)
  std::printf("moho64map: plants: %s ended with %lu after %.0f s%s%s\n", run_->name.c_str(), run_->code, run_->Seconds(), run_->there ? "" : ": ", run_->why.c_str());
}

std::string PlantRuns::List(const std::string& search, const std::string& kind, int most, int lines) {
  std::string why, out = "{\"can_make\":";
  const bool can = CanMake(&why), have = can && Species(&why);
  out += std::string(can ? "true" : "false") + ",\"why\":" + (have ? "null" : Quoted(why)) + ",\"kinds\":{";
  std::vector<std::pair<std::string, int>> kinds;
  for (const auto& s : species_) {
    const auto k = std::find_if(kinds.begin(), kinds.end(), [&](const auto& one) { return one.first == s.second; });
    if (k == kinds.end()) kinds.emplace_back(s.second, 1);
    else ++k->second;
  }
  for (size_t i = 0; i < kinds.size(); ++i) out += (i ? "," : "") + Quoted(kinds[i].first) + ":" + std::to_string(kinds[i].second);
  out += "},\"species\":[";
  const std::string part = Low(search);
  int count = 0;
  for (const auto& s : species_) {
    if ((!kind.empty() && s.second != kind) || (!part.empty() && Low(s.first).find(part) == std::string::npos)) continue;
    if (count++ < most) out += std::string(out.back() == '[' ? "" : ",") + "{\"name\":" + Quoted(s.first) + ",\"kind\":" + Quoted(s.second) + "}";
  }
  out += "],\"count\":" + std::to_string(count) + ",\"mine\":[";
  // the plants there are: a report <name>.json that names a species lies in the set's folder
  std::error_code no;
  std::vector<std::string> names;
  for (auto it = fs::directory_iterator(fs::path(work_ + "/props"), no); !no && it != fs::directory_iterator(); it.increment(no)) names.push_back(NameOf(it->path().filename()));
  std::sort(names.begin(), names.end());
  for (const std::string& n : names) {
    std::string text, error;
    render::JsonValue r;
    if (!ReadFile(work_ + "/props/" + n + "/" + n + ".json", &text) || !render::ReadJson(text, &r, &error) || r["species"].kind != render::JsonValue::String) continue;
    out += std::string(out.back() == '[' ? "" : ",") + "{\"name\":" + Quoted(n) + ",\"species\":" + Quoted(r["species"].text) + ",\"height\":" + Num(r["height"].NumberOr(0)) + ",\"seeds\":[";
    for (size_t i = 0; i < r["seeds"].items.size(); ++i) out += (i ? "," : "") + std::to_string(static_cast<long long>(r["seeds"].items[i].number));
    out += "],\"plants\":[";
    for (size_t i = 0; i < r["variants"].items.size(); ++i) {
      const render::JsonValue& p = r["variants"].items[i];
      const std::string plant = p["name"].StringOr("");
      out += (i ? "," : "") + std::string("{\"name\":") + Quoted(plant) + ",\"prop\":" + Quoted("maps/takumi_props/" + n + "/" + plant) + ",\"seed\":" + std::to_string(static_cast<long long>(p["seed"].NumberOr(0))) + ",\"full\":" + Num(p["full"].NumberOr(0)) + ",\"levels\":[";
      for (size_t l = 0; l < p["levels"].items.size(); ++l)
        out += (l ? "," : "") + std::string("{\"triangles\":") + Num(p["levels"].items[l]["triangles"].NumberOr(0)) + ",\"loss\":" + Num(p["levels"].items[l]["loss"].NumberOr(0)) + "}";
      out += "]}";
    }
    out += "],\"groups\":[";
    for (size_t i = 0; i < r["groups"].items.size(); ++i) {
      const std::string g = r["groups"].items[i]["name"].StringOr("");
      out += (i ? "," : "") + std::string("{\"name\":") + Quoted(g) + ",\"prop\":" + Quoted("maps/takumi_props/" + n + "/" + g) + "}";
    }
    out += "],\"curve\":[";
    for (size_t i = 0; i < r["curve"].items.size(); ++i)
      out += (i ? "," : "") + std::string("{\"triangles\":") + Num(r["curve"].items[i]["triangles"].NumberOr(0)) + ",\"loss\":" + Num(r["curve"].items[i]["loss"].NumberOr(0)) + "}";
    out += "],\"folder\":" + Quoted(work_ + "/props/" + n) + "}";
  }
  out += "],\"run\":";
  if (!run_) return out + "null}";
  const Run& r = *run_;
  return out + "{\"state\":" + Quoted(!r.taken ? "working" : r.there ? "done" : r.stopped ? "stopped" : "failed") + ",\"name\":" + Quoted(r.name) + ",\"species\":" + Quoted(r.species) + ",\"seconds\":" + Num(r.Seconds()) +
         ",\"exit_code\":" + (r.over ? std::to_string(r.code) : "null") + ",\"why\":" + (r.taken && !r.there ? Quoted(r.why) : "null") + "," + r.LinesJson(lines) + "}}";
}

void PlantRuns::AddCommands() {
  std::vector<OutsideCommand> all;
  all.push_back({"plant_list",
                 "The species plants can be made of (search and kind choose among them), your own plants with their triangles and their loss (how far a level is from the full tree: 0.04 = 96 % alike; the curve gives "
                 "it for other numbers of triangles), and the last run: working, done, failed or stopped. The first call has the species read: ask again a second later.",
                 {{"search", "text", false, 0, 0, "a part of the species' name"},
                  {"kind", "text", false, 0, 0, "one of kinds, such as tree, shrub or flower"},
                  {"most", "number", false, 0, 5000, "so many species at most (100); count says how many there are"},
                  {"lines", "number", false, 0, 1000, "so many of the last lines the run said (10)"}},
                 [this](const render::JsonValue& v, std::string* json, std::string*) {
                   *json = List(v["search"].StringOr(""), v["kind"].StringOr(""), static_cast<int>(v["most"].NumberOr(100)), static_cast<int>(v["lines"].NumberOr(10)));
                   return true;
                 }});
  all.push_back({"plant_make",
                 "Makes a tree or bush of a species, as a prop of your own at four levels of detail. Answers at once with the name it gets; it takes about a minute, plant_list shows how far it is. Once done it is in "
                 "prop_list under yours: prop_place and prop_scatter set it.",
                 {{"species", "text", true, 0, 0, "as plant_list names it, such as Scots Pine"},
                  {"name", "text", false, 0, 0, "letters, digits and _ (the species' name); tree_ or bush_ is put in front, a number behind it if the name is taken"},
                  {"seeds", "text", false, 0, 0, "1 to 8 whole numbers, a plant of its own shape each, such as: 3 8 (1)"},
                  {"height", "number", false, 0.05, 40, "world units (trees 2.6, others 0.6; a tank is about 1 long)"},
                  {"metres", "number", false, 0.1, 100, "how tall the real one is, which sets how large its leaves are (trees 12, others 2)"},
                  {"triangles", "number", false, 40, 20000, "of the first level (trees 850, others 300); the others follow at 0.3, 0.075 and 6 triangles"},
                  {"leaf", "colour", false, 0, 1, "red, green and blue the leaves show (the species' own)"},
                  {"bark", "colour", false, 0, 1, "red, green and blue the bark shows (the species' own)"},
                  {"group", "number", false, 0, 60, "also a group of so many of them as one prop, each standing on its own ground (0: none; 39 of 850 triangles at most)"},
                  {"group_radius", "number", false, 0.5, 40, "the group's, in world units"}},
                 [this](const render::JsonValue& v, std::string* json, std::string* why) {
                   if (!Begin(v, why)) return false;
                   *json = "{\"making\":" + Quoted(run_->name) + ",\"species\":" + Quoted(run_->species) + "}";
                   return true;
                 }});
  all.push_back({"plant_stop", "Ends the making of a plant. Nothing of it is kept.", {},
                 [this](const render::JsonValue&, std::string* json, std::string* why) {
                   if (!run_ || run_->over) return *why = "no plant is being made", false;
                   run_->Stop();
                   *json = "{\"stopping\":" + Quoted(run_->name) + "}";
                   return true;
                 }});
  commands_->Add(std::move(all));
}

}  // namespace maptool
