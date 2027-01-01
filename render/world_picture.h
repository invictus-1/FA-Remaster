// The world's picture as pixels, for a host that has its own window and its own way of drawing
// (the interface's program with its software backend): the host holds the simulation, tells this
// class about every beat, and asks once a frame for the world as seen by a camera, as a block of
// pixels it then shows under its own controls. The same object answers where things are on that
// picture and what is under a point of it.
//
// This is the first, simple way to join the two (docs/render-answers.md). It costs a read-back of
// the picture from the graphics card every frame; the way without that is one window and one
// device for both, the interface's controls drawn by the renderer's device on top of the world.
//
// Use, with a simulation `sim` and the game's files mounted in `vfs`:
//   sim.collectEffects = true;                       before the simulation's first beat
//   sim.collectProps = true;                         the same, for the scenery's changes (wreckage, trees)
//   sim.collectPropsSeen = true;                     the same, for SetWrecksOnceSeen (which armies have seen a wreck)
//   sim.collectCopiedPoses = true;                   the same, for wrecks that keep their unit's pose (SetWreckPoses)
//   sim.collectHits = sim.collectImpacts = sim.collectHealth = true;
//                                                    the same, for the looks that answer hits (marks on units,
//                                                    ripples, blast waves; about 1% of a beat's time)
//   render::WorldPicture picture;
//   picture.Open(&vfs, "/maps/SCMP_009/SCMP_009.scmap", &error);
//   picture.GameStarted(sim);                        once the session has started
//   picture.Beat(sim);                               after every Tick() (and once for the state at the start)
//   const std::vector<uint32_t>& pixels = picture.Draw(camera, width, height, tick);
// `tick` is the moment to show, in ticks; give the simulation's tick plus the part of the next
// beat that has passed (0..1) and units move smoothly between beats. The picture always shows a
// moment that lies one beat back, between the last two beats it was told of, because the place of
// a unit between two beats can only be known once the second one exists.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "camera.h"
#include "cinecam.h"
#include "linalg.h"
#include "season.h"  // [seasons]
#include "shot_icons.h"  // [projicons]

namespace moho {
class Sim;
class Vfs;
}  // namespace moho

namespace render::gfx {
class Device;
}

namespace render {

class World;

class WorldPicture {
 public:
  WorldPicture();
  ~WorldPicture();

  // Makes an invisible window and a graphics device and loads the map. `vfs` must outlive this.
  // After UseWindow: the device draws into the host's window instead (no invisible window).
  bool Open(const moho::Vfs* vfs, const std::string& mapPath, std::string* error);
  // [nodxc] (Chris, 2026-11-09; the interface's request 51) Whether the shader compiler is beside the program
  // (dxcompiler.dll, gfx.h's ShaderCompilerReady): false with one sentence for the player in `message`, naming the full
  // path it must be at. For a host to ask at its start, before it makes its window, and say so in a dialog of its own.
  // Without it Open fails with the same sentence as its error (no device is made: it used to go on with Direct3D's old
  // compiler and hang at the first map frame).
  static bool ShaderCompilerReady(std::string* message);
  // [logsink] Where the renderer's lines go (render/log_print.h). One sink for the whole program, shared by every
  // picture: the host installs it first thing, before any picture is made or opened, so that the device's report is
  // caught; no picture ever sets or resets it. `sink` is handed EVERY line the renderer prints, the card's start-up
  // report ("card: ...") and the looks' report ("looks: ...") among them, one whole line per call, without its
  // newline and without the lead "render: " (the host puts its own "render:" before it; the few lines without that
  // lead come as they are). `level` is the engine's log's (moho::LogLevel): 1 info for what was printed on stdout,
  // 2 warning for what was printed on stderr. It is called on the thread that printed (the renderer prints from
  // several), so it must be safe to call from any thread at once. With a sink nothing goes to stdout or stderr;
  // nullptr: back to them. A thread's unfinished line is handed over when the thread ends; render::LogFlush hands
  // the calling thread's over at once: a HOST CALLS render::LogFlush (render/log_print.h) BEFORE IT WRITES A CRASH
  // REPORT and at the program's end, so that a line the renderer was half-way through printing is in the log.
  static void SetLogSink(void (*sink)(int level, const char* line));

  // --- [devicelost] the graphics device lost, and made again (Chris, 2026-11-09, the review's A4) ---
  // The card's device can go while a game runs: the driver is reset (another program's fault, or the card's: it happened
  // here on 2026-11-06, a bake beside the game), updated, or the card hangs. The game is the simulation's and is not
  // lost; what is, is everything made on the device. From the frame that notices it (the device says it once on stderr
  // with its reason) DeviceLost is true and this picture draws nothing: Draw gives its last pixels, DrawToWindow,
  // DrawMinimap and the photo calls do nothing, no error line a frame. The host then calls RecoverDevice, on the thread
  // that draws, between frames; Beat may go on meanwhile (the beats are kept and go on being taken).
  bool DeviceLost() const;
  // While the device is there and no world is shown (a map being opened again after a loss): what the opening asks of this thread, with an
  // unseen frame of the device's. The window keeps its last picture: what the host's panels last gave to draw belongs to the old device.
  void StepLoad();
  std::string DeviceLostReason() const;  // (one sentence, for a log or a message; empty while it is not lost)
  // Everything made anew on a new device, the same game going on: every world and everything else on the old device is
  // let go of, the device made again on the same window (tried for up to ten seconds: after a reset the driver may not
  // be back at once), and the map shown opened again as BeginMap opens one (with its `before`, where it had one), given
  // what the old world kept of the game (World::Kept says what is carried over and what begins afresh), drawn unseen
  // with the game's last frame until warm, and shown. It returns when that is done: some seconds, the window not
  // drawn meanwhile. Kept besides: every setting of the picture's own, the beats (GameStarted and Beat are NOT to be
  // called again; the simulation need not stop), the focus army and what it has seen, the second window. A map being
  // opened behind when the device went is begun again (BeginMap with the same path and `before`, its SetLoadCamera and
  // SetLoadDayAndWeather; a session handed to it by PrepareSession is not made ahead again, its events are kept).
  // The host's part afterwards, as after SwapMap: the switches it set on world() itself set again (world() is another
  // object); the interface layer given again (any SetInterfaceLayer call with the pixels: the whole of it is handed
  // over), and the backdrop where one is on (SetBackdrop). A photo being made is dropped (TakeDonePhoto gives none).
  // Also right when the device is not lost (it is made anew all the same: for checks). False with `error`: no device
  // could be made (DeviceLost stays true: try again later, or close), or the map could not be opened again (the
  // picture is then as opened without a map: MapSize 0, world() null).
  // A program with MORE THAN ONE picture (the interface's menu background beside its window's): Direct3D 12 keeps one
  // device a card for the whole program, so all its pictures lose their device together, and none can make a new one
  // while another still holds the lost one (RecoverDevice then fails at once and says so). Such a program first calls
  // LetGoOfLostDevice on every picture (or destroys those it does not need), then RecoverDevice on each.
  bool RecoverDevice(std::string* error = nullptr);
  // RecoverDevice's first half alone: what is kept of the game taken, everything on the device and the device let go
  // of. The picture stays lost (DeviceLost) and draws nothing until RecoverDevice, which then does the rest. For a
  // program with several pictures, see there. False: the picture has no device.
  bool LetGoOfLostDevice();
  // What the last RecoverDevice took: seconds in all, until the new device was there (the old let go of first) and for
  // the map (opened, given the game, warmed, shown); what was carried over; whether a map opening behind was begun again.
  struct RecoverNumbers {
    double seconds = 0, deviceSeconds = 0, mapSeconds = 0;
    int deviceTries = 0;
    int props = 0, effects = 0, looks = 0;
    int scars = 0;  // [settled] (the battle scars past their time: World::Kept::scars)
    bool world = false, groundChanged = false, loadBegunAgain = false;
    // [notice] (SetRecoveryNotice) when the notice's frame was handed to the screen, seconds from the call's start (-1: none
    // was shown), and the size it was drawn at in the window (its own, or smaller where it did not fit)
    double noticeSeconds = -1;
    int noticeWidth = 0, noticeHeight = 0;
  };
  RecoverNumbers LastRecoverNumbers() const;
  // [notice] (the interface's request 52; Chris, 2026-11-11: yes) A picture for the player while RecoverDevice opens the map
  // again: in full screen there is no title bar, and without it the last frame stands still for the seconds the map takes
  // and nothing says why. `pixels`: `width` x `height` of them, row after row with nothing between the rows, each
  // 0xAARRGGBB with the colour already multiplied by its alpha, exactly as SetInterfaceLayer's (alpha 0: the dark ground
  // shows). They are copied here, on the processor's side, so they outlast the device: hand them in once, at any time
  // (before a loss, or between LetGoOfLostDevice and RecoverDevice), and again when the window's size or the language
  // changes; pixels null or a size of 0: none any more.
  // What RecoverDevice does with it, on a picture shown in the host's window (UseWindow and its kin) and on no other: as
  // soon as the new device and its swap chain are there (some tenths of a second into the call) and before the map is
  // opened, it presents ONE frame, very dark all over, with the notice in its middle, one pixel of it to one pixel of the
  // window (not stretched: a small box with the text on a dark ground is what is expected, and text drawn for the
  // window's pixels stays sharp only at its own size). A notice wider or higher than the window is made smaller to fit,
  // its shape kept. That frame stays on the screen until the first frame of the game after the recovery. No notice set:
  // RecoverDevice presents nothing, as before. No device could be made: nothing can be shown. The second window shows
  // nothing of it.
  void SetRecoveryNotice(const uint32_t* pixels, int width, int height);
  // (checks) The notice's frame as the next RecoverDevice presents it, read back into `out` (RGBA bytes, the window's
  // width x height x 4); left empty where none is shown.
  void CaptureRecoveryNotice(std::vector<uint8_t>* out);
  // (checks: the viewer's --lose-device-at) Loses this picture's device on purpose (gfx.h, Device::LoseForTest: Direct3D
  // 12 for real, by ID3D12Device5::RemoveDevice; Vulkan made up); the next frame notices. False: no device, or it cannot.
  // [notice] Between LetGoOfLostDevice and RecoverDevice (the picture has no device then): the device that RecoverDevice
  // makes next is lost in the same way right after the notice's frame (or where that would be), for trying a second loss
  // in the middle of a recovery. RecoverDevice then returns false with DeviceLost still true and everything it had kept
  // of the game held, as when no device could be made: the next RecoverDevice starts from there.
  bool LoseDeviceForTest();

