// The user Lua state: the state the game's interface scripts run in (/lua/ui, /lua/maui, ...).
//
// The original creates it at application start and runs /lua/userInit.lua in it. Its interface
// manager then makes the root frame of each head and enters the interface through
// /lua/ui/uimain.lua: SetupUI() first, then StartSplashScreen() or StartFrontEndUI() (and
// StartGameUI() when a session starts). Script threads of this state are stepped once per frame:
// WaitFrames is coroutine.yield.
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/log.h"
#include "script/lua.hpp"
#include "script/script_handle.h"
#include "sim/sim_view.h"

namespace moho {
class Sim;
struct ReclaimableView;
class Vfs;
class ScriptState;
class ThreadScheduler;
}  // namespace moho
namespace moho::net {
class LobbyCore;
}

namespace moho::ui {

class WorldSource;
class BackdropSource;
class CardBackdrop;
class ReplayTimelineSource;
struct GamePace;
struct WorldLine;
struct WorldScene;
struct WorldRangeGroup;
struct WorldMeshView;
struct WorldDecal;
struct WorldGhost;
class UiManager;
namespace sound {
class SoundSystem;
}

// The renderer's suggested settings for this card (Config::suggestedPreset; WorldPicture::PresetSuggestion): the option keys'
// values (remaster_preset, texture_level, shadow_quality), the reason in words; [speedtest] pending (the card's speed test under
// way: ask again), cardMs / cardMsNow (about how long the card takes for the world's picture with the preset suggested / the
// one set, milliseconds; below 0: not known).
struct PresetAdvice {
  int preset = -1, textureLevel = 0, shadowQuality = 3;
  std::string reason;
  bool pending = false;
  float cardMs = -1, cardMsNow = -1;
};

// One client of a network game (GetSessionClients, CWldUiInterface 0x88d540: name, uid, connected, ping, quiet, local,
// authorizedCommandSources, ejectedBy).
struct SessionClient {
  std::string name;
  int uid = 0;
  bool connected = true, local = false;  // (connected: not ejected by this program, CClientBase::NoEjectionPending 0x53c960)
  double ping = 0, quiet = 0;
  std::vector<int> sources;    // 0-based command sources (the scripts get them 1-based)
  std::vector<int> ejectedBy;  // 0-based clients that asked to eject it (CollectEjecters 0x53cc60; 1-based to the scripts)
  int maxSP = 50;              // FAF's exe's field (0x1291178: client+0xd4, message 57)
};

// What a network game has for its interface since the last frame (NetGameLink::TakeEvents), in the original's order
// of arrival; each goes to the game's scripts as the original hands it over.
struct NetEvents {
  int waiting = 0;  // 1: the provider's StartWaitingDialog (DoPostInitializing 0x88c72d), -1: StopWaitingDialog (0x88c781)
  std::vector<std::pair<uint32_t, std::vector<std::string>>> desyncs;  // uimain.ShowDesyncDialog(beat, names) (0x895434)
  std::vector<std::pair<int, int>> speeds;  // uimain.NoteGameSpeedChanged(client + 1, rate) (0x83d670)
  std::vector<std::pair<std::string, std::string>> chats;  // gamemain.ReceiveChat(name, message) (0x83ebd0); bytes: SerializeLua
  std::vector<std::string> disconnects;  // "<LOC Engine0002>%s disconnected." to the console (0x88b9d0)
  std::vector<std::string> notes;  // ours, to the console after those: which parts of the state a desync touched
};

// A network game's side for its interface state (the host's: GameSession over net/beat_exchange_net.h).
class NetGameLink {
 public:
  virtual ~NetGameLink() = default;
  virtual std::vector<SessionClient> Clients() = 0;  // in the session's client order (GetSessionClients)
  virtual void Eject(int client) = 0;                 // 0-based, not the local one (EjectSessionClient's checks are its own)
  virtual void SendChat(const std::vector<int>& clients, const std::string& message) = 0;  // 0-based; SerializeLua bytes
  virtual void RequestSpeed(int rate) = 0;            // SetGameSpeed
  virtual NetEvents TakeEvents() = 0;
  // moho64ui_NetTestForTests: "freeze" (from now on this program sends and hears nothing, as one that stopped
  // answering), "corrupt" (its checksum of `beat` changed: a desync; with `arg` a part's name, that part of its state
  // line too, the state itself left as it is), "move" (at `beat` the unit of army `arg` with the lowest id is moved a
  // quarter of a unit on this copy only: a true desync of that army's units), "draw" (at `beat` one random number more
  // is drawn on this copy: a true desync of the random stream). GameSession::NetTestSwitch.
  virtual void TestSwitch(const std::string& what, uint32_t beat, const std::string& arg) = 0;
};

// The units' views the beats' thread took right after a beat (the host's GameSession: UnitViews with the focus army's
// recon, on that thread, ~1.9 ms a beat of the frames' thread at 3,000 units late in replay 42, measured 2026-12-04), for
// that beat's sync. `fresh` is true only while the host gives that beat's sync (GameSession::FinishBeat: the simulation
// has not changed since, and the next beat has not begun); RefreshUserUnits takes them then, once, and swaps each view
// with the interface's old one of the same unit, so the engine's next fill reuses those views' strings and lists. Any
// other sync (a beat run here, a jump of the timeline, the first beat, the setup's sync, a second sync given at once)
// asks the simulation itself, as before.
struct ReadyUnitViews {
  std::vector<UnitView> views;
  const Sim* sim = nullptr;  // the simulation they were taken from
  uint32_t tick = 0;         // its tick then (after the beat)
  int reconArmy = 0;         // each view's `recon` is for this army (1-based; 0: none, an observer's)
  bool fresh = false;
  // The units' states the interface wants copied at that sync (RefreshUnitCopies), read on the beats' thread too
  // (2026-12-12: 0.7 ms a beat of the frames' thread at 2,800 units): `asked` is what the interface expects to need at
  // the next sync, by rising id, written at each sync; `states` those units' as the beat left them, in the same order.
  // A unit the interface needs and did not ask for is read at the sync, as all were before.
  struct Asked {
    uint32_t id = 0;
    bool restrictions = false;  // it builds: what it may not build too
  };
  struct State {
    uint32_t id = 0;
    bool there = false;         // UnitStateOf's answer
    bool restrictions = false;  // `restricted` was read
    UnitStateView state;
    std::vector<std::string> restricted;  // UnitRestrictedBlueprints
  };
  std::vector<Asked> asked;
  std::vector<State> states;
  // The units that went with their upgrade made, as (old id, new id) in the order they went (sim/sim_view.h
  // UpgradeHandOvers, Sim::collectUpgrades; ui request 98): taken between beats with each beat's sync
  // (GameSession::TakeBeatSync), only while there is an interface to give it to, and emptied by RefreshUserUnits,
  // which hands a selected one's place in the selection and its control groups to the unit it became.
  std::vector<std::pair<uint32_t, uint32_t>> handOvers;
  // The unit inspector's unit (the debugger's step B, moho64ui_DescribeUnit): `describeAsked` the unit the interface
  // wants described after the next beat on the beats' thread (0xffffffff: none; written by the interface, taken when a
  // beat starts there), `described` that unit's DescribeUnitText as the last such beat left it (empty: not there),
  // of unit `describedId` at tick `describedTick`. So the panel follows its unit while beats run back to back.
  uint32_t describeAsked = 0xffffffffu;
  uint32_t describedId = 0xffffffffu;
  uint32_t describedTick = 0;
  std::string described;
  bool describedThere = false;  // (false: the unit was not there after that beat: gone)
};

class UserState {
 public:
  struct Config {
    // The game version this state's GetVersion() names ("1.5.<it>", ScriptState::gameVersion): a game's interface the
    // session's own (Sim::gameVersion: a replay the one it was recorded with); 0, the front end's: the version new
    // games are made with (NewGameVersion, 3840 since 2026-11-04; Chris: the menus show it too).
    int gameVersion = 0;
    std::vector<std::string> hookDirs;  // the init file's `hook` table
    std::vector<std::string> protocols;  // the init file's `protocols` table (the schemes OpenURL may open)
    std::vector<std::string> modUids;   // active mods (their /hook folders apply to this state too)
    std::vector<std::string> gameArgs;  // the game's own command line, as GetCommandLineArg sees it
    std::string prefsFile;              // our preferences file (main.cpp: --prefs or the default); empty = memory only
    std::string originalPrefsFile;      // the original game's own (FAF's) preferences file, only ever read (main.cpp)
    std::string sessionFile;            // where a launched game's configuration is written; empty = to the log
    std::function<std::string()> sessionFileNow;  // the same for the game launched now, when set (one file per game)
    // Starts a session from the game configuration table at stack index `config` when the lobby
    // launches a game; false with the reason for the script's LaunchFailed. Unset: nothing starts.
    std::function<bool(lua_State* L, int config, std::string* why)> launchSession;
    // The same from a network lobby (a connector with peers): the lobby's network goes to the game (CLobby::LaunchGame
    // 0x7c38c0 makes the client manager over the lobby's connector); `lobby` is the lobby's network side. Unset: such
    // a launch fails.
    std::function<bool(lua_State* L, int config, net::LobbyCore* lobby, std::string* why)> launchNetworkSession;
    // Starts a single-player session (LaunchSinglePlayerSession: the campaign's operations) from
    // FAF's single-player table at stack index `info`; false with the reason. Unset: none starts.
    std::function<bool(lua_State* L, int info, std::string* why)> launchSinglePlayer;
    // The player's own files (replays, saved games): their folder (special_files.cpp), and the
    // host's replay hooks: start a session from a replay file (LaunchReplaySession; unset: none
    // can be started from this state) and the replay file of the game running or last played.
    std::string userDir;
    std::function<bool(lua_State* L, const std::string& file, std::string* why)> launchReplay;
    std::function<std::string()> currentReplay;
    std::function<void(const std::string& bytes)> replayCopied;  // (CopyCurrentReplay: the file's bytes as kept)
    // Saved games (GameSession::AskSave, AskLoad). Unset: this program saves and loads none.
    std::function<bool(const std::string& file, std::string sync, std::string state, std::function<void(bool, const std::string&)> done,
                       std::string* why)>
        saveGame;
    std::function<bool(lua_State* L, const std::string& file, std::string* code, std::string* why)> loadSavedGame;
    std::function<std::string()> otherFiles;   // whose files a refused replay or save was made with (GameSession::TakeOtherFiles)
    std::function<bool()> replayMapChanged;    // the running replay's map is not as it was recorded, once (TakeMapChanged)
    std::function<std::string()> replayFaf;    // the version of FAF the running replay was recorded with, once (TakeReplayFaf)
    std::function<std::string()> saveBlocked;  // why the running game cannot be saved (empty: it can)
    // The replay proof as it stands (the host's GameSession::ReplayProofNow: the game's fingerprint written beside its
    // replay, or a replay compared with it), pushed as moho64ui_ReplayProof("state")'s table (replay_timeline.cpp).
    // Unset: that function returns nil.
    std::function<void(lua_State* L)> replayProofState;
    // The game's warnings and errors by kind (the host's GameSession::GameWarnings, core/log.h LogTallyEntries): the game
    // running's, or the game played last's; for the report's warnings.txt (report.cpp). Unset: none.
    std::function<std::vector<LogTallyEntry>()> gameWarnings;
    // The window's next shown frame read back and handed to `got` as RGBA bytes (w * h * 4; empty when the renderer
    // read none back): the screenshot of the report by hand (report.cpp). False, and `got` never called, where the
    // program draws into no window. Unset: none.
    std::function<bool(std::function<void(const std::vector<uint8_t>& rgba, int w, int h)> got)> captureWindow;
    // Whether a launched game is loading (the front end's WorldIsLoading(); unset: never).
    std::function<bool()> worldLoading;
    // Which step of a load is running (moho64ui_LoadStep, for the loading screen's line: Chris, 2026-11-27, the
    // ideas' number 7): 1 the game's rules read, 2 the simulation started, 3 the interface's state made, 4 the game's
    // first beats, 5 the map's picture made ready; 0 while nothing loads. Unset: 0.
    std::function<int()> loadStep;
    // The main menu's flight as it stands, pushed as a table (moho64ui_MenuFlight, for tests: app/menu_flight.h
    // PushInfo); unset: moho64ui_MenuFlight returns nil.
    std::function<void(lua_State* L)> menuFlightInfo;
    // The graphics device's recovery, for tests (app/game_session.h: GameSession::AskDeviceRecovery and
    // PushDeviceState behind moho64ui_RecoverDevice and moho64ui_DeviceState); unset: both return nil.
    std::function<bool(const std::string& mode, std::string* why)> recoverDevice;
    std::function<void(lua_State* L)> deviceState;
    // For how many seconds the game's picture has been held while changed graphics settings are made ready (the
    // renderer's WorldPicture::SettingsHeld; 0: it is not), behind moho64ui_SettingsHeld; unset: 0.
    std::function<double()> settingsHeld;
    // The card's memory as the picture shown sees it (GameSession::CardMemoryNow; moho64ui_CardMemoryNow, the Options'
    // graphics-memory strip). Unset, or false from it: none known.
    std::function<bool(double* totalMB, double* budgetMB, double* usedMB)> cardMemoryNow;
    // The renderer's suggestion for this card (GameSession::SuggestedPreset; moho64ui_SuggestedPreset, the Options'
    // recommendation). Unset, or false from it: none known. [speedtest] `presetNow` the Remastered Preset set (for
    // cardMsNow); PresetAdvice below.
    std::function<bool(int presetNow, int streamingSide, float asUpscale, int asTemporal, PresetAdvice* advice)> suggestedPreset;  // (streamingSide, asUpscale, asTemporal: -1 the player's)
    // [speedtest] The card's speed test (GameSession::StartSpeedTest and the others; ui/REQUESTS.md 97): unset, start
    // false: none (no picture drawn into the window).
    std::function<bool()> startSpeedTest;
    std::function<void()> stopSpeedTest;
    std::function<std::string()> speedTestText;
    std::function<bool(const std::string& text)> setSpeedTest;
    // The scripts' clock (CurrentTime, GetSystemTimeSeconds) runs on while a frame's scripts run, as the
    // original's GetSystemTimer does (FA exe 0x955730, which both read): on in a live window; off in a test
    // run, whose clock goes in fixed frame steps.
    bool liveClock = false;
    int width = 1920, height = 1080;    // the head's size in pixels
    // The heads (root frames) the state makes at StartMainScript: 1, or 2 with the original's second head (its device's
    // head 1: DisplayMode::heads, main.cpp), head 1 then of head1Width x head1Height pixels.
    int heads = 1;
    int head1Width = 0, head1Height = 0;
    // The script that sets the state up: the front end's, or /lua/SessionInit.lua for the state
    // a game's interface runs in (the original makes a new state for every session, FA exe 0x885de0).
    std::string bootScript = "/lua/userInit.lua";
    // The running simulation a session's state looks at; nullptr for the front end's state. Read
    // it through UserState::LiveSim (it waits for a beat running on its own thread), never here.
    Sim* liveSim = nullptr;
    // Waits until no beat runs on the beats' thread (the host's; unset: they never do).
    std::function<void()> waitForBeat;
    // The units' views taken on the beats' thread for the beat whose sync is being given (the host's; nullptr: none;
    // ReadyUnitViews above).
    ReadyUnitViews* readyViews = nullptr;
    // The ground's height at a place of the map from the host's copy taken after each beat (asked
    // every frame: it does not wait for a beat); unset: none.
    std::function<float(float x, float z)> groundHeight;
    std::function<float(float x, float z)> surfaceHeight;  // (the same, or the water's surface where that is higher: the cameras')
    // Whether a beat runs on its own thread now (the host's; unset: never). What asks the
    // simulation every frame for something that can be a beat old answers from before it then.
    std::function<bool()> beatRunning;
    // How many beats' syncs are still to come before the one an order written now goes with (the host's
    // GameSession::SyncsOwed; unset: none).
    std::function<int()> syncsOwed;
    // The game's time with the frame's share of a beat, in seconds (the original's GameTimeSource,
    // 0x7a66a0: (beat + fraction) * 0.1; paused with the game, at its speed): the camera's game clock
    // (UseGameClock). Unset: there is no game.
    std::function<double()> gameTime;
    // A network game's side (the host's; nullptr: a local game, its one player): GetSessionClients, EjectSessionClient,
    // chat, game speed, the dialogs; and whether the game is a network one (SessionIsMultiplayer).
    NetGameLink* net = nullptr;
    bool multiplayer = false;
    // The command source the player's orders are written for (the focus army's first source).
    int commandSource = 0;
    // The army that source belongs to, 0-based (-1: none, a replay's viewer): SetFocusArmy's checks.
    int ownArmy = -1;
    // Where a session's world views get the world's picture from; nullptr: there is none.
    WorldSource* world = nullptr;
    // The running game's pace (the host's); nullptr: there is no game.
    GamePace* pace = nullptr;
    // The replay timeline's host side while a replay plays (the host's: its length, the moments, the jumps;
    // user/replay_timeline.h); nullptr otherwise.
    ReplayTimelineSource* timeline = nullptr;
    // The game's moments for its score screen (the host's GameSession::GameMoments: a replay's timeline, or a game
    // played scanned from its own replay once it is over; `start`: begin that scan now if it is not); unset, or
    // nullptr from it: none (user/replay_timeline.h, moho64ui_GameMoments).
    std::function<ReplayTimelineSource*(bool start)> gameMoments;
    // The score screen's "watch this moment" (the host's GameSession::AskWatchMoment; moho64ui_WatchMoment): the
    // game left for its own replay at that beat. Unset: there is none.
    std::function<bool(uint32_t tick, const std::string& name, std::string* why)> watchMoment;
    // What is shown where the front end plays its background film (the main menu's): a moving
    // picture of the host's; nullptr: nothing is shown there (the film itself is not decoded).
    BackdropSource* backdrop = nullptr;
    // Where a picture over the whole window may be drawn by the graphics card (the loading screen's film, the
    // "IN TRANSIT" cover; maui/world_source.h); nullptr: the controls draw them themselves.
    CardBackdrop* cardBackdrop = nullptr;
    // What plays the sounds the scripts ask for (the host's, one for all states); nullptr: nothing does.
    sound::SoundSystem* sound = nullptr;
  };

