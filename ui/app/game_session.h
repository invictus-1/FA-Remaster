// A game started from the lobby: the host's hold on the simulation.
//
// When the lobby script launches a game, the engine builds a session from the game configuration
// (sim/session.h, the engine track's part), loads the rules and starts the simulation. The host
// then runs its beats, ten a second. There is no in-game interface yet and nothing is drawn of the
// world: the host only reports that the simulation runs.
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "app/flight_cost.h"
#include "app/glide.h"
#include "core/log.h"
#include "draw/draw.h"
#include "maui/world_source.h"
#include "script/lua.hpp"
#include "sound/sound_system.h"

namespace moho {
class CommandStream;
class ScriptState;
class Sim;
class Fingerprint;
class SimBlueprints;
class Vfs;
}  // namespace moho

namespace moho {
struct SessionDescription;
struct ReplayHeader;
class RecordFile;
}
namespace moho::net {
class LobbyCore;
}
namespace render {
struct Camera;
}

namespace moho::ui {
struct LookSettings;
class NetGameLink;
struct NetEvents;

class ReplayTimelineSource;
struct ReadyUnitViews;
class Backdrop;
class CardBackdrop;
class MenuFlight;

class GameSession {
 public:
  GameSession(Vfs* vfs, std::vector<std::string> hookDirs);
  ~GameSession();

  // Start a session from the game configuration table at stack index `config` of `L` (the user
  // state: the scenario file is run there). False with the reason the original would give the
  // script's LaunchFailed ("NoConfig", "StartSpots"), or a description.
  bool Launch(lua_State* L, int config, std::string* why);
  // Start a network game (CLobby::LaunchGame 0x7c38c0 in a lobby with peers) from the game configuration at stack
  // index `config`: every player's program starts the same session (the seed the host's nonce, the armies the same),
  // its own army the one whose OwnerID is this lobby's uid; the lobby's connector and connections go to the game
  // (`lobby`'s GameLink, taken only when the session is described). The beats then run in lockstep: every client's
  // orders, merged in client order, before each beat (the engine's sim/lockstep.h over net/beat_exchange_net.h);
  // a beat whose orders are not all in waits, the frame going on without it (a wait of over two seconds is logged).
  // Each program's load ends by itself; its game's screen is made, and then (NetReady) it tells the others it is
  // ready (READY, control message 53) and its beats wait until every client is ready or ejected, the provider's
  // StartWaitingDialog shown meanwhile (the original's DoInitializing 0x88c664, DoPostInitializing 0x88c6d0,
  // DoWaiting 0x88c750); beat 1 runs after that, not before the screen as in a local game.
  bool LaunchNetwork(lua_State* L, int config, net::LobbyCore* lobby, std::string* why);
  bool networkGame() const { return net_ != nullptr; }
  // A network game's side for the game's interface state (user/user_state.h NetGameLink: GetSessionClients,
  // EjectSessionClient, chat, game speed, the waiting and desync dialogs); nullptr in a local game or a replay.
  NetGameLink* netLink() const;
  // The game's screen is up (after CreateGameInterface): READY to every client, and the lockstep starts (beats 1 ..
  // the input delay sent empty). Nothing in a local game.
  void NetReady();
  // The input delay (beats between writing an order and every client carrying it out): the original's net_Lag of
  // 500 ms (CSimDriver::ThreadRun 0x73c006, the engine's reading) in whole beats at the game's speed at launch,
  // floor(500 / msPerBeat), msPerBeat = 100 / 10^(rate / 10): 5 beats at normal speed, 12 at +4; fixed for the game
  // (the engine's Lockstep v1).
  static constexpr double kNetLagMs = 500;
  static uint32_t InputDelay(int rate);
  // A network game's clients in the session's client order (GetSessionClients); empty in a local game.
  struct NetClient {
    std::string name;
    int uid = -1;
    uint8_t client = 0;
    std::vector<int> sources;
    bool local = false, connected = true;
    double ping = 0, quiet = 0;
    std::vector<int> ejectedBy;  // (0-based client indices)
    int maxSP = 50;
  };
  std::vector<NetClient> NetClients() const;
  // What netLink() passes on (0-based clients): this player's vote to eject one (EjectSessionClient), a chat message
  // (SerializeLua bytes) to some, a game speed asked for, the interface's events since the last frame, a test switch.
  void NetEject(int client);
  void NetChat(const std::vector<int>& clients, const std::string& message);
  void NetSpeed(int rate);
  NetEvents NetTakeEvents();
  void NetTestSwitch(const std::string& what, uint32_t beat, const std::string& arg);
  // Start a single-player session (LaunchSinglePlayerSession: an operation of the campaign) from
  // the table FAF's SinglePlayerLaunch.lua makes, at stack index `info` (the engine's
  // SessionFromSinglePlayerInfo). False with the reason.
  bool LaunchSinglePlayer(lua_State* L, int info, std::string* why);
  // Saved games (docs/ui-saveload.md; the engine's sim/saved_game.h). On unless MOHO64UI_SAVES=0: a game, not
  // a replay, then lies in the engine's block of memory.
  static bool SavesOn();
  std::string SaveBlocked() const;  // why the running game cannot be saved, for the player; empty: it can
  // InternalSaveGame: the running game goes into `file` once the beat begun next is through (so the orders given before
  // are in it), written on the beats' thread while the window goes on showing its picture; then done(worked, error).
  // `sync`, `state`: what the interface's scripts keep (ui/data/lua/savedgame.lua), as bytes.
  bool AskSave(const std::string& file, std::string sync, std::string state, std::function<void(bool, const std::string&)> done,
               std::string* why);
  // LoadSavedGame: the file is checked first (false with the dialog's code and a text). With no game running it is
  // launched; else the running game ends between two frames (TakeSessionRequest gives 4) and the host calls LaunchSaved.
  bool AskLoad(lua_State* L, const std::string& file, std::string* code, std::string* why);
  // Before the game or the program ends: a save asked for and not begun yet is written now. `tell`: who asked is still
  // there and hears of it (as in ServeSave), of one being written already too.
  void FinishSave(bool tell = false);
  // Why the replay or saved game refused last cannot be opened, where the player can do something about it: whose game
  // files it was made with ("faf", "plain", "original"), "map:<its map, which is not installed>", or "mods:<those not
  // installed, or only in another version>"; "": it was refused for something else, or not at all. Told once.
  std::string TakeOtherFiles() { return std::exchange(otherFiles_, std::string()); }
  // The version of FAF the running replay was recorded with ("3839"; "" when it names none), once.
  std::string TakeReplayFaf() { return std::exchange(replayFaf_, std::string()); }
  // The replay running was recorded on this map as it was before a change: true once (app/map_sum.h).
  bool TakeMapChanged() { return std::exchange(mapChanged_, false); }
  bool LaunchSaved(lua_State* L, std::string* why);
  // The loaded game's `state`, once, for its interface's scripts; whether the game running was loaded.
  std::string TakeSavedState();
  bool loadedGame() const { return loaded_ != nullptr; }
  // End the running session: the simulation and its picture go. (The state of the game's
  // interface must be gone before: it looks into both.)
  void End();
  bool closing = false;  // the window is closed: End makes nothing ready for a menu any more
  // End it and start the same game again, as it was launched (a new random seed unless one was
  // given). False with the reason when there was no launch or the start fails.
  bool Relaunch(std::string* why);
  // The replay timeline's jump back (Chris's third test, 2026-11-05: "skipping BACK reloads the whole replay"). There
  // is no snapshot of the simulation to go back to (the engine, 2026-11-06), so the replay still starts over and runs
  // ahead to the beat, which lands it on exactly the state a straight playback has there; but the player no longer
  // watches a restart: the window holds the last picture it showed, dimmed, with the host's note over it (DrawHeld),
  // through the session's end, the load (no loading screen, no front end made anew; the interface's state made on the
  // loading thread as before) and the run ahead (in a window as many beats a frame as fit in kHeldChunkMs: nothing of
  // the world or of the interface drawn, no input; the new interface's scripts get their frames and every beat's sync
  // as before), and the new interface is first drawn at the beat. The map is not opened again: the new session begins
  // on the world the window's picture shows (WorldPicture::RestartMap, KeepMapForRewind; MOHO64UI_REWIND_REOPEN=1:
  // opened again behind, as the first held way did). Ours. MOHO64UI_REWIND_RELOAD=1: the jump back as before (the
  // restart the player sees: the loading screen, then the beats run ahead with the world drawn).
  // JumpBackDue: the request the timeline made (RequestSessionRestart) is such a jump. FreezePicture: the next frame
  // shown is read back as the picture held (at once without the window's picture; PictureFrozen once it is there).
  // Rewind: the session ends and the replay starts over, held (Rewinding until the beat is reached).
  bool JumpBackDue() const;
  void FreezePicture();
  bool PictureFrozen() const;
  bool Rewind(std::string* why);
  bool Rewinding() const { return rewinding_; }
  // The beat is reached (SeekReached): the frame it was reached in still shows the picture held; the host ends the
  // hold before its next frame (EndRewind), the new interface's opening run first (main.cpp finishRewind).
  bool RewindArrived() const { return rewinding_ && rewindArrived_; }
  void EndRewind();
  // A jump back under way, either way (from the timeline's Seek until its beat is reached), and how far its run ahead
  // has got (0..100; -1 while the replay starts over and loads).
  bool JumpingBack() const { return back_.to != 0; }
  int JumpBackPercent() const;
  // The host's note over the held picture ("Rewinding to 12:40 ... 42%"), drawn into the interface's layer.
  void DrawHeld(DrawTarget& target) const;
  // (the run ahead's beats a frame in a held window: as many as fit in this many ms of the PC's clock)
  static constexpr int kHeldChunkMs = 500;
  // A loading screen was put up (the front end's StartLoadingScreen): counted for the timeline when a jump is under
  // way (ReplayTimelineSource::State::backLoadingScreens; the tests see that a jump back shows none).
  void NoteLoadingScreen();

