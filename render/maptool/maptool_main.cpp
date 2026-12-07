// moho64map: the map tool, a program of its own (render/maptool/README.md). It draws a map as the game does and is steered by
// the mouse, the keys and commands from other programs (map_channel.h). The game need not run; its files are only read.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../remasters.h"
#include "../window.h"
#include "core/build_stamp.h"
#include "core/hostfs.h"
#include "map_channel.h"
#include "map_commands.h"
#include "script/mount.h"
#if __has_include("../../ui/takumi/panels.h")  // (the tool's panels, the interface's part: built without them where they are not there)
#include "../../ui/takumi/panels.h"
#define MAP_TOOL_PANELS 1
#endif

namespace {

constexpr const char* kTitle = "FA Remastered map tool";

struct Options {
  std::string fa, init, work, terrain;
  std::vector<std::string> maps, remasters;
  std::string map;
  int width = 1600, height = 900;
  bool behind = false;
};

int Usage() {
  std::fprintf(stderr,
               "usage: moho64map --fa <the game's folder> [--maps <folder of map folders>]... [--remasters <folder>]...\n"
               "                 [--init <init file>] [--work <folder>] [--map NAME] [--size WxH] [--behind]\n"
               "       moho64map --commands     the commands as JSON, and no window\n"
               "       moho64map --version\n"
               "  --terrain-overlay   a folder with a remap.json and ground materials, taken before the remasters' own\n"
               "  --init     what the game's init file mounts, in place of --fa\n"
               "  --work     where the tool writes: pictures and session.json (map-work beside the program)\n"
               "  --behind   the window opens without taking the keyboard\n");
  return 2;
}

bool Parse(int argc, char** argv, Options* o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--behind") {
      o->behind = true;
      continue;
    }
    if (i + 1 >= argc) return false;
    const std::string v = argv[++i];
    if (a == "--fa") o->fa = v;
    else if (a == "--init") o->init = v;
    else if (a == "--work") o->work = v;
    else if (a == "--maps") o->maps.push_back(v);
    else if (a == "--remasters") o->remasters.push_back(v);
    else if (a == "--terrain-overlay") o->terrain = v;
    else if (a == "--map") o->map = v;
    else if (a == "--size") {
      if (std::sscanf(v.c_str(), "%dx%d", &o->width, &o->height) != 2 || o->width < 320 || o->height < 200) return false;
    } else return false;
  }
  return !o->fa.empty() || !o->init.empty();
}

bool MountFiles(const Options& o, moho::Vfs* vfs) {
  if (!o.init.empty()) {
    std::vector<std::string> hooks;
    if (!moho::MountFromInitFile(o.init, {}, *vfs, hooks)) std::fprintf(stderr, "moho64map: --init %s could not be run\n", o.init.c_str());
  }
  // (before the game's own maps: a map of the same name here is the one found)
  for (const std::string& folder : o.maps)
    if (!vfs->Mount(folder, "/maps")) std::fprintf(stderr, "moho64map: --maps %s: no such folder\n", folder.c_str());
  if (!o.fa.empty()) {
    for (const char* pattern : {"/gamedata/*.nx2", "/gamedata/*.scd"})
      for (const std::string& name : moho::hostfs::Glob(o.fa + pattern)) vfs->Mount(o.fa + "/gamedata/" + name, "/");
    vfs->Mount(o.fa + "/maps", "/maps");
  }
  if (!o.terrain.empty() && !vfs->Mount(o.terrain, render::kRemasteredTerrain)) std::fprintf(stderr, "moho64map: --terrain-overlay %s: no such folder\n", o.terrain.c_str());
  for (const std::string& root : o.remasters) std::printf("moho64map: %d remastered units from %s\n", render::MountRemasters(vfs, root), root.c_str());
  return vfs->FileCount() > 0;
}