  // --- [bgload] a map opened behind the one shown (the interface's request 37) ---
  // A picture that goes from map to map (the menu's, a game's, the menu's again) is opened once on the host's window
  // without a map (UseWindow, Open with an empty map path: it shows the interface at once) and given each map with
  // BeginMap; the window keeps showing what it has (the world shown, or the interface alone) while the next map opens.
  // On an open picture: starts opening `mapPath` as a second world, on a thread of its own and on this picture's device,
  // while the frames go on as before. What takes time of its textures and buffers is done on that thread; what has to be
  // done on the frames' thread (the device's own tables) is done by DrawToWindow (and Draw) after each frame, at most
  // SetLoadBudget's time a frame; its pipelines are made on the device's own thread. It takes the picture's settings as
  // Open would (texture detail, season, the lighting bundles; ray tracing's shaders by SetRayTracing /
  // SetRayReflections as they are now); `before`, where given, is called with the new world on the loading thread
  // before it opens (it touches that world alone), for switches of its own a host sets before a map opens. False: no
  // device yet, a map is being opened behind already (CancelMap first), or no map given.
  bool BeginMap(const std::string& mapPath, std::function<void(World&)> before = {});
  // The map begun is open, its pipelines made, and it has been drawn once or twice unseen by the camera it will first be
  // shown by (warm frames: one at most after each frame of the world shown; what its first frame makes is made in them):
  // SwapMap would show it from the next frame, and that frame is an ordinary one. ([warmtarget] Each warm frame is
  // recorded on the map's loading thread - what its first frame makes for the first time, its pictures at the window's
  // size, textures and tables, made there as the opening's are, the rest asked of the frames' thread within
  // SetLoadBudget's time a frame - and then made on the frames' thread from the recording: a few milliseconds of it,
  // where one warm frame took it up to 1.7 s before.)
  bool MapReady() const;
  // The camera the map begun will first be shown by (the game's camera at its start), for its warm frames; at first one
  // over the map's middle. Any time before it is ready.
  void SetLoadCamera(const Camera& camera);
  // [session] The day and the weather the map begun will first be shown with (SetDayAndWeather's, as the game's will be
  // given after SwapMap), for its warm frames: the sky, the clouds, the light shafts and the weather on the horizon are
  // made for that hour there, and not in the game's first frame (450 ms at 4K with the day given only after the swap).
  // The world shown meanwhile keeps the picture's own. Any time before it is ready; SetDayAndWeather after SwapMap as now.
  void SetLoadDayAndWeather(float startHour, float dayLengthSeconds, bool weather);
  // The map begun could not be opened (`error`: why); CancelMap lets go of it.
  bool MapFailed(std::string* error = nullptr) const;
  // Once MapReady: the map begun is the world shown from the next frame on (and world() is it). The world shown before
  // is let go of on a thread of its own, and what it held on the card over the next frames, a share each frame (the
  // menu's world does not stand in the game's memory). What the picture keeps of the world shown begins afresh with it:
  // the beats (SimFrames: GameStarted and Beat come after SwapMap; not while Beat may be running), the minimap's ground,
  // what the focus army sees. Kept: every setting of the picture's own (Set* above and below; the focus army), and the
  // world's switches WorldPicture sets (SetLifeBars, SetWorkBars, SetUnexplored, SetStrategicIcons, SetSelectionMarks,
  // SetOrderLineSettings); the lists of what the interface shows in the world (selection, hover, shapes, ranges, meshes,
  // decals, ghosts, borders, the playable part) begin empty, as for a new map. Switches a host sets on world() itself are
  // set again on the new one (or in BeginMap's `before`). False, nothing done: not ready, or a photo is being made.
  // A world Open made itself (Open with a map) is let go of on this thread at once, and what it made on the card stays
  // there until the picture goes (its parts do not let go of what they made): open such a picture without a map.
  bool SwapMap();
  // [restart] (the interface's request 45 R1: a replay's jump back) A new session on the map shown, without opening it again
  // (2-3 s on a 4v4 that way): the world is put back as the map was opened (World::RestartGame: no unit's traces, no
  // wreckage, scars, tracks, game's decals, effects, particles, debris, dust, unit wear, hot metal or ripples; the map's
  // props as the map has them; the ground the game laid flat as it was), and what the picture keeps of the world shown
  // begins afresh as after SwapMap: the beats, the minimap's ground, what the focus army sees. Kept: the ground, its
  // textures, the pipelines, the models already made, the map's own decals, props and looping effects, the sky, every
  // setting of the picture's own and the world's switches; the lists of what the interface shows in the world begin empty.
  // The host then calls GameStarted and Beat with the new game's simulation, as after SwapMap. Between frames (a frame
  // LifeBarAnchors began is ended unseen), and not while Beat may be running; a map being opened behind is left as it is,
  // with the session handed to it. False, nothing done: no world, or a photo is being made.
  bool RestartMap();
  // [takewarm] Before RestartMap on a world that goes on into another game with other looks (the menu's flight's map taken
  // over by a game): the world shown drawn unseen with its looks as they are now, as a map opened behind is (BeginMap's warm
  // frames), so that what the new looks make for the first time is made while the host still shows its loading screen: the
  // pipelines on the device's own threads, several at once, none waited for. Without it the game's first frame made them one
  // after the other (97 s of one frame, 2026-12-17, the first start after a change to the water's shader: the flight has no
  // Weather Effects, the game had). The host gives the game's looks to the picture and its world first, then calls this with
  // the game's first camera, day and weather (as SetLoadCamera and SetLoadDayAndWeather; startHour below 0: the picture's
  // own), goes on calling DrawToWindow with the world not shown (SetWorldShown), and calls RestartMap once ShownWarm.
  // Ended early by RestartMap (which waits for the pipelines of a frame already recorded), by SwapMap, or by a lost device.
  // The world's hour and weather stay as they are. Nothing to do (ShownWarm at once): no world, or one that Open opened
  // itself, which has no way to draw without waiting for its pipelines.
  void WarmShown(const Camera& camera, float startHour, bool weather);
  bool ShownWarm() const;
  // (the last WarmShown's: seconds until it was warm, its frames and the longest of them in ms)
  struct WarmNumbers {
    double seconds = 0, longestMs = 0;
    int frames = 0;
  };
  WarmNumbers LastWarmNumbers() const;
  // [settingshold] The player's graphics settings changed in a running game: the host calls this right BEFORE it gives the new
  // ones to the picture and its world (between frames), and then draws on as always. What they need for the first time was
  // made in the first frame that wanted it, one after the other on the frames' thread (Low to Ultra on a GTX 1080: one frame
  // of 42 s). Now the picture as it is (drawn once more here, with the settings as they still are) stays on the window under
  // the host's interface while the world is drawn unseen with the new ones (as WarmShown: the pipelines on the device's own
  // threads, none waited for), and DrawToWindow shows the world again once all is there. Where nothing new is needed that is
  // a few frames. Called again meanwhile (another change): the same picture stays, what is newest is made ready. The game
  // goes on; of its effects meanwhile only what lasts is kept (as with the world not shown). After a minute (two, with
  // further changes) the world is shown in any case, waiting for what is missing as before. No photo is begun meanwhile.
  // Nothing: no world shown, a photo being made. (Draw, without a
  // window: hands out its last picture meanwhile.)
  void HoldForSettings();
  // For how long the picture has been held by it now, in seconds (0: it is not), for the host's line about it.
  double SettingsHeld() const;
  // [ui 39] While on, the lighting bundles' Set* calls (SetAtmosphere, SetSoftShadows, SetRayTracing, SetRayReflections,
  // SetWeatherEffects, SetGroundDetail, SetFrameGeneration, SetHiddenOutlines) are kept for the next map and not laid on
  // the world shown: give a game's looks with it on, then BeginMap, so that the map opens and is warmed with them (its
  // shaders and pipelines made while it opens) and the world shown meanwhile (the menu's, hidden) is left as it is.
  // SwapMap lays them on and ends it; HoldLooks(false) ends it too, laying them on the world shown then.
  void HoldLooks(bool on);
  // The map begun is not wanted: let go of once its opening is done (that goes on, over the next frames); another may
  // be begun at once.
  void CancelMap();
  // [letgo] (the interface's request 100: the main menu's film) The world shown let go of, the picture and its device kept:
  // what it holds given back over the next frames (as a world a SwapMap leaves is; one that Open made itself at once, and
  // its card memory only when the picture goes, as SwapMap's), and from then on each frame the backdrop and the interface
  // layer alone, over black, as a picture just opened draws them; a later BeginMap / SwapMap as in a picture just opened:
  // the game's beats begin afresh (GameStarted again) and the world's own switches (SetLifeBars, SetWorkBars, SetUnexplored,
  // SetStrategicIcons, SetSelectionMarks, SetOrderLineSettings) are given again after that swap. The picture's own settings
  // stay as set (SetWorldShown among them). Between frames, and not while Beat may be running (the beats are made anew, as
  // SwapMap's and RestartMap's). A map opening behind is left as it is (CancelMap for that). False (nothing done) while a
  // photo is being made; true otherwise, also when no world was shown.
  bool LetGoOfWorld();
  // At most this long of each frame (milliseconds, after its EndFrame) goes to what a map opening behind, or a world
  // being let go of, asks of the frames' thread (2 at first; at least one ask a frame is always done).
  // `wait`: the budget's rest is waited through for what the map opening asks next (a loading screen's, where nothing
  // else is to be shown soon); no longer than the budget, and not while a world is being let go of.
  void SetLoadBudget(float ms, bool wait = false);
  // What the last map opened behind took: seconds from BeginMap until it was open (Open on its thread) and until it was
  // ready (MapReady first true, as seen by a frame's service), the asks done on the frames' thread and their time (the
  // longest share of one frame, all together), its warm frames and the longest of them.
  struct LoadNumbers {
    double openSeconds = 0, readySeconds = 0;
    long asks = 0;
    double longestServiceMs = 0, serviceMs = 0;
    int warmFrames = 0;
    double warmLongestMs = 0;  // (the longest warm frame, ms)
  };
  LoadNumbers LastLoadNumbers() const;