  // The world's picture (the renderer's, render/world_picture.h), opened when a game is launched
  // unless wantPicture is off; nullptr when there is none (it did not open, or this build has no
  // renderer).
  bool wantPicture = true;
  // The day and the weather in the picture (the renderer's WorldPicture::SetDayAndWeather and its
  // world's settings). They are only seen. `sky` is what a game gets whose configuration says
  // nothing (set before a game is launched); a game's options RemasterDayStart, RemasterDayLength,
  // RemasterWeather and RemasterMapEdge (the lobby's, ui/data/hook) go before it.
  struct Sky {
    // The hour the game starts at, 0..24 (6 sunrise, 18 sunset); negative: the map's own fixed
    // light, as the original has it, and no weather.
    float startHour = -1;
    // How long a whole day takes in game seconds; 0: the hour stands still.
    float dayLengthSeconds = 1200;
    // "changing" (by itself: rain and storms), "cold" (by itself: snow in place of rain), "dry"
    // (by itself: mostly clear), or one kind that stays: "none" (fair), "clear", "cloudy",
    // "overcast", "rain", "storm", "fog", "snow".
    std::string weather = "changing";
    // The map's edge (the renderer's World::worldBeyond / frame / beyondHaze): "beyond" (no
    // machinery: no frame, the land and sea go on past the edge, greyed out where units cannot
    // go, no haze over it) or "frame" (the original's frame of machinery round the map, nothing
    // past it). Chris, 2026-10-14, chose between the two: "for default have option 2", the land
    // beyond; the original's frame stays a choice. Since 2026-11-10 (Chris: "On by default";
    // World::mapSurround) "beyond" shows the land sculpted for the map past its edges where the
    // map brings one; "mirror" is the look before that, the map laid out again mirrored on every
    // map. ("surround", that land's own choice for a day, is read as "beyond".)
    std::string edge = "beyond";
    // The game's option FogOfWar "unexplored" (a value of ours in the lobby's list; the original's lobby offers "explored" and
    // "none"): ground the player's army has never seen stays black until it does (the renderer's World::unexplored). Only
    // seen: the simulation knows fog of war on or off. Asked for on GitHub, issue 15; Chris, 2026-12-31.
    bool unexplored = false;
  };
  // The map's edge of the match shown now: the player's own choice (LookSettings::mapEdge), else the lobby's.
  const std::string& EdgeNow() const;
  // The player's looks as this game shows them: on black ground (Sky::unexplored) a wreck made out of the army's sight is
  // held back until it is seen, whatever Wrecks Appear Once Seen says: a building's preview moved over the black would be cut
  // by its shape. The player's option stays as it is, and the next game has it again. (The mouse's side: WrecksViewMask.)
  LookSettings GameLooks() const;
  Sky sky;
  // What plays the world's sounds (the host's sound system); nullptr: the simulation is not asked
  // for them. Set before a game is launched.
  sound::SoundSystem* sounds = nullptr;
  // The game's pace: set from the game's option at launch, changed by the interface where that
  // option allows it; Advance runs the beats that fast.
  GamePace pace;
  void PlayBeatSounds();  // the simulation's sounds of the beat just run (called by the session itself)
  WorldSource* world() const;

  // The random seed of the next launch; without one the clock gives it.
  bool seedGiven = false;
  uint32_t seed = 0;

  // A record of each game, to run it again elsewhere (--replay-out <prefix>): `<prefix>.stream`
  // gets, for every beat, the bytes of the orders handed to the simulation before it (each batch
  // as the command writer gave it) and then the stream's "advance one beat"; a paused beat
  // leaves nothing but the orders given in it. `<prefix>.seed` gets the game's seed and map as a
  // line of text. A second game of the same run (a restart) writes `<prefix>.2.stream` and so
  // on. With the launch table (the host's --session file, or what the lobby's launch wrote:
  // `<prefix>.session.lua` unless --session-out names another place) and the seed, the engine's
  // own program can play the stream back. Empty: nothing is written. A campaign's operation has no launch table: its
  // record is a replay file too, `<prefix>.SCFAReplay`, named in the seed file as `replay <path>`.
  // `replayTable` (the launch table's file) and `replayMaps` (the map folders beside the
  // game's own, --maps) are named in the seed file too, as lines `session <path>` and
  // `maps <folder>`, so that whoever plays the record back need not guess them.
  std::string replayOut;
  std::string replayTable;
  std::vector<std::string> replayMaps;
  // The lobby's table beside the record (`<prefix>.session.lua`, no --session-out): the second game of the run gets its
  // own, `<prefix>.2.session.lua` as its record (a restart's is copied from the game before). TableFile(): the file the
  // next game's table goes to. A record never writes over another (Chris's big test, 2026-11-01: he stopped testing
  // for fear of losing his recorded game): each game takes the first number whose files are not there yet, also
  // across runs (`<prefix>`, then `<prefix>.2`, `<prefix>.3` ...), and its table the same number.
  bool numberTables = false;
  // The record's fingerprint beside it (`<prefix>.fp`, every beat hashed on the beat's thread): for the tests that
  // compare two programs beat by beat. Off in a live window unless MOHO64UI_RECORD_FINGERPRINT=1 (main.cpp): a
  // headless playback of the record rebuilds it line for line.
  bool recordFingerprint = true;
  // The frames are drawn by their count, not for someone watching (no live window: the tests' stepped runs, their
  // pictures): the renderer's World::steadyFrames, so that what its clouds, air and bounce light keep of the frames
  // before goes by the frame, not by the clock, and a run's picture does not depend on how fast it was drawn (the
  // renderer's note of 2026-11-10 with its cb980d6b, "the app draws by the clock"). main.cpp sets it.
  static bool& FramesByCount();
  std::string TableFile() const;
  int RecordIndex() const;  // the next game's number (1: `<prefix>` itself)