  UserState(Vfs* vfs, Config config);
  ~UserState();
  UserState(const UserState&) = delete;
  UserState& operator=(const UserState&) = delete;

  bool Boot();             // /lua/userInit.lua
  // The window's close button or Alt+F4: the game's own question whether to quit (uimain.ShowEscapeDialog(true), the
  // original's 0x8cdaa0 -> 0x83d340; the script asks nothing with the player's option Quick Exit). False: it could not ask.
  bool AskToQuit();
  bool StartMainScript();  // the root frames, then uimain.SetupUI()
  bool StartFrontEnd();    // uimain.StartFrontEndUI()
  // The game's loading screen in the front end's own state, as the original's DoPreload shows it
  // (FA exe 0x88bee0, the frame after a launch): its root frames' controls destroyed (the original
  // makes new root frames there, 0x84cc50; ours stay, emptied), uimain.SetupUI and
  // uimain.StartGameUI (the game script's provider) again, then provider:StartLoadingDialog().
  // EndLoadingScreen: the game's own state takes over (DoInitializing 0x88c4ad); the loading
  // screen's controls go, and this state's provider with them (the session's replaces it, 0x86aa12).
  bool StartLoadingScreen();
  void EndLoadingScreen();
  // uimain.StartGameUI() in a session's state (FA exe 0x83d240 from DoInitializing): the game
  // script makes its world interface provider. (Its loading screen was the front end's.)
  bool StartGame();
  // The world is there (after the setup's beat): provider:StopLoadingDialog(), then
  // provider:CreateGameInterface(isReplay) (DoInitializing 0x88c577, 0x88c5cd).
  void GameLoaded();
  // provider:<fn>(args) with the `nargs` values on top of the stack; nothing happens without a provider.
  void CallProvider(const char* fn, int nargs = 0);
  // A beat's sync table from the simulation (bytes as Sim::TakeSync gives them).
  void DeliverSync(const std::string& blob);
  std::unique_ptr<ScriptObject> provider;  // the game script's world interface provider, once made
  bool gameInterface = false;              // the game's interface has been created (GameLoaded ran)
  // What a part of the engine side keeps for this state (the units of user_units.cpp).
  struct Extra {
    virtual ~Extra() = default;
  };
  std::unique_ptr<Extra> units;
  double smoothFrame = 0;  // the frame's seconds, smoothed as the original's statistic (engine_stats.cpp)
  std::unique_ptr<Extra> ranges;  // the range rings' filters and switches (range_rings.cpp)
  std::unique_ptr<Extra> worldMeshes;  // the script's meshes in the world (world_meshes.cpp)
  std::map<std::string, std::unique_ptr<ScriptObject>> cameras;  // the cameras by name (maui/worldview.cpp)
  // The playable rectangle, x0, z0, x1, z1 (SyncPlayableRect; x1 < 0: the whole map): the cameras
  // keep to it (maui/worldview.cpp).
  float playableRect[4] = {0, 0, -1, -1};
  std::vector<std::string> mapBorders;  // the mesh blueprints of the map's border (MapBorderAdd)
  // The life bars over units (the console command UI_RenderUnitBars, user/keymap.cpp): the
  // player's own switch (-1: not read from the preferences yet) and whether a script has them
  // put away for now.
  int lifeBars = -1;
  bool lifeBarsPutAway = false;
  // The console's UI_ForceLifbarsOnEnemy (the game's option "Always Show Enemy Lifebars").
  bool lifeBarsOnEnemies = false;
  // RenderOverlayEconomy(bool) (FA exe 0x847d30: the session's +0x4e8; FAF's multifunction panel's
  // "economy" button): each of the player's units on screen shows what it makes or uses
  // (worldview.cpp, DrawEconomyOverlay).
  bool economyOverlay = false;
  // TeamColorMode (FA exe 0x847e10, patched by FAF): the switch (session+0x4e9) and FAF's colour
  // list, one 0xAARRGGBB per army counted from 0 (0: none given); IconColorsForWorld resolves them.
  bool teamColors = false;
  std::vector<uint32_t> teamColorTable;
  uint32_t unidentifiedColor = 0;  // UnidentifiedColorForWorld's, 0 until it is read
  // The camera the cinematic camera took over from (the main world view's, by name) while it is on; empty while it
  // is off (worldview.cpp: CineCameraCommand, and the input that hands the camera back).
  std::string cineCamera;
  // The photo mode while it is open (worldview.cpp: PhotoModeCommand, PhotoModeKey, PhotoModeFrame): whether it
  // paused the game (and so lets it go on when it closes); the right button's drag since the last frame, in pixels (x
  // right, y down); the wheel's notches not given yet, as seconds of up (+) or down (-); a photo being made.
  struct PhotoModeState {
    bool open = false;
    bool paused = false;
    float drag[2] = {0, 0};
    float wheel = 0;
    bool taking = false;
    // (whose photo is being made: the photo mode's, or the console's remaster_photo; for the console's lines)
    const char* takingFor = "remaster_photo_mode";
  };
  PhotoModeState photoMode;
  // The follow camera (ours, Chris's approval of 2026-10-23: worldview.cpp FollowCamFrame, its frame
  // /moho64ui/lua/followcam.lua): on, the unit it follows (an entity id), where its picture lies in the window (x, y,
  // width, height; shown: its frame is on the screen), the unit's place and heading as last seen (`seen`: there is one),
  // the interface clock when the unit was lost (-1 while it is there), and the camera made from it each frame.
  struct FollowCamState {
    bool on = false, shown = false, seen = false;
    uint32_t unit = 0xffffffffu;
    int rect[4] = {0, 0, 0, 0};
    float place[3] = {0, 0, 0};
    float yaw = 0, distance = 30, lift = 2;
    double lostAt = -1;
    float camera[6] = {0, 0, 0, 0, 0, 0};  // target x, y, z, distance, heading, pitch (WorldCamera's)
  };
  FollowCamState followCam;

  // One frame: the clock moves on by `seconds`; controls that asked for it get OnFrame; then the
  // script threads that are due run. (The order of those two within a frame is inferred.)
  void Frame(double seconds);

  // import('/lua/ui/uimain.lua').<fn>() with a traceback on error.
  bool CallUiMain(const char* fn);
  // Run a chunk of source in the state (errors are logged).
  bool RunString(const std::string& code, const std::string& chunkName);

  lua_State* L() const;
  UiManager& ui() { return *ui_; }
  void SetBackdrop(BackdropSource* backdrop) { config_.backdrop = backdrop; }  // (made anew: freshFrontEnd, main.cpp)
  const Config& config() const { return config_; }
  // The head's size, also before the main script makes the root frames (the display mode the
  // player's option chose at the start).
  void SetHeadSize(int width, int height);
  // The second head (Config::heads, head1Width, head1Height), also before the main script makes the root frames:
  // `heads` 1 or 2 (a frame made already stays: GetNumRootFrames does not change within a state).
  void SetSecondHead(int heads, int width, int height);
  // A session's state made on the loading thread (main.cpp: with the simulation, before the load is through) gets
  // the session's links when it is handed over: `links`' waitForBeat, readyViews, groundHeight, beatRunning, gameTime,
  // commandSource, ownArmy, world, pace and timeline, and its head size (the window may have been resized meanwhile).
  // Until then it has only the simulation itself (liveSim, for its bindings), which it may look at on that thread.
  void LinkSession(const Config& links);
  // The session's picture of the world opened after that (GameSession::OpenPictureIfDue: a game loaded before the window
  // was there, or a jump back whose map could not be started over): from now on it is this state's world.
  void SetWorld(WorldSource* world) { config_.world = world; }
  // Scripts compiled ahead (ours, only about time): each named file is made into its chunk now, as the engine's
  // doscript would make it later (LoadScriptWithHooks: the file, its hooks, as one chunk), and kept; this state's
  // doscript takes a kept chunk instead of compiling the file again, once. Used on the loading thread for the files the
  // game's screen imports (CreateGameInterface: ~35 of its ~70 ms at 4K were the files' reading and compiling). A file
  // that cannot be made is left to doscript (its error comes where it came before). Returns how many are kept.
  int PrecompileScripts(const char* const* names, size_t count);
  void DropPrecompiledScripts();  // (the kept chunks not taken go)
  // The running simulation, once no beat runs on its own thread (it waits for one that does; the
  // engine's rule: nothing of this state may look at the simulation while it ticks). Every look
  // from this state goes through here. `where`: for the count of waits (MOHO64UI_BEAT_LOG).
  Sim* LiveSim(const char* where = "");
  bool HasSim() const { return config_.liveSim != nullptr; }
  // A building's site under the cursor and whether it may stand there, and the reclaimable prop at a place: from the
  // simulation's copies made at each sync point (the engine's SyncSnapshots, sim/sim_snapshot.h: the same code, exact),
  // so no wait for a running beat; through LiveSim only until the first copy exists. False: no such blueprint / none.
  bool BuildSite(const std::string& blueprint, const float at[3], float site[3], bool* canBuild);
  // (armyMask: 0 every prop; else a wreck none of those armies has seen is passed over: the option "Wrecks appear
  // only once seen", LookSettings::wrecksOnceSeen)
  bool Reclaimable(const float at[3], float within, ReclaimableView* out, uint32_t armyMask = 0);
  bool Reclaimable(const ReclaimRay& ray, ReclaimableView* out, uint32_t armyMask = 0);
  // What the scripts ask of the simulation every frame, copied when a beat's sync comes (the
  // simulation is idle then), so that asking never waits for a beat: the focus army's economy
  // (EconomyTotals of sim/sim_view.h, its twelve numbers in order). session_bindings.cpp.
  uint64_t syncCount = 0;  // the beats' syncs delivered so far (what was asked before one is old after it)
  float economyCopy[12] = {};
  std::string focusNickname;  // the focus army's player name (GetSessionClients)
  std::vector<int> speedNotes;  // a local game's or a replay's speeds asked for since the last frame (SetGameSpeedTo)
  int focusArmyCopy = -1;     // the simulation's focusArmy, 0-based (GetFocusArmy)
  uint32_t tickCopy = 0;      // its tick (GameTick, GameTime, GetGameTimeSeconds, GetGameTime)
  // The part of a tick the game's clock is past the last sync (0..1), as the original's session keeps
  // it (CWldSession+0x460, CWldSession::SessionFrame 0x895b40): each frame it grows by the game's speed
  // times ten times the frame's seconds while the last sync ticked, else it is 1; a sync that ticked
  // takes its ticks off. GameTime, GetGameTimeSeconds and GetGameTime add it; GameTick does not.
  double tickFraction = 0;
  bool lastSyncTicked = true;
  void AdvanceTickFraction(double seconds);
  bool isReplayCopy = false;  // SessionIsReplay
  bool gameOverNoted = false;  // uimain.NoteGameOver was called (DeliverSync)
  std::vector<ArmyView> armiesCopy;  // ArmyViews (GetArmiesTable)
  // The map's resource deposits (the simulation's CSimResources list, which the original's interface reads
  // directly: CWldSession+0x424, its find-nearest slot 0x546760) and its water, for the extractor's snap and
  // GetDepositsAroundPoint (worldview.cpp). Cells [x0, x1) x [z0, z1); type 1 mass, 2 hydrocarbon.
  struct DepositCopy {
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0, type = 0;
  };
  std::vector<DepositCopy> depositsCopy;
  // The lobby's Fog of War "Black until Seen" (ours; the engine's GroundSeen): which cells of a kGroundCells square grid over the map the
  // focus army or an ally has ever had in sight, renewed every half second and with the army the view is for. Empty in every
  // other match and for a watcher without an army: then all of it counts as seen. What stands on the black ground is not told: no
  // reclaim label or cursor there, and an extractor's preview does not jump to a deposit there.
  static constexpr int kGroundCells = 256;
  std::vector<uint8_t> groundSeen;
  int groundSeenFocus = -1;
  uint32_t groundSeenTick = 0;
  float groundSeenW = 0, groundSeenH = 0;
  bool GroundSeenAt(float x, float z) const {
    if (groundSeen.empty()) return true;
    const int cx = static_cast<int>(x / groundSeenW * kGroundCells), cz = static_cast<int>(z / groundSeenH * kGroundCells);
    return cx < 0 || cz < 0 || cx >= kGroundCells || cz >= kGroundCells || groundSeen[static_cast<size_t>(cz) * kGroundCells + static_cast<size_t>(cx)] != 0;
  }
  bool hasWaterCopy = false;
  float waterElevationCopy = 0;
  // The session's state the scripts ask of it (copied with the others, so that asking never waits for a beat): the
  // game is over (sim->endGame: SessionIsGameOver), who paused it (sim->pauseOwner, -1 none: SessionIsPaused), and
  // the command sources' names in order (SessionGetCommandSourceNames, SessionGetLocalCommandSource, the photo mode).
  bool endGameCopy = false;
  int pauseOwnerCopy = -1;
  std::vector<std::string> commandSourcesCopy;
  // Each army's command sources (the simulation's Army::sources, the original's user-side army+0x128 set), in the
  // armies' order: which sources may command it. FAF's scripts take a defeated player's source off every army
  // (ToObserver's SetCommandSource) where observing is allowed; the focus army's check reads it.
  std::vector<std::vector<int>> armySourcesCopy;
  bool economyCopied = false;  // (these copies are there: one beat's sync came)
  void CopyFromSimulation();
  // Tests only (moho64ui_PretendBeat, a run with a test script): beatRunning() answers true as if a beat ran on its
  // own thread, except while a beat's sync is given (DeliverSync: between beats, as live), and every look at the
  // simulation through LiveSim is counted as a wait it would be (the simulation is idle: nothing waits), with its
  // place. A headless run's beats never run on their own thread, so this is how a test sees what would wait.
  void PretendBeatForTests(bool on);
  bool PretendingBeat() const { return pretendBeat_; }
  std::vector<std::string> pretendWaits;  // (the places, since the pretence began)
  double now() const { return now_; }      // seconds since the state was created, as of this frame
  // now() and, with Config::liveClock, the real time since this frame began (at most a frame's longest
  // step, 0.25 s: the clock never runs back when the next frame starts).
  double clockNow() const;
  uint32_t frame() const { return frame_; }
  const std::string& uiState() const { return uiState_; }  // GetCurrentUIState(): none, splash, frontend, game