  // --- the picture straight into the host's window (the way without a read-back) ---
  // With UseWindow and an empty map path, Open makes no world: DrawToWindow then shows the interface
  // alone (the menu's screens; its moving background drawn by another WorldPicture into the layer).
  // A window takes one such picture at a time: close one (destroy the WorldPicture) before the next
  // opens on it - the menu's before the game's, the game's before the menu's again. (A window that
  // has shown pictures this way does not show the host's GDI drawing any more.)
  // Before Open: the device is made on the host's window `hwnd` (its whole client area) and shows
  // the picture there itself, through the graphics card's swap chain (DrawToWindow); nothing is
  // read back and the window is not to be drawn into by the host otherwise. Draw is then not to be
  // used; DrawMinimap still is (its ground is drawn without being shown).
  void UseWindow(void* hwnd);
  // The same for a host on another system (Vulkan; written to the specification, untried: there is no
  // such system here): its window as its window system has it, `system` as gfx::DeviceDesc::WindowSystem
  // (1 Xlib: `window` the X11 Window id, `display` the Display*; 2 Wayland: the wl_surface* and the
  // wl_display*; 3 Metal: a macOS view's CAMetalLayer*, no display), at `width` x `height` pixels.
  void UseNativeWindow(int system, void* window, void* display, int width, int height);
  // The same where the host makes the window's Vulkan surface itself (SDL3 on Linux and macOS:
  // SDL_Vulkan_GetInstanceExtensions, SDL_Vulkan_CreateSurface), before Open, in place of UseWindow and
  // UseNativeWindow: the instance extensions its window needs, and a function that makes the window's surface
  // for the VkInstance it is given (as a void*) and returns the VkSurfaceKHR as a 64-bit value (0: it could not).
  // The picture draws with Vulkan then (SetVulkan is not needed). `width` x `height`: the drawable's size in
  // pixels at first; later sizes come with each DrawToWindow, as with the other windows.
  void UseHostSurface(std::vector<std::string> instanceExtensions, std::function<uint64_t(void* vkInstance)> createSurface, int width, int height);
  // [head2] The original's head 1 (FAF's multihead.lua: a world view of camera CameraHead2 on the second screen; the
  // interface's request 48, docs/ui-dualscreen.md section 4): a second window on this picture's device, `width` x
  // `height` pixels. Before or after Open (made with the device, or at once); one at a time; closed by CloseSecondWindow
  // or with the picture. What it shows: the views given to SetViews with `window` 1 (their rects in its pixels), and
  // SetSecondInterfaceLayer's layer over them, over black (no such view - the front end, a loading - the layer alone).
  // The first window paces the frames as ever; the second is drawn only when its swap chain has a picture free (a 160 Hz
  // screen beside a 240 Hz one: about 160 times a second), and never makes a frame wait; when it is not, its views are
  // not drawn that frame and it keeps the picture it shows. Both windows show the same moment of the game.
  bool UseSecondWindow(void* hwnd, int width, int height);  // (Win32; false: it could not be made, `SecondWindowError`)
  // (Vulkan: the host makes the second window's surface for the instance it is given, as UseHostSurface's)
  bool UseSecondHostSurface(std::function<uint64_t(void* vkInstance)> createSurface, int width, int height);
  void CloseSecondWindow();
  bool SecondWindowOn() const;
  std::string SecondWindowError() const;
  // Its interface layer, exactly as SetInterfaceLayer's; a new width x height resizes the second window's pictures.
  void SetSecondInterfaceLayer(const uint32_t* pixels, int width, int height, int pitch, int x, int y, int w, int h);
  bool SecondWindowDrawnLastFrame() const;  // (stats, checks)
  // (checks) The second window's next picture shown (its views and layer as they go to it) read back into `out`, RGBA,
  // its width x height x 4, when that frame ends; as CaptureNextWindowFrame. Not in a frame whose first window is read
  // back too (CaptureNextWindowFrame): then the frame after.
  void CaptureNextSecondWindowFrame(std::vector<uint8_t>* out);
  // Before Open: draws with Vulkan in place of Direct3D 12 (being tried: docs/render-vulkan.md).
  void SetVulkan(bool on);
  // (checks) Before Open: the graphics API's validation layer, where installed (the viewer's --debug).
  void SetDebug(bool on);
  // (checks) Before Open: where the device keeps its compiled shaders and the driver's pipelines (gfx.h,
  // DeviceDesc::shaderCache: "" the user's own folder, as at first; "-" none kept), for a test that must not write into
  // the folder the player's game uses (the viewer's --recover-test with --shader-cache).
  void SetShaderCache(const std::string& folder);
  // [gtx1080] (checks) Before Open: a smaller card imitated on this one (gfx.h, DeviceDesc::noRayTracing, cardMemoryMB): no ray
  // tracing (RayTracingSupported false, as on a GTX 1080), and that much card memory (0: the card's own). The device's report
  // in the log says so.
  void SetCardImitation(bool noRayTracing, int cardMemoryMB);
  // The host's interface, laid over the world by the next DrawToWindow: `width` x `height` pixels
  // (the window's size), each 0xAARRGGBB with the colour already multiplied by its alpha (alpha 0:
  // the world shows through), `pitch` pixels from one row to the next. (x, y, w, h) is the part that
  // has changed since the last call: all of it the first time and after a change of size; w or h 0:
  // nothing has. The pixels must stay where they are until that DrawToWindow.
  void SetInterfaceLayer(const uint32_t* pixels, int width, int height, int pitch, int x, int y, int w, int h);
  // [backdrop] A picture over the whole window drawn by the card (the loading screen's film, the "IN TRANSIT" cover;
  // the interface's request 38): `width` x `height` pixels 0xAARRGGBB with the colour already multiplied by its alpha,
  // as SetInterfaceLayer's, `pitch` pixels from one row to the next. Handed to the card by the next DrawToWindow (the
  // pixels must stay where they are until then); give it again only when the picture changes (a film: each new frame).
  // `fit`: stretched to the window, or its shape kept, covering the window (its sides cut) or inside it (the rest
  // clear). Drawn under the interface: over the world (`overWorld`), or only where no world is drawn (the menu's
  // black, or SetWorldShown off). pixels null: none any more.
  enum class BackdropFit { Stretch, Cover, Contain };
  void SetBackdrop(const uint32_t* pixels, int width, int height, int pitch, BackdropFit fit, bool overWorld);
  // [backdrop] How strongly it shows (0: not at all .. 1) and a colour it is multiplied by (0xRRGGBB), from the next
  // DrawToWindow on (a cover fading out: a smaller alpha each frame). 1 and white unless set.
  void SetBackdropLook(float alpha, uint32_t tint = 0xFFFFFF);
  // The world as Draw draws it, the interface over it, shown in the window.
  void DrawToWindow(const Camera& camera, int width, int height, double tick);
  // DrawToWindow waits for the screen's refresh (vertical sync, as at first) or not.
  void SetVsync(bool on);
  // "Low Latency" (the Video tab's; off as at first, a player's option): the camera, the cursor's feedback and the
  // interface answer the mouse and the keys sooner (gfx.h, Device::SetLatencyLimiter). The frames waiting to be shown
  // are kept to one and each frame begins just in time for its refresh; with it, the host calls WaitForNextFrame once
  // a frame, just before it reads its input (its window's events, the mouse's place), and then draws the frame
  // (DrawToWindow): the wait is there, so that what it reads is as fresh as the frame allows. Set before or after
  // Open; only for the picture shown in the host's window.
  void SetLowLatency(bool on);
  // Once a frame, just before the host reads its input. With Low Latency off it returns at once.
  void WaitForNextFrame();
  // For checking: the next DrawToWindow also reads what it shows back into `out` (RGBA bytes).
  void CaptureNextWindowFrame(std::vector<uint8_t>* out);
  // [panels] (the map tool's; the interface's request 66) What the host draws itself over everything in the window, with the
  // picture's device: called by every DrawToWindow in the window's pass, after the interface's layer; a photo's own frames
  // never have it. What it makes on the device is its own. With width 0 (nothing to draw): this device goes (it was lost,
  // or another function or none is set), and what was made on it is let go of; a later call comes with another device.
  // Set none before what the function uses goes.
  void SetWindowPanels(std::function<void(gfx::Device& device, int width, int height)> draw);
  void GameStarted(const moho::Sim& sim);
  // [session] The game's session handed to the map being opened behind, before SwapMap: once the host's simulation is
  // loaded and before its first beat (no beat running: it reads the simulation now). The models the game's first frames
  // would make (78 ms in a skirmish's second frame at 4K) are made on a thread of their own once the map is open and
  // warmed: the kinds of the units there at the start and what each of them may build (as SimFrames::WatchBuildable
  // asks), and the props the simulation makes as it starts (the map's, and those its scripts add: the deposits), all as
  // the simulation's looks have them. MapReady waits for them. The props' events it takes from the simulation go back with
  // the first beat after SwapMap (Beat), or with the next beat of the world shown where the map is cancelled. False,
  // nothing done: no map being opened behind (or it failed), or a session handed to it already.
  bool PrepareSession(const moho::Sim& sim);
  void Beat(const moho::Sim& sim);

  // The world as `camera` sees it, `width` x `height` pixels, each 0xAARRGGBB, row by row from the
  // top (the form of the interface's moho::ui::Image). Valid until the next Draw.
  const std::vector<uint32_t>& Draw(const Camera& camera, int width, int height, double tick);