  // The game's own replays, the original's way: every game played is written as it runs to
  // `<userDir>/replays/<profile>/LastGame.SCFAReplay` (the session's header, then the command
  // stream: what the original's replay files hold), which the game's Replay dialog lists,
  // copies under a name (CopyCurrentReplay) and plays back (LaunchReplaySession). `userDir`: the
  // player's own files (ours: the folder of the preferences file; the original's is the
  // documents folder); empty: no replay is written. `currentReplay`: the replay file of the game
  // running or last played, "" for none.
  std::string userDir;
  std::string currentReplay;
  // The replay being written put out to its disk now, and its replay proof's file (GameFingerprint::Flush; the beats'
  // thread waited for first, so that no Beat writes the file meanwhile): the report copies both files as they are
  // (report.cpp).
  void FlushReplay();
  // The player keeps the game's replay under a name (`replay`: the file's bytes as copied): its moments, seen as it was
  // played, are kept for when it is opened (user/replay_moments.h).
  void KeepPlayedMoments(const std::string& replay);
  // The game's replay file is closed, its moments kept with it: at the session's end, and when the program ends in a game.
  void CloseReplayFile();
  // --- The replay proof (ours; the debugger's step A, Chris 2026-11-28: "seamless, always on, not felt"; the engine's
  // light fingerprint, src/sim/fingerprint.h GameFingerprint, docs/two-copies.md's last section). Every game that writes
  // its replay (LastGame.SCFAReplay) writes beside it `<the replay's whole name>.gfp` (LastGame.SCFAReplay.gfp): Write
  // when the replay file opens (OpenRecords), Beat after Start and after every beat on the thread that ran that beat
  // (ProofBeat), End when the session ends however it ends (End, the program's end: ~GameSession). A replay played with
  // a `.gfp` beside it compares as it plays: ONE Compare object for the replay opened, kept across its restarts (a jump
  // back, a step back: the engine's Beat sees the tick go back and goes through the file again from its start; a
  // parting found before stays the verdict, a "same so far" is counted afresh). Off: the option Replay Proof
  // (Options > Interface, remaster_replay_proof = 0) or MOHO64UI_NO_REPLAY_PROOF=1, read at each launch (the next game):
  // nothing written nor compared, and a LastGame.SCFAReplay.gfp of an earlier game is removed when a game writes the
  // replay over without one. ReplayProof: how it stands, for moho64ui_ReplayProof("state") and the timeline's line.
  struct ReplayProof {
    std::string mode = "none";  // "off", "writing", "comparing", "none" (no game, or nothing to compare with)
    std::string why;            // (none / off: why, in words)
    std::string file;           // the .gfp written or compared with
    uint32_t beat = 0;          // the game tick of the last beat seen
    // comparing: the engine's verdict (kind "none" | "same" | "parts", its Text(), the totals compared, the first tick
    // whose total differs); kept: that parting was found in an earlier start of this replay and stays the verdict
    std::string kind = "none", verdict;
    uint32_t ticksCompared = 0, differsAt = 0, every = 0;
    bool kept = false;
    // comparing: what the file says of itself (GameFingerprint::file(): its form, the build that wrote it, its last
    // total's tick, its end mark: one without was cut short, its `every`), and "game" when its header names another game
    // (seed, armies) or "build" when its build stamp is not this program's (core/build_stamp.h): then it is no proof
    // either way. older: a form 1 file (no stamp: an older build's record), compared and shown as any, with a note.
    uint32_t fileTicks = 0, fileEvery = 0;
    int fileForm = 0;
    bool fileEnded = false, older = false;
    std::string other, fileBuild, ownBuild;
    // the cost so far, the engine's own figures (GameFingerprint::ticks, seconds, longestCall): the totals made or
    // compared, their mean and the longest single Beat, in ms
    uint32_t ticksMade = 0;
    double meanMs = 0, worstMs = 0;
  };
  ReplayProof ReplayProofNow() const;
  // moho64ui_ReplayProof("state")'s table: {mode, why, file, beat, kind, verdict, same (true / false / nil), ticksCompared,
  // differsAt, every, kept, fileTicks, fileEnded, cut, other, fileForm, fileBuild, ownBuild, older, fileEvery, ticksMade,
  // meanMs, worstMs} (user/replay_timeline.cpp; nil fields left out).
  void PushReplayProof(lua_State* L) const;
  // The game's warnings and errors by kind for a report (core/log.h LogTallyEntries: counted from the program's start,
  // emptied at each new game and each replay opened): those of the game running, or of the game played last as they
  // stood when it ended (kept then, so that what the menu's background does afterwards is not counted in).
  std::vector<LogTallyEntry> GameWarnings() const;
  // Start a session from a replay file (a host path): its header makes the session, a replay
  // that the player watches (SessionIsReplay; the focus army none), and its command stream gives
  // the orders, beat by beat. False with the reason when it cannot start.
  bool LaunchReplay(lua_State* L, const std::string& file, std::string* why);
  bool ReplayReady(lua_State* L, const std::string& file, std::optional<std::string>* data, std::optional<ReplayHeader>* header,
                   std::string* why);
  bool playingReplay() const { return play_ != nullptr; }
  // The replay timeline's host side (ours: user/replay_timeline.h) while a replay plays, for its interface; nullptr
  // otherwise. The replay's length is its stream's Advances, counted when it opens; the moments are looked for on a
  // thread of their own from then on (StartMomentScan: the engine's ScanReplayMoments, sim/moments.h), kept
  // across a jump back and stopped when the replay closes. A jump forward runs the beats ahead as fast as they go
  // (fastForwardTo, the world's sounds and shakes left out meanwhile); a jump back starts the replay over (the
  // interface made anew) and then runs ahead, the window holding its last picture meanwhile (Rewind).
  ReplayTimelineSource* timeline();
  // The game's moments for its score screen (ours, not the original's: Chris, 2026-11-07, the post-game report; the
  // graphs mark them, ui/data/hook/lua/ui/dialogs/hotstats.lua). While a replay plays: its timeline's (above). A game
  // played: its own replay (LastGame, currentReplay) scanned the timeline's way (the engine's ScanReplayMoments, on a
  // thread of its own, one worker) from the moment the game is over (Advance), or when the score screen asks first
  // (`start`: the player defeated, the others still playing); a scan that ended before the game had gone on is made
  // again on such an ask once the game is over. nullptr: no replay of the game (a campaign operation's) or not begun.
  // Its Seek does nothing (no replay plays); it stops with the session (End).
  ReplayTimelineSource* GameMoments(bool start);
  // The score screen's "watch this moment" (ours; Chris's pick of 2026-11-09: a click on a moment in the post-game
  // graphs opens that game's replay at that moment, with a bookmark). AskWatchMoment: the replay to open is the one
  // playing, else the game's own (currentReplay, LastGame); false with the reason when the game has none (a
  // campaign operation) or its file is not there. The moment is kept and the host is asked to leave the game for it
  // (ui::TakeSessionRequest gives 3). TakeWatchReplay: that replay's file, once, for the host's LaunchReplay. The
  // moment waits for that launch: a bookmark of its name is added to the replay's own (unless one is at that beat)
  // and the replay runs ahead to ten seconds before it, as a forward jump of its timeline does.
  bool AskWatchMoment(uint32_t tick, const std::string& name, std::string* why);
  std::string TakeWatchReplay();
  // LaunchReplaySession out of a running game ("Restart Replay" and "Load Replay" in the menu of a replay watched; the
  // original's 0x876e50 asks for no front end either): the file, its map and its mods are looked at while the game still
  // runs, false with the reason when the replay could not start; then the host is asked to leave the game for it, on
  // AskWatchMoment's way, without a moment.
  bool AskReplay(lua_State* L, const std::string& file, std::string* why);
  // How the host mounted the game, for the scan's own copy (--init, --folder; the maps are replayMaps), and where the
  // scan stops (0: at the replay's end; --scan-ticks, for tests).
  std::string scanInit;
  std::map<std::string, std::string> scanFolders;
  // (what the host mounted after the init file, as (host folder, mount point), and the init file's folders it left
  // out: the M28 variant beside the original, main.cpp m28Variant; none left out today; engine REQUESTS 49)
  std::vector<std::pair<std::string, std::string>> scanMounts;
  // (the files the host holds in memory, (path, text): the maps' blueprints made on this PC, app/stock_builds.h. A scan
  // without them plays the map without those trees and rocks: another game)
  std::vector<std::pair<std::string, std::string>> scanMemoryFiles;
  // --remasters-mods <folder> (visuals/work_mods): the mods' remastered units, each mod's folder mounted for a game
  // that has that mod on (its MODS.json: mods.<key>.mod_uid; MountModRemasters).
  std::string remastersModsRoot;
  // Called before the session adds a folder to the file system (MountModRemasters): the host ends whatever of its
  // own still reads the file system on another thread (main.cpp: the start-up's two reader threads), as the file
  // system has no lock of its own. Unset: nothing reads beside.
  std::function<void()> beforeMount;
  std::vector<std::string> scanSkips;
  int scanTicks = 0;

  // The game's window (the live host's; nullptr without one): the world's picture is made on it
  // and shown there by the renderer, the interface laid over it (PresentToWindow). With
  // `waitForWindow` a session started before the window opens its picture in the window's first
  // frame (OpenPictureIfDue).
  void* window = nullptr;
  bool waitForWindow = false;
  void OpenPictureIfDue();
  // The front end's background (app/backdrop.h; nullptr: none): while it is begun the direct way
  // and not stopped, the window's picture without a game shows its map under the menus, from the
  // camera it gives each frame the movie showed (Backdrop::TakeView); else black under the
  // interface (the map is kept, as through the loading screen, until the game's is swapped in).
  // The window has ONE picture of the renderer's (render request 37): OpenWindowPicture makes it
  // at the start, before the window shows, without a map (the interface shows at once), and begins
  // the background's map behind it; every map after (a game's, the menus' again) is opened behind
  // the one shown while the window goes on showing frames, and swapped in when ready.
  Backdrop* menuBackdrop = nullptr;
  // The main menu's flight (app/menu_flight.h; nullptr: none): with the background in its Flight mode, the window's
  // picture opens its map behind (as any menu map), its simulation is begun meanwhile (only while no game's session
  // is there) and handed to that map before the swap (PrepareSession), and once shown it gets each of its beats; at
  // the storyboard's end the picture goes black over a second, the battle starts over on the map shown (RestartMap,
  // no reopening) and comes in again from black. Stopped before any game's session is made (PrepareSession). The
  // background falls back to Dusk for the run when the map or the simulation cannot be had, or when the flight's
  // frames cost the card more than 12 ms (MOHO64UI_MENUFLIGHT_GPU_MS) on average over 5 s after its first 10 s.
  MenuFlight* menuFlight = nullptr;
  // The window's shortest frame while the menu's flight, or its kept first frame, shows (the menu at most 60 frames a
  // second, whatever the player's Frame Rate: the renderer's advice; 0 otherwise): for the host's pacing
  // (WindowHooks::framePeriod).
  double MenuFramePeriod() const;
  // (tests: moho64ui_MenuFlight's fields of the window's picture: handoversKept / handoversReopened / handoverWhy, the
  // games launched on the flight's map that took its world over or opened it again; mapsBegun, the maps begun behind;
  // keptFrame, the kept first frame shown / taken; world*, the world shown's switches now)
  void PushWindowInfo(lua_State* L) const;
  // `deviceKnown`: called once the graphics device is there, before the menus' map is begun.
  void OpenWindowPicture(const std::function<void()>& deviceKnown = {});
  bool DrawsToWindow() const;
  // Where the interface's controls hand a picture over the whole window to the graphics card (the
  // loading screen's film, the "IN TRANSIT" cover: maui/world_source.h, render request 38), for
  // UserState::Config::cardBackdrop; InterfaceRendered once a frame after the interface's drawing
  // (what it handed over is the frame's).
  CardBackdrop* cardBackdrop();
  void InterfaceRendered();
  // The frame drawn and shown: the world, `target` (the interface, premultiplied ARGB, the
  // window's size, transparent where the world shows) over it. `changed`: the part of `target`
  // drawn anew since the last call (a picture new or of another size takes all of it).
  void PresentToWindow(const SoftwareTarget& target, const IntRect& changed);
  // [head2] The second head's window (the original's head 1, docs/ui-dualscreen.md; run_window.cpp opens it after the
  // first): the renderer's second window on the window's picture (WorldPicture::UseSecondWindow, the renderer's answer
  // to ui request 48), now and on every picture made after (EnsureWindowPicture). True when it is on; false (logged with
  // the renderer's reason): the host shows head 1's interface itself (the plain copy, its world black).
  // `handle` as `window`'s (an HWND on Windows; elsewhere the Window, whose Vulkan surface is asked for).
  bool UseSecondWindow(void* handle, int width, int height);
  void CloseSecondWindow();  // (before that window goes)
  bool SecondWindowOn() const;
  // Head 1's interface for the second window (as PresentToWindow's `target` for the first: premultiplied, transparent
  // where its world view's picture shows, `changed` the part drawn anew), given before PresentToWindow, which shows both
  // windows. False: not taken (no second window on).
  bool GiveSecondLayer(const SoftwareTarget& target, const IntRect& changed);
  bool SecondWindowDrawnLastFrame() const;  // (the last PresentToWindow drew it: the statistics)
  // (checks) The second window's next picture shown, read back by the renderer (CaptureNextSecondWindowFrame) and saved
  // as a PNG; false: no second window on.
  bool CaptureSecondWindow(const std::string& path);
  // Once a frame, before its input is read: the renderer's wait for the frame's time with Low Latency on
  // (WorldPicture::WaitForNextFrame on the picture about to be shown; FramePacing::lowLatency).
  void WaitForNextFrame();
  bool FrameGenerationOn() const;  // (the window's picture: render::WorldPicture::FrameGenerationOn)
  // For checking: the next shown frame is read back and saved as a PNG.
  void CaptureWindow(const std::string& path);
  // The next shown frame read back and handed to `got` as RGBA bytes (the report's screenshot, user/report.cpp);
  // empty bytes when three frames went by with none read back.
  void CaptureWindowInto(std::function<void(const std::vector<uint8_t>& rgba, int w, int h)> got);

