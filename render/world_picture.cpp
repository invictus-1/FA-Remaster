#include "world_picture.h"

#include <algorithm>

#include <atomic>
#include <condition_variable>  // [warmtarget]
#include <mutex>
#include <set>  // [session]
#include <unordered_set>
#include <new>  // [bgload] (the beats begun afresh: SwapMap)
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "bg_load.h"  // [bgload]
#include "card_memory.h"  // (photofix2)
#include "cpu_times.h"  // [warmtarget]
#include "core/vfs.h"
#include "dds.h"  // [minimap deposits]
#include "ground.h"
#include "gfx.h"
#include "hitch_log.h"  // [bgload]
#include "hang_dump.h"  // [stalldump]
#include "photo.h"
#include "sim/sim_view.h"  // [session]
#include "sim/terrain.h"
#include "sim_frames.h"
#include "speed_test.h"
#include "window.h"
#include "window_show.h"
#include "views.h"  // [views]
#include "world.h"
#include "cinematic.h"  // [lightproto] PutAstraAir

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include "gfx_vulkan_dxc.h"  // [firststart] (ShaderCountsNow)
#include "log_print.h"  // [logsink] (the last include: its printf / fprintf macros)

namespace render {

// [snowswitch] the snow bake's texels a world unit when it is on (SetSnowBake; 2: what the 4K close-ups and the ground's
// 0.5-0.6 ms were measured with on SETONS_R, 2026-12-18: a 2048x2048 bake there; terrain.cpp's SnowHollow sizes it by the map)
static constexpr int kSnowBakeTexels = 2;
// [cardfade] the share of a card at each side over which its smoke fades when that is on (SetSmokeEdgeFade; World::cardFade)
static constexpr float kSmokeEdgeFade = 0.15f;
// [lightgroups] the share of their reach within which small lights are one group when that is on (SetLightGroups; World::rayLightGroups)
static constexpr float kLightGroupShare = 0.15f;

// [surroundcam] The ground drawn past the map's edge at a place (WorldPicture::SurroundGround). The surround is read only
// once its read-ahead has been taken (World::TakeSurroundAhead), because until then the thread reading it owns it, and
// only where its grid of heights reaches.
static bool SurroundGroundOf(const World& w, float x, float z, float* y) {
  if (x >= 0 && z >= 0 && x <= static_cast<float>(w.map.width) && z <= static_cast<float>(w.map.height)) return false;
  if (!w.BeyondShown() || !w.SurroundShown() || w.surroundAhead_.valid() || !w.surround.Usable()) return false;
  const float* origin = w.surround.Origin();
  const float reach = static_cast<float>(w.surround.Samples() - 1) * w.surround.Step();
  if (x < origin[0] || z < origin[1] || x > origin[0] + reach || z > origin[1] + reach) return false;
  const float ground = w.surround.HeightAt(x, z);
  if (!std::isfinite(ground)) return false;
  *y = w.map.water.present ? std::max(ground, w.map.water.elevation) : ground;
  return true;
}

struct WorldPicture::Impl {
  const moho::Vfs* vfs = nullptr;
  std::unique_ptr<Window> window;
  void* hostWindow = nullptr;          // UseWindow: the host's own (the picture is shown there)
  // UseNativeWindow (other systems): its window system (-1: the system's own, as UseWindow), its
  // display, and its size
  int hostSystem = -1;
  void* hostDisplay = nullptr;
  std::vector<std::string> hostExtensions;                 // UseHostSurface
  std::function<uint64_t(void* instance)> hostSurface;
  bool HostShows() const { return hostWindow || hostSurface; }  // (the picture is shown in the host's window)
  int hostWidth = 0, hostHeight = 0;
  std::unique_ptr<gfx::Device> device;
  // [bgload] the device the world shown was made with, where it was opened behind (BeginMap; null: Open made it on the
  // device itself). Before `world`, so that it outlives it.
  std::unique_ptr<LoadingDevice> worldDevice;
  // the host's interface over the world (SetInterfaceLayer)
  gfx::Texture layer;
  gfx::Pipeline layerPipeline;
  int layerWidth = 0, layerHeight = 0;
  int layerMadeWidth = 0, layerMadeHeight = 0;  // (the texture's)
  const uint32_t* layerPixels = nullptr;
  int layerPitch = 0, dirtyX = 0, dirtyY = 0, dirtyW = 0, dirtyH = 0;
  // [backdrop] the host's picture over the whole window (SetBackdrop, SetBackdropLook)
  gfx::Texture backdrop;
  gfx::Pipeline backdropPipeline;
  int backdropWidth = 0, backdropHeight = 0, backdropMadeWidth = 0, backdropMadeHeight = 0, backdropPitch = 0;
  const uint32_t* backdropPixels = nullptr;  // (a new picture to hand to the card)
  bool backdropOn = false, backdropOverWorld = false;
  WorldPicture::BackdropFit backdropFit = WorldPicture::BackdropFit::Stretch;
  float backdropAlpha = 1;
  uint32_t backdropTint = 0xFFFFFF;
  bool vsync = true;
  bool lowLatency = false;             // SetLowLatency
  bool vulkan = false;                 // SetVulkan
  bool debug = false;                  // SetDebug
  std::string shaderCache;             // SetShaderCache
  std::vector<uint8_t>* checkCapture = nullptr;  // CaptureNextWindowFrame
  std::function<void(gfx::Device&, int, int)> panels;  // [panels] SetWindowPanels
  SpeedTest speedTest;                 // [speedtest] StartSpeedTest
  CardSpeed cardSpeed;                 // (its result, or the one SetSpeedTest gave)
  std::string cardSpeedText;           // (the same as the host keeps it, with the card and driver it is of)
  // [speedtest] The test's share of a window's frame just begun (before its passes), and its result taken over. False: it
  // does not run. True: a pass is to be begun before anything is drawn.
  bool RunSpeedTest() {
    if (!speedTest.Underway() || photoFrame) return false;
    speedTest.Frame(*device);
    if (speedTest.Underway() || speedTest.Failed()) return true;
    cardSpeed = speedTest.Result();
    cardSpeedText = cardSpeed.Text(CardName());
    return true;
  }
  // [speedtest] The card and its driver as a kept result names them.
  std::string CardName() const {
    if (!device) return {};
    std::string name = std::string(device->BackendName()) + ", " + device->AdapterName();
    for (const std::string& line : device->Report())
      if (line.rfind("driver:", 0) == 0) name += ", " + line;
    return name;
  }
  std::unique_ptr<World> world;
  SimFrames frames;
  Frame frame;
  float dayStart = -1, dayLength = 0;  // SetDayAndWeather
  int focusArmy = 0;                   // SetFocusArmy (1-based; 0: none)
  uint64_t allies = 0;                 // SetAllies (bit n: army n + 1)
  bool lifeBarsOnEnemies = false;      // SetLifeBarsOnEnemies
  bool alliesPauseMarks = true;        // SetAlliesPauseMarks [pausemark2]
  bool reloadBarsAlways = false;       // SetReloadBarsAlways [reloadbars]
  StrategicIcons::ShotSettings shotIcons;  // SetProjectileIcons [projicons]
  float iconBlink[2] = {0.5f, 0.6f};   // SetIconBlink [hitblink]
  bool wrecksOnceSeen = false;         // SetWrecksOnceSeen [wrecksseen]
  bool wreckPoses = true;              // SetWreckPoses [wreckpose]
  bool strongWaterMirror = true;       // SetStrongWaterMirror [seamirror]
  bool snowBake = true;                // SetSnowBake [snowswitch]
  bool smokeEdgeFade = true;                // SetSmokeEdgeFade [cardfade]
  bool lightGroups = true;                // SetLightGroups [lightgroups]
  bool layersCut = true;                // SetGroundLayersCut [layercut]
  int groundAniso = 0;                  // SetGroundAnisotropy [faraniso]
  bool particlesKept = true;           // SetParticlesKept [keepdefault]
  bool remasteredEffects = true;       // SetRemasteredEffects
  float effectsQuality = 1;            // SetEffectsQuality
  float upscale = 1;                   // SetUpscale
  bool temporalUpscale = false;        // SetTemporalUpscale
  bool rayReflections = false;         // SetRayReflections (and SetRayTracing)
  bool noRayTracing = false;           // [gtx1080] SetCardImitation
  int cardMemoryMB = 0;
  // the lighting options' bundles (SetAtmosphere, SetSoftShadows, SetRayTracing, SetWeatherEffects): -1 not set
  // (the world's own switches left as they are), else off or on
  int atmosphere = -1, softShadows = -1, rayTracing = -1, weatherEffects = -1, groundDetail = -1, frameGeneration = -1;
  int hiddenOutlines = -1;             // SetHiddenOutlines (-1: the world's own, on)
  int lightPrototype = -1;             // [lightproto] SetLightPrototype (-1: the world's own sky and air left alone)
  int realOcean = -1;                  // [oceanown] SetRealOcean (-1: with the weather effects)
  int shipMotion = -1;                 // [shipmotion] SetShipMotion (-1: the world's own, on)
  int clearStreams = -1;               // [clearstream] SetClearStreams (-1: the streams' own)
  int shipWaves = -1;                  // [shipwaves] SetShipWaves (-1: the ripples' own)
  // [newlooks] SetNewLook, in NewLook's order (0: off): all on
  std::array<int, static_cast<size_t>(NewLook::kCount)> newLooks{1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  // [bgload] the bundles' values as set now, and set on a world (also on one being opened behind on its own thread: BeginMap)
  struct Bundles {
    int atmosphere, softShadows, rayTracing, weatherEffects, groundDetail, frameGeneration, hiddenOutlines;
    bool rayReflections;
    int lightPrototype;  // [lightproto]
    int realOcean = -1;   // [oceanown]
    int shipMotion = -1;  // [shipmotion]
    int clearStreams = -1;  // [clearstream]
    int shipWaves = -1;  // [shipwaves]
    std::array<int, static_cast<size_t>(NewLook::kCount)> newLooks{};  // [newlooks]
  };
  Bundles BundlesNow() const {
    Bundles b{atmosphere, softShadows, rayTracing, weatherEffects, groundDetail, frameGeneration, hiddenOutlines, rayReflections, lightPrototype};
    b.realOcean = realOcean;        // [oceanown]
    b.shipMotion = shipMotion;      // [shipmotion]
    b.clearStreams = clearStreams;  // [clearstream]
    b.shipWaves = shipWaves;        // [shipwaves]
    b.newLooks = newLooks;          // [newlooks]
    return b;
  }
  bool holdLooks = false;  // [ui 39] HoldLooks
  void ApplyBundles() {  // (onto the world, where there is one; [ui 39] not while they are held for the next map)
    if (world && !holdLooks) ApplyBundlesTo(*world, BundlesNow());
  }
  // [newlooks] The two built into the water's pipelines: given to a map only as it is begun. Changed in a game they would have every
  // kind of water made anew within one frame (some seconds standing still).
  static void ApplyMapLooksTo(World& w, const Bundles& b) {
    w.water.bedLight = b.newLooks[static_cast<size_t>(NewLook::kShallowLight)] > 0;
    w.water.deepSea = b.newLooks[static_cast<size_t>(NewLook::kDeepSea)] > 0;
  }
  static void ApplyBundlesTo(World& w, const Bundles& b) {
    w.softEdge = true;  // [softedge]
    if (b.atmosphere >= 0) w.volumetricFog = w.volumetricClouds = w.skyTables = w.cloudZoom = w.beyondLand = b.atmosphere > 0;
    if (b.atmosphere >= 0) w.lightShafts = w.driftingShadows = b.atmosphere > 0;  // [sunlight] (proposed: with the atmosphere)
    if (b.softShadows >= 0) w.softShadows = w.contactShadows = b.softShadows > 0;
    // [shadowmask] (the sun's shadow on the ground worked out once a visible pixel, its search shared in 2 x 2 pixels:
    // with the soft shadows, which it makes cheaper: from near -1.3 ms of the card at 4K, the same picture but for the penumbra's noise)
    // (MOHO64_SUN_MASK=0 in the environment: without it, each surface works the sun's shadow out itself, as every game did until
    // 2026-12-17; from near -1.3 ms of the card at 4K, from far next to nothing)
    static const char* const sunMaskSaid = getenv("MOHO64_SUN_MASK");
    static const bool sunMaskOn = !sunMaskSaid || std::strcmp(sunMaskSaid, "0") != 0;
    if (b.softShadows >= 0) w.shadowMask = w.sunMask.shareSearch = b.softShadows > 0 && sunMaskOn;
    if (b.softShadows >= 0) w.halfOcclusion = b.softShadows > 0;  // [step2b] (the AO and contact shadows at half size)
    if (b.rayTracing >= 0) w.bounceLight = w.rayLightShadows = b.rayTracing > 0;
    w.rayReflections = b.rayReflections;
    if (b.weatherEffects >= 0) w.litRain = w.rainSplashes = w.waterDetail = w.unitSnow = w.unitDirt = w.surf = b.weatherEffects > 0;
    if (b.weatherEffects >= 0) w.horizonWeather = b.weatherEffects > 0;  // [horizon] (proposed: with the weather effects)
    if (b.weatherEffects >= 0) w.streamWater = b.weatherEffects > 0;  // [stream] (streams as water: with the weather effects)
    if (b.groundDetail >= 0) w.groundCover = w.battleScars = w.leafLight = w.deepTracks = w.wildlife = w.plantsReact = w.groundParallax = w.remasteredTarmacs = b.groundDetail > 0;  // ([plants]: plantsReact; the ground parallax)
    if (b.groundDetail >= 0) w.mudMask = b.groundDetail > 0;  // [ground mud] (with the ground detail)
    if (b.groundDetail >= 0) w.markRelief = b.groundDetail > 0;  // [scars] (the marks' relief lit as the ground: with the ground detail)
    if (b.groundDetail >= 0) w.groundMatt = b.groundDetail > 0;  // [leftover] (with the ground detail)
    if (b.groundDetail >= 0) w.plantsFar = w.plantsRound = w.plantModels = b.groundDetail > 0;  // [plantlod] (with the ground detail)
    if (b.weatherEffects >= 0) w.rainGround = b.weatherEffects > 0;  // [rain ground] (with the weather effects)
    if (b.weatherEffects >= 0) w.snowGround = b.weatherEffects > 0;  // [snow ground] (with the weather effects)
    if (b.weatherEffects >= 0) w.plantsUnderSnow = b.weatherEffects > 0;  // [undersnow] (with the weather effects)
    if (b.weatherEffects >= 0) w.wakesRemade = b.weatherEffects > 0;  // [wakes] (the ships' wakes remade: with the weather effects)
    // [ocean] the real ocean: its waves, whitecaps and glitter, the sea lifted by them and what floats riding it (Chris, 23-24
    // October: yes; with the weather effects, as the surf and the wakes)
    // [oceanown] (or by a value of its own, SetRealOcean; unset, with the weather effects as before)
    const int ocean = b.realOcean >= 0 ? b.realOcean : b.weatherEffects;
    if (ocean >= 0) w.oceanWaves = w.oceanLift = ocean > 0;
    // (the surf and the remade wakes with either of the two: a sea without its surf is as rough in the bays as outside, and
    // draws the foam of before along its waterline)
    if (b.realOcean > 0) w.surf = w.wakesRemade = true;
    else if (b.realOcean == 0 && b.weatherEffects < 0) w.surf = w.wakesRemade = false;  // (no weather effects to say so)
    // [foampatch] the visuals track's foam patches in its whitecaps (Chris, 2026-11-04: yes; with the ocean)
    if (ocean >= 0) w.water.ocean.foamPatches = ocean > 0 ? 1.0f : 0.0f;
    if (b.frameGeneration >= 0) w.frameGeneration = b.frameGeneration > 0;
    if (b.hiddenOutlines >= 0) w.hiddenOutlines = b.hiddenOutlines > 0;
    if (b.shipMotion >= 0) w.shipMotion = b.shipMotion > 0;  // [shipmotion]
    if (b.clearStreams >= 0) w.streams.clear = b.clearStreams > 0 ? 15 : 0;  // [clearstream]
    if (b.shipWaves >= 0) w.water.ripples.shipWaves = b.shipWaves > 0;  // [shipwaves]
    {  // [newlooks]
      const auto look = [&](NewLook which) { return b.newLooks[static_cast<size_t>(which)]; };
      w.deepClouds = look(NewLook::kDeepClouds) > 0;
      w.clouds.deepLook.shrink = look(NewLook::kDeepClouds) > 1 ? 4 : 2;
      w.glowLight = look(NewLook::kEffectsLight) > 0;
      w.bounceSky = look(NewLook::kBounceSky) > 0;
      w.slopeRelief = look(NewLook::kSlopeRelief) > 0;
      w.cardRound = look(NewLook::kRoundSmoke) > 0;
      w.aeonBuild = look(NewLook::kAeonBuild) > 0;
      w.meshes.aeonTint = look(NewLook::kAeonBuild) > 1 ? 1.0f : 0.0f;
      w.energy.aeonDomes = look(NewLook::kAeonDomes) > 0;
      w.seraBuild = look(NewLook::kSeraBuild) > 0;
    }
    // [lightproto] Astra's lighting prototype (cinematic.h): hers, the sky from tables (as the viewer's --cinematic) and her
    // air, which shows where the air does (the Atmosphere); ours (0), the air as made. (After the atmosphere's bundle above.)
    if (b.lightPrototype > 0) {
      w.skyTables = true;
      PutAstraAir(&w.air);
    } else if (b.lightPrototype == 0) {
      static const Air made(nullptr);  // (never opened: its settings as made, nothing of the card's)
      w.air.dust = made.dust, w.air.thinsOver = made.thinsOver, w.air.skyInAir = made.skyInAir, w.air.sunInAir = made.sunInAir;
      w.air.sunForward = made.sunForward, w.air.pointsInAir = made.pointsInAir, w.air.lampsInAir = made.lampsInAir;
    }
  }
  Lens lens;                           // SetLens (cinecam)
  int textureDetail = 0;               // SetTextureDetail
  int textureStreaming = -1;           // [streamon] SetTextureStreaming (-1: none given)
  double adviceBudgetAt = -1e9, adviceBudgetMB = 0;  // [req102] (the budget SuggestedByMemory read last, and when: kept 2 s)
  Season season = Season::Summer;      // [seasons] SetSeason
  bool weather = false, dayOff = false;
  std::vector<Vec3> armyColors;
  std::vector<Vec3> simArmyColors;       // (the game's own, as the simulation gives them)
  std::vector<Vec3> armyColorsOverride;  // SetArmyColors (empty: the game's own)
  std::vector<FrameEffectEvent> events;
  std::vector<uint8_t> capture;
  std::vector<uint32_t> pixels;
  double lastTick = 0;
  bool prepared = false;  // LifeBarAnchors has begun the frame the next RenderWorld draws
  void DropPrepared() {   // [lightcheck] (that frame ended unseen; the next Draw prepares its own)
    if (prepared && device) device->EndFrame(nullptr, false);
    prepared = false;
  }
  bool worldShown = true;  // SetWorldShown
  float mapRect[4] = {0, 0, 0, 0};  // the playable part the minimap's ground was last drawn for
  WorldPicture::Stats stats;  // LastStats
  // the minimap: the ground as drawn once, the camera it was drawn with, and the picture handed out
  std::vector<uint32_t> mapGround, mapPixels;
  struct MapIcon {  // [iconrules] a unit's symbol on the minimap
    const StrategicIcons::Kind* kind;
    Vec3 color;
    int x, y, order;
    bool selected, blip, known, pointedAt;
    int under;  // [underlay]
    bool paused, stunned;  // [stunmark] (its marks)
  };
  std::vector<MapIcon> mapIcons;
  std::vector<uint8_t> ringMask;  // [iconrules] (StampRanges)
  float mapHour = -100, mapWeather = -100;  // the light the ground was drawn in
  // [weather] The ground drawn anew and left on the card (Device::CaptureLater): taken from it at a later call, the ground
  // drawn before shown until then. Drawn anew as the hour and the weather move, the minimap waited for the card each time
  // (the main frame's work and its own: some 8 ms of a 4K frame, the frame after slowed too): a hitch at a rain's start
  // (the clouds' cover jumped), every few seconds while the ground got wet or a fog came, every quarter of an hour of the
  // game's day (Chris's snapshot test, 2026-10-25, "Rain pops in at once with a small hitch").
  bool mapWaiting = false;
  void GroundFromCapture(int width, int height);
  float mapX0 = 0, mapY0 = 0, mapX1 = 1, mapY1 = 1;  // where the map's corners (0, 0) and (width, height) are on it
  std::vector<uint8_t> seen;  // what the focus army sees (SimFrames::TakeSight); empty: no focus army
  int seenCells = 0;
  int mapWidth = 0, mapHeight = 0;
  Camera mapCamera;
  bool minimapMeshes = false;  // [pings] SetMinimapMeshes
  // [minimap deposits] the deposits' two pictures for the minimap, mass's and hydrocarbon's, read once (RGBA rows)
  struct DepositPicture {
    bool read = false;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
  } depositPictures[2];
  MinimapStamps stamps;        // [pings] (the meshes' stamps on it, placed.h)
  Mat4 mapMatrix{};
  std::vector<const StrategicIcons::Kind*> iconKinds;  // by FrameUnit::blueprint
  // (photomode) the moment asked for (SetPhotoMoment), eased over a second from what was shown when it was asked
  bool momentOn = false;
  float momentHour = 12, momentStrength = 1;
  int momentWeather = 1;
  World::Moment momentFrom, momentTo;
  double momentAt = 0;  // (steady seconds)
  World::Moment MomentShown(bool settled) const;
  // [forceweather] the weather asked for (SetForcedWeather; -1: none), what is shown of it now (`on` while any of it is),
  // what was shown when it was asked, and for how many seconds it has been eased since
  int forcedKind = -1;
  float forcedStrength = 1, forcedFor = 0;
  bool forcedOn = false;
  double forcedAt = -1;  // (steady seconds, its last frame's)
  World::Moment forcedNow, forcedFrom;
  void AdvanceForced(bool hold);
  // (photomode) the photo being made (StartPhoto): its plan, camera, moment and lens; the tile drawn now and its frame;
  // what each tile drew; the photo put together on a thread; the window's picture when it began (DrawToWindow)
  struct Photo {
    bool on = false;              // its frames being drawn
    bool assembling = false;      // being put together on `worker`
    std::atomic<bool> ready{false};
    bool done = false;            // put together, waiting to be taken
    PhotoPlan plan;
    Camera camera;
    double tick = 0;
    Lens lens;
    int settle = 8, frame = 0;
    size_t tile = 0;
    // (photofix) `fresh`: the window's frames had not yet caught up with the photo's light, or were seen from elsewhere
    // (StartPhoto): what keeps frames before starts afresh from the photo's own frames, the first tile drawn takes
    // `settleFirst` frames (the bounce light's probes gather from nothing) and the photographic look's eye is metered on
    // it. `order`: the tiles in the order drawn (the one at the photo's middle first); `framesDrawn` all its frames so far.
    bool fresh = false;
    int settleFirst = 8, framesDrawn = 0;
    std::vector<size_t> order;
    float pixelScale = 1;  // (the drawn photo's pixels to one of the window's scene, at the photo's axis)
    std::vector<std::vector<uint8_t>> drawn;
    std::vector<uint32_t> pixels;
    std::thread worker;
    bool held = false;
    gfx::Texture heldPicture;
    int heldWidth = 0, heldHeight = 0;
    double began = 0, drawSeconds = 0, assembleSeconds = 0;  // (for a host's numbers: the viewer's --photo-test)
    Frame gameFrame;              // (the moment of the game its first frame showed, kept for all its frames)
    double shown = 0;
    bool playing = false, frameKept = false;
    uint64_t mostCardBytes = 0;
    double budget = 0;            // (photofix2: the card's memory one picture might take, PhotoBudgetNow)
    uint64_t cardFree = 0;        // (photofix2: what the card said was free when it began; 0 not known)
  };
  Photo photo;
  bool photoFrame = false;      // (a photo's frame: drawn at its own size into the device's photo window, no resize)
  // (photofix) The light the window's frames showed (the hour, the clouds, rain, snow, fog, wet and snow lying, as the
  // world drew them), noted at each of them (NoteLight): how many in a row have shown much the same light, and the eye,
  // the camera's distance and the scene's size of the last. What keeps frames before (the light in the air, the
  // volumetric clouds, the bounce light's probes: 0.97 of theirs each frame, the photographic look's eye) catches up with
  // a change of light only so many frames later: a photo begun sooner, or from another eye, starts them afresh.
  float lightShown[7] = {};
  bool lightKnown = false;
  int lightSteady = 0;
  Vec3 shownEye;
  float shownDistance = 10;
  int shownWidth = 0, shownHeight = 0;
  void NoteLight();
  static constexpr int kSteadyFrames = 150;  // (the probes then hold 1 % of before: 0.97 ^ 150)
  bool depthIsWindow = false;   // (the scene's depth is the main picture's, as last drawn: FocusAt reads it)
  // [views] SetViews: the views; each view's own parts and picture (views.h; [0]: view 0's picture where it does not fill
  // the window, its parts unused), the kind each was made for; the lay of the pictures into the window; frames drawn with
  // views (an inset's turn); this frame's: views drawn (PrepareWorld), the game's frame added, and the window's size
  std::vector<WorldPicture::PictureView> views;
  std::vector<std::unique_ptr<ViewSide>> sides;
  std::vector<WorldPicture::ViewKind> sideKinds;
  // [minimap] The minimap's ground's own of the world's parts that hold pictures at a view's size (views.h, ViewSide),
  // swapped in around its redraw (World::SwapView): drawn into the world's own, the 300 x 300 redraw made all of them
  // again at its size and the game's next frame again at the window's (the scene's, the depth's, the finish's at 4K): the
  // redraw took 9-13 ms of its frame that way, 2.5-4 ms with its own (a late game at 4K, every bundle on). The swap also
  // swaps the world's camera and view: what is read of the redraw's view is read before the swap back (mapMatrix).
  std::unique_ptr<ViewSide> mapSide;
  std::unique_ptr<ViewLayer> viewLayer;
  bool viewLayerTried = false, viewLayerOk = false;
  // [head2] the second window (UseSecondWindow): the device's window number (0: none), what was asked (made with the
  // device when asked before Open), the picture its views and layer are put together in (the window's size: shown by a
  // copy), its interface layer as the first's, whether it has a picture free this frame (asked once a frame)
  struct Head2 {
    int window = 0;
    bool wanted = false;
    void* hwnd = nullptr;
    std::function<uint64_t(void* instance)> hostSurface;
    int width = 0, height = 0;
    std::string error;
    gfx::Texture picture;
    int pictureWidth = 0, pictureHeight = 0;
    gfx::Texture layer;
    int layerWidth = 0, layerHeight = 0, layerMadeWidth = 0, layerMadeHeight = 0;
    const uint32_t* layerPixels = nullptr;
    int layerPitch = 0, dirtyX = 0, dirtyY = 0, dirtyW = 0, dirtyH = 0;
    bool asked = false, free = false, composed = false, drawnLast = false;
  } head2;
  bool MakeHead2();                      // (the device's extra window, as asked)
  bool AskHead2();                       // (once a frame: its picture made at its size; a picture free in its swap chain?)
  void ComposeHead2(const std::vector<std::pair<gfx::Texture, WorldPicture::ViewRect>>& laid);  // (its views + layer)
  bool Head2View(size_t i) const { return i > 0 && i < views.size() && views[i].window == 1; }
  uint64_t viewFrames = 0;
  bool viewsNow = false, playingNow = false, framegenHeld = false;
  int viewsWidth = 0, viewsHeight = 0;
  // (the numbers of all views' models together, for LastStats)
  bool viewsCounted = false;
  int viewModels = 0;
  long long viewTriangles = 0, viewShadowTriangles = 0, viewGroundTriangles = 0;
  bool Fills(const WorldPicture::ViewRect& r, int width, int height) const { return r.x <= 0 && r.y <= 0 && r.x + r.width >= width && r.y + r.height >= height; }
  bool ViewsOn(int width, int height) const { return views.size() > 1 || (views.size() == 1 && !Fills(views[0].rect, width, height)); }
  bool SplitOn() const {
    for (size_t i = 1; i < views.size(); ++i)
      if (views[i].kind == WorldPicture::ViewKind::Split) return true;
    return false;
  }
  std::unique_ptr<PhotoFocus> focus;
  void LayInterface(int width, int height);  // (the host's interface over what is in the window, DrawToWindow)
  void LayBackdrop(int width, int height, bool worldDrawn);  // [backdrop] (under the interface, DrawToWindow)
  // [bgload] the map being opened behind the world shown (BeginMap): its own device in front of this picture's, the
  // world, the thread opening it, and how it went
  struct Load {
    std::string path;
    std::function<void(World&)> before;  // [devicelost] (BeginMap's, kept: the map is opened again with it after a device's loss)
    double warmClock = 0;                // [devicelost] (its warm frames' clock, seconds: 0, or the game's when it is opened again in a game)
    std::unique_ptr<LoadingDevice> device;
    std::unique_ptr<World> world;
    std::thread thread;
    std::atomic<bool> finished{false};
    bool ok = false, cancelled = false, rays = false;
    std::string error;
    double began = 0, opened = 0, ready = 0;  // (steady seconds)
    // its warm frames (WarmFrame): how many, whether done, the camera they are drawn by (SetLoadCamera; else over the
    // map's middle), the longest of them (ms)
    int warmFrames = 0;
    bool warmed = false, cameraGiven = false;
    Camera camera;
    double warmLongestMs = 0;
    float loadDay = -1;  // [session] (SetLoadDayAndWeather: the warm frames' hour, and its weather; -1: the picture's own)
    bool loadWeather = false;
    // [warmtarget] Its warm frames are recorded on its loading thread (LoadingDevice::BeginRecording) and made on the frames'
    // thread (Replay): the frames' thread asks for one with what it is to be drawn with (`setup`, the picture's settings as
    // they are then), the loading thread records it, the frames' thread makes it between two of its frames, and asks for the
    // next until one is warm. Under `warmLock`: `warm`, `setup`, `warmed` (written), `abandon`.
    struct WarmSetup {
      Camera camera;
      bool cameraGiven = false;
      int width = 0, height = 0;
      bool otherLook = false;  // [edgelive] (drawn in the remastered look: a map opened in the original one)
      Bundles bundles{};
      int focusArmy = 0;
      uint64_t allies = 0;
      bool lifeBarsOnEnemies = false, remasteredEffects = true, temporalUpscale = false, weather = false, wrecksOnceSeen = false;
      bool alliesPauseMarks = true;  // [pausemark2]
      bool reloadBarsAlways = false;  // [reloadbars]
      StrategicIcons::ShotSettings shotIcons;  // [projicons]
      float iconBlink[2] = {0.5f, 0.6f};       // [hitblink]
      bool wreckPoses = true;        // [wreckpose]
      bool strongWaterMirror = true;  // [seamirror]
      bool snowBake = true;           // [snowswitch]
      bool smokeEdgeFade = true;           // [cardfade]
      bool lightGroups = true;           // [lightgroups]
      bool layersCut = true;           // [layercut]
      int groundAniso = 0;             // [faraniso]
      bool particlesKept = true;      // [keepdefault]
      float effectsQuality = 1, upscale = 1, dayStart = -1;
      Lens lens;
    };
    enum class Warm { Idle, Asked, Recorded };
    Warm warm = Warm::Idle;
    WarmSetup setup;
    bool abandon = false;  // (not wanted any more: the loading thread records no more)
    bool scenesBuilt = false;  // (the recording's scene builds made in a frame before its own: WarmFrame)
    std::mutex warmLock;
    std::condition_variable warmCv;
    std::atomic<bool> openDone{false};  // (Open has returned on the loading thread: `ok`, `error` and `opened` are set)
    // [session] (PrepareSession) the session's models made on a thread of their own once the loading thread is done
    std::thread session;
    std::atomic<bool> sessionDone{true}, stopSession{false};
    // [session] the session's first beat, as the game's first frame will have it (a SimFrames of its own: the frame points into
    // its names), its props' events and the armies' colours: the warm frames after its models are drawn with it (WarmBehind's
    // `withBeat`), so that what its units and props make the first time they are drawn is made unseen
    std::unique_ptr<SimFrames> beatFrames;
    std::unique_ptr<Frame> beat;
    std::vector<FramePropEvent> beatProps;
    std::vector<Vec3> beatColors;
    int roundFrames = 0;  // (the warm frames of this round: WarmFrame's; at most 8)
    // [edgelive] A map opened in the original look: warmed in the remastered one first, a round of its own, so that the player's
    // "Look" changed in the match finds the remaster's ground, sky and water made (2026-12-30: 1.6 s in one picture). Not on a
    // card short of room, which then makes them when the look is changed, nor where the map is opened again in a game.
    bool otherLookDone = false;
  };
  std::vector<moho::PropEvent> heldProps;  // [session] (PrepareSession: the simulation's props' events, for the next beat)
  // [deposits] (PrepareSession: the effect events its reading of the first beat took - the deposits' marks among them -, for
  // the next beat, as heldProps)
  std::vector<FrameEffectEvent> heldEffects;
  std::unique_ptr<SimFrames> sessionArmies;  // [session] (PrepareSession's reading of the game: GameStarted takes it, AdoptArmies)
  std::unique_ptr<Load> load;
  std::vector<std::unique_ptr<Load>> cancelled;  // (CancelMap: being opened still, let go of once open)
  // [bgload] worlds no longer shown, being let go of on a thread of their own, then what they left on the device
  struct Going {
    std::unique_ptr<LoadingDevice> device;
    std::unique_ptr<World> world;
    std::thread thread;
    std::atomic<bool> finished{false};
    bool leftAsked = false;
  };
  std::vector<std::unique_ptr<Going>> going;
  WorldPicture::LoadNumbers loadNumbers;  // (the last map opened behind)
  // [devicelost] (RecoverDevice) the map of the world shown and BeginMap's `before` it was opened with, to open it again;
  // the camera it was last drawn by (its warm frames'); whether a recovery's swap is under way (the game's beats and what
  // was read of it stay); the last recovery's numbers
  std::string shownPath;
  std::function<void(World&)> shownBefore;
  Camera shownCamera;
  bool shownCameraKnown = false;
  bool mapOverlay = true;  // [lift] (SetMapOverlay)
  bool planetWeather = true;  // [planetair] (SetPlanetWeather)
  bool freeClock = false;     // [freeclock]
  bool cameraOverSurround = false;  // [surroundcam] (SetCameraOverSurround)
  std::function<void(World&, double)> play;  // [deathtest] SetPlay
  // [lift] What the host gives and is given is always the simulation's world; here it is brought to the drawn one and back.
  // A camera goes up with what it looks at (a free one, whose target is only a point ahead, with its own place) and stays
  // over the raised ground where it was over the simulation's.
  Camera Lifted(Camera c) const {
    if (!world || !world->lift.On()) return c;
    const Vec3 eye = c.Eye();
    // [surroundcam] A camera that looks at the surround stands on the surround's ground already, and that ground holds the
    // raise of the map's edge: it is not raised again. One over the map with its eye past the edge goes up with the raised
    // ground it looks at, never down; the ground under its eye is not the map's, so the rule for the eye below is left out.
    float past = 0;
    if (cameraOverSurround && !c.cinematic && SurroundGroundOf(*world, c.target.x, c.target.z, &past)) return c;
    float up = world->lift.At(c.cinematic ? eye : c.target);
    if (cameraOverSurround && !c.cinematic && SurroundGroundOf(*world, eye.x, eye.z, &past)) {
      c.target.y += std::max(up, 0.0f);
      return c;
    }
    const float over = eye.y - SimGround(eye.x, eye.z);
    if (over > 0) up = std::max(up, world->GroundHeight(eye.x, eye.z) + std::min(over, 2.0f) - eye.y);
    c.target.y += up;
    return c;
  }
  bool Lowered(Vec3* hit) const {  // (true, for the answers above)
    if (world->lift.On()) hit->y = world->map.water.present && hit->y <= world->map.water.elevation ? hit->y : hit->y - world->lift.Ground(hit->x, hit->z);
    return true;
  }
  float SimGround(float x, float z) const {
    if (!world) return 0;
    if (!world->lift.On()) return world->GroundHeight(x, z);
    const float h = world->map.Height(x, z) - world->lift.Ground(x, z);
    return world->map.water.present ? std::max(h, world->map.water.elevation) : h;
  }
  bool recovering = false;
  // [notice] SetRecoveryNotice's pixels (a copy: they outlast the device), where a check wants its frame read back, and
  // LoseDeviceForTest's switch for the next device RecoverDevice makes
  std::vector<uint32_t> notice;
  int noticeWidth = 0, noticeHeight = 0;
  std::vector<uint8_t>* noticeCapture = nullptr;
  bool loseNextDevice = false;
  void ShowNotice(WorldPicture::RecoverNumbers* n, double began, std::vector<uint8_t>* capture);
  WorldPicture::RecoverNumbers recoverNumbers;
  // (a recovery that let go of the old device and could make no new one yet: what it kept of the game and of the picture,
  // held for the next RecoverDevice; the picture is lost meanwhile and has no device)
  struct Recovery {
    bool pending = false, hadWorld = false;
    std::string why, path;
    std::function<void(World&)> before;
    std::shared_ptr<World::Kept> kept;
    uint32_t tick = 0;
    struct Behind {  // (the map that was being opened behind, to begin again)
      bool on = false, cameraGiven = false, loadWeather = false;
      std::string path;
      std::function<void(World&)> before;
      Camera camera;
      float loadDay = -1;
    } behind;
  } recovery;
  bool asAsked = false, waitForAsked = false;  // [cardlist] the last device was on the card asked for; that card or none for now (RecoverDevice)
  bool MakeDevice(std::string* error);    // (the device on the picture's window, and the picture's own pipelines)
  void LetGoForRecovery();                // (a recovery's first half: `recovery` filled, the device and all on it let go of)
  bool Lost() const { return recovery.pending || (device && device->Lost()); }
  void ServiceLoads(double budgetMs);     // [bgload] (between frames)
  void LetGo(std::unique_ptr<World> old, std::unique_ptr<LoadingDevice> oldDevice);
  void ForgetWorld(bool keepGame = false);  // (the picture's own of the world shown, begun afresh for another; [devicelost] keepGame: the same game's on another world)
  // [takewarm] (WarmShown) the world shown being warmed: by which camera, hour and weather; what it has taken so far
  struct ShownWarming {
    bool on = false;
    Camera camera;
    float day = -1;
    bool weather = false;
    double began = 0;
    bool recorded = false;  // (a frame recorded, its pipelines being made: WarmShownReplay makes it)
    int width = 0, height = 0;  // (its size)
    WorldPicture::WarmNumbers numbers;
  } shownWarming;
  // [settingshold] (HoldForSettings) the picture held while the world shown is warmed with new settings, and the game's
  // moment it is warmed at (the frame last drawn: as a photo, whose frames all show one moment while the game goes on)
  struct SettingsHold {
    bool on = false;
    bool again = false;  // (settings changed meanwhile: warmed once more)
    bool sight = false;  // (what the focus army sees came anew meanwhile: KeepKnown)
    double began = 0;    // (the first change; `last`: the newest, which the longest hold is counted from)
    double last = 0;
    gfx::Texture picture;
    int width = 0, height = 0;
    Frame frame;
    double shown = 0;
    bool playing = false;
  } hold;
  double drawnTick = 0;                   // (the host's moment of the last DrawToWindow)
  void KeepKnown(double tick);
  bool HoldStep(const Camera& camera, double tick);  // (true: the picture is still held)
  void ShowHold(int width, int height);
  void EndHold(double tick);
  void WarmShownFrame();                  // [takewarm] (one frame of it recorded, or made, between frames)
  void WarmShownReplay(bool warming);
  void EndShownWarming(bool worldGoes);
  void GiveSettings(World& w) const;      // (the picture's own settings a world is drawn with: PrepareWorld, WarmShownFrame)
  void WarmFrame(Load& l);                // (the map opened behind drawn once unseen: MapReady waits for it)
  void AskWarm(Load& l);                  // [warmtarget] (the frames' thread: a warm frame asked of the loading thread)
  static void WarmBehind(Load& l, bool withBeat = false);  // [warmtarget] (the loading thread: the warm frames asked for, recorded)
  static void Abandon(Load& l);           // [warmtarget] (a load not wanted: its loading thread records no more)
  float loadBudgetMs = 2;                 // (WorldPicture::SetLoadBudget)
  bool loadWaits = false;                 // (the same: the budget's rest waited through for the next ask)
  ~Impl() {
    if (photo.worker.joinable()) photo.worker.join();
    // [bgload] what is opening, finished (its asks done here) and let go of, with every world going, before the device goes
    if (load) cancelled.push_back(std::move(load));
    while (!cancelled.empty() || !going.empty()) {
      ServiceLoads(-1);
      if (!cancelled.empty() || !going.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
};

// [texstream] Texture streaming (textures.h, TextureCache::streaming): a unit's texture larger than `side` made at the size that
// is not first, its full size when drawn large enough. [streamon] The player's option (SetTextureStreaming: `option`, -1 none
// given) wins; then MOHO64_TEXTURE_STREAMING (a side; "0" or "off": off; anything else that is no number: 512); else off.
// The game turns it on through its option (Chris, 2026-12-18: "Yes, on by default"; the interface's default 512); every
// other program with a picture (the viewer's --picture, the map tool, the tests) keeps it off unless asked.
static int StreamingSide(int option) {  // [req102] (the side a world takes, 0: off; shared with SuggestedByMemory)
  int side = 0;
  if (const char* e = std::getenv("MOHO64_TEXTURE_STREAMING"); e && *e) {
    char* end = nullptr;
    const long n = std::strtol(e, &end, 10);
    side = std::strcmp(e, "off") == 0 ? 0 : end != e ? static_cast<int>(std::clamp(n, 0L, 16384L)) : 512;
  }
  if (option >= 0) side = option;
  return side;
}

static void StreamingFromEnvironment(TextureCache* textures, ModelCache* models, int option) {
  const int side = StreamingSide(option);
  textures->streaming = side > 0;
  if (side > 0) textures->streamLow = std::max(side, 64);  // (a floor: smaller first sizes would all be wanted at once)
  // [meshstream] the finest meshes with it (MOHO64_MESH_STREAMING=0, 1: apart, for checks)
  static const char* const apart = std::getenv("MOHO64_MESH_STREAMING");
  models->fineLater = apart && *apart ? std::atoi(apart) != 0 : side > 0;
}

static double SteadySeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static double photoBudget = 0;  // (photomode: SetPhotoBudget, for checks; 0: the card's own, PhotoBudgetNow)
void WorldPicture::SetPhotoBudget(double bytes) { photoBudget = std::max(bytes, 0.0); }

// (photofix2) The card's memory one picture of a photo may take (StartPhoto: the photo in one picture where it fits, else
// in tiles; `perPixel` the bytes a drawn pixel takes): what the system still lets this program have on the card now (its
// budget less what it uses, gfx::Device::MemoryBudget), three quarters of it less half a gigabyte (what the measure by
// pixels leaves out, and what other programs may take meanwhile); at least half a gigabyte (tiles of some five million
// pixels: a card that full is slow whatever is done); at most so much that the scene's largest picture (its colour, 8
// bytes a sample) stays under 2 GiB (the largest one picture has been tried at, and within the drivers' limits for one
// allocation). Where the card does not say: TakePhoto's rule, 2.5 GB. SetPhotoBudget's, where set, in place of all.
// `cardFree`: what the card said was left (0: not known).
static double PhotoBudgetNow(gfx::Device* device, double perPixel, uint64_t* cardFree) {
  *cardFree = 0;
  if (photoBudget > 0) return photoBudget;
  uint64_t budget = 0, used = 0;
  if (!device || !device->MemoryBudget(&budget, &used)) return 2.5e9;
  *cardFree = budget > used ? budget - used : 0;
  const double most = 2147483648.0 / (8.0 * std::max(gSceneSamples, 1)) * perPixel;
  return std::clamp(0.75 * static_cast<double>(*cardFree) - 0.5e9, 0.5e9, most);
}

WorldPicture::WorldPicture() : impl_(std::make_unique<Impl>()) {}

namespace {  // [cardlist] (one for the program: SetWantedCard)
std::mutex gWantedCardLock;
std::string gWantedCard;
std::string WantedCard() {
  std::lock_guard<std::mutex> hold(gWantedCardLock);
  return gWantedCard;
}
}  // namespace
void WorldPicture::SetWantedCard(const std::string& key) {
  std::lock_guard<std::mutex> hold(gWantedCardLock);
  gWantedCard = key;
}
void WorldPicture::SetVulkan(bool on) { impl_->vulkan = on; }
void WorldPicture::SetDebug(bool on) { impl_->debug = on; }
void WorldPicture::SetShaderCache(const std::string& folder) { impl_->shaderCache = folder; }
void WorldPicture::SetCardImitation(bool noRayTracing, int cardMemoryMB) {  // [gtx1080]
  impl_->noRayTracing = noRayTracing;
  impl_->cardMemoryMB = std::max(cardMemoryMB, 0);
}
WorldPicture::~WorldPicture() = default;

// The picture's device on its window (the host's, or an invisible one of its own), with what the picture itself draws
// with it: Open's first half, and [devicelost] RecoverDevice's again on the same window.
bool WorldPicture::Impl::MakeDevice(std::string* error) {
  Impl& m = *this;
  gfx::DeviceDesc dd;
  dd.backend = m.vulkan ? gfx::DeviceDesc::Backend::Vulkan : gfx::DeviceDesc::Backend::Direct3D12;
  dd.width = 640;
  dd.height = 360;
  dd.vsync = false;
  dd.debug = m.debug;
  dd.shaderCache = m.shaderCache;
  dd.noRayTracing = m.noRayTracing;  // [gtx1080] (SetCardImitation)
  dd.cardMemoryMB = m.cardMemoryMB;
  dd.wantedCard = WantedCard();  // [cardlist]
  dd.wantedOnly = m.waitForAsked;
  if (m.HostShows()) {  // (the host's window: the picture is shown there, at its size)
    dd.window = m.hostWindow;
    dd.display = m.hostDisplay;
    dd.hostExtensions = m.hostExtensions;
    dd.hostSurface = m.hostSurface;
    if (m.hostSystem >= 0) dd.windowSystem = static_cast<gfx::DeviceDesc::WindowSystem>(m.hostSystem);
#if defined(_WIN32)
    RECT r{};
    if (m.hostSystem < 0 && GetClientRect(static_cast<HWND>(m.hostWindow), &r) && r.right > r.left && r.bottom > r.top) {
      dd.width = r.right - r.left;
      dd.height = r.bottom - r.top;
    }
#endif
    if (m.hostWidth > 0 && m.hostHeight > 0) {
      dd.width = m.hostWidth;
      dd.height = m.hostHeight;
    }
    dd.vsync = m.vsync;
  } else {
#if defined(_WIN32) || defined(MOHO64_VIEWER_SDL)
    if (!m.window) m.window = Window::Create("FA Remastered (world picture)", 640, 360, error, false, true);
    if (!m.window) return false;
    ShowIn(*m.window, &dd);
#else
    // (an invisible window of its own: on Windows, and in the viewer elsewhere; the game's program there has no such window)
    *error = "the world picture needs the host's window on this system (UseNativeWindow)";
    return false;
#endif
  }
  m.device = gfx::Device::Create(dd, error);
  if (!m.device) return false;
  m.asAsked = m.device->AsAsked();  // [cardlist]
  // [cardlog] the device's report, once for each device made (a recovered one's again): "render: card: ..." on stdout (in the
  // host's log file once the host takes the program's stdout into it: gfx.h, PrintReport)
  printf("render: the picture's device: %s on %s, %dx%d\n", m.device->BackendName(), m.device->AdapterName().c_str(), m.device->Width(),
         m.device->Height());
  gfx::PrintReport(*m.device);
  if (m.HostShows() && m.lowLatency) m.device->SetLatencyLimiter(true);  // (Low Latency, as set before Open)
  if (m.HostShows() && m.head2.wanted && !m.MakeHead2())  // [head2] (asked before Open)
    fprintf(stderr, "render: the second window: %s\n", m.head2.error.c_str());
  if (m.HostShows()) {  // the interface laid over the world: its pixels as they are, over what is there
    static const char kLayer[] = R"hlsl(
Texture2D layer : register(t0);
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 p = float2((id << 1) & 2, id & 2);
  return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PS(float4 at : SV_Position) : SV_Target { return layer.Load(int3(at.xy, 0)); }
)hlsl";
    gfx::PipelineDesc pd;
    pd.name = "the interface over the world";
    pd.vertexSource = pd.pixelSource = kLayer;
    pd.cull = gfx::Cull::None;
    pd.depthTest = pd.depthWrite = false;
    pd.blend = gfx::Blend::Premultiplied;
    pd.colorFormat = gfx::Format::RGBA8;
    m.layerPipeline = m.device->CreatePipeline(pd, error);
    if (!m.layerPipeline) return false;
    // [backdrop] the host's picture over the window: its place in the picture from the screen's (`fit`'s scale about
    // the middle; outside it, clear), filtered, its strength and tint
    static const char kBackdrop[] = R"hlsl(
Texture2D picture : register(t0);
SamplerState samplerLinearClamp : register(s1);
cbuffer Backdrop : register(b1) {
  float4 place;  // xy: the picture's share of the window across each way (fit); zw: 1 / the window's size
  float4 tint;   // rgb: the colour it is multiplied by, times its strength; a: its strength
};
float4 VS(uint id : SV_VertexID) : SV_Position {
  float2 p = float2((id << 1) & 2, id & 2);
  return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PS(float4 at : SV_Position) : SV_Target {
  float2 uv = 0.5 + (at.xy * place.zw - 0.5) * place.xy;
  if (any(uv < 0) || any(uv > 1)) return 0;
  return picture.SampleLevel(samplerLinearClamp, uv, 0) * tint;
}
)hlsl";
    gfx::PipelineDesc bd = pd;
    bd.name = "the host's picture over the window";
    bd.vertexSource = bd.pixelSource = kBackdrop;
    m.backdropPipeline = m.device->CreatePipeline(bd, error);
    if (!m.backdropPipeline) return false;
  }
  return true;
}

bool WorldPicture::Open(const moho::Vfs* vfs, const std::string& mapPath, std::string* error) {
  Impl& m = *impl_;
  m.vfs = vfs;
  if (!m.MakeDevice(error)) return false;
  // (in the host's window with no map: no world at all, only the interface shown - the menu's)
  if (m.HostShows() && mapPath.empty()) return true;
  // (the surfaces' shaders built to trace rays, for reflections and the small lights' shadows, where the device can:
  // World::rayReflections, rayLightShadows)
  gRayShaders = (m.rayReflections || m.rayTracing > 0) && m.device->RayTracing();
  if (std::getenv("MOHO64_OPEN_AS_SWAPPED")) {  // (checks without a window: the world drawn through its loading device, as one opened behind is)
    m.worldDevice = std::make_unique<LoadingDevice>(m.device.get());
    m.worldDevice->Live();
  }
  m.world = std::make_unique<World>(m.worldDevice ? static_cast<gfx::Device*>(m.worldDevice.get()) : m.device.get(), vfs);
  m.world->water.aheadLater = true;  // [firstwater]
  m.world->textures.detail = m.textureDetail;
  StreamingFromEnvironment(&m.world->textures, &m.world->models, m.textureStreaming);  // [texstream] [streamon]
  m.world->season = m.season;  // [seasons] (taken in as the map opens)
  m.world->mapOverlay = m.mapOverlay;
  m.world->planetWeather = m.planetWeather;
  m.world->legacyCampaign = legacyCampaignLook;  // [legacycampaign]
  m.world->legacyCore = legacyCoreLook;          // [legacycore]
  Impl::ApplyMapLooksTo(*m.world, m.BundlesNow());  // [newlooks]
  Impl::ApplyBundlesTo(*m.world, m.BundlesNow());  // (the lighting options, as set before Open; held or not)
  if (!m.world->Open(mapPath, World::Options{}, error)) return false;
  m.frames.SetSightGrid(static_cast<float>(m.world->map.width), static_cast<float>(m.world->map.height));
  m.shownPath = mapPath;  // [devicelost]
  m.shownBefore = nullptr;
  return true;
}

// --- [bgload] a map opened behind the one shown ---

bool WorldPicture::BeginMap(const std::string& mapPath, std::function<void(World&)> before) {
  Impl& m = *impl_;
  if (!m.device || !m.vfs || m.load || mapPath.empty()) return false;
  auto load = std::make_unique<Impl::Load>();
  load->path = mapPath;
  load->began = SteadySeconds();
  // (its surfaces' shaders built to trace rays as Open would build them now; the world shown keeps its own: gRayShadersHere)
  load->rays = (m.rayReflections || m.rayTracing > 0) && m.device->RayTracing();
  load->device = std::make_unique<LoadingDevice>(m.device.get());
  load->before = before;  // [devicelost] (kept with the map: RecoverDevice opens it again)
  Impl::Load* l = load.get();
  // (all of it on the loading thread, the world's making too: its parts' making took half a second on the frames' thread;
  // `before` there as well; the picture's settings as they are now)
  l->thread = std::thread([l, vfs = m.vfs, detail = m.textureDetail, streamOption = m.textureStreaming, season = m.season, overlay = m.mapOverlay, legacy = legacyCampaignLook, legacyCore = legacyCoreLook, bundles = m.BundlesNow(), before = std::move(before)] {
    gRayShadersHere = l->rays ? 1 : 0;
    l->world = std::make_unique<World>(l->device.get(), vfs);
    World& w = *l->world;
    w.water.aheadLater = true;  // [firstwater]
    w.textures.detail = detail;
    StreamingFromEnvironment(&w.textures, &w.models, streamOption);  // [texstream] [streamon]
    w.season = season;
    w.mapOverlay = overlay;
    w.legacyCampaign = legacy;  // [legacycampaign] (as it was when the map was begun)
    w.legacyCore = legacyCore;  // [legacycore] (likewise)
    Impl::ApplyMapLooksTo(w, bundles);  // [newlooks]
    Impl::ApplyBundlesTo(w, bundles);  // (the lighting options, as set when it was begun)
    if (before) before(w);
    std::string error;
    l->ok = w.Open(l->path, World::Options{}, &error);
    l->error = std::move(error);
    l->opened = SteadySeconds();
    l->openDone.store(true, std::memory_order_release);
    if (l->ok) Impl::WarmBehind(*l);  // [warmtarget] (its warm frames recorded here, as the frames' thread asks for them)
    l->finished.store(true, std::memory_order_release);
  });
  m.load = std::move(load);
  return true;
}

void WorldPicture::HoldLooks(bool on) {
  impl_->holdLooks = on;
  if (!on) impl_->ApplyBundles();
}

bool WorldPicture::MapReady() const {
  const Impl& m = *impl_;
  const Impl::Load* l = m.load.get();
  return l && !l->cancelled && l->finished.load(std::memory_order_acquire) && l->ok && l->warmed && !l->device->Waiting() &&
         m.device->BackgroundPipelinesWaiting() == 0 && l->sessionDone.load(std::memory_order_acquire);  // ([session])
}

bool WorldPicture::MapFailed(std::string* error) const {
  const Impl::Load* l = impl_->load.get();
  if (!l || !l->finished.load(std::memory_order_acquire) || l->ok) return false;
  if (error) *error = l->error;
  return true;
}

void WorldPicture::CancelMap() {
  Impl& m = *impl_;
  if (!m.load) return;
  m.load->cancelled = true;
  Impl::Abandon(*m.load);  // [warmtarget]
  m.sessionArmies.reset();  // [session]
  if (!m.heldProps.empty()) m.frames.HoldPropEvents(&m.heldProps);  // [session] (the world shown's next beat has them)
  if (!m.heldEffects.empty()) m.frames.HoldEffectEvents(&m.heldEffects);  // [deposits] (and these)
  m.cancelled.push_back(std::move(m.load));  // (let go of by ServiceLoads once its opening is done; another may begin now)
}

// [letgo] (world_picture.h)
bool WorldPicture::LetGoOfWorld() {
  Impl& m = *impl_;
  if (m.photo.on) return false;
  if (!m.world) return true;
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  m.EndShownWarming(true);  // [takewarm]
  std::unique_ptr<World> old = std::move(m.world);
  std::unique_ptr<LoadingDevice> oldDevice = std::move(m.worldDevice);
  m.ForgetWorld();  // (the views' pictures let go of while the world they drew is still there, as SwapMap does)
  m.shownPath.clear();  // [devicelost] (no world to open again on a new device)
  m.shownBefore = {};
  m.sessionArmies.reset();  // [session] (a reading of the game shown, which GameStarted would take: none now)
  if (!m.device->Lost()) m.device->SetPhotoWindow(-1, -1);  // (the minimap's picture the device keeps: let go of; a warm frame makes it again)
  m.LetGo(std::move(old), std::move(oldDevice));
  return true;
}

void WorldPicture::SetLoadBudget(float ms, bool wait) { impl_->loadBudgetMs = std::max(ms, 0.0f), impl_->loadWaits = wait; }

WorldPicture::LoadNumbers WorldPicture::LastLoadNumbers() const { return impl_->loadNumbers; }

bool WorldPicture::SwapMap() {
  Impl& m = *impl_;
  if (!MapReady() || m.photo.on) return false;
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen; that Draw prepares the new world's)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  m.EndShownWarming(true);  // [takewarm]
  std::unique_ptr<Impl::Load> load = std::move(m.load);
  load->thread.join();
  if (load->session.joinable()) load->session.join();  // [session] (done: MapReady)
  if (!load->ready) load->ready = SteadySeconds();
  const LoadingDevice::Numbers n = load->device->TakeNumbers();
  m.loadNumbers.openSeconds = load->opened - load->began;
  m.loadNumbers.readySeconds = load->ready - load->began;
  m.loadNumbers.asks = n.asks;
  m.loadNumbers.longestServiceMs = n.longestMs;
  m.loadNumbers.serviceMs = n.totalMs;
  m.loadNumbers.warmFrames = load->warmFrames;
  m.loadNumbers.warmLongestMs = load->warmLongestMs;
  std::unique_ptr<World> old = std::move(m.world);
  std::unique_ptr<LoadingDevice> oldDevice = std::move(m.worldDevice);
  m.world = std::move(load->world);
  m.world->planetWeather = m.planetWeather;  // [planetair]
  m.worldDevice = std::move(load->device);
  m.worldDevice->Live();
  gRayShaders = load->rays;  // (the frames' thread's, for the world shown now: World::Begin, what it builds later)
  World& w = *m.world;
  if (old) {  // the world's switches WorldPicture sets, as they were
    w.lifeBars = old->lifeBars;
    w.workBars = old->workBars;
    w.unexplored = old->unexplored;
    w.iconsOn = old->iconsOn;
    w.selectionMarks = old->selectionMarks;
    w.orders.lineScale = old->orders.lineScale;
    w.orders.curveSmoothness = old->orders.curveSmoothness;
    w.orders.curveSegments = old->orders.curveSegments;
    w.orders.markMinPixels = old->orders.markMinPixels;
    w.orders.markMaxPixels = old->orders.markMaxPixels;
  }
  // [devicelost] (a recovery's swap: the same map again for the same game - the looks held for a map opening behind stay
  // held for it, the beats and what was read of the game stay, RecoverDevice)
  if (!m.recovering) m.holdLooks = false;  // [ui 39] (the looks held for this map: laid on now)
  m.ApplyBundles();  // (as set now: they may have changed while it opened)
  w.lens = m.lens;
  m.shownPath = load->path;  // [devicelost]
  m.shownBefore = std::move(load->before);
  m.ForgetWorld(m.recovering);
  if (!m.recovering) {
    if (!m.heldProps.empty()) m.frames.HoldPropEvents(&m.heldProps);  // [session] (the simulation's first props: the first beat's)
    if (!m.heldEffects.empty()) m.frames.HoldEffectEvents(&m.heldEffects);  // [deposits] (and its first effects: the deposits' marks)
    m.sessionArmies = std::move(load->beatFrames);  // [session] (the game read already: GameStarted takes it)
  }
  m.LetGo(std::move(old), std::move(oldDevice));
  return true;
}

// [restart] (world_picture.h)
bool WorldPicture::RestartMap() {
  Impl& m = *impl_;
  if (!m.world || m.photo.on) return false;
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen; that Draw prepares the new game's)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  m.EndShownWarming(false);  // [takewarm]
  m.world->RestartGame();
  m.ForgetWorld();
  m.sessionArmies.reset();  // (a game read by a swap that GameStarted has not taken: not the new game's)
  if (!m.load) {  // (the events PrepareSession took are the map's being opened behind; with none, there are none to keep)
    m.heldProps.clear();
    m.heldEffects.clear();
  }
  return true;
}

// [takewarm] (world_picture.h)
void WorldPicture::WarmShown(const Camera& camera, float startHour, bool weather) {
  Impl& m = *impl_;
  if (!m.Lost()) m.EndShownWarming(false);
  m.shownWarming = {};
  if (!m.world || !m.worldDevice || m.Lost()) return;
  m.shownWarming.camera = camera;
  m.shownWarming.day = startHour;
  m.shownWarming.weather = weather;
  m.shownWarming.began = SteadySeconds();
  m.shownWarming.on = true;
}

// [settingshold] (world_picture.h)
void WorldPicture::HoldForSettings() {
  Impl& m = *impl_;
  static const bool off = std::getenv("MOHO64_NO_SETTINGS_HOLD") != nullptr;  // (checks: as it was)
  if (off || !m.world || !m.worldDevice || !m.device || m.Lost()) return;
  if (m.hold.on) {
    m.hold.again = true;
    m.hold.last = SteadySeconds();
    return;
  }
  if (!m.worldShown || m.photo.on || m.photoFrame || !m.shownCameraKnown || (m.HostShows() && !m.layerPipeline) || m.shownWarming.on || m.frames.LastTick() == 0) return;
  HitchLog::Scope noted("the picture kept while new settings are made ready");  // [hitches]
  Impl::SettingsHold& h = m.hold;
  if (m.HostShows()) {  // (without a window Draw goes on handing out the last picture it read back)
    const int width = m.device->Width(), height = m.device->Height();
    RenderWorld(m.shownCamera, width, height, m.drawnTick);
    std::vector<uint8_t> shown;
    m.device->EndFrame(&shown, false);
    m.depthIsWindow = true;
    if (m.Lost() || shown.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4) return;
    gfx::TextureDesc td;
    td.width = width;
    td.height = height;
    td.format = gfx::Format::RGBA8;
    td.data = shown.data();
    td.dataSize = shown.size();
    h.picture = m.device->CreateTexture(td);
    if (!h.picture) return;
    h.width = width, h.height = height;
  }
  h.frame = m.frame;
  h.shown = m.lastTick;
  h.playing = m.playingNow;
  h.began = h.last = SteadySeconds();
  h.again = true;  // (HoldStep begins the warming: the settings are not given yet)
  h.on = true;
}
double WorldPicture::SettingsHeld() const { return impl_->hold.on ? SteadySeconds() - impl_->hold.began : 0; }

// A frame of the hold: the world's next warm frame recorded or made, as far as the pipelines are there. False: it is over.
bool WorldPicture::Impl::HoldStep(const Camera& camera, double tick) {
  constexpr double kLongest = 60;     // (seconds: after it the world is drawn whatever is missing)
  constexpr double kFrameShare = 0.03;  // (seconds of warm frames before the held picture is shown again)
  ShownWarming& s = shownWarming;
  const double t0 = SteadySeconds();
  while (device->BackgroundPipelinesWaiting() == 0) {
    if (!s.on) {
      if (!hold.again) {
        EndHold(tick);
        return false;
      }
      hold.again = false;
      s = {};
      s.camera = worldShown ? camera : shownCamera;
      s.began = SteadySeconds();
      s.on = true;
    }
    WarmShownFrame();
    if (Lost()) return true;  // (nothing more is drawn: RecoverDevice lets go of the hold)
    if (SteadySeconds() - t0 > kFrameShare) return true;
  }
  if (t0 - hold.last < kLongest && t0 - hold.began < 2 * kLongest) return true;  // (changes one after the other: no longer than twice)
  printf("render: the new graphics settings were not ready after %.0f s (%d pipelines missing): shown now, waiting for them\n", t0 - hold.began,
         device->BackgroundPipelinesWaiting());
  if (s.recorded) WarmShownReplay(false);
  if (s.on && !Lost()) device->SetPhotoWindow(-1, -1);
  s.on = false;
  EndHold(tick);
  return false;
}

// What the minimap shows goes on meanwhile: the units where the game has them, and what the focus army sees.
void WorldPicture::Impl::KeepKnown(double tick) {
  if (!worldShown || photoFrame || frames.LastTick() == 0) return;
  std::vector<uint8_t> seenNow;
  int cells = 0;
  if (frames.TakeSight(&seenNow, &cells)) {
    seen.swap(seenNow);
    seenCells = cells;
    hold.sight = true;  // (the world's own at the end: EndHold)
    world->sight.Learn(seen, seenCells);
  }
  frames.FrameAt(std::clamp(tick - 1, static_cast<double>(frames.FirstTick()), static_cast<double>(frames.LastTick())), &frame);
  world->Raise(&frame);  // [lift]
  world->Learn(frame, armyColors);  // (others' buildings seen now and not at the end: remembered as they were, or known to be gone)
}

void WorldPicture::Impl::EndHold(double tick) {
  if (hold.sight) world->sight.Set(seen, seenCells);
  const double seconds = SteadySeconds() - hold.began;
  if (seconds > 0.3) {
    printf("render: new graphics settings made ready in %.1f s behind the picture held (%d frames drawn unseen, the longest %.0f ms)\n", seconds,
           shownWarming.numbers.frames, shownWarming.numbers.longestMs);
    fflush(stdout);
    // (what the game said meanwhile: of its effects and hits what lasts, as while the world is not shown: PrepareWorld)
    const double shown = std::clamp(tick - 1, static_cast<double>(frames.FirstTick()), static_cast<double>(frames.LastTick()));
    frames.TakeEffectEvents(&events);
    world->Raise(&events);
    world->effects.QueueHeld(std::move(events), shown);
    events.clear();
    FrameCombat combat;
    frames.TakeCombat(&combat);
  }
  if (hold.picture && !Lost()) device->Destroy(hold.picture);
  hold = {};
}

// The window while it lasts: the picture held (stretched, where the window has another size by now) and the interface.
void WorldPicture::Impl::ShowHold(int width, int height) {
  if (device->Width() != width || device->Height() != height) device->Resize(width, height);
  const float black[4] = {0, 0, 0, 1};
  device->BeginFrame(black);
  if (worldShown) {
    if (hold.width == width && hold.height == height) {
      device->SetPipeline(layerPipeline);  // (its pixels as they are: opaque)
    } else {
      const float whole[8] = {1, 1, 1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), 1, 1, 1, 1};
      device->SetPipeline(backdropPipeline);
      device->SetConstants(1, whole, sizeof whole);
    }
    device->SetTexture(0, hold.picture);
    device->Draw(3);
    device->SetTexture(0, {});
  }
  LayBackdrop(width, height, worldShown);
  LayInterface(width, height);
  device->EndFrame(checkCapture, true);
  checkCapture = nullptr;
}
bool WorldPicture::ShownWarm() const {
  const Impl& m = *impl_;
  if (m.Lost()) return true;  // (nothing of it can go on)
  if (m.shownWarming.on) return false;
  return m.shownWarming.numbers.frames == 0 || m.device->BackgroundPipelinesWaiting() == 0;  // (as MapReady: after the 8th frame some may still be made)
}
WorldPicture::WarmNumbers WorldPicture::LastWarmNumbers() const { return impl_->shownWarming.numbers; }

// --- [devicelost] the graphics device lost, and made again (world_picture.h) ---

bool WorldPicture::ShaderCompilerReady(std::string* message) { return gfx::ShaderCompilerReady(message); }  // [nodxc]
void WorldPicture::SetLogSink(void (*sink)(int level, const char* line)) { render::SetLogSink(sink); }  // [logsink]

bool WorldPicture::DeviceLost() const { return impl_->Lost(); }
void WorldPicture::StepLoad() {
  Impl& m = *impl_;
  if (!m.device || m.Lost() || m.world) return;
  m.ServiceLoads(20);
  const float black[4] = {0, 0, 0, 1};
  m.device->BeginFrame(black);
  m.device->EndFrame(nullptr, false);
}
std::string WorldPicture::DeviceLostReason() const { return impl_->device ? impl_->device->LostReason() : impl_->recovery.why; }
bool WorldPicture::LoseDeviceForTest() {
  Impl& m = *impl_;
  if (!m.device && m.recovery.pending) {  // [notice] (the device RecoverDevice makes next: lost after its notice's frame)
    m.loseNextDevice = true;
    return true;
  }
  return m.device && m.device->LoseForTest();
}

// [notice] (world_picture.h)
void WorldPicture::SetRecoveryNotice(const uint32_t* pixels, int width, int height) {
  Impl& m = *impl_;
  if (!pixels || width <= 0 || height <= 0) {
    m.notice.clear();
    m.noticeWidth = m.noticeHeight = 0;
    return;
  }
  m.notice.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height));
  m.noticeWidth = width;
  m.noticeHeight = height;
}

void WorldPicture::CaptureRecoveryNotice(std::vector<uint8_t>* out) { impl_->noticeCapture = out; }

// [notice] One frame for the player, presented by RecoverDevice on the device it has just made, before the map is opened:
// very dark, the notice in its middle. Nothing of a world is needed for it (there is none): the notice is laid into a
// picture of the window's size here, on the processor (its own size, pixel for pixel; made smaller by averaging where it
// does not fit: its colours are multiplied by their alpha already, so averaging them is right), handed to the card as one
// texture and drawn by the interface layer's own pipeline, which the device has from its making.
void WorldPicture::Impl::ShowNotice(WorldPicture::RecoverNumbers* n, double began, std::vector<uint8_t>* capture) {
  const int width = device->Width(), height = device->Height();
  if (!HostShows() || notice.empty() || !layerPipeline || width <= 0 || height <= 0) return;
  std::vector<uint32_t> frame(static_cast<size_t>(width) * static_cast<size_t>(height), 0u);
  int drawnWidth = noticeWidth, drawnHeight = noticeHeight;
  if (noticeWidth <= width && noticeHeight <= height) {
    const int x0 = (width - noticeWidth) / 2, y0 = (height - noticeHeight) / 2;
    for (int y = 0; y < noticeHeight; ++y)
      std::copy_n(notice.data() + static_cast<size_t>(y) * static_cast<size_t>(noticeWidth), noticeWidth,
                  frame.data() + static_cast<size_t>(y0 + y) * static_cast<size_t>(width) + static_cast<size_t>(x0));
  } else {
    const double share = std::min(static_cast<double>(width) / noticeWidth, static_cast<double>(height) / noticeHeight);
    drawnWidth = std::clamp(static_cast<int>(noticeWidth * share), 1, width);
    drawnHeight = std::clamp(static_cast<int>(noticeHeight * share), 1, height);
    const int x0 = (width - drawnWidth) / 2, y0 = (height - drawnHeight) / 2;
    for (int y = 0; y < drawnHeight; ++y) {
      const int sy0 = static_cast<int>(static_cast<int64_t>(y) * noticeHeight / drawnHeight);
      const int sy1 = std::max(sy0 + 1, static_cast<int>(static_cast<int64_t>(y + 1) * noticeHeight / drawnHeight));
      for (int x = 0; x < drawnWidth; ++x) {
        const int sx0 = static_cast<int>(static_cast<int64_t>(x) * noticeWidth / drawnWidth);
        const int sx1 = std::max(sx0 + 1, static_cast<int>(static_cast<int64_t>(x + 1) * noticeWidth / drawnWidth));
        uint64_t sum[4] = {0, 0, 0, 0};
        for (int sy = sy0; sy < sy1; ++sy)
          for (int sx = sx0; sx < sx1; ++sx) {
            const uint32_t p = notice[static_cast<size_t>(sy) * static_cast<size_t>(noticeWidth) + static_cast<size_t>(sx)];
            for (int k = 0; k < 4; ++k) sum[k] += (p >> (8 * k)) & 0xffu;
          }
        const uint64_t count = static_cast<uint64_t>(sy1 - sy0) * static_cast<uint64_t>(sx1 - sx0);
        uint32_t p = 0;
        for (int k = 0; k < 4; ++k) p |= static_cast<uint32_t>((sum[k] + count / 2) / count) << (8 * k);
        frame[static_cast<size_t>(y0 + y) * static_cast<size_t>(width) + static_cast<size_t>(x0 + x)] = p;
      }
    }
  }
  gfx::TextureDesc td;
  td.width = width;
  td.height = height;
  td.format = gfx::Format::BGRA8;  // (0xAARRGGBB as bytes in memory: blue, green, red, alpha)
  td.data = frame.data();
  td.dataSize = frame.size() * 4;
  const gfx::Texture picture = device->CreateTexture(td);
  if (!picture) return;
  const float dark[4] = {0.012f, 0.014f, 0.020f, 1};
  device->BeginFrame(dark);
  device->SetPipeline(layerPipeline);
  device->SetTexture(0, picture);
  device->Draw(3);
  device->EndFrame(capture, true);
  device->Destroy(picture);
  if (device->Lost()) return;  // (the caller sees it: nothing was shown for certain)
  n->noticeSeconds = SteadySeconds() - began;
  n->noticeWidth = drawnWidth;
  n->noticeHeight = drawnHeight;
  printf("render: the recovery's notice shown %.2f s after RecoverDevice began (%dx%d of the notice's %dx%d pixels in the middle of the window's %dx%d)\n",
         n->noticeSeconds, drawnWidth, drawnHeight, noticeWidth, noticeHeight, width, height);
}
WorldPicture::RecoverNumbers WorldPicture::LastRecoverNumbers() const { return impl_->recoverNumbers; }

bool WorldPicture::LetGoOfLostDevice() {
  Impl& m = *impl_;
  if (!m.device || m.recovery.pending) return m.recovery.pending;
  m.LetGoForRecovery();
  return true;
}

// [devicelost] The first half of a recovery (RecoverDevice, LetGoOfLostDevice): what the picture keeps of the game and of
// a map opening behind taken from the worlds' own memory, then everything on the device let go of, and the device.
void WorldPicture::Impl::LetGoForRecovery() {
  Impl& m = *this;
  Recovery& r = m.recovery;
  r = Impl::Recovery{};
  r.why = m.device->LostReason();

  // 1. what is kept of the world shown (its own memory: nothing of the device is asked), and of a map opening behind
  if (m.photo.worker.joinable()) m.photo.worker.join();  // (a photo being made: dropped, its frames were the old device's)
  m.photo.on = m.photo.assembling = m.photo.done = m.photo.held = m.photo.frameKept = false;
  m.photo.ready.store(false);
  m.photo.heldPicture = {};
  m.photo.drawn.clear();
  m.photoFrame = false;
  m.prepared = false;  // (a frame LifeBarAnchors began: gone with the device)
  m.EndShownWarming(true);  // [takewarm]
  r.kept = std::make_shared<World::Kept>();
  r.hadWorld = m.world && m.world->HaveMap() && !m.shownPath.empty();
  r.tick = static_cast<uint32_t>(std::max(m.lastTick, 0.0));
  if (r.hadWorld) m.world->Keep(r.kept.get(), r.tick);
  r.path = m.shownPath;
  r.before = m.shownBefore;
  // [legacycampaign] the shown world opened again in the look it was opened in, not legacyCampaignLook as it is now (set
  // meanwhile for the next map: BeginMap reads it, and `before` runs after that)
  if (r.hadWorld) r.before = [legacy = m.world->legacyCampaign, core = m.world->legacyCore, was = m.shownBefore](World& w) {
    w.legacyCampaign = legacy;
    w.legacyCore = core;  // [legacycore]
    if (was) was(w);
  };
  Impl::Recovery::Behind& behind = r.behind;
  if (m.load) {
    behind.on = true;
    behind.path = m.load->path;
    behind.before = m.load->before;
    behind.cameraGiven = m.load->cameraGiven;
    behind.camera = m.load->camera;
    behind.loadDay = m.load->loadDay;
    behind.loadWeather = m.load->loadWeather;
    // (not wanted as it is: finished and let go of below. Not CancelMap: what PrepareSession took of the game - its first
    // props' and effects' events - stays held for the same map begun again)
    m.load->cancelled = true;
    Impl::Abandon(*m.load);
    m.cancelled.push_back(std::move(m.load));
  }

  // 2. everything on the old device let go of, as when a picture goes, and then the device
  m.sides.clear();
  m.sideKinds.clear();
  m.mapSide.reset();
  m.viewLayer.reset();
  m.viewLayerTried = m.viewLayerOk = false;
  m.focus.reset();
  m.LetGo(std::move(m.world), std::move(m.worldDevice));
  while (!m.cancelled.empty() || !m.going.empty()) {
    m.ServiceLoads(-1);
    if (!m.cancelled.empty() || !m.going.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  // (the picture's own on the device: the handles mean nothing on the next one, which makes them again at need)
  if (m.panels) m.panels(*m.device, 0, 0);  // [panels]
  m.speedTest.DeviceGone();  // [speedtest]
  m.layer = {};
  m.layerPipeline = {};
  m.layerMadeWidth = m.layerMadeHeight = 0;
  m.dirtyW = m.dirtyH = 0;
  m.backdrop = {};
  m.backdropPipeline = {};
  m.backdropMadeWidth = m.backdropMadeHeight = 0;
  m.head2.window = 0;
  m.head2.picture = {};
  m.head2.layer = {};
  m.head2.pictureWidth = m.head2.pictureHeight = m.head2.layerMadeWidth = m.head2.layerMadeHeight = 0;
  m.head2.asked = m.head2.free = m.head2.composed = m.head2.drawnLast = false;
  m.checkCapture = nullptr;
  m.depthIsWindow = false;
  m.device.reset();
  r.pending = true;
}

// The cheapest sound way: nothing of the old device's is mended. Every world and everything else made on it is let go of
// by the ways a picture's end uses (the loading threads finished, what they ask of this thread done, the worlds destroyed
// on their own threads: all of it right on a lost device, whose calls do nothing), the device made again on the same
// window, and the map shown opened again by the way every map is opened behind (BeginMap: its own LoadingDevice, its
// warm frames, so that the world is let go of later as any other). What the simulation told the old world once only
// comes from that world's own memory (World::Keep, Give); the beats and all the picture's settings were never on the
// device and stay where they are.
bool WorldPicture::RecoverDevice(std::string* error) {
  Impl& m = *impl_;
  std::string unused;
  if (!error) error = &unused;
  error->clear();
  Impl::Recovery& r = m.recovery;
  // ([notice] CaptureRecoveryNotice's place, taken by this call whether or not it gets as far as the notice: never left
  // behind for a later call, when the caller's vector may be gone)
  std::vector<uint8_t>* const noticeCapture = m.noticeCapture;
  m.noticeCapture = nullptr;
  if (noticeCapture) noticeCapture->clear();
  if ((!m.device && !r.pending) || !m.vfs) {
    *error = "the picture is not open";
    return false;
  }
  const double t0 = SteadySeconds();
  m.recoverNumbers = RecoverNumbers{};
  RecoverNumbers& n = m.recoverNumbers;
  if (!r.pending) m.LetGoForRecovery();  // (not when an earlier call got this far: what it kept is still held)
  const std::shared_ptr<World::Kept> kept = r.kept;
  const bool hadWorld = r.hadWorld;
  const uint32_t tick = r.tick;
  const std::string shownPath = r.path, why = r.why;
  const std::function<void(World&)> shownBefore = r.before;
  const Impl::Recovery::Behind behind = r.behind;
  n.props = static_cast<int>(kept->props.size());
  n.effects = static_cast<int>(kept->effects.size());
  n.scars = static_cast<int>(kept->scars.size());  // [settled]
  n.looks = static_cast<int>(kept->looks.size());
  n.groundChanged = !kept->heights.empty();

  // 3. the device again, on the same window (after a driver's reset the card may not be back at once: tried for ten seconds)
  const double from = SteadySeconds();
  for (;;) {
    ++n.deviceTries;
    std::string problem;
    const bool waiting = m.asAsked && SteadySeconds() - from < 7;
    m.waitForAsked = waiting;  // [cardlist] (the card asked for may be back a moment later than the other one: no hop to that at once)
    const bool again = m.MakeDevice(&problem);
    m.waitForAsked = false;
    if (again && m.device && !m.device->Lost()) {
      // [speedtest] (a result stays only where it is the same card with the same driver still)
      if (!m.cardSpeedText.empty() && !m.cardSpeed.FromText(m.cardSpeedText, m.CardName())) m.cardSpeed = {}, m.cardSpeedText.clear();
      break;
    }
    m.device.reset();
    // (no waiting where waiting cannot help: another picture of the program still holds the lost device)
    // ([cardlist] nor is it given up before the automatic choice had its try)
    if ((SteadySeconds() - t0 > 10 && !waiting) || problem.find("still held by this program") != std::string::npos) {
      *error = "no graphics device could be made again: " + problem;
      // (the picture stays lost, DeviceLost: what was kept of the game is held for the next call)
      fprintf(stderr, "render: the graphics device was lost (%s) and %s\n", why.c_str(), error->c_str());
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
  n.deviceSeconds = SteadySeconds() - t0;
  const Impl::Recovery held = r;  // ([notice] for a second loss before the map is back: lostAgain)
  r = Impl::Recovery{};  // (the device is there: what was held is in this call's hands)
  // [notice] The new device lost before the world is back (a card that is still in trouble, or LoseDeviceForTest's switch):
  // everything begun on it is let go of and it too, as the first was, and what the first letting go kept of the game is
  // held again (the worlds of this call had nothing of their own to keep). The picture stays lost and the call fails, as
  // when no device could be made: the host's next RecoverDevice starts from the same kept game. The program holds no lost
  // device when that one makes its own.
  const auto lostAgain = [&] {
    const std::string reason = m.device->LostReason();
    m.LetGoForRecovery();
    r.hadWorld = held.hadWorld;
    r.path = held.path;
    r.before = held.before;
    r.kept = held.kept;
    r.tick = held.tick;
    r.behind = held.behind;
    r.why = reason;
    *error = "the new graphics device was lost before the picture was back (" + reason + "); what was kept of the game is held: call RecoverDevice again";
    fprintf(stderr, "render: %s\n", error->c_str());
    n.seconds = SteadySeconds() - t0;
    return false;
  };

  // 3b. [notice] one frame for the player (SetRecoveryNotice), on the window's picture: before the map, which takes the time
  m.ShowNotice(&n, t0, noticeCapture);
  if (m.loseNextDevice) {  // (checks: LoseDeviceForTest between LetGoOfLostDevice and RecoverDevice)
    m.loseNextDevice = false;
    m.device->LoseForTest();
  }
  if (m.device->Lost()) return lostAgain();

  // 4. the map shown, opened again as one opened behind, given the game, warmed with the game's last frame, and shown
  bool ok = true;
  if (hadWorld) {
    n.world = true;
    if (!BeginMap(shownPath, shownBefore)) {
      *error = "the map could not be begun again";
      ok = false;
    } else {
      Impl::Load* l = m.load.get();
      l->warmClock = static_cast<double>(tick) * 0.1;
      if (m.shownCameraKnown) {
        l->camera = m.shownCamera;
        l->cameraGiven = true;
      }
      if (m.dayStart >= 0) {  // (the hour its frames will have, as PrepareWorld reckons it: the sky made for it unseen)
        const double hours = m.dayLength > 0 ? static_cast<double>(m.dayStart) + static_cast<double>(tick) * 0.1 / static_cast<double>(m.dayLength) * 24.0
                                             : static_cast<double>(m.dayStart);
        l->loadDay = static_cast<float>(std::fmod(hours, 24.0));
        l->loadWeather = m.weather;
      }
      // (the game's last frame for its warm frames, as PrepareSession's first beat: its units' models made unseen)
      if (!m.frame.units.empty() || !m.frame.projectiles.empty()) l->beat = std::make_unique<Frame>(m.frame);
      l->beatColors = m.armyColors;
      const uint32_t seed = m.frames.Seed();
      l->sessionDone.store(false, std::memory_order_release);
      l->session = std::thread([l, kept, seed] {
        CpuTimes::elsewhere = true;  // (as the loading thread's)
        gRayShadersHere = l->rays ? 1 : 0;
        // (the world is the loading thread's until it is done: opened, and its warm frames recorded)
        while (!l->finished.load(std::memory_order_acquire) && !l->stopSession.load(std::memory_order_acquire))
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (l->ok && !l->stopSession.load(std::memory_order_acquire)) {
          World& w = *l->world;
          if (seed) w.weatherSeed = seed;  // (the game's weather, as the picture's frames give it)
          w.Give(*kept);
          {  // the warm frames again, with what was given: the scenery, the ground, and the game's frame
            std::lock_guard<std::mutex> lock(l->warmLock);
            l->roundFrames = 0;
            l->scenesBuilt = false;
            l->warmed = false;
            l->warm = Impl::Load::Warm::Idle;
          }
          Impl::WarmBehind(*l, true);
          l->beat.reset();
        }
        l->sessionDone.store(true, std::memory_order_release);
      });
      const double began = SteadySeconds();
      double turned = began;
      std::string failed;
      while (!MapReady()) {
        // ([notice] the loss first: a map that fails to open on a lost device has not failed for good. It used to end the
        // call with the picture left without its map)
        if (m.device->Lost()) return lostAgain();
        if (MapFailed(&failed)) {
          *error = "the map could not be opened again: " + failed;
          ok = false;
          break;
        }
        if (SteadySeconds() - began > 300) {
          *error = "the map was not ready again after five minutes";
          ok = false;
          break;
        }
        m.ServiceLoads(20);  // (what the opening asks of this thread, and its warm frames: no frame of the window's between)
        // (a frame of the device's every 10 ms, unseen: its uploads go to the card as they come and their staging memory comes
        // free again, as between a game's frames. Without it Vulkan waited two seconds for staging memory in every recovery.)
        if (const double now = SteadySeconds(); now - turned > 0.010 && !m.device->Lost()) {
          turned = now;
          const float black[4] = {0, 0, 0, 1};
          m.device->BeginFrame(black);
          m.device->EndFrame(nullptr, false);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      if (ok) {
        m.recovering = true;
        ok = SwapMap();
        m.recovering = false;
        if (!ok) *error = "the map opened again could not be shown";
      }
      if (ok) {
        if (!m.seen.empty()) m.world->sight.Set(m.seen, m.seenCells);  // (what the focus army sees, as last worked out)
      } else if (m.load) {
        CancelMap();
        m.shownPath.clear();
        m.shownBefore = nullptr;
      }
    }
    n.mapSeconds = SteadySeconds() - t0 - n.deviceSeconds;
  }

  // 5. the map that was being opened behind, begun again
  if (ok && behind.on && m.device->Lost()) return lostAgain();  // (it would be forgotten, and whoever opened it wait for ever)
  if (ok && behind.on) {
    if (BeginMap(behind.path, behind.before)) {
      n.loadBegunAgain = true;
      m.load->cameraGiven = behind.cameraGiven;
      m.load->camera = behind.camera;
      m.load->loadDay = behind.loadDay;
      m.load->loadWeather = behind.loadWeather;
    }
  }
  n.seconds = SteadySeconds() - t0;
  printf("render: the graphics device made again in %.2f s (%s; the device after %.2f s and %d %s, the map %.2f s): %s; carried over: %d props' "
         "states, %d effects' events, %d battle scars, %d blueprints' looks%s%s%s\n",
         n.seconds, why.empty() ? "it was not lost" : why.c_str(), n.deviceSeconds, n.deviceTries, n.deviceTries == 1 ? "try" : "tries", n.mapSeconds,
         !hadWorld ? "no map was shown" : ok ? shownPath.c_str() : error->c_str(), n.props, n.effects, n.scars, n.looks, n.groundChanged ? ", the ground as the game laid it" : "",
         n.loadBegunAgain ? "; the map opening behind begun again" : "", ok ? "" : " (NOT as it was)");
  return ok;
}

void WorldPicture::SetLoadDayAndWeather(float startHour, float dayLengthSeconds, bool weather) {  // [session]
  (void)dayLengthSeconds;  // (the warm frames are drawn at the day's start)
  if (!impl_->load) return;
  impl_->load->loadDay = startHour;
  impl_->load->loadWeather = weather;
}

void WorldPicture::SetLoadCamera(const Camera& camera) {
  if (!impl_->load) return;
  impl_->load->camera = camera;
  impl_->load->cameraGiven = true;
}

// The map opened behind drawn once, unseen, between two frames of the world shown: into the device's photo picture at
// the window's size, as a photo is (World::photo: nothing of the window's frames before or after touched, no frame
// generation), by the camera it will first be shown by, with the picture's settings as its frames will have them. What
// its first frame makes is made in it (the ground cover's and the ground's pictures, the shadows' maps, ...); its pipelines
// are asked for in the background and what they draw left out meanwhile (LoadingDevice::SetWarming), and it is drawn
// again once they are made, until a warm frame asks for none and finds all made (at most 8). Then it is ready.
// [warmtarget] The world's part of it (Begin and Render) runs on the loading thread, recorded (WarmBehind): what it makes
// for the first time is made the way the world's opening makes it (the slow halves there, the rest asked of this thread a
// share each frame); this thread then makes the frame from the recording (LoadingDevice::Replay), the calls' own time.

// The frames' thread: the next warm frame asked of the loading thread, with the picture's settings as PrepareWorld gives
// them to the world shown (with l.warmLock held).
void WorldPicture::Impl::AskWarm(Load& l) {
  Load::WarmSetup& s = l.setup;
  const bool begun = s.otherLook;  // (said once: what its first warm frame makes would be counted against its second)
  s.otherLook = false;
  if (!l.otherLookDone && l.warmClock == 0 && l.world->look == Look::Original) {  // (the loading thread waits for this: the world is still)
    uint64_t budget = 0, used = 0;
    // (what it makes, 1.0 GB on SETONS_R with every look on, 2026-12-30, and the gigabyte World's making ahead of units asks for)
    s.otherLook = begun || !device->MemoryBudget(&budget, &used) || budget == 0 || used + (uint64_t{9} << 28) < budget / 100 * 85;
  }
  if (!s.otherLook) l.otherLookDone = true;
  s.camera = l.camera;
  s.cameraGiven = l.cameraGiven;
  s.width = device->Width();
  s.height = device->Height();
  s.bundles = BundlesNow();
  s.focusArmy = focusArmy;
  s.allies = allies;
  s.lifeBarsOnEnemies = lifeBarsOnEnemies;
  s.alliesPauseMarks = alliesPauseMarks;
  s.reloadBarsAlways = reloadBarsAlways;
  s.shotIcons = shotIcons;  // [projicons]
  s.iconBlink[0] = iconBlink[0], s.iconBlink[1] = iconBlink[1];  // [hitblink]
  s.wrecksOnceSeen = wrecksOnceSeen;
  s.wreckPoses = wreckPoses;  // [wreckpose]
  s.strongWaterMirror = strongWaterMirror;  // [seamirror]
  s.snowBake = snowBake;  // [snowswitch]
  s.smokeEdgeFade = smokeEdgeFade;  // [cardfade]
  s.lightGroups = lightGroups;  // [lightgroups]
  s.layersCut = layersCut;  // [layercut]
  s.groundAniso = groundAniso;  // [faraniso]
  s.particlesKept = particlesKept;  // [keepdefault]
  s.remasteredEffects = remasteredEffects;
  s.effectsQuality = effectsQuality;
  s.upscale = upscale;
  s.temporalUpscale = temporalUpscale;
  s.lens = lens;
  s.dayStart = l.loadDay >= 0 ? l.loadDay : dayStart;  // ([session] the game's, where given)
  s.weather = l.loadDay >= 0 ? l.loadWeather : weather;
  l.warm = Load::Warm::Asked;
  // (the device's photo picture made now, at the window's size, and kept for the warm frame: its two pictures took a 4K
  // warm frame 2.4 ms more; between frames, and not while a photo is being made, as ServiceLoads asks)
  if (!prepared && l.warmFrames == 0 && device->SetPhotoWindow(s.width, s.height)) device->SetPhotoWindow(0, 0);
}

// The loading thread, once the map is open: each warm frame the frames' thread asks for, recorded (the world is this
// thread's alone until it is shown), until one is warm or the load is not wanted.
void WorldPicture::Impl::WarmBehind(Load& l, bool withBeat) {
  CpuTimes::elsewhere = true;  // (its parts are not the frames' thread's)
  World& w = *l.world;
  // [session] (withBeat: the session's first beat drawn in them; its props laid first, as the game's first beat lays them)
  if (withBeat && !l.beatProps.empty()) w.AddPropEvents(l.beatProps);
  for (;;) {
    Load::WarmSetup s;
    {
      std::unique_lock<std::mutex> lock(l.warmLock);
      l.warmCv.wait(lock, [&] { return l.warm == Load::Warm::Asked || l.warmed || l.abandon; });
      if (l.warmed || l.abandon) return;
      s = l.setup;
    }
    Camera camera = s.camera;
    if (!s.cameraGiven) {  // (over the map's middle, as a game's camera starts)
      camera = Camera{};
      camera.target = {static_cast<float>(w.map.width) * 0.5f, 0, static_cast<float>(w.map.height) * 0.5f};
      camera.target.y = w.GroundHeight(camera.target.x, camera.target.z);
      camera.distance = std::max(60.0f, 0.35f * static_cast<float>(std::min(w.map.width, w.map.height)));
    }
    ApplyMapLooksTo(w, s.bundles);  // [newlooks]
    ApplyBundlesTo(w, s.bundles);
    w.focusArmy = s.focusArmy > 0 ? s.focusArmy - 1 : -1;
    w.alliedArmies = s.allies;
    w.lifeBarsOnEnemies = s.lifeBarsOnEnemies;
    w.pauseMarksOnAllies = s.alliesPauseMarks;
    w.reloadBarsAlways = s.reloadBarsAlways;
    w.icons.shots = s.shotIcons;  // [projicons]
    w.icons.blinkSeconds = s.iconBlink[0], w.icons.blinkRate = s.iconBlink[1];  // [hitblink]
    w.wrecksOnceSeen = s.wrecksOnceSeen;
    w.wreckPoses = s.wreckPoses;  // [wreckpose]
    w.water.strongMirror = s.strongWaterMirror;  // [seamirror]
    w.terrain.snowBake = s.snowBake ? kSnowBakeTexels : 0;  // [snowswitch]
    w.cardFade = s.smokeEdgeFade ? kSmokeEdgeFade : 0;  // [cardfade]
    w.rayLightGroups = s.lightGroups ? kLightGroupShare : 0;  // [lightgroups]
    w.layersCut = s.layersCut;  // [layercut]
    w.groundAniso = s.groundAniso;  // [faraniso]
    w.particles.keepOnCard = s.particlesKept;  // [keepdefault]
    w.effectsLook = s.remasteredEffects ? World::EffectsLook::Remastered : World::EffectsLook::Original;
    w.effectsQuality = s.effectsQuality;
    w.upscale = s.upscale;
    w.temporalUpscale = s.temporalUpscale;
    w.lens = s.lens;
    if (s.dayStart >= 0) {
      w.timeOfDay = s.dayStart;
      w.weatherAuto = s.weather;
    }
    const Look own = w.look;
    if (s.otherLook) w.look = Look::Modern;  // [edgelive]
    l.device->BeginRecording();
    w.photo = true;
    w.Begin(camera, s.width, s.height, static_cast<float>(l.warmClock), l.warmClock);  // ([devicelost] 0 but for a map opened again in a game)
    if (withBeat && l.beat) {  // [session]
      w.warmAll = true;
      w.AddFrame(*l.beat, l.beatColors);
    }
    w.Render();
    w.look = own;
    w.warmAll = false;
    w.photo = false;
    w.cameraCut = true;  // (its first frame shown keeps nothing of these)
    l.device->EndRecording();
    {
      std::lock_guard<std::mutex> lock(l.warmLock);
      l.warm = Load::Warm::Recorded;
    }
  }
}

void WorldPicture::Impl::Abandon(Load& l) {
  {
    std::lock_guard<std::mutex> lock(l.warmLock);
    l.abandon = true;
  }
  l.stopSession.store(true, std::memory_order_release);  // [session]
  l.warmCv.notify_all();
}

// The frames' thread, between frames: the warm frame recorded behind, made.
void WorldPicture::Impl::WarmFrame(Load& l) {
  const double t0 = SteadySeconds();
  const int width = l.setup.width, height = l.setup.height;  // (as it was recorded; written by this thread alone)
  bool warmed = false;
  // (the first: its ray-traced scene built in a frame of its own - 5 ms of a 4K warm frame on Direct3D 12 -, the warm frame
  // itself the next, where building it again is quick)
  if (!l.scenesBuilt && l.device->RecordedScenes()) {
    l.scenesBuilt = true;
    const float clear[4] = {0, 0, 0, 1};
    if (device->SetPhotoWindow(width, height)) {
      device->BeginFrame(clear);
      l.device->ReplayScenes();
      device->EndFrame(nullptr, false);
      device->SetPhotoWindow(0, 0);
      depthIsWindow = false;
      l.warmLongestMs = std::max(l.warmLongestMs, (SteadySeconds() - t0) * 1000.0);  // (counted with the warm frames)
      return;
    }
  }
  l.scenesBuilt = true;
  if (!device->SetPhotoWindow(width, height)) {  // (the device cannot: shown unwarmed)
    l.device->DropRecording();
    warmed = true;
  } else {
    l.device->SetWarming(true);
    const float clear[4] = {0.05f, 0.06f, 0.08f, 1};
    device->BeginFrame(clear);
    l.device->Replay();
    device->EndFrame(nullptr, false);
    l.device->SetWarming(false);
    int asked = 0, notMade = 0;
    l.device->TakeWarmth(&asked, &notMade);
    ++l.warmFrames;
    ++l.roundFrames;  // ([session] a round of its own after the session's models)
    warmed = (asked == 0 && notMade == 0) || l.roundFrames >= (l.setup.otherLook ? 24 : 8);
    if (warmed && l.setup.otherLook) {  // [edgelive] (now in the look it is shown in)
      l.otherLookDone = true;
      l.scenesBuilt = false;
      l.roundFrames = 0;
      warmed = false;
    }
    device->SetPhotoWindow(warmed ? -1 : 0, warmed ? -1 : 0);  // (its picture let go of after the last)
    depthIsWindow = false;  // (the scene's depth there is the warm frame's: FocusAt reads the world shown's)
    l.warmLongestMs = std::max(l.warmLongestMs, (SteadySeconds() - t0) * 1000.0);
  }
  {
    std::lock_guard<std::mutex> lock(l.warmLock);
    l.warmed = warmed;
    l.warm = Load::Warm::Idle;  // (the next asked for by the next ServiceLoads, where it is not warm yet)
  }
  l.warmCv.notify_all();
}

// [takewarm] The world shown drawn unseen (WarmShown), between frames, as a map opened behind is: first recorded (here: the
// world is this thread's; what it makes for the first time made, its pipelines asked for in the background), then, once
// the device has made those, made from the recording in a frame of its own (WarmShownReplay), so that nothing of it is left
// out: some of what is drawn is drawn once only and read ever after (where the plants stand, the ground's kinds). Warm once
// a frame asked for none and found all made, at most 8 (as a map opened behind).
void WorldPicture::Impl::WarmShownFrame() {
  ShownWarming& s = shownWarming;
  if (s.recorded) {
    WarmShownReplay(true);
    return;
  }
  HitchLog::Scope noted("a warm frame of the world shown, recorded");  // [hitches]
  const double t0 = SteadySeconds();
  s.width = device->Width(), s.height = device->Height();
  if (!world || !worldDevice || !device->SetPhotoWindow(s.width, s.height)) {  // (it cannot be: shown unwarmed)
    s.on = false;
    return;
  }
  device->SetPhotoWindow(0, 0);  // (made, and kept for the frame that shows the recording: as AskWarm)
  World& w = *world;
  GiveSettings(w);
  // (the hour and the weather of the world as they were put back: they are the frames' shown)
  const float was[7] = {w.timeOfDay, w.cloudCover, w.rain, w.snow, w.fog, w.wet, w.snowLying};
  const bool autoWas = w.weatherAuto, photoWas = w.photo;
  if (s.day >= 0) w.timeOfDay = s.day, w.weatherAuto = s.weather;
  const bool withUnits = hold.on && hold.playing, warmAllWas = w.warmAll;  // [settingshold]
  const World::Picking picking = w.KeepPicking();  // (what the host asks of the last frame shown is still answered by that one)
  worldDevice->BeginRecording(true);
  w.photo = true;
  w.warmAll = warmAllWas || hold.on;
  w.warmAtShare = hold.on;  // (else a full set of its pictures beside the smaller one shown, on the card until the replay)
  w.Begin(Lifted(s.camera), s.width, s.height, static_cast<float>(lastTick * 0.1), lastTick * 0.1);
  if (withUnits) w.AddFrame(hold.frame, armyColors);
  w.Render();
  w.warmAll = warmAllWas;
  w.warmAtShare = false;
  worldDevice->EndRecording();
  w.RestorePicking(picking);
  w.photo = photoWas;
  w.timeOfDay = was[0], w.cloudCover = was[1], w.rain = was[2], w.snow = was[3], w.fog = was[4], w.wet = was[5], w.snowLying = was[6];
  w.weatherAuto = autoWas;
  w.cameraCut = true;  // (its next frame shown keeps nothing of these)
  s.recorded = true;
  s.numbers.longestMs = std::max(s.numbers.longestMs, (SteadySeconds() - t0) * 1000.0);
}

// The frame recorded, made. `warming` false: ended early (a world about to be shown or started over), its pipelines waited for.
void WorldPicture::Impl::WarmShownReplay(bool warming) {
  ShownWarming& s = shownWarming;
  if (!s.recorded) return;
  s.recorded = false;
  const double t0 = SteadySeconds();
  if (!world || !worldDevice) return;
  if (prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen; that Draw prepares its own)
    device->EndFrame(nullptr, false);
    prepared = false;
  }
  device->SetPhotoWindow(s.width, s.height);  // (where it cannot: into the window's own picture, not presented; never dropped)
  worldDevice->SetWarming(warming);
  const float clear[4] = {0.05f, 0.06f, 0.08f, 1};
  device->BeginFrame(clear);
  worldDevice->Replay();
  device->EndFrame(nullptr, false);
  worldDevice->SetWarming(false);
  int asked = 0, notMade = 0;
  worldDevice->TakeWarmth(&asked, &notMade);
  ++s.numbers.frames;
  const bool warm = !warming || (asked == 0 && notMade == 0) || s.numbers.frames >= 8;
  device->SetPhotoWindow(warm ? -1 : 0, warm ? -1 : 0);  // (its picture let go of after the last)
  depthIsWindow = false;  // (the scene's depth there is this frame's)
  s.numbers.longestMs = std::max(s.numbers.longestMs, (SteadySeconds() - t0) * 1000.0);
  s.numbers.seconds = SteadySeconds() - s.began;
  if (warm) s.on = false;
}

// Ended before it was warm: what was recorded made first (RestartMap: the world goes on), or let go of with its world.
void WorldPicture::Impl::EndShownWarming(bool worldGoes) {
  ShownWarming& s = shownWarming;
  if (s.recorded && !worldGoes && !device->Lost()) WarmShownReplay(false);
  if (s.recorded && worldDevice) worldDevice->DropRecording();
  if (hold.on) {  // [settingshold]
    if (hold.picture && device && !device->Lost()) device->Destroy(hold.picture);
    hold = {};
  }
  if (s.on && device && !device->Lost()) device->SetPhotoWindow(-1, -1);
  s.recorded = s.on = false;
}

// The picture's own of the world shown, begun afresh for another (SwapMap).
void WorldPicture::Impl::ForgetWorld(bool keepGame) {
  // [views] (the views' own pictures and what they kept of their frames are the world before's: let go of while it is
  // still there, through its device, and made afresh for the world now shown)
  sides.clear();
  sideKinds.clear();
  mapSide.reset();  // [minimap]
  if (!keepGame) {  // ([devicelost] not for the same game on a world made anew: its beats, its armies and what was seen stay)
    frames.~SimFrames();  // (the beats of the game before: none; it holds a lock, so it is made anew in its place)
    new (&frames) SimFrames();
    frames.SetFocusArmy(focusArmy);
    if (world) frames.SetSightGrid(static_cast<float>(world->map.width), static_cast<float>(world->map.height));
    frame = Frame{};
    events.clear();
    simArmyColors.clear();
    armyColors.clear();
    lastTick = 0;
    seen.clear();
    seenCells = 0;
  }
  mapGround.clear();
  mapPixels.clear();
  mapWidth = mapHeight = 0;
  mapHour = mapWeather = -100;
  mapWaiting = false;  // ([devicelost] a ground's picture left on a card that is gone)
  std::fill(mapRect, mapRect + 4, 0.0f);
  iconKinds.clear();  // (the old world's icons')
  depthIsWindow = false;
  lightKnown = false;
  lightSteady = 0;
}

// A world no longer shown: one opened behind (its own device in front) destroyed on a thread of its own, what it asks of
// the device done between frames (ServiceLoads), then what it left there let go of; one Open made, here and now, as when
// a picture went.
void WorldPicture::Impl::LetGo(std::unique_ptr<World> old, std::unique_ptr<LoadingDevice> oldDevice) {
  if (!old) return;
  if (!oldDevice) {
    old.reset();
    return;
  }
  oldDevice->Leave();
  auto g = std::make_unique<Going>();
  g->device = std::move(oldDevice);
  g->world = std::move(old);
  Going* p = g.get();
  p->thread = std::thread([p] {
    p->world.reset();
    p->finished.store(true, std::memory_order_release);
  });
  going.push_back(std::move(g));
}

// Between frames (after EndFrame): what the map opening behind and the worlds being let go of ask of the frames' thread,
// for at most `budgetMs` (negative: all there is now); a map not wanted, let go of once it is open; a world gone, what it
// left on the device let go of, and then its device.
void WorldPicture::Impl::ServiceLoads(double budgetMs) {
  if (shownWarming.on && !hold.on && !photo.on && !prepared && budgetMs >= 0 && device->BackgroundPipelinesWaiting() == 0) WarmShownFrame();  // [takewarm]
  if (!load && cancelled.empty() && going.empty()) return;
  HitchLog::Scope noted("what a map opening behind (or a world going) asked of the frames' thread");  // [hitches]
  const bool unbounded = budgetMs < 0;
  double left = budgetMs;
  auto share = [&] { return unbounded ? -1.0 : std::max(left, 0.0); };
  if (load) {
    // (waited for only while nothing else wants the budget's rest: a world going has its turn below)
    left -= load->device->Service(share(), loadWaits && !load->ready && cancelled.empty() && going.empty());
    // open: drawn once or twice unseen (warm frames, one a frame at most), once the pipelines it has asked for are made
    // ([warmtarget] each recorded on the loading thread first: asked for here, made here once recorded)
    if (load->openDone.load(std::memory_order_acquire) && load->ok && !load->warmed && !unbounded && !photo.on) {
      std::unique_lock<std::mutex> lock(load->warmLock);
      if (load->warm == Load::Warm::Idle) {
        AskWarm(*load);
        lock.unlock();
        load->warmCv.notify_all();
      } else if (load->warm == Load::Warm::Recorded && !load->device->Waiting() && !prepared && device->BackgroundPipelinesWaiting() == 0) {
        lock.unlock();
        WarmFrame(*load);
      }
    }
    if (load->finished.load(std::memory_order_acquire) && !load->ready && load->ok && load->warmed && !load->device->Waiting() &&
        device->BackgroundPipelinesWaiting() == 0 && load->sessionDone.load(std::memory_order_acquire))  // ([session])
      load->ready = SteadySeconds();
  }
  for (size_t i = 0; i < cancelled.size();) {  // (maps not wanted: their opening finished, then let go of)
    Load& c = *cancelled[i];
    Abandon(c);  // [warmtarget] (its loading thread records no more warm frames)
    if (!unbounded && left <= 0 && c.device->Waiting()) break;
    left -= c.device->Service(share());
    if (c.finished.load(std::memory_order_acquire) && c.sessionDone.load(std::memory_order_acquire)) {  // ([session] its own too)
      c.thread.join();
      if (c.session.joinable()) c.session.join();
      LetGo(std::move(c.world), std::move(c.device));
      cancelled.erase(cancelled.begin() + static_cast<std::ptrdiff_t>(i));
      continue;
    }
    ++i;
  }
  for (size_t i = 0; i < going.size();) {
    Going& g = *going[i];
    if (!unbounded && left <= 0 && g.device->Waiting()) break;  // (the next frame's turn; one ask a frame went to the map above)
    left -= g.device->Service(share());
    if (!g.leftAsked && g.finished.load(std::memory_order_acquire)) {
      g.thread.join();
      g.device->DestroyLeft();
      g.leftAsked = true;
    }
    if (g.leftAsked && !g.device->Waiting()) {
      going.erase(going.begin() + static_cast<std::ptrdiff_t>(i));
      continue;
    }
    ++i;
  }
}

void WorldPicture::GameStarted(const moho::Sim& sim) {
  Impl& m = *impl_;
  if (m.sessionArmies) {  // [session] (read as the session was prepared, before its first beat: 16 ms at the swap otherwise)
    m.frames.AdoptArmies(*m.sessionArmies);
    m.sessionArmies.reset();
    return;
  }
  m.frames.ReadArmies(sim, *m.vfs);
}

// [session] (world_picture.h) What is read of the simulation is read here, on the host's thread; the models are made on a
// thread of the session's own, once the loading thread is done with the world (opened and warmed), through the map's own
// device (what that asks of the frames' thread served by ServiceLoads, as the opening's is).
bool WorldPicture::PrepareSession(const moho::Sim& sim) {
  Impl& m = *impl_;
  Impl::Load* l = m.load.get();
  if (!l || l->cancelled || l->session.joinable() || (l->finished.load(std::memory_order_acquire) && !l->ok)) return false;
  const double t0 = SteadySeconds();
  std::vector<std::string> unitIds;
  std::vector<BlueprintLook> looks = SimFrames::LooksOf(sim, &unitIds);
  // the units there at the start, and what each kind of them may build (SimFrames::AskBuildable's question)
  std::vector<moho::UnitView> units;
  moho::UnitViews(sim, &units);
  std::vector<std::string> kinds;
  std::unordered_set<std::string> named, asked;
  for (const moho::UnitView& u : units)
    if (!u.dead && !u.blueprint.empty() && named.insert(u.blueprint).second) kinds.push_back(u.blueprint);
  for (const moho::UnitView& u : units) {
    if (u.dead || u.blueprint.empty() || !asked.insert(u.blueprint).second) continue;
    for (const std::string& id : unitIds)
      if (!named.count(id) && moho::UnitMayBuild(sim, u.id, id)) {
        named.insert(id);
        kinds.push_back(id);
      }
  }
  // the props the simulation made as it started (the map's own, and what its scripts added): their events taken (the
  // engine's list is emptied by taking it) and handed back with the first beat (SwapMap: HoldPropEvents)
  std::vector<moho::PropEvent> events;
  moho::PropEvents(const_cast<moho::Sim&>(sim), &events);
  std::vector<std::pair<std::string, std::string>> props;
  std::set<std::pair<std::string, std::string>> seen;
  for (const moho::PropEvent& e : events)
    if (e.kind != moho::PropEvent::Destroy && !e.blueprint.empty() && seen.insert({e.blueprint, e.mesh}).second) props.push_back({e.blueprint, e.mesh});
  // the session's first beat, as the game's first frame will show it (the warm frames after the models draw it)
  auto beatFrames = std::make_unique<SimFrames>();
  auto beat = std::make_unique<Frame>();
  std::vector<FramePropEvent> beatProps;
  {
    beatFrames->SetFocusArmy(m.focusArmy);
    beatFrames->ReadArmies(sim, *m.vfs);
    std::vector<moho::PropEvent> copy = events;
    beatFrames->HoldPropEvents(&copy);
    beatFrames->Beat(sim);
    if (!beatFrames->FrameAt(static_cast<double>(beatFrames->FirstTick()), beat.get())) beat.reset();
    beatFrames->TakePropEvents(&beatProps);
    // [deposits] (the effect events that reading took from the simulation - the engine hands them out once - kept for the
    // first beat of the world shown: without them a menu-launched game had no resource deposits' marks nor their icons)
    std::vector<FrameEffectEvent> beatEffects;
    beatFrames->TakeEffectEvents(&beatEffects);
    m.heldEffects.insert(m.heldEffects.end(), std::make_move_iterator(beatEffects.begin()), std::make_move_iterator(beatEffects.end()));
  }
  const std::vector<Vec3> beatColors = m.armyColorsOverride.empty() ? beatFrames->ArmyColors() : m.armyColorsOverride;
  m.heldProps.insert(m.heldProps.end(), std::make_move_iterator(events.begin()), std::make_move_iterator(events.end()));
  printf("render: the session handed to the map opening behind: %zu unit kinds (%zu units there), %zu props' kinds (read in %.1f ms)\n", kinds.size(),
         units.size(), props.size(), (SteadySeconds() - t0) * 1000.0);
  l->sessionDone.store(false, std::memory_order_release);
  l->beatFrames = std::move(beatFrames);  // (the session thread's from here: read once the loading thread is done)
  l->beat = std::move(beat);
  l->beatProps = std::move(beatProps);
  l->beatColors = beatColors;
  l->session = std::thread([l, looks = std::move(looks), kinds = std::move(kinds), props = std::move(props)] {
    CpuTimes::elsewhere = true;  // (as the loading thread's)
    gRayShadersHere = l->rays ? 1 : 0;
    // (the world is the loading thread's until it is done: opened, and its warm frames recorded)
    while (!l->finished.load(std::memory_order_acquire) && !l->stopSession.load(std::memory_order_acquire))
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    if (l->ok && !l->stopSession.load(std::memory_order_acquire)) {
      const double t = SteadySeconds();
      World& w = *l->world;
      w.SetLooks(looks);
      w.MakeSessionModels(kinds, props, &l->stopSession);
      printf("render: the session's models made behind in %.2f s\n", SteadySeconds() - t);
      // the warm frames again, with the session's first beat: its units and props drawn unseen once (their first-time work,
      // icons and bars, scars watched, textures at first sight), recorded here as the loading thread recorded them
      if (l->beat && !l->stopSession.load(std::memory_order_acquire)) {
        w.Raise(l->beat.get());  // [lift]
        const double t2 = SteadySeconds();
        {
          std::lock_guard<std::mutex> lock(l->warmLock);
          l->roundFrames = 0;
          l->scenesBuilt = false;  // (the units' structures built in a frame of their own first)
          l->warmed = false;
          l->warm = Impl::Load::Warm::Idle;
        }
        // (the game's weather, as the picture's frames give it from the session's seed: its climate, its snow and what the
        // snow puts in the props' place)
        if (const uint32_t seed = l->beatFrames->Seed()) w.weatherSeed = seed;
        Impl::WarmBehind(*l, true);
        printf("render: the session's first beat drawn unseen in %.2f s\n", SteadySeconds() - t2);
      }
      // (what was kept of the beat let go of here, not by SwapMap on the frames' thread: the map's props' events are tens of
      // thousands)
      l->beat.reset();  // (beatFrames kept: GameStarted takes its reading of the game)
      std::vector<FramePropEvent>().swap(l->beatProps);
    }
    l->sessionDone.store(true, std::memory_order_release);
  });
  return true;
}

void WorldPicture::Beat(const moho::Sim& sim) { impl_->frames.Beat(sim); }

const std::vector<uint32_t>& WorldPicture::Draw(const Camera& camera, int width, int height, double tick) {
  Impl& m = *impl_;
  width = std::max(width, 16);
  height = std::max(height, 16);
  if (m.Lost()) return m.pixels;  // [devicelost] (the last picture, until RecoverDevice)
  if (!m.world) {
    m.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0xff000000u);
    m.ServiceLoads(m.loadBudgetMs);  // [bgload]
    return m.pixels;
  }
  if (m.photo.on) {  // (photomode) a frame of the photo being made; the world held as last drawn
    PhotoStep();
    m.ServiceLoads(m.loadBudgetMs);  // [bgload]
    return m.pixels;
  }
  if (m.hold.on) {  // [settingshold] (the last picture, until the world is ready)
    m.DropPrepared();
    m.KeepKnown(tick);
    if (m.HoldStep(camera, tick)) {
      m.ServiceLoads(m.loadBudgetMs);  // [bgload]
      return m.pixels;
    }
  }
  m.drawnTick = tick;
  RenderWorld(camera, width, height, tick);
  m.depthIsWindow = true;
  const auto ending = std::chrono::steady_clock::now();
  m.device->EndFrame(&m.capture);
  TakeStats(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - ending).count());

  // red, green, blue, alpha bytes -> 0xAARRGGBB
  m.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
  const size_t count = std::min(m.pixels.size(), m.capture.size() / 4);
  const uint8_t* p = m.capture.data();
  for (size_t i = 0; i < count; ++i, p += 4) m.pixels[i] = 0xff000000u | static_cast<uint32_t>(p[0]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[2];
  m.ServiceLoads(m.loadBudgetMs);  // [bgload] (what a map opening behind asks of this thread, between frames)
  return m.pixels;
}

void WorldPicture::UseWindow(void* hwnd) { impl_->hostWindow = hwnd; }

void WorldPicture::UseHostSurface(std::vector<std::string> instanceExtensions, std::function<uint64_t(void* vkInstance)> createSurface, int width,
                                  int height) {
  impl_->hostExtensions = std::move(instanceExtensions);
  impl_->hostSurface = std::move(createSurface);
  impl_->hostSystem = static_cast<int>(gfx::DeviceDesc::WindowSystem::Host);
  impl_->hostWidth = width;
  impl_->hostHeight = height;
  impl_->vulkan = true;
}

void WorldPicture::UseNativeWindow(int system, void* window, void* display, int width, int height) {
  impl_->hostWindow = window;
  impl_->hostSystem = system;
  impl_->hostDisplay = display;
  impl_->hostWidth = width;
  impl_->hostHeight = height;
}

void WorldPicture::SetVsync(bool on) {
  impl_->vsync = on;
  if (impl_->device && impl_->HostShows()) impl_->device->SetVsync(on);
}

void WorldPicture::SetLowLatency(bool on) {
  impl_->lowLatency = on;
  if (impl_->device && impl_->HostShows()) impl_->device->SetLatencyLimiter(on);
}

void WorldPicture::WaitForNextFrame() {
  if (impl_->device && impl_->HostShows() && !impl_->Lost()) impl_->device->WaitForNextFrame();  // ([devicelost] no wait on a lost device)
}

void WorldPicture::SetInterfaceLayer(const uint32_t* pixels, int width, int height, int pitch, int x, int y, int w, int h) {
  Impl& m = *impl_;
  m.layerPixels = pixels;
  m.layerPitch = pitch;
  if (width != m.layerWidth || height != m.layerHeight) {  // a new size: all of it
    m.layerWidth = width;
    m.layerHeight = height;
    x = y = 0;
    w = width;
    h = height;
  }
  // (what has changed since the last DrawToWindow: these rectangles together)
  if (w > 0 && h > 0) {
    if (m.dirtyW > 0 && m.dirtyH > 0) {
      const int x1 = std::max(m.dirtyX + m.dirtyW, x + w), y1 = std::max(m.dirtyY + m.dirtyH, y + h);
      m.dirtyX = std::min(m.dirtyX, x);
      m.dirtyY = std::min(m.dirtyY, y);
      m.dirtyW = x1 - m.dirtyX;
      m.dirtyH = y1 - m.dirtyY;
    } else {
      m.dirtyX = x;
      m.dirtyY = y;
      m.dirtyW = w;
      m.dirtyH = h;
    }
  }
}

void WorldPicture::DrawToWindow(const Camera& camera, int width, int height, double tick) {
  // [stalldump] (MOHO64_HANG_DUMP=<seconds>: every thread's stack when no frame has been drawn for that long; nothing unset)
  HangDumpStart();
  struct Beat {
    ~Beat() { HangDumpBeat(); }
  } beat;
  Impl& m = *impl_;
  if (!m.device || !m.HostShows()) return;
  if (m.Lost()) return;  // [devicelost] (nothing is drawn with a lost device: the host calls RecoverDevice)
  width = std::max(width, 16);
  height = std::max(height, 16);
  if (m.world && m.photo.on) {  // (photomode) a frame of the photo being made, then the window as it was when it began
    if (!m.photo.held) {
      RenderWorld(camera, width, height, tick);
      std::vector<uint8_t> shown;
      m.device->EndFrame(&shown, false);
      m.depthIsWindow = true;
      gfx::TextureDesc td;
      td.width = width;
      td.height = height;
      td.format = gfx::Format::RGBA8;
      td.data = shown.data();
      td.dataSize = shown.size();
      if (shown.size() >= static_cast<size_t>(width) * static_cast<size_t>(height) * 4) m.photo.heldPicture = m.device->CreateTexture(td);
      m.photo.heldWidth = width;
      m.photo.heldHeight = height;
      m.photo.held = true;
    } else {
      PhotoStep();
    }
    ShowHeld(width, height);
    m.ServiceLoads(m.loadBudgetMs);  // [bgload]
    return;
  }
  if (m.world && m.hold.on) {  // [settingshold]
    m.DropPrepared();
    if (m.device->Width() != width || m.device->Height() != height) m.device->Resize(width, height);  // (before a frame of it is recorded)
    m.KeepKnown(tick);
    if (m.HoldStep(camera, tick)) {
      if (!m.Lost()) m.ShowHold(width, height);
      m.ServiceLoads(m.loadBudgetMs);  // [bgload]
      return;
    }
  }
  m.drawnTick = tick;
  // [head2] (the second window's swap chain at its layer's size: between frames)
  if (m.head2.window && m.head2.layerWidth > 0 && m.head2.layerHeight > 0 &&
      (m.head2.layerWidth != m.head2.width || m.head2.layerHeight != m.head2.height)) {
    m.DropPrepared();  // [lightcheck] (no chain is made anew within a frame: the new size was lost)
    m.head2.width = m.head2.layerWidth;
    m.head2.height = m.head2.layerHeight;
    m.device->ResizeWindow(m.head2.window, m.head2.width, m.head2.height);
  }
  m.head2.asked = m.head2.free = m.head2.composed = false;
  if (m.world) {
    RenderWorld(camera, width, height, tick);
    m.depthIsWindow = true;
  } else {  // (the menu's: the interface alone, over black)
    if (m.device->Width() != width || m.device->Height() != height) m.device->Resize(width, height);
    const float black[4] = {0, 0, 0, 1};
    m.device->BeginFrame(black);
    if (m.RunSpeedTest()) m.device->BeginPass(gfx::PassDesc{.window = true, .clearColor = false, .clearDepth = false});  // [speedtest] (its work ended the frame's pass)
  }
  // [head2] the second window with no view of the world this frame (the front end, a loading, no view for it): its layer
  // over black; then the first window's pass again for its backdrop and interface
  if (m.head2.window && !m.head2.composed && m.AskHead2()) {
    m.ComposeHead2({});
    gfx::PassDesc back;
    back.window = true;
    back.clearColor = false;
    back.clearDepth = false;
    m.device->BeginPass(back);
  }
  m.head2.drawnLast = m.head2.window && m.head2.free;
  m.LayBackdrop(width, height, m.world && m.worldShown);  // [backdrop]
  m.LayInterface(width, height);
  const auto ending = std::chrono::steady_clock::now();
  m.device->EndFrame(m.checkCapture, true);
  m.checkCapture = nullptr;
  if (m.world) TakeStats(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - ending).count());
  else m.stats.cardBytes = static_cast<long long>(m.device->MemoryInUse());  // [letgo] (what the card holds with no world: its count kept current)
  m.ServiceLoads(m.loadBudgetMs);  // [bgload] (what a map opening behind asks of this thread, between frames)
}

// The host's interface over what is in the window: its texture made anew at a new size, and what has changed in it
// handed over (DrawToWindow).
void WorldPicture::Impl::LayInterface(int width, int height) {
  Impl& m = *this;
  if (m.layerPixels && m.layerWidth > 0 && m.layerHeight > 0) {
    if (!m.layer || m.layerMadeWidth != m.layerWidth || m.layerMadeHeight != m.layerHeight) {
      if (m.layer) m.device->Destroy(m.layer);
      std::vector<uint32_t> clear(static_cast<size_t>(m.layerWidth) * static_cast<size_t>(m.layerHeight), 0u);
      gfx::TextureDesc td;
      td.width = m.layerWidth;
      td.height = m.layerHeight;
      td.format = gfx::Format::BGRA8;  // (0xAARRGGBB as bytes in memory: blue, green, red, alpha)
      td.data = clear.data();
      td.dataSize = clear.size() * 4;
      m.layer = m.device->CreateTexture(td);
      m.layerMadeWidth = m.layerWidth;
      m.layerMadeHeight = m.layerHeight;
      m.dirtyX = m.dirtyY = 0;
      m.dirtyW = m.layerWidth;
      m.dirtyH = m.layerHeight;
    }
    if (m.layer && m.dirtyW > 0 && m.dirtyH > 0) {
      const int x = std::clamp(m.dirtyX, 0, m.layerWidth), y = std::clamp(m.dirtyY, 0, m.layerHeight);
      const int w = std::min(m.dirtyW, m.layerWidth - x), h = std::min(m.dirtyH, m.layerHeight - y);
      if (w > 0 && h > 0)
        m.device->UpdateTexture(m.layer, x, y, w, h, m.layerPixels + static_cast<size_t>(y) * static_cast<size_t>(m.layerPitch) + static_cast<size_t>(x),
                                static_cast<uint32_t>(m.layerPitch) * 4);
    }
    m.dirtyW = m.dirtyH = 0;
  }
  // (shown every frame, also one the host gave no layer for: what it last gave stays on the card)
  if (m.layer && m.layerMadeWidth == width && m.layerMadeHeight == height) {
    m.device->SetPipeline(m.layerPipeline);
    m.device->SetTexture(0, m.layer);
    m.device->Draw(3);
  }
  m.layerPixels = nullptr;
  if (m.panels) m.panels(*m.device, width, height);  // [panels]
}

void WorldPicture::SetWindowPanels(std::function<void(gfx::Device&, int, int)> draw) {
  Impl& m = *impl_;
  if (m.panels && m.device) m.panels(*m.device, 0, 0);
  m.panels = std::move(draw);
}

void WorldPicture::CaptureNextWindowFrame(std::vector<uint8_t>* out) { impl_->checkCapture = out; }

void WorldPicture::SetBackdrop(const uint32_t* pixels, int width, int height, int pitch, BackdropFit fit, bool overWorld) {
  Impl& m = *impl_;
  m.backdropOn = pixels && width > 0 && height > 0;
  m.backdropPixels = m.backdropOn ? pixels : nullptr;
  m.backdropWidth = width;
  m.backdropHeight = height;
  m.backdropPitch = pitch > 0 ? pitch : width;
  m.backdropFit = fit;
  m.backdropOverWorld = overWorld;
}

void WorldPicture::SetBackdropLook(float alpha, uint32_t tint) {
  impl_->backdropAlpha = std::clamp(alpha, 0.0f, 1.0f);
  impl_->backdropTint = tint;
}

// [backdrop] The host's picture over the window (SetBackdrop): a new one handed to the card (its texture made anew at a
// new size), then drawn where it is to be seen.
void WorldPicture::Impl::LayBackdrop(int width, int height, bool worldDrawn) {
  Impl& m = *this;
  if (!m.backdropOn || !m.backdropPipeline) return;
  if (m.backdropPixels) {
    if (!m.backdrop || m.backdropMadeWidth != m.backdropWidth || m.backdropMadeHeight != m.backdropHeight) {
      if (m.backdrop) m.device->Destroy(m.backdrop);
      gfx::TextureDesc td;
      td.width = m.backdropWidth;
      td.height = m.backdropHeight;
      td.format = gfx::Format::BGRA8;  // (0xAARRGGBB as bytes in memory: blue, green, red, alpha)
      std::vector<uint32_t> rows;  // (the rows packed, where the host's are further apart)
      if (m.backdropPitch != m.backdropWidth) {
        rows.resize(static_cast<size_t>(m.backdropWidth) * static_cast<size_t>(m.backdropHeight));
        for (int y = 0; y < m.backdropHeight; ++y)
          std::copy_n(m.backdropPixels + static_cast<size_t>(y) * static_cast<size_t>(m.backdropPitch), m.backdropWidth,
                      rows.data() + static_cast<size_t>(y) * static_cast<size_t>(m.backdropWidth));
      }
      td.data = rows.empty() ? static_cast<const void*>(m.backdropPixels) : rows.data();
      td.dataSize = static_cast<size_t>(m.backdropWidth) * static_cast<size_t>(m.backdropHeight) * 4;
      m.backdrop = m.device->CreateTexture(td);
      m.backdropMadeWidth = m.backdropWidth;
      m.backdropMadeHeight = m.backdropHeight;
    } else {
      m.device->UpdateTexture(m.backdrop, 0, 0, m.backdropWidth, m.backdropHeight, m.backdropPixels, static_cast<uint32_t>(m.backdropPitch) * 4);
    }
    m.backdropPixels = nullptr;
  }
  if (!m.backdrop || (worldDrawn && !m.backdropOverWorld) || m.backdropAlpha <= 0) return;
  // (fit: the picture's share of the window across each way, about the middle; k = the window's shape / the picture's)
  const float k = (static_cast<float>(width) / static_cast<float>(height)) / (static_cast<float>(m.backdropWidth) / static_cast<float>(m.backdropHeight));
  float sx = 1, sy = 1;
  if (m.backdropFit == WorldPicture::BackdropFit::Cover) (k < 1 ? sx : sy) = k < 1 ? k : 1 / k;
  else if (m.backdropFit == WorldPicture::BackdropFit::Contain) (k < 1 ? sy : sx) = k < 1 ? 1 / k : k;
  const float a = m.backdropAlpha;
  const float constants[8] = {sx, sy, 1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height),
                              static_cast<float>((m.backdropTint >> 16) & 255) / 255 * a, static_cast<float>((m.backdropTint >> 8) & 255) / 255 * a,
                              static_cast<float>(m.backdropTint & 255) / 255 * a, a};
  m.device->SetPipeline(m.backdropPipeline);
  m.device->SetConstants(1, constants, sizeof constants);
  m.device->SetTexture(0, m.backdrop);
  m.device->Draw(3);
}

// The world as `camera` sees it into the device's frame (begun here, ended by the caller).
void WorldPicture::LifeBarAnchors(const Camera& camera, int width, int height, double tick, std::vector<LifeBarAnchor>* out) {
  Impl& m = *impl_;
  out->clear();
  if (!m.world || !m.device || m.Lost() || m.hold.on) return;  // ([devicelost] no frame begun on a lost device; [settingshold] the picture held has its own)
  if (!m.prepared) {
    PrepareWorld(camera, std::max(width, 16), std::max(height, 16), tick);
    m.prepared = true;
  }
  out->reserve(m.world->barAnchors.size());
  for (const World::BarAnchor& a : m.world->barAnchors) out->push_back({a.unit, a.x, a.y});
}

void WorldPicture::RenderWorld(const Camera& camera, int width, int height, double tick) {
  Impl& m = *impl_;
  if (!m.prepared) PrepareWorld(camera, width, height, tick);
  m.prepared = false;
  const auto t0 = std::chrono::steady_clock::now();
  if (m.worldShown) {
    if (m.viewsNow) DrawViews(width, height);  // [views]
    else m.world->Render();
  }
  m.stats.drawMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

const WorldPicture::Stats& WorldPicture::LastStats() const { return impl_->stats; }

// (after a frame has ended: what it held, and the card's times of the newest it has finished)
void WorldPicture::TakeStats(float endMs) {
  Impl& m = *impl_;
  Stats& s = m.stats;
  s.endMs = endMs;
  s.drawCalls = m.device->DrawCallsLastFrame();
  s.width = m.device->Width();
  s.height = m.device->Height();
  std::vector<std::pair<const char*, double>> stages;
  m.device->TakeTimes(&stages);
  s.gpuStages.clear();
  s.gpuMs = 0;
  for (const auto& st : stages) {
    s.gpuStages.push_back({st.first, static_cast<float>(st.second)});
    if (std::string_view(st.first).rfind("speed test: ", 0) != 0)  // [speedtest] (not the picture's)
      s.gpuMs += static_cast<float>(st.second);
  }
  if (m.world) {
    s.models = m.world->meshes.drawnInstances;
    s.triangles = m.world->meshes.drawnTriangles;
    s.shadowTriangles = m.world->meshes.shadowTriangles;
    s.groundTriangles = m.world->terrain.drawnTriangles;
    if (m.viewsCounted) {  // [views] (all the views' together)
      s.models = m.viewModels;
      s.triangles = m.viewTriangles;
      s.shadowTriangles = m.viewShadowTriangles;
      s.groundTriangles = m.viewGroundTriangles;
    }
    s.particles = m.world->particles.liveParticles;
    s.emitters = m.world->particles.liveEmitters;
    s.textureBytes = static_cast<long long>(m.world->textures.bytes);
  }
  s.cardBytes = static_cast<long long>(m.device->MemoryInUse());
}

void WorldPicture::Impl::GiveSettings(World& w) const {
  w.focusArmy = focusArmy > 0 ? focusArmy - 1 : -1;
  w.alliedArmies = allies;
  w.lifeBarsOnEnemies = lifeBarsOnEnemies;
  w.pauseMarksOnAllies = alliesPauseMarks;  // [pausemark2]
  w.reloadBarsAlways = reloadBarsAlways;    // [reloadbars]
  w.icons.shots = shotIcons;  // [projicons]
  w.icons.blinkSeconds = iconBlink[0], w.icons.blinkRate = iconBlink[1];  // [hitblink]
  w.wrecksOnceSeen = wrecksOnceSeen;
  w.wreckPoses = wreckPoses;  // [wreckpose]
  w.water.strongMirror = strongWaterMirror;  // [seamirror]
  w.terrain.snowBake = snowBake ? kSnowBakeTexels : 0;  // [snowswitch]
  w.cardFade = smokeEdgeFade ? kSmokeEdgeFade : 0;  // [cardfade]
  w.rayLightGroups = lightGroups ? kLightGroupShare : 0;  // [lightgroups]
  w.layersCut = layersCut;  // [layercut]
  w.groundAniso = groundAniso;  // [faraniso]
  w.particles.keepOnCard = particlesKept;  // [keepdefault]
  w.effectsLook = remasteredEffects ? World::EffectsLook::Remastered : World::EffectsLook::Original;
  w.effectsQuality = effectsQuality;
  w.upscale = upscale;
  w.temporalUpscale = temporalUpscale;
  w.lens = lens;
}

void WorldPicture::PrepareWorld(const Camera& camera, int width, int height, double tick) {
  Impl& m = *impl_;
  const auto t0 = std::chrono::steady_clock::now();
  if (m.worldShown && m.shownWarming.recorded && !m.photoFrame) m.WarmShownReplay(false);  // [takewarm] (drawn before it was warm: what was recorded first)
  if (m.world) m.world->water.standIns = m.HostShows() && !m.photo.on && !m.photoFrame;  // [firstwater]
  if (!m.photoFrame) m.shownCamera = camera, m.shownCameraKnown = true;  // [devicelost] (RecoverDevice warms the world made anew by it)
  // (photomode: a photo's frame is drawn at its own size into the device's photo window; the window keeps its size)
  if (!m.photoFrame && (m.device->Width() != width || m.device->Height() != height)) m.device->Resize(width, height);
  if (m.simArmyColors.empty()) m.simArmyColors = m.frames.ArmyColors();
  m.armyColors = m.armyColorsOverride.empty() ? m.simArmyColors : m.armyColorsOverride;
  m.GiveSettings(*m.world);
  if (m.forcedOn) m.world->TakeMomentOut();  // [forceweather] (after a frame begun and never drawn: the game's own back before they are read)
  // the hour and the weather, by the game's clock
  if (m.dayStart >= 0) {
    const double hours = m.dayLength > 0 ? static_cast<double>(m.dayStart) + tick * 0.1 / static_cast<double>(m.dayLength) * 24.0 : static_cast<double>(m.dayStart);
    m.world->timeOfDay = static_cast<float>(std::fmod(hours, 24.0));
    m.world->weatherAuto = m.weather;
  } else if (m.dayOff) {  // (switched off again, once: a host may also set the world's hour itself)
    m.world->timeOfDay = -1;
    m.world->weatherAuto = false;
    m.dayOff = false;
  }
  // (photomode) the picture's own moment, eased from what was shown when it was asked; settled for a photo
  m.world->moment = m.MomentShown(m.photoFrame);
  if (m.forcedOn) {  // [forceweather] (under the photo's moment it goes on unseen)
    m.AdvanceForced(m.photoFrame);
    if (!m.momentOn) m.world->moment = m.forcedNow;
  }
  {  // how the blueprints look, once the game has said
    std::vector<BlueprintLook> looks;
    m.frames.TakeLooks(&looks);
    if (!looks.empty()) m.world->SetLooks(looks);
    if (const uint32_t seed = m.frames.Seed()) m.world->weatherSeed = seed;  // the same weather for every player
    // [spikes] what the armies may build, made ahead (World::MakeAhead; asked of the simulation while readAhead is on)
    m.frames.WatchBuildable(m.world->readAhead);
    std::vector<std::string> buildable;
    m.frames.TakeBuildable(&buildable);
    if (!buildable.empty()) m.world->MakeAhead(buildable);
    std::vector<uint8_t> seen;  // what the focus army sees, when it has been worked out anew
    int cells = 0;
    if (m.frames.TakeSight(&seen, &cells)) {
      m.world->sight.Set(seen, cells);
      m.seen.swap(seen);
      m.seenCells = cells;
    }
  }
  // the moment shown lies between the last two beats known: one beat back from the newest
  const double first = static_cast<double>(m.frames.FirstTick()), last = static_cast<double>(m.frames.LastTick());
  double shown = std::clamp(tick - 1, first, last);
  bool playing = false;
  if (m.photoFrame && m.photo.frameKept) {  // (photomode: a photo's frames all show the moment its first showed, also
    shown = m.photo.shown;                   // while the game goes on: the beats kept here are only half a second's)
    m.frame = m.photo.gameFrame;
    playing = m.photo.playing;
  } else {
    playing = m.frames.FrameAt(shown, &m.frame);
    m.world->Raise(&m.frame);  // [lift]
    if (m.freeClock) shown = std::max(tick - 1, 0.0);  // [freeclock]
    if (m.photoFrame) {
      m.photo.gameFrame = m.frame;
      m.photo.shown = shown;
      m.photo.playing = playing;
      m.photo.frameKept = true;
    }
  }
  m.lastTick = shown;

  // [heldworld] (the interface's request 45 R2: a replay's jump back holds its last picture while the world is not shown)
  // With the world not shown nothing is made ready to draw: the frame begins black, and of what the game said only what
  // lasts is kept (the scenery knocked down, the ground laid flat, and of its effects those that hang on something or lie
  // on the ground: Effects::QueueHeld); its effects and hits of the moment are let go, and the units are where the game has
  // them at the first frame shown again.
  if (!m.worldShown) {
    const float black[4] = {0, 0, 0, 1};
    const auto t1 = std::chrono::steady_clock::now();
    m.device->BeginFrame(black);
    m.stats.waitMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t1).count();
    if (m.RunSpeedTest()) m.device->BeginPass(gfx::PassDesc{.window = true, .clearColor = false, .clearDepth = false});  // [speedtest] (its work ended the frame's pass)
    m.viewsNow = false;
    m.playingNow = playing;
    if (playing) {
      m.frames.TakeEffectEvents(&m.events);
      m.world->Raise(&m.events);
      m.world->effects.QueueHeld(std::move(m.events), shown);  // [heldworld] (what lasts of them, for when it is shown again)
      m.events.clear();
      std::vector<FramePropEvent> changed;
      m.frames.TakePropEvents(&changed);
      if (!changed.empty()) m.world->AddPropEvents(changed);
      std::vector<FrameGroundChange> ground;
      m.frames.TakeGroundChanges(&ground);
      if (!ground.empty()) m.world->ChangeGround(ground);
      FrameCombat combat;
      m.frames.TakeCombat(&combat);
    }
    m.stats.prepareMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count() - m.stats.waitMs;
    return;
  }

  const float clear[4] = {0.05f, 0.06f, 0.08f, 1};
  const auto t1 = std::chrono::steady_clock::now();
  m.device->BeginFrame(clear);
  const auto t2 = std::chrono::steady_clock::now();
  m.RunSpeedTest();  // [speedtest]
  m.stats.waitMs = std::chrono::duration<float, std::milli>(t2 - t1).count();
  // [views] with views, view 0 at its own place's size (where it does not fill the window: drawn into a picture of its own),
  // and frame generation off while a split screen is on (its picture made between would smear across the views' line)
  m.viewsNow = !m.photoFrame && !m.world->photo && m.ViewsOn(width, height);
  m.playingNow = playing;
  m.viewsCounted = false;
  int beginWidth = width, beginHeight = height;
  if (m.viewsNow && !m.Fills(m.views[0].rect, width, height)) {
    beginWidth = std::max(m.views[0].rect.width, 16);
    beginHeight = std::max(m.views[0].rect.height, 16);
  }
  m.framegenHeld = m.viewsNow && m.SplitOn() && m.world->frameGeneration;
  if (m.framegenHeld) m.world->frameGeneration = false;
  m.world->Begin(m.photoFrame ? camera : m.Lifted(camera), beginWidth, beginHeight, static_cast<float>(shown * 0.1), shown * 0.1);
  if (m.framegenHeld) m.world->frameGeneration = true;
  if (!m.photoFrame && !m.world->photo && !m.world->sidePicture) m.NoteLight();  // (photofix: a frame of the window's)
  if (m.play) m.play(*m.world, shown * 0.1);  // [deathtest]
  if (playing) {
    m.frames.TakeEffectEvents(&m.events);
    m.world->Raise(&m.events);
    {  // how the scenery changed
      std::vector<FramePropEvent> changed;
      m.frames.TakePropEvents(&changed);
      if (!changed.empty()) m.world->AddPropEvents(changed);
    }
    {  // how the simulation changed the ground (laid flat under a structure)
      std::vector<FrameGroundChange> ground;
      m.frames.TakeGroundChanges(&ground);
      if (!ground.empty()) m.world->ChangeGround(ground);
    }
    {  // hits, impacts and health changes (when the host's simulation keeps them: see the header)
      FrameCombat combat;
      m.frames.TakeCombat(&combat);
      m.world->AddCombat(std::move(combat));
    }
    m.world->effects.Queue(std::move(m.events));
    m.world->effects.Update(shown, m.frame);
    m.world->AddFrame(m.frame, m.armyColors);
  }
  m.stats.prepareMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count() - m.stats.waitMs;
}

void WorldPicture::SetSelection(const std::vector<uint32_t>& ids) {
  if (!impl_->world) return;
  impl_->world->selected.clear();
  impl_->world->selected.insert(ids.begin(), ids.end());
}

void WorldPicture::SetBuildPreviews(const std::vector<BuildPreview>& previews) {
  if (!impl_->world) return;
  std::vector<World::Ghost>& ghosts = impl_->world->ghosts;
  ghosts.clear();
  for (const BuildPreview& p : previews) {
    World::Ghost g;
    g.blueprint = p.blueprint;
    g.position = impl_->world->lift.Raised({p.position[0], p.position[1], p.position[2]});
    g.heading = p.heading;
    g.tint = p.free ? Vec3{0.3f, 1.0f, 0.4f} : Vec3{1.0f, 0.25f, 0.2f};
    if (p.placing) g.tint = g.tint * 1.4f;  // [ghost] (ui request 41: the cursor's ghost brighter than the ordered sites)
    if (p.formation) g.formation = true, g.unit = p.unit, g.tint = World::kFormationTint;  // [formlook]
    ghosts.push_back(std::move(g));
  }
}

void WorldPicture::SetFocusArmy(int army) {
  impl_->frames.SetFocusArmy(army);
  if (impl_->world) impl_->world->focusArmy = army > 0 ? army - 1 : -1;
  impl_->focusArmy = army;
}

void WorldPicture::SetUnexplored(bool on) {
  if (impl_->world) impl_->world->unexplored = on;
}

void WorldPicture::SetDayAndWeather(float startHour, float dayLengthSeconds, bool weather) {
  impl_->dayStart = startHour;
  impl_->dayLength = dayLengthSeconds;
  impl_->weather = weather;
  impl_->dayOff = startHour < 0;
}

void WorldPicture::SetLifeBars(bool on) {
  if (impl_->world) impl_->world->lifeBars = on;
}

void WorldPicture::SetAllies(const std::vector<int>& armies) {
  impl_->allies = 0;
  for (int a : armies)
    if (a >= 1 && a <= 64) impl_->allies |= uint64_t{1} << (a - 1);
}

void WorldPicture::SetLifeBarsOnEnemies(bool on) { impl_->lifeBarsOnEnemies = on; }
void WorldPicture::SetAlliesPauseMarks(bool on) { impl_->alliesPauseMarks = on; }
void WorldPicture::SetReloadBarsAlways(bool on) { impl_->reloadBarsAlways = on; }
void WorldPicture::SetProjectileIcons(const StrategicIcons::ShotSettings& settings) { impl_->shotIcons = settings; }  // [projicons]
void WorldPicture::SetIconBlink(float seconds, float rate) { impl_->iconBlink[0] = seconds, impl_->iconBlink[1] = rate; }  // [hitblink]

void WorldPicture::SetWrecksOnceSeen(bool on) { impl_->wrecksOnceSeen = on; }  // [wrecksseen]
void WorldPicture::SetWreckPoses(bool on) { impl_->wreckPoses = on; }  // [wreckpose]
void WorldPicture::SetStrongWaterMirror(bool on) { impl_->strongWaterMirror = on; }  // [seamirror]
void WorldPicture::SetSnowBake(bool on) { impl_->snowBake = on; }  // [snowswitch]
void WorldPicture::SetSmokeEdgeFade(bool on) { impl_->smokeEdgeFade = on; }  // [cardfade]
void WorldPicture::SetLightGroups(bool on) { impl_->lightGroups = on; }  // [lightgroups]
void WorldPicture::SetGroundLayersCut(bool on) { impl_->layersCut = on; }  // [layercut]
void WorldPicture::SetGroundAnisotropy(int taps) { impl_->groundAniso = std::clamp(taps, 0, 16); }  // [faraniso]
void WorldPicture::SetParticlesKept(bool on) { impl_->particlesKept = on; }  // [keepdefault]

void WorldPicture::SetRemasteredEffects(bool on) { impl_->remasteredEffects = on; }

void WorldPicture::SetEffectsQuality(float share) { impl_->effectsQuality = share; }

void WorldPicture::SetUpscale(float share) { impl_->upscale = share; }

void WorldPicture::SetTemporalUpscale(bool on) { impl_->temporalUpscale = on; }

void WorldPicture::SetRayReflections(bool on) {
  impl_->rayReflections = on;  // (on: only where this map's shaders were built for it)
  impl_->ApplyBundles();
}

void WorldPicture::SetAtmosphere(bool on) {
  impl_->atmosphere = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetSoftShadows(bool on) {
  impl_->softShadows = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetRayTracing(bool on) {
  impl_->rayTracing = on;
  impl_->rayReflections = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetWeatherEffects(bool on) {
  impl_->weatherEffects = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetRealOcean(bool on) {  // [oceanown]
  impl_->realOcean = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetGroundDetail(bool on) {
  impl_->groundDetail = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetFrameGeneration(bool on) {
  impl_->frameGeneration = on;
  impl_->ApplyBundles();
}

bool WorldPicture::FrameGenerationOn() const { return impl_->world && impl_->world->FrameGenerationNow(); }  // [fgquery]

void WorldPicture::SetHiddenOutlines(bool on) {
  impl_->hiddenOutlines = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetShipMotion(bool on) {  // [shipmotion]
  impl_->shipMotion = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetClearStreams(bool on) {  // [clearstream]
  impl_->clearStreams = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetNewLook(NewLook look, int value) {  // [newlooks]
  const size_t i = static_cast<size_t>(look);
  if (i >= impl_->newLooks.size()) return;
  impl_->newLooks[i] = value;
  impl_->ApplyBundles();
}
void WorldPicture::SetShipWaves(bool on) {  // [shipwaves]
  impl_->shipWaves = on;
  impl_->ApplyBundles();
}

void WorldPicture::SetLightPrototype(int which) {  // [lightproto]
  impl_->lightPrototype = std::clamp(which, 0, 2);
  impl_->ApplyBundles();
}

int WorldPicture::CardKind() const { return impl_->device ? impl_->device->CardKind() : 0; }  // [cardkind]
int WorldPicture::CardConcern(std::string* taken, std::string* passed) const {  // [cardpick]
  taken->clear(), passed->clear();
  return impl_->device ? impl_->device->CardConcern(taken, passed) : 0;
}
bool WorldPicture::RayTracingSupported() const { return impl_->device && impl_->device->RayTracing(); }

// [req102] SINCE 2026-12-18 (SuggestedByMemory) the thresholds are the late game's NEED without what is made ahead, against the room with a tenth
// spare (SuggestedByMemory says the numbers); the table below is the rule's history, the first rule's measures.
// [gtx1080] (world_picture.h) The rule, from what the card held in the measures of 2026-11-14 (SETONS_R, eight M28 armies, the
// game's full set of looks, --card-memory 8192, the most of the card's memory a run held, MemoryInUse, MB):
//                              beat 3000 near   beat 9000 near   beat 9000, the whole map
//   1440p, full textures            6412             7744              7771
//   the same, shadow map 2048       6215             7548              7599
//   the same, shadow map 1024       6188             7506              7552
//   Medium textures                 3238             5235              5260
//   Low textures                    2280             3313              3340
//   1080p, full textures            6234 (about 120 MB less a megapixel less)
// (about 3 GB of the full textures are those World makes ahead while the game starts: what a game will draw later.) Ray
// tracing added some 150 MB at beat 3000 (kRaysMore: a margin over that). A gigabyte of the card is left to the system and
// other programs (kSpare). The shadow map's size saves too little to be worth a step of its own.
//  - ray tracing, and memory for full textures and the rays: Ultra (4), full textures;
//  - memory for full textures: High (3), full textures;
//  - memory for Medium textures (an 8 GB card: a GTX 1080's at 1080p and 1440p): High, Medium textures;
//  - memory for Low textures: Medium (2), Low textures;
//  - under that: Low (1), Low textures, the shadow map at 1024.
// At sizes other than 1440p the pictures of the scene are taken to grow with the pixels (kPerMegapixel).
void WorldPicture::SetShippedShaderCache(const std::string& folder) { gfx::SetShippedShaderCache(folder); }  // [firststart]

void WorldPicture::ShaderWork(int* compiled, int* fromCache, int* compiling) {  // [firststart] (world_picture.h)
  const gfx::ShaderCounts c = gfx::ShaderCountsNow();
  if (compiled) *compiled = c.compiled;
  if (fromCache) *fromCache = c.fromCache;
  if (compiling) *compiling = c.compiling;
}

void WorldPicture::StartSpeedTest() {  // [speedtest]
  if (impl_->device) impl_->speedTest.Start();
}

void WorldPicture::StopSpeedTest() {
  if (impl_->device) impl_->speedTest.Stop(*impl_->device);
}

std::string WorldPicture::SpeedTestText() const { return impl_->cardSpeedText; }

bool WorldPicture::SetSpeedTest(const std::string& text) {
  if (!impl_->device || !impl_->cardSpeed.FromText(text, impl_->CardName())) return false;
  impl_->cardSpeedText = text;
  return true;
}

WorldPicture::PresetSuggestion WorldPicture::SuggestedPreset(int presetNow, int streamingSide, float asUpscale, int asTemporal) const {
  PresetSuggestion s = SuggestedByMemory(streamingSide);
  if (s.preset < 0) return s;
  // [cardkind] graphics in the processor: the computer's memory is no measure of them. Without their speed Low, with it what it
  // allows (below); the textures Medium at most, and at Low the smallest shadow map
  const bool builtIn = impl_->device->CardKind() == 2;
  auto modest = [&] {
    if (!builtIn) return;
    if (s.textureLevel < 1) s.reason += "; textures at Medium, as the graphics are built into the processor";
    s.textureLevel = std::max(s.textureLevel, 1);
    if (s.preset <= 1) s.shadowQuality = std::min(s.shadowQuality, 1);
  };
  // [speedtest] the preset that the card's speed allows too, from the one its memory allows downwards
  s.pending = impl_->speedTest.Running();
  const CardSpeed& speed = impl_->cardSpeed;
  const gfx::Device& device = *impl_->device;
  const double share = std::clamp(static_cast<double>(asUpscale >= 0 ? asUpscale : impl_->upscale), 0.25, 1.0);
  const double window = static_cast<double>(device.Width()) * static_cast<double>(device.Height()) / 1e6;
  const double megapixels = window * share * share;
  const bool temporal = asTemporal >= 0 ? asTemporal > 0 : impl_->temporalUpscale && gSceneSamples == 1;
  const double fsr3 = temporal ? window : 0;  // [fsradvice] (with MSAA on FSR 1 stays: SetTemporalUpscale)
  auto takes = [&](int preset) { return static_cast<float>(speed.PresetMs(preset, megapixels, fsr3)); };
  s.cardMsNow = takes(presetNow);
  s.cardMs = takes(s.preset);
  if (s.cardMs < 0) {  // (its speed not known)
    if (builtIn && s.preset > 1) s.preset = 1, s.reason += "; but graphics in the processor, their speed not known: Low";
    modest();
    return s;
  }
  constexpr float kTarget = 16.7f, kNear = 1.15f;  // (an estimate this near is fast enough: the first match measures it)
  const int byMemory = s.preset;
  const float first = s.cardMs;
  while (s.preset > 1 && s.cardMs > kTarget * kNear) s.cardMs = takes(--s.preset);
  modest();
  char why[240];
  if (s.preset != byMemory || s.cardMs > kTarget * kNear)
    snprintf(why, sizeof why, "; by its speed (about %.1f ms a frame with preset %d at %.1f megapixels drawn) preset %d, about %.1f ms%s", first, byMemory, megapixels,
             s.preset, s.cardMs, s.cardMs > kTarget * kNear ? ": even that is slower than 60 frames a second" : "");
  else
    snprintf(why, sizeof why, "; and fast enough for it: about %.1f ms a frame at %.1f megapixels drawn", s.cardMs, megapixels);
  s.reason += why;
  return s;
}

WorldPicture::PresetSuggestion WorldPicture::SuggestedByMemory(int streamingSide) const {
  PresetSuggestion s;
  gfx::Device* device = impl_->device.get();
  if (!device) return s;
  const double card = static_cast<double>(device->CardMemory()) / (1 << 20);  // MB
  const bool rays = device->RayTracing();
  const double megapixels = static_cast<double>(device->Width()) * static_cast<double>(device->Height()) / 1e6;
  // [req102] (the interface's request 102, its choice of 2026-12-18: the advice by the same truth as the Options' memory
  // strip, EstimateCardMemory) what a late game NEEDS at 1440p (3.69 megapixels) by texture detail, without what World makes
  // ahead (a cache: it fills the room the budget leaves), with texture streaming at 512
  // and without: SETONS_R's eight armies at beat 9000, an 8 GB card imitated, the most over 200 frames, read-ahead off
  // (2026-12-21, _scratch/render/t1221/vram): High near 6710 / far 6497 without, 5320 / 4192 with (the larger taken); Medium near
  // 3219 / 2978; Low near 2364 / 2359. (Before: the most WITH what is made ahead, 7800 / 5300 / 3350, which on a card of 8 GB is
  // the card's whole budget: a 4 GB card was told Low textures where the strip showed Medium fitting.)
  const bool streaming = StreamingSide(streamingSide >= 0 ? streamingSide : impl_->textureStreaming) > 0;
  // [newlooks] (measured without the looks of 2026-12-22, which take more at 1440p: the light of effects 21 MB, and the deep clouds,
  // where the Atmosphere is on (High and Ultra), 86; at other sizes by EstimateCardMemory's: 6 and 17 a megapixel)
  // [models1224] (2026-12-24, with the Aeon's and the Seraphim's models in and, streaming, the finest ones on demand, the larger of near and
  // far: 5536, 3172, 2518; without 10779, 4775, 3235; those looks' 107 in them, of which Low, without the clouds, keeps 21)
  // [cardfit] (2026-12-28, the same late game with all four factions' models and today's SETONS_R, near: 5865, 3314, 2611 with the deep
  // clouds on, which Low has not: 2525; Medium without
  // streaming 4893. High and Low without streaming not run: raised by as much as with it)
  // ([plates0101] the Aeon's and the Seraphim's own plates, EstimateCardMemory's 256 with full textures; Medium's 65 and Low's 16 are left to
  // the tenth kept spare)
  const double kFull = (streaming ? 5758 : 11001) + 107 + 256, kMedium = (streaming ? 3207 : 4786) + 107, kLow = (streaming ? 2504 : 3221) + 21;
  constexpr double kRaysMore = 200, kPerMegapixel = 125 + 22;  // (EstimateCardMemory's: ray tracing's own; the pixels' at MSAA 4)
  const double more = (megapixels - 3.69) * kPerMegapixel, moreLow = (megapixels - 3.69) * (kPerMegapixel - 16);  // (kLow: without the clouds)
  char why[480];
  if (card <= 0) {
    s.preset = 3;
    s.reason = "the card's memory is not known: High with full textures, the game's own start";
    return s;
  }
  // the room: what the system grants this program now (its budget, no more than the card's own; it is less while other
  // programs hold some of the card), else the card's own; a set of settings fits where its need leaves a tenth of that room
  // spare (for the window, other programs and the cache's least). The budget is a counter's reading (card_memory.cpp: the
  // first may take a third of a second): read again at most every 2 s, so that a host asking each frame or click pays nothing.
  const double now = SteadySeconds();
  if (now - impl_->adviceBudgetAt > 2.0) {
    uint64_t budgetBytes = 0, usedBytes = 0;
    impl_->adviceBudgetMB = device->MemoryBudget(&budgetBytes, &usedBytes) && budgetBytes > 0 ? static_cast<double>(budgetBytes) / (1 << 20) : 0;
    impl_->adviceBudgetAt = now;
  }
  const bool budgetKnown = impl_->adviceBudgetMB > 0;
  const double room = budgetKnown ? std::min(impl_->adviceBudgetMB, card) : card;
  const double fits = 0.9 * room;
  const char* roomIs = budgetKnown ? "the system's budget for the game" : "the card's own";
  if (rays && kFull + more + kRaysMore <= fits) {
    s.preset = 4;
    snprintf(why, sizeof why, "ray tracing, and %.0f MB of room (%s): Ultra with full textures (a late game needs about %.0f MB at %.1f megapixels; a tenth "
             "to spare)", room, roomIs, kFull + more + kRaysMore, megapixels);
  } else if (kFull + more <= fits) {
    s.preset = 3;
    snprintf(why, sizeof why, "%s; %.0f MB of room (%s): High with full textures (a late game needs about %.0f MB at %.1f megapixels; a tenth to spare)",
             rays ? "ray tracing, but not the room for it beside full textures" : "no ray tracing (Ultra's one look more)", room, roomIs, kFull + more,
             megapixels);
  } else if (kMedium + more <= fits) {
    s.preset = 3;
    s.textureLevel = 1;
    snprintf(why, sizeof why, "%s; %.0f MB of room (%s): High with Medium textures (full ones: a late game needs about %.0f MB at %.1f megapixels, more "
             "than fits with a tenth to spare; Medium about %.0f MB)", rays ? "ray tracing, but not the room for it" : "no ray tracing", room, roomIs,
             kFull + more, megapixels, kMedium + more);
  } else if (kLow + moreLow <= fits) {
    s.preset = 2;
    s.textureLevel = 2;
    snprintf(why, sizeof why, "%.0f MB of room (%s): Medium with Low textures (a late game needs about %.0f MB with them at %.1f megapixels)", room, roomIs,
             kLow + moreLow, megapixels);
  } else {
    s.preset = 1;
    s.textureLevel = 2;
    s.shadowQuality = 1;
    snprintf(why, sizeof why, "%.0f MB of room (%s): Low with Low textures and the smallest shadow map (even they need about %.0f MB at %.1f megapixels)", room,
             roomIs, kLow + moreLow, megapixels);
  }
  s.reason = why;
  if (streaming) s.reason += "; with texture streaming";
  return s;
}

// [vram] (world_picture.h, EstimateCardMemory; the interface's request 57) The card's memory a set of settings takes, by part.
// The measures, 2026-11-14 (_scratch/render/t1114/card/runs.txt, the morning's; t1114/vram/runs/, vruns.sh, the afternoon's):
// SETONS_R, the M28 session of eight armies (config_fog.lua, seed 3977804112, --fixed-step), Chris's full looks
// (helpers/snowhitch/looks.sh), 2560x1440 (3.6864 megapixels), MSAA 4 (the game's default), noon, clear, rays off unless said,
// --card-memory 8192 (a card of 8 GB imitated: a budget of 7931 MB); a run's figure is "the most" its card memory held over 90
// frames (Device::MemoryInUse). The late game: beat 9000, near the first land factory (680,341,70,50,20) or over the whole map
// (512,512,700,65,0). What World makes ahead (readAhead) takes the card's room while there is room (World::PrepareAhead: used
// + 1 GB under 85 % of the budget), so a part switched off is filled again by it: the afternoon's runs are each one change
// against a base WITHOUT read-ahead (v_base 6509 MB; again at the end, v_base2, 6510; the morning's same run 6511).
//  - textures and world (the rest: the map, the units' models, the effects, the fixed buffers): what a late game needs without
//    read-ahead, by texture detail: High 6427 (near 6509 / 6510 / 6511, far 6344: the cameras' mean), Medium 2949 (far; the
//    near camera not run), Low 2111 (v_td2, near); less the parts below (at that detail): the textures what is left after the
//    world, the world 410 (High: 6427 less the textures the log counts, 5028 the cameras' mean, back with the ground's and the
//    weather's own 604, less the parts below, 1593).
//  - made ahead, on top, at the 8 GB budget: High 1330 (near 7744 - 6511 = 1233, far 7771 - 6344 = 1427: the mean), Medium
//    2311 (far 5260 - 2949), Low 1202 (near 3313 - 2111). It is a cache: it only fills room the budget leaves, so with High
//    textures it stops at the room (2120 of the some 3900 textures made; Medium and Low make all of them), it is less on a
//    smaller card and more on a larger one (the card's own 24 GB, no imitation: far, 12481 MB held, 8189 MB of textures made
//    ahead, against 7771 and 3249 at 8 GB). A host may leave it out of a warning ([vram1221] below: how far over).
//  - window, anti_aliasing (all that grows with the pixels): 125 MB a megapixel at MSAA 4 without upscaling (1920x1080 against
//    2560x1440, beat 3000, rays off: g_ 6234 -> 6435, 6234 -> 6437, 6234 -> 6437, 6236 -> 6437: +202 MB for 1.6128 megapixels;
//    the same made ahead in both, 2710 MB; the smaller scene s_ 2869 -> 3068: 124), split by two runs: MSAA 1 (v_msaa1 6353,
//    -156: 14.1 MB a megapixel a sample more than one) and FSR 1 at 0.59 (v_fsr1 6313, -196 for the 2.4032 megapixels not drawn:
//    the scene's 81.6 a drawn megapixel at 4 samples, 39.2 of it at one); the window's own size the rest, 43.4.
//    (MSAA 2 and 8 and other shares of FSR are by this rule, not run.)
//  - fsr3: FSR 3's own at the window's size: v_fsr3 (0.59, one sample) 6501 against v_msaa1 6353: +148, with the scene's 94.3
//    not drawn: 242.3, 65.7 a megapixel.
//  - frame_generation: v_fg (one sample) 6676 against v_msaa1 6353: +323, 87.6 a megapixel.
//  - shadows: the sun's shadow map, 256 MB at 4096, a quarter of it at each halving (16 bytes a texel: 256, 64, 16). Measured
//    4096 -> 2048: -196, -172 (High, near and far), -193, -214 (Medium): 194 against 192; 4096 -> 1024: -238, -219: 229
//    against 240.
//  - ray_tracing: 200 (beat 9000, rays on against off, read-ahead on: near 7881 - 7744 = 137, far 7917 - 7771 = 146, each with
//    56 MB of textures fewer made ahead for want of room: 193, 202; beat 3000 at 1080p +154 to +170, the smaller scene +155 to
//    +182; the same at 1080p and 1440p, so not by the window's size).
//  - soft_shadows: 0 (v_nosoft 6509, the base's own: a constant of the sun's shader; the contact shadows ride the occlusion
//    pass, which is there without them). (The game's bundle also switches the shadow mask and the half-size occlusion, which
//    the viewer's --soft-shadows does not: those were not measured.)
//  - atmosphere: 68 (v_noatmos 6441); ground_detail: 450 (v_noground 6059; 279 of it textures, the log's count, which follow the
//    texture detail); weather_effects: 325 (v_noweather 6184; all of it textures: the log counts 458 fewer); surround: 33
//    (v_nosurround 6476, SETONS_R's sculpted land; a map without one has nothing there).
//  - [vram101] texture streaming at 512 (2026-12-18, the same setup again with the code of that day, 300 frames, streaming
//    settled: none still to swap; _scratch/render/t1218/vram101): the textures the log counts keep, High near 5155 -> 3698 and
//    far 4963 -> 2624 (together 0.625; the card's whole count -1454 and -2337, the mean -1896),
//    Medium far 1402 -> 910 (0.649; card -494), Low near 547 -> 546 (1: nothing). Only the units' textures are streamed
//    (textures.cpp, StreamCap / UnitTexture), so the saving is the "textures" part's alone, the ground's and the weather's
//    stay: textures keeps 1 - 1896 / 4424 = 0.571 at High, 1 - 494 / 1380 = 0.642 at Medium, 1 at Low (the card's whole
//    saving against the part: the estimate's sum then 4528 against the runs' 4185 / 5278, 2455 against 2613). What is made ahead fills the room the
//    budget leaves, so it stays at High (near 1232 -> 677, far 1424 -> 1865: the mean 1328 -> 1271, 0.957) and falls at
//    Medium (far 2603 -> 1449, 0.557); Low not run (its textures are not made smaller: 1). The same day without streaming:
//    High near 6732 (the November base 6509), far 6522.
//  - the looks' textures by the texture detail: as the base's (the log's count): Medium 1393 / 4932 = 0.282 (far), Low 545 /
//    5124 = 0.106 (near).
//  - [vram1221] textures and made ahead run again on 2026-12-21, after the units' own copies of a skin went (ownskins) and with all
//    the units added since November (the same setup, both cameras; the runs without read-ahead mostly two at a time, those with it one by one, each counted only
//    where the system gave it the 8 GB card's whole budget: _scratch/render/t1221/vram). The most
//    held, near / far, without read-ahead: High 6710 / 6497, streaming 5320 / 4192; Medium 3219 / 3151, 2978 / 2668; Low 2364 /
//    2332, 2359 / 2265. With it: High 8221 / 8204, streaming 6343 / 5774; far alone: Medium 5916, 4295; Low 3886, 3651. THE
//    NUMBERS BELOW ARE THESE (the cameras' mean, less the other parts as they were found above); the figures of 14 November and
//    18 December for the two parts are kept above for how they were found. High with everything made ahead and no streaming went
//    some 290 MB (4 %) over the 8 GB card's budget: with streaming, the default, it stays 1600 under it.
//  - [models1224] textures, made ahead and the world run again on 2026-12-24, with the Aeon's and the Seraphim's own models in and the
//    looks of 22 December on (the same setup, 1440p, MSAA 4, an 8 GB card imitated, near / far: _scratch/render/t1222/vram and, with the
//    finest models on demand, mstream). The most held without read-ahead, no streaming: High 10779 / 10677, Medium 4735 / 4775, Low
//    3235 near; streaming with every model whole: 6096 / 5237, 3816 / 3612, 3161 / 3176; streaming as it is since ([meshstream]): 5536 /
//    4568, 3172, 2518 near (far taken less by as much as before). With it, near, no streaming: 13247, 6543, 5972; streaming: 6811, 4900, 3933
//    (High far 172 more on top than near). The card's count less the log's of textures rose by 610 at every setting since the 21st, 107
//    of it the new looks: the models, 506 in the world's part; what [meshstream] saves (554 / 704, 644, 643 against the same build without it), taken from it
//    where streaming is on: a game whose player has been close to every kind gets that back, up to the whole. The other parts found right beside it: MSAA 4 -> 1 -162 (156 told), frame generation +330 (323), rays +210, +213
//    (200). THE NUMBERS BELOW ARE THESE. High without streaming is past an 8 GB card by itself.
// With the numbers of their day every m_9000 run of the morning and every run of the afternoon came within 10 % (most within
// 2 %), but for the 24 GB one (above); with [vram1221]'s, its own runs do, the older ones no longer all. The game's size: only Large is measured; Small and Medium give the parts that grow with the game (textures, made
// ahead, the world) 0 and measured false. The margin: 10 % of the sum, and for each part not measured the most it may be
// (Small, Medium: the large game's figure for it at these settings; the shadow map with Shadow Fidelity Off: 16 MB, a 1024 one).
WorldPicture::CardMemoryEstimate WorldPicture::EstimateCardMemory(const CardMemoryChoice& c) {
  // (the numbers, MB, and MB a megapixel; how each was found: above)
  static constexpr double kTextures[3] = {8113, 2532, 1115}, kMadeAhead[3] = {2468, 1808, 2737}, kTextureShare[3] = {1, 0.282, 0.106};
  // [cardfit] (kWorld 916 until 2026-12-28: of the runs named at SuggestedPreset's numbers High, the mean of near and
  // far, stood 231 over the sum, Medium 232, Low 101, Medium without streaming 137)
  constexpr double kWorld = 1036, kFinest = 636, kWindowOut = 43.4, kScene = 39.2, kSample = 14.1, kFsr3 = 65.7, kFrameGen = 87.6;
  constexpr double kShadow4096 = 256, kRays = 200, kSoftShadows = 0, kAtmosphere = 68, kSurround = 33;
  constexpr double kGroundOther = 171, kGroundTextures = 279, kWeatherTextures = 255;
  // [oceanown] (2026-12-26, SETONS_R at 1440p, each left out of the full looks: _scratch/render/t1222/smear/out/mem_*.log. The real
  // ocean 61 MB with High textures and 52 with Low, the surf and the wakes 9, which come with either of the two; the rest of the
  // weather effects goes with the textures. Together 325 with High, as measured before)
  // ([oceanown] what the weather effects take more than was thought with Medium and Low textures, 42 and 53 MB, was counted among
  // the textures: taken from them there, so that the sums stay the measured ones)
  constexpr double kOcean = 50, kOceanTextures = 11, kSurf = 9;
  // [vram101] what texture streaming at 512 keeps of the textures and of what is made ahead, by texture detail
  static constexpr double kStreamTextures[3] = {0.379, 0.590, 0.913}, kStreamMadeAhead[3] = {0.551, 0.956, 0.517};
  // [plates0101] (2027-01-01: the Aeon's and the Seraphim's own ground plates, a base of 45 of their buildings, 1440p, with the plates against
  // the game's own: 6505 / 6249 and 10884 / 10628 with High textures, streaming and not, 3647 / 3582 and 5044 / 4980 with Medium, 2848 / 2832
  // with Low: never streamed. _scratch/render/t1222/r13/plates.sh)
  static constexpr double kPlates[3] = {256, 65, 16};
  CardMemoryEstimate e;
  e.parts.reserve(16);
  double notCounted = 0;  // (the most the parts not measured may be)
  auto part = [&](const char* id, const char* name, double mb, bool measured, double most) {
    CardMemoryPart p;
    p.id = id;
    p.name = name;
    p.megabytes = measured ? std::max(mb, 0.0) : 0.0;
    p.measured = measured;
    if (!measured) notCounted += std::max(most, 0.0);
    e.totalMB += p.megabytes;
    e.parts.push_back(p);
  };
  const bool large = c.gameSize == CardMemoryChoice::GameSize::Large;
  const int detail = std::clamp(c.textureDetail, 0, 2);
  const double megapixels = static_cast<double>(std::max(c.width, 1)) * static_cast<double>(std::max(c.height, 1)) / 1e6;
  const int samples = c.samples >= 8 ? 8 : c.samples >= 4 ? 4 : c.samples >= 2 ? 2 : 1;
  const bool fsr3 = c.temporalUpscale && samples == 1;             // (SetTemporalUpscale: with MSAA on, FSR 1 stays)
  const bool frameGeneration = c.frameGeneration && samples == 1;  // (SetFrameGeneration: with MSAA on, nothing)
  const double share = std::clamp(static_cast<double>(c.upscale), 0.25, 1.0);
  const double sceneMegapixels = megapixels * share * share;
  const bool streaming = c.textureStreaming > 0;
  const double keep = streaming ? kStreamTextures[detail] : 1, keepAhead = streaming ? kStreamMadeAhead[detail] : 1;
  // [vram101] (a side other than 512, not measured: what streaming saves at 512 counted into the margin)
  const double streamSide = streaming && c.textureStreaming != 512
                                ? (1 - keep) * kTextures[detail] + (c.readAhead ? (1 - keepAhead) * kMadeAhead[detail] : 0)
                                : 0;
  const double made = c.readAhead ? kMadeAhead[detail] * keepAhead : 0;
  const double textures = kTextures[detail] * keep + (c.groundDetail ? kPlates[detail] : 0);  // (without Ground Detail the game's own)
  part("textures", "Textures", textures, large, textures);
  part("made_ahead", "Made ahead (what the armies may build)", made, large, made);
  const double world = kWorld - (streaming ? kFinest : 0);  // [meshstream] (the units' finest models only once near: with it)
  part("world", "Map, units and effects", world, large, world);
  part("window", "Screen size", megapixels * kWindowOut + sceneMegapixels * kScene, true, 0);
  part("anti_aliasing", "Anti-aliasing (MSAA)", sceneMegapixels * (samples - 1) * kSample, true, 0);
  part("fsr3", "FSR 3 upscaling", fsr3 ? megapixels * kFsr3 : 0, true, 0);
  part("frame_generation", "Frame generation", frameGeneration ? megapixels * kFrameGen : 0, true, 0);
  if (c.shadowSize > 0) {
    const double side = std::clamp(c.shadowSize, 512, 8192) / 4096.0;
    part("shadows", "Shadows", kShadow4096 * side * side, true, 0);
  } else {
    part("shadows", "Shadows", 0, false, kShadow4096 / 16);
  }
  part("soft_shadows", "Soft shadows", c.softShadows ? kSoftShadows : 0, true, 0);
  part("ray_tracing", "Ray tracing", c.rayTracing ? kRays : 0, true, 0);
  // [newlooks] (2026-12-22, _scratch/render/t1221/time7: the most a run held with each look less without it, at 1440p / 4K: the
  // deep clouds 86 / 163 MB, their cheaper step 79 / 148; the light of effects 20 / 49. They grow with the pixels drawn)
  const double deep = !c.atmosphere || c.deepClouds <= 0 ? 0 : 24 + sceneMegapixels * (c.deepClouds > 1 ? 15.0 : 16.7);
  part("atmosphere", "Atmosphere and clouds", c.atmosphere ? kAtmosphere + deep : 0, true, 0);
  part("effects_light", "Light of fires and shots", c.effectsLight ? sceneMegapixels * 5.7 : 0, true, 0);
  part("ground_detail", "Ground detail", c.groundDetail ? kGroundOther + kGroundTextures * kTextureShare[detail] : 0, true, 0);
  const bool ocean = c.realOcean < 0 ? c.weatherEffects : c.realOcean > 0;
  const double oceanMB = ocean ? kOcean + kOceanTextures * kTextureShare[detail] : 0, surfMB = ocean || c.weatherEffects ? kSurf : 0;
  // (with a value of its own the ocean is a part of its own; the surf counted with the weather effects while they are on)
  part("weather_effects", "Weather effects", (c.weatherEffects ? kWeatherTextures * kTextureShare[detail] + surfMB : 0) + (c.realOcean < 0 ? oceanMB : 0), true, 0);
  if (c.realOcean >= 0) part("real_ocean", "Real ocean", oceanMB + (c.weatherEffects ? 0 : surfMB), true, 0);
  part("surround", "Land outside the map", c.surround ? kSurround : 0, true, 0);
  e.marginMB = 0.10 * e.totalMB + notCounted + streamSide;
  return e;
}

// [vram] (world_picture.h)
double WorldPicture::AdapterMemoryMB() { return static_cast<double>(gfx::Device::AdapterMemory(WantedCard())) / (1024.0 * 1024.0); }

std::vector<WorldPicture::CardChoice> WorldPicture::Cards(bool vulkan) {  // [cardlist]
  std::vector<CardChoice> choices;
  for (const gfx::Card& c : gfx::Device::Cards(vulkan ? gfx::DeviceDesc::Backend::Vulkan : gfx::DeviceDesc::Backend::Direct3D12))
    choices.push_back({c.key, c.name, c.driver, c.kind, c.usable, c.why, c.automatic});
  return choices;
}

// [vram] (world_picture.h)
WorldPicture::CardMemoryNow WorldPicture::CardMemory() const {
  CardMemoryNow n;
  gfx::Device* device = impl_->device.get();
  if (!device) return n;
  constexpr double kMB = 1024.0 * 1024.0;
  n.totalMB = static_cast<double>(device->CardMemory()) / kMB;
  uint64_t budget = 0, used = 0;
  if (device->MemoryBudget(&budget, &used)) {
    n.budgetMB = static_cast<double>(budget) / kMB;
    n.usedMB = static_cast<double>(used) / kMB;
  } else {
    n.usedMB = static_cast<double>(device->MemoryInUse()) / kMB;
  }
  return n;
}

void WorldPicture::SetTextureDetail(int drop) { impl_->textureDetail = std::clamp(drop, 0, 2); }
void WorldPicture::SetTextureStreaming(int side) { impl_->textureStreaming = side < 0 ? -1 : side; }  // [streamon]

// [seasons] (kept for the next Open; the open map keeps the season it took)
void WorldPicture::SetMapOverlay(bool on) { impl_->mapOverlay = on; }
void WorldPicture::SetFreeClock(bool on) { impl_->freeClock = on; }  // [freeclock]
void WorldPicture::SetCameraOverSurround(bool on) { impl_->cameraOverSurround = on; }  // [surroundcam]
bool WorldPicture::SurroundGround(float x, float z, float* y) const {  // [surroundcam]
  return impl_->world && SurroundGroundOf(*impl_->world, x, z, y);
}
void WorldPicture::SetPlay(std::function<void(World&, double)> play) { impl_->play = std::move(play); }  // [deathtest]
void WorldPicture::SetPlanetWeather(bool on) {  // [planetair]
  impl_->planetWeather = on;
  if (impl_->world) impl_->world->planetWeather = on;
}
void WorldPicture::SetSeason(Season season) {
  impl_->season = season;
  if (impl_->world) impl_->world->season = season;
}

void WorldPicture::SetWorkBars(bool on) {
  if (impl_->world) impl_->world->workBars = on;
}

void WorldPicture::SetHover(uint32_t entity, int kind) {
  if (!impl_->world) return;
  impl_->world->hover = entity;
  impl_->world->hoverKind = kind;
}

void WorldPicture::SetMinimapMeshes(bool on) { impl_->minimapMeshes = on; }  // [pings]

void WorldPicture::SetBorders(const std::vector<std::string>& meshBlueprints) {
  if (impl_->world) impl_->world->borders = meshBlueprints;
}

void WorldPicture::SetPlayableRect(float x0, float z0, float x1, float z1) {
  if (!impl_->world) return;
  float* r = impl_->world->playable;
  if (x1 <= x0 || z1 <= z0) {
    r[0] = r[1] = r[2] = r[3] = 0;
    return;
  }
  r[0] = x0;
  r[1] = z0;
  r[2] = x1;
  r[3] = z1;
}

void WorldPicture::SetStrategicIcons(bool on) {
  if (impl_->world) impl_->world->iconsOn = on;
}

void WorldPicture::SetSelectionMarks(bool on) {
  if (impl_->world) impl_->world->selectionMarks = on;
}

void WorldPicture::SetWorldShown(bool on) {
  // [lightcheck] (a frame LifeBarAnchors began was prepared for the world as it was shown then: with it not shown nothing was
  // listed, and what the models kept of the frame before may point at beats let go of since, a replay's jump back)
  if (impl_->worldShown != on) impl_->DropPrepared();
  impl_->worldShown = on;
}

void WorldPicture::SetIconColors(const std::vector<uint32_t>& argbByArmy) {
  if (!impl_->world) return;
  std::vector<Vec3>& out = impl_->world->iconColors;
  out.clear();
  for (uint32_t c : argbByArmy)
    out.push_back({static_cast<float>((c >> 16) & 0xff) / 255.0f, static_cast<float>((c >> 8) & 0xff) / 255.0f, static_cast<float>(c & 0xff) / 255.0f});
}

void WorldPicture::SetUnidentifiedColor(uint32_t argb) {
  if (impl_->world) impl_->world->unidentifiedColor = {static_cast<float>((argb >> 16) & 0xff) / 255.0f, static_cast<float>((argb >> 8) & 0xff) / 255.0f, static_cast<float>(argb & 0xff) / 255.0f};
}

void WorldPicture::SetArmyColors(const std::vector<uint32_t>& argbByArmy) {
  std::vector<Vec3>& out = impl_->armyColorsOverride;
  out.clear();
  for (uint32_t c : argbByArmy)
    out.push_back({static_cast<float>((c >> 16) & 0xff) / 255.0f, static_cast<float>((c >> 8) & 0xff) / 255.0f, static_cast<float>(c & 0xff) / 255.0f});
}

void WorldPicture::SetUserDecals(const std::vector<UserDecal>& decals) {
  if (!impl_->world) return;
  std::vector<World::UserDecal>& out = impl_->world->userDecals;
  out.clear();
  for (const UserDecal& d : decals) out.push_back({d.texture, d.x, d.z, d.sizeX, d.sizeZ});
}

void WorldPicture::SetShapes(const std::vector<Line>& lines, const std::vector<Ring>& rings) {
  if (!impl_->world) return;
  World& w = *impl_->world;
  w.lines.clear();
  w.rings.clear();
  for (const Line& l : lines) w.lines.push_back({w.lift.Raised({l.a[0], l.a[1], l.a[2]}), w.lift.Raised({l.b[0], l.b[1], l.b[2]}), l.color, l.width});
  for (const Ring& r : rings) w.rings.push_back({w.lift.Raised({r.centre[0], r.centre[1], r.centre[2]}), r.radius, r.color});
}

void WorldPicture::SetOrderLines(const std::vector<std::string>& textures, const std::vector<OrderLeg>& legs, const std::vector<OrderMark>& marks) {
  if (!impl_->world) return;
  OrderLines& o = impl_->world->orders;
  o.textures = textures;
  o.legs.clear();
  o.marks.clear();
  auto v = [](const float* f) { return Vec3{f[0], f[1], f[2]}; };
  const GroundLift& lift = impl_->world->lift;
  for (const OrderLeg& l : legs) o.legs.push_back({lift.Raised(v(l.a)), lift.Raised(v(l.b)), v(l.ta), v(l.tb), l.baseWidth, l.color, l.texture, l.uvAspect, l.animRate});
  for (const OrderMark& m : marks) o.marks.push_back({lift.Raised(v(m.position)), m.texture, m.color, m.size});
}

void WorldPicture::SetOrderLineSettings(float lineScale, float curveSmoothness, int curveSegments, float markMinPixels, float markMaxPixels) {
  if (!impl_->world) return;
  OrderLines& o = impl_->world->orders;
  o.lineScale = lineScale;
  o.curveSmoothness = curveSmoothness;
  o.curveSegments = curveSegments;
  o.markMinPixels = markMinPixels;
  o.markMaxPixels = markMaxPixels;
}

void WorldPicture::SetRanges(const std::vector<RangeGroup>& groups, float zoomNear, float zoomFar) {
  if (!impl_->world) return;
  Ranges& ranges = impl_->world->ranges;
  ranges.zoomNear = zoomNear;
  ranges.zoomFar = zoomFar;
  ranges.groups.clear();
  for (const RangeGroup& g : groups) {
    render::RangeGroup to;
    to.color = g.color;
    to.glow = g.glow;
    to.outerNear = g.outerNear;
    to.outerFar = g.outerFar;
    to.innerNear = g.innerNear;
    to.innerFar = g.innerFar;
    to.fill = g.fill;  // [range fill]
    for (const RangeRing& r : g.rings) to.rings.push_back({impl_->world->lift.Raised({r.centre[0], r.centre[1], r.centre[2]}), r.radius, r.innerRadius});
    ranges.groups.push_back(std::move(to));
  }
}

void WorldPicture::SetWorldMeshes(const std::vector<WorldMesh>& meshes) {
  if (!impl_->world) return;
  std::vector<PlacedMesh>& placed = impl_->world->placed;
  placed.clear();
  for (const WorldMesh& m : meshes) {
    PlacedMesh p;
    p.mesh = m.mesh;
    p.texture = m.texture;
    p.shader = m.shader;
    p.uniformScale = m.uniformScale;
    p.position = impl_->world->lift.Raised({m.position[0], m.position[1], m.position[2]});
    p.orientation = {m.orientation[0], m.orientation[1], m.orientation[2], m.orientation[3]};
    p.scale = {m.scale[0], m.scale[1], m.scale[2]};
    p.color = {static_cast<float>((m.color >> 16) & 0xff) / 255.0f, static_cast<float>((m.color >> 8) & 0xff) / 255.0f, static_cast<float>(m.color & 0xff) / 255.0f};
    p.hidden = m.hidden;
    p.lifetime = m.lifetime;
    p.age = m.age;
    p.fractionComplete = m.fractionComplete;
    p.lodCutoff = m.lodCutoff;  // [pings]
    placed.push_back(std::move(p));
  }
}

void WorldPicture::MapSize(float* width, float* height) const {
  *width = impl_->world ? static_cast<float>(impl_->world->map.width) : 0;
  *height = impl_->world ? static_cast<float>(impl_->world->map.height) : 0;
}

// The minimap's ground from the picture read back (`capture`).
void WorldPicture::Impl::GroundFromCapture(int width, int height) {
  mapGround.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
  const size_t count = std::min(mapGround.size(), capture.size() / 4);
  const uint8_t* p = capture.data();
  // a map is read, not looked at: its ground is brought up to a middling brightness whatever the
  // hour (never dimmed, at most four times as bright), and its dark end lifted a little, so that
  // land and water can be told apart at night and under the fog of war too
  double sum = 0;
  for (size_t i = 0; i < count; ++i) sum += 0.2126 * p[i * 4] + 0.7152 * p[i * 4 + 1] + 0.0722 * p[i * 4 + 2];
  const float mean = count ? static_cast<float>(sum / static_cast<double>(count)) : 96.0f;
  const float gain = std::clamp(96.0f / std::max(mean, 1.0f), 1.0f, 4.0f);
  uint8_t lifted[256];
  for (int v = 0; v < 256; ++v)
    lifted[v] = static_cast<uint8_t>(std::min(255.0f, 255.0f * std::pow(std::min(static_cast<float>(v) * gain / 255.0f, 1.0f), 0.8f)) + 0.5f);
  for (size_t i = 0; i < count; ++i, p += 4)
    mapGround[i] = 0xff000000u | static_cast<uint32_t>(lifted[p[0]]) << 16 | static_cast<uint32_t>(lifted[p[1]]) << 8 | lifted[p[2]];
}

// [iconrules] The range rings on the minimap's pixels, as Ranges draws them in the world: of each group the outline of all its rings together
// (every ring, the hole its inner radius cuts left out, once whole and once smaller all round by the line's thickness, here that of the
// farthest zoom and never under a pixel). x0..y1: where the map's corners lie in the picture; mapWide, mapHigh: its size in the world.
static void StampRanges(const Ranges& ranges, float x0, float y0, float x1, float y1, float mapWide, float mapHigh, int width, int height,
                        std::vector<uint8_t>* mask, uint32_t* pixels) {
  if (!ranges.Any() || x1 <= x0 || y1 <= y0 || mapWide <= 0 || mapHigh <= 0) return;
  const float sx = (x1 - x0) / mapWide, sy = (y1 - y0) / mapHigh;
  for (const RangeGroup& g : ranges.groups) {
    if (g.rings.empty()) continue;
    mask->assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    int first = height, last = -1;  // (the rows any of them reaches)
    const auto band = [&](float cx, float cy, float radius, float hole, uint8_t bit) {  // (in pixels)
      if (!(radius > 0) || radius <= hole) return;
      const int from = std::max(0, static_cast<int>(std::ceil(std::max(cy - radius - 0.5f, -1.0f)))), to = std::min(height - 1, static_cast<int>(std::floor(std::min(cy + radius - 0.5f, static_cast<float>(height)))));
      first = std::min(first, from), last = std::max(last, to);
      for (int y = from; y <= to; ++y) {
        const float dy = static_cast<float>(y) + 0.5f - cy, half = std::sqrt(std::max(radius * radius - dy * dy, 0.0f));
        const int a = static_cast<int>(std::ceil(std::clamp(cx - half - 0.5f, 0.0f, static_cast<float>(width)))), b = static_cast<int>(std::floor(std::clamp(cx + half - 0.5f, -1.0f, static_cast<float>(width - 1))));
        uint8_t* const row = mask->data() + static_cast<size_t>(y) * static_cast<size_t>(width);
        if (hole > std::fabs(dy)) {
          const float in = std::sqrt(hole * hole - dy * dy);
          const int c = static_cast<int>(std::ceil(std::clamp(cx - in - 0.5f, 0.0f, static_cast<float>(width)))), d = static_cast<int>(std::floor(std::clamp(cx + in - 0.5f, -1.0f, static_cast<float>(width - 1))));
          for (int x = a; x < std::min(c, b + 1); ++x) row[x] |= bit;
          for (int x = std::max(d + 1, a); x <= b; ++x) row[x] |= bit;
        } else {
          for (int x = a; x <= b; ++x) row[x] |= bit;
        }
      }
    };
    const float outer = std::max(g.outerFar * sx, 1.0f), inner = std::max(g.innerFar * sx, 1.0f);
    for (const RangeRing& r : g.rings) {
      const float cx = x0 + r.centre.x * sx, cy = y0 + r.centre.z * sy, whole = r.radius * sx, hole = r.innerRadius * sx;
      band(cx, cy, whole, hole, 1);
      band(cx, cy, whole - outer, hole > 0 ? hole + inner : 0, 2);
    }
    const uint32_t color = 0xff000000u | (g.color & 0xffffffu);
    // (on the map alone: about one that is not square lies an empty margin)
    first = std::max(first, static_cast<int>(std::floor(y0))), last = std::min(last, static_cast<int>(std::ceil(y1)) - 1);
    const int left = std::max(0, static_cast<int>(std::floor(x0))), right = std::min(width, static_cast<int>(std::ceil(x1)));
    for (int y = first; y <= last; ++y)
      for (int x = left; x < right; ++x) {
        const uint8_t in = (*mask)[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        if (in == 1) pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = color;
      }
  }
}

const std::vector<uint32_t>& WorldPicture::DrawMinimap(int width, int height, bool resourceIcons) {
  Impl& m = *impl_;
  width = std::max(width, 16);
  height = std::max(height, 16);
  if (!m.world || !m.world->HaveMap()) {
    m.mapPixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0xff000000u);
    return m.mapPixels;
  }
  if (m.Lost()) {  // [devicelost] (as last drawn, until RecoverDevice)
    m.mapPixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height), 0xff000000u);
    return m.mapPixels;
  }
  if (m.photo.on && m.mapWidth == width && m.mapHeight == height) return m.mapPixels;  // (photomode: as last drawn while a photo's frames are)
  World& w = *m.world;
  // the ground is drawn anew when the light has changed: the hour by a quarter, or the weather
  const float hourNow = w.timeOfDay < 0 ? -1 : w.timeOfDay;
  const World::Moment& forced = m.forcedNow;  // [forceweather] (what the picture shows, not the game's own under it)
  const float weatherNow = w.timeOfDay < 0                                    ? 0
                           : m.forcedOn && forced.on && !m.momentOn ? forced.clouds + forced.wet * 2 + forced.snowLying * 4 + forced.fog * 8
                                                                    : w.cloudCover + w.wet * 2 + w.snowLying * 4 + w.fog * 8;
  // [weather] the ground drawn anew before and left on the card: taken once the card is done with it (lost: drawn again)
  if (m.mapWaiting) {
    const int taken = m.device->TakeCapture(&m.capture);
    if (taken != 0) m.mapWaiting = false;
    if (taken > 0 && m.mapWidth == width && m.mapHeight == height) m.GroundFromCapture(width, height);
    if (taken < 0) m.mapHour = -100;
  }
  if (m.hold.on) {  // [settingshold] (the ground as last drawn until the world is ready; the icons over it go on)
    if (m.mapWidth != width || m.mapHeight != height || m.mapGround.empty()) {
      m.mapPixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0xff000000u);
      return m.mapPixels;
    }
  } else if (m.mapWidth != width || m.mapHeight != height || m.mapGround.empty() || std::fabs(hourNow - m.mapHour) > 0.25f ||
      std::fabs(weatherNow - m.mapWeather) > 0.2f || !std::equal(m.mapRect, m.mapRect + 4, w.playable)) {
    m.mapHour = hourNow;
    m.mapWeather = weatherNow;
    std::copy(w.playable, w.playable + 4, m.mapRect);
    // [minimapframe] a frame LifeBarAnchors began for the next Draw (the interface asks for the anchors while it draws, before
    // its minimap) is ended unseen first, and that Draw prepares its own (its motion and the clouds' share see one short
    // frame, as after the other paths here that do the same). Without it SetPhotoWindow, refused inside a frame, left the
    // window resized to the minimap's size in the middle of it, and the minimap's BeginFrame over the open frame never came
    // back: Vulkan stood still, D3D12 faulted in the driver (the game at the first redraw after a load)
    if (m.prepared) {
      m.device->EndFrame(nullptr, false);
      m.prepared = false;
    }
    if (m.shownWarming.recorded) m.WarmShownReplay(false);  // [takewarm] (the world drawn here before it was warm: what was recorded first)
    // the ground: from so far above with so narrow a view that it is as good as a map (of the part
    // that can be played now, when only a part can)
    const float mw = static_cast<float>(w.map.width), mh = static_cast<float>(w.map.height);
    const bool part = w.playable[2] > w.playable[0];
    const float x0 = part ? w.playable[0] : 0, z0 = part ? w.playable[1] : 0;
    const float x1 = part ? w.playable[2] : mw, z1 = part ? w.playable[3] : mh;
    Camera c;
    c.target = {(x0 + x1) * 0.5f, 0, (z0 + z1) * 0.5f};
    c.target.y = w.GroundHeight(c.target.x, c.target.z);
    c.heading = 0;
    c.pitch = 3.14159265f / 2;
    c.fovY = 0.05f;
    c.distance = (z1 - z0) * 0.5f / std::tan(c.fovY * 0.5f);
    // [spikes] drawn into the device's picture of its own at the minimap's size (SetPhotoWindow), not into the window
    // resized to it: the window was resized twice for every redraw (to the minimap's size and back for the next frame),
    // each time waiting for the card and making the swap chain's buffers anew. Where the device cannot, as before.
    const bool own = !minimapByResize && !m.photo.on && m.device->SetPhotoWindow(width, height);  // (a photo's own frames use it: then as before)
    // [weather] read back later, the ground drawn before shown meanwhile: when there is one of this size
    const bool later = own && !minimapWaits && !m.mapGround.empty() && m.mapWidth == width && m.mapHeight == height && m.device->CapturesLater();
    m.mapWaiting = false;
    if (later) m.device->CaptureLater(true);
    if (!own) m.device->Resize(width, height);
    const bool icons = w.iconsOn, shadows = w.shadowsOn, deposits = w.depositIcons;
    std::vector<World::Ghost> ghosts;
    std::vector<World::Line> lines;
    std::vector<World::Ring> rings;
    std::vector<render::RangeGroup> ranges;
    std::vector<PlacedMesh> placed;
    ghosts.swap(w.ghosts);
    lines.swap(w.lines);
    rings.swap(w.rings);
    ranges.swap(w.ranges.groups);
    placed.swap(w.placed);
    w.iconsOn = false;
    w.depositIcons = false;  // [minimap deposits] (the deposits' icons are laid at every call, by `resourceIcons`)
    w.shadowsOn = false;  // (the cascades are placed for the game's camera, not for one this far away)
    w.sidePicture = true;  // (no FSR 3 or motion: their frames before are the game camera's, kept for its next)
    w.sightShown = false; // (what is not seen is darkened below, on the copy handed out)
    // (the world's own camera, views and screen size are the main picture's and must be again when this
    // pass is over: GroundAt, UnitAt and UnitsIn answer by them between two frames)
    const World::Picking mainPicking = w.KeepPicking();
    const float clear[4] = {0.05f, 0.06f, 0.08f, 1};
    if (!m.mapSide)  // [minimap] (made through the device the world was made with, as a view's: views.h)
      m.mapSide = std::make_unique<ViewSide>(m.worldDevice ? static_cast<gfx::Device*>(m.worldDevice.get()) : m.device.get());
    w.SwapView(*m.mapSide);
    m.device->BeginFrame(clear);
    w.Begin(c, width, height, 0, m.lastTick * 0.1);
    w.Render();
    m.mapMatrix = w.view.constants.viewProj;  // ([minimap] the redraw's own view: the swap below gives the window's back)
    w.SwapView(*m.mapSide);  // [minimap] (the window's parts back for the game's next frame)
    m.device->EndFrame(&m.capture, !own && !m.HostShows());  // (in the host's window: read back, not shown)
    if (own) m.device->SetPhotoWindow(0, 0);  // [spikes] (the window again for the next frame; the picture kept for the next redraw)
    m.depthIsWindow = false;
    w.iconsOn = icons;
    w.depositIcons = deposits;
    w.shadowsOn = shadows;
    w.sidePicture = false;
    w.sightShown = true;
    ghosts.swap(w.ghosts);
    lines.swap(w.lines);
    rings.swap(w.rings);
    ranges.swap(w.ranges.groups);
    placed.swap(w.placed);
    m.mapCamera = c;
    w.RestorePicking(mainPicking);
    m.mapWidth = width;
    m.mapHeight = height;
    MinimapProject({0, c.target.y, 0}, &m.mapX0, &m.mapY0);
    MinimapProject({mw, c.target.y, mh}, &m.mapX1, &m.mapY1);
    if (later) m.mapWaiting = true;  // [weather] (taken at a later call)
    else m.GroundFromCapture(width, height);
  }
  m.mapPixels = m.mapGround;
  if (minimapRanges && m.mapWidth == width && m.mapHeight == height) StampRanges(w.ranges, m.mapX0, m.mapY0, m.mapX1, m.mapY1, static_cast<float>(w.map.width), static_cast<float>(w.map.height), width, height, &m.ringMask, m.mapPixels.data());  // [iconrules]
  // what the focus army does not see is darker, but less so than in the main picture: 11/16 of its
  // light (7/8 under radar or sonar), so the whole map stays readable from the first second
  if (!m.seen.empty() && m.seenCells > 0 && m.mapX1 != m.mapX0 && m.mapY1 != m.mapY0) {
    const float sx = static_cast<float>(m.seenCells) / (m.mapX1 - m.mapX0), sy = static_cast<float>(m.seenCells) / (m.mapY1 - m.mapY0);
    for (int y = 0; y < height; ++y) {
      const int cz = static_cast<int>((static_cast<float>(y) + 0.5f - m.mapY0) * sy);
      if (cz < 0 || cz >= m.seenCells) continue;
      const uint8_t* row = &m.seen[static_cast<size_t>(cz) * static_cast<size_t>(m.seenCells)];
      uint32_t* out = &m.mapPixels[static_cast<size_t>(y) * static_cast<size_t>(width)];
      for (int x = 0; x < width; ++x) {
        const int cx = static_cast<int>((static_cast<float>(x) + 0.5f - m.mapX0) * sx);
        if (cx < 0 || cx >= m.seenCells || (row[cx] & kSightNow)) continue;
        const uint32_t p = out[x];
        if (!(row[cx] & kSightEver) && w.unexplored) out[x] = p & 0xff000000u;  // never seen: black
        else if (row[cx] & (kSightRadar | kSightSonar)) out[x] = (p & 0xff000000u) | ((p & 0x00ffffffu) - ((p >> 3) & 0x001f1f1fu));
        else out[x] = (p & 0xff000000u) | (((p >> 1) & 0x007f7f7fu) + ((p >> 3) & 0x001f1f1fu) + ((p >> 4) & 0x000f0f0fu));
      }
    }
  }
  // [pings] the meshes the original draws on its minimap by CartographicFeedback (FAF: while its "Disable meshes" is
  // unticked): stamped on the ground, under the icons (placed.h, MinimapStamps)
  if (m.minimapMeshes && m.mapWidth) {
    MinimapStamps::View v;
    v.matrix = m.mapMatrix;
    v.ground = [&](float x, float z) { return w.GroundHeight(x, z); };
    Vec3 right, up, back;
    m.mapCamera.Axes(&right, &up, &back);
    v.eye = m.mapCamera.Eye();
    v.forward = back * -1.0f;
    v.widthPerDepth = 2 * std::tan(m.mapCamera.fovY * 0.5f) * static_cast<float>(width) / static_cast<float>(height);
    v.water = w.map.water.present ? w.map.water.elevation : -1e9f;
    m.stamps.Stamp(w.models, w.textures, m.frame, w.placed, v, m.mapPixels.data(), width, height);
  }
  // [minimap deposits] the deposits' icons, when the minimap's switch is on: before the units' icons, as the original's
  // CWldSession::RenderResources (0x862a80) draws them before the strategic icons. Every deposit in the playable part
  // where the view's level of detail is above 75 (0xf57b08; the minimap's, its LOD scale 1.8 times the width it spans,
  // always is), at its place on the picture rounded down to the pixel: mass_strategic.dds for mass, then
  // hydrocarbon_strategic.dds, each a square of the texture's width / 4 times ui_StrategicIconScale (FAF's 0x1292adc)
  // each way from that pixel, the texture point-sampled and blended by its alpha (primbatcher.fx TResourceIcon, its
  // pass P0; P1 writes the alpha alone), all of it, whether the army has seen the place or not.
  if (resourceIcons && m.mapWidth && !w.decals.Deposits().empty()) {
    static const char* const kPictures[2] = {"/env/common/splats/mass_strategic.dds", "/env/common/splats/hydrocarbon_strategic.dds"};
    Vec3 right, up, back;
    m.mapCamera.Axes(&right, &up, &back);
    const Vec3 eye = m.mapCamera.Eye();
    const float widthPerDepth = 2 * std::tan(m.mapCamera.fovY * 0.5f) * static_cast<float>(width) / static_cast<float>(height);
    for (int kind = 0; kind < 2; ++kind) {
      Impl::DepositPicture& pic = m.depositPictures[kind];
      if (!pic.read) {
        pic.read = true;
        const auto file = w.textures.ReadFile(kPictures[kind]);
        DdsImage image;
        std::string error;
        if (file && ParseDds(*file, &image, &error) && DecodeRgba(image, 0, &pic.rgba) && image.width > 0 && image.height > 0) {
          pic.width = image.width;
          pic.height = image.height;
        } else {
          pic.rgba.clear();
        }
      }
      if (pic.rgba.empty()) continue;
      const float halfW = static_cast<float>(pic.width >> 2) * w.icons.playerScale, halfH = static_cast<float>(pic.height >> 2) * w.icons.playerScale;
      if (halfW <= 0 || halfH <= 0) continue;
      for (const Decals::Deposit& d : w.decals.Deposits()) {
        if (d.hydrocarbon != (kind == 1) || w.OutsidePlayable(d.position.x, d.position.z) || w.NeverSeen(d.position.x, d.position.z)) continue;
        if (1.8f * widthPerDepth * Dot(d.position - eye, back * -1.0f) <= 75) continue;
        float px, py;
        if (!MinimapProject(d.position, &px, &py)) continue;
        const float cx = std::floor(px), cy = std::floor(py);
        // (the pixels whose middles the square holds, each the texel under its middle)
        const int x0 = std::max(static_cast<int>(std::ceil(cx - halfW - 0.5f)), 0), x1 = std::min(static_cast<int>(std::ceil(cx + halfW - 0.5f)), width);
        const int y0 = std::max(static_cast<int>(std::ceil(cy - halfH - 0.5f)), 0), y1 = std::min(static_cast<int>(std::ceil(cy + halfH - 0.5f)), height);
        for (int y = y0; y < y1; ++y) {
          const float v = (static_cast<float>(y) + 0.5f - (cy - halfH)) / (2 * halfH);
          const int ty = std::clamp(static_cast<int>(v * static_cast<float>(pic.height)), 0, pic.height - 1);
          uint32_t* out = &m.mapPixels[static_cast<size_t>(y) * static_cast<size_t>(width)];
          for (int x = x0; x < x1; ++x) {
            const float u = (static_cast<float>(x) + 0.5f - (cx - halfW)) / (2 * halfW);
            const int tx = std::clamp(static_cast<int>(u * static_cast<float>(pic.width)), 0, pic.width - 1);
            const uint8_t* t = &pic.rgba[(static_cast<size_t>(ty) * static_cast<size_t>(pic.width) + static_cast<size_t>(tx)) * 4];
            if (t[3] == 0) continue;  // (its alpha test: above 0)
            const uint32_t p = out[x];
            const uint32_t a = t[3];
            auto mix = [&](uint32_t src, uint32_t dst) { return (src * a + dst * (255 - a) + 127) / 255; };
            out[x] = 0xff000000u | mix(t[0], (p >> 16) & 0xff) << 16 | mix(t[1], (p >> 8) & 0xff) << 8 | mix(t[2], p & 0xff);
          }
        }
      }
    }
  }
  // the buildings the army remembers though they are gone
  for (const World::RememberedGone& r : w.rememberedGone) {
    float x, y;
    if (!w.OutsidePlayable(r.position.x, r.position.z) && MinimapProject(r.position, &x, &y))
      w.icons.Blit(r.kind, r.color, false, static_cast<int>(x), static_cast<int>(y), m.mapPixels.data(), width, height, false, true);
  }
  // every unit's icon on it
  if (m.frame.blueprints) {
    m.mapIcons.clear();  // [iconrules] (gathered first: which lies over which, as in the main view)
    for (const FrameUnit& u : m.frame.units) {
      const std::string& blueprint = (*m.frame.blueprints)[u.blueprint];
      if (blueprint.empty()) continue;
      const bool remembered = u.SeenBefore() && u.recon != 0xff && ((u.recon & 7) == 0 || w.IsStructure(u.blueprint, blueprint));  // ([fogwar] as World's)
      if (u.dead || (!u.Seen() && !u.Blip() && !remembered) || w.OutsidePlayable(u.position[0], u.position[2])) continue;
      if (u.blueprint >= m.iconKinds.size()) m.iconKinds.resize(m.frame.blueprints->size(), nullptr);
      const StrategicIcons::Kind*& kind = m.iconKinds[u.blueprint];
      if (!kind) kind = w.icons.ForBlueprint(w.models.UnitBlueprintPath(blueprint));
      float x, y;
      if (!MinimapProject({u.position[0], u.position[1], u.position[2]}, &x, &y)) continue;
      const Vec3 own = m.armyColors.empty() ? Vec3{0.6f, 0.6f, 0.6f} : m.armyColors[u.Army() % m.armyColors.size()];
      const bool unknownBlip = u.Blip() && !remembered && !u.SeenBefore();
      const Vec3 color = unknownBlip ? w.unidentifiedColor : w.IconColor(u.Army(), own);  // ([greyblip]; the team colour button's, where it is on)
      const bool blinkedOut = u.hitTick != 0 && w.focusArmy >= 0 && static_cast<int>(u.Army()) == w.focusArmy && w.icons.BlinkedOut(u.hitTick, m.frame.tick, m.frame.blend);  // [hitblink]
      const StrategicIcons::Kind* const on = u.hangsOn < m.frame.blueprints->size() ? w.icons.ForBlueprint(w.models.UnitBlueprintPath((*m.frame.blueprints)[u.hangsOn])) : nullptr;
      if (blinkedOut || w.WithoutIcon(u, kind, on, remembered)) continue;
      const bool friendly = w.focusArmy < 0 || static_cast<int>(u.Army()) == w.focusArmy || (w.pauseMarksOnAllies && u.Army() < 64 && ((w.alliedArmies >> u.Army()) & 1) != 0);
      const bool chosen = w.selected.count(u.id) != 0, pointedAt = u.id == w.hover;
      m.mapIcons.push_back({kind, color, static_cast<int>(x), static_cast<int>(y), StrategicIcons::LayerOf(kind, u.layer, chosen, pointedAt) * 256 + 255 - kind->priority,
                            chosen, u.Blip() && !remembered, u.SeenBefore(), pointedAt,
                            u.underlay && !unknownBlip && u.underlay < m.frame.blueprints->size() ? w.icons.UnderlayIcon((*m.frame.blueprints)[u.underlay]) : -1,
                            (u.paused || (u.ToggledOff() && u.fractionComplete >= 1)) && friendly, u.stunned && u.Seen()});
    }
    std::stable_sort(m.mapIcons.begin(), m.mapIcons.end(), [](const auto& a, const auto& b) { return a.order < b.order; });
    for (const Impl::MapIcon& i : m.mapIcons) {
      w.icons.Blit(i.kind, i.color, i.selected, i.x, i.y, m.mapPixels.data(), width, height, i.blip, i.known, i.pointedAt, i.under);
      if (!w.workBars) continue;  // [stunmark] (the marks round its middle, as RenderUnitIcon draws them on every view)
      if (i.paused) w.icons.BlitPicture(w.icons.MarkIcon("pause"), nullptr, i.x, i.y, m.mapPixels.data(), width, height);
      if (i.stunned) w.icons.BlitPicture(w.icons.MarkIcon("stunned"), nullptr, i.x, i.y, m.mapPixels.data(), width, height);
    }
    if (m.mapWidth && w.icons.ShotsShown(m.mapCamera, m.mapWidth, m.mapHeight)) {  // [projicons] the shots over them (World::Render's rules)
      for (const FrameProjectile& p : m.frame.projectiles) {
        const bool friendly = p.army < 64 && (static_cast<int>(p.army) == w.focusArmy || ((w.alliedArmies >> p.army) & 1) != 0);
        if (p.hidden || (!p.seen && !friendly) || w.OutsidePlayable(p.position[0], p.position[2])) continue;
        float x, y;
        if (!MinimapProject({p.position[0], p.position[1], p.position[2]}, &x, &y)) continue;
        const Vec3 own = m.armyColors.empty() ? Vec3{0.6f, 0.6f, 0.6f} : m.armyColors[p.army % m.armyColors.size()];
        w.icons.BlitShot(w.icons.ShotFor((*m.frame.blueprints)[p.blueprint]), w.IconColor(p.army, own), static_cast<int>(std::floor(x + 0.5f)), static_cast<int>(std::floor(y + 0.5f)),
                         m.mapPixels.data(), width, height);
      }
    }
  }
  return m.mapPixels;
}

bool WorldPicture::MinimapProject(Vec3 p, float* x, float* y) const {
  const Impl& m = *impl_;
  if (!m.mapWidth) return false;
  const Mat4& v = m.mapMatrix;
  const float wq = v.m[3][0] * p.x + v.m[3][1] * p.y + v.m[3][2] * p.z + v.m[3][3];
  if (wq <= 1e-4f) return false;
  *x = ((v.m[0][0] * p.x + v.m[0][1] * p.y + v.m[0][2] * p.z + v.m[0][3]) / wq * 0.5f + 0.5f) * static_cast<float>(m.mapWidth);
  *y = (0.5f - (v.m[1][0] * p.x + v.m[1][1] * p.y + v.m[1][2] * p.z + v.m[1][3]) / wq * 0.5f) * static_cast<float>(m.mapHeight);
  return true;
}

bool WorldPicture::MinimapGroundAt(float x, float y, Vec3* hit) const {
  const Impl& m = *impl_;
  if (!m.mapWidth || !m.world) return false;
  const Ray ray = m.mapCamera.PixelRay(x, y, static_cast<float>(m.mapWidth), static_cast<float>(m.mapHeight));
  if (HitGround(m.world->map, ray, true, hit)) return m.Lowered(hit);
  return HitPlaneY(ray, m.mapCamera.target.y, hit) && m.Lowered(hit);
}

bool WorldPicture::Project(Vec3 world, float* x, float* y) const { return impl_->world && impl_->world->Project(impl_->world->lift.Raised(world), x, y); }
bool WorldPicture::GroundAt(float x, float y, Vec3* hit) const { return impl_->world && impl_->world->GroundAt(x, y, hit) && impl_->Lowered(hit); }
bool WorldPicture::UnitTransform(uint32_t id, double tick, float position[3], float orientation[4]) const {
  // (the moment PrepareWorld shows for that tick: one beat back from the newest, within the beats kept)
  const double first = static_cast<double>(impl_->frames.FirstTick()), last = static_cast<double>(impl_->frames.LastTick());
  return impl_->frames.UnitAt(std::clamp(tick - 1, first, last), id, position, orientation);
}
uint32_t WorldPicture::UnitAt(float x, float y) const { return impl_->world ? impl_->world->UnitAt(x, y) : 0xffffffffu; }
void WorldPicture::UnitsAt(float x, float y, float tolerance, std::vector<uint32_t>* out) const {  // [pick]
  out->clear();
  if (impl_->world) impl_->world->UnitsAt(x, y, tolerance, out);
}
void WorldPicture::UnitsIn(float x0, float y0, float x1, float y1, std::vector<uint32_t>* out) const {
  out->clear();
  if (impl_->world) impl_->world->UnitsIn(x0, y0, x1, y1, out);
}
float WorldPicture::GroundHeight(float x, float z) const { return impl_->SimGround(x, z); }
float WorldPicture::TerrainHeight(float x, float z) const {
  if (!impl_->world) return 0;
  const MapData& m = impl_->world->map;
  return moho::TerrainHeightOf(m.heights.data(), m.width, m.height, m.heightScale, x, z) - impl_->world->lift.Ground(x, z);
}
World* WorldPicture::world() { return impl_->world.get(); }

// --- the cinematic camera (cinecam) ---

GroundFn WorldPicture::CineGround() const {
  const Impl* m = impl_.get();
  const float width = m->world ? static_cast<float>(m->world->map.width) : 0, height = m->world ? static_cast<float>(m->world->map.height) : 0;
  return MirroredGround([m](float x, float z) { return m->SimGround(x, z); }, width, height);
}

void WorldPicture::SetLens(const Lens& lens) {
  impl_->lens = lens;
  if (impl_->world) impl_->world->lens = lens;
}

void WorldPicture::CameraCut() {
  if (impl_->world) impl_->world->cameraCut = true;
}

// A photo's size: what the card's memory takes (about 2.5 GB for the scene's pictures, by its samples a pixel), at
// most 16384 a side; then drawn larger again by `supersample` (0: 2) where that fits too.
void WorldPicture::PhotoSize(int* width, int* height, int* supersample) {
  constexpr int kMost = 16384;
  constexpr double kBudget = 2.5e9;
  const double perPixel = 48.0 + 12.0 * static_cast<double>(gSceneSamples);
  const int w = std::max(*width, 16), h = std::max(*height, 16);
  const double fit = std::min({1.0, static_cast<double>(kMost) / w, static_cast<double>(kMost) / h,
                               std::sqrt(kBudget / perPixel / (static_cast<double>(w) * static_cast<double>(h)))});
  *width = std::max(16, static_cast<int>(w * fit));
  *height = std::max(16, static_cast<int>(h * fit));
  int by = *supersample > 0 ? std::clamp(*supersample, 1, 4) : 2;
  while (by > 1 && (*width * by > kMost || *height * by > kMost ||
                    static_cast<double>(*width * by) * static_cast<double>(*height * by) * perPixel > kBudget))
    --by;
  *supersample = by;
}

// (photofix2) The share of the window's view a photo's picture of `width` x `height` shows, `pixel` of its pixels making
// one of the window's (`shownWidth` x `shownHeight`: the window's scene as last drawn); 1 when the window is not known.
// What falls is so many to the window's view (World::photoShare).
static float WindowShare(int width, int height, float pixel, int shownWidth, int shownHeight) {
  if (shownWidth <= 0 || shownHeight <= 0) return 1.0f;
  return static_cast<float>(width) * static_cast<float>(height) / (pixel * pixel * static_cast<float>(shownWidth) * static_cast<float>(shownHeight));
}

bool WorldPicture::TakePhoto(const Camera& camera, int width, int height, double tick, std::vector<uint32_t>* pixels, int* madeWidth, int* madeHeight,
                             int supersample, int settleFrames) {
  Impl& m = *impl_;
  pixels->clear();
  if (madeWidth) *madeWidth = 0;
  if (madeHeight) *madeHeight = 0;
  if (!m.world || !m.device || m.Lost() || m.hold.on || width < 16 || height < 16) return false;  // ([devicelost] no photo on a lost device; [settingshold] nor before the new settings are ready)
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen; that Draw prepares its own)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  if (m.shownWarming.recorded) m.WarmShownReplay(false);  // [takewarm] (the world drawn here before it was warm: what was recorded first)
  int by = supersample;
  PhotoSize(&width, &height, &by);
  const int drawnWidth = width * by, drawnHeight = height * by;
  // nothing of the interface in it (put back after, as the minimap's ground does)
  World& w = *m.world;
  std::vector<World::Ghost> ghosts;
  std::vector<World::Line> lines;
  std::vector<World::Ring> rings;
  std::vector<World::UserDecal> decals;
  std::vector<render::RangeGroup> ranges;
  std::vector<PlacedMesh> placed;
  std::vector<render::OrderLeg> legs;
  std::vector<render::OrderMark> marks;
  auto swapAll = [&] {
    ghosts.swap(w.ghosts);
    lines.swap(w.lines);
    rings.swap(w.rings);
    decals.swap(w.userDecals);
    ranges.swap(w.ranges.groups);
    placed.swap(w.placed);
    legs.swap(w.orders.legs);
    marks.swap(w.orders.marks);
  };
  swapAll();
  const bool selectionMarks = w.selectionMarks, lifeBars = w.lifeBars, workBars = w.workBars;
  w.selectionMarks = w.lifeBars = w.workBars = false;
  const World::Picking picking = w.KeepPicking();
  w.photo = true;
  // (photofix2) what falls (rain, snow, splashes), the tracers and the occlusion's reach measured in the window's pixels,
  // as in StartPhoto's frames (PhotoStep): a photo drawn larger than the window shows its rain as the window does
  w.photoPixel = m.shownHeight > 0 ? static_cast<float>(drawnHeight) / static_cast<float>(m.shownHeight) : 1.0f;
  w.photoShare = WindowShare(drawnWidth, drawnHeight, w.photoPixel, m.shownWidth, m.shownHeight);
  const int settle = std::clamp(settleFrames, 0, 64);
  for (int i = 0; i <= settle; ++i) {
    RenderWorld(camera, drawnWidth, drawnHeight, tick);
    m.device->EndFrame(i == settle ? &m.capture : nullptr, false);
  }
  w.photo = false;
  w.photoPixel = w.photoShare = 1;
  if (m.lens.on && m.lens.strength > 0.001f) w.dof.Release();  // (photofix2: the lens's pictures at the photo's size not kept)
  m.depthIsWindow = false;
  w.selectionMarks = selectionMarks;
  w.lifeBars = lifeBars;
  w.workBars = workBars;
  swapAll();
  w.RestorePicking(picking);
  if (m.capture.size() < static_cast<size_t>(drawnWidth) * static_cast<size_t>(drawnHeight) * 4) return false;
  // made smaller: each pixel the mean of the `by` x `by` drawn (red, green, blue, alpha bytes -> 0xAARRGGBB)
  pixels->resize(static_cast<size_t>(width) * static_cast<size_t>(height));
  const int n = by * by;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      int sum[3] = {0, 0, 0};
      for (int dy = 0; dy < by; ++dy) {
        const uint8_t* p = m.capture.data() + (static_cast<size_t>(y * by + dy) * static_cast<size_t>(drawnWidth) + static_cast<size_t>(x * by)) * 4;
        for (int dx = 0; dx < by; ++dx, p += 4)
          for (int c = 0; c < 3; ++c) sum[c] += p[c];
      }
      (*pixels)[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
          0xff000000u | static_cast<uint32_t>((sum[0] + n / 2) / n) << 16 | static_cast<uint32_t>((sum[1] + n / 2) / n) << 8 | static_cast<uint32_t>((sum[2] + n / 2) / n);
    }
  if (madeWidth) *madeWidth = width;
  if (madeHeight) *madeHeight = height;
  return true;
}

// --- (photomode) the photo mode ---

// (photofix) Whether two lights are much the same (the hour within three minutes, the rest within a hundredth).
static bool SameLight(const float a[7], const float b[7]) {
  for (int k = 0; k < 7; ++k) {
    float d = std::fabs(a[k] - b[k]);
    if (k == 0) d = std::min(d, 24 - d);  // (the hour the short way round the clock; -1, the map's own light, as itself)
    if (d > (k == 0 ? 0.05f : 0.01f)) return false;
  }
  return true;
}

// (photofix) A frame of the window's, its world begun: the light it shows, and where from.
void WorldPicture::Impl::NoteLight() {
  const World& w = *world;
  const float now[7] = {w.timeOfDay, w.cloudCover, w.rain, w.snow, w.fog, w.wet, w.snowLying};
  if (lightKnown && SameLight(now, lightShown)) {
    lightSteady = std::min(lightSteady + 1, 1 << 20);
  } else {
    std::copy(now, now + 7, lightShown);
    lightKnown = true;
    lightSteady = 0;
  }
  shownEye = w.camera.Eye();
  shownDistance = w.camera.distance;
  shownWidth = w.view.width;
  shownHeight = w.view.height;
}

// The moment shown now: from what was shown when it was asked to what was asked, over a second (smoothly in and out);
// the hour the short way round the clock. `settled`: what was asked (a photo's frames).
World::Moment WorldPicture::Impl::MomentShown(bool settled) const {
  World::Moment m;
  if (!momentOn) return m;
  float t = settled ? 1.0f : static_cast<float>(std::clamp((SteadySeconds() - momentAt) / 1.0, 0.0, 1.0));
  t = t * t * (3 - 2 * t);
  const World::Moment& a = momentFrom;
  const World::Moment& b = momentTo;
  auto mix = [t](float x, float y) { return x + (y - x) * t; };
  float to = b.hour;
  if (to - a.hour > 12) to -= 24;
  if (to - a.hour < -12) to += 24;
  m.on = true;
  m.hour = std::fmod(mix(a.hour, to) + 24.0f, 24.0f);
  m.clouds = mix(a.clouds, b.clouds);
  m.rain = mix(a.rain, b.rain);
  m.snow = mix(a.snow, b.snow);
  m.fog = mix(a.fog, b.fog);
  m.wet = mix(a.wet, b.wet);
  m.snowLying = mix(a.snowLying, b.snowLying);
  return m;
}

// [forceweather] The forced weather moved on to this frame, from what was shown when it was asked to the kind's own, or back
// to the game's as it is by now. Coming, the clouds gather and then it falls; going, it eases off and then they break up
// (as WeatherAt's spells go over). `hold`: a photo's frame, all of which show one moment.
void WorldPicture::Impl::AdvanceForced(bool hold) {
  const World& w = *world;
  if (w.timeOfDay < 0 || w.look != Look::Modern) {  // (no weather is shown: begun when there is)
    forcedNow.on = false;
    return;
  }
  if (!forcedNow.on) {  // (its first frame: from the game's own)
    forcedNow = {};
    forcedNow.on = forcedNow.live = true;
    forcedNow.clouds = w.cloudCover, forcedNow.rain = w.rain, forcedNow.snow = w.snow, forcedNow.fog = w.fog;
    forcedNow.wet = w.wet, forcedNow.snowLying = w.snowLying;
    forcedFrom = forcedNow;
    forcedFor = 0;
    forcedAt = -1;
  }
  forcedNow.hour = w.timeOfDay;
  if (hold) return;
  const double now = SteadySeconds();
  forcedFor += forcedAt < 0 ? 0.0f : static_cast<float>(std::clamp(now - forcedAt, 0.0, 0.1));  // (after a standstill it goes on where it was)
  forcedAt = now;
  World::Moment to;
  if (forcedKind >= 0) {  // (as SetPhotoMoment has a kind)
    const WeatherNow kind = WeatherKindOf(forcedKind);
    to.clouds = kind.clouds;
    to.rain = kind.rain * forcedStrength;
    to.snow = kind.snow * forcedStrength;
    to.fog = kind.fog * forcedStrength;
    to.wet = std::min(1.0f, to.rain * 2);
    to.snowLying = std::min(1.0f, to.snow * 1.25f);
  } else {
    to.clouds = w.cloudCover, to.rain = w.rain, to.snow = w.snow, to.fog = w.fog, to.wet = w.wet, to.snowLying = w.snowLying;
  }
  const World::Moment& from = forcedFrom;
  auto along = [this](float begins, float ends) {
    const float t = std::clamp((forcedFor - begins) / (ends - begins), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  };
  auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  const bool going = to.rain + to.snow < from.rain + from.snow;
  const float sky = going ? along(3, 10) : along(0, 6), falls = going ? along(0, 6) : along(4, 10);
  forcedNow.clouds = mix(from.clouds, to.clouds, sky);
  forcedNow.rain = mix(from.rain, to.rain, falls);
  forcedNow.snow = mix(from.snow, to.snow, falls);
  forcedNow.fog = mix(from.fog, to.fog, along(0, 10));
  forcedNow.wet = mix(from.wet, to.wet, to.wet > from.wet ? along(5, 17) : along(6, 40));
  forcedNow.snowLying = mix(from.snowLying, to.snowLying, along(5, 35));
  // (melting snow leaves the ground wet, as World::AdvanceWeather; the game's own has its wetness in it already)
  const float stopped = (1 - std::clamp(to.snow * 8, 0.0f, 1.0f)) * (1 - std::clamp(forcedNow.snow / std::max(from.snow, 0.01f), 0.0f, 1.0f));
  const float melting = std::min(forcedNow.snowLying * 3, 1.0f) * stopped * along(0, 5);
  forcedNow.wet = std::max(forcedNow.wet, melting * (forcedKind < 0 ? 1 - along(20, 40) : 1.0f));
  forcedNow.snowComes = forcedKind >= 0 && to.snow > 0;
  if (forcedKind < 0 && forcedFor >= 40) forcedOn = forcedNow.on = false;  // (wholly the game's own again)
}

void WorldPicture::SetForcedWeather(int weather, float strength) {
  Impl& m = *impl_;
  if (weather < 0 && !m.forcedOn) return;
  if (m.forcedOn && std::min(weather, WeatherKindCount() - 1) == m.forcedKind && (weather < 0 || std::clamp(strength, 0.0f, 1.0f) == m.forcedStrength)) return;  // (asked for already: it goes on)
  m.forcedKind = weather < 0 ? -1 : std::min(weather, WeatherKindCount() - 1);
  if (weather >= 0) m.forcedStrength = std::clamp(strength, 0.0f, 1.0f);
  m.forcedOn = true;
  m.forcedFrom = m.forcedNow;  // (none shown yet: AdvanceForced takes the game's own)
  m.forcedFor = 0;
}

int WorldPicture::ForcedWeather() const { return impl_->forcedKind; }

void WorldPicture::ClearForcedWeather() {
  Impl& m = *impl_;
  if (!m.forcedOn) return;
  m.forcedKind = -1;
  m.forcedOn = false;
  m.forcedNow = m.forcedFrom = {};
  if (m.world && !m.momentOn) m.world->moment.on = false;
}

void WorldPicture::SetPhotoMoment(float hour, int weather, float strength, float wet) {
  Impl& m = *impl_;
  gfx::CardMemoryWarmUp();  // (photofix2: a photo may follow; its plan asks the card's memory)
  // what is asked: the kind's clouds, its rain, snow and fog at that strength, the ground wet or snowed on to match
  hour = std::fmod(std::clamp(hour, 0.0f, 24.0f), 24.0f);
  weather = std::clamp(weather, 0, WeatherKindCount() - 1);
  strength = std::clamp(strength, 0.0f, 1.0f);
  const WeatherNow kind = WeatherKindOf(weather);
  World::Moment to;
  to.on = true;
  to.hour = hour;
  to.clouds = kind.clouds;
  to.rain = kind.rain * strength;
  to.snow = kind.snow * strength;
  to.fog = kind.fog * strength;
  to.wet = wet >= 0 ? std::min(wet, 1.0f) : std::min(1.0f, to.rain * 2);
  to.snowLying = std::min(1.0f, to.snow * 1.25f);
  // eased from what is shown now: the moment on its way, or the game's own as last drawn (with the map's own fixed
  // light there is no hour to come from: the hour is there at once)
  World::Moment from = m.MomentShown(false);
  if (!m.momentOn) {
    from = to;
    if (const World* w = m.world.get()) {
      if (w->timeOfDay >= 0) from.hour = w->timeOfDay;
      from.clouds = w->timeOfDay >= 0 ? w->cloudCover : to.clouds;
      from.rain = w->rain;
      from.snow = w->snow;
      from.fog = w->fog;
      from.wet = w->wet;
      from.snowLying = w->snowLying;
      if (m.forcedOn && m.forcedNow.on) {  // [forceweather] (what is shown, not the game's own under it)
        const World::Moment& f = m.forcedNow;
        from.clouds = f.clouds, from.rain = f.rain, from.snow = f.snow, from.fog = f.fog, from.wet = f.wet, from.snowLying = f.snowLying;
      }
    }
  }
  m.momentFrom = from;
  m.momentTo = to;
  m.momentAt = SteadySeconds();
  m.momentOn = true;
  m.momentHour = hour;
  m.momentWeather = weather;
  m.momentStrength = strength;
}

void WorldPicture::ClearPhotoMoment() {
  impl_->momentOn = false;
  if (impl_->world) impl_->world->moment.on = false;
}

void WorldPicture::GetPhotoMoment(float* hour, int* weather, float* strength) const {
  const Impl& m = *impl_;
  gfx::CardMemoryWarmUp();  // (photofix2: as SetPhotoMoment)
  if (m.momentOn) {
    *hour = m.momentHour;
    *weather = m.momentWeather;
    *strength = m.momentStrength;
    return;
  }
  // the game's own: its hour, and the kind of weather nearest to what it is (each kind's rain, snow and fog at the
  // strength that comes nearest)
  const World* w = m.world.get();
  const bool day = w && w->timeOfDay >= 0;
  *hour = day ? w->timeOfDay : -1;
  if (day && m.forcedKind >= 0) {  // [forceweather]
    *weather = m.forcedKind;
    *strength = m.forcedStrength;
    return;
  }
  const float clouds = day ? w->cloudCover : 0.3f, rain = day ? w->rain : 0, snow = day ? w->snow : 0, fog = day ? w->fog : 0;
  float best = 1e30f;
  *weather = 1;
  *strength = 1;
  for (int k = 0; k < WeatherKindCount(); ++k) {
    const WeatherNow kind = WeatherKindOf(k);
    const float along = kind.rain * kind.rain + kind.snow * kind.snow + kind.fog * kind.fog;
    const float s = along > 0 ? std::clamp((kind.rain * rain + kind.snow * snow + kind.fog * fog) / along, 0.0f, 1.0f) : 1.0f;
    const float dc = kind.clouds - clouds, dr = kind.rain * s - rain, ds = kind.snow * s - snow, df = kind.fog * s - fog;
    const float off = dc * dc + dr * dr + ds * ds + df * df;
    if (off < best) {
      best = off;
      *weather = k;
      *strength = s;
    }
  }
}

WorldPicture::WeatherNames WorldPicture::WeatherKinds() {
  WeatherNames names;
  for (int k = 0; k < WeatherKindCount(); ++k) names.emplace_back(WeatherKindName(k));
  return names;
}

float WorldPicture::FocusAt(float x, float y) {
  Impl& m = *impl_;
  gfx::CardMemoryWarmUp();  // (photofix2: as SetPhotoMoment)
  if (!m.world || !m.device || m.Lost() || m.photo.on || !m.depthIsWindow) return 0;  // ([devicelost])
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen; that Draw prepares its own)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  if (!m.focus) m.focus = std::make_unique<PhotoFocus>(m.device.get());
  const World& w = *m.world;
  // (the window's pixel in the scene's depth, which FSR draws smaller)
  const float sx = static_cast<float>(w.view.width) / static_cast<float>(std::max(w.ScreenWidth(), 1));
  const float sy = static_cast<float>(w.view.height) / static_cast<float>(std::max(w.ScreenHeight(), 1));
  const float water = w.HaveMap() && w.map.water.present ? w.map.water.elevation : -1e9f;
  return m.focus->Read(w.post.Depth(), w.view.width, w.view.height, x * sx, y * sy, false, w.camera, water);
}

bool WorldPicture::StartPhoto(const Camera& given, int width, int height, double tick, int supersample, int settleFrames) {
  const Camera camera = impl_->Lifted(given);  // [lift]
  Impl& m = *impl_;
  Impl::Photo& p = m.photo;
  if (p.assembling && p.ready) {  // (one put together and never asked for)
    p.worker.join();
    p.assembling = false;
    p.done = true;
  }
  if (!m.world || !m.device || m.Lost() || m.hold.on || p.on || p.assembling) return false;  // ([devicelost], [settingshold])
  if (p.done) {  // (one made and never taken: let go of)
    p.done = false;
    p.pixels.clear();
  }
  if (m.prepared) {  // (a frame LifeBarAnchors began for the next Draw: ended unseen)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  if (m.shownWarming.recorded) m.WarmShownReplay(false);  // [takewarm] (as TakePhoto)
  // the plan: one picture where it fits the card's memory (photofix2: as much of it as the card has free now), else tiles
  const double perPixel = 48.0 + 12.0 * static_cast<double>(gSceneSamples);
  const double budget = PhotoBudgetNow(m.device.get(), perPixel, &p.cardFree);
  p.budget = budget;
  p.lens = m.lens;
  // (photofix2: drawn twice as large by TakePhoto's rule, 2.5 GB, as before: the free memory chooses one picture or tiles)
  constexpr double kSampleBudget = 2.5e9;
  p.plan = PlanPhoto(camera, width, height, supersample, budget, perPixel, 64, kSampleBudget);
  if (p.plan.Tiled() && p.lens.on && p.lens.strength > 0.001f) {
    // the lens's blur misses what lies past a tile's edge: a guard band as wide as its widest blur; and every tile
    // focused where the photo is (the lens's own measure at the middle of the picture last drawn, as the window had it)
    const int guard = std::max(64, static_cast<int>(std::ceil(p.lens.largestBlur * static_cast<float>(p.plan.drawnHeight) * 1.1f)) + 16);
    p.plan = PlanPhoto(camera, width, height, supersample, budget, perPixel, guard, kSampleBudget);
    if (p.lens.focus <= 0) {
      float focus = 0;
      if (m.depthIsWindow) {
        if (!m.focus) m.focus = std::make_unique<PhotoFocus>(m.device.get());
        const World& w = *m.world;
        focus = m.focus->Read(w.post.Depth(), w.view.width, w.view.height, 0, 0, true, w.camera,
                              w.HaveMap() && w.map.water.present ? w.map.water.elevation : -1e9f);
      }
      p.lens.focus = std::clamp(focus > 0 ? focus : 20000.0f, 0.3f, 20000.0f);
    }
  }
  p.camera = camera;
  p.tick = tick;
  p.settle = std::clamp(settleFrames, 0, 64);  // [photosettle]
  if (const char* e = getenv("MOHO64_PHOTO_SETTLE")) p.settle = std::clamp(atoi(e), 0, 64);  // (checks: how few frames settle a photo)
  p.frame = 0;
  p.tile = 0;
  // (photofix) whether what the window's frames kept is the photo's: the same light for some frames (the moment as it
  // will be, not on its way to it), seen from the photo's eye; if not, the photo starts it afresh from its own frames,
  // and with the bounce light its first tile takes three times the frames (the probes gather from nothing)
  p.fresh = !m.lightKnown || m.lightSteady < Impl::kSteadyFrames;
  if (m.momentOn) {
    const World::Moment s = m.MomentShown(true);
    const float to[7] = {s.hour, s.clouds, s.rain, s.snow, s.fog, s.wet, s.snowLying};
    if (!SameLight(to, m.lightShown)) p.fresh = true;
  }
  if (Length(camera.Eye() - m.shownEye) > 0.3f * std::max(m.shownDistance, 10.0f)) p.fresh = true;
  p.settleFirst = p.fresh && m.world->bounceLight ? 3 * p.settle : p.settle;
  p.framesDrawn = 0;
  // (photofix) the tiles in the order drawn: the one at the photo's middle first (where the eye is metered), then the rest
  p.order.clear();
  const size_t middle = static_cast<size_t>(p.plan.rows / 2) * static_cast<size_t>(p.plan.columns) + static_cast<size_t>(p.plan.columns / 2);
  p.order.push_back(std::min(middle, p.plan.tiles.size() - 1));
  for (size_t k = 0; k < p.plan.tiles.size(); ++k)
    if (k != p.order.front()) p.order.push_back(k);
  // (photofix) the drawn photo's pixels to one of the window's scene (what falls is measured in the window's pixels)
  p.pixelScale = m.shownHeight > 0 ? static_cast<float>(p.plan.drawnHeight) / static_cast<float>(m.shownHeight) : 1.0f;
  p.drawn.assign(p.plan.tiles.size(), {});
  p.held = false;
  p.frameKept = false;
  p.ready = false;
  p.began = SteadySeconds();
  p.drawSeconds = p.assembleSeconds = 0;
  p.mostCardBytes = m.device->MemoryInUse();
  p.on = true;
  return true;
}

// One frame of the photo being made: its tile drawn at its size into the device's photo window (the window keeps its
// own), with nothing of the interface; the last of a tile's frames read back; after the last tile, put together on a
// thread of its own.
void WorldPicture::PhotoStep() {
  Impl& m = *impl_;
  Impl::Photo& p = m.photo;
  if (!p.on || !m.world || p.tile >= p.plan.tiles.size()) return;
  if (m.prepared) {  // (a frame LifeBarAnchors began: ended unseen)
    m.device->EndFrame(nullptr, false);
    m.prepared = false;
  }
  const size_t at = p.tile < p.order.size() ? p.order[p.tile] : p.tile;  // (photofix: the tile drawn now)
  const PhotoTile& t = p.plan.tiles[at];
  if (!m.device->SetPhotoWindow(p.plan.tileWidth, p.plan.tileHeight)) {
    fprintf(stderr, "render: a photo of %dx%d could not be drawn (no picture of %dx%d could be made)\n", p.plan.width, p.plan.height, p.plan.tileWidth,
            p.plan.tileHeight);
    p.on = false;
    p.done = true;  // (handed over empty: TakeDonePhoto says false)
    p.pixels.clear();
    p.drawn.clear();
    if (p.heldPicture) m.device->Destroy(p.heldPicture);
    p.heldPicture = {};
    p.held = false;
    return;
  }
  // nothing of the interface in it (put back after, as TakePhoto does)
  World& w = *m.world;
  std::vector<World::Ghost> ghosts;
  std::vector<World::Line> lines;
  std::vector<World::Ring> rings;
  std::vector<World::UserDecal> decals;
  std::vector<render::RangeGroup> ranges;
  std::vector<PlacedMesh> placed;
  std::vector<render::OrderLeg> legs;
  std::vector<render::OrderMark> marks;
  auto swapAll = [&] {
    ghosts.swap(w.ghosts);
    lines.swap(w.lines);
    rings.swap(w.rings);
    decals.swap(w.userDecals);
    ranges.swap(w.ranges.groups);
    placed.swap(w.placed);
    legs.swap(w.orders.legs);
    marks.swap(w.orders.marks);
  };
  swapAll();
  const bool selectionMarks = w.selectionMarks, lifeBars = w.lifeBars, workBars = w.workBars;
  w.selectionMarks = w.lifeBars = w.workBars = false;
  const World::Picking picking = w.KeepPicking();
  // the lens: a tile's aperture as wide as the photo's own (its blur then as large in the photo), its widest blur as
  // the photo's, its focus the photo's
  const Lens kept = m.lens;
  Lens lens = p.lens;
  if (p.plan.Tiled() && lens.on) {
    lens.fNumber = lens.fNumber * t.focalShare;
    lens.largestBlur = lens.largestBlur * static_cast<float>(p.plan.drawnHeight) * t.focalShare / static_cast<float>(p.plan.tileHeight);
  }
  m.lens = lens;
  w.photo = true;
  w.photoTiled = p.plan.Tiled();
  w.photoWhole = p.camera;
  m.photoFrame = true;
  // (photofix) What keeps frames before gathers from this photo's own frames only where what it holds is not the photo's:
  // each frame then keeps n / (n + 1) of what it held (n: the frames that count before it), a plain mean of the photo's
  // frames with nothing of the window's. The light in the air from a tile's first frame where the window's was stale or
  // each tile looks its own way; the volumetric clouds from a tile's first always (a size of their own: they start
  // afresh, Clouds::Size); the bounce light's probes, where the window's was stale, from the photo's first frame (they
  // are the world's, the same for every tile).
  const float airKeep = w.air.keep, cloudKeep = w.clouds.keep, zoomKeep = w.cloudZoomDraw.history, bounceKeep = w.bounce.keep;
  auto mean = [](float keep, int before) { return std::min(keep, static_cast<float>(before) / static_cast<float>(before + 1)); };
  if (p.fresh || p.plan.Tiled()) w.air.keep = mean(airKeep, p.frame);
  w.clouds.keep = mean(cloudKeep, p.frame);
  w.cloudZoomDraw.history = mean(zoomKeep, p.frame);
  if (p.fresh) w.bounce.keep = mean(bounceKeep, p.framesDrawn);
  // (photofix) the photographic look's eye metered on the first tile's frames where the window's was stale; what falls
  // as the window shows it (a tile's pixels to the drawn photo's: its focal length's share)
  w.photoMeter = p.fresh && p.tile == 0;
  w.photoPixel = p.pixelScale * t.focalShare;
  w.photoShare = WindowShare(p.plan.tileWidth, p.plan.tileHeight, w.photoPixel, m.shownWidth, m.shownHeight);
  RenderWorld(t.camera, p.plan.tileWidth, p.plan.tileHeight, p.tick);
  const int settle = p.tile == 0 ? p.settleFirst : p.settle;
  const bool last = p.frame >= settle;
  m.device->EndFrame(last ? &p.drawn[at] : nullptr, false);
  w.air.keep = airKeep;
  w.clouds.keep = cloudKeep;
  w.cloudZoomDraw.history = zoomKeep;
  w.bounce.keep = bounceKeep;
  w.photoMeter = false;
  w.photoPixel = w.photoShare = 1;
  ++p.framesDrawn;
  m.photoFrame = false;
  w.photo = false;
  w.photoTiled = false;
  m.lens = kept;
  w.lens = kept;
  w.selectionMarks = selectionMarks;
  w.lifeBars = lifeBars;
  w.workBars = workBars;
  swapAll();
  w.RestorePicking(picking);
  m.depthIsWindow = false;
  m.device->SetPhotoWindow(0, 0);
  p.mostCardBytes = std::max<uint64_t>(p.mostCardBytes, m.device->MemoryInUse());
  if (!last) {
    ++p.frame;
    return;
  }
  p.frame = 0;
  if (++p.tile < p.plan.tiles.size()) return;
  // all drawn: the device's photo window let go of, the window's held picture too, and the photo put together on a
  // thread of its own (the window drawn as ever meanwhile)
  m.device->SetPhotoWindow(-1, -1);
  if (p.lens.on && p.lens.strength > 0.001f) w.dof.Release();  // (photofix2: the lens's pictures at the tiles' size not kept)
  if (p.heldPicture) m.device->Destroy(p.heldPicture);
  p.heldPicture = {};
  p.held = false;
  p.on = false;
  p.assembling = true;
  p.drawSeconds = SteadySeconds() - p.began;
  p.worker = std::thread([&p] {
    const double from = SteadySeconds();
    if (p.plan.Tiled()) {
      AssemblePhoto(p.plan, p.drawn, &p.pixels, static_cast<int>(std::max(2u, std::thread::hardware_concurrency()) - 1));
    } else if (!p.drawn.empty()) {
      ShrinkPhoto(p.drawn[0], p.plan.drawnWidth, p.plan.by, p.plan.width, p.plan.height, &p.pixels);
    }
    p.drawn.clear();
    p.drawn.shrink_to_fit();
    p.assembleSeconds = SteadySeconds() - from;
    p.ready = true;
  });
}

// The window while a photo's frames are drawn: the picture it showed when the photo began, the interface over it.
void WorldPicture::ShowHeld(int width, int height) {
  Impl& m = *impl_;
  if (m.device->Width() != width || m.device->Height() != height) m.device->Resize(width, height);
  const float black[4] = {0, 0, 0, 1};
  m.device->BeginFrame(black);
  if (m.photo.heldPicture && m.photo.heldWidth == width && m.photo.heldHeight == height && m.layerPipeline) {
    m.device->SetPipeline(m.layerPipeline);  // (its pixels as they are: opaque, so over black)
    m.device->SetTexture(0, m.photo.heldPicture);
    m.device->Draw(3);
    m.device->SetTexture(0, {});
  }
  m.LayInterface(width, height);
  m.device->EndFrame(m.checkCapture, true);
  m.checkCapture = nullptr;
}

float WorldPicture::PhotoProgress() const {
  const Impl::Photo& p = impl_->photo;
  if (p.done) return 1;
  if (p.assembling) return p.ready ? 1.0f : 0.97f;
  if (!p.on || p.plan.tiles.empty()) return 0;
  // (photofix: the first tile drawn may take more frames)
  const double frames = static_cast<double>(p.settleFirst + 1) + static_cast<double>(p.plan.tiles.size() - 1) * (p.settle + 1);
  const double done = p.tile == 0 ? p.frame : (p.settleFirst + 1) + static_cast<double>(p.tile - 1) * (p.settle + 1) + p.frame;
  return static_cast<float>(0.95 * done / frames);
}

void WorldPicture::DropPhoto() {  // [lightcheck]
  Impl& m = *impl_;
  Impl::Photo& p = m.photo;
  if (!PhotoAtWork()) return;
  m.DropPrepared();  // (the photo's window is not let go of within a frame)
  if (p.worker.joinable()) p.worker.join();
  if (p.on && m.device) {
    m.device->SetPhotoWindow(-1, -1);
    if (m.world && p.lens.on && p.lens.strength > 0.001f) m.world->dof.Release();
  }
  if (p.heldPicture && m.device) m.device->Destroy(p.heldPicture);
  p.heldPicture = {};
  p.on = p.assembling = p.done = p.held = p.frameKept = false;
  p.ready = false;
  std::vector<uint32_t>().swap(p.pixels);
  p.drawn.clear();
  p.drawn.shrink_to_fit();
}

bool WorldPicture::PhotoAtWork() const { return impl_->photo.on || impl_->photo.assembling || impl_->photo.done; }

WorldPicture::PhotoNumbers WorldPicture::LastPhotoNumbers() const {
  const Impl::Photo& p = impl_->photo;
  PhotoNumbers n;
  n.drawSeconds = p.drawSeconds;
  n.assembleSeconds = p.assembleSeconds;
  n.mostCardBytes = p.mostCardBytes;
  n.budgetBytes = p.budget;  // (photofix2)
  n.cardFreeBytes = p.cardFree;
  n.columns = p.plan.columns;
  n.rows = p.plan.rows;
  n.tileWidth = p.plan.tileWidth;
  n.tileHeight = p.plan.tileHeight;
  n.by = p.plan.by;
  n.frames = p.settleFirst + 1 + static_cast<int>(p.plan.tiles.size() - 1) * (p.settle + 1);  // (photofix: the first may take more)
  return n;
}

bool WorldPicture::TakeDonePhoto(std::vector<uint32_t>* pixels, int* width, int* height) {
  Impl::Photo& p = impl_->photo;
  if (p.assembling && p.ready) {
    p.worker.join();
    p.assembling = false;
    p.done = true;
  }
  if (!p.done) return false;
  p.done = false;
  *pixels = std::move(p.pixels);
  p.pixels.clear();
  if (width) *width = p.plan.width;
  if (height) *height = p.plan.height;
  return !pixels->empty();
}


// --- [views] several views in one picture (world_picture.h, views.h) ---

void WorldPicture::SetViews(const std::vector<PictureView>& views) {
  Impl& m = *impl_;
  m.views = views;
  if (!m.views.empty()) m.views[0].kind = ViewKind::Main;
  // (a view gone lets go of its pictures; one of another kind starts afresh)
  if (m.sides.size() > m.views.size()) {
    m.sides.resize(m.views.size());
    m.sideKinds.resize(m.views.size());
  }
  for (size_t i = 0; i < m.sides.size(); ++i)
    if (m.sides[i] && m.sideKinds[i] != m.views[i].kind) m.sides[i].reset();
}

int WorldPicture::ViewCount() const { return std::max(static_cast<int>(impl_->views.size()), 1); }

int WorldPicture::ViewAt(float x, float y) const {
  const Impl& m = *impl_;
  if (m.views.empty()) return x >= 0 && y >= 0 ? 0 : -1;
  for (int i = static_cast<int>(m.views.size()) - 1; i >= 0; --i) {
    if (m.Head2View(static_cast<size_t>(i))) continue;  // [head2] (the first window's views only)
    const ViewRect& r = m.views[static_cast<size_t>(i)].rect;
    if (x >= static_cast<float>(r.x) && y >= static_cast<float>(r.y) && x < static_cast<float>(r.x + r.width) && y < static_cast<float>(r.y + r.height)) return i;
  }
  return -1;
}

WorldPicture::ViewRect WorldPicture::ViewPlace(int view) const {
  const Impl& m = *impl_;
  if (view >= 0 && static_cast<size_t>(view) < m.views.size()) return m.views[static_cast<size_t>(view)].rect;
  ViewRect r;
  if (view == 0 && m.world) r.width = m.world->ScreenWidth(), r.height = m.world->ScreenHeight();
  return r;
}

Camera WorldPicture::ViewCamera(int view) const {
  const Impl& m = *impl_;
  if (m.world && m.world->lift.On()) {  // [lift] (as it was given)
    if (view > 0 && static_cast<size_t>(view) < m.views.size()) return m.views[static_cast<size_t>(view)].camera;
    return m.shownCamera;
  }
  if (view > 0 && static_cast<size_t>(view) < m.sides.size() && m.sides[static_cast<size_t>(view)] && m.sides[static_cast<size_t>(view)]->drawn)
    return m.sides[static_cast<size_t>(view)]->camera;
  return m.world ? m.world->camera : Camera{};
}

// (a view's picking: the world's camera, views and screen size those of the view's last frame for the call, and back)
template <typename Ask>
static auto AskView(World* world, const ViewSide* side, Ask ask) {
  const World::Picking main = world->KeepPicking();
  world->RestorePicking({side->camera, side->view, side->screenView, side->screenWidth, side->screenHeight});
  auto answer = ask();
  world->RestorePicking(main);
  return answer;
}

static const ViewSide* DrawnSide(const std::vector<std::unique_ptr<ViewSide>>& sides, int view) {
  if (view <= 0 || static_cast<size_t>(view) >= sides.size() || !sides[static_cast<size_t>(view)] || !sides[static_cast<size_t>(view)]->drawn) return nullptr;
  return sides[static_cast<size_t>(view)].get();
}

bool WorldPicture::ViewProject(int view, Vec3 p, float* x, float* y) const {
  World* w = impl_->world.get();
  if (!w) return false;
  p = w->lift.Raised(p);
  if (view == 0) return w->Project(p, x, y);
  const ViewSide* s = DrawnSide(impl_->sides, view);
  return s && AskView(w, s, [&] { return w->Project(p, x, y); });
}

bool WorldPicture::ViewGroundAt(int view, float x, float y, Vec3* hit) const {
  World* w = impl_->world.get();
  if (!w) return false;
  if (view == 0) return w->GroundAt(x, y, hit) && impl_->Lowered(hit);
  const ViewSide* s = DrawnSide(impl_->sides, view);
  return s && AskView(w, s, [&] { return w->GroundAt(x, y, hit); }) && impl_->Lowered(hit);
}

uint32_t WorldPicture::ViewUnitAt(int view, float x, float y) const {
  World* w = impl_->world.get();
  if (!w) return 0xffffffffu;
  if (view == 0) return w->UnitAt(x, y);
  const ViewSide* s = DrawnSide(impl_->sides, view);
  return s ? AskView(w, s, [&] { return w->UnitAt(x, y); }) : 0xffffffffu;
}

void WorldPicture::ViewUnitsIn(int view, float x0, float y0, float x1, float y1, std::vector<uint32_t>* out) const {
  out->clear();
  World* w = impl_->world.get();
  if (!w) return;
  if (view == 0) return w->UnitsIn(x0, y0, x1, y1, out);
  if (const ViewSide* s = DrawnSide(impl_->sides, view))
    AskView(w, s, [&] {
      w->UnitsIn(x0, y0, x1, y1, out);
      return 0;
    });
}

void WorldPicture::ViewLifeBarAnchors(int view, std::vector<LifeBarAnchor>* out) const {
  out->clear();
  const World* w = impl_->world.get();
  if (!w) return;
  const std::vector<World::BarAnchor>* anchors = &w->barAnchors;
  if (view != 0) {
    const ViewSide* s = DrawnSide(impl_->sides, view);
    if (!s) return;
    anchors = &s->barAnchors;
  }
  out->reserve(anchors->size());
  for (const World::BarAnchor& a : *anchors) out->push_back({a.unit, a.x, a.y});
}

// The frame with views (RenderWorld; PrepareWorld has begun view 0 and added the game's frame): view 0 rendered, into the
// window where it fills it, else into its own picture; then each other view's frame, the same moment from its camera, into
// its own picture (World::extraView, its parts swapped in: World::SwapView); then the pictures laid into the window, in
// the window's pass, for the host's interface to be laid over.
void WorldPicture::DrawViews(int width, int height) {
  Impl& m = *impl_;
  World& w = *m.world;
  if (!m.viewLayerTried) {
    m.viewLayerTried = true;
    m.viewLayer = std::make_unique<ViewLayer>(m.device.get());
    std::string why;
    m.viewLayerOk = m.viewLayer->Init(&why);
    if (!m.viewLayerOk) fprintf(stderr, "render: views: their pictures cannot be laid into the window (%s); view 0 alone\n", why.c_str());
  }
  if (!m.viewLayerOk) {
    w.Render();
    return;
  }
  m.viewsWidth = width;
  m.viewsHeight = height;
  if (m.sides.size() < m.views.size()) {
    m.sides.resize(m.views.size());
    m.sideKinds.resize(m.views.size());
  }
  auto side = [&](size_t i) -> ViewSide& {
    if (!m.sides[i]) {
      // ([bgload] made through the device the world shown was made with, as the pictures it swaps with the world's are: a
      // world opened behind keeps count of what its device made, and lets go of what is left when it goes)
      m.sides[i] = std::make_unique<ViewSide>(m.worldDevice ? static_cast<gfx::Device*>(m.worldDevice.get()) : m.device.get());
      m.sideKinds[i] = m.views[i].kind;
    }
    return *m.sides[i];
  };
  auto count = [&](bool first) {  // (the models of all the views together, for LastStats)
    if (first) m.viewModels = 0, m.viewTriangles = m.viewShadowTriangles = m.viewGroundTriangles = 0;
    m.viewModels += w.meshes.drawnInstances;
    m.viewTriangles += w.meshes.drawnTriangles;
    m.viewShadowTriangles += w.meshes.shadowTriangles;
    m.viewGroundTriangles += w.terrain.drawnTriangles;
  };
  // [views] the views of this frame told to the particles (particles.h, frameViews): an emitter is out of the picture
  // only when it is out of every one of them. View 0's as the world has it (PrepareWorld began it); the others' from their
  // cameras, as their Begin below will make them (an inset whose turn this frame is not, too: its picture stays up).
  w.particles.frameViews.clear();
  w.particles.frameViews.push_back(w.view);
  for (size_t i = 1; i < m.views.size(); ++i)
    w.particles.frameViews.push_back(View::Make(m.Lifted(m.views[i].camera), std::max(m.views[i].rect.width, 16), std::max(m.views[i].rect.height, 16),
                                                static_cast<float>(m.lastTick * 0.1)));
  w.rideViews_ = w.particles.frameViews;  // [rideseen] (world.h: what floats near none of them does not ride the waves next frame)
  // view 0
  const bool fills = m.Fills(m.views[0].rect, width, height);
  if (fills) {
    w.Render();
  } else {
    ViewSide& s = side(0);
    if (s.Size(m.views[0].rect.width, m.views[0].rect.height)) {
      m.device->SetViewWindow(s.color, s.depth);
      w.Render();
      m.device->SetViewWindow({}, {});
      s.drawn = true;
    } else {
      w.Render();  // (no picture of its own could be made: into the window, at its size)
    }
  }
  count(true);
  // the others, the same moment from their cameras ([head2] the second window's only when it has a picture free)
  const double shown = m.lastTick;
  const bool head2Free = m.head2.window && m.AskHead2();
  for (size_t i = 1; i < m.views.size(); ++i) {
    const PictureView& v = m.views[i];
    if (m.Head2View(i) && !head2Free) continue;
    const bool inset = v.kind == ViewKind::Inset;
    ViewSide& s = side(i);
    const int vw = std::max(v.rect.width, 16), vh = std::max(v.rect.height, 16);
    // (an inset drawn every few frames: in its turn, the insets' turns spread over the frames; its last picture between)
    const uint64_t every = static_cast<uint64_t>(std::max(v.every, 1));
    if (inset && s.drawn && s.width == vw && s.height == vh && (m.viewFrames + i) % every != 0) continue;
    if (!s.Size(vw, vh)) continue;
    const float upscale = w.upscale, detail = w.meshes.detail, shadowDetail = w.meshes.shadowDetail;
    w.extraView = true;
    w.sidePicture = inset;
    if (inset) {
      w.upscale = 1;  // (at its own size: no FSR 1)
      w.meshes.detail = detail * std::clamp(v.detail, 0.05f, 1.0f);
      w.meshes.shadowDetail = shadowDetail * std::clamp(v.detail, 0.05f, 1.0f);
    }
    w.SwapView(s);
    // (nothing of the view before bound, as at a frame's start: what reads a slot before this view binds it - the sky's
    // view from the eye, the shadow maps, the light in the air - would read the view before's, and the view look other
    // than its camera drawn alone)
    for (int slot = 0; slot < gfx::kTextureSlots; ++slot) m.device->SetTexture(slot, {});
    for (int slot = 0; slot < 16; ++slot) m.device->SetStorage(slot, {});
    m.device->SetScene(kRaySceneSlot, {});
    m.device->SetViewWindow(s.color, s.depth);
    m.device->Mark("another view");
    w.Begin(m.Lifted(v.camera), vw, vh, static_cast<float>(shown * 0.1), shown * 0.1);
    if (m.playingNow) {
      w.effects.Update(shown, m.frame);  // (the effects' lists for this frame again: beams' lights, bands, build beams, drives)
      w.AddFrame(m.frame, m.armyColors);
    }
    w.Render();
    m.device->SetViewWindow({}, {});
    count(false);
    w.SwapView(s);
    w.extraView = false;
    w.sidePicture = false;
    w.upscale = upscale;
    w.meshes.detail = detail;
    w.meshes.shadowDetail = shadowDetail;
    s.drawn = true;
  }
  w.particles.frameViews.clear();  // [views] (a frame without views, or a side picture's, is its own view's alone)
  m.viewsCounted = true;
  ++m.viewFrames;
  // [head2] the second window's views and its layer put together in its picture
  if (head2Free) {
    std::vector<std::pair<gfx::Texture, ViewRect>> laid;
    for (size_t i = 1; i < m.views.size(); ++i) {
      const ViewSide* s = m.sides[i].get();
      if (!m.Head2View(i) || !s || !s->drawn) continue;
      laid.push_back({s->color, ViewRect{m.views[i].rect.x, m.views[i].rect.y, s->width, s->height}});
    }
    m.ComposeHead2(laid);
  }
  // the pictures into the window, in their order (what fills the window is there already)
  gfx::PassDesc back;
  back.window = true;
  back.clearColor = false;
  m.device->BeginPass(back);
  for (size_t i = 0; i < m.views.size(); ++i) {
    if (i == 0 && fills) continue;
    if (m.Head2View(i)) continue;  // [head2] (the second window's)
    const ViewSide* s = m.sides[i].get();
    if (!s || !s->drawn) continue;
    const ViewRect& r = m.views[i].rect;
    m.viewLayer->Lay(s->color, r.x, r.y, s->width, s->height, width, height);
  }
}

// [head2] The second window (world_picture.h, UseSecondWindow; the interface's request 48).
bool WorldPicture::Impl::MakeHead2() {
  Head2& h = head2;
  h.error.clear();
  gfx::Device::WindowDesc wd;
  if (h.hostSurface) {
    wd.windowSystem = gfx::DeviceDesc::WindowSystem::Host;
    wd.hostSurface = h.hostSurface;
  } else {
    wd.window = h.hwnd;
  }
  wd.width = h.width;
  wd.height = h.height;
  const int made = device->AddWindow(wd, &h.error);
  h.window = made > 0 ? made : 0;
  return h.window != 0;
}

bool WorldPicture::Impl::AskHead2() {
  Head2& h = head2;
  if (h.asked) return h.free;
  h.asked = true;
  h.free = false;
  if (!h.window || h.width <= 0 || h.height <= 0) return false;
  if (!h.picture || h.pictureWidth != h.width || h.pictureHeight != h.height) {
    if (h.picture) device->Destroy(h.picture);
    gfx::TargetDesc td;
    td.width = h.width;
    td.height = h.height;
    td.format = gfx::Format::RGBA8;
    h.picture = device->CreateTarget(td);
    h.pictureWidth = h.width;
    h.pictureHeight = h.height;
    if (!h.picture) return false;
  }
  h.free = device->ShowInWindow(h.window, h.picture);
  return h.free;
}

void WorldPicture::Impl::ComposeHead2(const std::vector<std::pair<gfx::Texture, WorldPicture::ViewRect>>& laid) {
  Head2& h = head2;
  h.composed = true;
  gfx::PassDesc pass;
  pass.color = h.picture;
  pass.clearColor = true;
  pass.clearValue[3] = 1;
  pass.clearDepth = false;
  device->BeginPass(pass);
  device->Mark("the second window");
  if (viewLayerOk)
    for (const auto& [picture, r] : laid) viewLayer->Lay(picture, r.x, r.y, r.width, r.height, h.width, h.height);
  // its layer, as LayInterface's
  if (h.layerPixels && h.layerWidth > 0 && h.layerHeight > 0) {
    if (!h.layer || h.layerMadeWidth != h.layerWidth || h.layerMadeHeight != h.layerHeight) {
      if (h.layer) device->Destroy(h.layer);
      std::vector<uint32_t> clear(static_cast<size_t>(h.layerWidth) * static_cast<size_t>(h.layerHeight), 0u);
      gfx::TextureDesc td;
      td.width = h.layerWidth;
      td.height = h.layerHeight;
      td.format = gfx::Format::BGRA8;
      td.data = clear.data();
      td.dataSize = clear.size() * 4;
      h.layer = device->CreateTexture(td);
      h.layerMadeWidth = h.layerWidth;
      h.layerMadeHeight = h.layerHeight;
      h.dirtyX = h.dirtyY = 0;
      h.dirtyW = h.layerWidth;
      h.dirtyH = h.layerHeight;
    }
    if (h.layer && h.dirtyW > 0 && h.dirtyH > 0) {
      const int x = std::clamp(h.dirtyX, 0, h.layerWidth), y = std::clamp(h.dirtyY, 0, h.layerHeight);
      const int w = std::min(h.dirtyW, h.layerWidth - x), hh = std::min(h.dirtyH, h.layerHeight - y);
      if (w > 0 && hh > 0)
        device->UpdateTexture(h.layer, x, y, w, hh, h.layerPixels + static_cast<size_t>(y) * static_cast<size_t>(h.layerPitch) + static_cast<size_t>(x),
                              static_cast<uint32_t>(h.layerPitch) * 4);
    }
    h.dirtyW = h.dirtyH = 0;
    h.layerPixels = nullptr;
  }
  if (h.layer && h.layerMadeWidth == h.width && h.layerMadeHeight == h.height && layerPipeline) {
    device->SetPipeline(layerPipeline);
    device->SetTexture(0, h.layer);
    device->Draw(3);
  }
}

bool WorldPicture::UseSecondWindow(void* hwnd, int width, int height) {
  Impl& m = *impl_;
  CloseSecondWindow();
  m.head2.wanted = true;
  m.head2.hwnd = hwnd;
  m.head2.hostSurface = nullptr;
  m.head2.width = m.head2.layerWidth = width;
  m.head2.height = m.head2.layerHeight = height;
  if (!m.device) return true;  // (made with the device, Open)
  return m.MakeHead2();
}

bool WorldPicture::UseSecondHostSurface(std::function<uint64_t(void* vkInstance)> createSurface, int width, int height) {
  Impl& m = *impl_;
  CloseSecondWindow();
  m.head2.wanted = true;
  m.head2.hwnd = nullptr;
  m.head2.hostSurface = std::move(createSurface);
  m.head2.width = m.head2.layerWidth = width;
  m.head2.height = m.head2.layerHeight = height;
  if (!m.device) return true;
  return m.MakeHead2();
}

void WorldPicture::CloseSecondWindow() {
  Impl& m = *impl_;
  if (m.device) {
    m.DropPrepared();  // [lightcheck] (no window goes or comes within a frame)
    if (m.head2.window) m.device->RemoveWindow(m.head2.window);
    if (m.head2.picture) m.device->Destroy(m.head2.picture);
    if (m.head2.layer) m.device->Destroy(m.head2.layer);
  }
  m.head2 = Impl::Head2{};
}

bool WorldPicture::SecondWindowOn() const { return impl_->head2.window != 0; }
std::string WorldPicture::SecondWindowError() const { return impl_->head2.error; }
bool WorldPicture::SecondWindowDrawnLastFrame() const { return impl_->head2.drawnLast; }
void WorldPicture::CaptureNextSecondWindowFrame(std::vector<uint8_t>* out) {
  if (impl_->device && impl_->head2.window) impl_->device->CaptureInWindow(impl_->head2.window, out);
}

void WorldPicture::SetSecondInterfaceLayer(const uint32_t* pixels, int width, int height, int pitch, int x, int y, int w, int h) {
  Impl::Head2& m = impl_->head2;
  m.layerPixels = pixels;
  m.layerPitch = pitch;
  if (width != m.layerWidth || height != m.layerHeight) {  // a new size: all of it
    m.layerWidth = width;
    m.layerHeight = height;
    m.dirtyX = m.dirtyY = 0;
    m.dirtyW = width;
    m.dirtyH = height;
    return;
  }
  if (w <= 0 || h <= 0) return;
  if (m.dirtyW <= 0 || m.dirtyH <= 0) {
    m.dirtyX = x, m.dirtyY = y, m.dirtyW = w, m.dirtyH = h;
    return;
  }
  const int x0 = std::min(m.dirtyX, x), y0 = std::min(m.dirtyY, y);
  const int x1 = std::max(m.dirtyX + m.dirtyW, x + w), y1 = std::max(m.dirtyY + m.dirtyH, y + h);
  m.dirtyX = x0, m.dirtyY = y0, m.dirtyW = x1 - x0, m.dirtyH = y1 - y0;
}

}  // namespace render