  // --- what the interface shows in the world; each stays as set until it is set again ---
  // The selected units, by entity id: a ring on the ground under each, its strategic icon in the
  // selected form.
  // The army the picture is for (the engine's number, from 1; 0: no one army, everything shows, as
  // at first). From the next beat on, other armies' units show as that army knows them (the
  // engine's ReconOf): the unit while it is seen, its blip (the strategic icon without detail, at
  // any distance) while it is on radar, sonar or omni alone, nothing otherwise; their shots only
  // where the army sees. The minimap, UnitAt and UnitsIn go by the same.
  void SetFocusArmy(int army);
  // The game's option FogOfWar: true for "unexplored" (ground the focus army has never seen is all
  // but black, in the picture and on the minimap, until it is seen); false, as at first, for
  // "explored" (it looks like ground seen before). What the army has seen is kept from when it
  // became the focus army.
  void SetUnexplored(bool on);
  void SetSelection(const std::vector<uint32_t>& ids);
  // The unit under the mouse: marked with the original's brackets of that kind (1 the player's own
  // or an ally's, 2 an enemy's, 3 anyone else's). Kind 0 or an id that is no unit's: no mark. A
  // selected unit keeps its selection brackets.
  void SetHover(uint32_t entity, int kind);
  // Life bars over units (selected, under the mouse, or damaged and near): OFF at first; a player's
  // switch for them is the interface's.
  void SetLifeBars(bool on);
  // Life bars go over the units of the army the picture is for and of the armies allied with it
  // (the engine's numbers, from 1; none at first), as the original's; over the enemy units the
  // army sees now only with SetLifeBarsOnEnemies (the console's ui_ForceLifbarsOnEnemy, FAF's
  // "Always Show Enemy Lifebars": OFF at first, as the original). For no one army: every unit's.
  void SetAllies(const std::vector<int>& armies);
  void SetLifeBarsOnEnemies(bool on);
  // [pausemark2] The game's pause mark (over a unit that is paused or has a toggle off) shows over the focus army's own
  // units and, as the original, over its allies' (ON at first); off: over its own units only. A player's option
  // (Chris, 2026-11-13). The mark is centred on the unit's icon place, as the original draws it.
  void SetAlliesPauseMarks(bool on);
  // [reloadbars] The player's option "Reload Bars" (issue 15; Chris, 2026-12-27): true, a unit whose weapon shows its
  // firing cycle (RenderFireClock: the Summit, missile launchers) has its reload bar as every other unit's work bar, by the
  // same rules (SetWorkBars, own units, not past the bars' distance, none where the blueprint hides them); false, as at
  // first: only while it is selected or under the mouse. Taken at the next frame.
  void SetReloadBarsAlways(bool on);
  // [projicons] The shots seen from far up (a nuke's symbol, yellow squares), in every view and on the minimap: the
  // original's console switches in one struct (shot_icons.h names each), its values at first.
  // SetStrategicIcons(false) leaves them, as the original's switch does: `on` false for a picture without any.
  void SetProjectileIcons(const ShotIconSettings& settings);
  // [hitblink] How long the symbol of a unit of the focus army blinks after a hit, in seconds, and how fast
  // (ui_StrategicIconBlinkDuration 0.5, ui_StrategicIconBlinkRate 0.6); 0 seconds: not at all.
  void SetIconBlink(float seconds, float rate);
  // [wrecksseen] Wrecks appear only once seen (World::wrecksOnceSeen; ui request 53): OFF at first, the original's
  // way (a wreck made out of sight is drawn under the fog at once). On: a wreck made in the game is drawn only from
  // the moment the focus army or an ally has had its place in sight, with its heat, smoke, shadow and pile; one
  // destroyed before that is never drawn. With no focus army everything is drawn. May be set at any time: put on in
  // a game, the wrecks not seen so far go from the next frame; put off, all held back show at once. A change of
  // the focus army is followed. Trees and other props made in the game are never held back. A player's option.
  void SetWrecksOnceSeen(bool on);
  // [wreckpose] A unit's wreck keeps the pose its unit died in (World::wreckPoses): ON at first, the original's way
  // (TryCopyPose: a wreck's turret stays turned where it pointed, a walker's legs where they stood). Off: every wreck
  // in its mesh's rest pose, as this renderer drew them before. Needs Sim::collectCopiedPoses set before the
  // simulation's first beat (without it no pose is told and every wreck is at rest); a wreck made before a save was
  // loaded has none; a remastered unit's own wreck model made in one piece (every vertex on one bone) never wears one,
  // one bound to the unit's bones does. May be set at any time. A player's option.
  void SetWreckPoses(bool on);
  // [seamirror] The water's mirror of land and rocks WITHOUT ray tracing made stronger (Water::strongMirror): ON at first
  // (Chris, 2026-11-17). Off: the mirror as this renderer drew it before (seen low over the sea the water mirrors mostly
  // the sky there). With ray tracing on it changes nothing. May be set at any time. A player's option, if one is wanted.
  void SetStrongWaterMirror(bool on);
  // [snowswitch] The hollows' shade on lying snow baked once over the map (Terrain::snowBake, [snowbake]) instead of worked
  // out per pixel: ON at first (Chris, 2026-12-18, after the 4K close-ups: the same picture, every pixel within 1 of 255;
  // the ground's pass about 0.5-0.6 ms less at 4K on snow). On the card: two bytes a texel, two texels a world unit each way
  // (8 MB on a map 1024 units wide such as Seton's, 32 MB at 2048, at most 128 MB: 8192 a side), made only once snow lies and
  // kept until the next map even when turned off. Off: per pixel, as before. May be set at any time (the bake made when first
  // wanted; turned on mid-snow, its small compute pass may be made then, once). A player's option.
  void SetSnowBake(bool on);
  // [cardfade] Smoke that is cut off along a straight line at the sides of its picture (some of the original's is) fades out there
  // (World::cardFade, 0.15 of the card at each side): ON at first (Chris, 2026-12-20). The modern look only. Off: as the pictures
  // were drawn. May be set at any time; turned on in the middle of a game, the next frame looks once at each smoke texture in use
  // (a file of at most 512 KB each). A player's option, if one is wanted.
  void SetSmokeEdgeFade(bool on);
  // [lightgroups] With ray tracing: the lights of one muzzle or salvo, close together, share one shadow ray (World::rayLightGroups,
  // 0.15), so that a battleship's salvo no longer leaves a speckle of dots beside its guns; a faint second shadow may go with it: ON at
  // first (Chris, 2026-12-20). Without ray tracing it changes nothing. Off: as before. May be set at any time. A player's option, if
  // one is wanted.
  void SetLightGroups(bool on);
  // [layercut] The remastered ground reads only the layers that are there (World::layersCut): ON at first (Chris, 2026-12-20; 0.1-0.2 ms
  // less at 4K on Seton's, nearly every pixel within 2 of 255). The modern look only. Off: every layer read, as before. May be set at
  // any time. No player needs a switch; it is there to compare.
  void SetGroundLayersCut(bool on);
  // [faraniso] The remastered ground's textures read with about this many samples at most along the line of sight (World::groundAniso):
  // 0 (at first) the most, 16. 4, on an RTX 4090 at 4K (2026-12-21): the ground's pass 2.40 -> 2.27 ms in a low view, 0.02-0.05 ms
  // less in the usual ones (with FSR 3 at 0.59: 0.05 and nothing), the picture the same but for some 200 of 8.3 million pixels. So
  // little that it is worth a player's option only if a weak card shows more. The modern look only. May be set at any time.
  void SetGroundAnisotropy(int taps);
  // [keepdefault] The particles kept on the card from frame to frame, only the newborn sent (Particles::keepOnCard): ON at
  // first (12-15: late in a big battle the frame's thread about 2 ms less, the card about 2.8 ms; the same picture). Off: all
  // that live sent each frame, as before. May be set at any time (the next frame gathers the other way).
  void SetParticlesKept(bool on);
  // The game's effects remastered (the visuals track's files where it has made some: true, as at
  // first) or as the original has them (false). A player's option.
  void SetRemasteredEffects(bool on);
  // The effects quality setting: the share of their particles effects throw out (1, as at first, all;
  // 0.5 for a slower card). A player's option.
  void SetEffectsQuality(float share);
  // AMD's FSR 1 (upscale.h): the scene drawn at `share` of the picture's width and height and brought up
  // to it: 1 off (as at first), 1/1.3 "Ultra Quality", 1/1.5 "Quality", 1/1.7 "Balanced", 1/2
  // "Performance". Icons, bars and the interface stay sharp. A player's option, for slower cards.
  void SetUpscale(float share);
  // AMD's FSR 3 (fsr3.h) in place of FSR 1, at SetUpscale's share: the scene drawn a little shifted every
  // frame and brought up from what the frames before saw; at a share of 1 it smooths the edges at the
  // picture's own size, in place of anti-aliasing. Needs anti-aliasing off (gSceneSamples 1 before Open);
  // with it on, FSR 1 stays. Off as at first. A player's option.
  void SetTemporalUpscale(bool on);
  // Reflections by ray tracing (World::rayReflections): smooth surfaces and the water mirror what their rays meet,
  // what is off the screen too. The surfaces' shaders are built for it when a map is opened (gRayShaders), so it
  // takes effect from the next Open; switched off later it stops at once. Only where the device has ray tracing
  // (Direct3D 12 with DXR 1.1, Vulkan with ray queries; never on the Mac); elsewhere nothing changes. Off as at
  // first. A player's option. The other lighting options are the world's own switches (world(); their costs in
  // docs/render-lighting.md, "The options").
  void SetRayReflections(bool on);
  // The lighting upgrade's options in the four bundles the game's settings show (Chris, 2026-10-17: all of them
  // in, bundled where they go together); each off as at first, a player's option, the modern look's; set before
  // or after Open, each stays as set. Costs at 1440p on an RTX 4090 (docs/render-lighting.md, "The options"):
  // Atmosphere: light in the air, volumetric clouds, the sky from tables (World::volumetricFog, volumetricClouds,
  //   skyTables); with a time of day (SetDayAndWeather); together about 0.25 ms cheaper than without. Since
  //   2026-10-18 also the zoom out through the volumetric clouds (World::cloudZoom, a trial; Chris: every new look
  //   on): +0.4 to 1.0 ms only with the camera at the clouds' layer or above. And the land far off past the map's
  //   edge with a softer edge (World::beyondLand; where the world beyond the edge is shown): 0.03-0.19 ms.
  void SetAtmosphere(bool on);
  // Soft shadows: the sun's shadows soft by their distance from what casts them, and contact shadows
  //   (World::softShadows, contactShadows); about +0.37 ms.
  void SetSoftShadows(bool on);
  // Ray tracing: bounce light, reflections and the small lights' shadows (World::bounceLight, SetRayReflections,
  //   rayLightShadows: reflections and the shadows from the next map opened, their shaders being built then); about
  //   +0.75 ms, and the shadows' cost by how many small lights are in view (docs/render-lighting.md); only where
  //   RayTracingSupported, elsewhere nothing changes.
  void SetRayTracing(bool on);
  // Weather effects: rain and snow lit where they fall, rain's splashes, wet shorelines with stronger caustics
  //   (World::litRain, rainSplashes, waterDetail), and each unit's own snow, shed in combat (World::unitSnow);
  //   about +0.05 ms while it rains. And the weather on the horizon (World::horizonWeather, proposed here: winter
  //   ice, fog banks and showers on the sea beyond the map's edge).
  //   And units wet in rain and muddy from soft ground, drying and flaking off (World::unitDirt): about 0.01-0.02 ms.
  //   And surf and sea spray (World::surf): waves breaking on the shores, spray on rocks and off ships' bows; the water
  //   up to +0.1 ms with surf over a third of the screen.
  //   And a map's streams as real water (World::streamWater, stream_water.h): deeper in the middle, a soft wet shore,
  //   ripples and white water flowing downstream, the sky mirrored, rings in rain; about 0.05-0.13 ms at 1440p.
  //   And the rain-wet ground (World::rainGround): where a map has wet twins of its ground's materials, the ground goes
  //   over to them as it gets wet, the hollows first, and back as it dries; +0.13-0.16 ms while the ground is wet.
  //   And the lying snow (World::snowGround): where a map has snow materials, the snow drawn in them (drifted, packed where
  //   trodden, slushy at the thaw); on any map, shaded by what is round it (valleys, hollows, trees and rocks) and lying
  //   deeper or thinner by the wind, the trees and the slope; +0.2 to 0.3 ms while snow lies.
  //   [undersnow] And the map's low plants under the lying snow (World::plantsUnderSnow): its ferns, bushes and weeds
  //   sunk into the snow, bowed by it and dusted white, the lowest buried first.
  //   [wakes] And the ships' wakes remade (World::wakesRemade, wakes.h): foam-line arms, streaks that keep their place on
  //   the water at the screen's resolution, laid along each ship's way and fading out, so a large slow ship's wake no
  //   longer shows as broad blocky bands cut off square; +0.001 ms of the card and 0.005 ms of the processor with 28 ships moving at 1440p.
  void SetWeatherEffects(bool on);
  // [oceanown] The real ocean by a value of its own (World::oceanWaves, oceanLift, its foam patches; the surf and the remade
  // wakes come with it). Never called: the ocean goes with SetWeatherEffects. Once called it decides alone, whatever the
  // weather effects say, in either order. Set before or after Open, kept for the next map.
  void SetRealOcean(bool on);
  // Ground detail: grass near the camera, pressed flat round units and buildings (World::groundCover); about
  //   +0.05 to 0.2 ms when zoomed in, nothing from afar; and battle scars (World::battleScars): the scorches and
  //   craters of the fighting stay on the ground, weathering, up to 2000; light through leaves (World::leafLight):
  //   the sun shines through leaves, grass and plants; deep tracks (World::deepTracks): the ground pressed
  //   where units drive and walk, by the kind of ground it is; wildlife (World::wildlife): birds over the
  //   woods and shores that scatter from fighting, fireflies at dusk; and plants that react (World::plantsReact,
  //   [plants]): grass and bushes pressed over where units drive and springing back, burnt where blasts and fires
  //   were and growing back, felled trees still, burnt ones bare. And a map's painted mud (World::mudMask): its
  //   banks muddy, glossy with puddles in rain, paler and cracked as they dry; up to +0.1 ms close by, only where mud is.
  //   [scars] And the marks' relief lit as the ground (World::markRelief): craters and trenches keep their look by night
  //   and soften under lying snow (no dark squares round the marks, no dark strips beside the trenches).
  //   [leftover] And dry ground matt at grazing light (World::groundMatt): no sheen like wet plastic on the soil
  //   at dusk and dawn.
  //   [plantlod] And the cover's plants by their size on screen (World::plantsFar, plantsRound, plantModels): over all the
  //   ground in view down to a few pixels across, no longer gone past the cover's square; their cards fanned out and
  //   rounded so they read with volume from above; the visuals session's 3D plants by size on screen down to their card.
  //   At 2560x1440 (RTX 4090): about +0.01 ms close by (+0.27 ms with the 3D plants), +0.07 ms at 160 world units, up to
  //   +0.22 ms looking straight down from about 110 (+0.31 with the 3D plants); clearing them off the pads and what stands
  //   beyond the cover's square about +0.01 ms.
  void SetGroundDetail(bool on);
  // FSR 3 frame generation (World::frameGeneration): a picture made between each two frames and shown between
  // them, evenly apart, so twice the frames are shown, for a little more than half a frame's delay; the icons and
  // the interface stay sharp (taken from the frame after). Best where the game already runs at 60 or more. Needs
  // anti-aliasing off (gSceneSamples 1 before Open), as SetTemporalUpscale; with it on, or where the device
  // cannot, nothing changes. Set before or after Open (from the next frame). Off as at first. A player's option.
  void SetFrameGeneration(bool on);
  // [fgquery] whether frame generation makes a picture between the last frame drawn and the next (on and not refused:
  // "FSR 3 frame generation cannot be used" leaves it false), for the interface's counter of frames shown
  bool FrameGenerationOn() const;
  // Units seen behind trees, cliffs and buildings (World::hiddenOutlines, hidden_outlines.h): where a unit the player
  // may see - his own, an ally's, an enemy's in sight, never one in the fog of war - is hidden behind leaves, props, a
  // hill or a building, a faint thin outline in its strategic icon's colour shows where it is; it gives way to the
  // strategic icons from afar. ON at first (Chris, 2026-10-17: readability); the modern look's (the original look has
  // none). A player's option, set before or after Open. Cost at 1440p: docs/render-lighting.md, item 15.
  void SetHiddenOutlines(bool on);
  // [lightproto] Astra's lighting prototype on this picture's worlds (0 ours, 1 her cinematic, 2 that and her Seton's;
  // cinematic.h's LightPrototype): her sky from tables and her air, or ours. Her shaders and her Seton's map are not this:
  // render::SetLightPrototype(the same) before the picture is made and before the map is opened. Set before or after Open.
  void SetLightPrototype(int which);
  // [shipmotion] Ships with weight (World::shipMotion): they swing after the waves, lean in turns, answer guns and hits. In the
  // picture alone, with the ocean (SetRealOcean). On as at first. Set before or after Open, kept for the next map.
  void SetShipMotion(bool on);
  // [clearstream] The streams' clearer look (StreamWater::clear), where a map has streams. On as at first. Set before or after
  // Open; changed in a game, the streams' shaders are made anew in the next frame.
  void SetClearStreams(bool on);
  // [shipwaves] The waves and foam ships draw after them (Ripples::shipWaves), with the water's ripples. On as at first. Set
  // before or after Open.
  void SetShipWaves(bool on);
  // [newlooks] The looks of 2026-12-22, each a player's option. ON at first, all of them (Chris, 2026-12-22, of the page with
  // their pictures: "100% we using all of that"; of the bounce light's: "After fix is good"). value 0: off (as every game before),
  // 1: on; the clouds also 2: on, their step for modest cards (a coarser march). May be set at any time; one turned on in the
  // middle of a game makes its pipelines then, once; kShallowLight and kDeepSea are taken up by the next map begun. What each needs on besides (and all but the smoke's
  // and the slopes' cost next to nothing where that is off):
  enum class NewLook {
    kDeepClouds,     // the 3D clouds seen deeper (World::deepClouds): with the Atmosphere
    kEffectsLight,   // fires, shots and blasts light what stands round them (World::glowLight)
    kShallowLight,   // the light net on a shallow bed thrown by the waves (Water::bedLight): with the Weather effects' ocean
    kBounceSky,      // the bounce light takes in the sky's light, which it lacks today (World::bounceSky): with ray tracing
    kSlopeRelief,    // the ground's small shapes keep their form on steep slopes (World::slopeRelief)
    kDeepSea,        // the open sea's gusts, slicks and light through crests (Water::deepSea): with that ocean (Chris, 2026-12-23, of its film: "Yes, turn it on")
    kRoundSmoke,     // smoke cut off at its picture's sides fades toward a circle (World::cardRound): with SetSmokeEdgeFade
    kAeonBuild,      // the Aeon's build look: 0 our earlier remaster of it (the game's own is the effects' build look off), 1 pale blue, 2 gold (World::aeonBuild)
    kAeonDomes,      // the Aeon's domes with light flowing over them, rings where they are hit: with the Energy Shields
    kSeraBuild,      // the Seraphim's build look (World::seraBuild): 0 our earlier remaster of it, 1 drawn in light, then its plates. ON at first (Chris saw its film, 2026-12-24: "The build effect that one is really good")
    kCount
  };
  void SetNewLook(NewLook look, int value);
  // After Open (of any picture, the menu's too): whether this device has ray tracing (Direct3D 12 with DXR 1.1,
  // Vulkan with ray queries; never on the Mac), for greying SetRayTracing out where it would do nothing.
  bool RayTracingSupported() const;
  // [cardkind] After Open (of any picture, the menu's too): what the device this picture runs on is: 0 not known (no device yet; always on
  // the Mac), 1 a card of its own, 2 graphics built into the processor, 3 the processor itself (software).
  int CardKind() const;
  // [cardpick] After Open (of any picture, the menu's too): whether the player should be told once what draws the picture (gfx.h,
  // Device::CardConcern): 0 no, 1 the processor itself, 2 the graphics in the processor instead of the card `passed`, 3 an NVIDIA card
  // on the open driver.
  int CardConcern(std::string* taken, std::string* passed) const;
  // [gtx1080] After Open (of any picture, the menu's too): the settings this card is suggested for a first start, by ray
  // tracing, the memory the system grants the program (its budget now, no more than the card's own; [req102]) and the window's size: `preset` the interface's remastered looks' level
  // (remaster_preset: 0 Off, 1 Low, 2 Medium, 3 High, 4 Ultra), `textureLevel` the game's Texture Detail (texture_level: 0
  // High, 1 Medium, 2 Low; SetTextureDetail), `shadowQuality` the game's Shadow Fidelity (shadow_quality: 3 a sun's shadow
  // map of 4096, 2 of 2048, 1 of 1024), and the reason in words, for the log and a tooltip. The rule and the measures it
  // rests on: world_picture.cpp, SuggestedByMemory and SuggestedPreset. preset -1: no device yet (nothing suggested). By memory and ray tracing;
  // [speedtest] and, once the card's speed is known (StartSpeedTest, SetSpeedTest), by it: the preset goes down to the first
  // that takes the card 16.7 ms or little more at the window's size and the Render Scale set; Low where none does, and
  // `reason` says so. An estimate either way: a host should let the player's own choice stand over it. [req102] With texture
  // streaming on (`streamingSide`, else this picture's SetTextureStreaming or the environment as a world takes it) the need is
  // the one measured with streaming at 512. By memory: what a late game NEEDS without what is made ahead (a cache), against
  // the room (the system's budget for the program now, no more than the card's own, else the card's own) with a tenth of it
  // to spare. The budget moves with what other programs hold on the card; it is read again at most every 2 s.
  struct PresetSuggestion {
    int preset = -1, textureLevel = 0, shadowQuality = 3;
    std::string reason;
    bool pending = false;  // the speed test is under way: ask again
    float cardMs = -1;     // about how long the card will take for the world's picture with `preset`, milliseconds; below 0: not known
    float cardMsNow = -1;  // the same with the preset asked about (`presetNow`; below 0 with none: Custom)
  };
  // `streamingSide`: the player's texture streaming as SetTextureStreaming takes it (any side above 0: on, counted at 512's
  // measures; 0 off); -1: this picture's own.
  // [fsradvice] `asUpscale`, `asTemporal`: the answer for another Render Scale than the picture's own, nothing set by it (the first
  // start's box: what would FSR 3 allow?): the share as SetUpscale takes it, below 0 the picture's; FSR 3's own cost counted (1) or
  // not (0) whatever the anti-aliasing is now, below 0 as the picture has it. The time and the preset by speed go by them; the memory
  // does not (at 1440p and 4K FSR 3's own pictures take about what the smaller scene and the MSAA it replaces give back).
  PresetSuggestion SuggestedPreset(int presetNow = -1, int streamingSide = -1, float asUpscale = -1, int asTemporal = -1) const;
  PresetSuggestion SuggestedByMemory(int streamingSide = -1) const;  // (its first half: by memory and ray tracing alone)
  // [speedtest] (speed_test.h) The card's speed test: a fixed piece of work beside the frames of the next second or so, timed
  // by the card's own clock. A host starts it in its menu, with a picture open and shown, when no shader is being compiled;
  // it adds some 6 ms of the card's time to a frame while it runs (up to some 12 on a slow card; not counted in
  // LastStats().gpuMs). With or without a map open. Not in a game: StopSpeedTest before one starts (nothing when none runs).
  // SuggestedPreset's `pending` is false at the latest three and a half minutes after the start, whatever happens. Nothing
  // without a device.
  void StartSpeedTest();
  void StopSpeedTest();
  // Its result as a line a host keeps, for this card, driver and version of the test; "" while there is none. And one kept,
  // given back after Open: false where it is of another card, driver or version (the test is to be run again).
  std::string SpeedTestText() const;
  bool SetSpeedTest(const std::string& text);
  // [firststart] (the interface's request 58; Chris, 2026-11-20: a first start with an empty shader cache stands for a
  // minute and more while shaders are compiled inside the first frames) What the shader compiler has done in this program
  // and whether it is at work NOW: `compiled` shaders compiled so far, `fromCache` read back from the cache instead,
  // `compiling` how many compiles run at this moment. Static, cheap, from any thread, with or without a picture open:
  // for a host's watch that must tell a frame held by a first start's compiling (the numbers move, or `compiling` is
  // not nought) from a program that hangs. It says nothing of how much is still to come: that needs the list of what a
  // game needs, which comes with the shaders shipped compiled (docs/render-answers.md, the answer to that request).
  static void ShaderWork(int* compiled, int* fromCache, int* compiling);
  // [firststart] A folder of compiled shaders shipped with the build (gfx_vulkan_dxc.h, SetShippedShaderCache): read
  // before the player's own cache, never written. For the whole program; before the first Open. "": none.
  static void SetShippedShaderCache(const std::string& folder);
  // [vram] (the interface's request 57: the Options' "graphics memory" strip; Chris, 2026-11-14) An estimate of the card's
  // memory a set of settings takes, by part, without a picture or a map, and the card's own figures now.
  // CardMemoryChoice: plain values a caller fills (the defaults: the case measured, Chris's full looks at 2560x1440 without
  // ray tracing). The renderer's own rules hold as they do in a game: with more than one sample (MSAA) FSR 3 is not drawn (FSR 1
  // at the share in its place) and there is no frame generation (SetTemporalUpscale, SetFrameGeneration); the interface's
  // LookSettings::SceneSamples already gives 1 under either.
  struct CardMemoryChoice {
    int width = 2560, height = 1440;  // the picture's (the window's) pixels
    float upscale = 1.0f;             // SetUpscale's share (1: none; FSR 1, or FSR 3's with temporalUpscale)
    bool temporalUpscale = false;     // FSR 3 (SetTemporalUpscale)
    bool frameGeneration = false;     // SetFrameGeneration
    int samples = 4;                  // the scene's samples a pixel (anti-aliasing: 1, 2, 4; 8 the viewer's too)
    int textureDetail = 0;            // the game's Texture Detail: 0 High, 1 Medium, 2 Low (SetTextureDetail)
    bool rayTracing = false;          // SetRayTracing (where RayTracingSupported)
    int shadowSize = 4096;            // the game's Shadow Fidelity: the sun's shadow map 4096 High, 2048 Medium, 1024 Low; 0 Off
    bool softShadows = true;          // SetSoftShadows
    bool atmosphere = true;           // SetAtmosphere (light in the air, the volumetric clouds, the sky from tables, ...)
    bool groundDetail = true;         // SetGroundDetail
    bool weatherEffects = true;       // SetWeatherEffects (the real ocean and the surf with them)
    int realOcean = -1;               // [oceanown] SetRealOcean: -1 never set (with weatherEffects), 0 off, 1 on
    // [newlooks] SetNewLook's values: kDeepClouds (0 off, 1 on, 2 the cheaper step; counted with the atmosphere only), kEffectsLight
    int deepClouds = 1;
    bool effectsLight = true;
    bool surround = true;             // the land outside the map (the map's edge "beyond", World::mapSurround; a map with one)
    // [vram101] (the interface's request 101) texture streaming, as SetTextureStreaming: the side its small copies are made at;
    // 0 or less: off (SetTextureStreaming's -1, "as the environment says", is NOT read here: pass the player's value; the
    // game's default is on at 512). It shrinks the "textures" part (the units' textures, the only ones streamed),
    // "made_ahead" and, [meshstream], "world" (the units' finest models); the other parts stay. Measured at 512 (2026-12-24); another side gives 512's figures, still measured,
    // with what streaming saves at 512 added to marginMB.
    int textureStreaming = 0;
    // What a game will want later made ahead (World::readAhead). NOT a player's choice: always on in a game (the viewer's
    // --no-read-ahead alone switches it off); here so that the estimate can be held against such runs.
    bool readAhead = true;
    // The game's size, one named choice. Only Large is measured: eight armies on a 1024 map (20 km, SETONS_R) late in the
    // game (beat 9000, 15 minutes). Small and Medium give the parts that grow with the game measured = false.
    enum class GameSize { Small, Medium, Large };
    GameSize gameSize = GameSize::Large;
  };
  // One part of the estimate. `id`: stable (parts are added, an id is never renamed; a host shows an id it does not know by
  // its `name`); `name`: plain words for the player; both live as long as the program. `megabytes` 0 with measured true: the
  // part is off (nothing); 0 with measured false: NOT COUNTED YET (never "free").
  struct CardMemoryPart {
    const char* id = "";
    const char* name = "";
    double megabytes = 0;
    bool measured = false;
  };
  // `totalMB` the parts' sum; `marginMB` how far the card's real figure may lie from it either way: 10 % of the sum where
  // every part is measured, more where one is not (world_picture.cpp, EstimateCardMemory: how much and why).
  struct CardMemoryEstimate {
    std::vector<CardMemoryPart> parts;
    double totalMB = 0, marginMB = 0;
  };
  // Pure arithmetic from the measures of 2026-11-14 (textures, what is made ahead, the units and texture streaming: 2026-12-24) (world_picture.cpp says which run each number rests on): no device, no
  // file, any thread, any time (before Open too); about a microsecond. The parts in a fixed order (not by size).
  // "made_ahead" is what a game makes ahead of its use (the kinds the armies may build) as long as the card has room: it is
  // given as it came on a card of 8 GB; it is less on a smaller card and more on a larger one by itself (High
  // without streaming is past such a card even without it), so a warning that the card is too small may leave it out.
  static CardMemoryEstimate EstimateCardMemory(const CardMemoryChoice& choice);
  // After Open (of any picture, the menu's too): the card's memory now, megabytes. `totalMB` the card's own (Device::
  // CardMemory; SetCardImitation's where set); `budgetMB` what the system lets this program use now before it moves some of
  // it out to the computer's memory; `usedMB` what this program uses now (Device::MemoryBudget; where the card does not say
  // the budget, budgetMB 0 and usedMB Device::MemoryInUse). All 0 without a device. On the picture's own thread.
  struct CardMemoryNow {
    double totalMB = 0, budgetMB = 0, usedMB = 0;
  };
  CardMemoryNow CardMemory() const;
  // [vram] The card's own memory, megabytes, WITHOUT a picture or a device (gfx::Device::AdapterMemory): the adapter this
  // program's Direct3D 12 device would be made on, asked of the system alone; any thread, any time, a few milliseconds.
  // For the Options' memory strip where no picture exists yet (the menu with its background off). 0 where it cannot
  // be told this way (not Windows): use CardMemory().totalMB once a picture is open. No imitation (SetCardImitation)
  // is counted in: this is the card itself.
  // ([cardlist] SetWantedCard's card, where one is asked for and can be used.)
  static double AdapterMemoryMB();
  // [cardlist] (Chris, 2026-12-24: "Is there a way to force main gpu so that players don't run into the same issue or have a option?")
  // The graphics cards to choose from, for Direct3D 12 or for Vulkan, WITHOUT a picture or a device (gfx::Device::Cards): any thread. The
  // first call for a backend takes some tenths of a second (the drivers are loaded), so ask it early on a thread of its own; the answer
  // is kept for the run.
  struct CardChoice {
    std::string key;         // what to keep in the player's settings and give to SetWantedCard ("10de:2684 NVIDIA GeForce RTX 4090")
    std::string name;        // for the menu
    std::string driver;      // (Vulkan: its driver's name and version, which tells two entries of one card apart; else empty)
    int kind = 0;            // 0 not known, 1 a card of its own, 2 graphics built into the processor, 3 the processor itself (software; far too slow to play on)
    bool usable = false;
    std::string why;         // where not usable
    bool automatic = false;  // the one taken without a wish
  };
  static std::vector<CardChoice> Cards(bool vulkan);
  // The card for every device made from now on, by its `key`; empty (as at first): chosen automatically. For the whole program: set it
  // once at its start, before the first picture is opened, and leave it: a player's change counts from the next start (set while a
  // picture is open it would take hold when a lost device is made again). A key of the other backend's list is good too (the numbers are
  // the same; of two equal cards it may be the other one). A card that is gone, unusable or gives no device: chosen automatically, with a
  // line in the log. After a driver's reset the card asked for is waited for up to seven seconds before another is taken.
  static void SetWantedCard(const std::string& key);
  // The texture detail setting (TextureCache::detail): 0 all sizes (as at first), 1 the largest left out
  // (half width and height, a quarter of the memory), 2 the two largest. Before Open: it applies to what
  // the next Open loads. The sun's shadows' detail is the world's `shadowSize` (world()->shadowSize).
  void SetTextureDetail(int drop);
  // [streamon] The player's texture streaming option: 0 off, a side (512: a unit's texture larger than that starts at the
  // size that is not, its full size made once it is drawn large: TextureCache::streaming; at least 64), -1 none given
  // (MOHO64_TEXTURE_STREAMING, else off: the game sets it, on by default since 2026-12-18). Before Open: it applies to
  // what the next Open (or map opened behind) loads.
  void SetTextureStreaming(int side);
  // The thin bar of a unit's work (a build, an upgrade, a commander's enhancement: how far it is)
  // under where its life bar is, and the game's pause mark over a unit the player has paused. For
  // the units of the army the picture is for (SetFocusArmy; every army's when it is for none).
  // On at first, and not switched by SetLifeBars.
  void SetWorkBars(bool on);
  // A day that passes and weather that changes, both by the game's own clock (the `tick` given to
  // Draw), so that every player of a game sees the same and a paused game's day stands still.
  // `startHour`: the hour the game starts at, 0..24 (6 sunrise, 12 noon, 18 sunset); negative, as
  // at first: the map's own fixed light, no weather. `dayLengthSeconds`: how long a whole day
  // takes in game time; 0: the hour stands still. `weather`: it changes by itself in spells of a
  // few minutes (clear, cloudy, rain, storm, fog, snow), drawn from the game's seed; false: fair.
  // It is only seen; it does nothing to the game.
  void SetDayAndWeather(float startHour, float dayLengthSeconds, bool weather);
  // [seasons] The season the map is drawn in (season.h; seasons.h says what each changes): Summer as at first;
  // Autumn: where the map's remastered ground lists an autumn look (SETONS_R), its ground's materials, its ground
  // cover and its props in their autumn art, leaves drifting off the autumn trees in the wind, and with
  // SetDayAndWeather's changing weather more overcast, showers and morning fog. Taken in by Open: a change shows from
  // the next map opened. The picture's alone (the simulation keeps the map's blueprints): every player may pick his own.
  // A player's option.
  void SetSeason(Season season);
  // [lift] Our changes of a map, where it has them (World::mapOverlay: raised ground, its ground's values, its planet's light):
  // on at first; off, the map is drawn as its file has it. Taken in by Open and BeginMap. The picture's alone: what this class
  // is given and answers is always the simulation's world, with them as without. A player's option.
  void SetMapOverlay(bool on);
  // [planetair] A planet's own weather, where a map's overlay gives it some (ash, crystal dust, an aurora by night): on at
  // first; false: none of it. At any time.
  void SetPlanetWeather(bool on);
  // [freeclock] A host without a simulation (the map tool): the moment shown is the `tick` given and not held to the beats
  // known, so that water, wind and weather go on. Off at first.
  void SetFreeClock(bool on);
  // [surroundcam] A host whose camera may stand over the map's surround (the map tool, which places it on the surround's
  // ground there with SurroundGround): such a camera is not raised a second time by the lifted world ([lift]), whose raise
  // of the map's edge the surround's ground already holds. Off at first, so the game's camera is drawn as before.
  void SetCameraOverSurround(bool on);
  // [surroundcam] The height of the ground drawn past the map's edge at a place (world units; the water's surface where
  // that is higher). False inside the map, and where the surround is not drawn, not read in yet or does not reach.
  bool SurroundGround(float x, float z, float* y) const;
  // [deathtest] Called in every frame of the world's (a photo's too) once it has begun, with the moment shown in seconds: the map tool
  // plays a unit's death there. None: an empty one.
  void SetPlay(std::function<void(World& world, double seconds)> play);
  // Buildings shown as ghosts while their site is chosen: green where the site is free, red where not.
  struct BuildPreview {
    std::string blueprint;  // the unit's blueprint id ("ueb0101")
    float position[3] = {0, 0, 0};
    float heading = 0;      // radians about the upright axis
    bool free = true;
    bool placing = false;   // [ghost] the one under the cursor being placed (drawn brighter than the sites ordered)
    // [formlook] A unit's place in the formation an order is held with, no building: its model pale and see-through, and from far
    // up its strategic icon there, half see-through, in its own icon's colour. `unit`: whose place it is (its id; for the colour).
    bool formation = false;
    uint32_t unit = 0xffffffffu;
  };
  void SetBuildPreviews(const std::vector<BuildPreview>& previews);
  // Pictures laid on the ground (the game's UserDecal: the ring of a weapon's splash while the player
  // aims, a nuke's inner and outer rings): a texture of the game's files ("/textures/ui/common/game/
  // AreaTargetDecal/weapon_icon_small.dds"), its middle on the map and its size across in world units.
  // Square to the map, north up, in their own colours, under the units. The list stands until the next call.
  struct UserDecal {
    std::string texture;
    float x = 0, z = 0;
    float sizeX = 1, sizeZ = 1;
  };
  void SetUserDecals(const std::vector<UserDecal>& decals);
  // The strategic icons' colours by army (from 0, as the armies' own colours are), 0xAARRGGBB, in place of
  // the armies' own: the game's "team colour" button (TeamColorMode). Only the icons change (the minimap's
  // too); the models keep their army's colour; a blip never seen has SetUnidentifiedColor's. Empty: the armies' own.
  void SetIconColors(const std::vector<uint32_t>& argbByArmy);
  // The symbol's colour of a unit known by radar or sonar alone and never seen, 0xAARRGGBB (GameColors.lua's
  // UnidentifiedColor), in the world and on the minimap. FF808080 until it is called. Any time; from the next frame.
  void SetUnidentifiedColor(uint32_t argb);
  // The armies' colours as the player sees them (by army from 0, 0xAARRGGBB), in place of the game's own: the
  // interface's "Colour Vision" (colours for colour-blind players). Everything the picture colours by army takes them:
  // the models' team colour, their lamps and glow, their death debris, the minimap's units. The simulation and the
  // recordings keep the game's own. Empty: the game's own again. Any time; from the next frame.
  void SetArmyColors(const std::vector<uint32_t>& argbByArmy);
  // The part of the map that can be played now (the campaign's: ScenarioFramework.SetPlayableArea, the
  // user side's SyncPlayableRect), in world units, x0 < x1 and z0 < z1; the whole map at first, and
  // again when x1 <= x0. Outside it nothing of the game is shown: no unit, no strategic icon, no bar,
  // and UnitAt / UnitsIn do not find them there. The picture there is black, as the original's (its
  // boundary pass blackens everything that lies there: ground, water, units); in the modern look with
  // the world beyond the map's edge (World::worldBeyond, the "no machinery" choice) it is dimmed instead,
  // behind a thin dark line along the edge. The minimap shows this part alone (see DrawMinimap).
  void SetPlayableRect(float x0, float z0, float x1, float z1);
  // The cinematics' and the score screen's switches (gamemain.lua, NIS mode), each on at first:
  // the strategic icons (UI_NisRenderIcons; the minimap keeps its own), the selection's and the
  // mouse's brackets (ren_SelectBoxes), and the world itself (ren_Oblivion: off = Draw and
  // DrawToWindow show black under the interface; the game goes on underneath). [heldworld] (the interface's request 45
  // R2) Off, nothing of the world is made ready to draw (15-30 ms a frame on a 4v4 before): of what the game says
  // meanwhile only what lasts is kept (scenery knocked down, ground laid flat, the effects that hang on something or lie
  // on the ground: Effects::QueueHeld); effects and hits of the moment are let go.
  void SetStrategicIcons(bool on);
  void SetSelectionMarks(bool on);
  void SetWorldShown(bool on);
  // Lines between places of the world and rings lying on the ground (the lines of a unit's orders,
  // ranges). Colours are 0xAARRGGBB; lines are hidden by what is in front of them. A line's width
  // is in pixels on the screen, the same from near and from far (1: a hairline, as before).
  struct Line {
    float a[3], b[3];
    uint32_t color;
    float width = 1;
  };
  struct Ring {
    float centre[3];
    float radius;
    uint32_t color;
  };
  void SetShapes(const std::vector<Line>& lines, const std::vector<Ring>& rings);
  // The order lines while Shift is held, as the original draws them (order_lines.h; the interface works out the
  // legs between the orders' places, their units, states and colours, from the game's commandgraphparams.lua):
  // each leg a flat textured ribbon on a curve, as wide as its units say and a few pixels more, seen through
  // hills and units, the first leg given keeping a pixel where legs cross; each mark a waypoint's icon on the
  // ground. `textures`: their paths, the legs' and marks' `texture` an index into it (-1: none). Stays as set until
  // set again (empty when Shift is let go). The original's console variables: OrderLineSettings.
  struct OrderLeg {
    float a[3], b[3];      // its two places, on the ground
    float ta[3], tb[3];    // the curve's directions there, unit length (zero: straight)
    float baseWidth = 1;   // world units: min(sqrt(units on it), 10)
    uint32_t color = 0xffffffff;  // 0xAARRGGBB
    int texture = -1;
    float uvAspect = 1, animRate = 0;  // the texture along it: U per width of length; U moved each game tick
  };
  struct OrderMark {
    float position[3];
    int texture = -1;      // -1: a solid square
    uint32_t color = 0xffffffff;
    float size = 1;        // world units: the node's size times its waypoint scale
  };
  void SetOrderLines(const std::vector<std::string>& textures, const std::vector<OrderLeg>& legs, const std::vector<OrderMark>& marks);
  // ui_WaypointLineScale, ui_CurveSmoothness, ui_CurveSegments, ui_MinWaypointSize, ui_MaxWaypointSize (the game's
  // Lua: 1, 35, 32, 7, 100, as at first).
  void SetOrderLineSettings(float lineScale, float curveSmoothness, int curveSegments, float markMinPixels, float markMaxPixels);
  // Range rings as the original draws them: all the rings of a group show as ONE outline round
  // the ground they cover together (a ring inside what the others cover does not show); an inner
  // radius cuts a hole with an outline of its own. On the ground, under what stands on it, and on
  // the water's surface. A group is one of the game's range filters in one of its colours.
  struct RangeRing {
    float centre[3];
    float radius;
    float innerRadius;  // 0: none
  };
  struct RangeGroup {
    uint32_t color = 0xffffffffu;  // 0xAARRGGBB; the first byte is not used (give the glow below)
    int glow = 0;                  // 0 (none) .. 255: brighter than the screen can show, so it glows
    // The line's thickness in world units at the nearest and at the farthest zoom (the script's
    // Outer and Inner pairs): of the outline round the group, and of the holes' outlines.
    float outerNear = 0.04f, outerFar = 4.0f;
    float innerNear = 0.04f, innerFar = 4.0f;
    // [range fill] The original's range_Fill (off at first): the inside of the group's lines filled white at an alpha
    // of 0.125, as its frame.fx RangeFill does (ranges.h).
    bool fill = false;
    std::vector<RangeRing> rings;
  };
  // `zoomNear`, `zoomFar`: the camera's distances that count as the nearest and the farthest zoom
  // (the thickness goes evenly between them and stays at its end values beyond).
  void SetRanges(const std::vector<RangeGroup>& groups, float zoomNear = 10, float zoomFar = 1000);
  // The meshes the game's script places in the world (its WorldMesh, and the mark where an order
  // lands): the whole list each time it changes; it is drawn until the next call. By the shader's
  // name: "CommandFeedback", "CommandFeedback2", "RallyPoint" (unlit, over everything, larger
  // from afar, shrinking or growing over their lifetime, the feedback ones fading) and "FakeRings"
  // (unlit, hidden by what is in front, showing as much as its fraction-complete number says) are
  // drawn as the original's techniques of those names; anything else as an ordinary lit model in
  // `color`.
  struct WorldMesh {
    std::string mesh, texture, shader;  // MeshName, TextureName, ShaderName
    float uniformScale = 1;
    float position[3] = {0, 0, 0};
    float orientation[4] = {0, 0, 0, 1};  // a quaternion x, y, z, w
    float scale[3] = {1, 1, 1};
    uint32_t color = 0xffffffffu;  // 0xAARRGGBB
    bool hidden = false;
    float lifetime = 0;            // SetLifetimeParameter's seconds (0: not set) ...
    float age = 0;                 // ... and how many of them have passed since it was set
    float fractionComplete = 1;    // SetFractionCompleteParameter
    // [pings] The mesh description's LODCutoff (the original's default when it gives none, worldmesh.lua's
    // DEFAULTCUTOFF): beyond it the original does not draw the mesh; only the minimap's stamps go by it here
    // (SetMinimapMeshes).
    float lodCutoff = 1000;
  };
  void SetWorldMeshes(const std::vector<WorldMesh>& meshes);
  // What the map lies in (the game's MapBorderAdd): the mesh blueprints to draw around the map, as
  // the original places them; empty: nothing. In the main picture only.
  void SetBorders(const std::vector<std::string>& meshBlueprints);

