// [rocks] The rock_ commands: a rock tried on the ground, made again at every change of its values (rock_maker.h), and the player's own
// rocks: <work>/props/<name>/, served at kOwnProps/<name>/, placed as any prop, and copied to each map that uses them.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <mutex>
#include <shared_mutex>

#include "../remasters.h"
#include "../world.h"
#include "map_commands.h"
#include "picture_file.h"
#include "rock_maker.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // (last: its words near and far are names in ours)

namespace maptool {

using render::JsonValue;

namespace {

constexpr char kTried[] = "_trying";  // (no rock of one's own can be called so)
constexpr uint32_t kTriedNumbers = 0xF0000000u;

std::string Number(double v) {
  char text[40];
  std::snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}

std::string ValuesJson(const RockValues& v) {
  auto two = [](float f) { return Number(std::round(static_cast<double>(f) * 1000) / 1000); };
  return "{\"kind\":" + Quoted(v.kind) + ",\"seed\":" + Number(v.seed) + ",\"width\":" + two(v.width) + ",\"height\":" + two(v.height) + ",\"roughness\":" + two(v.roughness) + ",\"cracks\":" + two(v.cracks) +
         ",\"flat\":" + two(v.flat) + ",\"moss\":" + two(v.moss) + ",\"snow\":" + two(v.snow) + ",\"soil\":" + two(v.soil) + ",\"glow\":" + two(v.glow) + ",\"material\":" + Quoted(v.material) + ",\"ground\":" + Quoted(v.ground) + "}";
}

// What is given of them; the rest as it is.
void Take(const JsonValue& v, RockValues* r) {
  auto take = [&v](const char* what, float* to) { *to = static_cast<float>(v[what].NumberOr(static_cast<double>(*to))); };
  r->seed = static_cast<int>(v["seed"].NumberOr(r->seed));
  take("width", &r->width), take("height", &r->height), take("roughness", &r->roughness), take("cracks", &r->cracks), take("flat", &r->flat), take("moss", &r->moss), take("snow", &r->snow), take("soil", &r->soil), take("glow", &r->glow);
  r->material = v["material"].StringOr(r->material), r->ground = v["ground"].StringOr(r->ground);
}

std::string ReadHost(const std::string& path) {
  std::ifstream in(std::filesystem::path(path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool WriteFiles(const std::string& folder, const std::vector<std::pair<std::string, std::string>>& files, std::string* why) {
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(folder), error);
  for (const auto& [name, bytes] : files) {
    std::ofstream out(std::filesystem::path(folder + "/" + name), std::ios::binary);
    out << bytes;
    out.close();
    if (!out) return *why = folder + "/" + name + " could not be written", false;
  }
  return true;
}

std::string TexconvThere(const std::string& given) {
  std::error_code error;
  if (!given.empty()) return std::filesystem::exists(std::filesystem::path(given), error) ? given : "";
  char exe[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, exe, MAX_PATH - 1);
  const std::filesystem::path beside = std::filesystem::path(exe).parent_path() / "texconv.exe";
  return std::filesystem::exists(beside, error) ? beside.string() : "";
}

// The textures of these folders made small by Microsoft's texconv, in place. Without it they stay as they are: whole, only larger.
void Pack(const std::string& texconv, const std::vector<std::string>& folders) {
  if (texconv.empty()) return;
  for (const bool alpha : {false, true})
    for (const std::string& folder : folders) {
      std::string line = "\"" + texconv + "\" -nologo -y -f " + (alpha ? "BC3_UNORM" : "BC1_UNORM") + " -bc u -sepalpha -dx9 -m 0 -o \"" + folder + "\"";
      for (const char* kind : {"_albedo.dds", "_ao.dds", "_normal.dds", "_spec.dds"})
        if ((kind[1] == 'n' || kind[1] == 's') == alpha) line += " \"" + folder + folder.substr(folder.rfind('/')) + kind + "\"";
      STARTUPINFOA start = {};
      start.cb = sizeof start;
      PROCESS_INFORMATION process = {};
      DWORD code = 1;
      if (CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process)) {
        if (WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
      }
      if (code != 0) std::fprintf(stderr, "moho64map: texconv did not do the textures of %s (%lu)\n", folder.c_str(), static_cast<unsigned long>(code));
    }
}

}  // namespace

struct MapCommands::RockTry {
  RockValues values;
  render::OverlayProp at;
  render::Camera before;
  float liftBefore = 0;
  RockFiles made;
  bool whole = false;  // (a draft: not)
  std::string name;    // saved as, the last time
  bool look = true;  // the view goes there
};

struct MapCommands::RockBytes {
  std::string material, albedo, arh;
  std::shared_ptr<const RockSurface> surface;  // (the one read last is kept: no bytes then)
  bool Unpack() {
    if (surface) return true;
    auto read = std::make_shared<RockSurface>();
    if (!ReadRockSurface(material, albedo, arh, read.get())) return false;
    surface = read;
    return true;
  }
};

// What rock_open, rock_set, undo and redo wait for is one rock to be shown; rock_save and rock_more wait for files to be kept.
struct MapCommands::RockWork {
  struct Kept {
    std::string name;
    RockValues values;
  };
  RockValues values;
  std::shared_ptr<RockTry> opened;  // rock_open's
  std::string answer;               // undo's and redo's, without its last bracket
  std::vector<Kept> keep;           // rock_save's, rock_more's
  bool place = false;               // rock_save's
  std::shared_ptr<const RockTry> there;  // the rock that stands there, if `keep`'s one is just that
  std::string making, props, packer;     // the folder they are written and packed in, the one they are kept in; texconv
  std::string removed;                   // the folder of what is put aside
  std::vector<std::string> aside;        // copies of props that were no rocks of the tool's and had a rock's name
  RockBytes stone, ground;               // (the other thread's until `made` is there)
  std::string why;
  RockFiles files;
  size_t ready = 0;  // of `keep`: packed, to be put in their place
  std::atomic<bool> stop = false;
  std::future<bool> made;

  // Closed in between: what is ready is kept, the rest of a set is not begun.
  ~RockWork() {
    stop = true;
    if (made.valid()) made.wait();
    std::string lost;
    if (!PutInPlace(&lost)) std::fprintf(stderr, "moho64map: rock: %s\n", lost.c_str());
  }
  bool Make() {
    for (RockBytes* b : {&stone, &ground})
      if (!b->material.empty() && !b->Unpack()) return why = "the material " + b->material + " cannot be read", false;
    if (keep.empty()) return files = MakeRock(values, *stone.surface, ground.surface.get(), kTried, false), true;
    for (const Kept& k : keep) {
      if (stop && ready) break;
      const std::string folder = making + "/" + k.name;
      RockFiles its = there ? Called(there->made, k.name) : MakeRock(k.values, *stone.surface, ground.surface.get(), k.name, false);
      its.files.emplace_back("rock.json", ValuesJson(k.values) + "\n");
      if (!WriteFiles(folder, its.files, &why)) return false;
      Pack(packer, {folder});
      ++ready;
    }
    return true;
  }
  bool PutInPlace(std::string* wrong) {
    std::error_code error;
    for (; ready; --ready, keep.erase(keep.begin())) {
      const std::filesystem::path from(making + "/" + keep.front().name), to(props + "/" + keep.front().name);
      // (a plant, or a prop that came with a map: no rock_open makes it again, so a copy of it is kept)
      if (std::filesystem::exists(to, error) && !error && !std::filesystem::is_empty(to, error) && !error && !std::filesystem::exists(to / "rock.json", error) && !error) {
        std::filesystem::create_directories(std::filesystem::path(removed), error);
        const std::string kept = removed + "/" + keep.front().name;
        std::string copy = kept;
        for (int n = 2; !error && std::filesystem::exists(std::filesystem::path(copy), error); ++n) copy = kept + "_" + std::to_string(n);
        if (!error) std::filesystem::copy(to, std::filesystem::path(copy), std::filesystem::copy_options::recursive, error);
        if (error) return ready = 0, *wrong = "another prop has the name " + keep.front().name + ", and no copy of it could be put aside: " + error.message() + ". The rock was not kept", false;
        aside.push_back(copy);
      }
      if (!error) std::filesystem::create_directories(to, error);
      if (error) return ready = 0, *wrong = to.string() + " could not be written: " + error.message(), false;
      std::vector<std::filesystem::path> files;
      for (auto it = std::filesystem::directory_iterator(from, error); !error && it != std::filesystem::directory_iterator(); it.increment(error)) files.push_back(it->path());
      for (const std::filesystem::path& f : files)
        if (!error) std::filesystem::rename(f, to / f.filename(), error);
      if (error) return ready = 0, *wrong = to.string() + " could not be written", false;
      std::error_code no;
      std::filesystem::remove(from, no);  // (empty now)
    }
    return true;
  }
  // The same rock under another name: its files' names and the ones its blueprint gives.
  static RockFiles Called(const RockFiles& rock, const std::string& name) {
    RockFiles out = rock;
    for (auto& [file, bytes] : out.files) {
      file = name + file.substr(std::strlen(kTried));
      if (!file.ends_with(".bp")) continue;
      for (size_t at = 0; (at = bytes.find(kTried, at)) != std::string::npos; at += name.size()) bytes.replace(at, std::strlen(kTried), name);
    }
    return out;
  }
};

std::string MapCommands::OwnPropPath(const std::string& name) { return std::string(render::kOwnProps) + name + "/" + name + "_prop.bp"; }

bool MapCommands::RockBytesOf(const std::string& material, const std::shared_ptr<const RockSurface>& kept, RockBytes* out, std::string* why) {
  out->material = material;
  if (kept && kept->name == material) return out->surface = kept, true;
  if (!IsRockMaterial(material)) return *why = "there is no material \"" + material + "\" for a rock; material_list with for rock gives the names", false;
  JsonValue listed;
  render::ReadJson(vfs_->ReadFile(std::string(render::kRemasteredTerrain) + "/remap.json").value_or("{}"), &listed, why);
  const std::string files = render::kRemasteredTerrain + listed["materials"][material]["dir"].StringOr("") + "/" + material;
  out->albedo = vfs_->ReadFile(files + "_albedo_4k.dds").value_or(""), out->arh = vfs_->ReadFile(files + "_arh_4k.dds").value_or("");
  return true;
}

bool MapCommands::RockSurfaceOf(const std::string& material, std::shared_ptr<const RockSurface>* kept, std::string* why) {
  RockBytes bytes;
  if (!RockBytesOf(material, *kept, &bytes, why)) return false;
  if (!bytes.Unpack()) return *why = "the material " + material + " cannot be read", false;
  *kept = bytes.surface;
  return true;
}

// (not those whose licence keeps them on this PC)
bool MapCommands::IsRockMaterial(const std::string& name) { return IsMaterial(name) && name.find("_fab_") == std::string::npos; }

bool MapCommands::MakeTried(const RockValues& values, bool draft, std::string* why) {
  if (!RockSurfaceOf(values.material, &rockSurface_, why) || (values.soil > 0 && !RockSurfaceOf(values.ground, &rockGround_, why))) return false;
  ShowTried(values, MakeRock(values, *rockSurface_, values.soil > 0 ? rockGround_.get() : nullptr, kTried, draft), !draft);
  return true;
}

void MapCommands::ShowTried(const RockValues& values, RockFiles made, bool whole) {
  rock_->values = values;
  rock_->whole = whole;
  rock_->made = std::move(made);
  const std::string folder = std::string(render::kOwnProps) + kTried + "/";
  {
    const std::unique_lock<std::shared_mutex> files(render::FilesLock());  // [landmaker]
    for (const auto& [name, bytes] : rock_->made.files)
      if (!vfs_->SetMemoryFile(folder + name, bytes)) vfs_->MountMemoryFile(folder + name, bytes);
  }
  picture_->world()->RenewProp(OwnPropPath(kTried));
  ShowProps();
}

bool MapCommands::BeginRock(const RockValues& values, const std::shared_ptr<RockWork>& work, std::string* why) {
  if (!RockBytesOf(values.material, rockSurface_, &work->stone, why) || (values.soil > 0 && !RockBytesOf(values.ground, rockGround_, &work->ground, why))) return false;
  work->values = values;
  work->making = work_ + "/props_making", work->removed = work_ + "/props_removed", work->props = PropFolder(), work->packer = TexconvThere(texconv);
  work->made = std::async(std::launch::async, [w = work.get()] { return w->Make(); });
  rockWork_ = work;
  return true;
}

bool MapCommands::BeginUndoneRock(const RockValues& values, const std::string& answer) {
  const auto work = std::make_shared<RockWork>();
  work->answer = answer;
  std::string why;
  return BeginRock(values, work, &why) || (Failed(why), true);
}

// (no other command runs in between: the rock that stands there is the one it was begun from)
bool MapCommands::GoOnRock() {
  if (rockWork_->made.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
  const std::shared_ptr<RockWork> work = std::exchange(rockWork_, nullptr);
  const bool made = work->made.get();
  if (!work->keep.empty()) return RocksKept(work.get(), made), true;
  if (!made) return Failed(work->why), true;
  rockSurface_ = work->stone.surface;
  if (work->ground.surface) rockGround_ = work->ground.surface;
  if (work->opened) CloseRock(false), rock_ = work->opened;
  ShowTried(work->values, std::move(work->files), true);
  Done(work->opened ? RockOpened(work->opened) : !work->answer.empty() ? work->answer + "," + RockJson().substr(1) + "}" : RockWasSet(work->values));
  return true;
}

void MapCommands::RocksKept(RockWork* work, bool made) {
  if (made) {
    rockSurface_ = work->stone.surface;
    if (work->ground.surface) rockGround_ = work->ground.surface;
  }
  std::vector<std::string> names;
  for (const RockWork::Kept& k : work->keep) names.push_back(k.name);
  std::string why = work->why;
  const bool put = work->PutInPlace(&why);
  if (!made || !put) names.resize(names.size() - work->keep.size());  // (those of a set that came before it are there)
  for (const std::string& n : names) {
    ServeProp(n);
    picture_->world()->RenewProp(OwnPropPath(n));  // (one of that name that stands there already)
    for (const render::OverlayProp& p : ground_.props->placed)
      if (ground_.props->kinds[p.kind] == OwnPropPath(n)) ground_.saved = Ground::kOutdated;  // (the map has a copy of the old one: no undo makes it fit again)
  }
  propsOf_.clear();  // (prop_list has them now)
  if (!made || !put) return Failed(why);
  if (queue_.front().name == "rock_more") {
    std::string list = Quoted(rock_->name);
    for (const std::string& n : names) list += "," + Quoted(n);
    return Done("{\"saved\":[" + list + "]}");
  }
  rock_->name = names.front();
  const std::string kind = OwnPropPath(names.front());
  std::string json = "{\"saved\":" + Quoted(names.front()) + ",\"prop\":" + Quoted(kind.substr(1, kind.size() - 9));
  if (work->place) {  // it stays where it stands, as a prop; the one being made is put away
    Change change{"prop_place", ground_.layers, ground_.layers, {}, {}, {}, {}, {}};
    render::OverlayProp p = rock_->at;
    p.number = ground_.props->NextNumber();
    p.kind = ground_.props->Kind(kind);
    change.props.added.push_back(p);
    CloseRock(false);
    ChangeProps(std::move(change));
    json += ",\"number\":" + std::to_string(p.number);
  }
  std::string kept;
  for (const std::string& folder : work->aside) kept += (kept.empty() ? "" : ",") + Quoted(folder);
  if (!kept.empty()) json += ",\"other_props_kept\":[" + kept + "]";
  Done(json + "}");
}

// The view comes near, if it is asked to.
std::string MapCommands::RockOpened(const std::shared_ptr<RockTry>& fresh) {
  if (fresh->look) {
    camera.target.x = rock_->at.x, camera.target.z = rock_->at.z;
    camera.distance = 3.2f * std::max({rock_->made.size[0], 1.3f * rock_->made.size[1], rock_->made.size[2]});
    camera.pitch = 0.45f;
    lift = 0.4f * rock_->made.size[1];
    Settle();
  }
  return RockJson() + ",\"view\":" + View(camera) + "}";
}

// All drafts and the whole one after them are one step of undo.
std::string MapCommands::RockWasSet(const RockValues& values) {
  const std::shared_ptr<const RockValues> from = std::exchange(rockFrom_, nullptr);
  if (from && !(*from == values)) {
    Change change{"rock_set", ground_.layers, ground_.layers, {}, {}, {}, {}, {}};
    change.rockBefore = from, change.rockAfter = std::make_shared<RockValues>(values);
    Remember(std::move(change));
  }
  return RockJson() + "}";
}

void MapCommands::AddTried(render::OverlayProps* props) {
  if (!rock_) return;
  render::OverlayProp p = rock_->at;
  p.number = kTriedNumbers;
  p.kind = props->Kind(OwnPropPath(kTried));
  props->placed.push_back(p);
}

void MapCommands::CloseRock(bool back) {
  if (!rock_) return;
  if (back) camera = rock_->before, lift = rock_->liftBefore, Settle();
  rock_.reset(), rockFrom_.reset();
  for (std::deque<Change>* list : {&undo_, &redo_}) std::erase_if(*list, [](const Change& c) { return c.command == "rock_set"; });
}

void MapCommands::UndoRock(const std::shared_ptr<const RockValues>& values) {
  std::string why;
  if (rock_ && values && !MakeTried(*values, false, &why)) std::fprintf(stderr, "moho64map: rock: %s\n", why.c_str());
}

std::string MapCommands::RockJson() const {
  std::string triangles;
  for (const int t : rock_->made.triangles) triangles += (triangles.empty() ? "" : ",") + std::to_string(t);
  const float* s = rock_->made.size;
  return "{\"rock\":" + ValuesJson(rock_->values) + ",\"name\":" + (rock_->name.empty() ? "null" : Quoted(rock_->name)) + ",\"x\":" + Number(rock_->at.x) + ",\"z\":" + Number(rock_->at.z) + ",\"size\":[" + Number(s[0]) + "," +
         Number(s[1]) + "," + Number(s[2]) + "],\"triangles\":[" + triangles + "],\"texture\":" + Number(rock_->made.texture);
}

std::vector<std::string> MapCommands::OwnProps() const {
  std::vector<std::string> names;
  std::error_code no;
  for (auto it = std::filesystem::directory_iterator(std::filesystem::path(PropFolder()), no); !no && it != std::filesystem::directory_iterator(); it.increment(no)) {
    const std::string name = NameOf(it->path().filename());
    if (std::filesystem::exists(it->path() / (name + "_prop.bp"), no)) names.push_back(name);
  }
  std::sort(names.begin(), names.end());
  return names;
}

void MapCommands::ServeProp(const std::string& name) {
  const std::unique_lock<std::shared_mutex> files(render::FilesLock());  // [landmaker]
  if (!vfs_->Exists(OwnPropPath(name))) vfs_->Mount(PropFolder() + "/" + name, render::kOwnProps + name);
}

std::string MapCommands::Texconv() const { return TexconvThere(texconv); }

bool MapCommands::TakeProp(const std::string& name) {
  {
    const std::unique_lock<std::shared_mutex> files(render::FilesLock());
    vfs_->Mount(PropFolder() + "/" + name, render::kOwnProps + name);  // (always: one of that name removed before is still known by its old files)
  }
  if (there_)
    for (const std::string& path : vfs_->FindFiles(render::kOwnProps + name, "*_prop.bp")) picture_->world()->RenewProp(path);
  propsOf_.clear();  // (prop_list has it now)
  return vfs_->Exists(OwnPropPath(name));
}

// Whether a prop's path is of the player's own set of this name (a set of plants has several props).
bool MapCommands::OfOwnProp(const std::string& path, const std::string& name) { return path.starts_with(render::kOwnProps + name + "/"); }

// The player's own props that stand on the open map, to be copied to it: `folder` gets one folder each.
bool MapCommands::OwnPropFiles(const std::string& folder, std::vector<std::pair<std::string, std::string>>* out, std::string* why) {
  propsAside_.clear();
  std::set<std::string> used;
  for (const render::OverlayProp& p : ground_.props->placed)
    if (const std::string& kind = ground_.props->kinds[p.kind]; kind.starts_with(render::kOwnProps)) {
      if (!render::OwnPropPlace(kind)) return *why = "the prop " + kind + " is not one of a folder of your own props: take it off the map. Nothing was saved", false;
      used.insert(kind.substr(std::strlen(render::kOwnProps), kind.rfind('/') - std::strlen(render::kOwnProps)));
    }
  for (const std::string& name : used) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string& path : vfs_->FindFiles(render::kOwnProps + name, "*")) {
      if (path.ends_with("_order.json") || path.ends_with("_sheet.png") || path.ends_with("_atlas.png")) continue;  // [plantmaker] (for making it, and to judge it by: nothing the game reads, and an order names folders of this computer)
      // (one that is known and cannot be read - its folder was put away, another program holds it - would go over the map's good copy as an empty file)
      auto bytes = vfs_->ReadFile(path);
      if (std::error_code no; !bytes && vfs_->ReadFile(OwnPropPath(name)) && !std::filesystem::exists(std::filesystem::path(PropFolder() + path.substr(std::strlen(render::kOwnProps) - 1)), no) && !no) {  // (one of a prop of that name removed before: TakeProp)
        std::fprintf(stderr, "moho64map: %s is not there any more and is left out\n", path.c_str());
        continue;
      }
      if (!bytes) return *why = "the file " + path.substr(path.rfind('/') + 1) + " of your own prop " + name + " cannot be read: nothing was saved. Take that prop off the map, or put its folder back into " + PropFolder(), false;
      files.emplace_back(path.substr(path.rfind('/') + 1), std::move(*bytes));
    }
    if (files.empty()) return *why = "the files of your own prop " + name + " are not there", false;
    if (OtherProp(folder + "/" + name, name)) {
      std::error_code error;
      std::filesystem::create_directories(std::filesystem::path(work_ + "/props_removed"), error);
      const std::string base = work_ + "/props_removed/" + name + "_of_" + ground_.map;
      std::string to = base;
      for (int n = 2; std::filesystem::exists(std::filesystem::path(to), error); ++n) to = base + "_" + std::to_string(n);
      std::filesystem::copy(std::filesystem::path(folder + "/" + name), std::filesystem::path(to), error);
      if (error) return *why = "the map has another prop named " + name + ", and no copy of it could be put aside: " + error.message() + ". Nothing was saved", false;
      std::printf("moho64map: the map's own %s was another one than yours: kept in %s\n", name.c_str(), to.c_str());
      propsAside_.push_back(to);
    }
    for (auto& [file, bytes] : files) out->emplace_back(folder + "/" + name + "/" + file, std::move(bytes));
  }
  return true;
}

bool MapCommands::OtherProp(const std::string& theirs, const std::string& name) const {
  std::error_code no;
  for (auto it = std::filesystem::directory_iterator(std::filesystem::path(theirs), no); !no && it != std::filesystem::directory_iterator(); it.increment(no)) {
    const std::string file = NameOf(it->path().filename()), mine = PropFolder() + "/" + name + "/" + file;
    std::error_code gone;
    if (std::filesystem::is_regular_file(std::filesystem::path(mine), gone) && ReadHost(theirs + "/" + file) != ReadHost(mine)) return true;
  }
  return false;
}

std::string MapCommands::PropsAside() const {
  std::string out;
  for (const std::string& folder : propsAside_) out += (out.empty() ? "" : ",") + Quoted(folder);
  return out.empty() ? out : ",\"other_props_kept\":[" + out + "]";
}

// One that a map uses and the player's own list lacks (the map came from elsewhere): taken from the map's copy.
void MapCommands::FetchOwnProps(const std::string& folder) {
  std::error_code no;
  for (auto it = std::filesystem::directory_iterator(std::filesystem::path(folder), no); !no && it != std::filesystem::directory_iterator(); it.increment(no)) {
    const std::string name = NameOf(it->path().filename());
    if (!std::filesystem::exists(it->path() / (name + "_prop.bp"), no)) continue;
    if (std::filesystem::exists(std::filesystem::path(PropFolder() + "/" + name), no)) {
      if (OtherProp(folder + "/" + name, name)) std::printf("moho64map: this map has another prop named %s than yours: yours is shown, and a save keeps the map's in props_removed\n", name.c_str());
      continue;
    }
    if (std::none_of(ground_.props->kinds.begin(), ground_.props->kinds.end(), [&](const std::string& k) { return OfOwnProp(k, name); })) continue;
    std::filesystem::create_directories(std::filesystem::path(PropFolder()), no);
    std::filesystem::copy(it->path(), std::filesystem::path(PropFolder() + "/" + name), no);
    ServeProp(name);
    propsOf_.clear();
  }
}

bool MapCommands::DoRocks(const std::string& name, const JsonValue& v) {
  if (!name.starts_with("rock_")) return false;
  auto done = [this](const std::string& json) { return Done(json), true; };
  auto failed = [this](const std::string& why) { return Failed(why), true; };
  std::string why;
  auto lower = [](std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  auto good = [](const std::string& n) { return !n.empty() && n.size() <= 40 && n[0] >= 'a' && n[0] <= 'z' && n.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos; };
  auto kinds = [] {
    std::string list;
    for (const RockKind& k : RockKinds()) list += (list.empty() ? "kind is one of " : ", ") + std::string(k.name);
    return list;
  };
  const std::string called = v["name"].StringOr("");
  if (name == "rock_remove") {  // (put aside, not deleted)
    const std::vector<std::string> own = OwnProps();
    if (std::find(own.begin(), own.end(), called) == own.end()) return failed("there is no rock \"" + called + "\" of your own");
    for (const render::OverlayProp& p : ground_.props->placed)
      if (OfOwnProp(ground_.props->kinds[p.kind], called)) return failed(called + " stands on this map: take it off first");
    std::error_code error;
    const std::string aside = work_ + "/props_removed";
    std::filesystem::create_directories(std::filesystem::path(aside), error);
    std::string to = aside + "/" + called;
    for (int n = 2; std::filesystem::exists(std::filesystem::path(to), error); ++n) to = aside + "/" + called + "_" + std::to_string(n);
    std::filesystem::rename(std::filesystem::path(PropFolder() + "/" + called), std::filesystem::path(to), error);
    if (error) return failed(called + " could not be put aside");
    if (rock_ && rock_->name == called) rock_->name.clear();
    propsOf_.clear();
    return done("{\"removed\":" + Quoted(called) + "}");
  }
  if (name == "rock_close") {
    CloseRock(true);
    ShowProps();
    return done("{\"rock\":null,\"view\":" + View(camera) + "}");
  }
  if (ground_.shown != "ours") return failed("the map is shown without the changes: overlay_show ours first");
  if (name == "rock_open") {
    RockValues values;
    const std::string kind = lower(v["kind"].StringOr("boulder"));
    if (!called.empty()) {
      JsonValue saved;
      const std::string text = good(called) ? ReadHost(PropFolder() + "/" + called + "/rock.json") : "";
      if (text.empty() || !render::ReadJson(text, &saved, &why)) return failed("there is no rock \"" + called + "\" of your own");
      values.kind = saved["kind"].StringOr("boulder");
      Take(saved, &values);
    } else if (const RockKind* k = FindRockKind(kind)) {
      values = k->start;
    } else {
      return failed(kinds());
    }
    if (!IsRockMaterial(values.material)) {  // (a set without it: the first rock there is)
      IsMaterial("");
      for (const std::string& m : materials_)
        if (IsRockMaterial(m) && (m.find("rock") != std::string::npos || !IsRockMaterial(values.material))) values.material = m;
    }
    Take(v, &values);
    auto fresh = std::make_shared<RockTry>();
    fresh->before = rock_ ? rock_->before : camera;
    fresh->liftBefore = rock_ ? rock_->liftBefore : lift;
    fresh->at.x = static_cast<float>(v["x"].NumberOr(rock_ ? rock_->at.x : camera.target.x)), fresh->at.z = static_cast<float>(v["z"].NumberOr(rock_ ? rock_->at.z : camera.target.z));
    fresh->name = called;
    if (!picture_->world()->LandThere(fresh->at.x, fresh->at.z)) return failed("there is no land there: off the map, and no land outside it");
    fresh->look = v["look"].kind != JsonValue::Bool || v["look"].boolean;
    if (v["draft"].kind != JsonValue::Bool || !v["draft"].boolean) {
      const auto work = std::make_shared<RockWork>();
      work->opened = fresh;
      return BeginRock(values, work, &why) || failed(why);
    }
    if (!RockSurfaceOf(values.material, &rockSurface_, &why) || (values.soil > 0 && !RockSurfaceOf(values.ground, &rockGround_, &why))) return failed(why);  // (before the one that stands there goes)
    CloseRock(false);
    rock_ = fresh;
    if (!MakeTried(values, true, &why)) return rock_.reset(), ShowProps(), failed(why);
    return done(RockOpened(fresh));
  }
  if (!rock_) return failed("no rock is being made: rock_open first");
  if (name == "rock_set") {
    RockValues values = rock_->values;
    if (v["kind"].kind == JsonValue::String) {
      const RockKind* k = FindRockKind(lower(v["kind"].text));
      if (!k) return failed(kinds());
      if (values.kind != k->name) {  // (its own sizes; the surface and the seed stay)
        const RockValues was = std::exchange(values, k->start);
        values.seed = was.seed, values.material = was.material, values.moss = was.moss, values.snow = was.snow, values.soil = was.soil, values.glow = was.glow, values.ground = was.ground;
      }
    }
    Take(v, &values);
    if (!rockFrom_) rockFrom_ = std::make_shared<RockValues>(rock_->values);  // (what undo goes back to: from before the first draft)
    if (v["draft"].kind != JsonValue::Bool || !v["draft"].boolean) return BeginRock(values, std::make_shared<RockWork>(), &why) || failed(why);
    if (!MakeTried(values, true, &why)) return failed(why);
    return done(RockJson() + "}");
  }
  if (name == "rock_save") {
    if (!good(called)) return failed("name takes small letters, digits and _, a letter first, at most 40");
    const auto work = std::make_shared<RockWork>();
    work->keep.push_back({called, rock_->values});
    work->place = v["place"].kind == JsonValue::Bool && v["place"].boolean;
    if (rock_->whole) work->there = rock_;
    return BeginRock(rock_->values, work, &why) || failed(why);
  }
  // rock_more
  if (rock_->name.empty()) return failed("rock_save first: the others are named after it");
  const std::string base = rock_->name;
  const std::vector<std::string> own = OwnProps();
  const auto work = std::make_shared<RockWork>();
  RockValues values = rock_->values;
  for (int n = 2; work->keep.size() < static_cast<size_t>(v["count"].number); ++n) {
    const std::string next = base + "_" + std::to_string(n);
    if (std::find(own.begin(), own.end(), next) != own.end()) continue;
    if (!good(next)) return failed("the name is too long for a set: rock_save with a shorter one first");
    values.seed = rock_->values.seed + n * 101;
    // (no two of a set the same size)
    const float by = 0.8f + 0.1f * static_cast<float>(n * 7 % 5);
    values.width = rock_->values.width * by, values.height = rock_->values.height * by;
    work->keep.push_back({next, values});
  }
  return BeginRock(rock_->values, work, &why) || failed(why);
}

}  // namespace maptool