  // --- The graphics device lost, and every picture made anew (the renderer's request 71 B, render/REQUESTS.md; its
  // calls: render/world_picture.h [devicelost]). Ours: nothing of the original's was read for it (its device is of
  // another kind). ---
  // The card's device can go while the program runs (the driver reset or updated, the card hanging: Chris's game of
  // 2026-11-06 froze so). The game is the simulation's and is not lost; the renderer's pictures notice it after a
  // frame and can make everything anew. This is the program's side of it.
  // ServeDevice: once a frame, between two frames, on the thread that draws (PresentToWindow calls it after the
  // frame is shown; the host's loop does where the window's picture does not show the frame: without a window, and
  // the read-back way). While no picture says its device is lost it costs one call on the picture and one flag read.
  // When one does: the reason logged once; the window's title says so (`windowTitle`); EVERY picture of the program
  // lets go of the lost device first, each on the thread that draws it (the window's and a game's own here, the menu
  // background's own on its thread: Backdrop::LetGoOfLostDevice), because Direct3D 12 keeps one device a card for
  // the whole program and none can make a new one while another still holds the lost one; then each is made anew
  // (RecoverDevice: 8 to 20 seconds with the window not drawn; the times go to the log). After it, as after SwapMap:
  // the switches this program sets on the world itself are set again on the new one (the game's sky and the player's
  // looks, the menu's evening and the flight's air), the whole interface layer, the second window's layer and the
  // card's picture over the window are handed over again, and a photo that was being made is said to have failed.
  // NOT again: GameStarted, Beat, the picture's own settings, the selection, the ranges, the order lines (the
  // renderer keeps them). The simulation's beats and the sounds go on as they do.
  // If no device can be made: tried kDeviceTries times, kDevicePauseMs apart, then the program closes in order
  // (`closeProgram` with one sentence: the log, and a message box where there is a window); the same when the device
  // is there again but the map could not be opened again; and at the third loss within kDeviceLossSeconds of drawing: the
  // picture is too much for the card, and a fourth device would be lost as the three before it.
  void ServeDevice();
  // INFERRED numbers, ours (the request says "try again later or close"): each try is itself the renderer's ten
  // seconds of waiting for the driver, so the player waits about a minute at most before the program gives up.
  static constexpr int kDeviceTries = 5;
  static constexpr int kDevicePauseMs = 2000;
  static constexpr double kDeviceLossSeconds = 60;  // (the renderer's request 106)
  // The window's title while a recovery runs (an empty text: the window's own again), set by the host's window
  // (WindowHooks::title); unset: no window to say it in.
  std::function<void(const std::string& title)> windowTitle;
  // The program closed in order after a recovery that failed, with the one sentence for the player; set by the host
  // (main.cpp: the log, a message box in a window, the loops ended after this frame).
  std::function<void(const std::string& sentence, const std::string& shown)> closeProgram;  // (in English for the log; as the player reads it)
  // Before that, the running game is saved (ours: ui::RescueGame): the saved game's name, empty where there is no game or
  // it could not be saved. Set by the host, which has the interface's state.
  std::function<std::string()> rescueGame;
  // (checks: --shader-cache <folder>) Where the pictures' devices keep their compiled shaders and the driver's
  // pipelines (WorldPicture::SetShaderCache; "-": none kept); empty: the player's own folder, as ever. A test that
  // loses the device on purpose must name a folder of its own: the renderer's first such test wrote a short
  // pipelines file over the player's (HANDOFF-render, 2026-11-10).
  std::string shaderCache;
  // (checks: MOHO64UI_CARD_IMITATION=<MB>) A smaller card imitated on this one by every picture this session makes
  // (the renderer's SetCardImitation(noRayTracing true, that many MB), before Open: a GTX 1080's kind at 8192); 0: none.
  int cardImitationMB = 0;
  // moho64ui_RecoverDevice([mode]) (the host's own function for tests): asks for exactly ServeDevice's recovery at
  // the next frame boundary. `mode` "check" (or none): though the device is not lost (the renderer makes it anew all
  // the same); "lose": the device REALLY lost first, this program's own only and nothing of the system's
  // (WorldPicture::LoseDeviceForTest: ID3D12Device5::RemoveDevice), noticed by the next frame a picture draws; only
  // with --shader-cache; it does not count towards the third loss that closes the program. "wear": the same, and it counts.
  // "fail": the end of a recovery that finds no device, without one being lost: every picture
  // lets go as in any recovery, RecoverDevice is not called but counted as "no device" kDeviceTries times with the
  // pauses between, and the program closes in order (`closeProgram`), its pictures still without a device. False with
  // the reason: no picture to recover, or the mode not allowed.
  // "nomap" (the front end's background picture): a recovery whose map is taken to be gone afterwards: the menu goes
  // on without its background and says so in its notice line (Chris, 2026-11-11); the program does not close.
  bool AskDeviceRecovery(const std::string& mode, std::string* why);
  // moho64ui_DeviceState(): a table of how the pictures and their device stand: recoveries (done so far), pending (one
  // asked and not done), lost, closing, shaderCache, pictures = {window, game, gameOwn, backdrop}, last = what the last
  // recovery did (ok, wasLost, mode, reason, error, seconds, tries, pictures = {{name, ok, seconds, deviceSeconds,
  // mapSeconds, deviceTries, props, effects, looks, world, loadBegunAgain}}), world = the switches this program sets on
  // the game's world as that world has them now, stats = the last frame's numbers, backdrop = the menu background's.
  void PushDeviceState(lua_State* L);
  // For how long the game's picture has been held for changed graphics settings, in seconds (0: it is not).
  double SettingsHeld() const;
  // The card's memory as the picture shown sees it (the renderer's WorldPicture::CardMemory: its own, or the imitated
  // card's; the system's budget for the program; its use), for the Options' graphics-memory strip (ours, Chris's wish
  // of 2026-11-14, ui/REQUESTS 57). False without a picture of the world drawn on this thread.
  bool CardMemoryNow(double* totalMB, double* budgetMB, double* usedMB) const;
  // The settings the renderer suggests for this card (WorldPicture::SuggestedPreset: by its memory and ray tracing
  // alone, with the reason in words), for the Options' recommendation (Chris, 2026-11-17: "it should recommend
  // settings and if users want to use it but max is default"). False without a picture of the world on this thread.
  // [speedtest] (ui/REQUESTS.md 97) and by the card's speed once known: `presetNow` the Remastered Preset set (-1 or 5:
  // Custom); `pending` the speed test is under way (ask again); `cardMs` / `cardMsNow` about how long the card takes for
  // the world's picture with the preset suggested / with `presetNow`, milliseconds (below 0: not known).
  // `streamingSide`: Texture Streaming's side to advise for (512 on, 0 off; -1 the player's: LookSettings).
  // `asUpscale`, `asTemporal`: the speed as if this Render Scale and FSR 3 (0 or 1) were set (-1: as they are).
  bool SuggestedPreset(int presetNow, int streamingSide, float asUpscale, int asTemporal, int* preset, int* textureLevel, int* shadowQuality, std::string* reason, bool* pending,
                       float* cardMs, float* cardMsNow) const;
  // [speedtest] The card's speed test (WorldPicture::StartSpeedTest; ui/REQUESTS.md 97), on the window's own picture only
  // (the one drawn into the window: the test runs beside its frames): false without one. Asked by the first start's advice
  // on the main menu (/moho64ui/lua/firstadvice.lua); a game's load stops one still running (BeginLoad).
  bool StartSpeedTest();
  void StopSpeedTest();
  // Its result as a line to keep ("" while none), and one kept given back (false: no window picture, or another card's,
  // driver's or test version's: to be run again).
  std::string SpeedTestText() const;
  bool SetSpeedTest(const std::string& text);