  // --- the minimap: the whole map from straight above with every unit's strategic icon ---
  // `width` x `height` pixels as Draw gives them. The map's whole height fills the picture's height;
  // give a width in the map's proportion (MapSize) and the map fills it exactly. With a playable
  // part set (SetPlayableRect) the same for that part: its height fills the picture's, give a width
  // in its proportion. The ground is drawn
  // by the graphics card once per size and kept; the icons are laid on it on the processor at
  // every call, from the units of the last Draw (selected ones in their selected form).
  // [minimap deposits] `resourceIcons`: the minimap view's switch for the deposits' icons (its EnableResourceRendering:
  // FAF's minimap.lua turns it off unless the profile has MiniMap_resource_icons). On, they are laid at every call on
  // the copy handed out, under the units' icons, as the original's RenderResources draws them (16 pixels across at
  // ui_StrategicIconScale 1: icons.playerScale); the kept ground never has them. True unless given: the deposits' icons
  // show as they did before this switch (the viewer's --picture).
  // [minimapframe] May come between LifeBarAnchors and the Draw after it (the interface's order): when the ground is drawn
  // anew, the frame LifeBarAnchors began is ended unseen and that Draw prepares its own (the anchors given stay right).
  const std::vector<uint32_t>& DrawMinimap(int width, int height, bool resourceIcons = true);
  // [iconrules] The range rings (SetRanges) on the minimap too, under its fog, its deposits and its icons, as the original draws them
  // (0x7d1a2c, while FAF's ren_MinimapRanges is on, as it is at first).
  bool minimapRanges = true;
  // [spikes] (measurements only: the viewer's --minimap-test) the minimap's ground drawn anew the old way, into the window
  // resized to the minimap's size and back, instead of into the device's picture of its own (SetPhotoWindow). Off.
  bool minimapByResize = false;
  // [weather] (measurements only: the viewer's --minimap-test ...,wait) the ground drawn anew read back at once, waiting for the
  // card, as before, instead of later (Device::CaptureLater). Off.
  bool minimapWaits = false;
  // [pings] The meshes on the minimap, FAF's minimap option "Disable meshes" (Prefs disableMinimapMesh; its scripts
  // set cam_DefaultMiniLOD to 0 for it, 1.8 without it: hand `on` = that value is not 0). Off, as FAF has it until the
  // player unticks the option: no meshes. On: what the original then draws of the meshes by their technique's
  // "CartographicFeedback" (the CommandFeedback family, RallyPoint, FakeRings: pings, the interface's WorldMeshes of
  // those shaders) is stamped under the icons: opaque, in its albedo's colour, where its level of detail reaches the
  // minimap's (placed.h, MinimapStamps). The units' and the props' own minimap looks are not drawn yet.
  void SetMinimapMeshes(bool on);
  // Where a place of the world is on the minimap last drawn, and the place on the ground under a
  // point of it.
  bool MinimapProject(Vec3 world, float* x, float* y) const;
  bool MinimapGroundAt(float x, float y, Vec3* hit) const;
  // The map's size in world units.
  void MapSize(float* width, float* height) const;

