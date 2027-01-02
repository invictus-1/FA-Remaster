// moho64ui -- the interface track's host: mount the game data the way the original does, boot the
// user Lua state and enter the game's interface scripts. Without --window it runs frames headless
// on its own clock: the log says how far the scripts came and which engine functions they missed,
// and the screen can be logged (--dump-ui) or saved as a picture (--screenshot). With --window the
// interface runs live in a window, with the mouse.
//
//   moho64ui --init <init.lua> [--mods uids.txt] [--prefs <file>] [--import-prefs <file>|none]
//            [--stage userinit|setup|frontend]
//            [--size 1920x1080] [--window] [--frames N] [--dump-ui] [--screenshot file.png]
//            [--lua <file> [--lua-again]] [--list-bindings] [--log out.log] [--quiet] [-- <the game's own arguments>]
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#ifdef MOHO64UI_SDL
#include <SDL3/SDL_messagebox.h>
#endif
#endif

#include "app/backdrop.h"
#include "app/find_game.h"
#include "app/game_points.h"
#include "app/game_session.h"
#include "app/menu_flight.h"
#include "app/interface_scripts.h"
#include "app/stock_builds.h"
#include "app/stock_pictures.h"
#include "app/wait_notice.h"
#include "app/window.h"
#include "core/crash.h"
#include "core/hostfs.h"
#include "core/log.h"
#include "core/placement.h"
#include "core/record_file.h"
#include "core/trace.h"
#include "core/vfs.h"
#include "draw/movie.h"
#include "maui/control.h"
#include "maui/host_call.h"
#include "maui/texture_info.h"
#include "maui/ui_scale.h"
#ifdef MOHO64UI_WORLD_PICTURE
#include "render/cinematic.h"  // (the read-back backdrop: Dense Branch Shields, the Lighting Prototype)
#include "render/remasters.h"
#include "render/view.h"
#include "render/world_picture.h"
// (the renderer's log header, only for LogFlush: without its printf / fprintf macros, which would send this file's own
// prints into the renderer's sink)
#define RENDER_LOG_PRINT_NO_MACROS
#include "render/log_print.h"
namespace render::gfx {
std::string NoVulkanReason();  // gfx_vulkan.cpp ([cardpick])
}
#endif
#include "script/mount.h"
#include "script/script_state.h"
#include "sim/session.h"
#include "sim/sim.h"
#include "sound/sound_system.h"
#include "sim/replay.h"
#include "user/bindings.h"
#include "user/lua_sample.h"
#include "user/events.h"
#include "user/freeze_dump.h"
#include "user/keymap.h"
#include "user/notices.h"
#include "user/retest.h"
#include "user/parts_check.h"
#include "user/user_state.h"

using namespace moho;

namespace moho::ui {
extern const char kBuildCommit[];  // (build_ui.py: the commit the program was built from)
void LogMachineBlock();  // (machine_info.cpp: the machine's block at the log's head, the report bundle's part (b))
}

namespace {

struct Options {
  std::string init;
  std::string modsFile;
  std::string logFile;
  std::string prefsFile;
  // --import-prefs <file>: the original game's preferences to take over when ours do not exist
  // yet (a test's made-up file, or another place of the original's); "none": nothing is taken
  // over. Unset: the original's own file, for our default file only (see DefaultPrefsFile).
  std::string importPrefs;
  std::string stage = "frontend";
  std::string luaFile;  // --lua file: a host Lua file run in the user state at the end (debugging)
  // --lua-again: the --lua file runs again in every front end made anew (after a game is left, or a launch that did not
  // load), its main menu up: a test of a second visit to the lobby (ui/tests/lobby_secondvisit.lua). Off by default:
  // the tests that leave a game for the menu (menu_backdrop.lua) would launch again.
  bool luaAgain = false;
  std::map<std::string, std::string> folders;  // SHGetFolderPath answers
  std::vector<std::string> gameArgs;
  int frames = 0;
  bool listBindings = false;
  bool quiet = false;
};

Options* g_opts = nullptr;
int width = 1920, height = 1080;  // --size: the head's size in pixels
bool dumpUi = false;              // --dump-ui: log the control tree at the end
std::string screenshot;           // --screenshot file.png: draw the head at the end and save the picture
bool windowed = false;            // --window: run live in a window until it is closed
bool noSound = false;             // --no-sound: a live window without the sound device
// The world shown by the renderer in the window itself, the interface laid over it on the card
// (no read-back), and without a game the menus through the renderer's picture without a world
// (a window that has had the renderer's swap chain no longer shows a plain copy). --gdi: the old
// way, the world's picture read back and everything copied to the window.
bool directWindow = true;
// --window-capture <prefix>: what the window shows, read back by the renderer (checking):
// <prefix>_game.png 300 frames into a game, <prefix>_menu.png 300 frames after it is left,
// <prefix>_loading.png 90 frames into a launch's loading screen, <prefix>_front.png 300 frames
// into the first front end (MOHO64UI_CAPTURE_FRAME: the game's and the first front end's frame); and the replay
// timeline's first jump back: <prefix>_jump_start.png 30 frames into it, _jump_half.png once half of its run ahead is
// through, _jump_there.png 30 frames after its beat.
std::string windowCapture;
int capturedFrames = 0, menuFrames = 0, loadingFrames = 0, frontFrames = 0, jumpFrames = 0, jumpedFrames = 0;
bool jumpHalf = false;
bool gameSeen = false;
bool fullScreen = false;          // --fullscreen: the live window fills the main screen, without a frame
// --second-window WxH (or MOHO64UI_SECOND_WINDOW=WxH): the second head as a framed window of that size on the primary's
// screen, also beside a windowed primary (tests, a PC with one screen: DisplayMode::secondWindowTest). Ours.
std::string secondWindowArg;
bool modeGiven = false;           // --fullscreen or --size: the command line chose the display mode (DisplayMode)
int wantBackdrop = -1;            // --backdrop / --no-backdrop: the menu's moving background (by itself: in a live window)
// --menu-flight: the main menu's flight's battle (app/menu_flight.h) without a window, no picture (tests); in a live
// window it comes with the background (the option Menu Background).
bool menuFlightHeadless = false;
// --day-weather (a game starts at nine in the morning) / --day <hour> / --day-length <game seconds,
// 0: the hour stands still> / --weather <kind> (changing, cold, dry, none, clear, cloudy, overcast,
// rain, storm, fog, snow) / --no-weather: the day and the weather in the picture of a game whose
// configuration does not say (a game from the lobby says: its options RemasterDayStart,
// RemasterDayLength, RemasterWeather). Without them such a game has the map's own fixed light.
// --map-edge frame|beyond|mirror: likewise the map's edge (RemasterMapEdge); without it, "beyond" (the map's own
// sculpted land past its edges where it brings one; "mirror": the map laid out again mirrored, the earlier look).
ui::GameSession::Sky sky;
// --maps <folder> (may be given more than once): more map folders, beside the game's own at /maps
// --mods-folder <folder> (may be given more than once; --mods is the file of mod uids above): more mod folders, beside the game's own at /mods: each folder in it
//   that holds a mod_info.lua is a mod the mods manager lists (2026-11-12; for the tests' own UI mod, ui/tests/uimod)
// (maps in the making). --remasters <folder> (may be given more than once): the remastered units' own files, one
// folder per unit (render/remasters.h), each root mounted in turn: the stock units' (visuals/work) and, by the
// launchers of games with a mod, that mod's own (visuals/work_mods/<mod>: Chris, 2026-10-20, item 22: no mod unit
// in what ships). --remasters-faf <folder> (may be given more than once): the same for FAF's own units (DELK002,
// the ZEB95xx / ZEB96xx support factories: visuals/work_mods/faf_base), mounted only when the game's files are
// FAF's (Chris, 2026-10-21: "only appear when its connected to faf"). --own <folder>: this program's own files
// (ui/data); without it they are looked for beside the program.
std::vector<std::string> moreMaps, moreMods, remastersFolders, fafRemastersFolders;
// --remasters-mods <folder> (visuals/work_mods): the mods' remastered units, each mod's folder mounted only for a game
// with that mod on (its MODS.json: GameSession::MountModRemasters).
std::string remastersModsRoot;
std::string ownFolder;
// M28AI in the lobby: our variant (the repository's mods/m28-variant, maudlin27's AI made faster, with a
// rule or two of ours that a game's options name: its README) in place of the original v326 (the engine, Chris's item 20: his lobby ran the original, so the AI's
// speed-ups did nothing for him). The original stays mounted, not selectable, so that a replay of a game played with
// it plays with it (a replay names its mods by uid; without the original's files it ran with no M28 at all and left
// the game at beat 10, 2026-10-28); the player's M28 in his active mods becomes the variant (both in
// ui/data/hook/lua/mods.lua). --m28 original: the original, without the variant (for checks). --our-mods <folder>:
// the folder holding m28-variant; without it, beside the program or in its source tree.
bool originalM28 = false;
std::string ourMods;
std::string m28Variant;  // the variant's folder when it is used (else empty)
bool noWorld = false;             // --no-world: a launched game gets no picture of the world (no graphics device is opened)
// --shader-cache <folder> (checks): the pictures' devices keep their compiled shaders and the driver's pipelines there
// ("-": none kept), not in the player's own folder (%LOCALAPPDATA%/FA Remastered/shaders, which every run without it
// shares). A test that loses the graphics device on purpose (moho64ui_RecoverDevice("lose")) must give one: the
// renderer's first such test wrote a short pipelines file over the player's.
std::string shaderCache;
// THE INSTALLED COPY (Chris, 2026-11-27: the installer; the ship model of 2026-10-18: our own folder, the player's game
// files only read). A program started with NO --init that finds a file `install.cfg` beside itself is a player's
// start: what Chris's launchers pass by hand comes from the folder the installer made.
//   install.cfg   lines `name = value` (app/find_game.h ReadInstallConfig):
//                   faf    the player's FAF folder (C:/ProgramData/FAForever when the line is missing). Forged Alliance's
//                          own folder FAF's client keeps in <faf>/fa_path.lua, and FAF's init file reads it there.
//                   files  "faf" or "plain": which game files are played, FAF's or the plain Steam game's (Chris,
//                          2026-12-22: the player's choice; the installer writes it, the launcher will change it).
//                          Missing: FAF's where they are there, else the plain ones. --files <word> goes before it.
//                   game   Forged Alliance's folder for the plain files, where it is not found by itself.
//                   A copy of before the choice has a `faf` line and no `files` line: it plays FAF's (install_config.h).
//   WITHOUT FAF    the init file is ours, data/plain/init.lua, and FA_MOUNTS the list of what it mounts (find_game.h).
//   the init file <faf>/bin/init_faf.lua, the player's own, as it is: FAF's game data, the game's own archives and the
//                 player's maps and mods are mounted from where they lie; nothing of them is in our folder.
//   LOCAL_APPDATA for the init file ALONE is a folder of ours (<our settings folder>/faf-init): FAF's init file empties
//                 the original game's shader cache under LOCAL_APPDATA at every start (its own rule for its own
//                 program), and through this answer it finds an empty folder of ours instead. Nothing of the
//                 original's or of FAF's is written or deleted by a start of ours.
//   a window      as --window (full screen or not as the Options have it), no echo to a console; not with --frames (a
//                 test's run of a staged folder: the lab's suite/installed.sh).
//   our art       beside the program, where the art packs put it: maps/ (--maps), units/ (--remasters), units-faf/
//                 (--remasters-faf), units-mods/ (--remasters-mods); each only when it is there.
// The settings, logs and replays are where a live window keeps them anyway: <LOCAL_APPDATA>/FA Remastered/.
bool installed = false;
std::string installProblem;                        // (why this installed copy cannot start; shown in a box)
std::string installNote;                           // (off Windows: where the game was found and how, for the log)
std::string installGame;                           // (off Windows: the game's folder found)
bool filesFound = false;                           // (the game's files were found here, by install.cfg or --files, not named by --init)
std::string plainGame;                             // (without FAF: the game's folder; its mounts are listed from it)
std::vector<std::string> steamLibraries;           // (without FAF: Steam's libraries)
std::string filesChoice;                           // (--files faf|plain: goes before install.cfg's line)
std::map<std::string, std::string> initFolders;    // (SHGetFolderPath answers for the init file alone)
std::string soundBook;  // (--sound-book: the remastered sounds' recipes, read again whenever they change)
std::string shippedShaders;  // (--shipped-shaders: the folder of compiled shaders that came with the build; "" = beside the program)
std::string sessionIn;            // --session file: a recorded game configuration to start a game from at once
std::string gameLuaFile;          // --game-lua file: a host Lua file run in a launched game's state once its interface is up
long long session_seed = -1;      // --seed N: the random seed of a launched game (default: from the clock)
int scanTicks = 0;              // --scan-ticks N: the replay timeline's scan stops at game tick N (tests; 0: the whole replay)
uint32_t fastForward = 0;         // --fast-forward N: a game runs ahead to beat N as fast as it goes (for measurements)
std::string replayOut;            // --replay-out <prefix>: each game's orders, beat by beat (GameSession::replayOut)
std::string sessionFile;          // --session-out file: where a launched game's configuration is written
std::string retestFile;           // --retest file.md: the re-test list for the panel of our own (user/retest.h); none: no panel

// The system's folders as this program answers SHGetFolderPath(name): the init file's (through the engine's
// MountFromInitFile, given them as its answers: AnswerSystemFolders) and the preferences' places (BelowFolder).
std::string SystemFolder(const std::string& name) {
#ifdef _WIN32
  static const std::map<std::string, int> ids = {
      {"LOCAL_APPDATA", CSIDL_LOCAL_APPDATA}, {"APPDATA", CSIDL_APPDATA}, {"PERSONAL", CSIDL_PERSONAL},
      {"COMMON_APPDATA", CSIDL_COMMON_APPDATA}, {"COMMON_DOCUMENTS", CSIDL_COMMON_DOCUMENTS}};
  auto it = ids.find(name);
  wchar_t buf[MAX_PATH];
  if (it != ids.end() && SUCCEEDED(SHGetFolderPathW(nullptr, it->second, nullptr, 0, buf))) {
    char out[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof out, nullptr, nullptr);
    return out;
  }
  return "C:/Users/Player/" + name + "/";
#else
  // The same folders' places elsewhere: the documents in the home folder; the program data in the
  // user's data folder (Linux: XDG_DATA_HOME, else ~/.local/share; Mac: ~/Library/Application Support).
  const char* home = std::getenv("HOME");
  const std::string h = home && *home ? home : ".";
  if (name == "PERSONAL" || name == "COMMON_DOCUMENTS") return h + "/Documents/";
#ifdef __APPLE__
  return h + "/Library/Application Support/";
#else
  const char* data = std::getenv("XDG_DATA_HOME");
  return (data && *data ? std::string(data) : h + "/.local/share") + "/";
#endif
#endif
}

// A path below one of the system's folders (the --folder answers first, as SHGetFolderPath's).
std::string BelowFolder(const std::string& name, const std::string& below) {
  auto it = g_opts->folders.find(name);
  std::string dir = it != g_opts->folders.end() ? it->second : SystemFolder(name);
  if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
  return hostfs::CleanPath(dir + below);
}

// The original game's preferences file. READ (FA exe): its start-up (CScApp, 0x8cefb3) takes
// "/prefs <name>" from the command line, else "Game.prefs" (0x8cefd6), and hands it to the
// preferences' loader 0x8c89d0, which asks SHGetFolderPathW for CSIDL_LOCAL_APPDATA (0x1c, at
// 0x8c8a3e), appends "\Gas Powered Games" and "\Supreme Commander Forged Alliance" (the company and
// product names set at 0x8ce10f / 0x8ce13b), making each folder (CreateDirectoryW), then "\" and the
// name (a plain append, 0x8c8d49: /prefs names a file in that folder). A file that does not load,
// or whose version.major is not 1 (0x8c8e63), is put aside as ".bad" (the message at 0x8c8f0b;
// INFERRED: the renaming, 0x8c8700); without a good one, "../Installed.Prefs" (0x8c8f7e).
// FAF's client starts the same exe without /prefs (READ: its launch line in client.log) and names
// this same file as its preferencesFile (READ: client.prefs), so FAF's players have it here too.
std::string OriginalPrefsFile() {
  return BelowFolder("LOCAL_APPDATA", "Gas Powered Games/Supreme Commander Forged Alliance/Game.prefs");
}

// Ours when --prefs names none (a live window): in a folder of our own beside the original's, so
// the original's file is never touched. The player's replays and saved games go beside it.
std::string DefaultPrefsFile() { return BelowFolder("LOCAL_APPDATA", "FA Remastered/Game.prefs"); }

// The folders the init file may ask SHGetFolderPath for (the five names script/mount.cpp knows), each answered
// once here: the --folder answer, else SystemFolder's. They go to the engine's MountFromInitFile as its answers: on
// Windows its own are the same (SHGetFolderPathW), and on Linux and Mac it has none of its own ("C:/Users/Player/
// <name>/", script/mount.cpp), so the init file finds there the folders BelowFolder names.
void AnswerSystemFolders(Options& o) {
  for (const char* name : {"LOCAL_APPDATA", "APPDATA", "PERSONAL", "COMMON_APPDATA", "COMMON_DOCUMENTS"})
    o.folders.emplace(name, SystemFolder(name));  // (a --folder answer stays)
}

// The init file's `protocols` table (the schemes OpenURL may open: http, https, mailto, ... in FAF's) comes from the
// engine's MountFromInitFile, read in the same run of the init file as `path` and `hook`, as the original does
// (StartupHelpers::DISK_SetupDataAndSearchPaths 0x459de0, "protocols" at 0x45a45f; ui/REQUESTS.md, engine 52, in
// main 4dc89612). Until 2026-11-09 the file ran a second time here for it (60-90 ms, its notes twice).

// Whether `copy`, a mod's folder made by tools/lean_mod.py (it holds LEAN_COPY.txt, whose time is that of the build that
// last made or checked it), was made before something in `source`, the mod's own folder, changed: a file or a folder in it
// with a later time (an editor's and git's, whose names begin with a dot, aside). False where either is no such folder.
bool OlderThanItsSource(const std::string& copy, const std::string& source) {
  namespace fs = std::filesystem;
  auto path = [](const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); };
  std::error_code error;
  const fs::file_time_type made = fs::last_write_time(path(copy + "/LEAN_COPY.txt"), error);
  if (error || !hostfs::IsFile(source + "/mod_info.lua") || hostfs::IsFile(source + "/LEAN_COPY.txt")) return false;
  fs::recursive_directory_iterator it(path(source), error), end;
  for (; !error && it != end; it.increment(error)) {
    if (it->path().filename().u8string().starts_with(u8'.')) {
      it.disable_recursion_pending();
      continue;
    }
    std::error_code gone;
    const fs::file_time_type changed = it->last_write_time(gone);
    if (!gone && changed > made) return true;
  }
  return false;
}