  bool running() const { return sim_ != nullptr; }
  // A launch is loaded the original's way (its session states, WLD_Frame 0x88cae0): the launch call
  // only takes the session's description (the load is then due: LoadDue); the host shows the game's
  // loading screen in the front end's own state and calls BeginLoad, which runs the simulation's
  // rules and its start on the worker thread (the original: its "Map loader" background task and
  // its Sim thread) while the front end goes on drawing; LoadDone says when that is through, and
  // FinishLoad makes it the running session (its picture opens) or gives the reason it failed.
  // Loading(): from the launch call until FinishLoad (the front end's WorldIsLoading()).
  bool LoadDue() const { return load_ == Load::Due; }
  // The folder of the map being launched ("/maps/SETONS_R"; empty when no launch is due or loading).
  std::string LoadingMapFolder() const;
  bool Loading() const { return load_ != Load::None; }
  // Which step of the load is running, 1 to 5 (UserState::Config::loadStep says which is which); 0 while none loads.
  int LoadStep() const { return load_ != Load::None ? loadStep_.load(std::memory_order_relaxed) : 0; }
  void BeginLoad();
  // Once a frame while a launch loads: the loaded simulation handed to the game's map opening behind (ServeLoad).
  void ServeLoad();
  bool LoadDone() const;
  bool FinishLoad(std::string* why);
  // The seconds from the launch call to the end of FinishLoad, and from there to now: for the line the host writes when
  // the game's screen is made (main.cpp: the load, and how long the start was held past it).
  double LaunchToLoadEnd() const;
  double SinceLoadEnd() const;
  Sim* sim() const { return sim_.get(); }
  // The session's mods by uid, in order.
  const std::vector<std::string>& modUids() const { return modUids_; }
  const std::string& sessionMods() const { return sessionMods_; }  // (the engine's serialized list)
  // Put the game's rules into the Lua state a session's interface runs in: the blueprints as
  // `__blueprints`, the unit categories and the category functions, the way the simulation's own
  // state has them, copied from the session's one rules state, the simulation's own load (Sim::TakeRules
  // of `sim`; the session's mods `uids` and `sessionMods`, the engine's serialized list, for rules of its own when the
  // simulation kept none). On the loading thread (prepareInterface), or on this one after the load.
  bool LoadInterfaceRules(lua_State* userState, Sim* sim, const std::vector<std::string>& uids, const std::string& sessionMods);
  // The interface's own state for the session, made by the host on the loading thread right after the simulation's
  // start (BeginLoad's work, before LoadDone), as the original's "Map loader" task makes it (func_WorldSessionUserLoad
  // 0x885de0): the loading simulation, the session's mod uids and its serialized mods. What it makes is the host's,
  // handed over through the worker's wait (FinishLoad). Unset: nothing is made there.
  std::function<void(Sim* sim, const std::vector<std::string>& uids, const std::string& sessionMods)> prepareInterface;
  const SimBlueprints* interfaceBlueprints() const { return interfaceBlueprints_.get(); }
  // Called with each beat's sync tables (the simulation's bytes) once set. Until then the tables
  // are kept, oldest first, for TakePendingSync: the first beats tell the interface things once only.
  std::function<void(const std::string& sync)> onSync;
  std::vector<std::string> TakePendingSync() { return std::move(pendingSync_); }
  // The sync tables the simulation's start itself made (its setup: OnPopulate, OnStart; the
  // original's "beat 0", which DoInitializing 0x88c3f0 hands the scripts BEFORE the game's screen
  // is made, while beat 1's and on come after it; the engine keeps it apart, ui/REQUESTS.md 33).
  // An operation's has Sync.CampaignMode, which the screen's making reads (the objectives panel).
  std::vector<std::string> TakeSetupSync() { return std::move(setupSync_); }
  // Run the simulation's first beat now if it has not run yet: the interface is made for a game
  // that is under way, and the first beat's sync table tells it the playable area and more.
  void RunFirstBeat();
  // The same, its tick (and the picture's copy of it) on the beats' thread (ours, only about time: the window's frame
  // the game's interface starts in no longer waits for it); FinishFirstBeat waits for it and does the rest here (its
  // record, its sounds, its sync kept for TakePendingSync). With no beats' thread: RunFirstBeat.
  void StartFirstBeat();
  void FinishFirstBeat();
  // While the game's interface is being started over two frames or more (main.cpp): no beat runs and no time is
  // counted for the beats (the original starts its beats only after DoInitializing, 0x88c3f0), and the window shows the
  // loading screen as before the load's end (black under the interface: the game's world view is not made yet, so its
  // picture has no camera). Off again: the world is shown (as OpenPicture left it).
  void HoldBeats(bool on);
  bool BeatsHeld() const { return holdBeats_; }
  // Chris's "move M28's work into the load" (2026-10-28, the engine's docs/engine-answers.md): a lobby's game without
  // prebuilt units (its GameOptions.PrebuiltUnits not "On"; set by Launch, kept by Relaunch) runs its first beats up to
  // tick kAheadTicks behind the loading screen, one after another as fast as they go, the beats still held for the
  // real time (RunAhead, then RunningAhead() until it is through); their syncs wait for the game's screen, in order.
  // FAF's commander is hidden and its queue blocked until tick 30 (ScenarioUtilities CommanderWarpDelay: 3 s), so
  // nothing the player could see or do is passed over, and the AIs' heavy start (M28's nav mesh at tick 10, SetupMap
  // at 16 / 17 / 21) falls in the load. No orders are given in those beats: the record, the replay and the
  // simulation are the same beat for beat. Ours.
  static constexpr uint32_t kAheadTicks = 29;
  bool Aheadable() const { return aheadable_; }
  void RunAhead(uint32_t toTick);
  bool RunningAhead() const;
  uint32_t AheadRanTo() const { return aheadRanTo_; }  // (the tick they ended at; 0 when this game had none)
  // The same beats INSIDE the load (Chris, 2026-11-07, the engine's m28s proposal; ui REQUESTS 55, the renderer's
  // answer to request 46): set before BeginLoad (an Aheadable game, main.cpp's rule for RunAhead) and the loading
  // thread runs beats 1..kAheadTicks itself, right after the simulation's start and the interface's state, once this
  // thread has opened the game's record at the hand-over (ServeLoad), so each beat's advance and fingerprint line go
  // there as it runs. They run while the map opening behind still opens; that map is given the session
  // (PrepareSession) once they are through, as when the loading thread is through without them (the renderer's first
  // beat after the swap must find the units it was given: ServeLoad), and LoadDone waits for both, so nothing is held
  // past the load. No orders are given in them (none can be before the game shows), as in RunAhead: the record, the
  // replay and the simulation are the same beat for beat. Their syncs are kept for the game's screen (TakeSetupSync,
  // then TakePendingSync, in order), their sounds and camera shakes come at the load's end, and what the picture takes
  // of each beat (effects, props' changes) waits in the simulation for PrepareSession, which keeps it for the first
  // Beat after SwapMap (the renderer's rules: no GameStarted or Beat before SwapMap). FinishLoad then sets
  // AheadRanTo. Ours.
  bool aheadInLoad = false;
  // The player's orders since the last beat, as the command stream's bytes; asked before each beat.
  std::function<std::string()> takeOrders;
  // Ends the other worlds alive (the menu's background), asked before the scene's samples change
  // for a new picture: they must not change while a world lives (render/world.h).
  std::function<void()> releaseWorlds;
  // The command source the player speaks for, and the ground's height at a place of the map (from
  // a copy taken after each beat: the interface may ask while a beat runs).
  int commandSource() const { return commandSource_; }
  // The army the player's command source belongs to, 0-based; -1 in a replay (its viewer has none).
  int OwnArmy() const;
  float TerrainHeight(float x, float z) const;
  float SurfaceHeight(float x, float z) const;  // (the water's surface where the map has water and it is higher)
  sound::PlaceMap SoundMap() const;  // (the same copy as the sounds read it: sound/place.h)
  // Run the beats that are due after `seconds` more of real time (ten beats a second).
  void Advance(double seconds);
  // For measurements (--fast-forward): the beats run as fast as they go, up to 50 a frame, until
  // this beat; then real time again.
  uint32_t fastForwardTo = 0;
  bool CatchingUp() const;
  // Beats on a thread of their own (the window path): the simulation's tick and the picture's copy
  // of it run there while the window keeps showing frames of the world. Everything else that
  // touches the simulation (the interface's scripts and input, orders, sounds, sync) waits until
  // it is done: while BeatRunning(), the window only shows frames.
  bool beatsOnThread = false;
  // The game's time follows the PC's clock (a window, or MOHO64UI_REAL_TIME): only then does a local game or a replay
  // measure its maxSP (MaxSimRate). A headless run steps its frames, each waiting for its beats, so its PC always keeps
  // up (and the run stays the same on a busy machine).
  bool paceByClock = false;
  // The simulation's worker pool (core/workers.h ThreadsOverride, when the Sim is made): 0 leaves it to MOHO64_THREADS
  // (1 when unset: the headless tests' way, many at once). A game in a window takes eight (main.cpp).
  int simThreads = 0;
  bool BeatRunning() const;
  // The beats begun whose syncs the interface's scripts have not had yet: one on its thread, or through there but not
  // finished (FinishBeat: also after a script waited for it, WaitForWorker), and the syncs taken but not given. An
  // order written now goes with the beat after them (the interface's copy of the queues: ui::NoteIssued).
  int SyncsOwed() const;
  // While a beat runs there: the time that passes (the picture's moment moves on; no beat starts).
  void AdvanceClock(double seconds);
  // Behind, between two frames: a running beat that ends before `until` is finished and the next begun at once.
  void CatchBeat(std::chrono::steady_clock::time_point until);
  void MoveShown(double seconds);  // (the picture's clock while the beats come late, each frame: glide.h)
  // A beat still on its thread: wait for it and finish it (its sounds, its sync).
  void WaitForBeat();
  // The world picture's own numbers for the performance statistics (WorldPicture::LastStats: the
  // frame last shown), as lines of text; none without a picture.
  void StatsLines(std::vector<std::string>* lines) const;
  // Only wait for it (UserState::LiveSim): its sounds and sync come in the next Advance, so no
  // script runs inside a script that asked.
  void WaitForWorker();
  // The units' views taken on the beats' thread for the beat whose sync is being given (user/user_state.h
  // ReadyUnitViews; the game's state's link, UserState::Config::readyViews).
  ReadyUnitViews* readyViews();