  // For the picture last drawn; x and y in its pixels.
  // Where a place in the world is on the picture. False when it is behind the camera.
  bool Project(Vec3 world, float* x, float* y) const;
  // The place on the ground (or the water's surface) under a point of the picture.
  bool GroundAt(float x, float y, Vec3* hit) const;
  // Where a unit will be drawn by the Draw, DrawToWindow or LifeBarAnchors given the same `tick`: its
  // place (world units) and its turn as a quaternion x, y, z, w (y up; turned by it, the unit's +z is
  // where it faces), blended between the beats as the picture blends them, not the beat's own. For a
  // camera that follows a unit (a cinematic's TrackEntities, NoseCam): ask first, then draw with the
  // camera made from it. False when there is no such unit at that moment (gone, or not yet there).
  // It does not say whether the army the picture is for sees the unit.
  bool UnitTransform(uint32_t id, double tick, float position[3], float orientation[4]) const;
  // The entity id of the unit under a point of the picture; 0xffffffff: none.
  uint32_t UnitAt(float x, float y) const;
  // The units whose middle lies in a rectangle of the picture.
  void UnitsIn(float x0, float y0, float x1, float y1, std::vector<uint32_t>* out) const;
  // [pick] (ui request 43) Every unit under a point of the picture as the original's pick finds them: its selection box (the
  // model's box, the top share its blueprint's SelectionMeshUseTopAmount picks, scaled by SelectionMeshScaleX / Z) shown within
  // `tolerance` pixels (ui_SelectTolerance), or far off its icon's middle within that and 10 pixels; nearest the point on the
  // picture first. Units whose whole mesh is hidden are left out. (UnitAt is its first within 10 pixels.)
  void UnitsAt(float x, float y, float tolerance, std::vector<uint32_t>* out) const;

