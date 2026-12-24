// moho64map: the map tool, a program of its own (render/maptool/README.md). It draws a map as the game does and is steered by
// the mouse, the keys and commands from other programs (map_channel.h). The game need not run; its files are only read.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "../remasters.h"
#include "../cinematic.h"  // [setonsdefault] setonsAstraMap
#include "../window.h"
#include "core/build_stamp.h"
#include "core/hostfs.h"
#include "land_runs.h"
#include "plant_runs.h"
#include "map_channel.h"
#include "map_commands.h"
#include "script/mount.h"
#if __has_include("../../ui/takumi/panels.h")  // (the tool's panels, the interface's part: built without them where they are not there)
#include "../../ui/takumi/panels.h"
#define MAP_TOOL_PANELS 1
#endif
#if __has_include("../../ui/takumi/sound_commands.h")  // [outside] (the Sound page's commands)
#include "../../ui/takumi/sound_commands.h"
#define MAP_TOOL_SOUND 1
#endif

namespace {

constexpr const char* kTitle = "Takumi";
constexpr const char* kViewerTitle = "Takumi (only looking)";  // [viewer]
constexpr const char* kShapingTitle = "Takumi (a guest's maps)";
constexpr const char* kFolderMark = "moho64map-work";  // (a window's property: which --work folder it has open)

struct Options {
  std::string fa, init, work, terrain, library, texconv, models;
  std::string generator, generatorSettings;  // [landmaker]
  std::string node, plantMaker, plantGenerator;  // [plantmaker]
  std::vector<std::string> maps, remasters, previews;
  std::string map;
  int width = 1600, height = 900;
  bool behind = false;
  bool viewer = false, shaping = false;  // [viewer]
  std::vector<std::string> trial;
};

// The program has no console. What it prints goes where its starter sends it (a file or a pipe: map_mcp.py does), else into
// `log`; --commands, --version and the usage go to the console it was started from.
bool PrintsSomewhere() {
  const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  const DWORD kind = out && out != INVALID_HANDLE_VALUE ? GetFileType(out) : FILE_TYPE_UNKNOWN;
  return kind == FILE_TYPE_DISK || kind == FILE_TYPE_PIPE;
}
void PrintToConsole() {
  if (PrintsSomewhere() || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
  std::freopen("CONOUT$", "w", stdout);
  std::freopen("CONOUT$", "w", stderr);
}
void PrintToFile(const std::string& log) {
  if (PrintsSomewhere()) return;
  if (std::FILE* f = std::fopen(log.c_str(), "wb")) std::fclose(f);  // (begun anew)
  std::freopen(log.c_str(), "a", stdout);
  std::freopen(log.c_str(), "a", stderr);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
}

// The start failed: said in the log, and in a box to a person who started it by hand.
int CannotStart(const std::string& why, bool behind) {
  std::fprintf(stderr, "moho64map: %s\n", why.c_str());
  if (!behind && !PrintsSomewhere()) MessageBoxA(nullptr, why.c_str(), kTitle, MB_OK | MB_ICONERROR);
  return 1;
}

// A number for a work folder, the same for every way of writing its letters (never 0).
unsigned FolderNumber(const std::string& folder) {
  unsigned n = 2166136261u;
  for (const char c : folder) n = (n ^ static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 16777619u;
  return n | 1;
}
void ShowWindowOf(unsigned folder) {
  EnumWindows(
      [](HWND w, LPARAM of) -> BOOL {
        if (reinterpret_cast<LPARAM>(GetPropA(w, kFolderMark)) != of) return TRUE;
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        return FALSE;
      },
      static_cast<LPARAM>(folder));
}

int Usage() {
  PrintToConsole();
  std::fprintf(stderr,
               "usage: moho64map --fa <the game's folder> [--maps <folder of map folders>]... [--remasters <folder>]...\n"
               "                 [--init <init file>] [--work <folder>] [--map NAME] [--size WxH] [--behind]\n"
               "       moho64map --commands     the commands as JSON, and no window\n"
               "       moho64map --version\n"
               "  --preview           <id>=<folder>: a unit's model on trial, taken before the remasters' own\n"
               "  --terrain-overlay   a folder with a remap.json and ground materials, taken before the remasters' own\n"
               "  --unit-library      a folder with materials for units (materials) and their part maps (units)\n"
               "  --texconv           Microsoft's texconv.exe, for the textures of rocks (the one beside the program)\n"
               "  --generator, --generator-settings   a program that makes maps (terrain.exe) and the folder with its settings files, for terrain_run\n"
               "  --node, --plant-maker, --plant-generator   node.exe (24 or newer), plant_make.mjs and the folder of the plant generator, for plant_make\n"
               "  --init     what the game's init file mounts, in place of --fa\n"
               "  --work     where the tool writes: pictures and session.json (map-work beside the program)\n"
               "  --behind   the window opens without taking the keyboard\n"
               "  --viewer   only looking: no command that changes or saves anything, no panels (--commands --viewer lists what is left)\n"
               "  --shape-maps   with --viewer: and shaping maps, all of it kept in the work folder (--commands --viewer --shape-maps)\n"
               "  --models   a folder of models on trial, <ID>/export/moho64/<ID>_lod0.scm, each in the place of ours\n");
  return 2;
}

bool Parse(int argc, char** argv, Options* o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--behind") {
      o->behind = true;
      continue;
    }
    if (a == "--viewer") {
      o->viewer = true;
      continue;
    }
    if (a == "--shape-maps") {
      o->shaping = true;
      continue;
    }
    if (i + 1 >= argc) return false;
    const std::string v = argv[++i];
    if (a == "--fa") o->fa = v;
    else if (a == "--init") o->init = v;
    else if (a == "--work") o->work = v;
    else if (a == "--maps") o->maps.push_back(v);
    else if (a == "--remasters") o->remasters.push_back(v);
    else if (a == "--preview") o->previews.push_back(v);
    else if (a == "--terrain-overlay") o->terrain = v;
    else if (a == "--unit-library") o->library = v;
    else if (a == "--texconv") o->texconv = v;
    else if (a == "--generator") o->generator = v;  // [landmaker]
    else if (a == "--generator-settings") o->generatorSettings = v;
    else if (a == "--node") o->node = v;  // [plantmaker]
    else if (a == "--plant-maker") o->plantMaker = v;
    else if (a == "--plant-generator") o->plantGenerator = v;
    else if (a == "--models") o->models = v;
    else if (a == "--map") o->map = v;
    else if (a == "--size") {
      if (std::sscanf(v.c_str(), "%dx%d", &o->width, &o->height) != 2 || o->width < 320 || o->height < 200) return false;
    } else return false;
  }
  if (o->shaping && !o->viewer) return false;  // [viewer] (alone it would leave every command open)
  return !o->fa.empty() || !o->init.empty();
}

// [viewer] Whether what lies at `path` is a link to another place (a junction, a symbolic link). A file kept by a cloud's program is none.
bool IsLink(const std::filesystem::path& path) {
  WIN32_FIND_DATAW found;
  const HANDLE h = FindFirstFileW(path.c_str(), &found);
  if (h == INVALID_HANDLE_VALUE) return true;  // (not to be read: left out as well)
  FindClose(h);
  return (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(found.dwReserved0);
}

// [viewer] The units' models of a folder laid out as the remasters are (no shared ground, effects or grime), each where a remastered model
// is looked for. A folder with a link in it is left out: only what lies in it is read. Returns the ids, in lower case.
std::vector<std::string> MountModels(const std::string& root, moho::Vfs* vfs) {
  std::vector<std::string> ids;
  if (IsLink(root)) {
    std::fprintf(stderr, "moho64map: --models %s: no folder, or a link\n", root.c_str());
    return ids;
  }
  for (const std::string& name : moho::hostfs::ListDirectory(root)) {
    std::string id = name;
    bool plain = !id.empty();
    for (char& c : id) {
      plain = plain && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const std::filesystem::path unit = std::filesystem::path(root) / name, folder = unit / "export" / "moho64";
    std::error_code error;
    if (!plain || !std::filesystem::is_directory(folder, error)) continue;
    bool linked = IsLink(unit) || IsLink(unit / "export") || IsLink(folder);
    for (std::filesystem::recursive_directory_iterator at(folder, error), end; !linked && !error && at != end; at.increment(error)) linked = IsLink(at->path());
    if (linked || error) {
      std::fprintf(stderr, "moho64map: --models: %s is left out: there is a link in its folder, or it cannot be read\n", name.c_str());
      continue;
    }
    bool first = false;
    for (std::string file : moho::hostfs::ListDirectory(folder.generic_string())) {
      for (char& c : file) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      first = first || file == id + "_lod0.scm";
    }
    if (!first) std::fprintf(stderr, "moho64map: --models: %s has no %s_lod0.scm\n", name.c_str(), name.c_str());
    else if (vfs->Mount(folder.generic_string(), "/preview/" + id)) ids.push_back(id);
  }
  return ids;
}

bool MountFiles(Options& o, moho::Vfs* vfs) {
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
  if (!o.library.empty() && !vfs->Mount(o.library, render::kUnitLibrary)) std::fprintf(stderr, "moho64map: --unit-library %s: no such folder\n", o.library.c_str());
  for (const std::string& p : o.previews) {  // (before the remasters: the one found)
    const size_t eq = p.find('=');
    std::string id = p.substr(0, eq);
    for (char& c : id) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (eq == std::string::npos || !vfs->Mount(p.substr(eq + 1), "/preview/" + id)) std::fprintf(stderr, "moho64map: --preview %s: no such folder\n", p.c_str());
  }
  if (!o.models.empty()) {  // [viewer]
    o.trial = MountModels(o.models, vfs);
    std::printf("moho64map: %d models on trial from %s\n", static_cast<int>(o.trial.size()), o.models.c_str());
  }
  // [setonsdefault] the map's own files as they are edited here: not Astra's SETONS_R look (cinematic.h), whose shaders are keyed
  // to her heights (heights_astra.bin), which the tool does not read
  render::setonsAstraMap = false;
  for (const std::string& root : o.remasters) std::printf("moho64map: %d remastered units from %s\n", render::MountRemasters(vfs, root, false, false, &o.trial), root.c_str());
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

// The viewer has no panels that would ask before its window closes over shaping that is not saved: this does. And for every window while
// the graphics device is gone, when the panels draw nothing they could ask with.
const maptool::MapCommands* asked = nullptr;
bool askedViewer = false, closeAway = false;
WNDPROC askedBefore = nullptr;
LRESULT CALLBACK AskingProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
  if (message == WM_CLOSE && asked->Gone()) {
    closeAway = MessageBoxA(window, "The graphics card is not back yet. What is not saved can be saved once it is, and is lost if the program closes now. Close it?", kTitle,
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
    return 0;
  }
  if (message == WM_CLOSE && askedViewer && (asked->Unsaved() || asked->RockOpen()) &&
      MessageBoxA(window, asked->RockOpen() ? "A rock is still open and not kept. Close and lose it, and what else is not saved?" : "This map has changes that are not saved. Close and lose them?", kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    return 0;
  return CallWindowProcW(askedBefore, window, message, wp, lp);
}
void AskBeforeClosing(HWND window, const maptool::MapCommands* commands, bool viewer) {
  asked = commands, askedViewer = viewer;
  askedBefore = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&AskingProc)));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2) PrintToConsole();
  if (argc == 2 && std::string(argv[1]) == "--version") return std::printf("moho64map: build %s\n", moho::BuildStamp()), 0;
  const bool listShaping = argc == 4 && std::string(argv[1]) == "--commands" && std::string(argv[2]) == "--viewer" && std::string(argv[3]) == "--shape-maps";  // [viewer]
  const bool listLooking = listShaping || (argc == 3 && std::string(argv[1]) == "--commands" && std::string(argv[2]) == "--viewer");
  if (listLooking) PrintToConsole();
  if (listLooking || (argc == 2 && std::string(argv[1]) == "--commands")) {
    moho::Vfs none;
    render::WorldPicture picture;
    maptool::MapCommands commands(&picture, nullptr, "");
    commands.viewer = listLooking, commands.shaping = listShaping;
#ifdef MAP_TOOL_SOUND
    takumi::AddSoundCommands(&commands, &none, "");
#endif
    maptool::LandRuns lands(&commands, &none, "", "", "");  // [landmaker]
    lands.AddCommands();
    maptool::PlantRuns plants(&commands, "", "", "", "");  // [plantmaker]
    plants.AddCommands();
    return std::printf("%s\n", commands.List().c_str()), 0;
  }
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
  while (o.work.size() > 3 && o.work.back() == '/') o.work.pop_back();
  std::filesystem::create_directories(o.work + "/shots", ec);
  for (std::string* path : {&o.generator, &o.generatorSettings, &o.node, &o.plantMaker, &o.plantGenerator})  // [landmaker] [plantmaker]
    if (!path->empty()) *path = std::filesystem::absolute(*path, ec).generic_string();
  // one program a work folder: a second start shows the first one's window and ends
  const unsigned folder = FolderNumber(o.work);
  CreateMutexA(nullptr, FALSE, ("Local\\moho64map-" + std::to_string(folder)).c_str());  // (the system lets go of it at the program's end)
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (!o.behind) ShowWindowOf(folder);
    return std::fprintf(stderr, "moho64map: already open with the work folder %s\n", o.work.c_str()), 3;
  }
  PrintToFile(o.work + "/log.txt");

  moho::Vfs vfs;
  if (!MountFiles(o, &vfs)) return CannotStart("no game files found (--fa, --init)", o.behind);
  std::string error;
  auto window = render::Window::Create(!o.viewer ? kTitle : o.shaping ? kShapingTitle : kViewerTitle, o.width, o.height, &error, o.behind, false);
  if (!window) return CannotStart("no window: " + error, o.behind);
  const HWND handle = static_cast<HWND>(window->Handle());
  SetPropA(handle, kFolderMark, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(folder)));
  render::WorldPicture picture;
  picture.UseWindow(window->Handle());
  picture.SetShaderCache(o.work + "/shaders");
  picture.SetFreeClock(true);  // [freeclock] (no simulation: the water and the wind go by the tick)
  picture.SetCameraOverSurround(true);  // [surroundcam] (MapCommands places the camera on the surround's ground past the edge)
  if (!o.viewer) maptool::LandRuns::MountMade(&vfs, o.work);  // [landmaker]
  maptool::MapCommands commands(&picture, &vfs, o.work);
  commands.texconv = o.texconv;
  commands.viewer = o.viewer, commands.shaping = o.shaping;
  commands.trial = o.trial;
#ifdef MAP_TOOL_SOUND
  if (!o.viewer) takumi::AddSoundCommands(&commands, &vfs, o.work);
#endif
  maptool::LandRuns lands(&commands, &vfs, o.work, o.generator, o.generatorSettings);  // [landmaker]
  if (!o.viewer) lands.AddCommands();
  maptool::PlantRuns plants(&commands, o.work, o.node, o.plantMaker, o.plantGenerator);  // [plantmaker]
  if (!o.viewer) plants.AddCommands();
  if (!picture.Open(&vfs, "", &error)) return CannotStart("the picture did not open: " + error, o.behind);
  maptool::MapChannel channel;
  if (!channel.Open(o.work + "/session.json", &error)) return CannotStart("no command channel: " + error, o.behind);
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
  std::unique_ptr<takumi::Panels> panels;  // ([viewer] none: they also save)
  if (!o.viewer) panels = std::make_unique<takumi::Panels>(window->Handle(), &picture, &commands, &vfs, o.work);
#endif
  if (!o.map.empty()) run("map_open", "{\"map\":" + maptool::Quoted(o.map) + "}");