// One sentence for the player that the program cannot start or go on: a message box (`front`: before the program's own
// window, which may fill the screen). MOHO64UI_NO_BOX=1: none, for tests. Off Windows the sentence goes to the console
// as well, --quiet or not: a program started there without a display has nothing else to say it with.
void TellPlayer(const std::string& sentence, bool box, bool front) {
#ifdef _WIN32
  if (!box || std::getenv("MOHO64UI_NO_BOX")) return;
  std::wstring wide(sentence.size() + 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, sentence.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
  MessageBoxW(nullptr, wide.c_str(), L"FA Remastered", MB_OK | MB_ICONERROR | (front ? MB_SETFOREGROUND : 0));
#else
  (void)front;
  std::fprintf(stderr, "moho64ui: %s\n", sentence.c_str());
#ifdef MOHO64UI_SDL
  if (box && !std::getenv("MOHO64UI_NO_BOX")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "FA Remastered", sentence.c_str(), nullptr);
#else
  (void)box;
#endif
#endif
}

}  // namespace

int main(int argc, char** argv) {
  // The small mode of the freeze's dump (user/freeze_dump.h): this program started by a run of itself that stands, to
  // write that run's dump from outside. Before anything else: it opens no log, reads no option, makes nothing.
  if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "--dump-of") == 0)
    return ui::DumpOfMain(std::strtoul(argv[2], nullptr, 10), std::strtoul(argv[3], nullptr, 10),
                          argc == 5 ? std::strtoul(argv[4], nullptr, 10) : 0);
#if defined(__APPLE__)  // (on macOS a program stands at its linked addresses, as a saved game needs; src/app/start_macos.cpp)
  bool moho_macos_stands_at_linked_addresses(char** argv, int* status);
  if (int status; !moho_macos_stands_at_linked_addresses(argv, &status)) return status;