  // The height of what one stands on at a place of the map (ground or water surface).
  float GroundHeight(float x, float z) const;

  // --- [views] several views in one picture (the interface's request 35; views.h) ---
  // A split screen (the original's, FAF's worldview viewRight: both halves full views) and a picture-in-picture follow
  // camera, drawn by this one picture: its effects, particles, weather and lights move on once a frame, and each view has
  // the models it sees, its own shadow cascades, ground, and the interface's marks in it (strategic icons, life bars,
  // brackets, order lines, hidden outlines, the fog of war as the focus army sees it, as set for the picture). The
  // interface is laid over all the views after (SetInterfaceLayer: the whole window). Draw and DrawToWindow draw them.
  //   Main:  the first view (view 0), as every frame is drawn without views: the temporal upscaler's and frame
  //          generation's history, light in the air, volumetric clouds. Its camera is the one Draw / DrawToWindow are
  //          given (its `camera` here is not used).
  //   Split: a full view with all of that, its own history (temporal upscaler, motion, light in the air, volumetric
  //          clouds, the bounce light's probes) and pictures at its size. While a Split view is set, frame generation is
  //          off (a picture made between two frames would smear across the line between the views; it comes back when
  //          the split screen goes); with Main and Inset views alone it stays on: an inset is laid into the window with the
  //          interface, after the picture frame generation makes the in-between from (so an inset never smears).
  //   Inset: the follow camera, drawn as the minimap's ground and photos are (World::sidePicture): no temporal history, no
  //          light in the air, no volumetric clouds, the models' detail at `detail` of the main view's, every `every`th
  //          frame (1: every frame), its last picture laid in between.
  // In a view besides the first nothing of the world moves on a second time: what is worked out round the camera once a
  // frame (the deep tracks' field, the ripples' and the ocean's foam fields, the plants pressed and burnt, the build
  // sparks, the hot wrecks' smoke) follows view 0's camera and is drawn in the others where it reaches (World::extraView).
  struct ViewRect {
    int x = 0, y = 0, width = 0, height = 0;  // in the window's pixels, (0, 0) its top left
  };
  enum class ViewKind { Main, Split, Inset };
  struct PictureView {
    ViewRect rect;
    Camera camera;
    ViewKind kind = ViewKind::Main;
    int every = 2;       // Inset: drawn every that many frames
    float detail = 0.5f; // Inset: the models' and their shadows' detail, a share of the main view's
    int window = 0;      // [head2] 0: the first window; 1: the second (UseSecondWindow; `rect` in its pixels). View 0: 0.
  };
  // The views, from the next frame on, view 0 first (the main one; its kind is taken as Main), the rest drawn over it in
  // their order (an inset after the views it lies over). A host whose cameras move gives them every frame (a copy of the
  // list, cheap). Empty, or one view filling the window: one view, as at first (the picture exactly as without views). A
  // view's history is kept by its place in the list while its kind stays; its pictures are let go of when it goes.
  void SetViews(const std::vector<PictureView>& views);
  int ViewCount() const;  // (1 without views)
  // The view at a point of the window (the last drawn over it first: an inset before what it lies over); -1: none.
  int ViewAt(float x, float y) const;
  // A view's place and camera as last drawn (view 0's: the camera last given to Draw / DrawToWindow).
  ViewRect ViewPlace(int view) const;
  Camera ViewCamera(int view) const;
  // The picking calls for a view, x and y in that view's own pixels (0, 0 its top left; a window point less the view's
  // place), by its frame last drawn. View 0's are Project, GroundAt, UnitAt and UnitsIn themselves (which answer for view 0
  // in its own pixels: the window's while it fills the window, as at first). The units found are those the picture lists
  // for every view (what the focus army knows), wherever the view looks.
  bool ViewProject(int view, Vec3 world, float* x, float* y) const;
  bool ViewGroundAt(int view, float x, float y, Vec3* hit) const;
  uint32_t ViewUnitAt(int view, float x, float y) const;
  void ViewUnitsIn(int view, float x0, float y0, float x1, float y1, std::vector<uint32_t>* out) const;
  // (ViewLifeBarAnchors: below, with LifeBarAnchors)