  using Clock = std::chrono::steady_clock;
  Clock::time_point last = Clock::now(), lively = last;
  unsigned changes = 0;
  Steering steering;
  std::vector<render::InputEvent> events;
  std::string title;
  double tick = 0;
  int width = window->Width(), height = window->Height();
  bool away = false;  // the graphics device is lost and not back yet
  const std::string kAwayTitle = std::string(kTitle) + " - waiting for the graphics card";
  if (!o.behind) AskBeforeClosing(static_cast<HWND>(window->Handle()), &commands, o.viewer);
  for (;;) {
    events.clear();
    if (!window->Pump(&events)) break;
    const Clock::time_point now = Clock::now();
    const float seconds = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
    last = now;
    tick += seconds * 10;  // (the game's ten beats a second: the water and the wind go on)
    const bool front = GetForegroundWindow() == handle;
#ifdef MAP_TOOL_PANELS
    if (panels && !away) panels->Frame(seconds);
#endif
    // (a graphics device that is not back at the first try, or a map that did not open again with it: the picture has no world until it
    // is, so nothing below may run, and the work of the sitting waits in the commands)
    away = commands.Gone() && !commands.Recover(&error);
    if (away) {
      if (title != kAwayTitle) window->SetTitle(title = kAwayTitle);
      commands.StepAway();
      channel.Poll(&commands, 0);
      if (commands.Quit() || closeAway) {
        for (int i = 0; i < 10; ++i) channel.Poll(&commands, 10);  // (the last answer goes out)
        break;
      }
      if (error.empty()) {  // (the map is opening)
        picture.StepLoad();
        Sleep(5);
      } else {
        std::fprintf(stderr, "moho64map: %s\n", error.c_str());
        Sleep(1000);
      }
      continue;
    }
    if (closeAway) closeAway = false, PostMessageW(handle, WM_CLOSE, 0, 0);  // (it came back while the question stood: asked as ever)
    if (!commands.MapName().empty()) {
      if (steering.Take(*window, events, front ? seconds : 0, picture, &commands.camera)) run("view_whole", "{}");
      commands.Settle();
    }
    if (window->Width() > 0 && window->Height() > 0) width = window->Width(), height = window->Height();
    if (width > 0 && height > 0) commands.windowShape = static_cast<float>(width) / static_cast<float>(height);
    // somebody is at it: a command or a change, a button held, the mouse or the keys within the last second
    LASTINPUTINFO input = {sizeof input, 0};
    GetLastInputInfo(&input);
    auto held = [](int button) { return (GetAsyncKeyState(button) & 0x8000) != 0; };
    if (commands.Busy() || commands.LastChange().number != changes ||
        (front && (GetTickCount() - input.dwTime < 1000 || held(VK_LBUTTON) || held(VK_RBUTTON) || held(VK_MBUTTON))))
      lively = now;
    changes = commands.LastChange().number;
    if (!IsIconic(handle) || commands.Busy()) picture.DrawToWindow(commands.camera, width, height, commands.TickFor(seconds, tick));  // (put away: no picture)
    commands.Step(tick);
    lands.Step();  // [landmaker]
    plants.Step();  // [plantmaker]
    if (commands.MapName() != title) window->SetTitle(std::string(!o.viewer ? kTitle : o.shaping ? kShapingTitle : kViewerTitle) + " - " + (title = commands.MapName()));
    // The card is left to other programs while nothing happens: thirty pictures a second keep the water alive, ten behind
    // another window. The first event or command ends the wait.
    channel.Poll(&commands, 0);
    if (!front || now - lively > std::chrono::seconds(1)) {
      const Clock::time_point until = now + std::chrono::milliseconds(front ? 33 : 100);
      while (!commands.Busy()) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
        if (left <= 0 || MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(std::min<long long>(left, 10)), QS_ALLINPUT & ~QS_PAINT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) break;
        channel.Poll(&commands, 0);
      }
    }
    if (commands.Quit()) {
      for (int i = 0; i < 10; ++i) channel.Poll(&commands, 10);  // (the last answer goes out)
      break;
    }
  }
  return 0;
}