  static UserState* From(lua_State* L);

 private:
  Config config_;
  std::unique_ptr<ScriptState> state_;
  std::unique_ptr<ThreadScheduler> threads_;
  std::unique_ptr<UiManager> ui_;
  double now_ = 0;
  bool incrementalGc_ = false;  // its Lua state runs the incremental collector, stepped in Frame
  double frameBegan_ = 0;  // (steady clock seconds when this frame began: clockNow)
  uint32_t frame_ = 0;
  std::string uiState_ = "none";
  bool pretendBeat_ = false, deliveringSync_ = false;  // (PretendBeatForTests)
  std::function<bool()> realBeatRunning_;
};

// Preferences: GetPreference / SetPreference / SavePreferences (prefs.cpp).
void RegisterPrefsBindings(lua_State* L);
// moho64ui_CardMemoryEstimate / moho64ui_CardMemoryNow (card_memory.cpp: the Options' graphics-memory strip).
void RegisterCardMemoryBindings(lua_State* L);
// The card the player asked for (LookSettings::card) given to the renderer, once in a run: before the first picture is made
// and before the card's memory is asked for without one.
void TakeWantedCard();
// The program ends: waits for the thread that lists the graphics cards (moho64ui_GraphicsCards), which is inside the drivers.
void EndCardList();
// The report (report.cpp, the report bundle's part (c)): the zip written into "reports" beside the preferences; its
// file, or "" with `why`. The console's remaster_report [note] and moho64ui_Report([note]).
std::string WriteReport(lua_State* L, const std::string& note, std::string* why);
// The automatic crash report (report.cpp): once in a run, when a kept earlier run crashed and has no report yet, the
// report written onto the Desktop and said on the menu's notice line; its file, or "" with `why`.
std::string AutoCrashReport(lua_State* L, std::string* why);
void RegisterReportBindings(lua_State* L);
void LoadPrefs(lua_State* L, const std::string& file);
// Take over the original game's profiles once, when our preferences file does not exist yet
// (Chris's decision, 2026-10-12: take over the player's existing profile once, on first start; read
// his Game.prefs, never write it): `source` (the original's Game.prefs) is read, never written, and of each
// profile with a name only Name, options, UserKeyMap, UserDebugKeyMap, UserKeyMapName and
// UserKeyActions go into this state's preferences, with profile.current. Nothing else of it (no
// mod lists, window places, lobby choices). Returns how many profiles were taken; 0 with the
// reason when none (the file cannot be read, does not load, its version.major is not 1, or it has
// no named profile), the preferences then left as they were.
int ImportPreferences(lua_State* L, const std::string& source, std::string* why);
// Write that state's preferences to the host's file (SavePreferences() from the engine's side). The
// original keeps one store for every state and also writes it when a game is launched
// (func_DoPreload 0x88bee0, USER_SavePreferences 0x8c91a0) and when the program closes
// (CScApp::Destroy 0x8d0f20); our states each keep a copy, so the host writes at those moments
// and when a game's state goes (what it changed would be lost with it).
// The write is never in place: <file>.tmp, read back, then the file before becomes <file>.bak (prefs.cpp).
void SavePreferencesOf(lua_State* L);
// Once at the program's start, before anything reads the preferences: a file that is empty or cannot be read as
// preferences is set aside as <file>.broken_<date>_<time> (never written over, never deleted) and the backup or the
// save that was under way takes its place. Returns what it did, for the player (empty: nothing); the same text is
// moho64ui_PrefsNotice()'s.
std::string CheckPrefsFile(const std::string& file);
// The text of the game's own /preferences/Game.prefs (moho::kGamePrefsPath, held in memory: sim/session.h),
// which FAF's /lua/system/Blueprints.lua reads for PreGameData (LoadPreGameData: CurrentMapDir, whose *.bp files
// load with the rules; IconReplacements): `PreGameData = { ... }` with CurrentMapDir = `mapDir` (the session's
// map folder, as the lobby writes it: moho::SessionMapFolder) and the rest of what the lobby left in the
// preferences of L (nullptr: none). Set before the rules load (the original saves its preferences then:
// DoPreload 0x88bee0).
std::string PreGameDataText(lua_State* L, const std::string& mapDir);
// Time, command line, interface state, front-end data, Random (basics.cpp).
void RegisterBasicBindings(lua_State* L);
// A script has asked for the program to end (ExitApplication): the host's loops stop after the
// frame. One flag for the whole program, whichever state asked.
bool ExitRequested();
void ExitProgram();  // (ExitApplication, the console's exit)
// The host itself asks for the same end (ours: the graphics device lost for good, GameSession::ServeDevice).
void RequestExit();
// Not Windows: SIGTERM, SIGINT and SIGHUP ask for that same end (the loops stop after the frame); a second one
// half a second later or more, or 15 s without the end, ends the program at once (SIGALRM's own action). Once, at start-up.
void ExitOnSignals();
// A script has asked to leave the running game (ExitGame: back to the front end) or to start it
// over (RestartSession): 1 or 2, once, then 0 again. The host acts on it between two frames.
int TakeSessionRequest();
// The host starts the running game over between two frames, as RestartSession() asks (the replay timeline's jump
// back: replay_timeline.h).
void RequestSessionRestart();
// The host leaves the running game for the saved game chosen (TakeSessionRequest gives 4: GameSession::AskLoad).
void RequestSessionSaved();
// A loaded game's interface gets back what its scripts kept (special_files.cpp; ui/data/lua/savedgame.lua Restore).
void RestoreSavedInterface(lua_State* L, const std::string& state);
// The host leaves the running game for its replay between two frames (TakeSessionRequest gives 3; the score
// screen's "watch this moment": GameSession::AskWatchMoment keeps which replay and where).
void RequestSessionWatch();
// SetFrontEndData from the host's side: a text under a key (basics.cpp).
void SetFrontEndText(const std::string& key, const std::string& text);
// The world interface provider and a running session's facts (session_bindings.cpp).
void RegisterSessionBindings(lua_State* L);
// Units as the interface sees them, selection (user_units.cpp). RefreshUserUnits brings them up
// to date with the simulation; InstallUnitCategoryFunctions goes after the rules are in the state.
// CheckForNecessaryUIRefresh, after the beat's OnSync: the selection without its dead units, and the script told
// (OnSelectionChanged) when a selected unit asked for its panels to be made again (UnitView::refreshUI).
void RegisterUserUnitBindings(lua_State* L);
void RefreshUserUnits(lua_State* L);
// (after it and the beat's own copies, before OnSync: the script hears of the player's units that were hit)
void ReportDamagedUnits(lua_State* L);
void CheckForNecessaryUIRefresh(lua_State* L);
// The script's command mode ended, not cancelled (worldview.cpp; IUIManager::UI_EndCommandMode 0x83e080).
void EndScriptCommandMode(lua_State* L);
// A command's id as the original hands it to scripts: a SIGNED int made a Lua number (a float). GetCommandQueue's "ID"
// (FAF's patch: SetInteger, FA exe 0x129115c) and commandgraph.lua's OnCommandDragEnd(event, cmdId) (Call_ObjectInt,
// 0x823f94). So an engine-made command's id 0x80000000 | index comes out negative and rounded to 24 bits, there too.
// Every id we hand to Lua goes through this, so that the scripts' comparisons match.
inline void PushCommandId(lua_State* L, uint32_t id) { lua_pushnumber(L, static_cast<lua_Number>(static_cast<int32_t>(id))); }
// PlaySound, StopSound, SetVolume and the others (sound_bindings.cpp).
void RegisterSoundBindings(lua_State* L);
// The host's test functions that write a file a script names (moho64ui_SoundMix's file) write it only in a run
// started with a test script (--lua or --game-lua), never for a game's or a mod's script (sound_bindings.cpp). The
// same gate keeps the tests' made-up time of the graphics card (moho64ui_SetFrameCostForTests, FrameCostMeter), and the
// scripts' own reading of files outside the game's (script/script_state.h, AllowScriptFileReads).
void AllowTestFileWrites(bool allowed);
bool TestFileWritesAllowed();
// The host's functions for tests (moho64ui_Key, moho64ui_InterfacePng and the rest of the list in bindings.cpp) taken out
// of a new state again, unless this is a test run: the game's own menus use none of them (suite: own_files).
void RemoveTestHelpers(lua_State* L);
// GetSpecialFiles, LaunchReplaySession and their kin: replays and saved games (special_files.cpp).
void RegisterSpecialFileBindings(lua_State* L);
// A name the player's folders may hold, as a profile or as a file: one part of a path and no more, in UTF-8, no name of
// a Windows device. The game's dialogs
// let no other through (filepicker.IsFilenameInvalid).
bool PlainFileName(const std::string& name);
// Ours: the running game saved as the program has to close (savedgame.lua, RescueFile). `writeNow` writes a save asked for
// at once. The saved game's name; empty: none was written (the log says why).
std::string RescueGame(lua_State* L, const std::function<void()>& writeNow);
void InstallUnitCategoryFunctions(lua_State* L);
// Orders (user_units.cpp): an order with a place as its target for the selected units of the
// player's army ("Move", "Attack", "Patrol", "AggressiveMove", or "BuildMobile" with the
// blueprint to build); false when no unit is selected or the order is not one of these. The game
// script hears of it (commandmode.OnCommandIssued). And the orders written since the last call,
// as the command stream's bytes for the engine's ApplyCommands.
bool IssueToSelection(lua_State* L, const std::string& order, float x, float y, float z, bool clear,
                      const std::string& blueprint = std::string());
// A right click's order held and dragged (CFormation, FA exe 0x838860): `form` turns a group's Move, Attack on a unit or
// Patrol into FormMove, FormAttack or FormPatrol; `heading` (radians about the up axis; NaN: the units' mean towards
// the target) is the formation's facing.
bool IssueFormationOrder(lua_State* L, const std::string& order, float x, float y, float z, uint32_t entity, bool clear,
                         bool ctrl, bool form, float heading);
// The left button pressed while the right one holds such an order: the next of the formations the selection has
// (CFormation::LuaFinalize 0x838a80), for this order and every later one. false: it has no other.
bool NextFormation(lua_State* L);
// The places the selection's units would take in the formation a right button's order is held with (user_units.cpp):
// `at` its place, `heading` its facing: HeldFormationHeading's, asked for once at the press (from where the units are, with
// `after` from where their orders end, towards the place or the unit attacked), until the pointer turns it. Worked out
// anew when any of these, the selection or its formation changes. Added to *out.
float HeldFormationHeading(lua_State* L, const float at[3], uint32_t attacked, bool after);
void HeldFormationForWorld(lua_State* L, const float at[3], float heading, std::vector<WorldGhost>* out);
// The same with a unit as the target ("Attack", "Guard", "Repair", "Reclaim", "Capture", "Move":
// the unit's entity id); and what a right click orders by the unit under the cursor (0xffffffff:
// none): "RULEUCC_Move", "RULEUCC_Attack", ..., empty for nothing. `coordWith` (an Attack): the order it is
// coordinated with (the command stream's coordinated id; 0xffffffff none): a double click on another attack's
// waypoint (AttackClick in user_units.cpp).
// Whether the unit of that id is still there for the interface (not destroyed and gone from the last sync).
bool UnitStands(lua_State* L, uint32_t entity);
bool IssueToSelectionAt(lua_State* L, const std::string& order, uint32_t entity, bool clear, bool ctrl = false,
                        bool form = false, float heading = NAN, uint32_t coordWith = 0xffffffffu);
// The right click's transport orders on a unit ("CallTransport", "Transport": RightClickOrder's answers).
bool IssueTransportOrderAt(lua_State* L, const std::string& order, uint32_t entity, bool clear);
// A Script order at a place, or at a unit (0xffffffff: none), for the selected units, as the game's own script allows it
// (VerifyScriptCommand): FAF's attack-move, an ability. True when the click is used up.
bool IssueScriptAt(lua_State* L, float x, float y, float z, uint32_t entity, bool clear);
// Where the main camera listens from, for the world's sounds (worldview.cpp): its eye, the place
// it looks at, the direction to the screen's right along the ground, and its zoom. False before
// the camera is placed.
bool CameraListener(lua_State* L, float eye[3], float focus[3], float right[3], float* zoom);
// A blast shakes the world's cameras (the simulation's Entity:ShakeCamera: where, how far it
// reaches, how hard at its middle and at its reach, how long; worldview.cpp). The host posts a
// beat's shakes; the next frame's camera step takes them.
void PostCameraShake(const float at[3], float radius, float maxAtMiddle, float minAtRadius, float seconds);
// The console's cam_ShakeMult (the game's option "Shake intensity", 0 to 1): how much shake.
void SetCameraShakeMult(float mult);
float CameraShakeMult();
// The camera's wheel and keys as the game's Options menu (Controls tab) sets them through the
// console, defaults the original's (FA exe; the variables' addresses beside them): cam_ZoomAmount
// (each wheel notch zooms by 2^-amount; "Zoom Wheel Sensitivity" / 100), ui_KeyboardPanSpeed
// (0xf57aa4, 90 a frame) and ui_KeyboardPanAccelerateMultiplier (0xf57aa8, times 4 with Ctrl),
// ui_KeyboardRotateSpeed (0xf57aac, 10) and ui_KeyboardRotateAccelerateMultiplier (0xf57ab0,
// times 2), ui_ScreenEdgeScrollView (0xf57a8c, on) and ui_ArrowKeysScrollView (0xf57887, on).
// One set for the whole program, as the console's are (worldview.cpp).
struct CameraControls {
  float zoomAmount = 0.4f;
  float panSpeed = 90.0f, panFast = 4.0f;
  float turnSpeed = 10.0f, turnFast = 2.0f;
  bool edgePans = true, arrowsPan = true;
  // cam_Free ("Allow the camera to remain rotated", a bool at 0x10a645f, off at first; FAF's key Ctrl-V turns it
  // over, its gamemain.lua sets it off at the game's start). On: a turn with Space held works at every zoom
  // (CUIWorldView::HandleEvent 0x870982, else below 125 only), and nothing swings it back, neither Space let go
  // (0x870a79, CUIWorldView::Frame 0x8711fa) nor the mouse leaving the view (0x870509); and the camera's focus is
  // not held on the playable ground each frame (CameraImpl::UpdateBasis 0x7a981b -> ClampTargetPos 0x7a9320).
  // (Not built: its tests in CameraDragger::DragCancel / DragRelease 0x86e1f0 / 0x86e220, a drag this host does
  // not have, and in CUIWorldView::Render 0x86ee18, not read.)
  bool camFree = false;
};
CameraControls& CameraKeys();
// "Lock Fullscreen Cursor To Window" (the game's Options; console SC_ToggleCursorClip 0|1, FA exe
// 0x8d41b0: 1 clips the cursor to a window that fills the screen, 0 lets it go): off at first, as
// in the original, where the mouse may leave a full screen for a second screen. The window's loop
// keeps to it (run_window.cpp).
struct CursorLock {
  bool on = false;
};
CursorLock& LockCursor();
// The display mode, the game's Options, Video tab, "Primary Adapter" (console SC_PrimaryAdapter,
// FA exe ResolutionCommands::SC_PrimaryAdapter 0x8d34d0): "windowed" (a window of the size kept in
// the preferences as Windows.Main.Previous.width / height, the exe's 1024x768 when there is none),
// a full screen "width,height,rate", or "overridden" (the command line chose the mode: nothing to
// do). A full screen here is always the screen's own size, without a frame; fewer pixels come from
// Upscaling. The window's loop takes the request (run_window.cpp). `overridden`: --fullscreen or
// --size chose the mode at the start, and the menu then offers only "Command Line Override", as
// the original does with its command-line switches (StartupHelpers::SetupPrimaryAdapterSettings,
// FA exe 0x8d21e0).
// The screens: the original's lists are its graphics adapters' modes, the Primary Adapter's those
// of adapter 0 (0x8d22f7: the device's vt+0x14, GetModesForAdapter 0x8f0170, asked for adapter 0)
// and the Secondary Adapter's those of adapter 1 (0x8d2807, adapter 1). Here every screen of the PC
// is an adapter (`screens`, the main screen first: adapter 0), each with its own size as its one
// mode, so both lists can name any screen: a key "width,height,rate" is the option's own adapter
// (0 for the primary, 1 for the secondary: the original's keys, as its preferences keep them) and
// "width,height,rate,N" adapter N. `screen`: the screen a full-screen request is for.
struct DisplayScreen {
  int x = 0, y = 0, width = 0, height = 0;  // its place on the desktop and its size, in pixels
  int rate = 60;                            // its pictures a second
};
struct DisplayMode {
  enum Request { kNone, kWindowed, kFullScreen };
  Request request = kNone;
  int windowedWidth = 1024, windowedHeight = 768;
  bool overridden = false;
  std::vector<DisplayScreen> screens;
  int screen = 0;
  // The Secondary Adapter's screen the program started with (-1: disabled or no such screen; the original opens a
  // second head only in full screen, CScApp::CreateDevice 0x8d0712..0x8d08fe; ours also beside a window since
  // 2026-11-28, docs/ui-dualscreen.md part 4).
  int secondScreen = -1;
  // The heads the program runs with, decided once at the start as the original's device is made once
  // (docs/ui-dualscreen.md 3.2; main.cpp): 1, or 2 with the second head, a window of its own of secondWidth x
  // secondHeight (the second screen's own size: full screen there; or the test window below). Every interface state
  // makes a root frame per head. Window 2 is shown by the renderer's second window (its world view drawn there: the
  // renderer's answer to ui request 48); without it (--gdi, or it failed) head 1's interface only, its world view black.
  int heads = 1;
  int secondWidth = 0, secondHeight = 0;
  // MOHO64UI_SECOND_WINDOW=WxH / --second-window WxH (tests, and a PC with one screen): head 1 is a framed window of
  // that size on the primary's screen, also beside a windowed primary. Ours.
  bool secondWindowTest = false;
  // Whether the Secondary Adapter's list offers the other screens (where the PC has two screens or more; one screen:
  // "Disabled" alone, as the original with one adapter): where the renderer's second window can show the second head's
  // world (the renderer's picture in a window, not --gdi: main.cpp). MOHO64UI_SECOND_HEAD=1 turns it on also without
  // (tests: headless runs have no window).
  bool secondHeadShown = false;
  // The screen the live window is on (its middle), as last looked at (after it opened and after each change of
  // mode); -1 without a window.
  int windowScreen = -1;
  // The framed window's place in the preferences (ours, Chris 2026-11-13: "a remembered window place"; the keys are
  // the original's, Windows.Main.x / y / width / height / maximized, of which it writes the size and "maximized",
  // 0x8cdd40, and only reads the corner, 0x8d0bdc). `placeKept`: this run opens its window by them and writes them
  // when the window goes (a live window whose mode the command line left free: main.cpp; run_window.cpp).
  bool placeKept = false, placeKnown = false, placeMaximized = false;
  int placeX = 0, placeY = 0;
};
DisplayMode& Display();
// The window's place from the preferences into Display(): Windows.Main.width / height (both there: the window's
// size, the original's read at 0x8d09ee; else what it was), x / y (placeKnown when both are there), maximized.
void ReadWindowPlace(lua_State* L);
// Alt+Enter (ours, Chris 2026-11-13): the other display mode, as if the player had chosen it as the Options'
// Primary Adapter: a full screen on screen `screen` of Display()'s list (the one the window is on), or a window.
// The profile's option follows (and the Secondary Adapter's list), unless the command line chose the mode.
void TogglePrimaryMode(lua_State* L, bool toFull, int screen);
// A screen mode's key ("width,height,rate" or "width,height,rate,N", see DisplayMode): the screen it names (its
// adapter), `ownAdapter` when the key has no fourth number; -1 when it is no such key (windowed, disabled,
// overridden).
int ScreenOfModeKey(const std::string& key, int ownAdapter);
// The Options menu's lists of screens, set through /lua/options/optionslogic.lua's SetCustomData, as the
// original's StartupHelpers::SetupPrimaryAdapterSettings (0x8d21e0) and SetupSecondaryAdapterSettings (0x8d26d0)
// set them: at the start, and the secondary's each time the console's SC_SecondaryAdapter <windowed> asks (FA exe
// 0x8d37c0; FAF's options.lua sends it whenever the primary's choice changes). Each gives its default. The
// secondary's list no longer depends on whether the primary is a window (ours, 2026-11-28: docs/ui-dualscreen.md
// part 4).
void SetupPrimaryAdapterSettings(lua_State* L);
void SetupSecondaryAdapterSettings(lua_State* L);
// Whether this system has Direct3D 12 to draw with: Windows. Elsewhere the renderer draws with Vulkan whatever it is
// asked (render/gfx.cpp Device::Create; on a Mac through MoltenVK), so the "Graphics API" option offers only that
// (GitHub issue 27). MOHO64UI_NO_D3D12=1 (tests): as elsewhere, also on Windows.
bool HasDirect3D12();
// The program's own looks, each a player's choice in the game's Options menu (Remastered tab; Chris,
// 2026-10-15: "The new looks will go into options menu for each player"). The options send them
// as console commands (remaster_effects, remaster_effects_quality, remaster_tracers,
// remaster_rich_ground, remaster_snow_tracks; keymap.cpp), and the game's picture takes them
// every frame (ui/app/game_session.cpp). One set for the whole program, as the console's are.
struct LookSettings {
  bool remasteredEffects = true;  // the visuals track's remastered effects (false: the original's)
  float effectsQuality = 1.0f;    // the share of particles effects throw out
  bool tracers = true;            // tank shells' hot tracers (false: the original's plain line)
  bool richGround = true;         // a remastered map's richer ground
  bool snowTracks = true;         // units tread tracks into lying snow
  float upscale = 1.0f;           // AMD FSR 1: the share of the picture's size the scene is drawn at (1: off)
  // AMD's FSR 3 in place of FSR 1, at that share (at 1: smoother edges at the screen's own size; the renderer's
  // request 30). It needs one sample a pixel: on, the Anti-Aliasing gives way (SceneSamples), from the next
  // map loaded as that setting. Off as at first.
  bool temporalUpscale = false;
  // The lighting upgrade's four switches (the renderer's request 31; Chris, 2026-10-17: all of it in, bundled
  // to keep the menu short), each one WorldPicture call: Atmosphere (light in the air, volumetric clouds, the
  // sky from the atmosphere's tables; needs a time of day), Soft Shadows (with contact shadows), Ray Tracing
  // (bounce light and reflections, the reflections from the next map loaded; only where the card can) and
  // Weather Effects (lit rain and snow, rain's splashes; each unit's own snow, in the renderer's bundle). ON by
  // default (Chris, 2026-10-18: every remastered look on at its highest, "if they can't handle it they lower it";
  // ray tracing only where the card can: the renderer leaves it out elsewhere).
  bool atmosphere = true, softShadows = true, rayTracing = true, weatherEffects = true;
  // Ground Detail (the renderer's request 33): grass near the camera, pressed flat round units and buildings; later
  // the remastered ground's decals and battle scars; deep tracks and wildlife (the renderer's bundle). ON by default.
  bool groundDetail = true;
  // Frame Generation (the renderer's request 34; Chris's list of 2026-10-17, item 7): AMD's FSR 3 frame generation,
  // a picture made between each two drawn ones (twice the frames shown, a little more delay). Needs one sample a
  // pixel, as FSR 3's upscaler: with the Anti-Aliasing on it does nothing (its tooltip says so). Off: a speed
  // trade-off, not a look (Chris, 2026-10-18), as the two upscalers.
  bool frameGeneration = false;
  // Water Ripples (the renderer's World::waterRipples, render/ripples.h; Chris's next looks of 2026-10-17): shells
  // landing in the water, ships, hover units and units wading leave rings and wakes that spread and die out. The
  // Remastered Preset turns it on with Weather Effects (High and Ultra). ON by default.
  bool waterRipples = true;
  // Cinematic Lens Blur (World::lens, render/cinecam.h's Lens): a real lens's depth of field, only while the
  // cinematic camera of a replay shows (remaster_cinecam), its blur going as the picture eases back to the game's
  // camera; focused on the unit it follows, else on what is at the picture's middle. In no preset. ON by default (it
  // acts only while the cinematic camera shows).
  bool lens = true;
  // Battle Effects (the renderer's bundle, agreed 2026-10-18): blast waves, dust and debris, smoke and fire lit with
  // their shadows, heat shimmer, battle scars on units (World's blastWaves .. unitScars), and since render e8a4d56 hot
  // metal, movement dust and explosions as volumes (hotMetal, movementDust, volumeExplosions). Energy Shields (World::
  // energyShields): shields that look like energy. Hidden Unit Outlines (WorldPicture::SetHiddenOutlines): units
  // seen behind trees and cliffs, only what the player may see, none in the Original look. All ON by default.
  bool battleEffects = true, energyShields = true, hiddenOutlines = true;
  // Unit Glow Colour (the renderer's request 50, Chris 2026-10-28; World::lampsTeamColour): a unit's own faint glow in
  // its army's colour (true, the default: Team colour) or in its faction's own (Faction colour: UEF blue for a red
  // player's units). Console remaster_lamp_colour team|faction.
  bool lampsTeamColour = true;
  // Wrecks Appear Once Seen (ours, Chris 2026-11-13; OFF by default = the original's and FAF's way: a wreck made out
  // of sight shows under the fog at once and the reclaim cursor and labels answer over it). On: a unit's wreck is in
  // the picture (the renderer's WorldPicture::SetWrecksOnceSeen), under the reclaim cursor and among FAF's reclaim
  // labels only once the focus army or an ally has had its place in sight (the engine's PropSeenBy and
  // ReclaimableAt's armyMask, Sim::collectPropsSeen; ui requests engine 61, renderer 53). Trees, rocks, the map's
  // own wrecks and a death's scorch and smoke are never held back; an observer sees everything. Console
  // remaster_wrecks_once_seen 0|1.
  bool wrecksOnceSeen = false;
  // Allies' Pause Marks (ours, Chris 2026-11-13: "I don't think I should be able to see what allies pause", then, told
  // that the original marks them too, "yeah lets make it an option"): the pause mark on allies' paused or switched-off
  // units as on one's own (true: the original's icon pass marks every unit of an allied army, 0x85bd99 IArmy::IsAlly)
  // or on the focus army's own units only (false, the default since Chris's test of 2026-12-03: "For allie pause marks
  // that should default off with on as an option"). The renderer's WorldPicture::SetAlliesPauseMarks (his answer to ui
  // request 54, render e4a967c1; the mark itself now sits on the unit's icon place as the original's). Console
  // remaster_allies_pause_marks 0|1.
  bool alliesPauseMarks = false;
  // Reload Bars (Chris, 2026-12-27; asked for by a player): the bar of a unit whose slow weapon readies its next shot
  // (heavy artillery, battleships and the like): only on a unit selected or under the mouse (false, the default: Chris's
  // choice of 2026-10-14) or on every such unit (true: the original's way). At once, no restart. Console
  // remaster_reload_bars hover|always (0|1).
  bool reloadBarsAlways = false;
  // Wreck Poses (the renderer's request of 2026-11-17, render 7b30aa05, with the engine's batch 173; by Chris's rule
  // that a look is a player's option): a unit's wreck keeps the pose its unit died in, as in the original (true, the
  // default: a tank's turret stays turned, a walker lies as it fell), or every wreck in its resting pose (false, as
  // the remaster drew them until then). The renderer's WorldPicture::SetWreckPoses. Console remaster_wreck_poses 0|1.
  bool wreckPoses = true;
  // Dense Branch Shields (Astra's Cybran shield pattern "Dense branches", her pass74, the renderer's [densebranch]
  // render::denseBranchShields, f8c1a711; the inventory's row T53, 2026-12-16): where a shield bubble is hit, its
  // pattern drawn as her dense branches (true, the default: Chris 12-16, "that should be on since it's apart of shield
  // effects and each faction has that. Like uef hex"), or as the earlier pattern (false, the opt-out). Taken when the
  // window's picture is made: a change shows from the next map, as the anti-aliasing does. Console
  // remaster_dense_shields 0|1.
  bool denseShields = true;
  // Lighting Prototype (Astra) (the renderer's request 96, render c775dc65 [lightproto]; Chris 12-16: "have it be a
  // option I can mess with in game ... add these as astras as a new cinematic prototype so when I do the big test I get
  // another look"): 0 ours (the default); 1 her cinematic lighting, sky from tables and air on every map; 2 that and on
  // SETONS_R her own Seton's light (her map is the only SETONS_R look). render::SetLightPrototype and WorldPicture::SetLightPrototype, taken when the
  // window's picture is made (from the next map), as Dense Branch Shields. Console remaster_light_prototype
  // off|cinematic|setons (0 / 1 / 2 too).
  int lightPrototype = 0;
  // Legacy Campaign Look (the renderer's [legacycampaign] render::legacyCampaignLook, ba0440d4; Chris 12-16 via the
  // engine: "our remaster is the default when you play with the legacy being something you have to manually enable"):
  // false, the campaign maps (/maps/scca_*, /maps/x1ca_*) in the remaster's look (the default); true, in the original's
  // own (no remastered surround or its props, no map overlay, no remapped ground; units and effects stay remastered).
  // Taken by each map as it is begun: from the next map. Console remaster_legacy_campaign 0|1.
  bool legacyCampaign = false;
  // Legacy Map Look (the renderer's render::legacyCoreLook; 1.2, the game's own skirmish maps remastered): the same for
  // /maps/scmp_* and /maps/x1mp_*. Taken by each map as it is begun. Console remaster_legacy_maps 0|1.
  bool legacyMaps = false;
  // Land Mirrored in Water (the renderer's WorldPicture::SetStrongWaterMirror, render 507b42ca; Chris to the renderer,
  // 2026-11-17: "Yes, default on"; an option by his rule that a new look keeps the earlier way): without ray tracing
  // the water mirrors land and rocks strongly, as the ray-traced mirror does (true, the default), or as the remaster
  // drew it until then, mostly the sky (false). With ray tracing on it changes nothing. Console
  // remaster_land_mirror 0|1.
  bool strongWaterMirror = true;
  // Snow Bake (the renderer's WorldPicture::SetSnowBake, render 365afe3b [snowswitch], its request 99; Chris 2026-12-18,
  // "Make sure for the list when I play there is something mentioning turning on and off snow bake"): the hollows' shade on
  // lying snow baked once over the map (true, the default: 8 MB on a 1024 map, 32 MB at 2048, at most 128 MB; the ground
  // about 0.5-0.6 ms less at 4K on snow) or worked out per pixel each frame (false, as before). The same picture. Live.
  // Console remaster_snow_bake 0|1.
  bool snowBake = true;
  // Vapour Contrails (the renderer's World::ribbons.contrailVapour, render 74a8c0c7 [contrailvapour]; Chris, 2026-11-20:
  // "Yes add the option for contrails"; an option by his rule that a new look keeps the earlier way): an aircraft's
  // contrail is drawn as vapour: pale, lit by the hour's sun or moon as a thin cloud is, lighting nothing (true, the
  // default: the look since that render), or as the remaster drew it until then: a bright trail by the tracers' rule,
  // as bright at night as by day (false). Console remaster_contrail_vapour 0|1.
  bool contrailVapour = true;
  // Shadows of Trees Outside the Map (the renderer's World::surroundTreeShadows, render ffc7877c [surshadow],
  // 2026-11-21): the trees that stand on the land outside the map cast real shadows (true: the look since that
  // render; needs shadows, the modern look and the surround's detail), or none as before (false). In no preset;
  // 0.12 ms of the card a frame at most (the renderer's measure). Console remaster_outside_shadows 0|1.
  bool outsideShadows = true;
  // Head Lamp Colour (the renderer's request 78, Chris's test of 2026-11-13 on the redone units' head lamps: "option
  // for either or follow the color of your team color is best"; World::headLampColour): 0 White (as the units' files
  // have them: a flashlight's warm white), 1 Faction (the faction's own colour: the UEF's blue), 2 Team (the army's
  // colour: the default here, Chris's "is best"; the renderer's own default is 0). The lamps are the remaster's: the
  // original's units have none. Console remaster_head_lamp_colour white|faction|team (0|1|2).
  int headLampColour = 2;
  // Head Lamp Brightness (Chris, 2026-12-29: "have the new as a default and if someone wants brighter its a toggle like unit glow";
  // World::headLampStrength): how bright those lamps are, 1 as made, 0 off, up to 2. In no preset. Console
  // remaster_head_lamp_brightness 0..2.
  float headLampStrength = 1.0f;
  // Scorch Glow (the renderer's HotMetal::softScorch, render 5d77cf6; Chris: the remastered look the default, the old one
  // kept): a death's fresh scorch on the ground with hot metal on: soft (true, the default: a deep-red bed with bright
  // cracks) or bright (the earlier orange-hot sheet). Console remaster_scorch soft|bright.
  bool softScorch = true;
  // The renderer's looks from Chris's big test of 2026-11-01 (render/world.h), each a player's option with the earlier
  // look kept as Off (Chris: new looks are player options, the original's way kept); all ON by default, in no preset
  // level (corrections of the remastered look, not quality steps). On the world each frame (WorldLooks):
  //  - oceanGlitter (water.ocean.glitter): the sun's glitter off the sea worked out from the waves' true slopes, a soft
  //    path of light; off: the field of single bright pixels as before. Console remaster_ocean_glitter 0|1.
  //  - seaSparkle (water.ocean.nearSparkle 1 / 0, render 03fc92c; Chris's pick for "whitecaps only far away"): the
  //    steepest wave faces looked down on catch the sky, so small glints show where the camera looks too; off: as
  //    before. OFF unless chosen (renderer 7617828, Chris 2026-11-06: the sea is better without it); on = 0.3.
  //    Console remaster_sea_sparkle 0|1.
  //  - clearWater (Water::clearWater 15 / 0, [clearwater]; Chris, 2026-12-16: "Yes, make it default", the old one kept as
  //    an option): shallows as clear water over their bed, the waves' net of light on it, the wind's lanes, crossing
  //    waves; off: the water as before. In no preset. Console remaster_clear_water 0|1.
  //  - shipMotion, clearStreams, shipWaves (World::shipMotion, World::streams.clear 15 / 0, Ripples::shipWaves; the
  //    renderer's request 98; Chris, 2026-12-16: on by default, each with a switch back): ships swing after the waves and
  //    answer guns and hits; streams one sees the gravel through; the waves and foam ships draw. The first two need
  //    Weather Effects, the third Water Ripples. In no preset. Console remaster_ship_motion / _clear_streams /
  //    _ship_waves 0|1.
  //  - unitDetail (World::unitDetail 1 / 0, render 5ee436a; Chris, a factory's side 'feels too low res'): a grain finer
  //    than a texel in a remastered unit's paint and relief where its textures are magnified (the nearest zoom only;
  //    none at play zoom); off: as before. Console remaster_unit_detail 0|1.
  //  - fineMetal (World::unitFineMetal 1 / 0, render cf465635, request 85; Takumi's F7 C): a brushed grain and sparse
  //    small scratches on units' bare metal, close up only; none at play zoom. ON unless chosen (Chris, 2026-12-09, after
  //    its cost: about 0.15 ms a frame with a unit filling the screen, nothing at play zoom). Console remaster_fine_metal 0|1.
  //  - cloudLayout (World::clouds.mix 0 / 1 / 2; render b6e66de, request 56, Chris 2026-11-06; the third value render
  //    135feb4a, request 75, Chris 2026-11-11): the 3D clouds' Cloud Layout. 1 Mixed, at random places and of mixed
  //    sizes (the default; Chris tuned it on 2026-11-09, untouched); 0 Even, in rows of one size, as before; 2 Varied,
  //    clouds of more sizes in a fair sky (wide masses, middling clouds, few of the smallest, clearer sky between).
  //    Only with the 3D clouds (Atmosphere). Console remaster_cloud_layout 0|1|2 (or even|mixed|varied).
  //  - stormCells (World::stormCells, render 309e718, request 57; Chris 2026-11-06 "Yes, keep it"): a storm's clouds in
  //    towering cells (Storm Clouds: Cells); off = Plain, the storm as before. Only with the 3D clouds (Atmosphere).
  //    Console remaster_storm_clouds 0|1.
  //  - starryNight (World::starryNight, render acf9384, request 58; Chris 2026-11-07: "a beautiful starry night"):
  //    the night sky deep and starry, the band and the moon's halo (Night Sky: Starry); off = Plain, as before.
  //    Console remaster_night_sky 0|1.
  //  - shoreSoak (water.shoreSoak): the bed under the shallows drawn soaked as the wet beach; off: as before.
  //    Console remaster_shore_soak 0|1.
  //  - shieldBend (energy.bend, energy.steadyUnits): how much an energy shield bends what is behind it; 0 Off (bend 0),
  //    1 Subtle (0.35, units and structures standing under it never bent: the default), 2 Full (1, everything behind
  //    bent: the look of 2026-10-28). Only with Energy Shields on (energyShields). Console remaster_shield_bend
  //    off|subtle|full or 0..2.
  //  - unitGlow (hullGlow 0..1, default 0.75): how strong a unit's own glow (its 'hull' lamps) is at night; from it
  //    hullReach = 0.4 + 0.6 * unitGlow (0.85 at the default), half of it in the air below 1 (hullAir); at exactly 1 the
  //    glow as before the big test (hullAir 1, hullEvenColours and hullShare off). Console remaster_unit_glow 0..1.
  //  - sharpen (post.sharpen 0..1, default 0.5): the last pass's sharpening; 0 none, as before. Console
  //    remaster_sharpen 0..1.
  //  - remasteredGate (World::remasteredGate): the quantum gateway's field remade (with the modern look and the
  //    remastered effects); off: the original's texture. Console remaster_gateway 0|1.
  //  - ghostLook (World::ghostLook 1 / 0): a queued structure's ghost see-through as the original's UnitPlace; off: the
  //    solid model in one colour, as before. Console remaster_ghost_look 0|1.
  //  - guideOverGrass (World::guidePull 1.2 / 0): a building site's outline and the placement guide drawn over the
  //    grass with a dark edge; off: in the ground cover, as before. Console remaster_guide 0|1.
  //  - cloakLook (World::cloakLook): a cloaked unit as the original draws it, a shimmer in its faction's shield colour;
  //    off: as an ordinary unit. stealthLook (World::stealthLook, ours): the player's own and allied units hidden from
  //    radar in a veil; off: as ever; calmVeil (World::calmVeil): a faint steady edge in place of the
  //    flowing one. Consoles remaster_cloak_look 0|1, remaster_stealth_veil off|flowing|calm (0|1|2).
  bool oceanGlitter = true, shoreSoak = true, remasteredGate = true, ghostLook = true, guideOverGrass = true;
  bool cloakLook = true, stealthLook = true, calmVeil = false, seaSparkle = false, clearWater = true, shipMotion = true, clearStreams = true, shipWaves = true, unitDetail = true, fineMetal = true;
  int cloudLayout = 1;
  // The renderer's looks of 2026-12-22 (WorldPicture::SetNewLook, its request 104; Chris: "100% we using all of that"):
  //  - deepClouds: the 3D clouds with shape, lit edges and depth, 0 off, 1 Light (drawn more coarsely), 2 Full (the
  //    default); with Atmosphere. The renderer's own numbers are 0, 2, 1 (DeepCloudsLook). Console remaster_deep_clouds.
  //  - effectsLight: fires, shots and blasts light what stands round them. Console remaster_effects_light 0|1.
  //  - shallowLight: the light net on a shallow bed follows the waves; with the Real Ocean; built into the water as a
  //    map opens, so from the next map. Console remaster_shallow_light 0|1.
  //  - openSea: the open sea's gusts, slicks and light through the crests (kDeepSea, its request 107; Chris, 2026-12-23: "Yes, turn
  //    it on"); with the Real Ocean, from the next map as the shallows. Console remaster_open_sea 0|1.
  //  - aeonBuild: the Aeon's build effect, 0 our earlier one, 1 blue, 2 gold (the renderer's numbers); with Battle Effects;
  //    in no preset level. Console remaster_aeon_build earlier|blue|gold (0|1|2).
  //  - seraBuild: the Seraphim's build effect, drawn in light and then plate by plate (false: our earlier one); with
  //    Battle Effects; in no preset level. Console remaster_sera_build earlier|light (0|1).
  int aeonBuild = 1;
  bool seraBuild = true;
  int deepClouds = 2;
  bool effectsLight = true, shallowLight = true, openSea = true;
  //  - realOcean: the waves, crests and foam of the sea (WorldPicture::SetRealOcean, our request 104), apart from Weather
  //    Effects since 2026-12-25; -1: never said, as the weather effects. Console remaster_real_ocean 0|1.
  int realOcean = -1;
  bool RealOcean() const { return realOcean < 0 ? weatherEffects : realOcean > 0; }
  int DeepCloudsLook() const { return deepClouds <= 0 ? 0 : deepClouds == 1 ? 2 : 1; }
  bool stormCells = true, starryNight = true;
  // warpInColours (World::warpInColours, the renderer's request 67): a commander's warp-in in its faction's colours;
  // off: the earlier warp-in. Console remaster_warpin_colours 0|1.
  bool warpInColours = true;
  // waterFxMirror (World::waterFxMirror, the renderer's request 69): the water mirrors blasts, fire, beams, tracers,
  // trails and shield shells; off: none of them, as before. Console remaster_water_mirror 0|1.
  bool waterFxMirror = true;
  int shieldBend = 1;
  float unitGlow = 0.75f, sharpen = 0.5f;
  // Haze & Mist (ours; Chris on the menu flight's dusk, 2026-11-09: "mist/haze should be an option we can adjust like
  // unit glow"; the renderer's World::hazeMist, its answer to request 50): how much of the clear weather's haze and
  // mist the modern look shows, 1 as made, 0 clear air, up to 2. The weather's own fog, storm and snowfall stay, and
  // the original look has none of it. A taste setting: no preset level sets it. Console remaster_haze_mist 0..2.
  float hazeMist = 1.0f;
  // Colour Vision (ours, the Interface tab; Chris, 2026-10-23): the armies' colours as the player SEES them replaced by
  // a palette that stays apart for a kind of colour blindness: 0 Off (the original's colours), 1 Deuteranopia,
  // 2 Protanopia, 3 Tritanopia, 4 High Contrast (session_bindings.cpp, ColorVisionColor). Only what is shown changes:
  // the simulation keeps its army colours, so a replay is the same with it on or off.
  int colorVision = 0;
  // Menu Background (ours, the Interface tab; Chris approved 2026-11-08, docs/ui-menuflight.md): what plays behind the
  // main menu, 0 Remastered Flight (the live battle over Seton's Clutch Remastered: app/menu_flight.h),
  // 1 Original Dusk (the menu's background as before: stock Seton's in the evening), 2 Still (one picture, the lightest),
  // 3 Film (a looped video filmed ahead, its first frame shown at once: draw/film.h; Chris 2026-12-18; the default since
  // his "For now go live" of 2026-12-18; without a film the flight plays: GameSession::FollowMenuMode).
  // Menu Battle Sound: the flight's battle heard from afar (true: Distant) or not (false, the default: music only, the
  // original's menu). Consoles remaster_menu_background flight|dusk|still|film, remaster_menu_sound off|distant.
  int menuBackground = 3;
  bool menuBattleSound = false;
  // The Sound tab's Sounds (docs/ui-options-layout.md): true, the remastered ones where there is one (sound/remastered.h);
  // false, the default until Chris has tuned them, the original's. Console remaster_sounds original|remastered.
  bool remasteredSounds = false;
  // The Sound tab's Echo of the Place (sound/place.h): the world's sounds come back from the walls round them, and are dull
  // under water. true, the default (Chris heard it on 2026-12-22); false: as the original. Console remaster_place_echo off|on.
  bool placeEcho = true;
  // cam_DefaultMiniLOD (the minimap's mesh level; FAF's minimap.lua and multifunction.lua set it from the profile's
  // "Disable meshes", disableMinimapMesh, ticked by default: ConExecute("cam_DefaultMiniLOD 0"), else "... 1.8"): not 0,
  // the minimap stamps the script's meshes (pings, beacons) under its icons (the renderer's SetMinimapMeshes, render
  // 4a061d2). INFERRED: 0 until the script sets it (it does when the minimap is made).
  float minimapLod = 0;
  // ren_DecalFadeFraction (a float at 0xf579c0, 0.5 at first; FAF's gamemain.lua sets 0.25 at a game's start): the
  // share of its LODCutoff a decal is drawn whole up to; from there it fades to nothing at the cutoff
  // (CWldTerrainDecal::GetLODAlpha 0x89d400: 1 - (clamp(d, L f, L) - L f) / (L - L f), L its cutoff +0x80; a decal
  // with a near cutoff +0x84 comes in the other way over L f .. L). Kept for the picture: the renderer's decals fade
  // their own way for now (render/decals.cpp, the last fifth; the ui's request to the renderer).
  float decalFadeFraction = 0.5f;
  // The Photographic Look (the renderer's World::photoLook, render/photo_look.h; Chris, 2026-10-18: "an option in
  // game as in you can choose which one you want"): 0 off (today's picture), 1 Natural (the adapting eye and the lens
  // touches with today's colours: the grade "plain"), 2 Film, 3 Warm, 4 Cold War (the graded looks). A style pick, not
  // a quality step: Off unless chosen (the renderer's proposal, told to Chris), in no preset. Modern look only.
  int photoLook = 0;
  // The Season (the renderer's WorldPicture::SetSeason, render/season.h; Chris, 2026-10-18: seasons as a player's
  // option, visuals' autumn art for SETONS_R): 0 Summer (today's), 1 Autumn (where the map has an autumn look: its
  // ground, plants and props in autumn art, leaves in the wind, autumn weather). A style pick: Summer unless chosen,
  // in no preset; the picture's alone (the simulation keeps the map's blueprints), taken when a map opens.
  int season = 0;
  // Whether the graphics card can ray trace (WorldPicture::RayTracingSupported, asked after a picture opened,
  // the menu's or a game's): -1 not known yet, 0 no, 1 yes.
  int rayTracingSupported = -1;
  // What the graphics device the picture RUNS on is (WorldPicture::CardKind, asked after a picture opened): 0 not known
  // (yet), 1 a card of its own, 2 graphics built into the processor, 3 the processor itself (software). For a first
  // start's settings (moho64ui_CardKind, /moho64ui/lua/firstadvice.lua StartLow; Chris, 2026-12-22: built-in graphics
  // start at Low).
  int cardKind = 0;
  // Whether the player should be told what draws the picture (WorldPicture::CardConcern, asked after a picture opened): 0 no,
  // 1 the processor itself, 2 the graphics in the processor although there is the card `cardPassed`, 3 an NVIDIA card on
  // Linux's open driver; the names as the drivers give them. Said once by the main menu (/moho64ui/lua/cardnotice.lua).
  int cardConcern = 0;
  std::string cardTaken, cardPassed;
  // The scene's samples a pixel of the game's picture now drawn (render::gSceneSamples, taken when its world was made
  // and fixed while it lives; set by GameSession's picture with every scene it is given; 0 before any), and whether
  // FSR 3 and Frame Generation are given to it (the player's choice, or kept on until the next map: GameSession's
  // SetScene). FSR 3 and Frame Generation are drawn only at one sample, and the samples change only when a map opens,
  // so a switch of either that needs other samples waits for the next map (the Options' rows say so:
  // moho64ui_TemporalWaits).
  int pictureSamples = 0;
  bool pictureTemporal = false, pictureFrames = false;
  // The game's own graphics settings (its Video tab; Chris, 2026-10-15: they drive the renderer's
  // switches and mean what they say): graphics_Fidelity 0..2 (Low: no ambient occlusion, plain
  // ground), shadow_Fidelity 0..3 (Off: none; Low, Medium: the sun's; High: the lamps' too),
  // SC_AntiAliasingSamples (the scene's samples 1 / 2 / 4, from the next picture made),
  // SC_CameraScaleLOD 0..2 (model detail 0.5 / 0.75 / 1). Until told: today's full look.
  int fidelity = 2, shadows = 3, sceneSamples = 4;
  // The original's two debugging switches of the mouse's selection (console variables, CWldSession::CanSelectUnit
  // 0x865830 and ReleaseDrag 0x865920): with UI_SelectAnything and cheats on, the mouse selects any unit, the
  // player's or not; with ui_DebugAltClick, Alt and a click on another army's unit looks through that army.
  bool selectAnything = false, debugAltClick = false;
  // The samples a pixel the scene is drawn with: the player's Anti-Aliasing, or 1 under FSR 3.
  // (frame generation too: the renderer makes frames between only at one sample, world.cpp; with MSAA on it did
  // nothing, Chris's big test 2026-11-01, render request 52)
  int SceneSamples() const { return temporalUpscale || frameGeneration ? 1 : sceneSamples; }
  float meshDetail = 1.0f;
  // ren_MipSkipLevels 0..2 (the game's Texture Detail: High 0, Medium 1, Low 2): the largest sizes
  // of each big texture left out, from the next picture made (WorldPicture::SetTextureDetail).
  int textureDetail = 0;
  // Texture Streaming (the renderer's [texstream] / [streamon], WorldPicture::SetTextureStreaming; Chris, 2026-12-18: "Yes,
  // on by default"): a unit's texture larger than 512 made at a smaller size first, its full size once it is drawn large
  // (less card memory, the same picture up close); off: every texture at its full size from the start, as before. Taken
  // by the next map opened (a game's, the menus'), as the Texture Detail. Console remaster_texture_streaming 0|1.
  bool textureStreaming = true;
  int TextureStreamingSide() const { return textureStreaming ? 512 : 0; }  // (the renderer's side: 512 Chris's default)
  // "Graphics API" (Chris, 2026-10-15): Vulkan in place of Direct3D 12, the default; taken when a
  // picture is made (WorldPicture::SetVulkan before Open). Always true where there is no Direct3D 12.
  bool vulkan = !HasDirect3D12();
  // The graphics card the player asked for (WorldPicture::SetWantedCard's key, the Remastered tab's Graphics Card; Chris,
  // 2026-12-24: "Is there a way to force main gpu ... or have a option?"); empty: the renderer's own choice. Given to the
  // renderer once, before the first picture (TakeWantedCard): a change counts from the next start.
  std::string card;
  // "Look" (Chris's rule: every new look is a player's option, the original's way included): the
  // renderer's original look of lighting, sky, water, ground shading, unit shaders, glow and the
  // build look all together (World::look, the viewer's key L), at once; the other looks stay apart.
  bool originalLook = false;
  // "Unit Models" (Chris, 2026-12-30): the original game's units in place of our remastered ones (World::originalUnits),
  // also during a match; the picture alone. Console remaster_unit_models remastered | original.
  bool originalUnits = false;
  // "Map Edge" (Chris, the same day: "it would just hide our outside map"): what lies round the map, over the lobby's
  // choice (GameSession::Sky::edge, the same words) and also during a match. Empty: as the lobby, the mission or the
  // record has it. Console remaster_map_edge lobby | beyond | mirror | frame.
  std::string mapEdge;
  // The strategic icons (the game's "Scale strategic icons", ui_StrategicIconScale 1 / 1.5 / 2, and
  // "Always Show Strategic Icons", ui_AlwaysRenderStrategicIcons; the renderer's StrategicIcons
  // playerScale and always), and the modern look's glow (Bloom Render, ren_bloom, and Bloom
  // Intensity, ren_BloomBlurKernelScale 1.0..1.7; World::bloom, bloomIntensity). From the next frame.
  float iconScale = 1.0f;
  bool iconsAlways = false;
  // The cinematics' and the score screen's switches (console UI_NisRenderIcons, ren_SelectBoxes,
  // ren_Oblivion; gamemain.lua's NIS mode, score.lua): the strategic icons, the selection marks, the
  // world itself (off: black under the interface). WorldPicture::SetStrategicIcons,
  // SetSelectionMarks, SetWorldShown (renderer request 27).
  bool strategicIcons = true, selectionMarks = true, worldShown = true;
  // The shots seen from far up and the hit unit's blink, the original's console variables at its values (the renderer's
  // shot_icons.h ShotIconSettings and WorldPicture::SetIconBlink): UI_StrategicProjectileLOD, ui_ProjectileIconScale,
  // UI_RenProjectileGlowMin / Max / Period, UI_RenProjectileIcons, UI_forceWeaponsToYellow, UI_RenProjectileGlow;
  // ui_StrategicIconBlinkDuration and ui_StrategicIconBlinkRate.
  struct ShotIcons {
    float fromZoom = 128, size = 1, glowMin = 0.01f, glowMax = 0.15f, glowSeconds = 2;
    bool symbols = true, yellow = true, glow = true;
    float blinkSeconds = 0.5f, blinkRate = 0.6f;
    bool operator==(const ShotIcons&) const = default;
  } shotIcons;
  // ui_RenderIcons (0xf57b27, on at first; the key action Render_Icons): off, no strategic icon is drawn for a unit that
  // is neither selected nor under the mouse (READ 0x85c0b1: those two, bytes +0x55 and +0x56 of the icon's record, still
  // are: which is which is INFERRED). Here off leaves them all out, as the cinematics' switch does.
  bool iconsDrawn = true;
  bool bloom = true;
  // ren_MinimapRanges (FAF 3840: the minimap's range rings drawn only while on, Cartographic::Render 0x7d19ff): given to
  // the picture, whose minimap draws the rings since 31 December 2026 (WorldPicture::minimapRanges).
  bool minimapRanges = true;
  float bloomIntensity = 1.5f;
  // ui_SelectTolerance (FAF's world view sets it from the options' Selection Threshold, 10 / 10 /
  // 20 for normal play, reclaim mode and replays, and -1000 in its ignore mode, where clicks pick
  // no unit) and ui_CommandClickScale (its ignore mode's 0: no waypoint is clicked; waypoints are
  // not clickable here yet). Below 0 nothing is picked under the mouse; otherwise the renderer's
  // own margin applies (World::UnitAt: ten pixels, the option's default).
  float selectTolerance = 10.0f;
  float commandClickScale = 1.0f;
  // The extractor's snap while a building that goes on a deposit is placed (worldview.cpp SnapToDeposit): the
  // console variables ui_ExtractSnapTolerance (map units; FA exe 0xf57a94, 20 in the exe, and every world view's
  // creation takes WorldViewParams.ui_ExtractSnapTolerance of /lua/ui/controls/worldview.lua when it has one, FAF's
  // 4.0: 0x86e974), ui_MinExtractSnapPixels and ui_MaxExtractSnapPixels (0xf57a98, 0xf57a9c: 20 and 90; the exe
  // reads no script value for these two, so FAF's 10 and 1000 in that table stay unused).
  float extractSnapTolerance = 20.0f;
  float extractSnapMinPixels = 20.0f, extractSnapMaxPixels = 90.0f;
};
LookSettings& Looks();
// The names players give their units, as the original draws them under the life bars (its console
// variables ui_RenderCustomNames, ui_CustomNameColor, ui_CustomNameFontSize, ui_CutsomNameFont, as
// spelt there; FA exe descriptors 0xf5b2d0.., defaults: on, 0xff00aa00, 12, "Arial"; the game's
// option "Always Show Custom Names" sends 0 at the start). Read by a helper from the exe (REQUESTS 23).
// Below them, a unit's selection sets (its control groups: "1 3 "), as sub_85E3A0 draws them:
// ui_RenderSelectionSetNames (on in the exe and never set by the game's scripts at the start; a key
// action toggles it) and ui_SelectionSetNamesColor (0xff00aa00); the same font.
struct CustomNameStyle {
  bool on = true;
  uint32_t color = 0xff00aa00u;
  int size = 12;
  std::string font = "Arial";
  bool setsOn = true;
  uint32_t setsColor = 0xff00aa00u;
};
CustomNameStyle& CustomNames();
// The command graph's console variables (the order lines while Shift is held; FA exe objects
// 0xf5aee0..0xf5af80, their values at 0xf57cc0..0xf57cdc), at the exe's defaults. Each time the graph
// is made (Shift pressed) the game's /lua/ui/game/commandwaypoint.lua CommandWaypointParams writes
// over them (0x825150: 32, 35, 2, 1, 7, 100, 1, as the stock file has them); the console sets them
// too (ui_CurveSegments 40 ...). ui_CommandClickScale stays in LookSettings (commandClickScale).
struct CommandGraphVars {
  int curveSegments = 20;          // ui_CurveSegments: the points of a leg's curve, less one
  float curveSmoothness = 50;      // ui_CurveSmoothness: how far the curve bends, in leg widths
  float pathSmoothness = 2;        // ui_PathSmoothness: the path preview's tangents are at most this long
  // ui_DrawPathPreview (0x10a6443, "Turns on/off the arrow line"): the command graph's drawing draws the path
  // preview (0x82a380); ui_PathPreview (0x10a6448, "Turns on/off the pathfinding preview line"): it draws the path
  // the simulation found instead of the straight arrow line. Both off in the original, which nothing turns on; the
  // Interface tab's Path Preview (ours) sets ui_DrawPathPreview.
  bool drawPathPreview = false;
  bool pathPreview = false;
  int maxNodeUnits = 1;            // ui_CommandGraphMaxNodeUnits: the most a leg counts for at a node
  float minWaypointSize = 7;       // ui_MinWaypointSize, pixels (half the mark's side)
  float maxWaypointSize = 100;     // ui_MaxWaypointSize
  float waypointLineScale = 1;     // ui_WaypointLineScale: every leg's width times this
  // ui_MaxTextLOD (0xf57ccc, "LOD level that timer text dissapears"; the Lua file does not set it): a
  // node's time-left text in the normal state is not drawn where the camera's level of detail is
  // this or more (OrderEta)
  float maxTextLod = 80;
};
CommandGraphVars& GraphVars();
// A unit's custom name (nullptr: none or no such unit), its selection sets as the original writes
// them ("1 3 ": sorted, each with a space after; "" for none), and whether any unit has a name or a
// set (user_units.cpp).
const std::string* CustomNameOf(lua_State* L, uint32_t id);
std::string SelectionSetsText(lua_State* L, uint32_t id);
bool AnyCustomNames(lua_State* L);
bool AnySelectionSets(lua_State* L);
// The frame rate the player's options ask for. Ours: "Frame Rate" in the Remastered tab (Chris,
// 2026-10-15, via the renderer track: "have options for all and default is vsync on"):
// remaster_frame_rate vsync | uncapped | <frames a second>. The game's own two, "Vertical Sync"
// (SC_VerticalSync) and "Frametime" (SC_FrameTimeClamp, the shortest frame in milliseconds),
// set the same when changed in the menu. The window's loop keeps to it.
// "Low Latency" beside it (the renderer's latency limiter, look 7 of Chris's list of 2026-10-17, render 0ed9975;
// WorldPicture::SetLowLatency on the window's pictures, WaitForNextFrame before each frame's input):
// remaster_low_latency 0 | 1. ON by default (Chris, 2026-10-18: every new thing on; the renderer's ask).
struct FramePacing {
  bool verticalSync = true;   // the screen's own rate
  double frameMs = 8;         // otherwise the shortest frame; 0: as fast as it goes
  bool lowLatency = true;     // one frame waiting to be shown, each begun just in time
};
FramePacing& Pacing();
// A replay held by its viewer (the player's pause while watching: SessionRequestPause in a replay): no beat at all
// runs meanwhile, not even a paused one, since a paused beat changes the simulation's state (the destroy queue, the
// id pools' quarantine) and a replay's outcome must not depend on when it was paused while watched (the engine,
// 2026-10-20: INFERRED for the original's viewer, not read). The simulation's own pause (pauseOwner) is the
// recorded game's. SessionIsPaused answers true for either in a replay.
bool& ReplayHeld();
// The performance statistics drawn over the interface (docs/performance-lessons.md 5.5 and 6):
// the console's remaster_stats [on|off] (no value: toggles), bound to a key by the program's own
// key action "remaster_stats" (Ctrl-Alt-S at first). Drawn by the window's loop (run_window.cpp).
struct StatsOverlay {
  bool on = false;
};
StatsOverlay& Overlay();
// Where a live window's frame time goes (for the log at the end of a window run): the world's
// picture (WorldPicture::Draw: the renderer's frame and its read-back), in seconds and calls.
struct FrameTimes {
  double worldDraw = 0;
  int worldDraws = 0;
  int heldPictures = 0;  // frames whose moment lay past the newest beat there was: the world stood still
  // while the game is behind: the time from a beat's end on its thread to the next one's start, the part of it that is
  // this thread's work for the beat (its sync to the scripts, the next one's orders), and how many
  double beatGaps = 0, gapWork = 0;
  int gaps = 0;
  double simLuaKB = 0;   // the simulation's Lua heap after the last beat (lua_getgccount; the stats overlay)
  // the game's beats: the simulation's own, the picture's per-beat update, the sounds
  double simBeats = 0, pictureBeats = 0, soundBeats = 0;
  // the beat's sync to the interface's scripts (UserState::DeliverSync), in its parts: the units' objects and the copies
  // from the simulation, the sync's table read, OnSync and the panels' refresh, OnBeat; and the whole most of one beat
  double syncUnits = 0, syncRead = 0, syncScripts = 0, syncBeat = 0;
  double soundBeatMost = 0, syncMost = 0;  // (since the program's start: RestartFrameStats sets them to 0)
  int beats = 0;
};
FrameTimes& Times();
// The long-frame log: each frame of a live window longer than its threshold from the one before is logged with the
// parts of the frame (run_window.cpp), the card's time (the newest frame the card finished, as the world's picture
// last gave it: WorldPicture::LastStats().gpuMs; left out when no picture was drawn in the frame) and what ran long
// in it: an engine function the scripts called (with the variable set: the binding profile is on with it), a part of
// the host's step (main.cpp), a Lua collection of the interface's state or the simulation's (lua_gpg_prof_gc). A tool
// for finding the hitches; only the window's thread notes (a collection on the beats' thread is counted apart:
// BeatThreadGcMs; what a game's state made on the loading thread does there is left out).
// MOHO64UI_LONG_FRAMES=<ms> sets the threshold (16 when it is not a number), =0 or =off turns it off. Unset, a live
// window logs the frames longer than kWindowDefaultMs (LongFramesInWindow, from its thread before its first frame; the
// renderer's request 79, 2: an outside machine's log names its hitches too) and a run without a window none (its own
// watchdog, main.cpp, is apart). The window's default writes at most LongFrameLimit::kLines lines a minute
// (LongFrameLimit); with the variable set every long frame has its line.
// The limit of the long-frame lines (a bad stretch must not flood the log): a minute begins with a long frame (the
// first after the last minute ended); of its long frames the first kLines are written, the others counted, and when
// the minute ends (Tick, each frame; Flush, at the window's end) one line says how many were not written and the
// longest of them. Plain numbers, no window: the test ui/tests/long_frames_limit.lua runs it through
// moho64ui_LongFrameLimitForTests (keymap.cpp).
struct LongFrameLimit {
  static constexpr int kLines = 30;
  static constexpr double kMinuteSeconds = 60.0;
  double from = -1;  // the minute's start, s (the window's clock); below 0: none running
  int written = 0, held = 0;
  double heldLongestMs = 0;
  int heldLongestFrame = 0;
  // each frame, before Take: when the minute running has ended, the line about those not written in it ("" when
  // none were, and while it runs)
  std::string Tick(double seconds);
  // a long frame: true when its line is to be written, false when it is only counted
  bool Take(double seconds, double ms, int frame);
  // the window's end: the line about those not written in the minute that has not ended ("" when none)
  std::string Flush();
};
struct LongFrameLog {
  // (33 since 2026-11-27, Chris's idea 2, "stutter details in the log by default": until then 100, and a stutter one
  // feels at 60 frames a second is a frame of two or three; his own launchers have set 33 since October)
  static constexpr double kWindowDefaultMs = 33.0;
  double thresholdMs = 0;  // 0: off
  float cardMs = -1;  // this frame's: the card's time the world's picture last gave (below 0: no picture drawn)
  LongFrameLimit limit;  // (the window's lines)
  std::thread::id thread;  // the window's
  struct Entry {
    const char* what;  // (a name that stays)
    double ms;
    int leftMB = -1;  // a Lua collection's: the heap left after it, the size of the next one's work (below 0: none)
    std::string Text() const;  // "what", or "(what, 123 MB left)"
  };
  std::vector<Entry> notes;  // this frame's
  // The list lives as long as the program, and a note may come while this thread works in the game's own block of
  // memory (core/sim_heap.h): the list grows outside it (Add), and a name given here must not lie in it.
  void Note(const char* what, double ms, int leftMB = -1) {
    if (thresholdMs > 0 && ms >= 0.5 && std::this_thread::get_id() == thread) Add(what, ms, leftMB);
  }
  void Add(const char* what, double ms, int leftMB);
  // While a launch loads (GameSession: BeginLoad to FinishLoad): what the renderer noted off the frames' thread
  // (render/hitch_log.h: its pipelines made in the background, the map opening behind's models and textures), which a
  // frame's line leaves out; summed by kind, the longest kept, for one line at the load's end (Chris's big test,
  // 2026-11-01: 51 s of load, ~2 s of it in the log). The window's thread alone.
  bool loading = false;
  struct Aside {
    std::string kind;
    int count = 0, kept = 0;
    double ms = 0, driverMs = 0;
  };
  std::vector<Aside> asides;
  std::vector<std::pair<std::string, double>> longestAsides;  // (the 8 longest, what and ms)
  void NoteAside(const std::string& what, double ms);
  std::string AsideSummary() const;
};
LongFrameLog& LongFrames();
// MOHO64UI_LONG_FRAMES as it is set: below 0 not set, 0 off ("0", "off", a number not above 0), else the threshold.
double LongFramesVariable();
// Whether a long frame's line also names what ran long in it (the engine functions the scripts called, the control
// whose Draw took longest): with the variable set to a threshold, and, since 2026-11-27, in a live window with the
// variable not set (SetLiveWindowRun: said by the host once its options are read, before the first state is made,
// because the functions are wrapped for timing as they are registered). Measured before it became the default
// (the suite's job `scale`, 5,000 units, on CPUs 0-15, twice each): a paused frame 0.57 and 0.67 ms without the
// timing, 0.81 and 0.63 ms with it (inside the runs' own spread); the one cost seen is the selection of all 5,000
// units at once, 42 ms without and 49 to 53 ms with (about 70 ns for each engine function called).
void SetLiveWindowRun(bool live);
bool LongFrameDetail();
// A live window's loop, on its thread before its first frame: with the variable not set, the log on at
// kWindowDefaultMs on this thread (the Lua collections' hook with it); one line says which case it is.
void LongFramesInWindow();
// Whether this is the program's main thread (the one the first user state was made on: the front end's); a session's
// state is made on the loading thread (main.cpp), and what its scripts do there that touches what the main thread
// owns waits for it or is left out (the sound system's language, the profile's counts).
bool OnMainThread();
// For the tests: a whole Lua collection of `sim`'s state on this thread while it works in the game's block, by the
// call a beat or a paused beat run on this thread makes (Sim::CollectorStep; here asked to finish the cycle), noted in
// an empty list. Gives the note's text and whether the list and the names in it lie outside the block ("" and false when nothing was noted: the log off, or
// under 0.5 ms).
std::string LongFrameCollectionForTests(Sim& sim, bool* outside);
double BeatThreadGcMs();  // the Lua collections on the beats' thread so far, in ms (with MOHO64UI_LONG_FRAMES)
// The graphics card's time per frame of a game's world picture, for the first-start graphics check (this program's
// own, not the original's: ui/data/hook/lua/ui/game/gamemain.lua; Chris, 2026-10-18: "if the PC can't hold 60 fps,
// turn ray tracing off first, then step the preset down"). The game's script starts a measurement
// (moho64ui_MeasureFrameCost) and reads its result (moho64ui_FrameCost). The window's loop gives it the card's time
// of every frame of the game's picture it shows (WorldPicture::LastStats().gpuMs: the card's own, not the frame
// interval, which vertical sync holds at the screen's rate); the first kSettle frames after the start are left out
// (the card's times come back a few frames late, and a setting just changed must have reached the picture), then
// kSamples frames make the result, their median. A run without a window draws no frames on the card and never
// finishes a measurement. In a run with a test script (TestFileWritesAllowed) moho64ui_SetFrameCostForTests(ms)
// makes every frame of a game count as one of that many milliseconds (GameSession::Advance), and the card's own
// are left out.
struct FrameCostMeter {
  static constexpr int kSettle = 30, kSamples = 120;
  bool measuring = false;
  int settle = 0;
  std::vector<float> samples;
  float result = -1;  // the last measurement's median, ms; below 0: none (or one under way)
  float fakeMs = -1;  // the tests' time a frame; below 0: none
  void Start();
  void Note(float gpuMs);  // a frame of the game's picture, the card's milliseconds (0: not known, left out)
};
FrameCostMeter& FrameCost();
// moho64ui_RestartFrameStats() (a test run's script only, TestFileWritesAllowed): the window's per-frame totals of the
// run (its "window: per frame" and "frame to frame" lines at the end) start again, after the usual warm-up, as when
// another state is shown: a measurement of one part of a game (replay 42's late part, reached at a higher speed).
// Only in a window run of --frames 600 or more (the warm-up is 300 frames; a shorter or unlimited run has none), and
// only when 300 frames still come after the request; any interface script of a test run may ask. The log says when.
// The window's loop takes the request (TakeFrameStatsRestart: true once per request).
bool TakeFrameStatsRestart();
// The unit under the mouse in the main world view (0xffffffff: none, or the mouse is over
// something else), by the picture last drawn (worldview.cpp); an army's colour as scripts take
// colours, "aarrggbb" (session_bindings.cpp; army counted from 1).
uint32_t UnitUnderMouse(lua_State* L);
std::string ArmyColorOf(lua_State* L, int army);
// The world camera (worldview.cpp): show a box of the world, at once or in `seconds` (the
// original's camera slot 13, FA exe 0x7a83e0); the entity ids of the units in the main world
// view's picture (false without a picture; then PlaceInCameraView says roughly whether a place
// is in view); the place of the world under the mouse (false without a world view).
void WorldCameraShowBox(lua_State* L, const float lo[3], const float hi[3], float seconds);
// The world camera goes to the first living one of these units at once, at the zoom it has.
void WorldCameraGoTo(lua_State* L, const std::vector<uint32_t>& ids);
// The cinematic camera for replays and the photo (worldview.cpp; ours, not the original's: the renderer's
// CineCamera and TakePhoto, Chris's approval of 2026-10-17). The console's remaster_cinecam [on|off] (no word:
// it turns over), in a replay only (in a game one plays it says so and does nothing): on, it takes over from the
// main world view's camera, following the first selected unit when there is one; any camera input of the player's
// or a script's move of that camera hands it back. remaster_photo: the world at twice the view's size, as a PNG in
// <the preferences' folder>/screenshots, named by the PC clock's date and time (in any game).
void CineCameraCommand(lua_State* L, const std::string& value);
void CinePhotoCommand(lua_State* L, const std::string& rest = std::string());
// `weather <kind> [strength]` (ours): the weather of this player's picture (maui/worldview.cpp).
void WeatherCommand(lua_State* L, const std::string& rest);
// `timeofday <hour|dawn|day|dusk|night|auto>` (ours): the hour of this player's picture (maui/worldview.cpp).
void TimeOfDayCommand(lua_State* L, const std::string& rest);
// Dump_Frame, the game's "Take a screen shot" (Ctrl-F): the window as it shows, interface and all, as a PNG beside the photos.
void ScreenshotCommand(lua_State* L);
// cam_SetLOD <camera> <scale> (worldview.cpp): the LOD scale of a camera, as the original's console command sets it.
void CameraLodCommand(lua_State* L, const std::string& rest);
// UI_TrackUnit <camera> ... (worldview.cpp): each named camera follows the selection, or lets go (the original's).
void TrackUnitCommand(lua_State* L, const std::string& rest);
// The photo mode (worldview.cpp; ours, not the original's: Chris's approval of 2026-10-18, the visuals session's look
// 7). The console's remaster_photo_mode [on|off] (no word: it turns over; the key "Photo mode", Alt-P at first), in a
// game or a replay: a free camera, the picture's own time of day, weather and lens, and photos up to four times the
// screen's size; in a game one plays alone and in a replay the game pauses meanwhile. While it is open the photo
// mode's keys go to it before the key map (PhotoModeKey: true when the key was its own, and no key map action runs).
void PhotoModeCommand(lua_State* L, const std::string& value);
bool PhotoModeKey(lua_State* L, int vk, bool repeat);
bool PhotoModeOpen(lua_State* L);
bool UnitsOnScreen(lua_State* L, std::vector<uint32_t>* ids);
bool PlaceInCameraView(lua_State* L, const float place[3]);
bool MouseWorldPlace(lua_State* L, float out[3]);
// The global __EngineStats, the statistics scripts read (engine_stats.cpp); how many units the interface knows of.
void SetEngineStats(lua_State* L);
size_t UserUnitCount(lua_State* L);
// The ground under a point of the screen in the main world view; false when the point is not in it.
bool ScreenWorldPlace(lua_State* L, float sx, float sy, float out[3]);
// How the unit under the mouse is to be marked (the original's choice of bracket, FA exe
// 0x7fd3f0): 0 not at all (no such unit, or it is selected and has its mark already), 1 the
// player's own or an ally's, 2 an enemy's, 3 a neutral's.
int HoverKindOf(lua_State* L, uint32_t entity);
// The living unit nearest to a place of the map, no farther than `radius` (0xffffffff: none): what
// stands in for the picture's answer when there is no picture.
uint32_t UnitNearPlace(lua_State* L, float x, float z, float radius);
std::string RightClickOrder(lua_State* L, uint32_t under);
// Reclaim of what is not a unit: the tree, rock or wreck at a place (the simulation's
// ReclaimableAt: the nearest whose box lies within `within` map units of the place). The
// selected units get a Reclaim order naming it; false when nothing reclaimable is there or the
// selection holds no unit that can reclaim.
bool IssueReclaimAtPlace(lua_State* L, const float at[3], float within, bool clear);
// The same question without the order: would a reclaim there take something? (For tests.)
bool CanReclaimAtPlace(lua_State* L, const float at[3], float within);
// Both for what the mouse's ray meets (ReclaimableOnRay): the right click and its cursor.
bool IssueReclaimOnRay(lua_State* L, const ReclaimRay& ray, bool clear);
bool CanReclaimOnRay(lua_State* L, const ReclaimRay& ray);
// Select the player's own units among these entity ids that the mouse may select; with `add` they
// join the selection instead of replacing it.
void SelectUnitsById(lua_State* L, const std::vector<uint32_t>& ids, bool add);
// The mouse's selection as the original's (user_units.cpp: CWldSession::ReleaseDrag, DragRelease,
// HandleDoubleClickSelection): a click on a unit (0xffffffff: none) with its modifiers, a box over
// these units, a double click on a unit with the units in view; and the unit the mouse is over of
// the one the picture finds (a unit on a factory's pad or on a transport: the parent).
void ClickSelect(lua_State* L, uint32_t unit, bool shift, bool ctrl, bool alt = false);
void BoxSelect(lua_State* L, const std::vector<uint32_t>& ids, bool shift);
// Of the units in a box those it would take now (the same rules), for the marks while it is being drawn.
void BoxTakes(lua_State* L, const std::vector<uint32_t>& ids, bool shift, std::vector<uint32_t>* out);
bool DoubleClickSelect(lua_State* L, uint32_t unit, const std::vector<uint32_t>& inView);
uint32_t HoverOf(lua_State* L, uint32_t picked);
// The unit the mouse points at as the original chooses it (UpdateSelection 0x86f520): of the picture's own pick
// (`picked`) and the units whose middle lies within `tolerance` pixels of the point (`nearby`), those that may be
// pointed at, the one whose place shows nearest the point. `project`: a place of the world to the view's pixels
// (false behind the camera). 0xffffffff: none. (Give the answer to HoverOf for the parent's rule.)
using PointProjector = std::function<bool(const float world[3], float* x, float* y)>;
uint32_t PointedUnit(lua_State* L, uint32_t picked, const std::vector<uint32_t>& nearby, float sx, float sy, float tolerance,
                     const PointProjector& project);
// The console commands the game's key map binds its selection keys to (user_units.cpp):
// UI_SelectByCategory [+add] [+nearest] [+idle] [+inview] [+goto] [+excludeengineers] <category
// words> (FA exe 0x866a30) and UI_ExpandCurrentSelection (0x866970: the player's units, on the
// whole map, of the kinds that are selected join the selection; no walls, no building being upgraded).
void SelectByCategoryCommand(lua_State* L, const std::string& arguments);
void ExpandCurrentSelection(lua_State* L);
// For the world's picture: the selected units' entity ids.
// `ghosts` (may be null): the buildings the player's units, selected or not, have been ordered to
// build and have not begun, each where it will stand.
// `queueShown`: the selected units' orders are to be seen (the original shows them while Shift is
// held): only then `queued` (may be null) gets the sites of the buildings in those orders, begun or
// not. (The lines of the orders: OrderLinesForWorld.)
void SelectionForWorld(lua_State* L, std::vector<uint32_t>* ids, std::vector<WorldGhost>* ghosts = nullptr, bool queueShown = true,
                       std::vector<WorldGhost>* queued = nullptr);
// The time left at a node of the order lines while Shift is held: the original's ETA text (FA exe
// 0x828610, the last step of the command graph's drawing 0x829190, in screen space), worked out by
// user_units.cpp (WorkOutEtas). Only the nodes of orders with time left (the start nodes never). The
// world view draws each (WorldView::DrawOrderEtas): white "Andale Mono" of 10 pixels, its pen one pixel
// right of the point (x + size, y, z - size) (the corner of the node's mark up and right, by the
// node's size unclamped) and its baseline the font's descent and a pixel above it, both rounded; a
// node in the normal state only where the camera's level of detail there is below ui_MaxTextLOD; none
// at all while the player's option display_eta ("Show Waypoint ETAs") is off.
struct OrderEta {
  float position[3] = {0, 0, 0};  // the node's place
  float size = 0;                 // the node's size times its state's waypoint_scale (world units)
  int state = 0;                  // 0 normal, 1 highlighted, 2 selected (0x8281e0's)
  int ticks = 0;                  // the time left, in beats (10 a second)
  std::string text;               // "ETA: %d.%02d", minutes and seconds (0x8287a1): "ETA: 1.05"
};
// The order lines and their waypoints' marks while Shift is held (`shown`), as the original's
// command graph works them out (user_units.cpp: the orders of every unit whose orders the interface
// holds, from the game's commandgraphparams.lua and commandwaypoint.lua): into the scene's
// orderTextures, orderLegs (highlighted first, then selected, then the rest), orderMarks and
// orderSettings; empty lists when not shown. `rollover`: the unit under the mouse (0xffffffff: none).
// `etas` (may be null): the time-left texts at the graph's nodes (OrderEta), for the world view to draw.
// `preview` (may be null): what the path preview needs of the view the graph is drawn in (ui_DrawPathPreview,
// user_units.cpp); its legs go before the order lines' in orderLegs.
struct PathPreviewView {
  bool cursorInWorld = false;     // the session's cursor info +0x4b0 (here: the mouse over the view, ground under it)
  float cursor[3] = {0, 0, 0};    // the place of the world under the mouse (+0x4b4)
  std::string mode, name;         // the script's command mode and its data's name (commandmode.GetCommandMode())
  // the map units a pixel spans at a place in this view (the original's w(p), dot(cam+0x2a4, p) + cam+0x2b0)
  std::function<float(const float p[3])> pixelAt;
};
void OrderLinesForWorld(lua_State* L, bool shown, uint32_t rollover, WorldScene* scene, std::vector<OrderEta>* etas = nullptr,
                        const PathPreviewView* preview = nullptr);
// The main world view's PathPreviewView (worldview.cpp; for the tests' moho64ui_OrderGraph); false: no such view.
bool MainPathPreviewView(lua_State* L, PathPreviewView* out);
// The waypoint under the mouse and dragging it, as the original's command graph and its UICommandDragger
// (user_units.cpp). `screenOf`: where a place of the world is on the screen and how many map units a pixel is
// there (false: not in view). UpdateHoveredWaypoint works out the waypoint under the mouse at (x, y) while
// `active` (Shift held over a world view whose highlight is on, not a minimap; else there is none), keeps it as
// the session's and gives it: its order's id, 0xffffffff for none. HoveredWaypointOffer: what the hovered waypoint
// offers the selection (the world view's tips, FA exe 0x870612): JoinAttack, an Attack or FormAttack none of the
// selected units carries (a double click joins it); ToPatrol, a Move or FormMove a selected unit carries that the
// selection's moves can be turned into a patrol at (the cursor's MOVE2PATROLCOMMAND, ConvertMovesToPatrol). A drag: begun
// on a hovered waypoint (false: none, or no focus army), its node moved to the ground under the mouse, let go
// (the order's new target sent when it has one; `playable` the playable rectangle x0, z0, x1, z1; gives the
// order's id for the script), or cancelled; DraggedBuildingSite: a building's order being dragged, its ghost where
// the mouse is and whether it can stand there, and `from` the order's own place (NAN: none).
// RemoveHoveredWaypointOrder: the right button let go with Shift and Ctrl (the release's own modifiers) over a
// hovered waypoint, with a focus army: its order is taken out of the queues of all the units that carry it (the
// command stream's RemoveCommandFromQueue; gone from the interface's queues at once); true: the release did that (or
// found the order gone) and gives no other order.
using WaypointScreen = std::function<bool(const float place[3], float* x, float* y, float* unitsPerPixel)>;
uint32_t UpdateHoveredWaypoint(lua_State* L, bool active, float x, float y, const WaypointScreen& screenOf);
uint32_t HoveredWaypoint(lua_State* L);
enum class WaypointOffer { None, JoinAttack, ToPatrol };
WaypointOffer HoveredWaypointOffer(lua_State* L);
bool BeginWaypointDrag(lua_State* L, uint32_t command);
void MoveWaypointDrag(lua_State* L, const float at[3]);
uint32_t ReleaseWaypointDrag(lua_State* L, const float at[3], const float playable[4]);
void CancelWaypointDrag(lua_State* L);
bool RemoveHoveredWaypointOrder(lua_State* L, bool shift, bool ctrl);
bool DraggedBuildingSite(lua_State* L, WorldGhost* site, float from[3]);
// The clicks on a hovered waypoint (user_units.cpp "Clicks on a hovered waypoint"). AttackClick: an Attack the click
// gives (SCommandModeData::HandleEvent 0x81fdad) on the unit `under` (0xffffffff: on the ground at `at`); `dbl`: the
// click is a double click, so the selection's last orders go first (the first click's attack), and on a unit, when
// `hovered` (the waypoint under the mouse as the click was pressed) is an attack none of the selection carries, the
// attack is coordinated with it and "Coordinated Attack!" shows at (sx, sy). ConvertMovesToPatrol: a Move the click
// gives, with `hovered` a move the selection's moves can become a patrol at: they become one instead (true), and
// "Patrol Initiated to location!" shows at (sx, sy); false: give the Move.
bool AttackClick(lua_State* L, uint32_t under, const float at[3], uint32_t hovered, bool dbl, bool clear, bool ctrl, bool form,
                 float heading, float sx, float sy);
bool ConvertMovesToPatrol(lua_State* L, uint32_t hovered, float sx, float sy);
// /lua/ui/uimain.lua StartCursorText(x, y, text, color, time, flash) and StopCursorText() (FA exe 0x83ecf0, 0x83edf0):
// the game's script shows a text beside the pointer (`time` seconds, -1 until stopped; `color` 0xAARRGGBB).
void StartCursorText(lua_State* L, float x, float y, const char* text, uint32_t color, float time, bool flash);
void StopCursorText(lua_State* L);
// A build template: buildings that are placed together, each where it stood beside the first
// (the original's struct_BuildTemplate: 0x823b40, entries of 44 bytes with place, order and
// blueprint; to scripts {width, height, {blueprint, order, x, z}, ...}: 0x8472f0).
struct BuildTemplate {
  struct Building {
    std::string blueprint;
    int order = 0;     // what the original sorts the buildings by
    float x = 0, z = 0;  // where it stands beside the place the template is put
  };
  float width = 0, height = 0;  // the ground the whole takes: the spacing when a row of it is drawn
  std::vector<Building> buildings;
};
// The template being placed (GenerateBuildTemplateFromSelection, SetActiveBuildTemplate), or
// nullptr when there is none.
const BuildTemplate* ActiveBuildTemplate(lua_State* L);
// How far apart buildings of a kind stand in a row (along x and along z, map units): the larger
// of the blueprint's footprint and its skirt, at least 1.
void BuildSpacingOf(lua_State* L, const std::string& blueprint, float* alongX, float* alongZ);
// Its footprint alone, in whole cells: the blueprint's Footprint.SizeX / SizeZ, else its SizeX / SizeZ rounded up (the
// game's build_templates.lua asks it so).
void FootprintOf(lua_State* L, const std::string& blueprint, float* sizeX, float* sizeZ);
// Whether a building of that kind at that site would lie over a building the player's units
// have been ordered to build and have not begun (the ground of the two meets; edges may
// touch). `adding`: the new order comes after the selected units' orders (Shift); without it
// their own queued buildings do not count, since the new order takes their place.
bool SiteMeetsOrdered(lua_State* L, const std::string& blueprint, const float position[3], bool adding);
// The sites of the building orders the interface holds (the focus army's units' BuildMobile orders; every army's
// without a focus army), each once, with its blueprint and the order's place: for the outlines the world view draws
// round them while a building is being placed (the original's DrawAllUnitSkirts, user_units.cpp). At most 600.
void BuildOrderSitesForWorld(lua_State* L, std::vector<WorldGhost>* out);
// The focus army's standing buildings among `ids` (the units in the world views), each as a site (its blueprint and
// place) with its unit's id: for the outlines the world view draws round them while a building is being placed (the
// original's build preview pass 0x854b70, user_units.cpp). None without a focus army.
struct StandingSite;
void StandingSitesForWorld(lua_State* L, const std::vector<uint32_t>& ids, std::vector<StandingSite>* out);
// gamemain.lua's OnDetectAdjacencyBonus(unit, blueprint): whether the unit beside a building of that kind gives it a
// bonus (the original's 0x83eec0, asked of each standing building whose skirt touches a building being placed).
bool AdjacencyBonus(lua_State* L, uint32_t unit, const std::string& blueprint);
std::string TakeOrders(lua_State* L);
// The console's commands that reach the simulation with the selection (user_units.cpp): DoSimCommand's message (the
// command line as given), TeleportSelectedUnits, and KillSelectedUnits / DestroySelectedUnits (destroy).
void SendSimCommand(lua_State* L, const std::string& command);
void TeleportSelectedUnits(lua_State* L);
// The console's CreateUnit <unit id> [army, 0-based] [x y]: `words` with the command's own name first (user_units.cpp).
void CreateUnitCommand(lua_State* L, const std::vector<std::string>& words);
void SelectionOrdersItself(lua_State* L, bool destroy);
// The console's IssueCommand <word>: the game's own Stop key without FAF.
void SelectionPlainOrder(lua_State* L, const std::string& word);
// The chat messages the script has sent since the last frame come back to it (session_bindings.cpp); in a network
// game also what the other players sent, and the rest of the network game's NetEvents.
void DeliverChat(lua_State* L);
// A network game's NetEvents since the last frame to its scripts (session_bindings.cpp).
void DeliverNetEvents(lua_State* L);
void DeliverSpeedNotes(lua_State* L);  // (a local game's or a replay's: uimain.NoteGameSpeedChanged)
// CWldSession::RequestFocusArmy with its checks (session_bindings.cpp): a 0-based army, or -1 for none; for the Lua
// SetFocusArmy and the console's SetFocusArmy.
void RequestFocusArmyChecked(lua_State* L, int wanted);
// For other parts of the engine side (user_units.cpp): the entity ids of all units the interface
// knows, or of the selected ones; and a unit's blueprint, place and army (counted from 1), false
// when there is no such unit.
void UserUnitIds(lua_State* L, bool selectedOnly, std::vector<uint32_t>* ids);
bool UserUnitFacts(lua_State* L, uint32_t id, std::string* blueprint, float position[3], int* army);
// The simulation's view of a living unit the interface knows (nullptr: none; valid until the next sync), and
// its toggles now (UnitStateView::scriptBits; false when not known): for range_rings.cpp (user_units.cpp).
const UnitView* UserUnitView(lua_State* L, uint32_t id);
bool UserUnitScriptBits(lua_State* L, uint32_t id, uint32_t* bits);
// Range rings (range_rings.cpp): SetOverlayFilter / SetOverlayFilters; the console variables
// range_RenderSelected / range_RenderHighlighted / range_RenderBuild / range_Fill /
// range_InnerThicknessCoeff / range_OuterThicknessCoeff / ren_Ranges (the name in upper case; false: not one
// of them), and such a variable's spelling, kind ('b' or 'f') and value now; and the rings to draw now, in the
// order drawn, for what the world view says of this frame:
struct RangeView {
  uint32_t rollover = 0xffffffffu;  // the unit under the mouse (the session's rollover unit)
  bool placing = false;             // a build mode with a blueprint, the mouse over the world:
  std::string blueprint;            // the building about to be placed
  float mouse[3] = {0, 0, 0};       // and the place of the world under the mouse
  float zoomShare = 1;              // the camera's zoom over its farthest zoom (GetZoom / GetMaxZoom)
  float playable = 512;             // the longer side of the playable map
  bool interpolate = true;          // the units where the picture draws them this frame
  // The units in the camera's view (false: not known; then PlaceInCameraView says).
  std::function<bool(std::vector<uint32_t>*)> unitsInView;
};
void RegisterRangeBindings(lua_State* L);
bool RangeConsoleCommand(lua_State* L, const std::string& upperName, const std::string& value);
bool RangeConVar(lua_State* L, const std::string& upperName, const char** name, char* kind, double* value);
void RangeRingsForWorld(lua_State* L, const RangeView& view, std::vector<WorldRangeGroup>* out);
// The meshes the game's script places in the world (world_meshes.cpp): InternalCreateWorldMesh
// and its methods, AddCommandFeedbackBlip; and the list to draw now (hidden ones left out, an
// order's mark gone when its time is over).
void RegisterWorldMeshBindings(lua_State* L);
void WorldMeshesForWorld(lua_State* L, std::vector<WorldMeshView>* out);
// The decals the script lays on the ground (world_meshes.cpp: _c_CreateDecal, the ScriptedDecal
// methods), those with a texture.
void UserDecalsForWorld(lua_State* L, std::vector<WorldDecal>* out);
// The place on the ground under a point of the screen, by the main world view (worldview.cpp);
// false without one.
bool ScreenToWorld(lua_State* L, float x, float y, float out[3]);
// The economy overlay's numbers (RenderOverlayEconomy): each living unit of the player's that makes
// or uses something, where it stands and its energy and mass a second, made less what it asks for
// (user_units.cpp).
struct EconomyMark {
  float position[3];
  float energy, mass;
  float iconFrom;  // its mesh's IconFadeInZoom: from there on it is its strategic icon (no numbers then)
};
void EconomyMarks(lua_State* L, std::vector<EconomyMark>* out);
// A unit's place and turn as the last beat left them (position x, y, z; orientation a quaternion
// x, y, z, w); false when the interface has no such living unit (user_units.cpp).
bool UnitPlace(lua_State* L, uint32_t id, float position[3], float orientation[4]);
// The strategic icons' colours by army counted from 0 while TeamColorMode is on and there is a focus
// army, else while Colour Vision is on (its palette's); empty: the armies' own colours (session_bindings.cpp).
void IconColorsForWorld(lua_State* L, std::vector<uint32_t>* out);
uint32_t UnidentifiedColorForWorld(lua_State* L);  // (the icons of blips never made out; session_bindings.cpp)
// The armies' colours on the units themselves for the picture (Colour Vision's palette, or empty: the game's own).
void ArmyColorsForWorld(lua_State* L, std::vector<uint32_t>* out);
// The player asks for the game to pause or to go on (user_units.cpp): written into the orders
// like every command, so the simulation pauses with a beat (CWldSession::RequestPause / Resume,
// FA exe 0x8942b0 / 0x894330).
void RequestSessionPause(lua_State* L, bool pause);
// WLD_SingleStep: one beat of the paused game (a paused replay: remaster_step's).
void SingleStepSession(lua_State* L);
void RequestSessionEnd(lua_State* L);  // the command stream's EndGame
// The game's speed in the speed keys' steps, and setting it (session_bindings.cpp): only where
// the game's option lets the players change it (the client manager's byte +0x454).
int GameSpeedOf(lua_State* L);
void SetGameSpeedTo(lua_State* L, int rate);
// The lobby object in its local form (lobby.cpp).
void RegisterLobbyBindings(lua_State* L);
void PumpLobbies(lua_State* L);  // (each frame: the lobbies' network and their scripts' callbacks; user/lobby.cpp)

}  // namespace moho::ui