// The mouse and the keys on the window's camera: the right button turns and tilts, the middle one (or the arrows, WASD) moves,
// the wheel zooms toward what is under the pointer, Q and E turn, Home shows the whole map.
struct Steering {
  int x = 0, y = 0;
  bool Take(const render::Window& window, const std::vector<render::InputEvent>& events, float seconds, const render::WorldPicture& picture, render::Camera* c) {
    using render::InputEvent;
    bool whole = false;
    for (const InputEvent& e : events) {
      if (e.type == InputEvent::KeyDown && e.key == render::kKeyHome) whole = true;
      if (e.type == InputEvent::MouseMove) {
        const float dx = static_cast<float>(e.x - x), dy = static_cast<float>(e.y - y);
        if (window.MouseDown(1)) {
          c->heading -= dx * 0.005f;
          c->pitch += dy * 0.005f;
        } else if (window.MouseDown(2)) {
          const float by = c->distance * 2 * std::tan(c->fovY * 0.5f) / static_cast<float>(std::max(window.Height(), 1));
          Move(c, -dx * by, dy * by / std::max(std::sin(c->pitch), 0.3f));
        }
      }
      if (e.type != InputEvent::KeyDown && e.type != InputEvent::KeyUp) x = e.x, y = e.y;
      if (e.type == InputEvent::Wheel) {
        render::Vec3 hit;
        const float by = std::pow(0.85f, e.wheel);
        if (picture.GroundAt(static_cast<float>(e.x), static_cast<float>(e.y), &hit)) {
          c->target.x = hit.x + (c->target.x - hit.x) * by;
          c->target.z = hit.z + (c->target.z - hit.z) * by;
        }
        c->distance *= by;
      }
    }
    const float step = c->distance * seconds;
    auto down = [&](int a, int b) { return window.KeyDown(a) || window.KeyDown(b) ? 1.0f : 0.0f; };
    Move(c, step * (down('D', render::kKeyRight) - down('A', render::kKeyLeft)), step * (down('W', render::kKeyUp) - down('S', render::kKeyDown)));
    c->heading += seconds * 1.5f * (down('Q', 'Q') - down('E', 'E'));
    return whole;
  }
  // along the ground: `right` and `ahead` as the camera looks
  static void Move(render::Camera* c, float right, float ahead) {
    const float s = std::sin(c->heading), k = std::cos(c->heading);
    c->target.x += right * k - ahead * s;
    c->target.z += -right * s - ahead * k;
  }
};

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--version") return std::printf("moho64map: build %s\n", moho::BuildStamp()), 0;
  if (argc == 2 && std::string(argv[1]) == "--commands") return std::printf("%s\n", maptool::CommandList().c_str()), 0;
  Options o;
  if (!Parse(argc, argv, &o)) return Usage();
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::error_code ec;
  if (o.work.empty()) {
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH - 1);
    o.work = (std::filesystem::path(exe).parent_path() / "map-work").string();
  }
  o.work = std::filesystem::absolute(o.work, ec).generic_string();
  std::filesystem::create_directories(o.work + "/shots", ec);

  moho::Vfs vfs;
  if (!MountFiles(o, &vfs)) return std::fprintf(stderr, "moho64map: no game files found (--fa, --init)\n"), 1;
  std::string error;
  auto window = render::Window::Create(kTitle, o.width, o.height, &error, o.behind, false);
  if (!window) return std::fprintf(stderr, "moho64map: no window: %s\n", error.c_str()), 1;
  render::WorldPicture picture;
  picture.UseWindow(window->Handle());
  picture.SetShaderCache(o.work + "/shaders");
  picture.SetFreeClock(true);  // [freeclock] (no simulation: the water and the wind go by the tick)
  maptool::MapCommands commands(&picture, &vfs, o.work);
  if (!picture.Open(&vfs, "", &error)) return std::fprintf(stderr, "moho64map: the picture did not open: %s\n", error.c_str()), 1;
  maptool::MapChannel channel;
  if (!channel.Open(o.work + "/session.json", &error)) return std::fprintf(stderr, "moho64map: no command channel: %s\n", error.c_str()), 1;
  std::printf("moho64map: ready; commands at 127.0.0.1:%d, the key in %s/session.json\n", channel.Port(), o.work.c_str());

  auto say = [](bool ok, const std::string& json) {
    if (!ok) std::fprintf(stderr, "moho64map: %s\n", json.c_str());
  };
  auto run = [&](const char* name, const std::string& values) {
    render::JsonValue v;
    std::string why;
    render::ReadJson(values, &v, &why);
    commands.Run(name, v, say);
  };
#ifdef MAP_TOOL_PANELS
  takumi::Panels panels(window->Handle(), &picture, &commands, &vfs, o.work);
#endif
  if (!o.map.empty()) run("map_open", "{\"map\":" + maptool::Quoted(o.map) + "}");

  using Clock = std::chrono::steady_clock;
  Clock::time_point last = Clock::now();
  Steering steering;
  std::vector<render::InputEvent> events;
  std::string title;
  double tick = 0;
  int width = window->Width(), height = window->Height();
  for (;;) {
    events.clear();
    if (!window->Pump(&events)) break;
    const Clock::time_point now = Clock::now();
    const float seconds = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
    last = now;
    tick += seconds * 10;  // (the game's ten beats a second: the water and the wind go on)
    const bool front = GetForegroundWindow() == static_cast<HWND>(window->Handle());
#ifdef MAP_TOOL_PANELS
    panels.Frame(seconds);
#endif
    if (picture.DeviceLost() && !commands.Recover(&error)) {
      std::fprintf(stderr, "moho64map: %s\n", error.c_str());
      Sleep(1000);
    }
    if (!commands.MapName().empty()) {
      if (steering.Take(*window, events, front ? seconds : 0, picture, &commands.camera)) run("view_whole", "{}");
      commands.Settle();
    }
    if (window->Width() > 0 && window->Height() > 0) width = window->Width(), height = window->Height();
    picture.DrawToWindow(commands.camera, width, height, tick);
    commands.Step(tick);
    if (commands.MapName() != title) window->SetTitle(std::string(kTitle) + " - " + (title = commands.MapName()));
    // (nobody looks and nothing is asked: ten pictures a second, so that the card is free for other programs)
    channel.Poll(&commands, front || commands.Busy() ? 0 : 100);
    if (commands.Quit()) {
      for (int i = 0; i < 10; ++i) channel.Poll(&commands, 10);  // (the last answer goes out)
      break;
    }
  }
  return 0;
}
