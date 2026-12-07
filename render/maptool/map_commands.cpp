// (map_commands.h)
#include "map_commands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "../world.h"
#include "picture_file.h"

namespace maptool {

using render::JsonValue;

namespace {

constexpr float kDegree = 3.14159265f / 180.0f;

struct Value {
  const char* name;
  const char* type;  // number, text, yesno, views (a list of cameras)
  bool needed;
  double low, high;  // a number's
  const char* what;
};
struct Command {
  const char* name;
  const char* what;
  std::vector<Value> values;
};

const std::vector<Value>& CameraValues() {
  static const std::vector<Value> values = {
      {"x", "number", false, -4096, 8192, "the place looked at, west to east, world units (0: the map's west edge)"},
      {"z", "number", false, -4096, 8192, "the place looked at, north to south, world units (0: the map's north edge)"},
      {"distance", "number", false, 3, 6000, "from the eye to that place, world units (40 close to units, 150 a base, 1100 a whole map of 1024)"},
      {"pitch", "number", false, 2, 90, "degrees above the horizon: 90 straight down, 55 a slant, 15 along the ground"},
      {"heading", "number", false, -360, 360, "degrees: 0 looks north (north is up), 90 looks west, 180 south, 270 east"},
  };
  return values;
}

const std::vector<Command>& Commands() {
  static const std::vector<Command> commands = {
      {"help", "Every command with its values.", {}},
      {"status", "What the tool shows: the map, the view, the light, the looks, the time the card takes for a frame.", {}},
      {"map_list", "The maps there are, by name.", {{"search", "text", false, 0, 0, "only names that contain this"}}},
      {"map_open",
       "Opens a map and shows the whole of it. Answers when it is shown (some seconds).",
       {{"map", "text", true, 0, 0, "its name as map_list gives it, such as X1CA_001"}}},
      {"map_info", "The map shown: its size, water, light, ground layers (texture and repeat) and counts.", {}},
      {"view_get", "The window's camera.", {}},
      {"view_set", "Moves the window's camera. What is not given stays as it is.", CameraValues()},
      {"view_whole", "Shows the whole map in the window.", {}},
      {"view_shot",
       "Makes one or several pictures of the map. Without views: what the window looks at. The window stays where it is.",
       {{"views", "views", false, 0, 0, "up to 12 cameras, each with x, z, distance, pitch, heading; what is not given is the window's"},
        {"width", "number", false, 64, 7680, "pixels (1280)"},
        {"height", "number", false, 64, 4320, "pixels (720)"},
        {"name", "text", false, 0, 0, "the files' name: letters, digits, - and _ (shot)"},
        {"png", "yesno", false, 0, 0, "PNG, exact and large, instead of JPEG"}}},
      {"light_set",
       "The hour and the weather shown. Without any value, or with own: the map's own light.",
       {{"hour", "number", false, 0, 24, "6 sunrise, 12 noon, 18 sunset, 0 night"},
        {"weather", "text", false, 0, 0, "clear, fair, cloudy, overcast, rain, storm, fog or snow (fair)"},
        {"strength", "number", false, 0, 1, "how hard it rains or snows, how thick the fog is (0.5)"},
        {"own", "yesno", false, 0, 0, "the map's own light"}}},
      {"looks_set",
       "Switches the remastered looks, all on at first. What is not given stays.",
       {{"atmosphere", "yesno", false, 0, 0, "light in the air, clouds, sky"},
        {"soft_shadows", "yesno", false, 0, 0, "soft shadows"},
        {"ray_tracing", "yesno", false, 0, 0, "bounced light by ray tracing, where the card can"},
        {"weather_effects", "yesno", false, 0, 0, "rain, waves, surf"},
        {"ground_detail", "yesno", false, 0, 0, "grass, plants and fine ground detail"}}},
      {"ground_at",
       "The ground at a place of the map: its height, the water's depth over it, its slope.",
       {{"x", "number", true, 0, 8192, "west to east, world units"}, {"z", "number", true, 0, 8192, "north to south, world units"}}},
      {"unit_place",
       "Stands a unit on the map, to see its size beside the ground. Only a figure: it is not saved.",
       {{"unit", "text", true, 0, 0, "its blueprint id, such as uel0201 (a tank), uel0001 (a commander), ueb0101 (a factory)"},
        {"x", "number", true, 0, 8192, "west to east, world units"},
        {"z", "number", true, 0, 8192, "north to south, world units"},
        {"heading", "number", false, -360, 360, "degrees it is turned (0)"},
        {"lift", "number", false, 0, 500, "so high over the ground or the water (0)"}}},
      {"unit_clear", "Takes the placed units away.", {}},
      {"quit", "Closes the map tool.", {}},
  };
  return commands;
}

const Command* Find(const std::string& name) {
  for (const Command& c : Commands())
    if (name == c.name) return &c;
  return nullptr;
}

std::string Number(double v) {
  char text[40];
  snprintf(text, sizeof text, "%.6g", std::isfinite(v) ? v : 0.0);
  return text;
}
std::string YesNo(bool v) { return v ? "true" : "false"; }
std::string Triple(const render::Vec3& v) { return "[" + Number(v.x) + "," + Number(v.y) + "," + Number(v.z) + "]"; }

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
// "/maps/x1ca_001/x1ca_001.scmap" -> "x1ca_001"
std::string NameOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  const std::string file = path.substr(slash == std::string::npos ? 0 : slash + 1);
  return file.substr(0, file.rfind('.'));
}

// Is everything in `v` one of `values`, of its kind and in its range?
bool Check(const std::vector<Value>& values, const JsonValue& v, std::string* why) {
  if (v.kind != JsonValue::Object && v.kind != JsonValue::Null) {
    *why = "the values must be an object";
    return false;
  }
  for (const auto& m : v.members) {
    const Value* known = nullptr;
    std::string names;
    for (const Value& k : values) {
      if (m.first == k.name) known = &k;
      names += (names.empty() ? "" : ", ") + std::string(k.name);
    }
    if (!known) {
      *why = "there is no value \"" + m.first + "\"" + (names.empty() ? " (this takes none)" : "; there are: " + names);
      return false;
    }
    const std::string type = known->type;
    if (m.second.kind == JsonValue::Null) continue;
    if (type == "number") {
      if (m.second.kind != JsonValue::Number || !std::isfinite(m.second.number) || m.second.number < known->low || m.second.number > known->high) {
        *why = m.first + " must be a number from " + Number(known->low) + " to " + Number(known->high);
        return false;
      }
    } else if (type == "text") {
      if (m.second.kind != JsonValue::String || m.second.text.size() > 200) {
        *why = m.first + " must be a text of at most 200 letters";
        return false;
      }
    } else if (type == "yesno") {
      if (m.second.kind != JsonValue::Bool) {
        *why = m.first + " must be true or false";
        return false;
      }
    } else {  // views
      if (m.second.kind != JsonValue::Array || m.second.items.empty() || m.second.items.size() > 12) {
        *why = m.first + " must be a list of 1 to 12 cameras";
        return false;
      }
      for (const JsonValue& item : m.second.items) {
        std::string wrong = "must be an object";
        if (item.kind == JsonValue::Object && Check(CameraValues(), item, &wrong)) continue;
        *why = "a camera of " + m.first + ": " + wrong;
        return false;
      }
    }
  }
  for (const Value& k : values)
    if (k.needed && v[k.name].kind == JsonValue::Null) {
      *why = std::string(k.name) + " is missing: " + k.what;
      return false;
    }
  return true;
}

bool Yes(const JsonValue& v, bool fallback) { return v.kind == JsonValue::Bool ? v.boolean : fallback; }

// A name from outside that becomes part of a path: letters, digits and (`more`) - and _ only.
bool Plain(const std::string& s, size_t most, bool more) {
  if (s.empty() || s.size() > most) return false;
  for (const char c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && !(more && (c == '-' || c == '_'))) return false;
  return true;
}

}  // namespace