  uint32_t tick() const;
  double PictureTick() const;
  size_t unitCount() const;
  // Lines for the host to show or log: the map, the armies, the tick.
  std::vector<std::string> Status() const;
  // The host's own notice on the picture while a session runs (not part of the game's interface).
  void DrawStatus(DrawTarget& target) const;

 private:
  // The units' running sounds, by entity: bank, cue, where and whose; and those of them the
  // player hears at the moment (see PlayBeatSounds).
  struct ForeignLoop {
    std::string bank, cue;
    float position[3] = {0, 0, 0};
    int army = 0;  // (1-based; ours and our allies' are in the list too: whose army is ours can change)
  };
  std::map<uint32_t, ForeignLoop> foreignLoops_;
  std::set<uint32_t> heardLoops_;
  // A beat's sounds in two halves (2026-10-28, the late game's 6-7 ms a beat off the window's thread): what to play,
  // which running sounds start, stop or move, decided from the simulation (on the beats' thread right after the beat,
  // or here), then done in the sound system here. loopEntities_ / seekingAtBeat_: the sound system's running
  // sounds and the timeline's jump as they were when the beat began (the beats' thread does not ask the sound system).
  struct SoundAction {
    enum Kind : uint8_t { Play, Loop, Moves } kind = Play;
    uint32_t entity = 0;
    std::string bank, cue;
    float position[3] = {0, 0, 0};
    std::vector<sound::SoundSystem::LoopMove> moves;  // (Moves: the beat's running sounds that follow their units, by rising entity)
  };
  void DecideBeatSounds(const Sim& sim, std::vector<SoundAction>* out);  // (the session's sim_, or the loading one's)
  void ApplyBeatSounds(const std::vector<SoundAction>& actions);
  std::vector<SoundAction> beatSounds_;
  bool beatSoundsDecided_ = false;
  std::vector<uint32_t> loopEntities_;
  bool seekingAtBeat_ = false;
  // The check for running sounds left behind (NoteBeatHere, every tenth beat): the count last said in the log.
  void CheckLoopEntities();
  size_t goneLoopsSaid_ = 0;
  // A beat's syncs taken (TakeBeatSync, before the next beat may start) and given to the interface's scripts
  // (GiveBeatSync: in FinishBeat, before it; given after it had started, the scripts waited on the beat).
  std::vector<std::string> syncsToGive_;
  std::vector<std::pair<uint32_t, uint32_t>> handOversTaken_;  // (TakeBeatSync's buffer: ReadyUnitViews::handOvers)
  void TakeBeatSync();
  void GiveBeatSync();
  void NoteBeat();  // a beat has run: the picture hears of it, then the sounds and shakes
  void NotePictureBeat();  // the picture's copy of the beat (on the beats' thread, or here)
  void NoteBeatHere();     // the beat's sounds and camera shakes (always here, after the beat)
  bool RunDueBeats(bool catchingUp);
  void TimedTick();
  class BeatWorker;
  std::unique_ptr<BeatWorker> worker_;
  bool beatToFinish_ = false;  // a beat ran on the worker: its sounds and sync are still to come
  bool firstBeatToFinish_ = false;  // the first beat ran on the worker (StartFirstBeat)
  bool holdBeats_ = false;          // (HoldBeats)
  bool aheadable_ = false;          // (Aheadable)
  uint32_t aheadTo_ = 0;            // (RunAhead: the tick the beats run to behind the loading screen; 0 when none)
  uint32_t aheadRanTo_ = 0;         // (AheadRanTo)
  uint32_t beatFrom_ = 0;      // the tick the running beat started from
  std::chrono::steady_clock::time_point beatBegunAt_{}, beatFinishedAt_{};  // (MOHO64UI_HELD_LOG)
  double workerSimSeconds_ = 0, workerPictureSeconds_ = 0, workerFingerprintSeconds_ = 0, workerSoundSeconds_ = 0;  // (written there; read here after it)
  double workerViewsSeconds_ = 0;
  // The units' views for the interface, taken on the beats' thread after the beat (StartBeatOnThread) and handed over
  // at FinishBeat (ReadyUnitViews): the buffer that thread fills and the one handed over, swapped there.
  struct BeatViews;
  std::unique_ptr<BeatViews> beatViews_;
  // How early (in game seconds) a beat starts on its thread: about as long as the last one took,
  // so the next beat is there when the picture's moment reaches it (the picture never waits).
  double lead_ = 0;
  std::vector<uint16_t> heights_;  // the ground's heights as of the last beat (TerrainHeight)
  int heightsW_ = 0, heightsH_ = 0;
  float heightsScale_ = 0;
  bool heightsWater_ = false;  // the map has water, at heightsWaterY_ (SurfaceHeight)
  float heightsWaterY_ = 0;
  uint64_t heightsChanges_ = ~0ull;
  void CopyHeights();
  std::vector<int> allies_;  // the focus army's allies as of the last beat (the picture's)
  void CopyAllies();
  double leadBeats_ = 0;         // the beats' own share of it (the longest lately, fading)
  double lastFrameSeconds_ = 0;  // the last frame's real time (Advance's `seconds`)
  Glide glide_;  // (the picture's own clock while the beats come late: glide.h)
  double AskedTick() const;
  // (the time lost between two beats of a game that is behind, for the window's totals: StartBeatOnThread)
  std::chrono::steady_clock::time_point advanceBeganAt_{}, workerEndedAt_{};
  void StartBeatOnThread();
  void FinishBeat();
  void DeliverBeatSync();
  // The game's replay file being written (LastGame), and a replay being played back: its bytes
  // and the stream over them. `profile_`: the player's profile name at the launch.
  std::unique_ptr<RecordFile> replay_;
  std::string playData_;
  std::unique_ptr<CommandStream> play_;
  bool lastWasReplay_ = false;
  std::string profile_;
  struct Timeline;
  std::unique_ptr<Timeline> timeline_;
  uint32_t seekTo_ = 0;  // a jump of the timeline under way: the beat it goes to (0: none)
  bool seekBack_ = false;  // (that jump goes back: it waits for the replay to start over, Relaunch)
  bool relaunching_ = false;  // (End called by Relaunch: the replay goes on, its moments' scan with it)
  // A jump back the held way (Rewind) under way, until its beat is reached (SeekReached); its picture held (frozen_:
  // the window's last frame read back, 0xAARRGGBB, frozenW_ x frozenH_; freezeAsked_: the next frame shown is read
  // back), and its clock: when it was asked, and when its parts were through (seconds from then; -1 not yet).
  bool rewinding_ = false;
  bool rewindArrived_ = false;
  // (that jump starts the session over on the map the window's picture shows, WorldPicture::RestartMap at the load's
  // end, OpenPicture, instead of opening it again behind; MOHO64UI_REWIND_REOPEN=1: opened again, as before)
  bool keepMap_ = false;
  void KeepMapForRewind();
  // (the same for a game launched from the main menu on the map its flight shows, SETONS_R: the game takes the flight's
  // world over, RestartMap at the load's end, when the map was opened as the game would open it: KeepMenuMap;
  // MOHO64UI_FLIGHT_REOPEN=1: opened again, as before. Counted for the tests: moho64ui_MenuFlight's handover fields.)
  bool keepMenuMap_ = false;
  void KeepMenuMap(const std::string& map);
  int handoversKept_ = 0, handoversReopened_ = 0;
  int mapsBegun_ = 0;  // (maps begun behind the window's picture: BeginWindowMap)
  std::string handoverWhy_;
  bool freezeAsked_ = false, frozenTaken_ = false;
  int freezeWaits_ = 0;  // (frames shown without a world drawn since the freeze was asked: after 3 it is held black)
  std::vector<uint32_t> frozen_;
  int frozenW_ = 0, frozenH_ = 0;
  std::vector<uint8_t> captureRgba_;  // (what the renderer reads a shown frame back into: CaptureWindow's, the freeze's)
  struct BackClock {
    std::chrono::steady_clock::time_point asked{};
    uint32_t from = 0, to = 0;
    double ended = -1, loaded = -1, aheadFrom = -1;
    uint32_t aheadTick = 0;
  } back_;
  double BackSeconds() const;
  // (tests: ReplayTimelineSource::Watch, the state's line after these ticks; taken after the beat, on whichever
  // thread ran it, so the lines are guarded)
  std::atomic<bool> watching_{false};
  mutable std::mutex watchMutex_;
  std::set<uint32_t> watchTicks_;
  std::map<uint32_t, std::string> watched_;
  void WatchBeat();
  void TakeFrozen(const std::vector<uint8_t>& rgba, int w, int h);
  void StartMomentScan(const ReplayHeader& header, const std::string& file, const std::vector<std::string>& uids);
  void StopMomentScan();
  void HoldScans();  // (each frame: whether the scans give way to the game)
  // The moments of the game this session plays itself, seen as it goes (the engine's MomentsObserver, sim/moments.h): a
  // played game needs no scan for its score screen nor when its replay is opened, and a replay whose moments were kept
  // (user/replay_moments.h) is checked against them. None for a game loaded from a save: it begins in the middle.
  struct PlayedMoments;
  std::unique_ptr<PlayedMoments> played_;
  void ObservePlayed(const Sim& sim);  // (after each beat, on the thread that ran it, before its hits are taken)
  void CheckKeptMoments();
  // (the scan of a replay file on its own thread, for the timeline and for GameMoments; `ticks`: its length so far)
  std::unique_ptr<Timeline> NewScan(const std::string& file, const std::string& digest, const std::vector<std::string>& uids, uint32_t ticks, int limit,
                                    const char* what);
  std::unique_ptr<Timeline> postgame_;  // (GameMoments' for a game played; its scan read the file at this tick)
  struct WatchMoment {  // (AskWatchMoment's: the replay to open, the beat and the bookmark's name)
    std::string file;
    uint32_t tick = 0;
    std::string name;
  } watch_;
  uint32_t postgameAt_ = 0;
  std::vector<std::unique_ptr<Timeline>> stoppingScans_;  // (LetGoOfScan)
  void LetGoOfScan(std::unique_ptr<Timeline> scan);
  void SeekReached();  // after beats: a jump that got there (or to the replay's end) is over
  void ReadLookOptions(lua_State* L, int options);  // the lobby's Remaster... options into skyNow_
  void StartReplayFile(const SessionDescription& session, const Sim& sim);
  void WriteReplayFromStream(const SessionDescription& session, const Sim& sim);  // (MOHO64UI_STREAM_TO_REPLAY)
  void OpenPicture();
  bool pictureDue_ = false;
  std::string captureTo_;  // (the next shown frame is saved here: CaptureWindow)
  std::function<void(const std::vector<uint8_t>& rgba, int w, int h)> captureInto_;  // (or handed here: CaptureWindowInto)
  int captureIntoWaits_ = 0;
  std::string capture2To_;            // ([head2] the second window's next picture shown is saved here: CaptureSecondWindow)
  std::vector<uint8_t> capture2Rgba_;  // (what the renderer reads it back into)
  void ViewerControls(const std::string& orders);  // the player's pause / resume / end while a replay plays
  uint32_t replayOverAt_ = 0;    // (the beat at which the replay's file was seen to end)
  bool replayEndAsked_ = false;  // (the viewer's End Replay: the replay's game ends in its next beat)
  Vfs* vfs_;
  std::set<std::string> modRemastersMounted_;  // (MODS.json keys mounted so far: the file system has no unmount)
  void MountModRemasters(const std::vector<std::string>& uids);
  std::vector<std::string> hookDirs_;
  std::unique_ptr<Sim> sim_;
  std::vector<std::string> modUids_;
  std::vector<std::string> pendingSync_;
  std::vector<std::string> setupSync_;
  // The window's one picture (see OpenWindowPicture; nullptr: none yet, no window, or it would not
  // open: windowPictureFailed_), and the game's world source over it or over a picture of its own
  // (Picture: declared after it, as it goes first).
  struct WindowPicture;
  std::unique_ptr<WindowPicture> windowPicture_;
  bool windowPictureFailed_ = false;
  // [head2] The second window asked for (UseSecondWindow; nullptr: none) and its size as last given.
  void* window2_ = nullptr;
  int window2W_ = 0, window2H_ = 0;
  bool EnsureWindowPicture(bool remake);
  void BeginWindowMap(bool game, const std::string& map);  // (the game's map or the menus' background's, behind)
  void ServeWindowMap();
  void GiveBackdrop(WindowPicture& wp, int width, int height);
  // (the main menu's background's mode by the option and the fallback; the flight's simulation begun, given to its map,
  // started on the world shown; the still picture)
  void FollowMenuMode();
  void ServeMenuFlight(WindowPicture& wp);
  void StartFlightOnPicture(WindowPicture& wp, bool restart);
  void WarmMenuMap(WindowPicture& wp);  // (the flight's world taken over: made ready for the game's looks as the game loads)
  enum class MenuWarm { Due, Begun };   // (keepMenuMap_: to be begun, ServeLoad; begun at menuWarmFrom_)
  MenuWarm menuWarm_ = MenuWarm::Begun;
  int menuWarmFrames_ = 0;  // the loading screen's frames so far
  std::chrono::steady_clock::time_point menuWarmFrom_{};
  void LetGoOfMenuMap();                // (the load failed or was left: that world the menu's again)
  bool flightGiven_ = false;     // the flight's simulation given to its map opening behind (PrepareSession)
  bool flightShows_ = false;     // the world shown is the flight's, its session started (GameStarted)
  bool flightCovering_ = false;  // the loop's cover: black over a second, held until the battle starts over
  std::chrono::steady_clock::time_point flightFrameAt_{}, coverFrom_{}, flightShownAt_{};
  FlightCost flightCost_;  // (the card's time of the flight's frames, over drawn seconds 10 to 15: the fallback; menu_flight.h)
  // (the log's line every 10 s while it shows: the card's time and the frames' and beats' at their slowest)
  double flightLogGpu_ = 0, flightLogFrameMax_ = 0, flightLogBeatMax_ = 0;
  int flightLogFrames_ = 0;
  std::chrono::steady_clock::time_point flightLogFrom_{};
  std::function<float(float, float)> flightGround_;  // (the picture's ground, CineGround, once the flight's map shows)
  std::vector<uint32_t> still_;  // (Still: the one picture, its size; taken once a size)
  int stillW_ = 0, stillH_ = 0;
  bool stillShown_ = false;
  // The flight's kept first frame (docs/ui-menuflight.md 4.5): the world alone as the flight's first frames show it (its
  // third beat), taken once a run (TakePhoto at the window's size) and kept beside the preferences
  // (<userDir>/menuflight_first_<w>x<h>.raw); at the next start it is shown where the movie shows while the flight's map
  // opens (some 6 s), and the live flight comes in over it (the first pose is always the same). Read and written on a
  // thread of its own (8 MB at 1080p, 33 MB at 4K).
  struct KeptFrame;
  std::unique_ptr<KeptFrame> kept_;
  bool keptShown_ = false;  // (the kept frame is the picture over the window this frame: GiveBackdrop)
  // The main menu's film (Backdrop::Mode::Film; draw/film.h): its player while the main menu is there (made when the
  // menu first shows in that mode, ended when a game is made or the mode changes), the menu's clock for it, its folder
  // (MOHO64UI_MENU_FILM_DIR, else "films" beside the program), and why it cannot be had this run ("": it can; then the
  // background falls back as the flight's does: FollowMenuMode).
  std::unique_ptr<class FilmPlayer> film_;
  std::vector<std::unique_ptr<class FilmPlayer>> filmEnding_;  // (asked to end, dropped once their thread has: no wait)
  const uint32_t* filmGiven_ = nullptr;
  int filmGivenW_ = 0, filmGivenH_ = 0;
  bool filmRestarting_ = false;  // (begun again: the ended player's last picture stays shown until the new one has one)  // (the film's pixels last handed to the card: their player is kept while they are)
  int filmRestarts_ = 0;  // (a film that failed after its first pictures is begun again once, then falls back)
  void EndFilm();
  std::chrono::steady_clock::time_point filmAt_{}, filmOpenedAt_{};
  bool filmShown_ = false, filmFirstLogged_ = false;
  bool filmChecked_ = false;
  bool filmStillOnly_ = false;  // (graphics built into the processor, a film that cannot be played: our own picture in its place)
  std::string filmMissing_;
  std::string FilmFolder() const;
  bool FilmThere(std::string* why);
  void TakeKeptFrame(WindowPicture& wp, const render::Camera& camera, double tick, int width, int height);
  uint32_t KeptKey() const;  // (the camera path's and the looks' the frame is of)
  int MenuSeason(const std::string& map) const;  // (render::Season's value: the flight map's the player's Season)
  void GameLooksBack(WindowPicture& wp);  // (the menus' map begun behind a game's world, not had: ServeWindowMap)
  // A game played (not a replay) is over (SessionEndGame, or the simulation's EndGame: the victory, the defeat), no
  // beat running.
  bool GameOver() const;
  struct CardSink;
  std::unique_ptr<CardSink> card_;
  struct Picture;
  std::unique_ptr<Picture> picture_;
  void DressGamePicture(Picture& pic);
  // The graphics device lost (ServeDevice): the recovery itself; what this program sets again afterwards on the
  // window's picture and on a game's world; what the last one did, for the log and the tests.
  enum class DeviceAsk { None, Check, Lose, Wear, Fail, NoMap };
  DeviceAsk deviceAsk_ = DeviceAsk::None;  // (moho64ui_RecoverDevice: at the next frame boundary)
  bool deviceLoseDone_ = false;            // ("lose": the device is lost on purpose, the frame that notices awaited)
  bool deviceLoseCounts_ = false;          // ("wear": this loss on purpose counts as one of the card's own)
  double deviceLosses_[2] = {0, 0};        // (when the last two losses came, the older first, in seconds without the recoveries' own)
  int deviceLossesKept_ = 0;
  double deviceAway_ = 0;                  // (the seconds all recoveries took, and those a map was loading behind)
  double deviceServed_ = 0;                // (when ServeDevice last looked)
  int deviceRecoveries_ = 0;
  bool deviceClosing_ = false;  // (a recovery failed: the program is closing, nothing more is tried)
  struct DeviceResult {
    struct One {
      std::string name;
      bool ok = false;
      double seconds = 0, deviceSeconds = 0, mapSeconds = 0;
      int deviceTries = 0, props = 0, effects = 0, looks = 0;
      bool world = false, loadBegunAgain = false;
      double noticeSeconds = -1;  // (the renderer's LastRecoverNumbers: the player's notice on the screen, -1: not shown)
      int noticeWidth = 0, noticeHeight = 0;
    };
    bool ok = false, wasLost = false;
    std::string mode, reason, error;
    double seconds = 0;
    int tries = 0;
    int noticeWidth = 0, noticeHeight = 0;  // (the player's notice as handed to the window's picture, GiveRecoveryNotice)
    std::vector<One> pictures;
    float backdropHour = -1, backdropClouds = -1;  // (the menu background's own new world, as dressed)
    bool menuWithoutMap = false;  // (the menus' map could not be opened again: the menu goes on without it)
  };
  DeviceResult deviceLast_;
  void RecoverPictures();
  void MenuMapGone(WindowPicture& wp, const std::string& error);
  void RedressWindowPicture(WindowPicture& wp, bool loadBegunAgain);
  void RedressGameWorld(Picture& pic);
  std::string failedMenuMap_;  // (a background's map that would not open: not tried again)
  int commandSource_ = 0;
  int pictureFocus_ = -2;    // the focus army the picture was last given (0-based; -2: none yet)
  std::string sessionMods_;  // the session's mods as the engine keeps them (serialized Lua)
  std::unique_ptr<SimBlueprints> interfaceBlueprints_;
  std::string map_;
  size_t armies_ = 0;
  uint32_t seed_ = 0;
  double due_ = 0;  // seconds of beats not run yet
  bool wind_ = false;  // the last frame ran with the wind (pace.wind)
  std::unique_ptr<RecordFile> stream_;  // the game's record (replayOut), open while a game runs
  std::unique_ptr<RecordFile> recordReplay_;  // the same as a replay file, for a game with no launch table (noTable_)
  bool noTable_ = false;         // the game launched last is a campaign's operation (LaunchSinglePlayer)
  int recorded_ = 0;             // games recorded in this run
  int lastIndex_ = 0;            // the number the last of them took (RecordIndex)
  std::string recordBase_;       // the running game's record without its extensions (<replayOut>[.n]; empty: none)
  std::string lastTable_;        // the table file of the game recorded last
  bool tableAgain_ = false;      // the game starting is a restart (Relaunch): its table is the last one
  void Record(const std::string& bytes);
  // Saved games: every order and beat of the game so far (its record, for the save), the beats begun, a save asked for or
  // being written, a load checked and due, and the game loading or running that was loaded.
  std::string orders_;
  uint64_t beatsBegun_ = 0;
  struct Saving;
  std::shared_ptr<Saving> save_;
  bool ServeSave();
  struct SavedGameInfo;
  std::string otherFiles_;  // (TakeOtherFiles)
  std::string replayFaf_;   // (TakeReplayFaf)
  std::future<std::string> mapSumRun_;  // the map's sum being worked out beside the load (PrepareSession, OpenRecords)
  std::string mapSum_, mapSumThen_;     // it, and the one in the header of the replay played ("": none, or compared already)
  bool mapChanged_ = false;             // (TakeMapChanged)
  std::unique_ptr<SavedGameInfo> loadDue_, loaded_;
  bool LoadSaved();
  // The recorded game's fingerprint beside its record (<replayOut>.fp: the engine's sim/fingerprint.h, one line per
  // beat, paused ones included, beat 0 after Start), so that a playback can name the first beat it leaves the
  // game at (tools/twocopies.py --compare). Only for a live game with --replay-out, or a replay played back with
  // MOHO64_FINGERPRINT set (fpPlayback_).
  std::shared_ptr<Fingerprint> fp_;
  uint32_t fpBeats_ = 0;
  bool fpPlayback_ = false;
  bool Fingerprinting() const { return fp_ && sim_ && (!play_ || fpPlayback_); }
  void FingerprintBeat();
  // The replay proof (ReplayProof above): what it writes or compares with, made and let go of on this thread with no
  // beat running; ProofBeat after Start and after every beat, on the thread that ran it (game_session.cpp).
  struct Proof;
  std::unique_ptr<Proof> proof_;
  bool proofOn_ = true;          // (the option and the switch at the last launch)
  std::string proofOffWhy_;
  std::string playFile_;         // (the replay file played: its .gfp is compared with)
  std::string proofNoneWhy_;     // (a replay with nothing to compare with: why)
  void ReadProofOption(lua_State* L);
  void OpenProofWrite(const Sim& sim);
  void OpenProofCompare(const Sim& sim);
  void EndProof(const Sim* sim, bool replayGoesOn);
  void ProofBeat(const Sim& sim);
  std::vector<LogTallyEntry> lastTally_;  // (GameWarnings: the game played last's, kept at its end)
  bool tallyKept_ = false;
  // A network game (LaunchNetwork; nullptr: a local game or a replay).
  struct Net;
  std::unique_ptr<Net> net_;
  bool lastWasNetwork_ = false;
  bool LaunchWith(lua_State* L, int config, net::LobbyCore* lobby, std::string* why);
  bool NetEveryoneReady();                  // (false: the beats wait for the others' READY, the waiting dialog shown)
  bool NetBeatOrders(std::string* merged);  // (the next beat's merged orders, or false: wait)
  void NetDigest();                         // (right after that beat, on its thread: the digest of a 50th beat)
  void NetAfterBeat();                      // (then here: the digest to the lockstep, desyncs to the dialog)
  // This program's maxSP, in every game (the original's sim driver after each dispatch, CSimDriver+0x1b8..+0x228): each
  // beat's time not paused, from its orders taken (BeatOrdersTaken) to the end of its tick (NoteBeatTime, on the
  // thread that ran it; -1: paused, or none), the last 24 kept (RollingFloat<25>, +0x1b8, its first / next at +0x220
  // / +0x224), the value sent last (+0x228: 10 at the start, CSimDriver ctor 0x73b767), and a test's value in place of
  // the measure (a network game's moho64ui_NetTestForTests("maxsp"), a local game's MOHO64UI_FORCE_MAXSP).
  struct SpeedMeasure {
    std::chrono::steady_clock::time_point ordersTakenAt{};
    double beatMs = -1;
    std::array<float, 25> beatTimes{};
    int first = 0, next = 0;
    int sent = 10;
    bool forced = false;
  };
  SpeedMeasure measure_;
  void BeatOrdersTaken() { measure_.ordersTakenAt = std::chrono::steady_clock::now(); }
  void NoteBeatTime();   // (right after the beat's tick, on its thread)
  void MaxSimRate();     // (then here: into the ring; when the value changed, message 57 or the local pace)
  // (ours, after a desync: this copy's parts of that beat to the client whose checksum differs, and a client's parts
  // compared with ours: which parts differ, on the console, in the log and in <replay>.desync.txt)
  void NetSendParts(uint8_t client, uint32_t beat);
  void NetCompareParts(uint8_t client, const std::string& bytes);
  std::string NetDesyncBase() const;        // (where the desync's files go: beside the record or the replay)
  void NetAskDetail();                      // (at the game's first desync: the full listing of the next checksum beat)
  // The last launch, for Relaunch.
  std::unique_ptr<SessionDescription> last_;
  std::vector<std::string> lastUids_;
  Sky skyNow_;  // the running game's (kept for Relaunch)
  // The console's `timeofday` (Picture::SetForcedHour): the hour asked for (-1: the match's own), and the way to it, from
  // the hour shown when it was asked, over a second and a half. The match's: DressGamePicture forgets it.
  struct DayAsked {
    float hour = -1, from = 0, shown = 0, along = 0, way = 0;
    double at = -1;  // (its last frame, seconds)
    bool moving = false;
  };
  DayAsked dayAsked_;
  // The launch being loaded (BeginLoad): its description, its simulation until FinishLoad hands it
  // to sim_, and what the worker found (written there, read here after it).
  enum class Load { None, Due, Running };
  Load load_ = Load::None;
  std::unique_ptr<SessionDescription> loadSession_;
  std::unique_ptr<Sim> loadSim_;
  std::vector<std::string> loadUids_;
  bool loadOk_ = false;
  bool loadPrepared_ = false;  // (the loaded simulation handed to the map opening behind: ServeLoad)
  std::string loadWhy_;
  double loadRulesSeconds_ = 0, loadStartSeconds_ = 0;
  std::atomic<int> loadStep_{0};  // (the load's step, written by the loading thread: LoadStep)
  // The load's parts, for its log (Chris's big test, 2026-11-01: 51 s of load, ~2 s of it in the lines then): seconds
  // from BeginLoad; -1 not yet. loadThreadDone_ and loadStateSeconds_ are the loading thread's, read once it is through.
  std::chrono::steady_clock::time_point launchAt_{}, loadBegan_{};
  double loadThreadDone_ = -1, loadStateSeconds_ = 0;
  double loadHandedAt_ = -1, loadMapReadyAt_ = -1, loadNextNote_ = 10;
  void NoteLoadProgress();  // (ServeLoad's, each frame: when each part was seen through; a line every 10 s)
  void PrepareSession(const SessionDescription& session, const std::vector<std::string>& uids);
  // (aheadInLoad: the loading thread's beats; their hand-over and what they leave for this thread: game_session.cpp)
  struct LoadAhead;
  std::unique_ptr<LoadAhead> loadAhead_;
  bool LoadParked() const;       // the loading thread waits at the hand-over
  void HandOverLoad();           // (this thread's part of it, then the loading thread goes on)
  void StopLoadAhead();          // (a launch dropped, the program ending: the loading thread stops at its next beat)
  void RunLoadAhead(Sim* sim);   // (on the loading thread)
  void TakeLoadAhead();          // (FinishLoad: what those beats left)
  // The game's record and replay file opened (FinishLoad's, or the hand-over's when the beats run in the load).
  bool recordsOpen_ = false;
  void OpenRecords(const SessionDescription& session, const Sim& sim);
  std::chrono::steady_clock::time_point loadEndedAt_{};  // (FinishLoad's end: LaunchToLoadEnd, SinceLoadEnd)
};

}  // namespace moho::ui