#endif
  Options o;
  g_opts = &o;
  // What is wrong with an option's value, the first one found; said once all options are read (the log may be named
  // after it), and the program does not start, as with an option it does not know.
  std::string optionError;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    // An option's value is the next word. A word that begins with "--" is the next option, not a value, and the last
    // word has none after it: until 2026-11-10 either was taken as it came, so "--log --window" wrote a log named
    // "--window" and the program stayed without its window (the review's row G).
    auto next = [&]() -> std::string {
      if (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0) return argv[++i];
      if (optionError.empty())
        optionError = "the option " + a + " wants a value" +
                      (i + 1 < argc ? std::string(" (the next word is the option ") + argv[i + 1] + ")" : std::string(" (it is the last word)"));
      return "";
    };
    if (a == "--init") o.init = next();
    else if (a == "--drive") {
      std::string v = next();  // c=/path
      if (v.size() > 2 && v[1] == '=') hostfs::MapDrive(v[0], v.substr(2));
    } else if (a == "--map") {
      std::string v = next();  // "C:/Windows/prefix=/host/dir"
      size_t eq = v.rfind('=');
      if (eq != std::string::npos) hostfs::MapPrefix(v.substr(0, eq), v.substr(eq + 1));
    } else if (a == "--folder") {
      std::string v = next();
      size_t eq = v.find('=');
      if (eq != std::string::npos) o.folders[v.substr(0, eq)] = v.substr(eq + 1);
    } else if (a == "--mods") o.modsFile = next();
    else if (a == "--log") o.logFile = next();
    else if (a == "--prefs") o.prefsFile = next();
    else if (a == "--import-prefs") o.importPrefs = next();
    else if (a == "--stage") o.stage = next();
    else if (a == "--frames") o.frames = std::atoi(next().c_str());
    else if (a == "--lua") o.luaFile = next();
    else if (a == "--lua-again") o.luaAgain = true;
    else if (a == "--list-bindings") o.listBindings = true;
    else if (a == "--quiet") o.quiet = true;
    else if (a == "--dump-ui") dumpUi = true;
    else if (a == "--screenshot") screenshot = next();
    else if (a == "--window") windowed = true;
    else if (a == "--gdi") directWindow = false;
    else if (a == "--window-capture") windowCapture = next();
    else if (a == "--session-out") sessionFile = next();
    else if (a == "--game-lua") gameLuaFile = next();
    else if (a == "--session") sessionIn = next();
    else if (a == "--no-world") noWorld = true;
    else if (a == "--shader-cache") shaderCache = next();
    else if (a == "--shipped-shaders") shippedShaders = next();
    else if (a == "--no-sound") noSound = true;
    else if (a == "--sound-book") soundBook = next();
    else if (a == "--fullscreen") fullScreen = windowed = modeGiven = true;
    else if (a == "--second-window") secondWindowArg = next();
    else if (a == "--backdrop") wantBackdrop = 1;
    else if (a == "--no-backdrop") wantBackdrop = 0;
    else if (a == "--menu-flight") menuFlightHeadless = true;
    else if (a == "--day-weather") sky.startHour = 9;
    else if (a == "--day") sky.startHour = static_cast<float>(std::atof(next().c_str()));
    else if (a == "--day-length") sky.dayLengthSeconds = static_cast<float>(std::atof(next().c_str()));
    else if (a == "--weather") sky.weather = next();
    else if (a == "--no-weather") sky.weather = "none";
    else if (a == "--map-edge") sky.edge = next();
    else if (a == "--maps") moreMaps.push_back(next());
    else if (a == "--mods-folder") moreMods.push_back(next());
    else if (a == "--remasters") remastersFolders.push_back(next());
    else if (a == "--remasters-faf") fafRemastersFolders.push_back(next());
    else if (a == "--remasters-mods") remastersModsRoot = next();
    else if (a == "--own") ownFolder = next();
    else if (a == "--files") {
      filesChoice = next();
      if (filesChoice != "faf" && filesChoice != "plain" && optionError.empty()) optionError = "--files wants faf or plain";
    }
    else if (a == "--our-mods") ourMods = next();
    else if (a == "--m28") originalM28 = next() == "original";
    else if (a == "--seed") session_seed = static_cast<long long>(std::strtoull(next().c_str(), nullptr, 10));
    else if (a == "--scan-ticks") scanTicks = std::atoi(next().c_str());
    else if (a == "--fast-forward") fastForward = static_cast<uint32_t>(std::strtoul(next().c_str(), nullptr, 10));
    else if (a == "--replay-out") replayOut = next();
    else if (a == "--retest") retestFile = next();
    else if (a == "--size") {
      // (a size without its x, or of nothing, is said and nothing starts: until 2026-11-10 "--size 1920" kept
      // 1920x1080 and still counted as the command line's choice of the display mode, modeGiven)
      std::string v = next();  // 1920x1080
      size_t x = v.find('x');
      const int w = x == std::string::npos ? 0 : std::atoi(v.substr(0, x).c_str());
      const int h = x == std::string::npos ? 0 : std::atoi(v.substr(x + 1).c_str());
      if (w > 0 && h > 0) width = w, height = h, modeGiven = true;
      else if (optionError.empty()) optionError = "the option --size wants <width>x<height>, as 1920x1080 (it got \"" + v + "\")";
    } else if (a == "--") {
      while (++i < argc) o.gameArgs.push_back(argv[i]);
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      return 2;
    }
  }
  // (the installed copy: see `installed` above)
  // (without install.cfg a developer's start: only --files finds the files by itself, all else is as it is asked)
  if (o.init.empty()) {
    std::string dir = hostfs::ProgramFolder();
    if (dir.empty()) dir = ".";
    const auto text = hostfs::ReadFile(dir + "/install.cfg");
    // (a double click on a copy whose install.cfg is gone: without this it ended with no word)
    if (!text && argc <= 1)
      installProblem = std::string("FA Remastered's own file install.cfg ") + (hostfs::IsFile(dir + "/install.cfg") ? "cannot be read" : "is missing") +
                       ". Run the FA Remastered installer again.";
    if (text || !filesChoice.empty()) {
      const ui::InstallConfig config = ui::ReadInstallConfig(text ? *text : std::string());
      const std::string files = !filesChoice.empty() ? filesChoice : config.Choice();
      filesFound = true;
      std::string faf = config.faf, home, fafProblem;
#ifdef _WIN32
      if (faf.empty()) faf = "C:/ProgramData/FAForever";
      // (only replays watched in FAF: their own whole copy in replaydata, app/find_game.cpp)
      std::string fafNote;
      if (!hostfs::IsFile(faf + "/bin/init_faf.lua") && hostfs::IsFile(faf + "/replaydata/bin/init_faf.lua") && hostfs::IsFile(faf + "/replaydata/fa_path.lua"))
        faf += "/replaydata", fafNote = "FAF: only its replays' copy, replaydata";
      if (!hostfs::IsFile(faf + "/bin/init_faf.lua") || !hostfs::IsFile(faf + "/fa_path.lua"))
        fafProblem = "FA Remastered is set to play with Forged Alliance Forever (FAF) and did not find it in\n" + faf +
                     "\n\nInstall FAF (faforever.com) and open any game or replay in it once, so that it fetches its game files, then start FA Remastered again. "
                     "If FAF lies in another folder, or to play without FAF, run the FA Remastered installer again and choose it there.";
      else
        fafProblem = ui::FafFilesProblem(faf);
#endif
#ifndef _WIN32
      // Linux and Mac: FAF's folder, and the game's where FAF's fa_path.lua does not name it as it lies here; FAF's own
      // file stays as it is, the path it writes stands for the folder found.
      const char* homeSet = std::getenv("HOME");
      if (const passwd* who = homeSet && *homeSet ? nullptr : getpwuid(getuid())) homeSet = who->pw_dir;
      home = homeSet ? homeSet : "";
      const char* dataHome = std::getenv("XDG_DATA_HOME");
      const ui::FoundGame found = ui::FindGame(faf, home, dataHome ? dataHome : "");
      faf = found.faf;
      fafProblem = found.problem;
#endif
      auto fileNames = [](const std::vector<std::string>& list) {
        std::string all;
        for (const std::string& name : list) all += (all.empty() ? "" : ", ") + name;
        return all;
      };
      bool fafNotWhole = false;  // (FAF is there, some of its files are not: said, never played silently without it)
      if (const std::vector<std::string> gone = fafProblem.empty() ? ui::MissingFafFiles(faf) : std::vector<std::string>(); !gone.empty())
        fafNotWhole = true,
        fafProblem = "Files of FAF are missing or damaged in\n" + faf + "/gamedata\n\n" + fileNames(gone) +
                     "\n\nStart FAF and open any game or replay in it once, so that it fetches them. Then start FA Remastered again.\n"
                     "To play without FAF, run the FA Remastered installer again and choose it there.";
      const bool plain = files == "plain" || (files.empty() && !fafProblem.empty() && !fafNotWhole);
      if (plain) {
#ifdef _WIN32
        // (Steam is asked only where nobody names the folder; its libraries hold no maps or mods of the player's here, as
        // below Proton, so they are not kept)
        ui::PlainGame game = ui::FindPlainGame(config.game, faf, home, {});
        std::vector<std::string> steams;
        for (const auto& [root, key, name] : {std::tuple(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                                              std::tuple(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")}) {
          wchar_t value[MAX_PATH] = {};
          DWORD bytes = sizeof value - sizeof value[0];
          if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS) {
            const std::u8string path = std::filesystem::path(value).generic_u8string();
            steams.emplace_back(path.begin(), path.end());
          }
        }
        steams.push_back("C:/Program Files (x86)/Steam");
        if (game.game.empty() && game.emptied.empty()) game = ui::FindPlainGame("", faf, home, ui::WindowsSteamLibraries(steams));
#else
        steamLibraries = ui::SteamLibraries(home, dataHome ? dataHome : "");
        const ui::PlainGame game = ui::FindPlainGame(config.game, faf, home, steamLibraries);
#endif
        if (game.game.empty())
          installProblem = (files.empty() && !fafProblem.empty() ? fafProblem + "\n\nWithout FAF: " : std::string()) + (game.emptied.empty() ? "Supreme Commander: Forged Alliance was not found on this PC.\n\nInstall it (on Steam), then start FA Remastered again. "
                                                 : "FA Remastered is set to play the Supreme Commander: Forged Alliance in\n" + game.emptied +
                                                       "\nand there is no game in that folder (gamedata with its .scd files).\n\n") +
#ifdef _WIN32
                           "If it is installed somewhere else, run the FA Remastered installer again and choose its folder.";
#else
                           "If it is installed somewhere else, name its folder in the file install.cfg beside the program, in a line\ngame = <folder>";
#endif
        installGame = plainGame = game.game;
        installNote = "without FAF: the game is in " + game.game + " (" + game.how + ")";
        if (files.empty() && !fafProblem.empty()) installNote += "; not with FAF's files: " + fafProblem;
        for (const std::string& data : {ownFolder, dir + "/data", dir + "/../ui/data"})
          if (o.init.empty() && !data.empty() && hostfs::IsFile(data + "/plain/init.lua")) o.init = data + "/plain/init.lua";
        if (o.init.empty() && installProblem.empty()) installProblem = "FA Remastered's own file data/plain/init.lua is missing. Run the FA Remastered installer again.";
      } else {
        installProblem = fafProblem;
#ifdef _WIN32
        installNote = fafNote;
#else
        for (const auto& [written, there] : found.maps) hostfs::MapPrefix(written, there);
        installGame = found.game;
        if (installProblem.empty()) installNote = "the game is in " + found.game + " (" + found.how + ")" + (found.fafHow.empty() ? "" : "; FAF: " + found.fafHow);
#endif
        o.init = faf + "/bin/init_faf.lua";
      }
      // Some of the game's packed files gone (deleted, or taken along by a clean-up program): the match would stop loading
      // in the middle, with a script's words. So by name here, before anything starts.
      if (installProblem.empty()) {
        std::string game = installGame;
        if (const auto lua = game.empty() ? hostfs::ReadFile(faf + "/fa_path.lua") : std::nullopt) ui::ReadLuaPath(*lua, "fa_path", &game);
        if (const std::vector<std::string> gone = ui::MissingGameFiles(game, !plain); !gone.empty())
          installProblem = "Files of Supreme Commander: Forged Alliance are missing or damaged in\n" + game + "/gamedata\n\n" + fileNames(gone) +
                           "\n\nLet Steam fetch them: in Steam, right-click the game, Properties, Installed Files, \"Verify integrity of game files\". Then start FA Remastered again.";
      }
    }
    if (text) {
      installed = true;
      if (o.frames <= 0) windowed = true;  // (a player's start; a test's run names its frames and stays as it is asked)
      o.quiet = true;
      if (hostfs::IsDirectory(dir + "/maps")) moreMaps.push_back(dir + "/maps");
      if (hostfs::IsDirectory(dir + "/units")) remastersFolders.push_back(dir + "/units");
      if (hostfs::IsDirectory(dir + "/units-faf")) fafRemastersFolders.push_back(dir + "/units-faf");
      if (remastersModsRoot.empty() && hostfs::IsDirectory(dir + "/units-mods")) remastersModsRoot = dir + "/units-mods";
    }
  }
  // The run's log. One named by --log; without it a run with a window writes one all the same (ours; Chris's pick of
  // 2026-11-09, "always-on log": the engine's LogOpenDefault, core/log.h): moho64ui_<date>_<time>.log in the folder
  // "logs" beside the preferences, its first line the build, the newest ten kept. A run without a window (tests,
  // probes) writes none unless --log names it; MOHO64UI_DEFAULT_LOG=1 is a test's switch for the window's way.
  std::string logName = o.logFile, dumpName;
  if (!o.logFile.empty()) {
    LogOpenFile(o.logFile);
    dumpName = o.logFile + ".dmp";
  } else if (windowed || std::getenv("MOHO64UI_DEFAULT_LOG")) {
    const std::string prefs = hostfs::CleanPath(o.prefsFile.empty() ? DefaultPrefsFile() : o.prefsFile);
    const size_t slash = prefs.find_last_of('/');
    logName = LogOpenDefault((slash == std::string::npos ? std::string(".") : prefs.substr(0, slash)) + "/logs", "moho64ui");
    // (the dump's name is the log's with .dmp, so that the clean-up of old logs takes it along)
    if (logName.size() > 4) dumpName = logName.substr(0, logName.size() - 4) + ".dmp";
  }
  ui::SetMenuNoticeLog(logName);
  // (the warnings and errors by kind, with the game tick each kind first and last came at, kept in memory for a report:
  // core/log.h LogTallyKeep, the debugger's step D; emptied at each new game, GameSession's launches; report.cpp)
  LogTallyKeep();
  // The machine's block (the report bundle's part (b), 2026-11-15): what this run ran on, before anything else is
  // written, so that a log sent from another PC answers "what machine" by itself. Only where a log is written.
  if (!logName.empty()) ui::LogMachineBlock();
  // The log's orderly end is marked (the automatic report, user/report.cpp: a run that froze, was closed by force or
  // lost its power writes no last line, and its next start writes the report for it): said here, so that a log of a
  // build that never wrote the line is not taken for such a run; and the log goes to its disk every second from now.
  // The last line is written when main is left by any of its returns, after everything made below here is gone (a
  // run that hangs while it takes its world down has not closed in order either); a crash never comes here.
  struct OrderlyEnd {
    bool marked = false;
    ~OrderlyEnd() {
      if (!marked) return;
      ui::StopLogKeeper();
      Logf(LogLevel::Info, "moho64ui: closed in order");
      LogFlush();
    }
  } orderlyEnd;
  if (!logName.empty()) {
    Logf(LogLevel::Info, "moho64ui: a run that closes in order ends this log with the line 'moho64ui: closed in order'");
    ui::StartLogKeeper();
    orderlyEnd.marked = true;
  }
#ifdef MOHO64UI_WORLD_PICTURE
  // The renderer's lines into this log (its request 79, 2026-11-14: "the card's report" and the rest it prints went
  // to stdout / stderr, which a game started from a shortcut has not: on another machine all of it was lost). Set
  // before any picture is made, so the card's start-up report is caught. Each call is one whole line without its
  // newline and without the lead "render: "; the level is the engine's log's (1 info: was stdout, 2 warning: was
  // stderr). It is called on the thread that printed, from several threads at once: Logf takes the log's lock.
  render::WorldPicture::SetLogSink([](int level, const char* line) {
    // (at a crash this is called from the crash's hook, perhaps with the log's lock held by the crashing thread:
    // the engine's LogCrashing, its gate 172 of 2026-11-17, makes Logf try the lock there and write anyway)
    const LogLevel l = level <= 0 ? LogLevel::Debug : level == 1 ? LogLevel::Info : level == 2 ? LogLevel::Warning : LogLevel::Error;
    Logf(l, "render: %s", line ? line : "");
  });
#endif
  if (!optionError.empty()) {  // (to the console as an unknown option is, and to the log when one is named)
    std::fprintf(stderr, "moho64ui: %s: not started\n", optionError.c_str());
    LogSetEcho(false);
    Logf(LogLevel::Error, "moho64ui: %s: not started", optionError.c_str());
    return 2;
  }
  ui::AllowTestFileWrites(!o.luaFile.empty() || !gameLuaFile.empty());  // (test runs only: user_state.h)
  ui::SetRetestFile(retestFile);  // (--retest: the re-test list and its verdicts read, the panel of our own exists)
  ui::ExitOnSignals();  // (not Windows: SIGTERM / SIGINT end the program after the frame; SDL's own handlers stay off)
  InstallCrashHandler();  // (a fatal fault writes its place and frames to the log: src/core/crash.h)
  // (a fault also leaves a small memory dump beside the log, and with a window one message that names both files for
  // the player to send: the engine's CrashSetReport. A run without a window shows no message: a test must not wait.)
  if (!logName.empty()) CrashSetReport(logName.c_str(), dumpName.c_str(), windowed);
  // (and a freeze leaves one too, written from outside by a second run of this program once the main loop has stood
  // for ten seconds: <the crash dump's name without .dmp>.freeze.dmp, user/freeze_dump.h)
  if (dumpName.size() > 4) ui::SetFreezeDumpFile(dumpName.substr(0, dumpName.size() - 4) + ".freeze.dmp");
  // (at a crash, after the crash's own lines and before the dump: a line the renderer was half-way through printing
  // on the crashing thread goes into the log too; the engine's batch 168 for the renderer's request 79. And the game's
  // replay and its proof get what they were given last, at most 2 s waited for (the dump comes after it):
  // core/record_file.h)
  CrashSetBeforeReport([] {
#ifdef MOHO64UI_WORLD_PICTURE
    render::LogFlush();
#endif
    LogFlush();
    RecordFile::WaitForAll(2000);
  });
#ifdef MOHO64UI_WORLD_PICTURE
  // The compiled shaders that came with the build (ui/REQUESTS.md 58, render 250bd4fd; Chris, 2026-11-20: "Yeah ask
  // the renderer about the first start"): a first start with no shaders stored compiled 411 of them inside its first
  // frames, 192 s to a moving picture; with this folder none, 18.5 s (the renderer's numbers). The folder
  // "shaders_shipped" beside the program (an installer lays it down), or --shipped-shaders; read where the player's
  // own cache has none, never written. Once, before the first picture opens. And the freeze watch learns to ask
  // whether shaders are being compiled (user/events.h), so a first start at work is not taken for a program that hangs.
  {
    std::string folder = shippedShaders;
    if (folder.empty()) {
      const std::string beside = hostfs::ProgramFolder() + "/shaders_shipped";
      std::error_code ec;
      if (std::filesystem::is_directory(std::filesystem::path(std::u8string(beside.begin(), beside.end())), ec)) folder = beside;
    }
    if (!folder.empty()) render::WorldPicture::SetShippedShaderCache(folder);
    Logf(LogLevel::Info, "moho64ui: compiled shaders shipped with the build: %s", folder.empty() ? "none (no folder shaders_shipped beside the program)" : folder.c_str());
    ui::SetShaderWorkProbe([](int* compiled, int* fromCache, int* compiling) { render::WorldPicture::ShaderWork(compiled, fromCache, compiling); });
  }
  // MOHO64UI_CRASH_TEST=1 (a check, as the engine's --crash-test): half a line printed the renderer's way, then a fault
  // on purpose: the log must hold the crash's lines and, after them, that half line (the lab's suite/crash_test.sh).
  // MOHO64UI_CRASH_TEST=log: the same fault taken WHILE THE LOG'S LOCK IS HELD (the engine's LogTestFaultUnderLock, its
  // gate 172): the crash's hook hands the renderer's half line to Logf, which must not wait for that lock (before the
  // engine's LogCrashing it waited for ever: crash lines in the log, no dump, no window).
  // MOHO64UI_CRASH_TEST=record:<file>: the fault while a game's record still has bytes to write to <file>, a drive that
  // takes 300 ms a write: they must be in it after the crash.
  if (const char* crashTest = std::getenv("MOHO64UI_CRASH_TEST")) {
    Logf(LogLevel::Info, "moho64ui: MOHO64UI_CRASH_TEST: half a line of the renderer's, then a fault on purpose");
    render::LogPrintf("render: the crash test's half line");
#ifdef _WIN32
    // (the environment block held from the stack at the fault, the worst case for what a dump catches: the engine's
    // dumps until its gate 170 (0x1040) then held a piece of it; its smaller dump since (0x1000) holds none, and this
    // shows it at once if a later kind caught it again. The report masks it either way, user/report.cpp; the lab's
    // suite/report.sh plants a piece in the dump to prove that.)
    wchar_t* volatile environment = GetEnvironmentStringsW();
    (void)environment;
#endif
    if (std::strcmp(crashTest, "log") == 0) LogTestFaultUnderLock();
    if (std::strncmp(crashTest, "record:", 7) == 0) {
      if (std::FILE* f = std::fopen(crashTest + 7, "wb")) {  // (never deleted: the crash finds it at work)
        auto* record = new RecordFile(f, crashTest + 7, [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); });
        for (int i = 0; i < 1000; ++i) record->Write("beat " + std::to_string(i) + "\n");
      }
    }
    volatile int* nowhere = nullptr;
    *nowhere = 1;
  }
#endif
  if (o.quiet) LogSetEcho(false);
  if (!installProblem.empty()) {
    Logf(LogLevel::Error, "moho64ui: an installed copy cannot start: %s", installProblem.c_str());
    TellPlayer(installProblem, true, false);  // (a player's start has no console to read: a box)
    return 3;
  }
  if (o.init.empty() || width < 1 || height < 1 ||
      (o.stage != "userinit" && o.stage != "setup" && o.stage != "frontend")) {
    if (o.init.empty()) {  // (a copy without install.cfg beside it is a developer's: it is told where FAF's init file is)
      std::string dir = hostfs::ProgramFolder();
      const std::string why = "no --init <init.lua> given, and no install.cfg beside the program in " + (dir.empty() ? std::string(".") : dir) +
                              " (an installed copy has one: it names FAF's folder)";
      std::fprintf(stderr, "moho64ui: %s\n", why.c_str());
      Logf(LogLevel::Error, "moho64ui: %s", why.c_str());
    }
    std::fprintf(stderr,
                 "usage: moho64ui --init <init.lua> [--mods uids.txt] [--prefs file] [--import-prefs file|none]\n"
                 "                [--stage userinit|setup|frontend]\n"
                 "                [--size 1920x1080] [--window] [--frames N] [--dump-ui] [--screenshot file.png]\n"
                 "                [--lua file [--lua-again]] [--list-bindings] [--log out.log] [--quiet] [--no-sound] [--fullscreen]\n"
                 "                [--retest list.md] [-- game arguments]\n");
    return 2;
  }
  // The shader compiler must be beside the program (dxcompiler.dll; the renderer's request 71 C, its answer to ui
  // request 51: without it Direct3D's old compiler was used and the first map frame never came). Asked before any
  // picture or window is made: the player is told in one sentence that names the full path, and nothing starts.
#ifdef MOHO64UI_WORLD_PICTURE
  if (std::string why; !render::WorldPicture::ShaderCompilerReady(&why)) {
    const std::string line = "FA Remastered cannot start: " + why;
#ifdef _WIN32
    std::fprintf(stderr, "moho64ui: %s\n", line.c_str());
#endif
    LogSetEcho(false);
    Logf(LogLevel::Error, "moho64ui: %s", line.c_str());
    TellPlayer(line, windowed, false);  // (a headless run has nobody to read a dialog: the line above and the log are its answer)
    return 3;
  }
#endif
  if (fullScreen && !ui::Window::ScreenSize(&width, &height)) fullScreen = false;  // the head is the screen
  AnswerSystemFolders(o);
  Vfs vfs;
  ui::FillPointsIn(&vfs);  // (models that hold points of the game's own: those come from the player's files, app/game_points.h)
  ui::UserState::Config cfg;
  cfg.width = width;
  cfg.height = height;
  // The game's /preferences/Game.prefs (the init file mounts the original's folder, LOCAL_APPDATA/Gas Powered
  // Games/Supreme Commander Forged Alliance): one of this program's own, held in memory, is mounted there first,
  // so it is the one the game's scripts find (the first mount wins) and the original's file is never read. In
  // the original that file IS the program's preferences file; FAF's Blueprints.lua reads only its PreGameData
  // from it (CurrentMapDir: the map folder whose own blueprints load with the rules), which the host sets at
  // each launch (PreGameDataText). The engine's shared piece (sim/session.h kGamePrefsPath; ui REQUESTS 40).
  if (!vfs.MountMemoryFile(kGamePrefsPath, "PreGameData = {\n}\n"))
    Logf(LogLevel::Warning, "moho64ui: the game's own %s could not be mounted", kGamePrefsPath);
  // Our mods' folders: --our-mods, else beside the program or in its source tree.
  std::vector<std::string> modCandidates;
  if (!ourMods.empty()) modCandidates.push_back(ourMods);
  {
    std::string dir = hostfs::ProgramFolder();
    if (dir.empty()) dir = ".";
    modCandidates.push_back(dir + "/mods");
    modCandidates.push_back(dir + "/../mods");
  }
  if (!originalM28) {  // (see m28Variant)
    for (size_t i = 0; i < modCandidates.size() && m28Variant.empty(); ++i) {
      const std::string folder = modCandidates[i] + "/m28-variant";
      if (!hostfs::IsFile(folder + "/mod_info.lua")) continue;
      // (the copy a build made, with the folder it was made from beside it: never the older of the two)
      if (i + 1 < modCandidates.size() && OlderThanItsSource(folder, modCandidates[i + 1] + "/m28-variant")) {
        Logf(LogLevel::Warning, "moho64ui: %s was made before the last change of %s: the source folder is played (a build makes the copy again)",
             hostfs::DisplayPath(folder).c_str(), hostfs::DisplayPath(modCandidates[i + 1] + "/m28-variant").c_str());
        continue;
      }
      m28Variant = folder;
    }
  }
  // Our fixes of other mods (fa-remaster/mods/<name>, each holding none of the mod's files: Chris's, e.g. Ultra
  // Shields' ESD Pulse): always mounted at /mods/<name>, so a game played with one and its replay find it; the
  // lobby's mods list adds a fix when its mod is on (ui/data/hook/lua/mods.lua, the same list by uid).
  // Chris's own reworks of mod units hold files made from the mods, so they never go in the repository: they are looked
  // for in the lab's local_mod_fixes too (MOHO64UI_LOCAL_MOD_FIXES names another place); where that folder or a fix is
  // missing (another PC, a public build) the fix is simply not there. A name in the list below is mounted once the
  // engine says that fix is final (its row in mods.lua's table goes in with it).
  std::vector<std::string> fixCandidates = modCandidates;
  {
    if (const char* local = std::getenv("MOHO64UI_LOCAL_MOD_FIXES")) fixCandidates.push_back(local);
    std::string dir = hostfs::ProgramFolder();
    if (dir.empty()) dir = ".";
    fixCandidates.push_back(dir + "/../../local_mod_fixes");  // (fa-remaster-ui/build-ui -> the lab)
    fixCandidates.push_back(dir + "/../local_mod_fixes");
  }
  std::vector<std::pair<std::string, std::string>> modFixes;  // (folder, mount point)
  for (const char* name : {"ultra-shields-fix", "blackops-unleashed-fix", "antares-rework", "wyvern-rework", "totalmayhem-rework",
                           "experimental-sacus-fix", "schlachtfeld-fix", "savers-unitspack-fix"}) {
    for (const std::string& c : fixCandidates) {
      if (!hostfs::IsFile(c + "/" + name + "/mod_info.lua")) continue;
      modFixes.push_back({c + "/" + name, std::string("/mods/") + name});
      break;
    }
  }
  // The init file's `path` mounted and its `hook` taken by the engine's function, as its host does (script/mount.h;
  // ui/REQUESTS.md, engine 1), its `protocols` in the same run (engine 52).
  // (the files found by the program itself, an installed copy's or --files': the init file's LOCAL_APPDATA is a folder of
  // ours, so that FAF's init file empties no cache of the original game's; see `installed`)
  std::map<std::string, std::string> initAnswers = o.folders;
  if (filesFound) {
    const std::string ours = BelowFolder("LOCAL_APPDATA", "FA Remastered/faf-init");
    std::error_code made;
    std::filesystem::create_directories(std::filesystem::path(std::u8string(ours.begin(), ours.end())), made);
    initAnswers["LOCAL_APPDATA"] = ours;
    if (!plainGame.empty())
      initAnswers["FA_MOUNTS"] = ui::PlainMounts(hostfs::CleanPath(plainGame), ui::PlayerFolders(initAnswers["PERSONAL"], steamLibraries));
    Logf(LogLevel::Info, "moho64ui: the game's files found: the init file is %s; its LOCAL_APPDATA is %s", hostfs::DisplayPath(o.init).c_str(),
         hostfs::DisplayPath(ours).c_str());
    if (!installNote.empty()) Logf(LogLevel::Info, "moho64ui: %s", installNote.c_str());
  }
  // (what a player is told when the game's own files are not as they should be; the log has the cause)
  const std::string unreadable = std::string("FA Remastered cannot start: the game's files could not be read as they should.\n\n") +
                                 (plainGame.empty() ? "Start FAF and open any game or replay in it once, so that it puts its files in order, then start FA Remastered again."
                                                    : "Let Steam check the files of Supreme Commander: Forged Alliance (Properties, Installed Files), then start FA Remastered again.") +
                                 " If it still does not start, turn off the mods you added last.\n\nThe log names the cause:\n" + ui::RunLogFile();
  if (!MountFromInitFile(o.init, initAnswers, vfs, cfg.hookDirs, nullptr, &cfg.protocols)) {
    TellPlayer(unreadable, windowed, false);
    return 1;
  }
  // (FAF's game files hold /lua/version.lua, FAF's own; the original's lua.scd has none)
  const bool fafData = !PlainGameFiles(vfs);
  if (!fafData) SetNewGameVersion(kGameVersion3599);  // (before the first script state: sim/replay.h)
  for (const auto& [folder, at] : modFixes) {
    if (vfs.Mount(folder, at)) Logf(LogLevel::Info, "moho64ui: our mod fix %s from %s", at.c_str(), hostfs::DisplayPath(folder).c_str());
    else Logf(LogLevel::Warning, "moho64ui: %s could not be mounted", folder.c_str());
  }
  if (!m28Variant.empty()) {  // (without FAF too: the skirmish setup's two entries, ui/data/lua/m28plain.lua)
    if (vfs.Mount(m28Variant, "/mods/m28-variant"))
      Logf(LogLevel::Info, "moho64ui: M28AI is our variant: %s", hostfs::DisplayPath(m28Variant).c_str());
    else
      Logf(LogLevel::Warning, "moho64ui: %s could not be mounted", m28Variant.c_str());
  } else if (!originalM28) {
    // (said loudly: without the variant a game's M28AI is the original's mod from the mods folder, and in our games of
    // 2026-12-16/17 its AIs stood idle without a line of their own; a program outside the source tree needs --our-mods.
    // The engine's ask, 2026-12-18)
    std::string looked;
    for (const std::string& c : modCandidates) looked += (looked.empty() ? "" : ", ") + hostfs::DisplayPath(c);
    Logf(LogLevel::Warning, "moho64ui: our M28 variant is NOT here (no m28-variant in %s; --our-mods <folder>): a game with "
         "M28AI gets the original's mod, whose AIs may stand idle", looked.c_str());
  }
  for (const std::string& folder : moreMaps) {
    if (!vfs.Mount(folder, "/maps")) Logf(LogLevel::Warning, "moho64ui: --maps %s: no such folder", folder.c_str());
  }
  // (a map's blueprints that its pack could not bring, made from the player's own game files: app/stock_builds.h)
  const std::vector<ui::StockBuild> stockBuilds = ui::MakeStockBuilds(vfs, false, nullptr);
  ui::MountStockBuilds(stockBuilds, &vfs);
  for (const std::string& folder : moreMods) {
    if (!vfs.Mount(folder, "/mods")) Logf(LogLevel::Warning, "moho64ui: --mods-folder %s: no such folder", folder.c_str());
  }
  // This program's own files: what it adds to the game's scripts (ui/data/hook, taken as one more
  // hook folder, so the game's files stay as they are). Beside the program, or in its source tree.
  if (ownFolder.empty()) {
    std::string dir = hostfs::ProgramFolder();  // (the engine's: every system)
    if (dir.empty()) dir = ".";
    for (const std::string& candidate : {dir + "/data", dir + "/../ui/data"}) {
      if (ownFolder.empty() && hostfs::IsDirectory(candidate + "/hook")) ownFolder = candidate;
    }
  }
  // (The simulation and the interface's rules get the hook folders without this program's own: the sim's
  // SetupSession imports /lua/ui/lobby/lobbyoptions.lua (simInit.lua 132), and our hook there made ~30 objects in
  // the sim's state that a game's playback without this program does not make, shifting its object serials and
  // with them its pairs() order (engine, 2026-10-21).)
  const std::vector<std::string> gameHookDirs = cfg.hookDirs;
  // (Without FAF what our scripts take from its files is given by ours, ui/data/plain/README.md: read after the game's
  // own hooks and before ours.)
  if (!ownFolder.empty() && vfs.Mount(ownFolder, "/moho64ui")) {
    if (!fafData) {
      Logf(LogLevel::Info, "moho64ui: the game's files are the plain ones, without FAF");
      if (vfs.Mount(ownFolder + "/plain/files", "/")) cfg.hookDirs.push_back("/moho64ui/plain/hook");
      else Logf(LogLevel::Warning, "moho64ui: %s/plain was not found: our menus will not work without FAF", hostfs::DisplayPath(ownFolder).c_str());
    }
    cfg.hookDirs.push_back("/moho64ui/hook");
  }
  else Logf(LogLevel::Warning, "moho64ui: this program's own files were not found (--own <folder>): the lobby has no day and weather options");
#ifdef MOHO64UI_WORLD_PICTURE
  const auto mountUnits = [&](const std::string& folder) {
    const std::vector<std::string> without = ui::UnitsWithoutPoints(vfs, folder);
    return render::MountRemasters(&vfs, folder, false, false, &without);
  };
  // (Files of a unit that are right without FAF only, FAF's skeleton of it being another one: <folder>/_plain/export/moho64/
  // <unit id>/<file>. Mounted first: the file mounted first is the one read.)
  if (!fafData)
    for (const std::string& folder : remastersFolders) {
      const std::string plain = folder + "/_plain/export/moho64";
      int units = 0;
      for (const std::string& name : hostfs::ListDirectory(plain))
        if (hostfs::IsDirectory(plain + "/" + name) && vfs.Mount(plain + "/" + name, "/preview/" + hostfs::ToLower(name))) ++units;
      if (units) Logf(LogLevel::Info, "moho64ui: remastered units' files for playing without FAF: %d unit(s) from %s", units, hostfs::DisplayPath(plain).c_str());
    }
  for (const std::string& folder : remastersFolders)
    Logf(LogLevel::Info, "moho64ui: remastered units: %d from %s", mountUnits(folder), hostfs::DisplayPath(folder).c_str());
  for (const std::string& folder : fafRemastersFolders) {
    if (fafData)
      Logf(LogLevel::Info, "moho64ui: remastered FAF units: %d from %s", mountUnits(folder), hostfs::DisplayPath(folder).c_str());
    else
      Logf(LogLevel::Info, "moho64ui: the game's files are not FAF's: FAF's units' remasters not mounted (%s)", hostfs::DisplayPath(folder).c_str());
  }
  // (the remastered effects that are the game's own files with fields of ours: the same way as the maps' blueprints above)
  ui::MountStockBuilds(ui::MakeStockBuilds(vfs, false, nullptr, fafData ? ui::StockKind::EffectsFaf : ui::StockKind::EffectsPlain), &vfs);
  // (their pictures that begin with one of the game's own: made at the first start, then kept: app/stock_pictures.h)
  {
    std::unique_ptr<ui::WaitNotice> notice;
    const auto began = std::chrono::steady_clock::now();
    const std::string store = BelowFolder("LOCAL_APPDATA", "FA Remastered/effect pictures");
    ui::StockPictures pictures =
        ui::MakeStockPictures(vfs, store, fafData, [&](int done, int all, bool room) {
          // (a second's work, a few after an update or the links between the two ways to play: no window for that)
          if (!windowed || all < 40 || (!notice && (std::chrono::steady_clock::now() - began < std::chrono::milliseconds(1500) || done * 10 > all * 8))) return;
          if (!notice)
            notice = std::make_unique<ui::WaitNotice>("FA Remastered", "Preparing the remastered effects from your game's own files.",
                                                      room ? "This happens once. The next start is quick again."
                                                                                             : "The disk is too full to keep them: this happens at every start.");
          notice->Share(static_cast<float>(done) / static_cast<float>(all));
        });
    ui::NoteDamagedGameFile(pictures.damaged, pictures.broken);
    if (!pictures.folder.empty() && !vfs.Mount(pictures.folder, "/remastered"))
      Logf(LogLevel::Warning, "moho64ui: the effects' pictures in %s could not be mounted", hostfs::DisplayPath(pictures.folder).c_str());
    for (auto& [path, bytes] : pictures.unsaved) vfs.MountMemoryFile(path, std::exchange(bytes, {}), true);
    if (notice) ui::WaitNotice::Keep(std::move(notice));
  }
#endif
  // The remastered interface pictures (ours: the factions' loading screens, Chris 2026-12-04; docs/ui-options-layout.md, "Loading Screens"):
  // <remasters root>/_ui/export/moho64 at /remaster_ui, the first root that has the folder, unless it holds a file named
  // HOLD (the visuals track's sign, as for the units and the effects: render/remasters.h). The lab's root is
  // visuals/work (--remasters); an installed copy's is units/ beside the program, where the shared art pack puts
  // _ui/ (ui/tools/package.py). The interface's scripts ask for a file there and fall back to the original's when it
  // is missing (ui/data/hook/lua/ui/game/gamemain.lua, RemasterLoadingPicture). Not inside the world's picture's
  // switch: the interface draws these itself.
  for (const std::string& folder : remastersFolders) {
    const std::string ui = folder + "/_ui/export/moho64";
    if (!hostfs::IsDirectory(ui)) continue;
    if (hostfs::IsFile(ui + "/HOLD")) {
      Logf(LogLevel::Info, "moho64ui: the remastered interface pictures in %s are held (HOLD): not used", hostfs::DisplayPath(ui).c_str());
      continue;
    }
    if (vfs.Mount(ui, "/remaster_ui")) {
      Logf(LogLevel::Info, "moho64ui: remastered interface pictures from %s", hostfs::DisplayPath(ui).c_str());
      break;
    }
  }
  Logf(LogLevel::Info, "moho64ui: %zu search paths, %zu files", vfs.MountCount(), vfs.FileCount());
  // The game's and the mods' part of the report bundle's block (part (b), 2026-11-15: the machine's lines are at the
  // log's head, these come once the files are mounted): whose game files (FAF's, with the version its
  // /lua/version.lua names, or the original's alone) and every mod found under /mods (its folder's name, the
  // mod_info.lua's name and version where it gives them). No paths.
  {
    std::string version = "unknown";
    if (fafData) {
      if (const auto text = vfs.ReadFile("/lua/version.lua")) {
        // (FAF's file: "local Version = '3839'" or "local Version = 3839")
        const size_t at = text->find("Version");
        if (at != std::string::npos) {
          size_t i = text->find('=', at);
          if (i != std::string::npos) {
            ++i;
            while (i < text->size() && (std::isspace(static_cast<unsigned char>((*text)[i])) || (*text)[i] == '\'' || (*text)[i] == '"')) ++i;
            size_t j = i;
            while (j < text->size() && std::isalnum(static_cast<unsigned char>((*text)[j]))) ++j;
            if (j > i) version = text->substr(i, j - i);
          }
        }
      }
    }
    Logf(LogLevel::Info, "moho64ui: the game: %s", fafData ? ("FAF's game files, version " + version).c_str() : "the original game's files (no FAF version file)");
    std::string mods;
    int count = 0;
    for (const std::string& info : vfs.FindFiles("/mods", "mod_info.lua")) {
      // (only a mod's own mod_info.lua: /mods/<folder>/mod_info.lua)
      const size_t slash = info.find('/', 6);
      if (info.rfind("/mods/", 0) != 0 || slash == std::string::npos || info.find('/', slash + 1) != std::string::npos) continue;
      std::string entry = info.substr(6, slash - 6);
      if (const auto text = vfs.ReadFile(info)) {
        auto field = [&](const char* key) -> std::string {
          const size_t k = text->find(std::string("\n") + key);
          if (k == std::string::npos) return "";
          size_t q = text->find_first_of("'\"", k);
          const size_t eol = text->find('\n', k + 1);
          if (q == std::string::npos || (eol != std::string::npos && q > eol)) {
            size_t i = text->find('=', k);  // (a number: version = 3)
            if (i == std::string::npos || (eol != std::string::npos && i > eol)) return "";
            ++i;
            while (i < text->size() && std::isspace(static_cast<unsigned char>((*text)[i]))) ++i;
            size_t j = i;
            while (j < text->size() && (std::isalnum(static_cast<unsigned char>((*text)[j])) || (*text)[j] == '.')) ++j;
            return text->substr(i, j - i);
          }
          const size_t end = text->find((*text)[q], q + 1);
          return end == std::string::npos ? std::string() : text->substr(q + 1, end - q - 1);
        };
        const std::string name = field("name"), ver = field("version");
        if (!name.empty() && name != entry) entry += " (" + name + (ver.empty() ? "" : " v" + ver) + ")";
        else if (!ver.empty()) entry += " v" + ver;
      }
      mods += (count++ ? "; " : "") + entry;
    }
    Logf(LogLevel::Info, "moho64ui: the game: mods found: %d%s%s", count, count ? ": " : "", mods.c_str());
  }
  Logf(LogLevel::Info, "moho64ui: built from commit %s", ui::kBuildCommit);
  // The test and trial switches set in this run's environment (MOHO64UI_*, the engine's and the renderer's MOHO64_*),
  // one line (the review of 2026-11-09, gates: a switch left on in a launcher changed a game without a word; the
  // lab's launch_check.sh reads the launchers, this line says what a run really had). None set: no line.
  {
#ifdef _WIN32
    char** env = _environ;
#else
    extern char** environ;
    char** env = environ;
#endif
    std::string set;
    for (; env && *env; ++env) {
      if (std::strncmp(*env, "MOHO64", 6) != 0) continue;
      if (!set.empty()) set += ", ";
      set += *env;
    }
    if (!set.empty()) Logf(LogLevel::Info, "moho64ui: switches set in the environment: %s", set.c_str());
  }
  // The interface's texture sizes taken ahead, on a thread of their own (maui/texture_info.h; ours, only about time):
  // waited for before a launch changes the game's preferences file in the file system (startGameInterface), and at
  // the end.
  struct JoinedThread {
    std::thread thread;
    void Join() {
      if (thread.joinable()) thread.join();
    }
    ~JoinedThread() { Join(); }
  } texturePrefetch;
  texturePrefetch.thread = std::thread([&vfs] { ui::PrefetchTextureSizes(&vfs); });
  // The skirmish lobby's faction paintings decoded ahead on another (FAF's lobby.lua RefreshLobbyBackground: one of
  // them over the whole lobby with the profile's LobbyBackground at 1, its default; the player's faction's first, the
  // others when he changes it), 8 MB each (draw.h DecodeTexturesAhead; ours, only about time). Joined where the sizes'
  // is.
  struct PrefetchEnd {  // (the mods' pictures, PrefetchTextures: not past the file system's own life)
    ~PrefetchEnd() { ui::EndTexturePrefetch(); }
  } prefetchEnd;
  // (an installed copy's own parts, whether their files are still there: for a message on the main menu)
  struct PartsEnd {
    ~PartsEnd() { ui::EndPartsCheck(); }
  } partsEnd;
  if (installed) ui::StartPartsCheck(hostfs::ProgramFolder().empty() ? "." : hostfs::ProgramFolder());
  JoinedThread paintingsAhead;
  paintingsAhead.thread = std::thread([&vfs] {
    ui::DecodeTexturesAhead(&vfs, vfs.FindFiles("/textures/ui/common/BACKGROUND/faction", "faction-background-paint_*_bmp.dds"));
  });
  if (!o.modsFile.empty()) {
    std::ifstream f(o.modsFile);
    std::string line;
    while (std::getline(f, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty() && line[0] != '#') cfg.modUids.push_back(line);
    }
  }
  cfg.gameArgs = o.gameArgs;
  cfg.prefsFile = o.prefsFile;
  // (the original's key bindings on the player's ask, moho64ui_OriginalKeyBindings: from --import-prefs when it names
  // a file, the tests' made-up one, else the original's own)
  cfg.originalPrefsFile = !o.importPrefs.empty() && o.importPrefs != "none" ? o.importPrefs : OriginalPrefsFile();
  // Our preferences file: the one --prefs names; without it a live window has one of its own
  // (DefaultPrefsFile), and a run without a window (tests, probes) keeps them in memory only.
  // When ours does not exist yet, the original game's profiles are taken over once (after the
  // front end's state is made, below): from --import-prefs, or for our default file from the
  // original's own (OriginalPrefsFile). The original's file is only ever read.
  std::string importFrom = o.importPrefs == "none" ? std::string() : o.importPrefs;
  if (cfg.prefsFile.empty() && windowed) {
    cfg.prefsFile = DefaultPrefsFile();
    if (o.importPrefs.empty()) importFrom = OriginalPrefsFile();
    const std::string dir = cfg.prefsFile.substr(0, cfg.prefsFile.find_last_of('/'));
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(std::u8string(dir.begin(), dir.end())), ec);
  }
  if (!cfg.prefsFile.empty() && hostfs::DisplayPath(cfg.prefsFile) == hostfs::DisplayPath(OriginalPrefsFile())) {
    Logf(LogLevel::Warning, "moho64ui: --prefs names the original game's own file: not used (it is never written); preferences in memory only");
    cfg.prefsFile.clear();
  }
  // (ours) A preferences file cut off by a crash or a full disk is set aside and its backup taken, before the
  // first-start test below and before any state reads it.
  if (!cfg.prefsFile.empty()) ui::CheckPrefsFile(cfg.prefsFile);
  const bool firstStart = cfg.prefsFile.empty() || !hostfs::IsFile(cfg.prefsFile);
  // A recorded game needs its launch table kept too: a game launched from the lobby writes it
  // beside the record unless a place of its own was named.
  const bool tableBesideRecord = sessionFile.empty() && !replayOut.empty();
  if (tableBesideRecord) sessionFile = replayOut + ".session.lua";
  cfg.sessionFile = sessionFile;

  // The game's sounds, for the front end's state and a game's alike. Only a live window plays
  // them aloud; a run without a window mixes them when a test asks.
  ui::sound::SoundSystem sounds(&vfs);
  if (const char* trace = std::getenv("MOHO64UI_SOUND_TRACE")) sounds.StartTrace(trace);  // (for tests: user/sound_trace.h)
  cfg.sound = &sounds;
  // The remastered sounds (the Sound tab's Sounds): by the book that comes with the program, what is made kept in the player's folder;
  // or by a book named (Takumi's sounds.json), read again whenever it changes, what is made beside it.
  if (!soundBook.empty()) sounds.SetRemasteredPlace({soundBook, soundBook.substr(0, soundBook.find_last_of("/\\") + 1) + "sound_cache", true});
  else if (!ownFolder.empty()) sounds.SetRemasteredPlace({ownFolder + "/sound/sounds.json", BelowFolder("LOCAL_APPDATA", "FA Remastered/sounds"), false});
  if (windowed && !noSound && !sounds.OpenDevice()) {
    Logf(LogLevel::Warning, "moho64ui: no sound device: the run is silent");
    ui::AddMenuNotice("No sound device was found: the game is silent until one is there.");
  }
  // (ours) A live window with no device still moves its sounds on, by the clock (SoundSystem::RunWithoutDevice).
  if (windowed) sounds.RunWithoutDevice();
  // A live window never waits for the disk on its frame: a wave's bytes are brought in on the sound
  // system's own thread; a run without a window (the tests) brings them in there and then, so that a
  // cue sounds at once (MOHO64UI_SOUND_TOUCH=thread / here: either way for any run).
  {
    const char* touch = std::getenv("MOHO64UI_SOUND_TOUCH");
    sounds.SetTouchOnThread(touch ? std::strcmp(touch, "here") != 0 : windowed);
  }

  // A game launched from the lobby: the simulation starts from the game configuration and the host
  // runs its beats beside the interface's frames.
  ui::GameSession session(&vfs, gameHookDirs);
  session.sounds = &sounds;
  if (session_seed >= 0) session.seedGiven = true, session.seed = static_cast<uint32_t>(session_seed);
  session.fastForwardTo = fastForward;
  session.wantPicture = !noWorld;
  session.shaderCache = shaderCache;
  session.waitForWindow = windowed && directWindow;  // (a launched table's picture opens on the window)
  // (the game's time at the PC's clock: a window, or MOHO64UI_REAL_TIME below; then a local game measures its maxSP)
  session.paceByClock = windowed || std::getenv("MOHO64UI_REAL_TIME") != nullptr;
  // A game in a window: its simulation on eight threads (the machine's own number where it has fewer). Where the L3s
  // differ in size, the sim's thread runs on the processors of the largest, and its workers too if that one serves
  // eight cores (Chris, 2026-12-17; all the cores until then; the engine's numbers: core/placement.h
  // UsePlayerPlacement; the result is the same beat for beat). MOHO64_THREADS, when set, is the count, MOHO64_PLACE
  // the place; with the workers held there the pool takes no more threads than that L3 has processors, so the old
  // way is MOHO64_THREADS=<all> with MOHO64_PLACE=sim. Before any Sim is made: the menu flight's is, further down.
  if (windowed) {
    const int threads = place::UsePlayerPlacement();  // (0 if unknown: as unset)
    if (!std::getenv("MOHO64_THREADS")) session.simThreads = threads;
  }
  session.sky = sky;
  session.replayOut = replayOut;
  session.recordFingerprint = !windowed || std::getenv("MOHO64UI_RECORD_FINGERPRINT") != nullptr;
  ui::GameSession::FramesByCount() = !windowed;  // (no live window: the pictures go by the frame's count, not the clock)
  session.replayTable = !sessionIn.empty() ? sessionIn : sessionFile;  // (a lobby game's table is written there)
  session.numberTables = tableBesideRecord && sessionIn.empty();  // (the second game's beside its own record)
  if (session.numberTables) cfg.sessionFileNow = [&session] { return session.TableFile(); };
  session.replayMaps = moreMaps;
  session.scanInit = o.init;  // (the replay timeline's scan mounts the game as this program did)
  // (with the same answers, so that both mount the same folders: in an installed copy the init file's LOCAL_APPDATA is
  // ours there too, and its rule to empty the original's shader cache, which the engine blocks, finds nothing to try)
  session.scanFolders = initAnswers;
  if (!m28Variant.empty()) session.scanMounts.push_back({m28Variant, "/mods/m28-variant"});
  for (const ui::StockBuild& b : stockBuilds) session.scanMemoryFiles.push_back({b.path, b.text});
  session.remastersModsRoot = remastersModsRoot;
  // (a mod's remasters are mounted in the launch call itself, a frame before the wait for the two reader threads
  // at the load below: they are waited for there first, and the wait's length said when there was one)
  session.beforeMount = [&texturePrefetch, &paintingsAhead] {
    ui::EndTexturePrefetch();
    if (!texturePrefetch.thread.joinable() && !paintingsAhead.thread.joinable()) return;
    const auto t0 = std::chrono::steady_clock::now();
    texturePrefetch.Join();
    paintingsAhead.Join();
    Logf(LogLevel::Info, "moho64ui: the start-up's reader threads waited for before a mod's remasters are mounted (%.0f ms)",
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  };
  for (const auto& [folder, at] : modFixes) session.scanMounts.push_back({folder, at});
  for (const std::string& folder : moreMods) session.scanMounts.push_back({folder, "/mods"});
  session.scanTicks = scanTicks;
  cfg.launchSession = [&session](lua_State* L, int config, std::string* why) { return session.Launch(L, config, why); };
  cfg.launchNetworkSession = [&session](lua_State* L, int config, net::LobbyCore* lobby, std::string* why) {
    return session.LaunchNetwork(L, config, lobby, why);
  };
  cfg.launchSinglePlayer = [&session](lua_State* L, int info, std::string* why) { return session.LaunchSinglePlayer(L, info, why); };
  // The player's own files (replays, saved games) live beside the preferences file (special_files.cpp);
  // every game is written there as LastGame.SCFAReplay, and the Replay dialog plays them back.
  if (!cfg.prefsFile.empty()) {
    const std::string prefs = hostfs::CleanPath(cfg.prefsFile);
    const size_t slash = prefs.find_last_of('/');
    cfg.userDir = slash == std::string::npos ? std::string(".") : prefs.substr(0, slash);
  }
  session.userDir = cfg.userDir;
  cfg.launchReplay = [&session](lua_State* L, const std::string& file, std::string* why) { return session.LaunchReplay(L, file, why); };
  // (the replay put out to its disk first: the report copies the file as it is, report.cpp; the Replay dialog's copy
  // gains by it too)
  cfg.currentReplay = [&session]() { session.FlushReplay(); return session.currentReplay; };
  cfg.replayCopied = [&session](const std::string& bytes) { session.KeepPlayedMoments(bytes); };  // (its moments with it)
  // (the replay proof: moho64ui_ReplayProof("state"), the replay timeline's line and the tests; GameSession::ReplayProofNow)
  cfg.replayProofState = [&session](lua_State* L) { session.PushReplayProof(L); };
  cfg.gameWarnings = [&session]() { return session.GameWarnings(); };  // (the report's warnings.txt)
  // (the report's screenshot: what the window shows next, read back by the renderer; none where no window is drawn into)
  cfg.captureWindow = [&session](std::function<void(const std::vector<uint8_t>& rgba, int w, int h)> got) {
    if (!session.DrawsToWindow()) return false;
    session.CaptureWindowInto(std::move(got));
    return true;
  };
  cfg.worldLoading = [&session]() { return session.Loading(); };
  cfg.otherFiles = [&session]() { return session.TakeOtherFiles(); };
  cfg.replayMapChanged = [&session]() { return session.TakeMapChanged(); };
  cfg.replayFaf = [&session]() { return session.TakeReplayFaf(); };
  cfg.saveBlocked = [&session]() { return session.SaveBlocked(); };
  if (ui::GameSession::SavesOn()) {  // (saved games: game_session.h)
    cfg.saveGame = [&session](const std::string& file, std::string sync, std::string state, std::function<void(bool, const std::string&)> done,
                              std::string* why) { return session.AskSave(file, std::move(sync), std::move(state), std::move(done), why); };
    cfg.loadSavedGame = [&session](lua_State* L, const std::string& file, std::string* code, std::string* why) {
      return session.AskLoad(L, file, code, why);
    };
  }
  cfg.loadStep = [&session]() { return session.LoadStep(); };
  cfg.liveClock = windowed;  // (a test run's clock goes in fixed frame steps)
  // (a live window's long frames name what ran long in them, by default: said before the first state is made, as the
  // engine functions are wrapped for timing when they are registered; user_state.h, LongFrameDetail)
  ui::MovieDecoder::Waits() = !windowed;  // (a live window never waits for a big movie's decoding: draw/movie.h)
  ui::SetLiveWindowRun(windowed);
  cfg.cardBackdrop = session.cardBackdrop();  // (the loading screen's film and the "IN TRANSIT" cover, where the window's picture shows)
  // (tests: moho64ui_RecoverDevice, moho64ui_DeviceState; the graphics device's recovery, GameSession::ServeDevice)
  cfg.recoverDevice = [&session](const std::string& mode, std::string* why) { return session.AskDeviceRecovery(mode, why); };
  cfg.deviceState = [&session](lua_State* L) { session.PushDeviceState(L); };
  cfg.settingsHeld = [&session] { return session.SettingsHeld(); };
  cfg.cardMemoryNow = [&session](double* total, double* budget, double* used) { return session.CardMemoryNow(total, budget, used); };
  cfg.suggestedPreset = [&session](int presetNow, int streamingSide, float asUpscale, int asTemporal, ui::PresetAdvice* a) {
    return session.SuggestedPreset(presetNow, streamingSide, asUpscale, asTemporal, &a->preset, &a->textureLevel, &a->shadowQuality, &a->reason, &a->pending, &a->cardMs,
                                   &a->cardMsNow);
  };
  // [speedtest] (ui/REQUESTS.md 97: moho64ui_StartSpeedTest and the others, the first start's advice)
  cfg.startSpeedTest = [&session] { return session.StartSpeedTest(); };
  cfg.stopSpeedTest = [&session] { session.StopSpeedTest(); };
  cfg.speedTestText = [&session] { return session.SpeedTestText(); };
  cfg.setSpeedTest = [&session](const std::string& text) { return session.SetSpeedTest(text); };
  // (checks: MOHO64UI_CARD_IMITATION=<MB>: a smaller card imitated by the session's pictures, GameSession::cardImitationMB)
  if (const char* mb = std::getenv("MOHO64UI_CARD_IMITATION")) session.cardImitationMB = std::atoi(mb);

  // The front end's background: the world's picture of a map behind the main menu, on a thread
  // of its own. In a live window unless told otherwise; not when a game starts at once.
  std::unique_ptr<ui::Backdrop> backdrop;
  // The main menu's flight (app/menu_flight.h): with the background in a live window shown by the renderer (its Flight
  // mode, the option Menu Background), or without a window for tests (--menu-flight: its battle alone, no picture).
  std::unique_ptr<ui::MenuFlight> menuFlight;
  const bool backdropWanted = (wantBackdrop == 1 || (wantBackdrop < 0 && windowed)) && sessionIn.empty() && !noWorld;
  if ((backdropWanted && windowed && directWindow) || (menuFlightHeadless && !windowed)) {
    menuFlight = std::make_unique<ui::MenuFlight>(&vfs, gameHookDirs);
    session.menuFlight = menuFlight.get();
    cfg.menuFlightInfo = [&menuFlight, &backdrop, &session](lua_State* L) {
      menuFlight->PushInfo(L);
      session.PushWindowInfo(L);  // (the window's picture: the hand-over to a game, the kept first frame, the world's switches)
      lua_pushstring(L, "mode");
      lua_pushstring(L, backdrop ? ui::Backdrop::ModeName(backdrop->mode()) : "none");
      lua_rawset(L, -3);
    };
  }
  // (its mode as the player's option has it, once known: GameSession::FollowMenuMode; the default's, Film, until then.
  // The film is a live window's picture only: without one, as a test's --backdrop --menu-flight, Film is the flight's)
  auto backdropMode = [&menuFlight]() {
    const int option = ui::Looks().menuBackground;
    return option == 3 && windowed && directWindow ? ui::Backdrop::Mode::Film
           : !menuFlight || option == 1 ? ui::Backdrop::Mode::Dusk
           : option == 2                ? ui::Backdrop::Mode::Still
                                        : ui::Backdrop::Mode::Flight;
  };
  if (backdropWanted) {
    backdrop = std::make_unique<ui::Backdrop>(&vfs, backdropMode());
    backdrop->SetShaderCache(shaderCache);
    cfg.backdrop = backdrop.get();
    session.menuBackdrop = backdrop.get();
  }
  session.releaseWorlds = [&backdrop]() {
    if (backdrop) backdrop->Stop();
  };
  // The scene's samples (the player's Anti-Aliasing) are set before any world is made, and
  // afterwards only while none lives: the background begins once they are known.
  // (In a live window shown by the renderer the background is drawn by the window's own picture, the
  // game's way: GameSession::PresentToWindow.)
  auto beginBackdrop = [&backdrop, &session]() {
#ifdef MOHO64UI_WORLD_PICTURE
    // (Not while the window's picture lives: its worlds keep the samples they were made with; it is made anew for
    // other ones when no game's world shows in it, GameSession::EnsureWindowPicture.)
    // (and, the same way, the switches the player's Dense Branch Shields and Lighting Prototype set: a game's own picture
    // may have left others, GameSession's read-back OpenPicture)
    if (!session.DrawsToWindow()) {
      render::gSceneSamples = ui::Looks().SceneSamples();
      render::denseBranchShields = ui::Looks().denseShields;
      render::SetLightPrototype(static_cast<render::LightPrototype>((std::min)(2, (std::max)(0, ui::Looks().lightPrototype))));
      render::legacyCampaignLook = ui::Looks().legacyCampaign;  // (the Legacy Campaign Look: taken at Open, per map)
      render::legacyCoreLook = ui::Looks().legacyMaps;          // (and the Legacy Map Look)
    }
#endif
    ui::TakeWantedCard();  // (once, before the first picture)
    if (backdrop) backdrop->Begin(ui::Looks().vulkan, ui::Looks().textureDetail, windowed && directWindow, ui::Looks().lightPrototype,
                                  ui::Looks().TextureStreamingSide());
  };
  // The front end's state. A new one is made when a game is left (the original makes a new state
  // for every change between front end and game, FA exe 0x885de0).
  auto front = std::make_unique<ui::UserState>(&vfs, cfg);
  // The original game's profiles taken over, once: ours did not exist yet. Written at once, so
  // ours exists from now on (and every later state reads it); a file that cannot be taken over
  // leaves a fresh start (the game's profile dialog), and the reason in the log.
  if (firstStart && !importFrom.empty()) {
    std::string why;
    const std::string source = hostfs::DisplayPath(importFrom);
    if (!hostfs::IsFile(importFrom)) {
      Logf(LogLevel::Info, "moho64ui: no preferences of the original game to take over (%s)", source.c_str());
    } else if (const int taken = ui::ImportPreferences(front->L(), importFrom, &why)) {
      Logf(LogLevel::Info, "moho64ui: preferences: %d profile(s) taken over from %s (names, options, key bindings; that file is left as it is)",
           taken, source.c_str());
      ui::SavePreferencesOf(front->L());
    } else {
      Logf(LogLevel::Warning, "moho64ui: the original game's preferences were not taken over (%s: %s): a fresh start", source.c_str(), why.c_str());
      ui::AddMenuNotice("The original game's profile and settings could not be taken over (%s): this is a fresh start.", {why});
    }
  }
  bool ok = front->Boot();
  // The display mode (the Options menu's "Primary Adapter", DisplayMode). The original fills the
  // menu's lists at the start (StartupHelpers::SetupPrimaryAdapterSettings, FA exe 0x8d21e0, and
  // SetupSecondaryAdapterSettings 0x8d26d0, after the device is made, 0x8d0e81): "Windowed" and the
  // screens' modes, or only "Command Line Override" when its command line chose the mode. Here
  // --fullscreen, or --size with --window, chose it; otherwise the player's option does, as the
  // original's device takes it at the start (CScApp::CreateDevice 0x8d0370). A full screen is a
  // screen's own size, so each screen has that one mode (the original's text, "2560x1440(240)"),
  // and the window opens on the screen chosen (the original's device took adapter 0 only).
  // MOHO64UI_SCREENS=2560x1440@240,1920x1080@60 (tests without a window): those screens, side by
  // side, in place of the PC's; MOHO64UI_SECOND_HEAD=1: the Secondary Adapter lists the screens.
  // [head2] The Secondary Adapter lists the other screens (on a PC with two or more: keymap.cpp
  // SetupSecondaryAdapterSettings) where the second head's world can be shown: the renderer's picture in the window
  // (built with it, a window, not --gdi), whose second window draws it (the renderer's answer to ui request 48: Direct3D
  // 12 and Vulkan both). Not probed here: the second window is made only once a second head is chosen; should it not
  // open, the log says why and head 1 shows its interface without the world (GameSession::UseSecondWindow). INFERRED rule
  // (ours): the original lists adapter 1's modes whenever the PC has one.
  ui::DisplayMode& display = ui::Display();
  display.overridden = windowed && modeGiven;
  display.secondHeadShown = std::getenv("MOHO64UI_SECOND_HEAD") != nullptr && std::string(std::getenv("MOHO64UI_SECOND_HEAD")) == "1";
#ifdef MOHO64UI_WORLD_PICTURE
  if (windowed && directWindow) display.secondHeadShown = true;
#endif
  display.screens.clear();
  if (const char* fake = std::getenv("MOHO64UI_SCREENS")) {
    int x = 0;
    for (std::string rest = fake; !rest.empty();) {
      const size_t comma = rest.find(',');
      const std::string one = rest.substr(0, comma);
      rest = comma == std::string::npos ? std::string() : rest.substr(comma + 1);
      ui::DisplayScreen s;
      if (std::sscanf(one.c_str(), "%dx%d@%d", &s.width, &s.height, &s.rate) < 2 || s.width < 1 || s.height < 1) continue;
      s.x = x, x += s.width;
      display.screens.push_back(s);
    }
  } else {
    for (const ui::Window::Screen& w : ui::Window::Screens()) {
      ui::DisplayScreen s;
      s.x = w.x, s.y = w.y, s.width = w.width, s.height = w.height, s.rate = w.rate;
      display.screens.push_back(s);
    }
  }
  if (display.screens.empty()) {  // (no window system to ask: the main screen as ScreenSize has it, else 1920x1080)
    ui::DisplayScreen s;
    s.width = 1920, s.height = 1080;
    ui::Window::ScreenSize(&s.width, &s.height);
    s.rate = ui::Window::RefreshRate();
    display.screens.push_back(s);
  }
  for (size_t i = 0; i < display.screens.size(); ++i) {
    const ui::DisplayScreen& s = display.screens[i];
    Logf(LogLevel::Info, "moho64ui: screen %d: %dx%d at %d,%d, %d pictures a second%s", static_cast<int>(i + 1), s.width, s.height, s.x,
         s.y, s.rate, i == 0 ? " (the main one)" : "");
  }
  if (ok) {
    const ui::DisplayScreen& mainScreen = display.screens[0];
    const std::string native = std::to_string(mainScreen.width) + "," + std::to_string(mainScreen.height) + "," + std::to_string(mainScreen.rate);
    // The player's choices as kept (none: the main screen's mode, the list's default; and "disabled")
    std::string primary = native, secondary = "disabled";
    if (front->RunString("local o = import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {} "
                         "moho64ui_start_adapters = {tostring(o.primary_adapter or ''), tostring(o.secondary_adapter or '')}",
                         "=(display mode at start-up)")) {
      lua_State* L = front->L();
      lua_getglobal(L, "moho64ui_start_adapters");
      if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, 1);
        if (lua_isstring(L, -1) && *lua_tostring(L, -1)) primary = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_rawgeti(L, -1, 2);
        if (lua_isstring(L, -1) && *lua_tostring(L, -1)) secondary = lua_tostring(L, -1);
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
      lua_pushnil(L);
      lua_setglobal(L, "moho64ui_start_adapters");
    }
    const bool primaryWindowed = display.overridden ? !fullScreen : primary == "windowed";
    ui::SetupPrimaryAdapterSettings(front->L());
    ui::SetupSecondaryAdapterSettings(front->L());
    // A live window the command line left free: the player's choice (a profile that never chose
    // has the main screen's own mode, the list's default: a full screen there).
    // The screen a kept window's middle is on; the main screen without one (where a new window opens).
    auto keptScreen = [&display]() {
      if (!display.placeKept || !display.placeKnown) return 0;
      const int mx = display.placeX + display.windowedWidth / 2, my = display.placeY + display.windowedHeight / 2;
      for (size_t i = 0; i < display.screens.size(); ++i) {
        const ui::DisplayScreen& s = display.screens[i];
        if (mx >= s.x && mx < s.x + s.width && my >= s.y && my < s.y + s.height) return static_cast<int>(i);
      }
      return 0;
    };
    if (windowed && !modeGiven) {
      ui::ExecuteConsoleCommand(front->L(), "SC_PrimaryAdapter " + primary);
      fullScreen = display.request != ui::DisplayMode::kWindowed;
      // (ours, Chris 2026-11-13: the window opens where and as large as the player's last one, never under 1024x768)
      display.placeKept = true;
      ui::ReadWindowPlace(front->L());
      const ui::DisplayScreen& on = display.screens[static_cast<size_t>(fullScreen ? display.screen : keptScreen())];
      if (fullScreen) {
        width = on.width, height = on.height;
      } else {
        width = (std::min)((std::max)(display.windowedWidth, 1024), on.width);
        height = (std::min)((std::max)(display.windowedHeight, 768), on.height);
      }
      display.request = ui::DisplayMode::kNone;
      front->SetHeadSize(width, height);
      cfg.width = width, cfg.height = height;
      Logf(LogLevel::Info, "moho64ui: display mode at the start (the player's option): %s %dx%d%s", fullScreen ? "full screen" : "a window of",
           width, height, fullScreen ? (" on screen " + std::to_string(display.screen + 1)).c_str() : "");
    }
    // The Secondary Adapter: the original opens a second head on that screen, both heads in full screen
    // (CScApp::CreateDevice 0x8d0712: secondary_adapter not "disabled" (0x8d0721..0x8d0755) and primary_adapter not
    // "windowed" (0x8d075a..0x8d0793); the second head added at 0x8d07e8, its mode from secondary_adapter, 0x8d08b3;
    // both full screen, 0x8d082e / 0x8d0838). Decided once here, as the original makes its device once (the option is
    // restart = true): a second head when the PC has 2 screens or more and the Secondary Adapter names one of them
    // other than the primary's; it is that screen's own size (a full screen here never switches the screen's mode).
    // Else one head, and the log says which condition failed (docs/ui-dualscreen.md 3.2). Ours, on purpose unlike the
    // original (Chris, 2026-11-28: "Yes lift the rule"; docs/ui-dualscreen.md part 4): also beside a WINDOWED primary
    // (our full screens are borderless windows, not the original's exclusive full-screen heads). A windowed primary's
    // screen is the one its kept place's middle is on (Windows.Main.x / y / width / height, read above when this run
    // keeps its place), else the main screen (where a new window opens).
    const int primaryScreen = primaryWindowed ? keptScreen() : display.screen;
    // Without a window no second window opens: one head unless MOHO64UI_HEADS=2 (tests: MOHO64UI_HEAD1_SIZE=WxH, else
    // head 0's size). The test window (--second-window / MOHO64UI_SECOND_WINDOW=WxH): head 1 a framed window of that
    // size on the primary's screen, whatever the option and the primary.
    const int second = ui::ScreenOfModeKey(secondary, 1);
    display.secondScreen = -1;
    display.heads = 1;
    display.secondWindowTest = false;
    std::string noSecond;  // (why there is none, when the option asks for one)
    std::string word = secondary;
    for (char& c : word) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (word == "DISABLED" || word == "OVERRIDDEN") {
    } else if (second < 0) {
      noSecond = "the Secondary Adapter names no screen (" + secondary + ")";
    } else if (display.screens.size() < 2) {
      noSecond = "the PC has one screen";
    } else if (second >= static_cast<int>(display.screens.size())) {
      noSecond = "the Secondary Adapter's screen " + std::to_string(second + 1) + " is not there";
    } else if (second == primaryScreen) {
      noSecond = primaryWindowed ? "the Secondary Adapter names the screen of the primary's window"
                                 : "the Secondary Adapter names the primary's own screen";
    } else {
      display.secondScreen = second;
      if (!windowed) noSecond = "the Secondary Adapter names screen " + std::to_string(second + 1) + ", but there is no window";
    }
    auto sizeOf = [](const char* text, int* w, int* h) {
      return text && std::sscanf(text, "%dx%d", w, h) == 2 && *w > 0 && *h > 0;
    };
    const char* testWindow = !secondWindowArg.empty() ? secondWindowArg.c_str() : std::getenv("MOHO64UI_SECOND_WINDOW");
    int w1 = 0, h1 = 0;
    if (windowed && testWindow && sizeOf(testWindow, &w1, &h1)) {
      display.heads = 2, display.secondWindowTest = true, display.secondWidth = w1, display.secondHeight = h1;
      Logf(LogLevel::Info, "moho64ui: a second head: a framed window of %dx%d on the primary's screen (the test window)", w1, h1);
    } else if (!windowed && std::getenv("MOHO64UI_HEADS") && std::string(std::getenv("MOHO64UI_HEADS")) == "2") {
      if (!sizeOf(std::getenv("MOHO64UI_HEAD1_SIZE"), &w1, &h1)) w1 = width, h1 = height;
      display.heads = 2, display.secondWidth = w1, display.secondHeight = h1;
      Logf(LogLevel::Info, "moho64ui: a second head of %dx%d without a window (MOHO64UI_HEADS=2)", w1, h1);
    } else if (display.secondScreen >= 0 && windowed) {
      const ui::DisplayScreen& s = display.screens[static_cast<size_t>(display.secondScreen)];
      display.heads = 2, display.secondWidth = s.width, display.secondHeight = s.height;
      Logf(LogLevel::Info,
           "moho64ui: a second head: full screen on screen %d, %dx%d at %d pictures a second (its world view's picture waits "
           "for the renderer's second window: its interface only)",
           display.secondScreen + 1, s.width, s.height, s.rate);
    }
    if (display.heads < 2 && !noSecond.empty()) Logf(LogLevel::Info, "moho64ui: no second head: %s", noSecond.c_str());
    cfg.heads = display.heads, cfg.head1Width = display.secondWidth, cfg.head1Height = display.secondHeight;
    front->SetSecondHead(cfg.heads, cfg.head1Width, cfg.head1Height);
  }
  // The player's options take effect at the start, as in the original (its app start-up runs
  // /lua/options/optionslogic.lua's Apply: StartupHelpers::OPTIONS_Apply, FA exe 0x8c6cf0, called
  // at 0x8cf81f): every option's `set` with its saved value (sound volumes, the camera's shake,
  // the program's own looks). INFERRED: the argument (startup = true).
  if (ok && !front->RunString("import('/lua/options/optionslogic.lua').Apply(true)", "=(options at start-up)"))
    Logf(LogLevel::Warning, "moho64ui: the options could not be applied at the start");
  // (The window's frame rate at the start is the player's "Frame Rate" option, set by the Apply
  // above; the game's own Vertical Sync and Frametime skip their `set` at the start.) The game's
  // Anti-Aliasing skips its `set` at the start too, the original taking it when it makes its
  // device: here from the saved options (4 when there are none, as the hook's default).
  if (ok && !front->RunString("local o = import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {} "
                              "ConExecute('SC_AntiAliasingSamples ' .. tostring(o.antialiasing or 4))",
                              "=(anti-aliasing at start-up)"))
    Logf(LogLevel::Warning, "moho64ui: the anti-aliasing option could not be read at the start");
  // (the flight's session described in the front end's state, its scenario run there as a launch's is: once; a PC
  // without SETONS_R falls back to Dusk, GameSession::FollowMenuMode)
  if (ok && menuFlight) menuFlight->Describe(front->L());
  beginBackdrop();
  if (ok && o.stage != "userinit") ok = front->StartMainScript();
  // The game's own command line with /map <name> or /scenario <file> (after "--"): that map is
  // started at once, without the front end, as the original's start-up does (FA exe 0x8ce480:
  // /lua/SinglePlayerLaunch.lua's StartCommandLineSession(map, false), 0x8ce2a0). A campaign's
  // operation by name: `-- /map X1CA_001 /diff 2 /faction 1`. When it cannot start, the original
  // shows "Unable to launch %s:\n%s" and ends; here it is logged and the front end comes up.
  std::string commandLineMap;
  for (size_t i = 0; i + 1 < o.gameArgs.size(); ++i) {
    std::string a = o.gameArgs[i];
    for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (a == "/map" || a == "/scenario") commandLineMap = o.gameArgs[i + 1];
  }
  if (ok && o.stage == "frontend" && !commandLineMap.empty()) {
    lua_State* L = front->L();
    const int top = lua_gettop(L);
    lua_getglobal(L, "import");
    lua_pushstring(L, "/lua/SinglePlayerLaunch.lua");
    bool started = lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1);
    if (started) {
      lua_pushstring(L, "StartCommandLineSession");
      ui::GetHostTable(L, -2);
      lua_pushstring(L, commandLineMap.c_str());
      lua_pushboolean(L, 0);
      started = lua_pcall(L, 2, 0, 0) == 0;
    }
    if (!started) {
      Logf(LogLevel::Error, "moho64ui: Unable to launch %s: %s", commandLineMap.c_str(), lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
      ui::AddMenuNotice("The map %s could not be launched.", {commandLineMap});
      commandLineMap.clear();
    }
    lua_settop(L, top);
  }
  // (A game started at once, by --session as by /map, has no front end first: its loading screen
  // would destroy a main menu still opening, whose scripts then touch what is gone.)
  if (ok && o.stage == "frontend" && commandLineMap.empty() && sessionIn.empty()) ok = front->StartFrontEnd();
  if (!o.luaFile.empty()) {  // debugging aid: a Lua file of your own, run before the frames (it may fork threads)
    if (auto code = hostfs::ReadFile(o.luaFile)) front->RunString(*code, "@" + o.luaFile);
    else Logf(LogLevel::Error, "cannot read %s", o.luaFile.c_str());
  }
  if (const auto* screen = front->ui().GetFrame(0); !ok && windowed && filesFound && (!screen || screen->children().empty())) {
    // (a player's start: until 2026-12-24 the window opened all the same, on an empty screen without a word. A menu with
    // a mistake in it that shows something all the same is left to the player.)
    Logf(LogLevel::Error, "moho64ui: the game's interface did not come up (above): the program ends");
    TellPlayer(unreadable, true, false);
    return 1;
  }
  if (ok && !sessionIn.empty()) {  // start a game at once from a recorded configuration (what --session-out wrote)
    lua_State* L = front->L();
    std::string why;
    if (!PushGameConfigFile(L, sessionIn, &why) || !session.Launch(L, -1, &why)) {
      Logf(LogLevel::Error, "moho64ui: --session %s: %s", sessionIn.c_str(), why.c_str());
      ok = false;
    }
    lua_settop(L, 0);
  }
  // When a game has been launched, its interface gets a state of its own: the session's start
  // script, the rules, the root frame and the main script again, then the in-game interface.
  // The front end's state stays as it is and is no longer shown.
  std::unique_ptr<ui::UserState> game;
  ui::UserState* shown = front.get();
  // The heads' sizes the state shown has now, for the states made next (a window may have been resized).
  auto takeHeadSizes = [&]() {
    cfg.width = shown->ui().pixelWidth(), cfg.height = shown->ui().pixelHeight();
    if (cfg.heads >= 2 && shown->ui().pixelWidth(1) > 0) cfg.head1Width = shown->ui().pixelWidth(1), cfg.head1Height = shown->ui().pixelHeight(1);
  };
  // (the old front end stays shown when a new one does not come up: its preferences are older than the game's, which
  // are on the disk by then, and must not be written over them at the program's end)
  bool frontStale = false;
  // A new front end, its main menu up (after a game is left, or when a launch did not load).
  auto freshFrontEnd = [&]() {
    if ((wantBackdrop == 1 || (wantBackdrop < 0 && windowed)) && !noWorld) {
      session.menuBackdrop = nullptr;
      backdrop.reset();
      backdrop = std::make_unique<ui::Backdrop>(&vfs, backdropMode());
      backdrop->SetShaderCache(shaderCache);
      cfg.backdrop = backdrop.get();
      if (front) front->SetBackdrop(backdrop.get());  // (it stays when the new one does not come up)
      session.menuBackdrop = backdrop.get();
      beginBackdrop();  // (the game's picture is gone: the samples may follow the option again)
    }
    auto fresh = std::make_unique<ui::UserState>(&vfs, cfg);
    if (fresh->Boot() && fresh->StartMainScript() && fresh->StartFrontEnd()) {
      front = std::move(fresh);
      shown = front.get();
      frontStale = false;
      if (o.luaAgain && !o.luaFile.empty()) {  // (--lua-again: the test's file in this front end too)
        Logf(LogLevel::Info, "moho64ui: --lua-again: %s runs in the new front end", o.luaFile.c_str());
        if (auto code = hostfs::ReadFile(o.luaFile)) front->RunString(*code, "@" + o.luaFile);
        else Logf(LogLevel::Error, "cannot read %s", o.luaFile.c_str());
      }
    } else {
      Logf(LogLevel::Error, "moho64ui: the front end did not come up again");
      frontStale = true;
    }
  };
  int loadingDrawn = 0;  // frames the loading screen drew while the world loaded (the window's)
  auto loadingSince = std::chrono::steady_clock::now();
  // The game's state as the loading thread made it (GameSession::prepareInterface): made, its rules in it and
  // /lua/SessionInit.lua run, as the original's "Map loader" task does them (func_WorldSessionUserLoad 0x885de0: the
  // session's user Lua state 0x885ec9, its functions registered 0x885f37..0x885f8a, the rules exported into it
  // 0x885ff2, SessionInit.lua 0x88603e), so that the frame the load ends in runs only the scripts the original runs on
  // its main thread (DoInitializing 0x88c3f0: StartGameUI 0x88c4ad, the setup's beat 0x88c507, StopLoadingDialog,
  // CreateGameInterface). Written there, read here after the worker's wait (FinishLoad).
  struct Prepared {
    std::unique_ptr<ui::UserState> state;
    bool up = false;
    double stateMs = 0, rulesMs = 0, bootMs = 0, aheadMs = 0, compiledMs = 0, coversMs = 0;  // (its parts' times, for the log)
    int compiled = 0, covers = 0;  // (the game screen's scripts compiled ahead, the covers decoded)
  } prepared;
  // The game's interface is started over two frames or more in the window (ours, only about time;
  // MOHO64UI_START_ONE_FRAME=1: in one, as before): in the first its state is taken, SetupUI, StartGameUI, the setup's sync and the first beat
  // begun (on the beats' thread), the loading screen still shown; in the next the loading screen goes and the game's
  // screen is made (StopLoadingDialog, CreateGameInterface) and beat 1's sync given. The original's order is kept
  // (DoInitializing 0x88c3f0: StartGameUI 0x88c4ad, the setup's beat 0x88c507, StopLoadingDialog 0x88c577,
  // CreateGameInterface 0x88c5cd), with a frame between its beat and StopLoadingDialog: the game's state runs no frame
  // in between (it is not shown: none of its script threads, input or syncs), the beats are held (HoldBeats), and the
  // front end's loading screen draws on, as it drew while the world loaded. The second half comes once the first beat
  // is through (1-2 frames at 4K: its tick and the simulation's collection, 15-25 ms, no longer in a frame). (The
  // loading screen's tips' thread asks WorldIsLoading, false from the load's end: it may end a frame sooner. INFERRED:
  // nothing else of FAF's loading screen or gamemain.lua waits on those frames.) Without a window both halves run in
  // one frame.
  std::unique_ptr<ui::UserState> starting;  // between the two: the game's state, its screen not made yet
  // The session's picture opened while its interface is up already: given to it (it had none, or was made without).
  auto pictureIfDue = [&] {
    session.OpenPictureIfDue();
    if (ui::WorldSource* world = session.world())
      for (ui::UserState* state : {game.get(), starting.get()})
        if (state && state->config().world != world) state->SetWorld(world);
  };
  bool startingUp = false;
  bool aheadDue = false;  // (the beats behind the loading screen still to be begun once the first is through)
  std::function<void()> finishGameInterface;
  // A session's state made and booted (the loading thread's work, or this thread's when it did not do it): its rules,
  // the category functions in front of the engine's, then /lua/SessionInit.lua.
  auto makeGameState = [&vfs, &session](ui::UserState::Config gameCfg, Sim* sim, const std::vector<std::string>& uids,
                                        const std::string& sessionMods, Prepared* out) {
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const auto t0 = Clock::now();
    gameCfg.modUids = uids;
    gameCfg.liveSim = sim;  // (its bindings are those of a session's state; the rest of the session's links come at the hand-over)
    gameCfg.gameVersion = sim ? sim->gameVersion : 0;  // (GetVersion: the session's own, a replay's as recorded)
    out->state = std::make_unique<ui::UserState>(&vfs, gameCfg);
    const auto t1 = Clock::now();
    bool up = session.LoadInterfaceRules(out->state->L(), sim, uids, sessionMods);
    if (up) ui::InstallUnitCategoryFunctions(out->state->L());
    const auto t2 = Clock::now();
    out->up = up && out->state->Boot();
    out->stateMs = ms(t0, t1), out->rulesMs = ms(t1, t2), out->bootMs = ms(t2, Clock::now());
  };
  // A network game's links for the game's state: SessionIsMultiplayer, and its side of the game (GetSessionClients and
  // so the disconnect dialog, EjectSessionClient, chat, game speed, the waiting and desync dialogs).
  auto linkNetwork = [&session](ui::UserState::Config& gameCfg) {
    gameCfg.multiplayer = session.networkGame();
    gameCfg.net = session.netLink();
  };
  // An Aheadable game's first beats before its screen (GameSession::RunAhead, aheadInLoad): in a window only.
  // (MOHO64UI_AHEAD=0: no beats behind the loading screen; =1: those beats also without a window, for tests)
  auto aheadWanted = [&]() {
    static const char* aheadMode = std::getenv("MOHO64UI_AHEAD");
    return session.Aheadable() && (aheadMode ? std::string(aheadMode) != "0" && (windowed || std::string(aheadMode) == "1") : windowed);
  };
  auto startGameInterface = [&]() {
    if (game) return;
    // A launch loads the original's way (its session states, WLD_Frame 0x88cae0): the
    // frame after the launch call, the game's loading screen in the front end's own state
    // (DoPreload 0x88bee0); then the world loads on the worker thread while the front end goes
    // on drawing it (the faction's movie, the tips). Headless (tests): the load is waited for at
    // once, and the loading screen has exactly one frame (its scripts run once) before the game.
    if (session.LoadDue()) {
      if (backdrop) backdrop->Stop();  // (nothing else draws a world while one loads)
      // (A jump back held, GameSession::Rewind: the same replay again behind the picture held. The front end is the
      // one from before the game, neither stepped nor drawn: no loading screen in it, and its preferences, older than
      // the game's, are not written (the game's were, by rewind); the size is the game's (rewind's cfg); the
      // PreGameData file stays the replay's own.)
      const bool held = session.Rewinding();
      if (!held) {
        takeHeadSizes();
        if (!frontStale) ui::SavePreferencesOf(front->L());  // (DoPreload writes the preferences first: the game's state reads them)
      }
      texturePrefetch.Join();  // (long done: nothing else reads the file system's list while it changes)
      paintingsAhead.Join();
      ui::EndTexturePrefetch();
      if (!held) {
        vfs.SetMemoryFile(kGamePrefsPath, ui::PreGameDataText(front->L(), session.LoadingMapFolder()));  // (the rules read it)
        if (!front->StartLoadingScreen()) Logf(LogLevel::Warning, "moho64ui: the loading screen did not come up");
        session.NoteLoadingScreen();
      }
      // The game's state is made on the loading thread once the simulation has started (its configuration as this
      // thread's now: a copy, nothing of this thread's is touched there). MOHO64UI_STATE_HERE=1: on this thread at the
      // end of the load, as before.
      prepared = Prepared{};
      if (std::getenv("MOHO64UI_STATE_HERE") == nullptr) {
        ui::UserState::Config gameCfg = cfg;
        gameCfg.bootScript = "/lua/SessionInit.lua";
        gameCfg.launchSession = nullptr;
        gameCfg.launchNetworkSession = nullptr;
        gameCfg.launchReplay = [&session](lua_State* L, const std::string& file, std::string* why) { return session.AskReplay(L, file, why); };
        linkNetwork(gameCfg);
        session.prepareInterface = [&prepared, &vfs, makeGameState, gameCfg](Sim* sim, const std::vector<std::string>& uids,
                                                                             const std::string& sessionMods) {
          makeGameState(gameCfg, sim, uids, sessionMods, &prepared);
          // Also here, ahead of the frame the load ends in (ours, only about time): the game screen's scripts compiled
          // (interface_scripts.h), then the state's collection of what its making left (the rules' copy: a full
          // collection of some 35 MB fell inside that frame, 8-17 ms).
          auto t0 = std::chrono::steady_clock::now();
          if (prepared.state && prepared.up)
            prepared.compiled = prepared.state->PrecompileScripts(ui::kGameInterfaceScripts, std::size(ui::kGameInterfaceScripts));
          prepared.compiledMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          t0 = std::chrono::steady_clock::now();
          if (prepared.state) lua_setgcthreshold(prepared.state->L(), 0);
          prepared.aheadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          // And the factions' "IN TRANSIT" covers decoded (FAF's StopLoadingDialog lays the profile's LoadingFaction's
          // over the screen, gamemain.lua: 4-6 ms in the game's first frame at 4K; draw.h DecodeTexturesAhead); our own
          // cover is asked for by the loading screen itself, ui/data/hook/lua/ui/game/gamemain.lua).
          t0 = std::chrono::steady_clock::now();
          const std::vector<std::string> covers = vfs.FindFiles("/textures/ui/common", "*_load.dds");
          ui::DecodeTexturesAhead(&vfs, covers);
          prepared.covers = static_cast<int>(covers.size());
          prepared.coversMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        };
      } else {
        session.prepareInterface = nullptr;
      }
      // Those beats on the loading thread, while the map still opens (GameSession::aheadInLoad; Chris, 2026-11-07: the
      // start held past the load no more). MOHO64UI_AHEAD_IN_LOAD=0: after the load, as before (RunAhead below).
      static const bool aheadAfterLoad = [] {
        const char* v = std::getenv("MOHO64UI_AHEAD_IN_LOAD");
        return v && std::string(v) == "0";
      }();
      session.aheadInLoad = !held && !aheadAfterLoad && aheadWanted();
      session.BeginLoad();
      loadingDrawn = 0, loadingSince = std::chrono::steady_clock::now();
      if (!windowed) session.WaitForWorker();
      return;
    }
    if (startingUp) {  // (the second half once the first beat is through: a frame or two, the loading screen shown)
      if (session.BeatRunning()) return;
      if (aheadDue) {  // (then the beats up to the commander's arrival, still behind the loading screen: GameSession::Aheadable)
        aheadDue = false;
        session.FinishFirstBeat();
        session.RunAhead(ui::GameSession::kAheadTicks);
        return;
      }
      if (session.RunningAhead()) return;
      finishGameInterface();
      return;
    }
    session.ServeLoad();
    if (!session.Loading() || !session.LoadDone()) return;
    // (MOHO64UI_LONG_FRAMES: the start's parts, for the log of its long frame)
    auto lap = [t = std::chrono::steady_clock::now()](const char* what) mutable {
      const auto now = std::chrono::steady_clock::now();
      ui::LongFrames().Note(what, std::chrono::duration<double, std::milli>(now - t).count());
      t = now;
    };
    {
      std::string why;
      const bool finished = session.FinishLoad(&why);
      lap("(start: the session's load finished)");
      if (!finished) {  // (the original: "map %s failed. aborting session.", back to the front end)
        Logf(LogLevel::Error, "moho64ui: the game did not load: %s; back to the front end", why.c_str());
        ui::AddMenuNotice("The game could not start: %s.", {why});
        prepared = Prepared{};  // (made before the session's end: its categories are the session's)
        if (!sessionIn.empty() || !commandLineMap.empty()) ok = false;  // (the run's own game: its exit code says so)
        session.End();
        freshFrontEnd();
        return;
      }
      Logf(LogLevel::Info, "moho64ui: the world loaded in %.2f s; the loading screen drew %d frames meanwhile",
           std::chrono::duration<double>(std::chrono::steady_clock::now() - loadingSince).count(), loadingDrawn);
    }
    session.WaitForWorker();  // (no Lua state is made while a beat runs: the engine's rule)
    if (backdrop) backdrop->Stop();  // the game has its own picture of the world
    lap("(start: the beat waited for, the menu's background stopped)");
    // (A new state is made for the size the head has NOW: the window may have been resized. Held, a jump back: the
    // game's size as it was left; a resize meanwhile reaches the new state when it is first shown, run_window.cpp.)
    if (!session.Rewinding()) takeHeadSizes();
    ui::UserState::Config gameCfg = cfg;
    gameCfg.bootScript = "/lua/SessionInit.lua";
    gameCfg.modUids = session.modUids();
    gameCfg.launchSession = nullptr;
    gameCfg.launchNetworkSession = nullptr;
    gameCfg.launchReplay = [&session](lua_State* L, const std::string& file, std::string* why) { return session.AskReplay(L, file, why); };
    gameCfg.liveSim = session.sim();
    linkNetwork(gameCfg);
    gameCfg.waitForBeat = [&session]() { session.WaitForWorker(); };
    gameCfg.readyViews = session.readyViews();
    gameCfg.groundHeight = [&session](float x, float z) { return session.TerrainHeight(x, z); };
    gameCfg.surfaceHeight = [&session](float x, float z) { return session.SurfaceHeight(x, z); };
    gameCfg.beatRunning = [&session]() { return session.BeatRunning(); };
    gameCfg.syncsOwed = [&session]() { return session.SyncsOwed(); };
    gameCfg.gameTime = [&session]() { return session.PictureTick() * 0.1; };
    gameCfg.commandSource = session.commandSource();
    gameCfg.ownArmy = session.OwnArmy();
    gameCfg.world = session.world();
    gameCfg.pace = &session.pace;
    gameCfg.timeline = session.timeline();  // (a replay's timeline; nullptr in a game played)
    gameCfg.gameMoments = [&session](bool start) { return session.GameMoments(start); };  // (the score screen's)
    gameCfg.watchMoment = [&session](uint32_t tick, const std::string& name, std::string* why) { return session.AskWatchMoment(tick, name, why); };
    if (prepared.state) {  // (made on the loading thread: given the session's links)
      Logf(LogLevel::Info,
           "moho64ui: the game's state was made on the loading thread: the state %.0f ms, its rules %.0f ms, %s %.0f ms (then %d "
           "of the game screen's scripts compiled, %.0f ms; a collection, %.0f ms; %d covers decoded, %.0f ms)",
           prepared.stateMs, prepared.rulesMs, gameCfg.bootScript.c_str(), prepared.bootMs, prepared.compiled, prepared.compiledMs,
           prepared.aheadMs, prepared.covers, prepared.coversMs);
      prepared.state->LinkSession(gameCfg);
      lap("(start: the game's state taken)");
    } else {
      makeGameState(gameCfg, session.sim(), session.modUids(), session.sessionMods(), &prepared);
      prepared.state->LinkSession(gameCfg);
      lap("(start: the game's state made here, its rules, SessionInit.lua)");
    }
    starting = std::move(prepared.state);
    bool startUp = prepared.up;  // (the game's state came up so far: its boot, SetupUI, StartGameUI)
    prepared = Prepared{};
    startUp = startUp && starting->StartMainScript();
    lap("(start: SetupUI)");
    startUp = startUp && starting->StartGame();
    lap("(start: StartGameUI)");
    if (!startUp) {  // (an interface mod with a mistake in it is enough: back to the menu, as when the load fails. The beats would run on
                     // with nobody to take their syncs, behind a screen with nothing on it. The original: not looked at)
      Logf(LogLevel::Error, "moho64ui: the in-game interface did not come up; back to the front end");
      ui::AddMenuNotice("The game could not start: %s.", {"its screen could not be made; a mod with a mistake in it can be the cause"});
      starting.reset();  // (before the session's end: its categories are the session's)
      if (!sessionIn.empty() || !commandLineMap.empty()) ok = false;  // (the run's own game: its exit code says so)
      session.End();
      freshFrontEnd();
      return;
    }
    // The setup's own sync first (the original's beat 0: before the game's screen; the campaign's
    // Sync.CampaignMode is in it, which the screen's making reads), then beat 1.
    const std::vector<std::string> setup = session.TakeSetupSync();
    Logf(LogLevel::Debug, "moho64ui: the setup's sync: %zu table(s), before the game's screen", setup.size());
    for (const std::string& sync : setup) starting->DeliverSync(sync);
    static const bool oneFrame = std::getenv("MOHO64UI_START_ONE_FRAME") != nullptr;
    // (not when they ran in the load: the session's tick is theirs already, AheadRanTo)
    const bool ahead = aheadWanted() && !session.AheadRanTo();
    if ((windowed && !oneFrame) || ahead) {  // (the game's screen in the next frame: see `starting')
      session.StartFirstBeat();
      lap("(start: the setup's sync, the first beat begun)");
      session.HoldBeats(true);
      startingUp = true;
      aheadDue = ahead;
      return;
    }
    session.RunFirstBeat();
    lap("(start: the setup's sync, the first beat)");
    finishGameInterface();
  };
  // (the second half of startGameInterface)
  finishGameInterface = [&]() {
    auto lap = [t = std::chrono::steady_clock::now()](const char* what) mutable {
      const auto now = std::chrono::steady_clock::now();
      ui::LongFrames().Note(what, std::chrono::duration<double, std::milli>(now - t).count());
      t = now;
    };
    if (startingUp) {
      session.FinishFirstBeat();
      session.HoldBeats(false);
      startingUp = false;
      lap("(start: the first beat waited for)");
    }
    // The front end's loading screen goes here, just before the game's StopLoadingDialog (0x88c577). Ours, INFERRED:
    // that it stays up until then (through SetupUI, StartGameUI and the setup's beat of the game's own state, and the
    // frames between the two halves); the original runs those in one DoInitializing step, so its one frame shows no
    // difference.
    if (!session.Rewinding()) front->EndLoadingScreen();  // (a jump back held put up none)
    lap("(start: the loading screen gone)");
    game = std::move(starting);
    // (a window resized since this state was made told the front end only: its screen is laid out for the size of now)
    if (!session.Rewinding())
      for (int head = 0; head < 2; ++head)
        if (const int w = shown->ui().pixelWidth(head), h = shown->ui().pixelHeight(head);
            w > 0 && h > 0 && game->ui().pixelWidth(head) > 0 && (w != game->ui().pixelWidth(head) || h != game->ui().pixelHeight(head)))
          game->ui().Resize(head, w, h);
    Logf(LogLevel::Info, "moho64ui: the in-game interface is up");
    shown = game.get();
    // The simulation is already there when the interface's state comes up, so loading ends at
    // once: the game's screen is made (CreateGameInterface) BEFORE beat 1's sync reaches its
    // scripts, as in the original (DoInitializing 0x88c3f0 runs the setup's "beat 0" at
    // 0x88c507, then StopLoadingDialog and CreateGameInterface; beat 1 and on come after). An
    // operation's opening cinematic comes in beat 1's sync (Sync.NISMode 'on': gamemain.NISMode
    // asks the main world view, which CreateGameInterface makes). The setup's own sync went
    // to the scripts above, before the screen (TakeSetupSync).
    // (the first beats ran behind the loading screen: the tick the screen comes at, for gamemain's StartupSequence,
    // ui/data/hook/lua/ui/game/gamemain.lua)
    if (session.AheadRanTo()) game->RunString("moho64ui_aheadTick = " + std::to_string(session.AheadRanTo()), "=host");
    if (session.loadedGame()) game->RunString("moho64ui_loadedGame = true", "=host");
    game->GameLoaded();
    lap("(start: CreateGameInterface)");
    game->DropPrecompiledScripts();
    for (const std::string& sync : session.TakePendingSync()) game->DeliverSync(sync);
    if (const std::string state = session.TakeSavedState(); !state.empty()) ui::RestoreSavedInterface(game->L(), state);
    lap("(start: the first beat's sync)");
    // (the start's times: how long from the launch call to the game's screen, and how much of it came after the load)
    if (!session.Rewinding())
      Logf(LogLevel::Info, "moho64ui: the game's screen comes %.2f s after the launch call: the load %.2f s, then %.2f s more (at tick %u)",
           session.LaunchToLoadEnd() + session.SinceLoadEnd(), session.LaunchToLoadEnd(), session.SinceLoadEnd(), session.tick());
    if (!gameLuaFile.empty()) {  // a Lua file of your own, run in the game's state (tests, looking around)
      if (auto code = hostfs::ReadFile(gameLuaFile)) game->RunString(*code, "@" + gameLuaFile);
      else Logf(LogLevel::Error, "cannot read %s", gameLuaFile.c_str());
    }
    // A network game: READY to the others now that the screen is up (the original's DoInitializing ends so,
    // 0x88c664); its beats wait for theirs. (After the test's Lua file, so that a test may stop it first.)
    session.NetReady();
    session.onSync = [&game](const std::string& sync) { game->DeliverSync(sync); };
    session.takeOrders = [&game]() { return ui::TakeOrders(game->L()); };
  };
  // A script has asked to leave the game (ExitGame) or to start it over (RestartSession): done
  // here, between two frames. Leaving: the game's interface and the session go, and a new front
  // end comes up with its main menu, as after the program's start. Starting over: the same
  // launch again; its interface comes up as it did the first time.
  //
  // The replay timeline's jump back (GameSession::Rewind; MOHO64UI_REWIND_RELOAD=1: as a restart, below): the frame it
  // is asked in is read back as the picture the window holds; in the next the game's interface goes (its preferences
  // written) and the replay starts over behind that picture, no front end made anew (the one from before the game is
  // only the state shown until the new interface is there, never stepped or drawn: RunWindow's `held`).
  bool rewindDue = false;  // (asked; waits for the picture to be read back)
  // The new interface's time behind the picture held (its frames' seconds). Its opening is FAF's: StopLoadingDialog
  // lays the "IN TRANSIT" cover over the screen, fading it from 1.5 s to 3.5 s of its frames' time, then slides the
  // panels in (InitialAnimations: 3 x 0.15 s; gamemain.lua). At the beat, what is left of those 4 s is run at once
  // behind the picture, in frames of 0.25 s with no beat between them, so that the player comes back to the game as
  // it was, not to a cover fading out (a jump whose run ahead is shorter than that). Ours; INFERRED from those scripts.
  double heldUiSeconds = 0;
  constexpr double kHeldOpeningSeconds = 5.0;
  auto finishRewind = [&]() {
    const double had = heldUiSeconds;
    int frames = 0;
    if (game)
      while (heldUiSeconds < kHeldOpeningSeconds) game->Frame(0.25), heldUiSeconds += 0.25, ++frames;
    Logf(LogLevel::Info, "moho64ui: the jump back: the picture held goes (the new interface had %.2f s of frames behind it, %d more of 0.25 s now)",
         had, frames);
    heldUiSeconds = 0;
    session.EndRewind();
  };
  auto rewind = [&]() {
    session.WaitForWorker();
    takeHeadSizes();  // (the heads' sizes now: the new state's)
    if (game) ui::SavePreferencesOf(game->L());
    shown = front.get();
    game.reset();
    sounds.StopAll();
    std::string why;
    if (session.Rewind(&why)) return;
    Logf(LogLevel::Error, "moho64ui: the replay could not be started over: %s", why.c_str());
    ui::AddMenuNotice("The replay could not be started over: %s.", {why});
    session.End();
    Logf(LogLevel::Info, "moho64ui: the game is left: back to the front end");
    freshFrontEnd();
  };
  auto leaveOrRestart = [&]() {
    if (session.Loading() || startingUp) return;  // (asked while a launch loads: kept until its game runs)
    if (rewindDue) {
      if (!session.running()) {
        rewindDue = false;
      } else if (session.PictureFrozen()) {
        rewindDue = false;
        rewind();
      }
      return;
    }
    int request = ui::TakeSessionRequest();
    if (!request || !session.running()) return;
    if (request == 2 && session.JumpBackDue()) {
      session.FreezePicture();
      if (session.PictureFrozen()) rewind();
      else rewindDue = true;
      return;
    }
    session.WaitForWorker();  // (the game's state goes and a new one may come: not while a beat runs)
    takeHeadSizes();  // (the heads' sizes now)
    if (game) ui::SavePreferencesOf(game->L());  // (what the game changed: the next front end reads the file)
    shown = front.get();
    game.reset();
    sounds.StopAll();
    if (request == 3) {
      // (ours: the score screen's "watch this moment", GameSession::AskWatchMoment. The game ends, a front end's
      // state is made anew as for a restart, and the game's replay is launched in it; the session then runs ahead
      // to the moment. When the replay cannot start the menu comes up and says why in its notice line.)
      const std::string file = session.TakeWatchReplay();
      session.End();
      Logf(LogLevel::Info, "moho64ui: the game is left for its replay: %s", file.c_str());
      auto fresh = std::make_unique<ui::UserState>(&vfs, cfg);
      if ((frontStale = !(fresh->Boot() && fresh->StartMainScript())) == false) front = std::move(fresh), shown = front.get();
      std::string why = "it has none";
      if (!file.empty() && session.LaunchReplay(front->L(), file, &why)) return;
      Logf(LogLevel::Error, "moho64ui: the game's replay could not be opened: %s", why.c_str());
      ui::AddMenuNotice("The game's replay could not be opened: %s.", {why});
      freshFrontEnd();
      return;
    }
    if (request == 4) {  // (a saved game chosen in the game: GameSession::AskLoad; a front end made anew, as for a restart)
      session.End();
      Logf(LogLevel::Info, "moho64ui: the game is left for a saved game");
      auto fresh = std::make_unique<ui::UserState>(&vfs, cfg);
      if ((frontStale = !(fresh->Boot() && fresh->StartMainScript())) == false) front = std::move(fresh), shown = front.get();
      std::string why;
      if (session.LaunchSaved(front->L(), &why)) return;
      Logf(LogLevel::Error, "moho64ui: the saved game could not be loaded: %s", why.c_str());
      ui::AddMenuNotice("The saved game could not be loaded: %s.", {why});
      freshFrontEnd();
      return;
    }
    if (request == 2) {
      // (The loading screen comes up in a front end's state made anew: the old one stood still
      // through the game, its first loading screen's script threads asleep in it, and at the
      // size the window had then.)
      auto fresh = std::make_unique<ui::UserState>(&vfs, cfg);
      if ((frontStale = !(fresh->Boot() && fresh->StartMainScript())) == false) front = std::move(fresh), shown = front.get();
      std::string why;
      if (session.Relaunch(&why)) {
        Logf(LogLevel::Info, "moho64ui: the game starts over");
        return;
      }
      Logf(LogLevel::Error, "moho64ui: the game could not be started over: %s", why.c_str());
      ui::AddMenuNotice("The game could not be started over: %s.", {why});
    }
    session.End();
    Logf(LogLevel::Info, "moho64ui: the game is left: back to the front end");
    freshFrontEnd();
  };
  sounds.SetGround([&session] { return session.SoundMap(); });  // (the echo of the place)
  // The world's sounds are heard from where the game's camera is.
  auto listen = [&]() {
    float eye[3], focus[3], right[3], zoom = 0;
    if (game && ui::CameraListener(game->L(), eye, focus, right, &zoom)) sounds.SetListener(eye, focus, right, zoom);
  };
  // The graphics device lost for good (GameSession::ServeDevice: no device could be made again, or the map could not
  // be opened again; the renderer's request 71 B, point 4): the program closes in order. One sentence for the player,
  // in the log and, where there is a window, in a message box (as the missing shader compiler's above); the loops
  // end after this frame and what follows them runs as at any end (the preferences written, the session's lines).
  session.closeProgram = [&ok](const std::string& sentence, const std::string& shown) {
#ifdef _WIN32
    std::fprintf(stderr, "moho64ui: %s\n", sentence.c_str());
#endif
    Logf(LogLevel::Error, "moho64ui: %s", sentence.c_str());
    ui::EndFrames();  // (no frame comes while the box is open: not a freeze)
    TellPlayer(shown, windowed, true);  // (a headless run has nobody to read a dialog)
    ok = false;  // (the run's exit code says so)
    ui::RequestExit();
  };
  session.rescueGame = [&]() -> std::string {
    return game ? ui::RescueGame(game->L(), [&session] { session.FinishSave(true); }) : std::string();
  };
  int done = 0;
  if (windowed) {  // live: real time, the mouse, until the window is closed (or for --frames frames)
    // The world is shown by the renderer in the game's window itself, the interface laid over it
    // on the card (no picture read back and copied again): the renderer track's way, with Chris's
    // go-ahead (2026-10-15). --gdi: the old way (see directWindow).
    ui::WindowHooks hooks;
    if (directWindow) {
      hooks.opened = [&](void* handle) {
        session.window = handle;
        // (the window's picture, the window still hidden: the menus' map begun behind it. The main menu was made before the
        // graphics device was known: a first start on graphics built into the processor is put on Low here, before any world)
        session.OpenWindowPicture([&] {
          if (front) front->RunString("pcall(function() import('/moho64ui/lua/firstadvice.lua').StartLow() end)", "=(first start)");
        });
        pictureIfDue();   // (a game loaded before the window: its map begun behind it too)
      };
      hooks.direct = [&]() { return session.DrawsToWindow(); };
      hooks.present = [&](const ui::SoftwareTarget& layer, const ui::IntRect& changed) { session.PresentToWindow(layer, changed); };
      hooks.waitForFrame = [&]() { session.WaitForNextFrame(); };
      hooks.between = [&](std::chrono::steady_clock::time_point until) { session.CatchBeat(until); };
      // [head2] The second head's window: the renderer's second window on the window's picture (GameSession)
      hooks.secondOpened = [&](void* handle, int w, int h) { return session.UseSecondWindow(handle, w, h); };
      hooks.secondOn = [&]() { return session.SecondWindowOn(); };
      hooks.secondLayer = [&](const ui::SoftwareTarget& layer, const ui::IntRect& changed) { session.GiveSecondLayer(layer, changed); };
      hooks.secondDrawn = [&]() { return session.SecondWindowDrawnLastFrame(); };
      hooks.secondCapture = [&](const std::string& path) { return session.CaptureSecondWindow(path); };
      hooks.secondClosing = [&]() { session.CloseSecondWindow(); };
      // The game's beats on a thread of their own, the window showing the world meanwhile
      // (MOHO64UI_BEATS_HERE=1: on this thread, as before).
      session.beatsOnThread = std::getenv("MOHO64UI_BEATS_HERE") == nullptr;
      // The interface, input and camera run during a beat too (the original's way: its interface
      // reads copies, not the running simulation): what asks the simulation every frame answers
      // from copies taken between beats, the rest waits for the beat (UserState::LiveSim;
      // MOHO64UI_BEAT_LOG=1 names each wait). MOHO64UI_SHOW_ONLY_DURING_BEATS=1: frames during a
      // beat only show the picture, as before.
      if (std::getenv("MOHO64UI_SHOW_ONLY_DURING_BEATS") != nullptr) hooks.busy = [&]() { return session.running() && session.BeatRunning(); };
      hooks.clock = [&](double seconds) { session.AdvanceClock(seconds), session.MoveShown(seconds); };
    }
    // (the window's title while the picture is made anew after the graphics device was lost: GameSession::ServeDevice)
    hooks.prefsStale = [&]() { return frontStale && !game; };
    hooks.title = [&](std::function<void(const std::string&)> setTitle) { session.windowTitle = std::move(setTitle); };
    hooks.catchingUp = [&]() { return session.CatchingUp(); };
    hooks.framePeriod = [&]() { return session.MenuFramePeriod(); };  // (the menu's flight: at most 60 frames a second)
    // (the hold ends at the top of the frame after the one its beat was reached in: that frame still showed the picture)
    hooks.held = [&]() {
      if (session.RewindArrived()) finishRewind();
      return session.Rewinding();
    };
    hooks.statsLines = [&](std::vector<std::string>* lines) { session.StatsLines(lines); };
    hooks.frameGenerationOn = [&]() { return session.FrameGenerationOn(); };
    // (The window's frame thread is not pinned to the big-cache processors, where the sim's beat thread is: tried on
    // 2026-11-04 with a switch MOHO64UI_PIN_FRAME, it LOST, 11.20 -> 16.40 ms a frame in the middle at 4K, the two
    // threads sharing that half; docs/ui-benchmarks.md. The switch went on 2026-11-12, docs/ui-switches.md.)
    done = ui::RunWindow([&]() -> ui::UserState& { return *shown; }, width, height, o.frames,
                         [&](double seconds, ui::SoftwareTarget& target) {
                           // (MOHO64UI_LONG_FRAMES: the host step's parts, for the log of a long frame)
                           ui::LongFrameLog& longFrames = ui::LongFrames();
                           auto timed = [&](const char* what, auto&& f) {
                             MOHO_ZONE("ui: host step");  // (its name as the zone's text)
                             MOHO_ZONE_TEXT(what, std::strlen(what));
                             ui::FramePartScope part(what);  // (the freeze watch, user/events.h)
                             if (longFrames.thresholdMs <= 0) return f();
                             const auto t0 = std::chrono::steady_clock::now();
                             f();
                             longFrames.Note(what, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                           };
                           session.InterfaceRendered();  // (what the interface's drawing handed to the card is this frame's)
                           // (the graphics device lost: where the window's picture shows the frame it asks after
                           // showing it, PresentToWindow; here for the pictures read back, --gdi and a window whose
                           // picture would not open: between the interface's drawing, which drew them, and the next)
                           if (!session.DrawsToWindow()) session.ServeDevice();
                           timed("(host: the picture opened)", pictureIfDue);
                           if (session.Loading()) ++loadingDrawn;
                           timed("(host: the sounds)", [&] {
                             listen();
#ifdef _WIN32
                             sounds.SetMinimized(session.window && IsIconic(static_cast<HWND>(session.window)));
#endif
                             sounds.SetRemastered(ui::Looks().remasteredSounds);
                             sounds.SetPlace(ui::Looks().placeEcho);
                             sounds.Update(static_cast<float>(seconds));
                           });
                           if (session.Rewinding()) {
                             // A jump back held: the new interface's scripts get their frames as before (not drawn, no
                             // input) once it is there, and the host's note goes over the picture held.
                             if (game) timed("(host: the game's interface stepped, held)", [&] { game->Frame(seconds), heldUiSeconds += seconds; });
                             session.DrawHeld(target);
                           } else if (!game && !session.Loading() && !startingUp) {
                             session.WaitForWorker(), session.DrawStatus(target);  // the host's notice, until the game's interface is there
                           }
                           timed("(host: leave or restart)", [&] { leaveOrRestart(); });
                           timed("(host: the loading screen or the game's interface started)", [&] { startGameInterface(); });
                           if (!windowCapture.empty() && session.DrawsToWindow()) {
                             // (MOHO64UI_CAPTURE_FRAME: the game's frame it is taken at, 300 unless given; the
                             // first front end's too, before any game)
                             static const int captureAt = std::getenv("MOHO64UI_CAPTURE_FRAME") ? std::atoi(std::getenv("MOHO64UI_CAPTURE_FRAME")) : 300;
                             if (!game && !gameSeen && !session.Loading() && ++frontFrames == captureAt) session.CaptureWindow(windowCapture + "_front.png");
                             // (the main menu's flight at battle ticks: MOHO64UI_MENUFLIGHT_CAPTURES=600,1500,2050 gives
                             // <prefix>_flight_<tick>.png for each, its first loop)
                             if (menuFlight && !game && !session.Loading()) {
                               static std::vector<int> flightAt = [] {
                                 std::vector<int> at;
                                 const char* list = std::getenv("MOHO64UI_MENUFLIGHT_CAPTURES");
                                 for (const char* c = list; c && *c;) {
                                   at.push_back(std::atoi(c));
                                   c = std::strchr(c, ',');
                                   if (c) ++c;
                                 }
                                 return at;
                               }();
                               for (int& t : flightAt)
                                 if (t > 0 && menuFlight->loops() == 0 && menuFlight->tick() >= static_cast<uint32_t>(t) &&
                                     menuFlight->state() == ui::MenuFlight::State::Running) {
                                   session.CaptureWindow(windowCapture + "_flight_" + std::to_string(t) + ".png");
                                   Logf(LogLevel::Info, "moho64ui: the menu's flight captured at tick %u", menuFlight->tick());
                                   t = 0;
                                   break;
                                 }
                             }
                             if (game && ++capturedFrames == captureAt) session.CaptureWindow(windowCapture + "_game.png"), gameSeen = true;
                             if (!game && gameSeen && !session.Rewinding() && ++menuFrames == 300) session.CaptureWindow(windowCapture + "_menu.png");
                             if (!game && session.Loading() && ++loadingFrames == 90) session.CaptureWindow(windowCapture + "_loading.png");
                             // (a jump back of the replay timeline, either way: its 30th frame, its first past half of
                             // the run ahead, and the 30th after its beat)
                             if (session.JumpingBack()) {
                               if (++jumpFrames == 30) session.CaptureWindow(windowCapture + "_jump_start.png");
                               if (!jumpHalf && session.JumpBackPercent() >= 50) session.CaptureWindow(windowCapture + "_jump_half.png"), jumpHalf = true;
                               jumpedFrames = 1;
                             } else if (jumpedFrames > 0 && ++jumpedFrames == 31) {
                               session.CaptureWindow(windowCapture + "_jump_there.png");
                             }
                           }
                           // LAST: a beat it starts on its own thread runs beside nothing more of
                           // this frame that touches the simulation (only the picture is shown).
                           timed("(host: the game's beats)", [&] { session.Advance(seconds); });
                         },
                         fullScreen, hooks);
    // The window closed while a game still loads (2026-11-09, the review): the launch is dropped first. With beats in
    // the load its thread parks until a frame serves it, and no frame comes any more, so the wait below never ended:
    // the program stayed on without a window, the preferences were not written, a launcher's .bat never returned.
    session.closing = true;
    if (session.Loading()) session.End();
    session.WaitForBeat();  // (a beat still on its thread at the end: done before anything looks at the game again)
    if (done < 0) {
      ok = false;
      std::string why;
#if defined(MOHO64UI_WORLD_PICTURE) && !defined(_WIN32)  // (Windows draws with Direct3D: a missing Vulkan would not be the reason)
      why = render::gfx::NoVulkanReason();  // (issue 15: a card without a driver is named here)
#endif
      if (!why.empty()) Logf(LogLevel::Error, "moho64ui: %s", why.c_str());
      for (const char* before : {" There is an ", " (it is not", " if NVIDIA's"})  // (the box is as wide as its longest line)
        if (const size_t at = why.find(before); at != std::string::npos) why[at] = '\n';
      TellPlayer("FA Remastered cannot start: its window could not be opened.\n\n" + (why.empty() ? std::string() : why + ".\n\n") +
                     "The log names the cause:\n" + ui::RunLogFile(), true, false);
    }
  } else {
    // Without a window each frame is 1/60 s of the game, as fast as the frames go. MOHO64UI_REAL_TIME=1 (tests): at
    // most 60 frames a second of the PC's clock, each the time since the last (at most 0.25 s, as a window's), so the
    // beats come as in a live window (a network game over a link with latency: TASK_netlat).
    static const bool realTime = std::getenv("MOHO64UI_REAL_TIME") != nullptr;
    using Clock = std::chrono::steady_clock;
    auto last = Clock::now();
    if (realTime) {
#ifdef _WIN32
      timeBeginPeriod(1);  // (sleeps of a millisecond, as the window's)
#endif
      Logf(LogLevel::Info, "moho64ui: without a window, at the PC's clock (MOHO64UI_REAL_TIME)");
    }
    // The frame watchdog (2026-11-12, the review of 2026-11-09, section 6: "a frame over 100 ms goes unnoticed in
    // tests"): each frame's own work is timed by the PC's clock, the interface's frame (its scripts, the program's
    // per-frame work, the world's picture where one is made) and what is done for the interface round a beat (the
    // beats' step less the simulation's own time). A frame over 100 ms is logged, and the run's end says how many
    // there were and the longest. Loads are not in it: the game's start and its end are steps of their own below, and
    // a game's first five frames (the world's picture opens in them: 5 s in a run that reads it back) are logged as
    // such and not counted.
    // A run without a window only: a window's long frames are MOHO64UI_LONG_FRAMES' (run_window.cpp). The lab's
    // suite reads the lines (long_frames.sh).
    int longFrames = 0, gameFrom = -1000;
    bool wasInGame = false;
    double longestFrameMs = 0;
    const double longMs = ui::LongFramesVariable() > 0 ? ui::LongFramesVariable() : 100.0;  // (MOHO64UI_LONG_FRAMES=<ms>: that)
    auto msBetween = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    for (; done < o.frames && !ui::ExitRequested(); ++done) {
      ui::NoteFrame();  // (the freeze watch, user/events.h)
      ui::LuaSampleFrameStart();  // (MOHO64UI_LUA_SAMPLE: a wait's gap not given to the script that waited)
      ui::NoteFramePart("a frame's work round the interface (a game's start or end, the beats)");
      double seconds = 1.0 / 60.0;
      if (realTime) {
        const auto now = Clock::now();
        seconds = (std::min)(0.25, std::chrono::duration<double>(now - last).count());
        last = now;
      }
      if (session.RewindArrived()) finishRewind();
      if (session.Rewinding() && game) heldUiSeconds += seconds;
      const auto frameFrom = Clock::now();
      {
        ui::FramePartScope part("the interface's frame");
        if (!(session.Rewinding() && !game)) shown->Frame(seconds);  // (a jump back held: not the front end from before)
      }
      const double frameMs = msBetween(frameFrom, Clock::now());
      // (--menu-flight: the main menu's battle while no game is there, as the window's menu would show it; its end
      // starts it over at once, nothing to cover)
      if (menuFlight && !game && !session.Loading() && !session.running() && !startingUp) {
        using FS = ui::MenuFlight::State;
        if (menuFlight->state() == FS::Idle) menuFlight->Begin();
        menuFlight->WaitLoaded();  // (its load waited for: these frames go faster than the PC's clock, a test's waits count them)
        menuFlight->Advance(seconds, true);
        if (menuFlight->state() == FS::Ended) menuFlight->Restart();
      }
      const auto beatsFrom = Clock::now();
      const double simBefore = ui::Times().simBeats;
      session.Advance(seconds);
      const double roundBeatMs = (std::max)(0.0, msBetween(beatsFrom, Clock::now()) - (ui::Times().simBeats - simBefore) * 1000.0);
      const bool inGame = static_cast<bool>(game);
      if (inGame && !wasInGame) gameFrom = done;
      wasInGame = inGame;
      if (frameMs + roundBeatMs > longMs) {
        const bool first = inGame && done - gameFrom <= 5;
        if (!first) ++longFrames, longestFrameMs = (std::max)(longestFrameMs, frameMs + roundBeatMs);
        // (with MOHO64UI_LONG_FRAMES set: what ran long in it, as a window's long frames are told: the engine functions
        // the scripts called, the host's parts, a Lua collection; the six longest)
        std::string inIt;
        std::vector<ui::LongFrameLog::Entry>& notes = ui::LongFrames().notes;
        std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.ms > b.ms; });
        for (size_t i = 0; i < notes.size() && i < 6; ++i) {
          char one[200];
          std::snprintf(one, sizeof one, "%s%s %.0f", i ? ", " : "; in it: ", notes[i].Text().c_str(), notes[i].ms);
          inIt += one;
        }
        Logf(LogLevel::Info, "moho64ui: a long frame: %.0f ms (frame %d: the interface's frame %.0f ms, round the beat %.0f ms%s)%s", frameMs + roundBeatMs,
             done, frameMs, roundBeatMs,
             first ? "; a game's first frames, not counted" : inGame ? (session.Loading() ? "; a game loading" : "; in a game") : "; in the front end",
             inIt.c_str());
      }
      ui::LongFrames().notes.clear();  // (this frame's)
      listen();
      sounds.SetRemastered(ui::Looks().remasteredSounds);
      sounds.SetPlace(ui::Looks().placeEcho);
      sounds.Update(static_cast<float>(seconds));
      leaveOrRestart();
      startGameInterface();
      session.ServeDevice();  // (the frame's end: a picture drawn in it found the graphics device lost, GameSession::ServeDevice)
      if (realTime) std::this_thread::sleep_until(last + std::chrono::microseconds(16667));
    }
    Logf(LogLevel::Info, "moho64ui: long frames (over %.0f ms of the interface's work): %d, the longest %.0f ms", longMs, longFrames, longestFrameMs);
  }
  ui::EndFrames();  // (the freeze watch: what follows is the program's end, not a frame)
  if (o.frames) Logf(LogLevel::Info, "moho64ui: ran %d frames", done);
  // (the program closes: CScApp::Destroy writes the preferences; in a jump back held before the new interface is there,
  // the game's were written when it went, and the front end shown holds older ones)
  if (!(session.Rewinding() && !game) && !(frontStale && !game)) ui::SavePreferencesOf(shown->L());
  session.FinishSave();
  session.CloseReplayFile();  // (the program ends in a game: its replay is whole, its moments kept as at the game's end)
  for (const auto& line : session.Status()) Logf(LogLevel::Info, "moho64ui: session: %s", line.c_str());
  if (dumpUi) shown->ui().Dump();
  if (!screenshot.empty()) {  // draw the head once and save the picture
    const int shotW = shown->ui().pixelWidth(), shotH = shown->ui().pixelHeight();  // (a window may have been resized)
    ui::SoftwareTarget target(shotW > 0 ? shotW : width, shotH > 0 ? shotH : height);
    if (backdrop && !game && !backdrop->Direct()) {  // the background's first picture takes a moment: ask for it, then wait
      shown->ui().Render(shown->L(), target, 0);
      backdrop->WaitUntilReady(30.0);
      target.Clear(0xff000000u);
    }
    shown->ui().Render(shown->L(), target, 0);
    if (!game) session.DrawStatus(target);
    {  // the mouse pointer where the mouse is (a live window leaves it to the system)
      std::string texture;
      int hotX = 0, hotY = 0;
      bool hidden = false;
      if (ui::CurrentCursor(shown->L(), &texture, &hotX, &hotY, &hidden) && !hidden && !texture.empty()) {
        const ui::Image& image = ui::LoadTexture(&vfs, texture);
        if (image.valid()) {
          const ui::HeadScale& s = ui::ScaleOfHead(0);
          float x = shown->ui().mouseX * s.x - static_cast<float>(hotX), y = shown->ui().mouseY * s.y - static_cast<float>(hotY);
          target.DrawImage(image, {0, 0, static_cast<float>(image.width), static_cast<float>(image.height)},
                           {x, y, x + static_cast<float>(image.width), y + static_cast<float>(image.height)}, 0xffffffffu);
        }
      }
    }
    if (target.SavePng(screenshot)) Logf(LogLevel::Info, "moho64ui: screenshot %s", screenshot.c_str());
    else Logf(LogLevel::Error, "moho64ui: cannot write %s", screenshot.c_str());
  }
  ui::EndCardList();
  ui::StopRetestWatcher();  // (its thread may still write a line: stopped while the log is there)
  // (the report bundle's first part: what the player did last, in the log of every run that ends in order; ours)
  ui::LogLastEvents("the program ends", 200);
#ifdef MOHO64UI_WORLD_PICTURE
  render::LogFlush();  // (a line the renderer was half-way through printing on this thread: into the log now)
#endif
  ui::ReportStubCalls();
  ui::LuaSampleReport();
  if (o.listBindings) ui::ListBindings();
  return ok ? 0 : 1;
}