std::string Quoted(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char code[8];
      snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += code;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string CommandList() {
  auto values = [](const std::vector<Value>& list) {
    std::string out = "[";
    for (const Value& v : list) {
      out += std::string(out.size() > 1 ? "," : "") + "{\"name\":" + Quoted(v.name) + ",\"type\":" + Quoted(v.type) + ",\"needed\":" + YesNo(v.needed);
      if (std::string(v.type) == "number") out += ",\"low\":" + Number(v.low) + ",\"high\":" + Number(v.high);
      out += ",\"what\":" + Quoted(v.what) + "}";
    }
    return out + "]";
  };
  std::string out;
  for (const Command& c : Commands())
    out += std::string(out.empty() ? "" : ",") + "{\"name\":" + Quoted(c.name) + ",\"what\":" + Quoted(c.what) + ",\"values\":" + values(c.values) + "}";
  return "{\"commands\":[" + out + "],\"camera\":" + values(CameraValues()) + "}";  // (camera: what each of a list of views holds)
}

MapCommands::MapCommands(render::WorldPicture* picture, const moho::Vfs* vfs, const std::string& work) : picture_(picture), vfs_(vfs), work_(work) {
  maps_ = vfs_->FindFiles("/maps", "*.scmap");
  ApplyLooks();
}

void MapCommands::Run(const std::string& name, const JsonValue& values, Answer answer) {
  const Command* c = Find(name);
  std::string why;
  if (!c) return answer(false, Quoted("there is no command \"" + name + "\"; help lists them"));
  if (!Check(c->values, values, &why)) return answer(false, Quoted(name + ": " + why));
  if (queue_.size() >= 200) return answer(false, Quoted("200 commands are waiting already"));
  queue_.push_back({name, values, std::move(answer)});
}

void MapCommands::Done(const std::string& json) { queue_.front().answer(true, json); }
void MapCommands::Failed(const std::string& why) { queue_.front().answer(false, Quoted(queue_.front().name + ": " + why)); }

void MapCommands::Step(double tick) {
  // (what takes no frames is done at once, as many as wait)
  while (!queue_.empty() && !quit_) {
    const bool done = begun_ ? GoOn(tick) : Begin(tick);
    begun_ = !done;
    if (!done) return;
    queue_.pop_front();
  }
}

void MapCommands::Settle() {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  camera.distance = std::clamp(camera.distance, 3.0f, 6000.0f);
  camera.pitch = std::clamp(camera.pitch, 2 * kDegree, 90 * kDegree);
  if (w <= 0) return;
  camera.target.x = std::clamp(camera.target.x, -0.25f * w, 1.25f * w);
  camera.target.z = std::clamp(camera.target.z, -0.25f * h, 1.25f * h);
  camera.target.y = picture_->GroundHeight(std::clamp(camera.target.x, 0.0f, w), std::clamp(camera.target.z, 0.0f, h));
}

void MapCommands::WholeMap() {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  camera = render::Camera();
  camera.target = {w * 0.5f, 0, h * 0.5f};
  camera.distance = 1.1f * std::max(w, h);
  camera.pitch = 90 * kDegree;
  Settle();
}

bool MapCommands::CameraFrom(const JsonValue& v, render::Camera* c, std::string* why) const {
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  c->target.x = static_cast<float>(v["x"].NumberOr(c->target.x));
  c->target.z = static_cast<float>(v["z"].NumberOr(c->target.z));
  c->distance = static_cast<float>(v["distance"].NumberOr(c->distance));
  if (v["pitch"].kind == JsonValue::Number) c->pitch = static_cast<float>(v["pitch"].number) * kDegree;
  if (v["heading"].kind == JsonValue::Number) c->heading = static_cast<float>(v["heading"].number) * kDegree;
  if (c->target.x < -0.25f * w || c->target.x > 1.25f * w || c->target.z < -0.25f * h || c->target.z > 1.25f * h) {
    *why = "x " + Number(c->target.x) + ", z " + Number(c->target.z) + " lies far outside the map, which is " + Number(w) + " x " + Number(h);
    return false;
  }
  c->target.y = picture_->GroundHeight(std::clamp(c->target.x, 0.0f, w), std::clamp(c->target.z, 0.0f, h));
  return true;
}

std::string MapCommands::View(const render::Camera& c) const {
  float heading = std::fmod(c.heading / kDegree, 360.0f);
  if (heading < 0) heading += 360;
  return "{\"x\":" + Number(c.target.x) + ",\"z\":" + Number(c.target.z) + ",\"distance\":" + Number(c.distance) + ",\"pitch\":" + Number(c.pitch / kDegree) +
         ",\"heading\":" + Number(heading) + "}";
}

std::string MapCommands::Looks() const {
  std::string light = "\"the map's own\"";
  if (!ownLight_)
    light = "{\"hour\":" + Number(hour_) + ",\"weather\":" + Quoted(render::WorldPicture::WeatherKinds()[static_cast<size_t>(weather_)]) + ",\"strength\":" + Number(strength_) + "}";
  return "\"light\":" + light + ",\"looks\":{\"atmosphere\":" + YesNo(atmosphere_) + ",\"soft_shadows\":" + YesNo(softShadows_) + ",\"ray_tracing\":" +
         YesNo(rayTracing_ && picture_->RayTracingSupported()) + ",\"weather_effects\":" + YesNo(weatherEffects_) + ",\"ground_detail\":" + YesNo(groundDetail_) + "}";
}

void MapCommands::ApplyLooks() {
  picture_->SetAtmosphere(atmosphere_);
  picture_->SetSoftShadows(softShadows_);
  picture_->SetRayTracing(rayTracing_);
  picture_->SetWeatherEffects(weatherEffects_);
  picture_->SetGroundDetail(groundDetail_);
}

std::string MapCommands::Info() const {
  const render::MapData& m = picture_->world()->map;
  std::string out = "{\"map\":" + Quoted(map_) + ",\"width\":" + Number(m.width) + ",\"height\":" + Number(m.height) + ",\"ground_shader\":" + Quoted(m.shader);
  if (!m.heights.empty()) {
    const auto ends = std::minmax_element(m.heights.begin(), m.heights.end());
    out += ",\"lowest\":" + Number(*ends.first * m.heightScale) + ",\"highest\":" + Number(*ends.second * m.heightScale);
  }
  out += ",\"water_height\":" + (m.water.present ? Number(m.water.elevation) : std::string("null"));
  out += ",\"sun\":{\"toward\":" + Triple(m.lighting.sunDirection) + ",\"colour\":" + Triple(m.lighting.sunColor) + ",\"fill\":" + Triple(m.lighting.shadowFill) +
         ",\"ambience\":" + Triple(m.lighting.sunAmbience) + ",\"multiplier\":" + Number(m.lighting.multiplier) + "}";
  out += ",\"layers\":[";
  bool first = true;
  for (int i = 0; i < 10; ++i) {
    if (m.albedo[i].texture.empty()) continue;
    out += std::string(first ? "" : ",") + "{\"layer\":" + Number(i) +
           ",\"is\":" + (i == 0 ? "\"the ground under all others\"" : i == 9 ? "\"the wide tint over all\"" : "\"painted by its mask\"") +
           ",\"texture\":" + Quoted(m.albedo[i].texture) + ",\"repeat\":" + Number(m.albedo[i].scale);
    if (i < 9 && !m.normal[i].texture.empty()) out += ",\"normals\":" + Quoted(m.normal[i].texture);
    out += "}";
    first = false;
  }
  return out + "],\"decals\":" + Number(static_cast<double>(m.decals.size())) + ",\"props\":" + Number(static_cast<double>(m.props.size())) + "}";
}

bool MapCommands::Begin(double tick) {
  const JsonValue& v = queue_.front().values;
  const std::string& name = queue_.front().name;
  auto done = [this](const std::string& json) {
    Done(json);
    return true;
  };
  auto failed = [this](const std::string& why) {
    Failed(why);
    return true;
  };
  std::string why;

  if (name == "help") return done(CommandList());
  if (name == "quit") {
    quit_ = true;
    return done("{\"closing\":true}");
  }
  if (name == "status")
    return done("{\"map\":" + (HaveMap() ? Quoted(map_) : std::string("null")) + ",\"view\":" + View(camera) + "," + Looks() + ",\"units_placed\":" +
                Number(HaveMap() ? static_cast<double>(picture_->world()->figures.size()) : 0) + ",\"card_ms\":" + Number(picture_->LastStats().gpuMs) + ",\"shots_folder\":" + Quoted(work_ + "/shots") + "}");
  if (name == "map_list") {
    const std::string search = Lower(v["search"].StringOr(""));
    std::string out;
    int n = 0;
    for (const std::string& path : maps_) {
      if (Lower(NameOf(path)).find(search) == std::string::npos) continue;
      out += (n++ ? "," : "") + Quoted(NameOf(path));
    }
    return done("{\"count\":" + Number(n) + ",\"maps\":[" + out + "]}");
  }
  if (name == "map_open") {
    const std::string wanted = Lower(v["map"].text);
    const auto found = std::find_if(maps_.begin(), maps_.end(), [&](const std::string& path) { return Lower(NameOf(path)) == wanted; });
    if (found == maps_.end()) return failed("there is no map \"" + v["map"].text + "\"; map_list gives the names");
    picture_->SetLoadBudget(12);  // (nothing is played beside it: the map's share of each frame may be large)
    if (!picture_->BeginMap(*found)) return failed("the map could not be begun");
    opening_ = *found;
    return false;
  }

  if (!HaveMap()) return failed("no map is open: map_open first");
  if (name == "map_info") return done(Info());
  if (name == "view_get") return done(View(camera));
  if (name == "view_whole") {
    WholeMap();
    return done(View(camera));
  }
  if (name == "view_set") {
    render::Camera c = camera;
    if (!CameraFrom(v, &c, &why)) return failed(why);
    camera = c;
    return done(View(camera));
  }
  if (name == "view_shot") {
    const std::string label = v["name"].StringOr("shot");
    if (!Plain(label, 60, true)) return failed("name may hold letters, digits, - and _ only (at most 60)");
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d_%H%M%S", std::localtime(&now));
    const std::string kind = Yes(v["png"], false) ? ".png" : ".jpg";
    shots_.clear();
    shot_ = 0;
    shotWidth_ = static_cast<int>(v["width"].NumberOr(1280));
    shotHeight_ = static_cast<int>(v["height"].NumberOr(720));
    std::vector<JsonValue> views = v["views"].items;
    if (views.empty()) views.emplace_back();
    for (size_t i = 0; i < views.size(); ++i) {
      Shot s{camera, ""};
      if (!CameraFrom(views[i], &s.camera, &why)) return failed("view " + std::to_string(i + 1) + ": " + why);
      const std::string base = work_ + "/shots/" + label + "_" + when + (views.size() > 1 ? "_" + std::to_string(i + 1) : "");
      s.file = base + kind;
      for (int n = 2; FileThere(s.file); ++n) s.file = base + "_again" + std::to_string(n) + kind;  // (two in one second)
      shots_.push_back(s);
    }
    if (!NextShot(tick)) return failed("the picture could not be begun");
    return false;
  }
  if (name == "light_set") {
    const bool given = v["hour"].kind != JsonValue::Null || v["weather"].kind != JsonValue::Null || v["strength"].kind != JsonValue::Null;
    if (!given || Yes(v["own"], false)) {
      ownLight_ = true;
      picture_->ClearPhotoMoment();
      return done("{" + Looks() + "}");
    }
    if (v["weather"].kind == JsonValue::String) {
      const auto kinds = render::WorldPicture::WeatherKinds();
      const auto at = std::find(kinds.begin(), kinds.end(), Lower(v["weather"].text));
      if (at == kinds.end()) return failed("weather is one of clear, fair, cloudy, overcast, rain, storm, fog, snow");
      weather_ = static_cast<int>(at - kinds.begin());
    }
    hour_ = static_cast<float>(v["hour"].NumberOr(hour_));
    strength_ = static_cast<float>(v["strength"].NumberOr(strength_));
    ownLight_ = false;
    picture_->SetPhotoMoment(hour_, weather_, strength_);
    return done("{" + Looks() + "}");
  }
  if (name == "looks_set") {
    atmosphere_ = Yes(v["atmosphere"], atmosphere_);
    softShadows_ = Yes(v["soft_shadows"], softShadows_);
    rayTracing_ = Yes(v["ray_tracing"], rayTracing_);
    weatherEffects_ = Yes(v["weather_effects"], weatherEffects_);
    groundDetail_ = Yes(v["ground_detail"], groundDetail_);
    ApplyLooks();
    return done("{" + Looks() + "}");
  }
  if (name == "unit_clear") {
    picture_->world()->figures.clear();
    return done("{\"units_placed\":0}");
  }

  // at a place of the map: ground_at, unit_place
  float w = 0, h = 0;
  picture_->MapSize(&w, &h);
  const float x = static_cast<float>(v["x"].number), z = static_cast<float>(v["z"].number);
  if (x > w || z > h) return failed("that place is off the map, which is " + Number(w) + " x " + Number(h));
  if (name == "unit_place") {
    const std::string id = Lower(v["unit"].text);
    if (!Plain(id, 16, false) || !vfs_->GetFileInfo("/units/" + id + "/" + id + "_unit.bp")) return failed("there is no unit \"" + v["unit"].text + "\"");
    if (picture_->world()->figures.size() >= 200) return failed("200 units stand there already: unit_clear first");
    render::World::Figure f;
    f.unit = id;
    f.position = {x, picture_->GroundHeight(x, z) + static_cast<float>(v["lift"].NumberOr(0)), z};
    f.heading = static_cast<float>(v["heading"].NumberOr(0)) * kDegree;
    picture_->world()->figures.push_back(f);
    return done("{\"units_placed\":" + Number(static_cast<double>(picture_->world()->figures.size())) + "}");
  }
  const render::MapData& m = picture_->world()->map;
  auto at = [&](float px, float pz) { return picture_->TerrainHeight(std::clamp(px, 0.0f, w), std::clamp(pz, 0.0f, h)); };
  const float ground = at(x, z), dx = (at(x + 1, z) - at(x - 1, z)) * 0.5f, dz = (at(x, z + 1) - at(x, z - 1)) * 0.5f;
  return done("{\"height\":" + Number(ground) + ",\"water_depth\":" + Number(m.water.present ? std::max(0.0f, m.water.elevation - ground) : 0) +
              ",\"slope_degrees\":" + Number(std::atan(std::hypot(dx, dz)) / kDegree) + "}");
}

bool MapCommands::NextShot(double tick) {
  // (drawn at the size asked: the scene has its samples a pixel; 16 frames for the light to settle by that camera)
  return picture_->StartPhoto(shots_[shot_].camera, shotWidth_, shotHeight_, tick, 1, 16);
}

bool MapCommands::GoOn(double tick) {
  std::string why;
  if (queue_.front().name == "map_open") {
    if (picture_->MapFailed(&why)) {
      picture_->CancelMap();
      Failed("the map did not open: " + why);
      return true;
    }
    if (!picture_->MapReady() || !picture_->SwapMap()) return false;
    map_ = NameOf(opening_);
    if (!ownLight_) picture_->SetPhotoMoment(hour_, weather_, strength_);
    WholeMap();
    Done(Info());
    return true;
  }
  // view_shot
  std::vector<uint32_t> pixels;
  int w = 0, h = 0;
  if (!picture_->TakeDonePhoto(&pixels, &w, &h)) {
    if (picture_->PhotoAtWork()) return false;
    Failed("the card had no room for the picture: a smaller size may do");
    return true;
  }
  if (!WritePicture(shots_[shot_].file, pixels, w, h, &why)) {
    Failed("the picture could not be written: " + why);
    return true;
  }
  if (++shot_ < shots_.size()) {
    if (NextShot(tick)) return false;
    Failed("picture " + std::to_string(shot_ + 1) + " could not be begun");
    return true;
  }
  std::string out = "{\"map\":" + Quoted(map_) + "," + Looks() + ",\"width\":" + Number(w) + ",\"height\":" + Number(h) + ",\"pictures\":[";
  for (size_t i = 0; i < shots_.size(); ++i) out += std::string(i ? "," : "") + "{\"file\":" + Quoted(shots_[i].file) + ",\"view\":" + View(shots_[i].camera) + "}";
  Done(out + "]}");
  return true;
}

}  // namespace maptool