  // --- the cinematic camera (cinecam.h), for watching replays and taking pictures ---
  // Draw and DrawToWindow take its camera as any other (CineCamera::View, Camera::cinematic set): the world is then
  // drawn as seen from within it (the sun's shadows along the view out to the distance, the grass ahead of the eye).
  // The strategic symbols and the deposits' icons are left out for it (far off toward the horizon every unit would
  // stand there as one); the rest of the interface in the world is the host's to say as for the game's camera, and a
  // cinematic view wants none of it: SetSelectionMarks(false), SetLifeBars(false), SetWorkBars(false), no shapes.
  // The height one stands on anywhere, in the map and beyond its edge (where the ground goes on mirrored, World::
  // worldBeyond): for CineCamera::Update and View. Valid while this picture is.
  GroundFn CineGround() const;
  // The lens's depth of field (Lens: off at first; on, the aperture, the focus or auto-focus, how fast it follows),
  // from the next frame; it stays as set. A cinematic camera's, but it works with any.
  void SetLens(const Lens& lens);
  // A cut (CineCamera::TakeCut, after a Jump or a path begun without easing in): the next frame keeps nothing of
  // the frames before (the temporal upscaler's, frame generation's), and the lens focuses at once.
  void CameraCut();
  // A photo: the world as `camera` sees it at `tick` (as Draw), `width` x `height` pixels, which may be larger than
  // the window (up to 16384 a side, and as the card's memory allows: larger asks are made smaller in proportion and
  // `*madeWidth` x `*madeHeight` say what came), without anything of the interface (no icons, bars, marks, order
  // lines, shapes, ghosts, rings or the script's meshes), drawn `supersample` times larger again and made smaller
  // for smooth edges (0: as the memory allows, at most 2), with the lens as set. `settleFrames` frames are drawn
  // first at that size and moment, for what settles over frames (the volumetric clouds, the light in the air).
  // Pixels as Draw gives them (0xAARRGGBB, rows from the top). Between frames (not between LifeBarAnchors and the
  // Draw after it). The next Draw or DrawToWindow goes back to the window's size; it costs some frames' time.
  // (photofix2) Drawn larger than the window, its rain, snow, splashes, tracers and ambient occlusion are measured in the
  // window's pixels (as StartPhoto's), so it shows them as the window does; the lens's working pictures at its size are
  // let go of after it.
  bool TakePhoto(const Camera& camera, int width, int height, double tick, std::vector<uint32_t>* pixels, int* madeWidth, int* madeHeight,
                 int supersample = 0, int settleFrames = 8);
  // The size a photo asked for comes out at, and how many times larger again it is drawn (TakePhoto's rule; the
  // scene's samples a pixel, gSceneSamples, count: they take memory). For a host that draws photos itself.
  static void PhotoSize(int* width, int* height, int* supersample);

  // --- (photomode) the photo mode (the screen is the interface's: docs/render-answers.md "To ui: a photo mode") ---
  // The free camera is CineCamera::Fly (cinecam.h); the lens is SetLens.
  // A moment of the picture's own: the picture alone shows `hour` (0..24) and the kind of weather `weather` (a number of
  // WeatherKinds) at `strength` (0..1: how hard it rains or snows and how thick its fog is; the clouds are the kind's own;
  // the ground wet or snowed on to match), eased over about a second from what is shown, so that the volumetric clouds
  // and the light settle; the game's own clock and weather go on underneath. With the map's own fixed light (no time of
  // day) the moment is shown anyway: it switches the day on for the picture. The modern look's (the original look has
  // no hours and no weather). Stays until set again or cleared; a photo taken meanwhile shows it settled.
  // ([planetair] `wet`: how wet the ground is, 0..1; under 0: as that weather has it.)
  void SetPhotoMoment(float hour, int weather, float strength, float wet = -1);
  // The game's own hour and weather in the picture again, at once (the light in the air and the volumetric clouds then
  // settle over a few frames, as they do whenever the weather changes).
  void ClearPhotoMoment();
  // The moment set; with none, the forced weather ([forceweather]) or the game's own as last drawn: its hour (-1: the map's own fixed light), the kind of
  // weather nearest to what it is now and that kind's strength.
  void GetPhotoMoment(float* hour, int* weather, float* strength) const;
  // [forceweather] (ui request 105; Chris's big test, 2026-12-29: "weather commands so I can force weather") The picture's
  // weather alone is the kind `weather` (a number of WeatherKinds) at `strength` (0..1, as a photo's moment has it), the
  // hour goes on by the game's clock; -1: the game's own again. Eased from what is shown: clouds first, then what falls
  // (10 seconds in all), the ground wet after some 15 and white or bare after some 35; back likewise. The photo mode's
  // moment lies over it, and with it cleared this weather shows again. The picture's alone (nothing of it in the
  // simulation or a replay); kept through a lost device and a world made anew. Shown only with an hour and in the modern
  // look: with the map's own fixed light (GetPhotoMoment's hour -1) there is no weather to show, and it waits.
  void SetForcedWeather(int weather, float strength = 1);
  int ForcedWeather() const;  // the kind asked for; -1: none
  // None, at once: for a match's start (SetForcedWeather(-1) would ease into the new match from the last one's weather).
  void ClearForcedWeather();
  using WeatherNames = std::vector<std::string>;
  // The kinds of weather by their number: clear, fair, cloudy, overcast, rain, storm, fog, snow.
  static WeatherNames WeatherKinds();
  // What is under a pixel of the picture last drawn (x, y in its pixels): its distance from the eye along the line of
  // sight, as the lens measures its focus (Lens::focus: picture.SetLens with it focuses there), the water's surface where
  // the line of sight meets it first; 0 for the sky (Lens::focus 0 is auto-focus: for the far distance give a large one),
  // and while a photo is being made. The scene's depth there read back: a small frame of its own between frames (0.2 to
  // 3 ms measured; the first call some 60 ms more, its shader made).
  float FocusAt(float x, float y);
  // A photo made over the next frames: as StartPhoto's camera sees it at `tick`, `width` x `height` pixels (at most
  // 16384 a side, made smaller in proportion), drawn `supersample` times larger again and made smaller for smooth edges
  // (0: twice where that fits the card's memory, else not; 1..4 as asked), with the lens and the moment as set, nothing
  // of the interface in it. Each Draw or DrawToWindow after it draws one frame of the photo (its settling frames first,
  // as TakePhoto's) and then shows the world as it was when the photo began (the interface's layer over it as given), so
  // the window goes on being drawn, its camera held; then the photo is put together on a thread of its own, while the
  // window is drawn as ever. Every frame of a photo shows the game's moment its first showed, also while the game goes on
  // (multiplayer). Where one picture that large does not fit the card's memory, it is drawn in tiles (photo.h): the
  // memory the card has free for this program when it begins (photofix2: three quarters of it less half a gigabyte, at
  // most what keeps the scene's largest picture under 2 GiB; TakePhoto's rule, 2.5 GB, where the card does not say), so
  // a busy card takes tiles and a free one one picture (whether `supersample` 0 draws it twice as large still goes by
  // TakePhoto's rule, as before). With the lens on, its working pictures at the photo's size are let go of when the
  // photo is done. False when a photo is being made already, or there is no world.
  // [photosettle] `settleFrames`: the frames drawn at the photo's size before the one kept (8 as before; 0 to 64).
  // While they are drawn the window's picture stands. Where the window's frames have kept the photo's light and eye
  // (the photo key in a running game: the same moment, the camera the window shows) 2 gave the same photo as 24 to
  // within 2 of 255 in every pixel (measured 2026-11-14 at 1920x1080, a view down on a base and a low view with sky
  // and clouds, the window with and without FSR 3); with the bounce light on, a photo whose light or eye is not the
  // window's still takes three times as many for its first picture.
  bool StartPhoto(const Camera& camera, int width, int height, double tick, int supersample = 0, int settleFrames = 8);
  // How far the photo has come, 0..1 (1: done, until taken); 0 when none is being made (back to 0 with TakeDonePhoto
  // false: it could not be made, the card had no room for its picture).
  float PhotoProgress() const;
  // [maptool] A photo is being made, or is done and waits to be taken. (PhotoProgress is 0 for a photo's first frames too.)
  bool PhotoAtWork() const;
  // Once the photo is done: its pixels (0xAARRGGBB, rows from the top) and size, handed over (true once). Ask once a frame.
  bool TakeDonePhoto(std::vector<uint32_t>* pixels, int* width, int* height);
  // [lightcheck] A photo being made, or done and not taken, is given up: nothing of it is handed over, its memory goes, and the window
  // shows the world again. For a host whose game ends meanwhile (the photo's frames held the left game's picture under the menu, and
  // nobody took it). Between frames; waits for one being put together (well under a second). Nothing without a photo.
  void DropPhoto();
  // What the last photo took, for a host's numbers: the seconds its frames took (from StartPhoto to the last read back)
  // and putting it together took, the card's memory at most meanwhile (as the device counts it), how it was drawn (tiles
  // across and down, each one's size, drawn larger by) and its frames.
  // (photofix2) and the card's memory one picture of it might take (budgetBytes) and what the card said was free for this
  // program when it began (cardFreeBytes; 0: not known), which chose one picture or tiles.
  struct PhotoNumbers {
    double drawSeconds = 0, assembleSeconds = 0;
    uint64_t mostCardBytes = 0;
    int columns = 1, rows = 1, tileWidth = 0, tileHeight = 0, by = 1, frames = 0;
    double budgetBytes = 0;
    uint64_t cardFreeBytes = 0;
  };
  PhotoNumbers LastPhotoNumbers() const;
  // (checks) The card's memory one picture of a photo may take, bytes, in place of the card's own (StartPhoto); 0: the
  // card's again. A smaller one makes photos be drawn in tiles that would fit in one picture (the viewer's --photo-test).
  static void SetPhotoBudget(double bytes);
  // The ground's own height at a place of the map, under water the bottom's: the simulation's
  // TerrainHeight (its own function, on the same heights), as the picture has them, the map's and
  // where the game has laid them flat (taken in with the frames drawn).
  float TerrainHeight(float x, float z) const;
  // The world itself, for its settings (look, shadows, icons, ...). Null before Open.
  World* world();

  // The life bars the next picture will have: for every unit with one, the middle of its bars (life,
  // shield, work) and the lower edge of the lowest, in the picture's pixels: where the original puts
  // a unit's custom name (centred on x, a line's height below y). It prepares the frame of that
  // camera, size and moment, and the next DrawToWindow (or Draw) draws that prepared frame, so the
  // anchors and the bars are of the same moment. Call it after the frame's other settings (selection,
  // hover, ...), with what DrawToWindow will be given.
  struct LifeBarAnchor {
    uint32_t unit;  // entity id
    float x, y;
  };

  // What the last picture drawn cost and held, for a host's overlay of numbers (the interface's).
  struct Stats {
    // the processor, milliseconds: waiting for the card to have a frame free, making the frame
    // ready (the beats blended, units, effects listed), drawing it (handing it to the card), and
    // ending it (the interface laid over it, shown)
    float waitMs = 0, prepareMs = 0, drawMs = 0, endMs = 0;
    // the card, the newest frame it has finished: the whole of it and its stages in their order, ms
    float gpuMs = 0;
    std::vector<std::pair<const char*, float>> gpuStages;
    int drawCalls = 0;
    int models = 0;  // drawn in the scene (units, scenery, effects' meshes)
    long long triangles = 0, shadowTriangles = 0, groundTriangles = 0;
    int particles = 0, emitters = 0;
    long long textureBytes = 0;  // the textures made (all their sizes)
    long long cardBytes = 0;     // the card's memory this program uses (0: not known)
    int width = 0, height = 0;
  };
  const Stats& LastStats() const;
  void LifeBarAnchors(const Camera& camera, int width, int height, double tick, std::vector<LifeBarAnchor>* out);
  // [views] A view's life bars' anchors (LifeBarAnchors' points) as its last frame drew them, in its own pixels (view 0's:
  // as LifeBarAnchors last gave them, of the frame then about to be drawn; the others' a frame late).
  void ViewLifeBarAnchors(int view, std::vector<LifeBarAnchor>* out) const;

 private:
  void RenderWorld(const Camera& camera, int width, int height, double tick);
  void PrepareWorld(const Camera& camera, int width, int height, double tick);  // (RenderWorld up to the drawing)
  void TakeStats(float endMs);  // (after a frame has ended)
  void PhotoStep();             // (photomode: one frame of the photo being made)
  void DrawViews(int width, int height);  // [views] (RenderWorld: the views besides the first, and all laid into the window)
  void ShowHeld(int width, int height);  // (photomode: the window as it was when the photo began, the interface over it)
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace render
